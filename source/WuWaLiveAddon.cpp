// WuWaLive — Independent ReShade add-on (.addon64) for native character
// animation playback & camera Look-At. Automatically fuses into WuWaCamera's
// F11 settings panel when both add-ons are present.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define ImTextureID ImU64

#include <imgui.h>
#include <reshade.hpp>

#include "WuWaCameraExtensionAbi.h"
#include "WuWaLiveSettings.hpp"
#include "WuWaLiveCatalog.hpp"
#include "WuWaLiveSharedState.hpp"
#include "WuWaLiveAppreciation.hpp"
#define WUWA_LIVE_WITH_EMBEDDED_UI
#include "WuWaLiveF11Canvas.hpp"
#include "WuWaLivePanel.hpp"
#include "WuWaLivePoseStudio.hpp"
#include "WuWaLiveBridge.hpp"
#include "WuWaLiveDanceAudio.hpp"
#include "WuWaLivePreviewReader.hpp"

#include <Windows.h>
#include <Psapi.h>
#include <array>
#include <atomic>
#include <filesystem>
#include <utility>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr int RES_CATALOG_TXT = 201;
constexpr int RES_ROLEMAP_TXT = 202;
constexpr int RES_HOST_BIN = 203;
constexpr int RES_SOURCE_MESHES = 204;
constexpr int RES_AVATAR_PNG = 205;
constexpr uint32_t api_candidates[] = {20, 19, 18, 17, 16, 15, 14, 13};

using RegisterAddonFn = bool (*)(void*, uint32_t);
using UnregisterAddonFn = void (*)(void*);
using LogMessageFn = void (*)(void*, uint32_t, const char*);

std::mutex lifecycle_mutex;
std::mutex overlay_mutex;
wuwa_live_avatars::AtlasCache<> avatar_atlases;
HMODULE self_module{};
HMODULE reshade_module{};
RegisterAddonFn register_addon_fn{};
LogMessageFn reshade_log_fn{};
bool host_attached{};
bool reshade_registered{};
uint32_t accepted_api_version{};
bool unload_retained{};
bool overlay_registered{};
bool docked_registered{};
std::atomic<bool> worker_stop{false};
HANDLE worker_thread{};

std::mutex fusion_mutex;
using SubmitInteractionView=int(__cdecl*)(uint64_t,uint64_t,int,int,const float*);
SubmitInteractionView submit_view{};
SubmitInteractionView submit_view_v4{};
bool view_sent{};
uint64_t last_view_frame{},last_submission{},last_cam_gen{};
float last_cam_time{-1.f};
int last_pov_side{};
unsigned view_samples{},view_misses{},view_clears{};
wuwa_live_dance::CameraFollow dance_follow;
wuwa_live_dance::StageDirector stage_director;
wuwa_live_timeline::TimelineCameraController timeline_cam;
float render_aspect=16.f/9.f;
double tl_clock_prev_now{},tl_clock_anim_wall{};
float tl_clock_anim_base{-1.f},tl_clock_render_t{-1.f};
float advance_free_track_time(float anim_time,double now,bool paused,bool reset,float tempo,float duration){
    const double raw_dt=now-tl_clock_prev_now;
    tl_clock_prev_now=now;
    const float dt=float(raw_dt);
    if(reset||paused||tl_clock_anim_base<0.f||raw_dt<0.||raw_dt>.12||
       std::abs(anim_time-tl_clock_anim_base)>.25f||anim_time<tl_clock_anim_base-.05f){
        tl_clock_anim_base=tl_clock_render_t=std::clamp(anim_time,0.f,duration);
        tl_clock_anim_wall=now;
        return tl_clock_render_t;
    }
    const float next=tl_clock_render_t+dt*tempo;
    if(anim_time>tl_clock_anim_base){
        tl_clock_anim_base=anim_time;
        tl_clock_anim_wall=now;
    }
    const float age=float(std::clamp(now-tl_clock_anim_wall,0.,.035));
    const float target_t=tl_clock_anim_base+age*tempo;
    const float error=target_t-next;
    const float correction=std::clamp(error*(1.f-std::exp(-dt/.065f)),-dt*.25f,dt*.25f);
    const float limit=(std::min)(duration,tl_clock_anim_base+.035f*tempo);
    tl_clock_render_t=std::clamp(next+correction,tl_clock_render_t,limit);
    return tl_clock_render_t;
}
void publish_stage_cam_snapshot(uint64_t generation,const wuwa_live_timeline::StageCameraPose& sc,uint8_t source,const wuwa_live_timeline::StageCameraPose* base=nullptr){
    wuwa_live_dance::LiveStageCamera lc{};
    lc.generation=generation;
    lc.eye[0]=sc.eye.x;lc.eye[1]=sc.eye.y;lc.eye[2]=sc.eye.z;
    lc.dir[0]=sc.dir.x;lc.dir[1]=sc.dir.y;lc.dir[2]=sc.dir.z;
    lc.pitch=sc.pitch;lc.yaw=sc.yaw;lc.roll=sc.roll;
    lc.hfov=sc.hfov;lc.focusDist=sc.focusDist;
    lc.source=source;lc.valid=true;
    if(base){lc.base=*base;lc.hasBase=true;}
    wuwa_live_dance::player.publish_live_stage_camera(lc);
}
// Stage 2A-r2: sync evaluated 5-axis timeline tongue to ActorStage::publish (zero C# changes, ~30 Hz on change).
void sync_timeline_tongue_to_stage(uint64_t now){
    static uint64_t nextTick{};
    static std::array<bool,wuwa_live_dance::max_cast> activeSlot{};
    static std::array<int,wuwa_live_dance::max_cast> lastStageSlot{-1,-1,-1,-1,-1,-1};
    static std::array<std::array<int,5>,wuwa_live_dance::max_cast> lastSent{};
    if(now<nextTick)return;
    nextTick=now+33;

    auto& dance=wuwa_live_dance::player;
    const auto ens=dance.ensemble.load();
    const auto editSnap=dance.timelineEdit.load(std::memory_order_acquire);
    const bool playing=ens&&dance.active.load();
    if(!playing){
        bool anyReset=false;
        for(int k=0;k<wuwa_live_dance::max_cast;++k)if(activeSlot[size_t(k)])anyReset=true;
        if(!anyReset)return;
        std::scoped_lock lock(wuwa_live_duo::desk.mutex);
        for(int k=0;k<wuwa_live_dance::max_cast;++k){
            if(!activeSlot[size_t(k)])continue;
            const int s=lastStageSlot[size_t(k)];
            if(s>=0&&s<wuwa_live_duo::ActorStage::max_actors&&wuwa_live_duo::desk.stage.actors[size_t(s)].model>=0){
                if(wuwa_live_duo::desk.stage.actors[size_t(s)].offsets.tongue!=std::array<int,5>{}){
                    wuwa_live_duo::desk.stage.actors[size_t(s)].offsets.tongue={};
                    wuwa_live_duo::desk.stage.publish(s);
                }
            }
            activeSlot[size_t(k)]=false;
            lastStageSlot[size_t(k)]=-1;
            lastSent[size_t(k)]={};
        }
        return;
    }

    const float t=dance.time.load();
    struct Pending { int stageSlot; std::array<int,5> val; };
    Pending updates[wuwa_live_dance::max_cast]{};
    int updateCount=0;
    for(int k=0;k<wuwa_live_dance::max_cast;++k){
        if(k>=ens->count){
            if(activeSlot[size_t(k)]){
                if(lastStageSlot[size_t(k)]>=0)updates[updateCount++]={lastStageSlot[size_t(k)],{}};
                activeSlot[size_t(k)]=false;
                lastStageSlot[size_t(k)]=-1;
                lastSent[size_t(k)]={};
            }
            continue;
        }
        const auto& mem=ens->members[size_t(k)];
        const int stageSlot=mem.stageSlot;
        std::array<int,5> want{};
        const bool hasEdit=stageSlot>=0&&stageSlot<wuwa_live_duo::ActorStage::max_actors&&
            wuwa_live_preview::model_supports_tongue(mem.model)&&
            editSnap!=nullptr&&editSnap->has_actor_tongue_edits(k);
        if(hasEdit){
            const float fTime=mem.clip?(std::min)(t,mem.clip->duration()):t;
            wuwa_live_timeline::eval_actor_tongue(editSnap.get(),k,fTime,want);
        }
        if(hasEdit){
            if(!activeSlot[size_t(k)]||lastStageSlot[size_t(k)]!=stageSlot||lastSent[size_t(k)]!=want){
                if(activeSlot[size_t(k)]&&lastStageSlot[size_t(k)]>=0&&lastStageSlot[size_t(k)]!=stageSlot)
                    updates[updateCount++]={lastStageSlot[size_t(k)],{}};
                updates[updateCount++]={stageSlot,want};
                activeSlot[size_t(k)]=true;
                lastStageSlot[size_t(k)]=stageSlot;
                lastSent[size_t(k)]=want;
            }
        }else if(activeSlot[size_t(k)]){
            if(lastStageSlot[size_t(k)]>=0)updates[updateCount++]={lastStageSlot[size_t(k)],{}};
            activeSlot[size_t(k)]=false;
            lastStageSlot[size_t(k)]=-1;
            lastSent[size_t(k)]={};
        }
    }
    if(updateCount>0){
        std::scoped_lock lock(wuwa_live_duo::desk.mutex);
        for(int i=0;i<updateCount;++i){
            const int s=updates[i].stageSlot;
            if(s<0||s>=wuwa_live_duo::ActorStage::max_actors)continue;
            if(wuwa_live_duo::desk.stage.actors[size_t(s)].model<0)continue;
            if(wuwa_live_duo::desk.stage.actors[size_t(s)].offsets.tongue!=updates[i].val){
                wuwa_live_duo::desk.stage.actors[size_t(s)].offsets.tongue=updates[i].val;
                wuwa_live_duo::desk.stage.publish(s);
            }
        }
    }
}
double camera_seconds(){
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void note_submission(int applied){
    last_submission=GetTickCount64();
    ++view_samples;
    if(!applied)++view_misses;
}
// Ported directly from WuWaCamera BodyLookPolicy::model_eye_forward():
// advances forward along a zero-lag pitch-and-FOV-coupled cervical arc when looking down
// so the neck cut rim stays strictly below the bottom frustum edge!
float pov_neck_arc_extra_fwd(float pitch_deg, float hfov_deg, float aspect) noexcept {
    constexpr float deg_to_rad = 0.017453292519943295f;
    constexpr float neck_safe_fwd = 6.2f;
    constexpr float knee = 2.0f;
    constexpr float z_pos = 8.5f, z_neg = 10.5f;
    const float fov = std::isfinite(hfov_deg) ? std::clamp(hfov_deg, 50.f, 125.f) : 86.f;
    const float asp = std::isfinite(aspect) ? std::clamp(aspect, 1.25f, 2.6f) : (16.f / 9.f);
    const float v_half = std::atan(std::tan(fov * 0.5f * deg_to_rad) / asp);
    const float pitch_rad = std::clamp(pitch_deg, -80.f, 80.f) * deg_to_rad;
    const float alpha = v_half - pitch_rad;
    if (alpha <= 0.20f) return 0.f;
    const float sin_a = std::sin(alpha);
    const float cot_a = sin_a > 1e-4f ? (std::cos(alpha) / sin_a) : 0.f;
    const float reach = cot_a >= 0.f ? (z_pos * cot_a) : (z_neg * cot_a);
    const float needed = neck_safe_fwd - reach;
    const float h = (std::max)(knee - std::abs(needed), 0.f) / knee;
    const float smooth_n = (std::max)(needed, 0.f) + h * h * knee * 0.25f;
    return std::clamp(smooth_n, 0.f, 11.0f);
}

void update_interaction_view(const WuWaCameraSnapshotV1& snapshot){
    using namespace wuwa_live_duo;
    auto& view=interaction_view;
    const bool waiting=wuwa_live_dance::player.active.load()&&!wuwa_live_dance::player.tick.load();
    const bool fp=!waiting&&(submit_view||submit_view_v4)&&snapshot.valid&&snapshot.pawn&&!snapshot.idle_cinema_active;
    const int side=view.choice.load();
    int applied=0;
    auto& duo=wuwa_live_native_bones::duo_pose;
    const int dir_mode=wuwa_live_dance::stageDirectorMode.load();
    auto& dance=wuwa_live_dance::player;
    const auto editSnap=dance.timelineEdit.load(std::memory_order_acquire);
    const bool hasCamTrack=editSnap&&editSnap->has_camera_edits();
    bool releaseImmediately=false;

    // Priority 1: First-Person POV ALWAYS wins over Timeline Camera, Smart Director, VMD Camera, and Free Camera.
    if(fp&&side>=1&&side<=wuwa_live_dance::max_cast&&duo.player.load()&&
       (side==1||(side==2?duo.partner.load():duo.castMesh[side-1].load()))){
        wuwa_live_native_bones::DuoPose::Eye eye{};
        wuwa_live_native_bones::CrossRigs rigs{};
        wuwa_live_native_bones::CrossRig extraRig{};
        const auto now=GetTickCount64();
        const bool rigOk=(side<=2)||(duo.castRig[side-1].read(extraRig)&&extraRig.mesh==duo.castMesh[side-1].load());
        if(rigOk&&duo.eyes[side-1].read(eye)&&eye.tick<=now&&now-eye.tick<220&&
           duo.rigs.read(rigs)&&eye.generation==rigs.generation){
            bool active;
            {
                std::scoped_lock lock(desk.mutex);
                active=!desk.enabled&&desk.stage.hand;
            }
            if(active){
                stage_director.reset();
                timeline_cam.reset();
                const bool performing=dance.active.load()&&dance.generation.load()==eye.generation;
                // The track camera also uses side 1, and WuWaCamera's InteractionView ABI accepts side 1 or 2.
                // Clear on subject change so the new performer's head waits for fresh host confirmation.
                if(dance_follow.mode==3||(last_pov_side!=0&&last_pov_side!=side))
                    (submit_view_v4?submit_view_v4:submit_view)(0,0,0,0,nullptr);
                bool pov_cut=dance_follow.mode==3||last_pov_side!=side||last_cam_gen!=eye.generation;
                last_pov_side=side;last_cam_gen=eye.generation;
                const int host_choice=(side&1)?1:2;
                if(submit_view_v4){
                    // Keep dance tracking on the render clock even if one pose read misses.
                    const float pov_hfov=performing?dance.povFov.load():86.f;
                    const double now_sec=camera_seconds();
                    float raw_eye[5]{eye.pose[0],eye.pose[1],eye.pose[2],eye.pose[3],eye.pose[4]};
                    float pov_time=float(now*.001);
                    const auto& rig=(side==1)?rigs.source:(side==2?rigs.target:extraRig);
                    const float size=std::clamp(wuwa_live_native_bones::handhold::arm(rig,1)/55.f,.8f,1.2f);
                    if(performing){
                        if(dance.recenter.exchange(false))pov_cut=true;
                        raw_eye[0]=eye.head.x;raw_eye[1]=eye.head.y;raw_eye[2]=eye.head.z;
                        pov_time=dance.time.load();
                        auto ens=dance.ensemble.load();
                        std::shared_ptr<const wuwa_live_dance::Clip> clip;
                        int clipSide=side-1;
                        int groupLead=0;
                        bool ownStage=dance.keepStagePlacement.load();
                        if(ens&&side-1<ens->count&&ens->members[side-1].clip){
                            const auto& mem=ens->members[side-1];
                            clip=mem.clip;
                            clipSide=mem.clipSide;
                            groupLead=mem.groupLead;
                            ownStage=ownStage||mem.ownStage;
                        }else if(side<=2){
                            clip=dance.active.load();
                        }
                        wuwa_live_native_bones::choreography::Frame dframe{};
                        if(clip&&duo.hands.read(dframe)&&dframe.kind==Duet&&dframe.generation==eye.generation&&now<=dframe.tick+220){
                            wuwa_live_native_bones::DuoPose::CastWorlds cw{};
                            if(duo.ensembleWorlds.read(cw)&&cw.generation==dframe.generation){
                                dframe.world[0]=cw.world[groupLead];
                                dframe.world[1]=cw.world[side-1];
                            }
                            pov_cut=pov_cut||dframe.time<last_cam_time||dframe.time-last_cam_time>.15f;
                            last_cam_time=dframe.time;
                            const float render_t=(std::min)(dance_follow.pov_eval_time(dframe.time,now_sec,dance.paused.load(),pov_cut,dance.tempo.load()),clip->duration());
                            pov_time=render_t;
                            const auto forward=wuwa_live_pose::cross(wuwa_live_native_bones::handhold::lateral(rig),wuwa_live_pose::axes[2]);
                            clip->dance_view(dframe,clipSide,forward,rig.reference[7].rotation,rig.reference[5].rotation,render_t,raw_eye,ownStage,side-1);
                        }
                    }
                    float look_pit=snapshot.valid?snapshot.camera_rot[0]:raw_eye[3];
                    float look_yaw=snapshot.valid?snapshot.camera_rot[1]:raw_eye[4];
                    float pose7[7]{raw_eye[0],raw_eye[1],raw_eye[2],raw_eye[3],raw_eye[4],0.f,pov_hfov};
                    const float* world_origin=snapshot.valid?snapshot.character_root:nullptr;
                    if(performing){
                        const float previous_yaw=dance_follow.value[4],previous_pitch=dance_follow.value[3];
                        dance_follow.filter_pov_smooth(pose7,look_pit,look_yaw,world_origin,eye.generation,10+side,pov_time,now_sec,pov_cut);
                        const float yaw_offset=pov_cut?0.f:std::clamp(std::remainder(snapshot.camera_rot[1]-previous_yaw,360.f),-80.f,80.f);
                        const float pitch_offset=pov_cut?0.f:std::clamp(std::remainder(snapshot.camera_rot[0]-previous_pitch,360.f),-60.f,60.f);
                        dance_follow.place_eye(pose7,eye.skull,eye.neck,size,pose7[3]+pitch_offset,pose7[4]+yaw_offset,render_aspect);
                        const int flags=1|4|16|32|(pov_cut?8:0); // kFlagHeadFollow|kFlagRenderSpace|kFlagDirect|kFlagWideDistance|optional kFlagCut
                        applied=submit_view_v4(eye.generation,snapshot.pawn,host_choice,flags,pose7)?side:0;
                    }else{
                        // Non-dance interactions use camera-side interpolation.
                        // let WuWaCamera's native 180Hz kFlagComfort smoothly interpolate without kFlagDirect staircase jitter!
                        dance_follow.filter_pov_smooth(pose7,look_pit,look_yaw,world_origin,eye.generation,10+side,pov_time,now_sec,pov_cut);
                        pose7[0]=raw_eye[0];pose7[1]=raw_eye[1];pose7[2]=raw_eye[2];
                        pose7[3]=raw_eye[3];pose7[4]=raw_eye[4];
                        const float extra_fwd=(std::min)(pov_neck_arc_extra_fwd(look_pit,pov_hfov,render_aspect),4.5f);
                        const float yrad=look_yaw*0.017453292519943295f;
                        pose7[0]+=std::cos(yrad)*extra_fwd;
                        pose7[1]+=std::sin(yrad)*extra_fwd;
                        const int flags=1|2|4|32|(pov_cut?8:0); // kFlagHeadFollow|kFlagComfort|kFlagRenderSpace|kFlagWideDistance|optional kFlagCut
                        applied=submit_view_v4(eye.generation,snapshot.pawn,host_choice,flags,pose7)?side:0;
                    }
                }else{
                    (void)performing;
                    applied=submit_view(eye.generation,snapshot.pawn,host_choice,7,eye.pose)?side:0;
                }
                view.generation.store(eye.generation);
                if(applied)view.confirmed.store(now);
                view_sent=true;
                view.applied.store(applied);
                note_submission(applied);
                return;
            }
        }
    }

    // Priorities 2..5 during MMD playback:
    //   2. Timeline Camera Track (effectiveWeight > 0, even in Free Camera / Smart Director / songs without VMD camera)
    //   3. Smart Director (stageDirectorMode != 0)
    //   4. Original VMD Camera (player.camera && !clip->camera.empty())
    //   5. Free Camera
    if(fp&&duo.player.load()){
        auto clip=dance.active.load();
        wuwa_live_native_bones::choreography::Frame frame{};
        const auto now=GetTickCount64();
        if(clip&&duo.hands.read(frame)&&frame.kind==Duet&&frame.generation==dance.generation.load()&&
           now<=frame.tick+120){
            const bool hasDirector=dir_mode!=0&&!((dir_mode==4||dir_mode==6)&&(hasCamTrack||duo.observingStage.load())&&dance.camera.load()&&!clip->camera.empty());
            const bool hasVmdCam=dance.camera.load()&&!clip->camera.empty();
            const auto& origin=frame.world[0];
            const auto stageQ=origin.rotation*clip->parts[0].basis;

            if(!hasCamTrack&&!hasDirector&&!hasVmdCam){
                stage_director.reset();
                timeline_cam.reset();
                const float freePose7[7]{
                    snapshot.camera_pos[0],snapshot.camera_pos[1],snapshot.camera_pos[2],
                    snapshot.camera_rot[0],snapshot.camera_rot[1],snapshot.camera_rot[2],
                    std::clamp(snapshot.fov,16.f,120.f)
                };
                const auto freeStage=wuwa_live_timeline::world_pose7_to_stage_camera(
                    freePose7,origin.x,origin.y,origin.z,stageQ,260.f);
                publish_stage_cam_snapshot(frame.generation,freeStage,1);
            }else if(submit_view_v4){
                const double now_sec=camera_seconds();
                const double cam_dt=dance_follow.previous>0.?now_sec-dance_follow.previous:0.;
                const bool session_reset=dance_follow.mode!=3||last_cam_gen!=frame.generation||last_cam_time<0.f;
                const float render_t=hasVmdCam
                    ?dance_follow.track_eval_time(frame.time,now_sec,dance.paused.load(),session_reset,dance.tempo.load(),*clip)
                    :advance_free_track_time(frame.time,now_sec,dance.paused.load(),session_reset,dance.tempo.load(),clip->duration());

                // Fast path: full-weight Absolute timeline camera bypasses global offset/zoom/camFramingMode/wideFraming & 45ms smoothing!
                wuwa_live_timeline::StageCameraPose defaultBase{};
                wuwa_live_timeline::CameraEvalResult probeRes{};
                if(hasCamTrack&&wuwa_live_timeline::eval_timeline_camera(editSnap.get(),render_t,defaultBase,probeRes)&&probeRes.fullAbsolute){
                    stage_director.reset();
                    wuwa_live_timeline::CameraEvalResult camRes{};
                    bool forceCut=false;
                    timeline_cam.evaluate(editSnap.get(),frame.generation,render_t,defaultBase,false,false,camRes,forceCut);
                    float pose7[7]{};
                    wuwa_live_timeline::stage_camera_to_world_pose7(camRes.pose,origin.x,origin.y,origin.z,stageQ,pose7);
                    last_cam_gen=frame.generation;last_cam_time=render_t;
                    dance_follow.mode=3;dance_follow.generation=frame.generation;dance_follow.previous=now_sec;dance_follow.clock=render_t;
                    wuwa_live_dance::opticsLiveFocusDist.store(std::clamp(camRes.pose.focusDist,45.f,1500.f));
                    publish_stage_cam_snapshot(frame.generation,camRes.pose,4);
                    const int flags=4|16|32|(forceCut?8:0);
                    view.applied.store(submit_view_v4(frame.generation,snapshot.pawn,1,flags,pose7)?3:0);
                    note_submission(view.applied.load());
                    view_sent=true;return;
                }

                // Evaluate underlying camera source: 3. Smart Director -> 4. Original VMD Camera -> 5. Free Camera
                float basePose7[7]{};
                bool baseCut=false;
                float baseFocusDist=260.f;
                uint8_t baseSource=1; // 1=free, 2=vmd, 3=director

                if(hasDirector){
                    const auto ens=dance.ensemble.load();
                    const int castN=std::clamp(ens?ens->count:clip->sides(),1,wuwa_live_dance::max_cast);
                    wuwa_live_native_bones::DuoPose::CastWorlds cw{};
                    const bool hasCw=duo.ensembleWorlds.read(cw)&&cw.generation==frame.generation;
                    wuwa_live_pose::V3 fallbackFront=wuwa_live_pose::rotate(stageQ,wuwa_live_pose::V3{1.f,0.f,0.f});
                    fallbackFront.z=0.f;
                    fallbackFront=wuwa_live_pose::length(fallbackFront)>1e-4f?wuwa_live_pose::unit(fallbackFront):wuwa_live_pose::V3{1.f,0.f,0.f};
                    wuwa_live_pose::V3 fallbackRight=wuwa_live_pose::cross(wuwa_live_pose::V3{0.f,0.f,1.f},fallbackFront);
                    fallbackRight.z=0.f;
                    fallbackRight=wuwa_live_pose::length(fallbackRight)>1e-4f?wuwa_live_pose::unit(fallbackRight):wuwa_live_pose::V3{0.f,1.f,0.f};

                    wuwa_live_dance::LiveActorFrame liveActors[wuwa_live_dance::max_cast]{};
                    for(int k=0;k<castN;++k){
                        wuwa_live_native_bones::DuoPose::LiveBody lb{};
                        if(duo.liveBodies[k].read(lb)&&lb.generation==frame.generation&&now<=lb.tick+250){
                            liveActors[k].pelvis=lb.pelvis;
                            liveActors[k].chest=lb.chest;
                            liveActors[k].head=lb.head;
                            liveActors[k].leftHand=lb.leftHand;
                            liveActors[k].rightHand=lb.rightHand;
                            liveActors[k].feetZ=lb.feetZ;
                            liveActors[k].stageFront=lb.stageFront;
                            liveActors[k].stageRight=lb.stageRight;
                            liveActors[k].liveFront=lb.liveFront;
                        }else{
                            const auto& w=hasCw?cw.world[k]:(k<2?frame.world[k]:frame.world[0]);
                            const wuwa_live_pose::V3 base{float(w.x),float(w.y),float(w.z)};
                            liveActors[k].pelvis={base.x,base.y,base.z+88.f};
                            liveActors[k].chest={base.x,base.y,base.z+120.f};
                            liveActors[k].head={base.x,base.y,base.z+148.f};
                            liveActors[k].leftHand={base.x,base.y,base.z+100.f};
                            liveActors[k].rightHand={base.x,base.y,base.z+100.f};
                            liveActors[k].feetZ=base.z;
                            liveActors[k].stageFront=fallbackFront;
                            liveActors[k].stageRight=fallbackRight;
                            liveActors[k].liveFront=fallbackFront;
                        }
                    }
                    const float musicT=(std::max)(0.f,dance.time.load()-dance.audio_delay.load());
                    const char* pcmPtr=clip->has_music&&!clip->pcm.empty()?clip->pcm.data():nullptr;
                    const size_t pcmLen=pcmPtr?clip->pcm.size():0;
                    const auto programs=dance.shotPlan.load();
                    const auto* plan=programs?&programs->cinema:nullptr;
                    const auto* mv=programs?&programs->mv:nullptr;
                    static std::weak_ptr<const wuwa_live_dance::cinematography::Programs> loggedProgram;
                    static int loggedMode=0;
                    if((dir_mode==4||dir_mode==6)&&plan&&(loggedMode!=dir_mode||loggedProgram.lock()!=programs)){
                        loggedProgram=programs;loggedMode=dir_mode;
                        const size_t shots=dir_mode==6?mv->cues.size():plan->cues.size();
                        char summary[160]{};
                        std::snprintf(summary,sizeof summary,"AUTO_DIRECTOR style=%s actors=%d shots=%zu beat_ms=%.0f fallback=%d",dir_mode==6?"MMD":"Cinema",castN,shots,(dir_mode==6?mv->period:plan->period)*1000,shots==0?1:0);
                        wuwa_live_bridge::bridge.log_lifecycle(summary);
                    }
                    stage_director.evaluate(frame.generation,now_sec,dance.paused.load(),liveActors,castN,render_aspect,
                        pcmPtr,pcmLen,clip->rate,musicT,basePose7,baseCut,baseFocusDist,plan,mv);
                    dance_follow.mode=3;dance_follow.generation=frame.generation;dance_follow.previous=now_sec;dance_follow.clock=render_t;
                    baseSource=3;
                }else if(hasVmdCam){
                    stage_director.reset();
                    const bool frame_cut=session_reset||std::abs(render_t-last_cam_time)>.18f||
                        clip->is_cut_transition(last_cam_time,render_t);
                    const auto ts=clip->sample(render_t);
                    wuwa_live_pose::V3 faces[2]{};
                    for(int s=0;s<clip->sides();++s){
                        const auto clip_eye=clip->head_eye_stage(s,ts,stageQ);
                        wuwa_live_native_bones::DuoPose::CameraFace sample{};
                        const bool ok=duo.faces[s].read(sample)&&sample.generation==frame.generation&&
                            sample.tick<=frame.tick&&frame.tick-sample.tick<=100&&
                            std::abs(sample.time-frame.time)<=.1f&&!clip->is_cut_transition(sample.time,render_t);
                        faces[s]=dance_follow.blend_live_face(s,clip_eye,ok?&sample.center:nullptr,cam_dt,frame_cut);
                    }
                    float raw7[7]{};
                    wuwa_live_dance::Clip::FramingDelta delta{};
                    bool is_cut=false;
                    clip->view_v4(frame,basePose7,render_aspect,is_cut,faces,render_t,&delta,raw7);
                    (void)is_cut;
                    dance_follow.compose_track_v4(basePose7,raw7,delta,frame.generation,render_t,now_sec,frame_cut);
                    const wuwa_live_pose::V3 fWorld{float(origin.x)+faces[0].x,float(origin.y)+faces[0].y,float(origin.z)+faces[0].z};
                    const wuwa_live_pose::V3 cPos{basePose7[0],basePose7[1],basePose7[2]};
                    baseFocusDist=std::clamp(wuwa_live_pose::length(fWorld-cPos),45.f,1500.f);
                    baseCut=frame_cut;
                    baseSource=2;
                }else{
                    // Underlying source is Free Camera: freeze pre-takeover snapshot ONCE (never accumulates!).
                    stage_director.reset();
                    const float snapPose7[7]{
                        snapshot.camera_pos[0],snapshot.camera_pos[1],snapshot.camera_pos[2],
                        snapshot.camera_rot[0],snapshot.camera_rot[1],snapshot.camera_rot[2],
                        std::clamp(snapshot.fov,16.f,120.f)
                    };
                    timeline_cam.ensure_free_base(frame.generation,snapPose7);
                    for(int i=0;i<7;++i)basePose7[i]=timeline_cam.freeBasePose7[i];
                    const wuwa_live_pose::V3 fWorld{float(origin.x),float(origin.y),float(origin.z)+120.f};
                    const wuwa_live_pose::V3 cPos{basePose7[0],basePose7[1],basePose7[2]};
                    baseFocusDist=std::clamp(wuwa_live_pose::length(fWorld-cPos),45.f,1500.f);
                    baseCut=false;
                    baseSource=1;
                }

                const auto baseStage=wuwa_live_timeline::world_pose7_to_stage_camera(
                    basePose7,origin.x,origin.y,origin.z,stageQ,baseFocusDist);

                if(hasCamTrack){
                    wuwa_live_timeline::CameraEvalResult camRes{};
                    bool forceCut=false;
                    if(timeline_cam.evaluate(editSnap.get(),frame.generation,render_t,baseStage,baseCut,baseSource==1,camRes,forceCut)){
                        float pose7[7]{};
                        wuwa_live_timeline::stage_camera_to_world_pose7(camRes.pose,origin.x,origin.y,origin.z,stageQ,pose7);
                        last_cam_gen=frame.generation;last_cam_time=render_t;
                        dance_follow.mode=3;
                        wuwa_live_dance::opticsLiveFocusDist.store(std::clamp(camRes.pose.focusDist,45.f,1500.f));
                        publish_stage_cam_snapshot(frame.generation,camRes.pose,4,&baseStage);
                        const int flags=4|16|32|(forceCut?8:0);
                        view.applied.store(submit_view_v4(frame.generation,snapshot.pawn,1,flags,pose7)?3:0);
                        note_submission(view.applied.load());
                        view_sent=true;return;
                    }
                }else{
                    timeline_cam.reset();
                }

                if(baseSource==3||baseSource==2){
                    last_cam_gen=frame.generation;last_cam_time=render_t;
                    wuwa_live_dance::opticsLiveFocusDist.store(baseFocusDist);
                    publish_stage_cam_snapshot(frame.generation,baseStage,baseSource);
                    const int flags=4|16|32|(baseCut?8:0);
                    view.applied.store(submit_view_v4(frame.generation,snapshot.pawn,1,flags,basePose7)?3:0);
                    note_submission(view.applied.load());
                    view_sent=true;return;
                }
                // Handoff back to Free Camera (e.g. camera track blendWeight == 0): release view immediately!
                const float liveFree7[7]{
                    snapshot.camera_pos[0],snapshot.camera_pos[1],snapshot.camera_pos[2],
                    snapshot.camera_rot[0],snapshot.camera_rot[1],snapshot.camera_rot[2],
                    std::clamp(snapshot.fov,16.f,120.f)
                };
                publish_stage_cam_snapshot(frame.generation,
                    wuwa_live_timeline::world_pose7_to_stage_camera(liveFree7,origin.x,origin.y,origin.z,stageQ,260.f),1);
                releaseImmediately=true;
            }else if(hasVmdCam){
                float pose[5]{};
                float tangent=.36397023f;
                if(snapshot.fov>=20&&snapshot.fov<=125)
                    tangent=std::tan(snapshot.fov*.00872664626f)/render_aspect;
                clip->view(frame,pose,tangent);
                // Fallback V3 only: preserve aim height instead of shrinking toward origin.
                const float radius=std::hypot(pose[0],pose[1]);
                if(radius>690.f){pose[0]*=690.f/radius;pose[1]*=690.f/radius;}
                const auto ts=clip->sample(frame.time);
                dance_follow.filter(pose,frame.generation,3,frame.time,camera_seconds(),clip->is_camera_cut(ts.i,ts.j));
                view.applied.store(submit_view(frame.generation,snapshot.pawn,1,4,pose)?3:0);
                note_submission(view.applied.load());
                view_sent=true;return;
            }
        }
    }
    stage_director.reset();
    timeline_cam.reset();
    if(snapshot.valid){
        // Keep Auto-Focus DOF accurate in Free Camera & Studio photoshoots using real live head landmarks!
        wuwa_live_pose::V3 focusTarget{snapshot.character_root[0],snapshot.character_root[1],snapshot.character_root[2]+145.f};
        wuwa_live_native_bones::DuoPose::LiveBody lb0{};
        wuwa_live_native_bones::DuoPose::Eye eye0{};
        const auto nowTick=GetTickCount64();
        if(duo.liveBodies[0].read(lb0)&&nowTick<=lb0.tick+300)focusTarget=lb0.head;
        else if(duo.eyes[0].read(eye0)&&nowTick<=eye0.tick+300)focusTarget=eye0.head;
        const wuwa_live_pose::V3 camP{snapshot.camera_pos[0],snapshot.camera_pos[1],snapshot.camera_pos[2]};
        wuwa_live_dance::opticsLiveFocusDist.store(std::clamp(wuwa_live_pose::length(focusTarget-camP),45.f,1500.f));
    }
    if(view_sent&&(submit_view||submit_view_v4)){
        // A concurrent pose publication may miss one read. The host expires a view at 120 ms.
        if(!releaseImmediately&&!waiting&&snapshot.valid&&!snapshot.idle_cinema_active&&snapshot.pawn&&duo.player.load()&&
            (side||((dance.camera.load()||dir_mode!=0||hasCamTrack)&&dance.active.load()))&&
            GetTickCount64()-last_submission<150)return;
        (submit_view_v4?submit_view_v4:submit_view)(0,0,0,0,nullptr);++view_clears;
    }
    view_sent=false;
    dance_follow.mode=0;
    last_pov_side=0;
    view.applied.store(0);
}
const WuWaCameraExtensionHostV1* fused_host{};
HMODULE fused_module{};
using SettingsInputReady=int(__cdecl*)();
SettingsInputReady camera_input_ready{}; // Used only under fusion_mutex.
std::atomic<bool> camera_without_peer{false};

HMODULE own_module(const void* address) {
    HMODULE mod{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(address), &mod);
    return mod;
}

std::filesystem::path module_dir(HMODULE mod) {
    std::array<wchar_t, 32768> buf{};
    const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    if (!len || len >= buf.size()) return {};
    return std::filesystem::path(std::wstring(buf.data(), len)).parent_path();
}

bool load_rcdata(HMODULE mod, int res_id, const void*& out_data, size_t& out_size) {
    out_data = nullptr;
    out_size = 0;
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(res_id), MAKEINTRESOURCEW(10));
    if (!res) return false;
    HGLOBAL glob = LoadResource(mod, res);
    if (!glob) return false;
    out_data = LockResource(glob);
    out_size = static_cast<size_t>(SizeofResource(mod, res));
    return out_data != nullptr && out_size > 0;
}

bool target_process() {
    std::array<wchar_t, 32768> buf{};
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (!len || len >= buf.size()) return false;
    const auto name = std::filesystem::path(std::wstring(buf.data(), len)).filename().wstring();
    return _wcsicmp(name.c_str(), L"Client-Win64-Shipping.exe") == 0;
}

void log_info(const char* msg) {
    if (reshade_log_fn && self_module && msg) reshade_log_fn(self_module, 3, msg);
}

void retain_live_module(const char* reason) noexcept {
    HMODULE keep_alive{};
    const bool pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&retain_live_module), &keep_alive) != FALSE;
    unload_retained = true;
    log_info(reason);
    if (!pinned) log_info("WuWaLive: module pin failed during unload");
}

// Tab registration and a working input window have separate lifetimes.
// A V1-only Camera keeps the old behaviour. A newer Camera signals window loss.
void sync_panel_route(bool first) noexcept {
    const bool ready=!camera_input_ready || camera_input_ready()!=0;
    auto& fused=wuwa_live_state::bus.host_fused;
    if(fused.exchange(ready,std::memory_order_acq_rel)==ready&&!first)return;
    if(ready){
        wuwa_live_panel::controller.set_standalone_open(false);
        wuwa_live_f11::standalone_sync(nullptr,false,0,nullptr);
    }
    const char* reason=!camera_input_ready?"PANEL_ROUTE=MERGED reason=LEGACY_HOST_NO_READY_API":
        ready?"PANEL_ROUTE=MERGED reason=CAMERA_INPUT_READY":
              "PANEL_ROUTE=STANDALONE reason=CAMERA_INPUT_NOT_READY";
    log_info(reason);
    wuwa_live_bridge::bridge.log_lifecycle(reason);
}

void try_fuse_wuwa_camera() noexcept {
    std::scoped_lock lock(fusion_mutex);
    if (fused_host) { sync_panel_route(false); return; }
    HMODULE cam_mod{};
    if (!GetModuleHandleExW(0, L"WuWaCamera.addon64", &cam_mod)) {
        camera_without_peer.store(false, std::memory_order_release);
        return;
    }
    struct CameraReference {
        HMODULE module;
        ~CameraReference() { if (module) FreeLibrary(module); }
    } reference{cam_mod};

    auto* getter = reinterpret_cast<WuWaCameraGetExtensionHostV1Fn>(
        GetProcAddress(cam_mod, "WuWaCamera_GetExtensionHostV1"));
    const bool legacy = !getter;
    if (camera_without_peer.exchange(legacy, std::memory_order_acq_rel) != legacy && legacy)
        log_info("WuWaLive: CAMERA_NO_PEERHOST; F11 reserved for Camera, Live uses its INI hotkey (default F10)");
    if (!getter) return;
    const auto* host = getter();
    constexpr size_t base_host_v1 = offsetof(WuWaCameraExtensionHostV1, request_idle_cinema);
    if (!host || host->size < base_host_v1 ||
        host->abi_version != WUWACAMERA_EXT_ABI_VERSION ||
        !host->register_tab || !host->unregister_tab || !host->get_camera_snapshot) {
        return;
    }
    WuWaCameraExtensionTabV1 tab{};
    tab.size = sizeof(WuWaCameraExtensionTabV1);
    tab.abi_version = WUWACAMERA_EXT_ABI_VERSION;
    tab.id = "wuwa_live";
    tab.user_data = &wuwa_live_panel::controller;
    tab.get_tab_title = &wuwa_live_panel::Controller::get_tab_title;
    tab.render_tab = &wuwa_live_panel::Controller::render_tab_callback;
    tab.reset_tab = &wuwa_live_panel::Controller::reset_tab;
    if (host->register_tab(&tab)) {
        fused_host = host;
        submit_view=reinterpret_cast<SubmitInteractionView>(GetProcAddress(cam_mod,"WuWaCamera_InteractionViewV3"));
        submit_view_v4=reinterpret_cast<SubmitInteractionView>(GetProcAddress(cam_mod,"WuWaCamera_InteractionViewV4"));
        wuwa_live_duo::interaction_view.available.store(submit_view!=nullptr||submit_view_v4!=nullptr);
        wuwa_live_duo::interaction_view.v4.store(submit_view_v4!=nullptr);
        fused_module = std::exchange(reference.module, nullptr);
        camera_input_ready=reinterpret_cast<SettingsInputReady>(GetProcAddress(cam_mod,"WuWaCamera_SettingsInputReadyV1"));
        sync_panel_route(true);
    }
}

void poll_fused_camera_snapshot() noexcept {
    bool open=wuwa_live_f11::visible()||wuwa_live_f11::standalone_visible();
    wuwa_live_state::bus.live_canvas_visible.store(open);
    {
        std::scoped_lock lock(fusion_mutex);
        WuWaCameraSnapshotV1 snapshot{};
        snapshot.size=sizeof(snapshot);
        if(fused_host&&fused_host->get_camera_snapshot(&snapshot))open=open||snapshot.settings_open;
        const auto now=GetTickCount64();
        if((submit_view||submit_view_v4)&&now-last_view_frame>80)update_interaction_view(snapshot);
        static uint64_t reportAt{};
        if(now>=reportAt&&(view_samples||view_clears)){
            char line[160];
            sprintf_s(line,"INTERACTION_VIEW submitted=%u unconfirmed=%u clears=%u mode=%d fov=%.2f aspect=%.3f",
                view_samples,view_misses,view_clears,wuwa_live_duo::interaction_view.applied.load(),double(snapshot.fov),double(render_aspect));
            wuwa_live_bridge::bridge.log_lifecycle(line);
            view_samples=view_misses=view_clears=0;reportAt=now+3000;
        }
    }
    wuwa_live_state::bus.panel_visible.store(open);
    wuwa_live_appreciation::director.tick(GetTickCount64());
}

void unfuse_wuwa_camera() noexcept {
    std::scoped_lock lock(fusion_mutex);
    update_interaction_view({});
    submit_view=nullptr;
    submit_view_v4=nullptr;
    wuwa_live_duo::interaction_view.available.store(false);
    wuwa_live_duo::interaction_view.v4.store(false);
    if (fused_host) fused_host->unregister_tab("wuwa_live");
    camera_input_ready = nullptr;
    fused_host = nullptr;
    wuwa_live_state::bus.host_fused.store(false, std::memory_order_release);
    camera_without_peer.store(false, std::memory_order_release);
    if (const auto reference = std::exchange(fused_module, nullptr)) FreeLibrary(reference);
}

HWND find_game_window() noexcept {
    struct Search {
        DWORD pid;
        HWND preferred{};
        HWND fallback{};
    } ctx{GetCurrentProcessId()};
    EnumWindows([](HWND hwnd, LPARAM param) -> BOOL {
        auto& s = *reinterpret_cast<Search*>(param);
        DWORD wpid{};
        GetWindowThreadProcessId(hwnd, &wpid);
        if (wpid != s.pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
        wchar_t cls[64]{};
        if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) && wcscmp(cls, L"UnrealWindow") == 0) {
            s.preferred = hwnd;
            return FALSE;
        }
        RECT rc{};
        if (!s.fallback && GetClientRect(hwnd, &rc) && (rc.right - rc.left) >= 320 && (rc.bottom - rc.top) >= 240)
            s.fallback = hwnd;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.preferred ? ctx.preferred : ctx.fallback;
}

void poll_fallback_standalone_hotkeys(bool& prev_f11, bool& prev_toggle, bool& prev_esc) noexcept {
    if (overlay_registered || wuwa_live_state::bus.host_fused.load(std::memory_order_acquire)) {
        prev_f11 = prev_toggle = prev_esc = false;
        return;
    }
    auto& panel = wuwa_live_panel::controller;
    if (wuwa_live_f11::standalone_consume_close()) panel.set_standalone_open(false);
    const HWND game_hwnd = find_game_window();
    const bool focused = game_hwnd && GetForegroundWindow() == game_hwnd;
    const auto settings = wuwa_live_settings::store.get();
    const bool legacy_camera = camera_without_peer.load(std::memory_order_acquire);
    const auto toggle_vk = wuwa_live_bridge::live_ini_hotkey(static_cast<uint32_t>(settings.toggle_vk), legacy_camera);
    const bool f11_now = focused && !legacy_camera && (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    const bool toggle_now = focused && toggle_vk != VK_F11 && (GetAsyncKeyState(static_cast<int>(toggle_vk)) & 0x8000) != 0;
    const bool esc_now = focused && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if ((f11_now && !prev_f11) || (toggle_now && !prev_toggle)) {
        panel.toggle_standalone();
    } else if (panel.standalone_open() && esc_now && !prev_esc && !wuwa_live_state::mmd_picker_open.load()) {
        panel.set_standalone_open(false);
    }
    prev_f11 = f11_now;
    prev_toggle = toggle_now;
    prev_esc = esc_now;
    if (wuwa_live_state::bus.consume_start_appreciation()) panel.set_standalone_open(false);
    char hotkey_hint[32]{};
    const uint32_t hint_vk = legacy_camera ? toggle_vk : (toggle_vk != VK_F11 ? toggle_vk : VK_F11);
    if (hint_vk >= VK_F1 && hint_vk <= VK_F12) {
        std::snprintf(hotkey_hint, sizeof(hotkey_hint), "Esc / F%u", static_cast<unsigned>(hint_vk - VK_F1 + 1));
    } else {
        std::snprintf(hotkey_hint, sizeof(hotkey_hint), "Esc / %s", legacy_camera ? "F10" : "F11");
    }
    wuwa_live_f11::standalone_sync(game_hwnd, panel.standalone_open(), static_cast<uint32_t>(settings.language), hotkey_hint);
}

DWORD WINAPI worker_proc(LPVOID) {
    wuwa_live_preview::Loader loader;
    loader.readFile=[](const char* path,wuwa_live_preview::Receive receive,void* ctx){
        return wuwa_live_bridge::bridge.read_preview(path,reinterpret_cast<void*>(receive),ctx);
    };
    const uint64_t worker_start = GetTickCount64();
    uint64_t next_fuse_poll = 0;
    uint64_t next_bridge_poll = 0;
    bool prev_f11{}, prev_toggle{}, prev_esc{};
    while (!worker_stop.load(std::memory_order_acquire)) {
        const uint64_t now = GetTickCount64();
        if (now >= next_fuse_poll) {
            next_fuse_poll = now + 500;
            try_fuse_wuwa_camera();
        }
        // Delay heavy font/atlas preparation past ReShade's ~30ms startup dummy-device
        // teardown window so slower disks/AV scanners cannot trigger unload_retained.
        if (now >= worker_start + 1500 || wuwa_live_panel::controller.standalone_open() ||
            wuwa_live_state::bus.photo_panel_open.load(std::memory_order_acquire)) {
            wuwa_live_f11::prepare();
        }
        poll_fallback_standalone_hotkeys(prev_f11, prev_toggle, prev_esc);
        poll_fused_camera_snapshot();
        wuwa_live_mmd::service.poll();
        sync_timeline_tongue_to_stage(now);
        wuwa_live_dance::audio.update();
        static uint64_t nextClothReport{};
        if(now>=nextClothReport){
            nextClothReport=now+3000;
            for(int side=0;side<wuwa_live_dance::max_cast;++side){
                char row[512];
                if(wuwa_live_native_bones::duo_pose.cloth[side].report(side,row))
                    wuwa_live_bridge::bridge.log_lifecycle(row);
            }
        }
        // Keep the worker out of Mono during startup JIT. Opening either UI requests it once.
        if (now >= next_bridge_poll && (wuwa_live_panel::controller.host_requested() ||
                wuwa_live_state::bus.photo_panel_open.load(std::memory_order_acquire))) {
            if (!next_bridge_poll) wuwa_live_bridge::bridge.log_lifecycle("HOST_REQUESTED_BY_PANEL");
            next_bridge_poll = now + 1000;
            wuwa_live_bridge::bridge.poll_prepare();
        }
        loader.poll([](const char* msg){wuwa_live_bridge::bridge.log_lifecycle(msg);});
        wuwa_live_bridge::bridge.poll_native_bones();
        wuwa_live_preview::run_raster();
        wuwa_live_native_bones::studio.expire(now);
        LONG idle=0;
        WaitOnAddress(&wuwa_live_preview::wake_raster,&idle,sizeof(idle),16);
        InterlockedExchange(&wuwa_live_preview::wake_raster,0);
    }
    wuwa_live_mmd::service.shutdown();
    wuwa_live_dance::audio.close();
    wuwa_live_bridge::bridge.detach_worker_thread();
    return 0;
}

uint64_t avatar_texture(reshade::api::effect_runtime* runtime, bool standalone) {
    if (!runtime || !wuwa_live_panel::controller.needs_avatar_texture(standalone)) return 0;
    return avatar_atlases.get(runtime, runtime->get_device(), runtime->get_command_queue(), [] {
        const void* data{};
        size_t size{};
        if (!load_rcdata(self_module, RES_AVATAR_PNG, data, size)) return std::vector<BYTE>{};
        return wuwa_live_avatars::decode_png(data, static_cast<DWORD>(size));
    });
}

void draw_docked_overlay(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(overlay_mutex);
    if (!docked_registered || !imgui_function_table_instance()) return;
    if (wuwa_live_state::bus.host_fused.load(std::memory_order_acquire)) {
        const auto v = wuwa_live_settings::store.get();
        const bool zh = (v.language == 0 || v.language == 5);
        wuwa_live_standalone_ui::colored_text(
            zh ? "WuWaLive 已自动融合至 WuWaCamera F11 面板「角色演绎」页签。"
               : "WuWaLive is fused into WuWaCamera's F11 panel (Character tab).",
            wuwa_live_standalone_ui::Colors::accent);
        return;
    }
    wuwa_live_panel::controller.mark_dock_seen();
    wuwa_live_standalone_ui::draw_standalone_framed(false, avatar_texture(runtime, true));
}

void capture_overlay_input(reshade::api::effect_runtime* runtime) {
    runtime->block_input_next_frame();
    const auto* table = imgui_function_table_instance();
    if (table->SetNextFrameWantCaptureMouse) ImGui::SetNextFrameWantCaptureMouse(true);
    if (table->SetNextFrameWantCaptureKeyboard) ImGui::SetNextFrameWantCaptureKeyboard(true);
}

void draw_photo_mode_extension(reshade::api::effect_runtime* runtime, const wuwa_live_settings::Values& settings) {
    auto& bus = wuwa_live_state::bus;
    const auto st = bus.read_status();
    const HWND game_hwnd = static_cast<HWND>(runtime->get_hwnd());
    if (wuwa_live_f11::photo_panel_consume_close()) {
        bus.photo_panel_open.store(false, std::memory_order_release);
    }
    if (!settings.enabled || !st.in_world || !st.host_ready || st.faulted || !st.photo_mode_active) {
        bus.photo_panel_open.store(false, std::memory_order_release);
        wuwa_live_f11::photo_panel_sync(game_hwnd, false, static_cast<uint32_t>(settings.language));
        return;
    }

    const bool f11_open = wuwa_live_f11::visible();
    const bool ui_visible = !st.photo_ui_hidden && !f11_open;
    if (!ui_visible) {
        // Temporarily hide while Photo Mode HUD is hidden or snapping a photo, preserving open state.
        wuwa_live_f11::photo_panel_sync(game_hwnd, false, static_cast<uint32_t>(settings.language));
        return;
    }

    // Optional keyboard shortcut (configured live hotkey, default F10) to toggle inside Photo Mode.
    const uint32_t photo_vk = wuwa_live_bridge::live_ini_hotkey(static_cast<uint32_t>(settings.toggle_vk), true);
    if (photo_vk != VK_F11 && runtime->is_key_pressed(photo_vk)) {
        const bool next = !bus.photo_panel_open.load(std::memory_order_acquire);
        bus.photo_panel_open.store(next, std::memory_order_release);
    }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    if (disp.x < 320.f || disp.y < 240.f) return;
    const float scale = std::clamp(disp.y / 1080.f, 0.65f, 2.5f);
    // Align horizontally right next to the 7th official top-left Photo Mode icon (y = 4.25% of height).
    const float cx = (std::min)(848.f * scale, disp.x * 0.62f);
    const float cy = 46.f * scale;
    const float hit_half = 23.f * scale;
    static bool logged_icon_draw = false;
    if (!logged_icon_draw) {
        logged_icon_draw = true;
        char buf[160]{};
        std::snprintf(buf, sizeof(buf), "WuWaLive: PHOTO_ICON_DRAW disp=%.0fx%.0f cx=%.0f cy=%.0f scale=%.2f",
                      disp.x, disp.y, cx, cy, scale);
        log_info(buf);
    }

    bool hovered = false;
    bool clicked = false;
    static bool prev_lmb = false;
    static uint64_t last_toggle_ms = 0;
    if (game_hwnd && GetForegroundWindow() == game_hwnd) {
        POINT screen_pt{};
        RECT client_rc{};
        if (GetCursorPos(&screen_pt) && GetClientRect(game_hwnd, &client_rc) &&
            client_rc.right > client_rc.left && client_rc.bottom > client_rc.top &&
            WindowFromPoint(screen_pt) == game_hwnd) {
            POINT client_pt = screen_pt;
            if (ScreenToClient(game_hwnd, &client_pt)) {
                const float mx = static_cast<float>(client_pt.x) * (disp.x / static_cast<float>(client_rc.right - client_rc.left));
                const float my = static_cast<float>(client_pt.y) * (disp.y / static_cast<float>(client_rc.bottom - client_rc.top));
                hovered = (mx >= cx - hit_half && mx <= cx + hit_half && my >= cy - hit_half && my <= cy + hit_half);
            }
        }
        const bool lmb_now = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const uint64_t now_ms = GetTickCount64();
        if (hovered && lmb_now && !prev_lmb && now_ms - last_toggle_ms >= 180) {
            clicked = true;
            last_toggle_ms = now_ms;
        }
        prev_lmb = lmb_now;
    } else {
        prev_lmb = false;
    }

    // Never call capture_overlay_input / block_input_next_frame in Photo Mode:
    // the game must retain 100% native mouse, keyboard, camera, UI and gamepad control.
    if (clicked) {
        const bool next = !bus.photo_panel_open.load(std::memory_order_acquire);
        bus.photo_panel_open.store(next, std::memory_order_release);
    }

    const bool open = bus.photo_panel_open.load(std::memory_order_acquire);
    wuwa_live_f11::photo_panel_sync(game_hwnd, open, static_cast<uint32_t>(settings.language));

    auto* draw = ImGui::GetForegroundDrawList();
    if (!draw) return;

    // Subtle hairline separator beside the official Photo Mode icons.
    const float div_x = cx - 38.f * scale;
    draw->AddLine(ImVec2(div_x, cy - 9.f * scale), ImVec2(div_x, cy + 9.f * scale), IM_COL32(255, 255, 255, 58), (std::max)(1.f, 1.f * scale));

    // Backdrop only when active or hovered, keeping unselected state clean monochrome like native icons.
    const ImVec2 box_min(cx - 20.f * scale, cy - 18.f * scale);
    const ImVec2 box_max(cx + 20.f * scale, cy + 18.f * scale);
    if (open) {
        draw->AddRectFilled(box_min, box_max, IM_COL32(18, 22, 30, 214), 7.f * scale);
        draw->AddRect(box_min, box_max, IM_COL32(226, 204, 140, 232), 7.f * scale, 0, (std::max)(1.2f, 1.4f * scale));
    } else if (hovered) {
        draw->AddRectFilled(box_min, box_max, IM_COL32(20, 24, 34, 142), 7.f * scale);
        draw->AddRect(box_min, box_max, IM_COL32(226, 204, 140, 165), 7.f * scale, 0, (std::max)(1.f, 1.2f * scale));
    }

    const ImU32 shadow = IM_COL32(0, 0, 0, 128);
    const ImU32 glyph = open ? IM_COL32(236, 216, 154, 255) : IM_COL32(244, 247, 251, hovered ? 255 : 238);
    const ImU32 star_col = (open || hovered || st.playing) ? IM_COL32(236, 216, 154, 255) : glyph;
    const float stroke = (std::max)(1.6f, 2.0f * scale);

    auto draw_glyph = [&](float ox, float oy, ImU32 col, ImU32 star) {
        // Sleek rounded stage/motion frame.
        const ImVec2 f0(cx - 11.5f * scale + ox, cy - 8.5f * scale + oy);
        const ImVec2 f1(cx + 9.5f * scale + ox, cy + 9.5f * scale + oy);
        draw->AddRect(f0, f1, col, 4.0f * scale, 0, stroke);
        // Centered crisp play-action triangle inside the frame.
        const float px = cx - 1.0f * scale + ox;
        const float py = cy + 0.5f * scale + oy;
        draw->AddTriangleFilled(
            ImVec2(px - 3.6f * scale, py - 4.8f * scale),
            ImVec2(px - 3.6f * scale, py + 4.8f * scale),
            ImVec2(px + 5.2f * scale, py),
            col);
        // Signature 4-point Wuthering Waves resonance star perched on the top-right corner.
        const float sx = cx + 10.5f * scale + ox;
        const float sy = cy - 9.0f * scale + oy;
        const float ro = 6.2f * scale;
        const float ri = 2.0f * scale;
        draw->AddQuadFilled(ImVec2(sx, sy - ro), ImVec2(sx + ri, sy), ImVec2(sx, sy + ro), ImVec2(sx - ri, sy), star);
        draw->AddQuadFilled(ImVec2(sx - ro, sy), ImVec2(sx, sy - ri), ImVec2(sx + ro, sy), ImVec2(sx, sy + ri), star);
    };

    draw_glyph(1.2f * scale, 1.4f * scale, shadow, shadow);
    draw_glyph(0.f, 0.f, glyph, star_col);

    // Subtle champagne-gold active indicator dot when a WuWaLive motion is currently playing.
    if (st.playing) {
        draw->AddCircleFilled(ImVec2(cx + 14.5f * scale, cy + 12.5f * scale), 3.0f * scale, IM_COL32(226, 204, 140, 245), 12);
    }
}

void on_destroy_effect_runtime(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(overlay_mutex);
    avatar_atlases.destroy_runtime(runtime);
    wuwa_live_native_bones::studio.stop();
}

void on_destroy_device(reshade::api::device* device) {
    std::scoped_lock lock(overlay_mutex);
    avatar_atlases.destroy_device(device);
}

void draw_stage_guide(){
    auto& d=wuwa_live_duo::desk;
    const int origin=d.guide_origin.load();
    if(!origin||!wuwa_live_state::bus.panel_visible.load())return;
    wuwa_live_duo::OriginGuide guide;
    {
        std::scoped_lock lock(d.mutex);
        if(d.enabled||d.stage.origin!=origin||!d.stage.active()||d.guide.origin!=origin)return;
        guide=d.guide;
    }
    if(GetTickCount64()-guide.tick>120)return;
    const auto size=ImGui::GetIO().DisplaySize;
    const float scale=std::clamp(size.y/1080.f,.8f,2.f);
    const float x=guide.x*size.x,y=guide.y*size.y;
    auto* draw=ImGui::GetForegroundDrawList();
    constexpr auto gold=IM_COL32(255,216,143,255),shadow=IM_COL32(14,21,28,210);
    auto axis=[&](float sx,float sy,ImU32 color,const char* label){
        const float dx=sx*size.x-x,dy=sy*size.y-y;
        const float span=std::hypot(dx,dy);
        if(!std::isfinite(span)||span<18*scale)return;
        const float u=dx/span*scale,v=dy/span*scale;
        const ImVec2 a(x+13*u,y+13*v),b(x+dx,y+dy);
        draw->AddLine(a,b,shadow,5*scale);
        draw->AddLine(a,b,color,2*scale);
        draw->AddTriangleFilled(b,{b.x-9*u-4*v,b.y-9*v+4*u},{b.x-9*u+4*v,b.y-9*v-4*u},color);
        draw->AddText({b.x+5,b.y+1},shadow,label);
        draw->AddText({b.x+4,b.y},color,label);
    };
    axis(guide.right_x,guide.right_y,IM_COL32(255,139,125,255),"X 1m");
    axis(guide.ahead_x,guide.ahead_y,IM_COL32(113,239,178,255),"Y 1m");
    axis(guide.up_x,guide.up_y,IM_COL32(119,195,255,255),"Z 1m");
    draw->AddCircleFilled({x,y},15*scale,shadow,32);
    draw->AddCircle({x,y},13*scale,gold,32,2*scale);
    draw->AddCircleFilled({x,y},4*scale,gold,16);
}

void on_reshade_overlay(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(overlay_mutex);
    if (!overlay_registered || !imgui_function_table_instance() || !runtime) return;

    // Publish after the rendered frame instead of racing its multiple projection passes.
    {
        std::unique_lock guard(fusion_mutex,std::try_to_lock);
        if(guard&&(submit_view||submit_view_v4)&&fused_host){
            last_view_frame=GetTickCount64();
            const auto size=ImGui::GetIO().DisplaySize;
            if(size.y>0&&size.x>0)render_aspect=size.x/size.y;
            if(view_sent||wuwa_live_native_bones::duo_pose.player.load()||(wuwa_live_dance::performanceActive.load()&&wuwa_live_dance::opticsDofEnabled.load())){
                WuWaCameraSnapshotV1 snapshot{};
                snapshot.size=sizeof(snapshot);
                fused_host->get_camera_snapshot(&snapshot);
                update_interaction_view(snapshot);
            }
        }
    }
    draw_stage_guide();
    const auto cinema=wuwa_live_state::bus.read_camera();
    const bool performing=wuwa_live_dance::performanceActive.load();
    const int stageLb=performing?wuwa_live_dance::opticsLetterbox.load():0;
    float stageFade=performing?wuwa_live_dance::stageCutFade.load():0.f;
    if(performing&&(wuwa_live_dance::stageDirectorMode.load()==5||((wuwa_live_dance::stageDirectorMode.load()==4||wuwa_live_dance::stageDirectorMode.load()==6)&&wuwa_live_duo::interaction_view.applied.load()==3&&!wuwa_live_dance::player.timelineEdit.load()))&&!wuwa_live_dance::player.paused.load()&&!wuwa_live_dance::player.loop.load()){
        if(auto group=wuwa_live_dance::player.ensemble.load())
            stageFade=(std::max)(stageFade,std::clamp(1.f-(group->duration-wuwa_live_dance::player.time.load())/.5f,0.f,1.f));
    }
    const float activeLb=cinema.letterbox>0?cinema.letterbox:(stageLb>0?1.f:0.f);
    const float lbAspect=(cinema.letterbox>0||stageLb==1)?2.05f:2.39f;
    const float activeFade=(std::max)(cinema.idle_cinema_cut_fade,stageFade);
    if(activeLb>0||activeFade>0){
        const auto size=ImGui::GetIO().DisplaySize;auto* draw=ImGui::GetForegroundDrawList();
        const float bar=(std::max)(0.f,(size.y-size.x/lbAspect)*.5f)*std::clamp(activeLb,0.f,1.f);
        if(bar>0){draw->AddRectFilled(ImVec2(0,0),ImVec2(size.x,bar),IM_COL32(0,0,0,255));draw->AddRectFilled(ImVec2(0,size.y-bar),size,IM_COL32(0,0,0,255));}
        if(activeFade>0)draw->AddRectFilled(ImVec2(0,0),size,IM_COL32(0,0,0,static_cast<int>(std::clamp(activeFade,0.f,1.f)*255)));
    }

    auto& panel = wuwa_live_panel::controller;
    const auto settings = wuwa_live_settings::store.get();
    draw_photo_mode_extension(runtime, settings);
    const bool fused = wuwa_live_state::bus.host_fused.load(std::memory_order_acquire);
    const auto texture = avatar_texture(runtime, !fused && panel.standalone_open());
    const bool escape = runtime->is_key_pressed(VK_ESCAPE);
    const bool library_overlay = panel.draw_library_overlays(texture, escape);
    if (library_overlay) capture_overlay_input(runtime);
    if (fused) {
        // Camera polls only the primary button. Route the other gestures to Live.
        if(wuwa_live_f11::visible()){
            uint32_t x{},y{};int16_t wheel{};
            runtime->get_mouse_cursor_position(&x,&y,&wheel);
            // ReShade input.cpp maps button 0=VK_LBUTTON, 1=VK_RBUTTON, 2=VK_MBUTTON (header doc had 1/2 swapped).
            const bool right=runtime->is_mouse_button_down(1)||runtime->is_key_down(VK_RBUTTON)||(GetAsyncKeyState(VK_RBUTTON)&0x8000);
            const bool middle=runtime->is_mouse_button_down(2)||runtime->is_key_down(VK_MBUTTON)||(GetAsyncKeyState(VK_MBUTTON)&0x8000);
            wuwa_live_f11::forward_pointer(static_cast<HWND>(runtime->get_hwnd()),right,wheel,middle);
        }
        panel.set_standalone_open(false);
        wuwa_live_f11::standalone_sync(nullptr, false, 0, nullptr);
        return;
    }

    if (wuwa_live_f11::standalone_consume_close()) {
        panel.set_standalone_open(false);
    }

    const bool legacy_camera = camera_without_peer.load(std::memory_order_acquire);
    const auto toggle_vk = wuwa_live_bridge::live_ini_hotkey(static_cast<uint32_t>(settings.toggle_vk), legacy_camera);
    if ((!legacy_camera && runtime->is_key_pressed(VK_F11)) ||
        (toggle_vk != VK_F11 && runtime->is_key_pressed(toggle_vk))) {
        wuwa_live_panel::controller.toggle_standalone();
    } else if (panel.standalone_open() && escape && !library_overlay && !wuwa_live_state::mmd_picker_open.load()) {
        wuwa_live_panel::controller.set_standalone_open(false);
    }
    if(wuwa_live_state::bus.consume_start_appreciation())panel.set_standalone_open(false);

    char hotkey_hint[32]{};
    const uint32_t hint_vk = legacy_camera ? toggle_vk : (toggle_vk != VK_F11 ? toggle_vk : VK_F11);
    if (hint_vk >= VK_F1 && hint_vk <= VK_F12) {
        std::snprintf(hotkey_hint, sizeof(hotkey_hint), "Esc / F%u", static_cast<unsigned>(hint_vk - VK_F1 + 1));
    } else {
        std::snprintf(hotkey_hint, sizeof(hotkey_hint), "Esc / %s", legacy_camera ? "F10" : "F11");
    }
    const bool native_standalone = wuwa_live_f11::standalone_sync(
        static_cast<HWND>(runtime->get_hwnd()),
        panel.standalone_open(),
        static_cast<uint32_t>(settings.language),
        hotkey_hint);

    const bool dock_active = wuwa_live_panel::controller.consume_dock_seen();
    if (native_standalone || !wuwa_live_panel::controller.standalone_open()) {
        if (dock_active) capture_overlay_input(runtime);
        return;
    }

    const auto& io = ImGui::GetIO();
    const float w = (std::min)(760.f,io.DisplaySize.x-32.f);
    const float x = (std::max)(16.0f, (io.DisplaySize.x - w) * 0.5f);
    const float y = (std::max)(24.0f, (io.DisplaySize.y - 560.0f) * 0.35f);
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(w,(std::min)(800.f,io.DisplaySize.y-64.f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(480.f,420.f),ImVec2((std::max)(480.f,io.DisplaySize.x-16.f),(std::max)(420.f,io.DisplaySize.y-16.f)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##WuWaLiveStandaloneWindow", nullptr, flags)) {
        wuwa_live_standalone_ui::draw_standalone_framed(true, texture);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    capture_overlay_input(runtime);
}

bool bridge_reshade(HMODULE mod, uint32_t& accepted_api) {
    accepted_api = 0;
    const auto try_mod = [&](HMODULE candidate) -> bool {
        if (!candidate || candidate == mod) return false;
        auto* reg = reinterpret_cast<RegisterAddonFn>(GetProcAddress(candidate, "ReShadeRegisterAddon"));
        if (!reg) return false;
        for (uint32_t ver : api_candidates) {
            if (reg(mod, ver)) {
                reshade_module = candidate;
                register_addon_fn = reg;
                reshade_log_fn = reinterpret_cast<LogMessageFn>(GetProcAddress(candidate, "ReShadeLogMessage"));
                reshade::internal::set_reshade_module_handle(candidate);
                accepted_api = ver;
                return true;
            }
        }
        return false;
    };
    for (const wchar_t* name : {L"dxgi.dll", L"d3d12.dll", L"ReShade64.dll"}) {
        if (try_mod(GetModuleHandleW(name))) return true;
    }
    // Enumerate every loaded module so chained/renamed ReShade hosts (XXMI, 3DMigoto,
    // OptiScaler, SpecialK, d3d11.dll, version.dll, winmm.dll, etc.) work seamlessly.
    std::vector<HMODULE> modules(1024);
    DWORD needed{};
    for (;;) {
        const auto capacity = static_cast<DWORD>(modules.size() * sizeof(HMODULE));
        if (!K32EnumProcessModules(GetCurrentProcess(), modules.data(), capacity, &needed)) return false;
        if (needed <= capacity) break;
        modules.resize(needed / sizeof(HMODULE));
    }
    modules.resize(needed / sizeof(HMODULE));
    for (HMODULE candidate : modules) {
        if (try_mod(candidate)) return true;
    }
    return false;
}

} // namespace

#include "Native36.hpp"
extern "C" __declspec(dllexport) unsigned __cdecl WuWaLive_Session38(
        unsigned event,uint64_t owner,const char* lead,const char* reply){
    return wuwa_live_session::coordinator.host(event,owner,lead,reply,GetTickCount64());
}
// Cooperative source interface for an identically built WuWa Poser host.
// Call with dispatch stopped. Detach after closing admission and draining both actors.
extern "C" __declspec(dllexport) bool __cdecl WuWaLive_BodySource36(
        const wuwa_live_native_bones::native36::Participant* cast,int count,size_t actorBytes){
    using namespace wuwa_live_native_bones::native36;
    static Session session;
    if(actorBytes!=sizeof(host::Actor))return false;
    if(!cast)return count==0&&session.detach();
    return session.attach(cast,count);
}

extern "C" __declspec(dllexport) uint32_t __cdecl WuWaLive_PeerBoneConsumerV1() {
    return WUWACAMERA_BONE_ABI_VERSION;
}

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon_module) {
    std::scoped_lock lock(lifecycle_mutex);
    if (unload_retained) return false;
    if (host_attached) return true;
    if (!addon_module) addon_module = own_module(reinterpret_cast<const void*>(&AddonInit));
    self_module = addon_module;

    const auto dir = module_dir(addon_module);
    const auto profiles = module_dir(GetModuleHandleW(nullptr));
    wuwa_live_f11::configure(addon_module, profiles.c_str(), [](const char* msg){
        log_info(msg);
        if(msg)wuwa_live_bridge::bridge.log_lifecycle(msg);
    });
    if (!dir.empty()) {
        wuwa_live_settings::store.set_path(dir / L"WuWaLive.settings.ini");
        wuwa_live_settings::store.load();
        if(!profiles.empty()&&!wuwa_live_settings::store.mount_library(profiles))
            log_info("Action library unavailable, keeping INI favorites");
    }

    // 加载内嵌动作目录与角色映射
    const void* cat_data{}; size_t cat_size{};
    if (load_rcdata(addon_module, RES_CATALOG_TXT, cat_data, cat_size)) {
        wuwa_live_catalog::catalog.parse_catalog_text(
            std::string_view(static_cast<const char*>(cat_data), cat_size));
    }
    const void* map_data{}; size_t map_size{};
    if (load_rcdata(addon_module, RES_ROLEMAP_TXT, map_data, map_size)) {
        wuwa_live_catalog::catalog.parse_role_map_text(
            std::string_view(static_cast<const char*>(map_data), map_size));
    }
    const void* source_data{}; size_t source_size{};
    if (load_rcdata(addon_module, RES_SOURCE_MESHES, source_data, source_size))
        wuwa_live_catalog::catalog.parse_source_meshes(
            std::string_view(static_cast<const char*>(source_data), source_size));
    const void* host_data{}; size_t host_size{};
    if (load_rcdata(addon_module, RES_HOST_BIN, host_data, host_size) && !dir.empty()) {
        wuwa_live_bridge::bridge.configure(dir, host_data, host_size);
    }

    uint32_t accepted{};
    const bool registered = bridge_reshade(addon_module, accepted);
    reshade_registered = registered;
    accepted_api_version = accepted;
    const bool is_game = target_process();
    host_attached = registered || is_game;
    if (!is_game) return true;

    wuwa_live_dance::directory=module_dir(GetModuleHandleW(nullptr))/L"WuWaLiveDances";
    wuwa_live_mmd::service.enable();
    wuwa_live_pose_ui::studio.set_directory(module_dir(GetModuleHandleW(nullptr)));
    wuwa_live_duo::desk.captures.set_directory(module_dir(GetModuleHandleW(nullptr)),L"WuWaLiveCaptures",L".cast");
    wuwa_live_duo::desk.files.set_directory(module_dir(GetModuleHandleW(nullptr)),L"WuWaLiveScenes",L".duo");
    for (size_t i = 0; i < wuwa_live_face::guest_editors.size(); ++i) {
        wuwa_live_face::guest_editors[i].target(wuwa_live_state::guest_buses[i]);
        wuwa_live_face::guest_editors[i].set_directory(module_dir(GetModuleHandleW(nullptr)),false);
    }
    for(auto& face:wuwa_live_face::cast_editors)face.set_directory(module_dir(GetModuleHandleW(nullptr)),false);
    wuwa_live_face::editor.set_directory(module_dir(GetModuleHandleW(nullptr)));
    wuwa_live_native_bones::studio.set_rig({});
    if (registered && accepted == 20) {
        const auto host = reshade::internal::get_reshade_module_handle();
        auto* get_imgui = reinterpret_cast<const imgui_function_table*(*)(uint32_t)>(
            GetProcAddress(host, "ReShadeGetImGuiFunctionTable"));
        if (get_imgui) imgui_function_table_instance() = get_imgui(IMGUI_VERSION_NUM);
        overlay_registered = imgui_function_table_instance() != nullptr;
        docked_registered = overlay_registered &&
                            GetProcAddress(host, "ReShadeRegisterOverlay") &&
                            GetProcAddress(host, "ReShadeUnregisterOverlay");
        if (docked_registered) {
            reshade::register_overlay("WuWaLive", draw_docked_overlay);
        }
        if (overlay_registered) {
            reshade::register_event<reshade::addon_event::reshade_overlay>(on_reshade_overlay);
            reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_effect_runtime);
            reshade::register_event<reshade::addon_event::destroy_device>(on_destroy_device);
        }
    }
    try_fuse_wuwa_camera();
    wuwa_live_dance::audio.report=[](const char* line){wuwa_live_bridge::bridge.log_lifecycle(line);};
    worker_stop.store(false, std::memory_order_release);
    worker_thread = CreateThread(nullptr, 0, worker_proc, nullptr, 0, nullptr);
    {
        char init_msg[192];
        std::snprintf(init_msg, sizeof(init_msg),
            "WuWaLive: add-on initialized build=compat.3 (reshade=%d api=%u overlay=%d)",
            registered ? 1 : 0, static_cast<unsigned>(accepted), overlay_registered ? 1 : 0);
        log_info(init_msg);
        wuwa_live_bridge::bridge.log_lifecycle(init_msg);
    }
    return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE) {
    std::scoped_lock lock(lifecycle_mutex);
    if (!host_attached || unload_retained) return;
    wuwa_live_session::coordinator.end();
    wuwa_live_bridge::bridge.request_stop();
    worker_stop.store(true, std::memory_order_release);
    if (worker_thread) {
        const DWORD waited = WaitForSingleObject(worker_thread, 5000);
        if (waited != WAIT_OBJECT_0) {
            const DWORD error = waited == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
            char message[160];
            std::snprintf(message, sizeof(message),
                "WuWaLive: WORKER_JOIN_FAILED result=%lu error=%lu; retaining module and hooks", waited, error);
            wuwa_live_bridge::bridge.log_lifecycle(message);
            retain_live_module(message);
            return;
        }
        CloseHandle(worker_thread);
        worker_thread = nullptr;
    }
    if (!wuwa_live_bridge::bridge.shutdown())
        retain_live_module("WuWaLive: retained module after incomplete bridge teardown");
    unfuse_wuwa_camera();
    wuwa_live_f11::shutdown();
    {
        std::scoped_lock olock(overlay_mutex);
        if (docked_registered) reshade::unregister_overlay("WuWaLive", draw_docked_overlay);
        if (overlay_registered) {
            reshade::unregister_event<reshade::addon_event::reshade_overlay>(on_reshade_overlay);
            reshade::unregister_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_effect_runtime);
            reshade::unregister_event<reshade::addon_event::destroy_device>(on_destroy_device);
        }
        avatar_atlases.clear();
        docked_registered = false;
        overlay_registered = false;
        imgui_function_table_instance() = nullptr;
    }
    if (reshade_registered && register_addon_fn && reshade_module) {
        if (const auto entry = GetProcAddress(reshade_module, "ReShadeUnregisterAddon")) {
            reinterpret_cast<UnregisterAddonFn>(entry)(self_module);
        }
    }
    host_attached = false;
    reshade_registered = false;
    accepted_api_version = 0;
    reshade_module = nullptr;
    register_addon_fn = nullptr;
    reshade_log_fn = nullptr;
    reshade::internal::set_reshade_module_handle(nullptr);
}



