#pragma once
#include "WuWaLiveCinemaShots.hpp"
#include "WuWaLiveSharedState.hpp"
#include "WuWaLiveStageCamera.hpp"
#include <atomic>
#include <cstddef>
#include <mutex>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace wuwa_live_cinema {
inline bool notify_camera_cinema_hud(bool hide) noexcept {
#ifdef _WIN32
    if (HMODULE cam = GetModuleHandleW(L"WuWaCamera.addon64")) {
        using Fn = int(__cdecl*)(int);
        if (auto fn = reinterpret_cast<Fn>(GetProcAddress(cam, "WuWaCamera_SetExternalCinemaHideHud")))
            return fn(hide ? 1 : 0) != 0;
    }
    return false;
#else
    (void)hide;
    return false;
#endif
}
// World-space landmarks are pinned by the host only for the synchronous plan call.
struct Frame {
    uint32_t size,operation;
    uint64_t now,owner;
    uint32_t requested;
    int32_t status,shot;
    float root[3],head[3],yaw;
    float initial_position[3],initial_rotation[3],initial_fov;
    float position[3],rotation[3],fov,letterbox,cut_fade,distance,fstop,blur_amount,blur_radius;
    uint32_t hide_hud,dof;
    const float* landmarks;
    uint32_t mask,decisions;
    float vignette,bloom;
};
static_assert(sizeof(Frame)==176&&offsetof(Frame,landmarks)==152&&offsetof(Frame,mask)==160&&offsetof(Frame,position)==92&&offsetof(Frame,dof)==148);
using Sweep=int(__cdecl*)(float,float,float,float,float,float,float);
class Session {
    std::mutex mutex_;
    wuwa_live_shots::Director director_;
    bool requested_{};
public:
    int update(Frame& frame,Sweep query){
        if(frame.size!=sizeof(Frame))return 0;
        std::scoped_lock lock(mutex_);
        if(frame.operation==0){
            director_.reset();requested_=false;
            auto feed=wuwa_live_state::bus.read_camera();feed.letterbox=feed.idle_cinema_cut_fade=0;feed.hide_hud=false;
            wuwa_live_state::bus.update_camera(feed);notify_camera_cinema_hud(false);frame.status=0;return 1;
        }
        if(frame.operation==2){
            if(!wuwa_live_dance::performanceActive.load()){
                notify_camera_cinema_hud(false);
                frame.status=0;frame.hide_hud=frame.dof=0;frame.bloom=frame.vignette=0;
                return 1;
            }
            // Stage Optics query (DOF / Bloom / Vignette / HideHud) across Free / Track / Stage Director / POV!
            const bool dof=wuwa_live_dance::opticsDofEnabled.load();
            const float bloom=std::clamp(wuwa_live_dance::opticsBloom.load(),0.f,2.f);
            const float vig=std::clamp(wuwa_live_dance::opticsVignette.load(),0.f,1.f);
            const bool hideHud=wuwa_live_dance::opticsHideHud.load();
            const bool any=dof||bloom>0.005f||vig>0.005f||hideHud;
            frame.status=any?1:0;
            frame.dof=dof?1u:0u;
            const float dist=wuwa_live_dance::opticsAutoFocus.load()
                ?wuwa_live_dance::opticsLiveFocusDist.load()
                :wuwa_live_dance::opticsFocusDist.load();
            const float pull=wuwa_live_dance::opticsAutoFocus.load()?wuwa_live_dance::stageDefocus.load():0.f;
            frame.distance=std::clamp(dist*(1+pull),45.f,1500.f);
            frame.fstop=std::clamp(wuwa_live_dance::opticsFstop.load(),0.9f,16.f);
            // Smooth cinema bokeh radius scaled gently by aperture opening
            const float open=std::clamp((4.5f-frame.fstop)/3.6f,0.f,1.f);
            frame.blur_amount=dof?(0.25f+0.75f*open):0.f;
            frame.blur_radius=dof?(1.5f+4.5f*open):0.f;
            frame.bloom=bloom;
            frame.vignette=vig;
            const bool camOwnsHud=notify_camera_cinema_hud(hideHud);
            frame.hide_hud=(hideHud&&!camOwnsHud)?1u:0u;
            return 1;
        }
        if(!query)return 0;
        if(frame.requested&&!requested_)director_.reset();
        requested_=frame.requested!=0;
        wuwa_live_shots::Frame input;
        input.now=frame.now;input.owner=frame.owner;input.eligible=true;input.delay_seconds=0;input.active_input=!requested_;
        std::copy_n(frame.root,3,input.subject.root.begin());std::copy_n(frame.head,3,input.subject.head.begin());input.subject.yaw=frame.yaw;
        std::copy_n(frame.initial_position,3,input.shoulder.position.begin());std::copy_n(frame.initial_rotation,3,input.shoulder.rotation.begin());input.shoulder.fov=frame.initial_fov;
        if(frame.landmarks){
            for(size_t i=0;i<input.landmarks.points.size();++i){
                if(!(frame.mask&(1u<<i)))continue;
                auto& p=input.landmarks.points[i];
                std::copy_n(frame.landmarks+3*i,3,p.begin());
                if(wuwa_live_shots::distance(p,input.subject.head)<390.f)input.landmarks.mask|=1u<<i;
            }
        }
        const auto sweep=[&](const auto& from,const auto& to,float radius){return wuwa_live_shots::distance(from,to)<.01f||query(from[0],from[1],from[2],to[0],to[1],to[2],radius)==1;};
        const auto result=director_.update(input,[&](const auto& pos,const auto& focus){return sweep(focus,pos,8)&&sweep(pos,focus,2);},[&](const auto& from,const auto& to){return sweep(from,to,8);});
        frame.status=result.shot>=0?1:result.override_view?2:0;frame.shot=result.shot;
        std::copy(result.pose.position.begin(),result.pose.position.end(),frame.position);std::copy(result.pose.rotation.begin(),result.pose.rotation.end(),frame.rotation);
        frame.fov=result.pose.fov;frame.letterbox=result.letterbox;frame.cut_fade=result.cut_fade;
        frame.decisions=result.decisions;
        frame.vignette=result.vignette;frame.bloom=result.bloom;
        frame.distance=result.decisions?result.distance:wuwa_live_shots::face_depth(result.pose,input.subject.head);
        // Keep a portrait's near plane forgiving. Open the aperture as the
        // lens widens or the focus moves away. The entry ramp belongs to the
        // whole take, so linking two moves never resets the background blur.
        const float wide=wuwa_live_shots::smootherstep((frame.fov-28.f)/22.f);
        const float far_focus=wuwa_live_shots::smootherstep((frame.distance-200.f)/270.f);
        const float compensation=1.f-(1.f-wide)*(1.f-far_focus);
        const float portrait=std::max(2.f,result.fstop*2.2f);
        frame.fstop=std::clamp(std::lerp(portrait,result.fstop*.86f,compensation),.85f,16.f);
        frame.blur_amount=result.blur_amount;
        frame.blur_radius=result.blur_radius*(1.f+.65f*compensation);
        const bool cam_owns_hud=notify_camera_cinema_hud(result.hide_hud);
        frame.hide_hud=result.hide_hud?(cam_owns_hud?2u:1u):0u;frame.dof=result.dof;
        auto feed=wuwa_live_state::bus.read_camera();feed.letterbox=result.letterbox;feed.idle_cinema_cut_fade=result.cut_fade;feed.hide_hud=result.hide_hud;
        wuwa_live_state::bus.update_camera(feed);return 1;
    }
};
inline Session session;
}
