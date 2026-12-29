#pragma once
#include "WuWaLiveNativeBones.hpp"
#include "WuWaLiveViewport.hpp"
#include "PreviewGpu.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>

namespace wuwa_live_preview {
#include "StagePreview_vs.h"
#include "StagePreview_ps.h"
namespace nb=wuwa_live_native_bones;
namespace dance=wuwa_live_dance;
using StageWorlds=nb::DuoPose::CastWorlds;
using StageRoute=nb::native35::Route::Mode;

struct Observer {
    V3 focus{0,0,85};
    float yaw{},pitch=.18f,distance=420;
    bool perspective=true;
    float roll{};     // deg, UE LH roll matching out7[5] (+roll tilts right side down)
    float hfov{};     // deg, <= 0 uses legacy focal=1.92f; > 0 uses exact tan(hfov/2)
    static constexpr float focal=1.92f;
    static constexpr float kDeg2Rad=0.01745329251994329577f;
    static constexpr float kRad2Deg=57.2957795130823208768f;
    bool operator==(const Observer& o)const{
        return focus.x==o.focus.x&&focus.y==o.focus.y&&focus.z==o.focus.z&&
            yaw==o.yaw&&pitch==o.pitch&&distance==o.distance&&perspective==o.perspective&&
            roll==o.roll&&hfov==o.hfov;
    }
    bool operator!=(const Observer& o)const{return !(*this==o);}
    V3 right()const{return {std::sin(yaw),-std::cos(yaw),0};}
    V3 front()const{return {std::cos(yaw)*std::cos(pitch),std::sin(yaw)*std::cos(pitch),std::sin(pitch)};}
    V3 up()const{return cross(right(),front());}
    float effective_focal()const{
        if(hfov<=0.f)return focal;
        return 1.f/std::tan(.5f*std::clamp(hfov,16.f,120.f)*kDeg2Rad);
    }
    V3 rolled_right()const{
        const auto r=right();
        if(std::abs(roll)<1e-4f)return r;
        const float a=roll*kDeg2Rad;
        return r*std::cos(a)-up()*std::sin(a);
    }
    V3 rolled_up()const{
        const auto u=up();
        if(std::abs(roll)<1e-4f)return u;
        const float a=roll*kDeg2Rad;
        return u*std::cos(a)+right()*std::sin(a);
    }
    static Observer from_stage_camera(const wuwa_live_timeline::StageCameraPose& sc){
        Observer o{};
        const float dist=std::clamp(sc.focusDist,wuwa_live_timeline::kMinCameraAbsDistance,8000.f);
        const V3 d=length(sc.dir)>1e-6f?unit(sc.dir):wuwa_live_timeline::stage_dir_from_angles(sc.pitch,sc.yaw);
        o.focus=sc.eye+d*dist;
        o.distance=dist;
        // Observer::front() points from focus -> eye (= -lookDir).
        const V3 f=d*-1.f;
        o.pitch=std::asin(std::clamp(f.z,-0.9999f,0.9999f));
        o.yaw=std::atan2(f.y,f.x);
        o.roll=std::clamp(std::remainder(sc.roll,360.f),-180.f,180.f);
        o.hfov=std::clamp(sc.hfov,16.f,120.f);
        o.perspective=true;
        return o;
    }
    wuwa_live_timeline::StageCameraPose to_stage_camera()const{
        wuwa_live_timeline::StageCameraPose sc{};
        const float dist=std::clamp(distance,wuwa_live_timeline::kMinCameraAbsDistance,8000.f);
        const V3 f=front();
        sc.eye=focus+f*dist;
        sc.dir=unit(f*-1.f);
        wuwa_live_timeline::stage_angles_from_dir(sc.dir,sc.pitch,sc.yaw);
        sc.roll=std::clamp(std::remainder(roll,360.f),-180.f,180.f);
        sc.hfov=hfov>0.f?std::clamp(hfov,16.f,120.f):std::clamp(2.f*std::atan(1.f/focal)*kRad2Deg,16.f,120.f);
        sc.focusDist=dist;
        return sc;
    }
    struct Constants {
        float matrix[4][4]{};
        UINT actorTag{},firstTri{};
        float tintGain=1;
        UINT lineColor{};
        V3 light{};
        float padding{};
    };
    Constants projection(int width,int height)const{
        Constants c;
        const auto f=front(),r=rolled_right(),u=rolled_up();
        const float nearZ=2,farZ=10000;
        const float zoom=effective_focal()/(perspective?1.f:distance);
        const float zScale=(perspective?farZ:1.f)/(farZ-nearZ);
        const float offset=distance+dot(f,focus);
        auto row=[&](int i,V3 v,float w){
            auto& m=c.matrix[i];m[0]=v.x;m[1]=v.y;m[2]=v.z;m[3]=w;
        };
        const float aspect=float(width)/height;
        row(0,r*zoom,-dot(r,focus)*zoom);
        row(1,u*(zoom*aspect),-dot(u,focus)*zoom*aspect);
        row(2,f*(-zScale),(offset-nearZ)*zScale);
        if(perspective)row(3,f*-1.f,offset);
        else row(3,{},1);
        c.light=f*.76f+u*.52f-r*.38f;
        return c;
    }
};

inline bool stage_model_supports_tongue(int model) noexcept {
    return model>=0 && model!=23 &&
           model<int(std::size(oralRanges)) &&
           model<int(std::size(oralModels)) &&
           oralModels[model][1]>0;
}

// Cap offscreen stage render resolution so 2K/4K fullscreen never blows GPU
// readback bandwidth or starves the game's DX12 queue.
inline void cap_stage_size(int logicalW,int logicalH,float dpiScale,int& outW,int& outH,int maxPixels=921600){
    const float sc=std::clamp(dpiScale,1.f,2.f);
    float pw=std::max(1.f,float(logicalW)*sc);
    float ph=std::max(1.f,float(logicalH)*sc);
    const float area=pw*ph;
    if(area>float(maxPixels)){
        const float k=std::sqrt(float(maxPixels)/area);
        pw*=k;ph*=k;
    }
    outW=std::max(1,int(std::lround(pw)));
    outH=std::max(1,int(std::lround(ph)));
}

// Complete a pose in component space before applying the mesh transform.
// Subtract double-precision origins before converting to float centimetres.
inline void to_stage(Viewport& v,const StageWorlds& cast,int slot,Q basis){
    v.assemble(v.world);
    const auto& origin=cast.world[0];
    const auto& w=cast.world[slot];
    const Q inv=inverse(origin.rotation*basis);
    const V3 shift{float(w.x-origin.x),float(w.y-origin.y),float(w.z-origin.z)};
    for(int j=0;j<v.bone_count;++j){
        auto& t=v.world[j];
        t.position=rotate(inv,shift+rotate(w.rotation,product(w.scale,t.position)));
        t.rotation=unit(inv*w.rotation*t.rotation);
        t.scale=product(w.scale,t.scale);
    }
}

enum class Source { Loading,Failed,Waiting,Legacy,Native,Missing,NoNative,Base };
inline Source evaluate_stage(Viewport& v,const dance::Ensemble& ensemble,int k,
        const StageWorlds& cast,bool mirrored,const nb::DuoPose::StagePose& pose,
        const nb::CrossRig* rig,Skeleton* outLocal=nullptr,
        const float* myContactSuppress=nullptr,const float* peerContactSuppress=nullptr){
    const auto& m=ensemble.members[k];
    const auto& clip=*m.clip;
    const int side=m.clipSide;
    Source source;
    if(pose.sample==cast.sample&&pose.generation==cast.generation&&pose.mirrored==mirrored){
        if(pose.route==StageRoute::Missing)return Source::Missing;
        if(pose.count!=v.bone_count)return pose.route==StageRoute::Native?Source::NoNative:Source::Waiting;
        std::copy_n(pose.local.begin(),pose.count,v.world.begin());
        source=pose.route==StageRoute::Native?Source::Native:Source::Legacy;
    }else{
        if(ensemble.nativeMask&(1<<k))return Source::NoNative;
        // Off-camera Legacy: replay the body and original paired magnet on
        // private storage. Idle blend needs the actual callback input.
        if(clip.transition((std::min)(cast.time,clip.duration())))return Source::Waiting;
        nb::choreography::Frame frame{};
        frame.time=cast.time;frame.generation=cast.generation;
        const int peerWorldIdx=(clip.sides()==2&&side==0&&k+1<ensemble.count)?(k+1):k;
        frame.world[0]=cast.world[m.groupLead];frame.world[1]=cast.world[peerWorldIdx];
        for(int j=0;j<v.bone_count;++j){
            const auto& b=v.bones[j];v.world[j]={b.rotation,b.position,0,b.scale,0};
        }
        // Disabled cloth keeps LiveFabric stateless and still runs the original
        // paired magnet. Never take the live actor's solver lock on the UI thread.
        static thread_local dance::LiveFabric previewFabric;
        const auto editSnap=dance::player.timelineEdit.load(std::memory_order_acquire);
        const char* physics=nullptr;
        if(!nb::native35::finish(StageRoute::Legacy,clip,frame,side,nullptr,v.world.data(),
                v.bone_count,false,previewFabric,false,physics,m.ownStage,mirrored,
                [&](Transform* out){
                    return rig&&clip.parts[side].matches(*rig)&&
                        nb::DuoPose::mirror_dance(*rig,clip,frame,side,out,m.ownStage);
                },k,editSnap.get(),myContactSuppress,peerContactSuppress))return Source::Waiting;
        source=Source::Base;
    }
    if(outLocal)std::copy_n(v.world.begin(),v.bone_count,outLocal->begin());
    const auto& lead=ensemble.members[0];
    to_stage(v,cast,k,lead.clip->parts[lead.clipSide].basis);
    return source;
}

struct StageGpu : PreviewGpu {
    struct Mesh {
        Ptr<ID3D11Buffer> index;
        std::vector<Ptr<ID3D11ShaderResourceView>> textures;
    };
    struct SlotBuffer {
        int model{-1};
        unsigned vertCount{};
        uint64_t skinRev{};
        Ptr<ID3D11Buffer> stream;
    };
    std::map<int,Mesh> meshes;
    std::array<SlotBuffer,6> slotBuffers{};
    Ptr<ID3D11Buffer> grid;
    UINT lineCount{};
    Observer::Constants constants{};
    uint64_t skinCalls{},drawCalls{};
    void bind(ID3D11Buffer* stream){
        UINT stride=sizeof(Viewport::Point),offset=0;
        context->IASetVertexBuffers(0,1,&stream,&stride,&offset);
    }
    void initialize(){
        pipeline(stage_vs,sizeof stage_vs,stage_ps,sizeof stage_ps,sizeof(constants));
        std::vector<Viewport::Point> lines;
        auto line=[&](float x,float y,float a,float b){
            lines.push_back({x,y,0,{}});lines.push_back({a,b,0,{}});
        };
        for(int i=-60;i<=60;++i){
            const float p=i*50.f;
            line(-3000,p,3000,p);line(p,-3000,p,3000);
        }
        lineCount=UINT(lines.size());
        line(0,0,150,0);line(150,0,128,12);line(150,0,128,-12);
        line(167,-17,167,-5);line(161,-11,173,-11);
        line(159,1,175,15);line(159,15,175,1);
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=UINT(lines.size()*sizeof(lines[0]));
        desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;desc.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA data{lines.data(),0,0};
        require(device->CreateBuffer(&desc,&data,&grid));
    }
    void begin(Viewport& image,const Observer& camera){
        if(!device)initialize();
        if(width!=image.width||height!=image.height)resize(image.width,image.height);
        image.pixels.resize(size_t(width)*size_t(height));
        image.hit.resize(size_t(width)*size_t(height));
        constants=camera.projection(width,height);
        const float zero[4]{};
        context->ClearRenderTargetView(color.Get(),zero);
        context->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        bind(grid.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        constants.actorTag=0;
        constants.lineColor=0xff5adbc1;
        context->UpdateSubresource(params.Get(),0,nullptr,&constants,0,0);
        context->Draw(14,lineCount);
        constants.lineColor=0xff354455;
        context->UpdateSubresource(params.Get(),0,nullptr,&constants,0,0);
        context->Draw(lineCount,0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ++drawCalls;
    }
    // poseRev == 0 forces unconditional re-skin + VB upload (for direct unit test callers).
    // Non-zero poseRev skips CPU skinning & dynamic VB upload whenever the actor's pose is unchanged.
    void actor(Viewport& v,int slot,float gain,uint64_t poseRev=0){
        const int model=v.request->model;
        auto& mesh=meshes[model];
        if(!mesh.index){
            textures(v,mesh.textures);
            D3D11_BUFFER_DESC desc{};
            desc.BindFlags=D3D11_BIND_INDEX_BUFFER;desc.Usage=D3D11_USAGE_IMMUTABLE;
            desc.ByteWidth=v.request->data[4]*4;
            D3D11_SUBRESOURCE_DATA data{v.triangles,0,0};
            require(device->CreateBuffer(&desc,&data,&mesh.index));
        }
        auto& sb=slotBuffers[size_t(slot)];
        const bool needCreate=!sb.stream||sb.model!=model||sb.vertCount!=v.size;
        if(needCreate){
            D3D11_BUFFER_DESC desc{};
            desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;desc.Usage=D3D11_USAGE_DYNAMIC;
            desc.ByteWidth=UINT(v.size*sizeof(Viewport::Point));desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            require(device->CreateBuffer(&desc,nullptr,sb.stream.ReleaseAndGetAddressOf()));
            sb.model=model;sb.vertCount=v.size;sb.skinRev=0;
        }
        if(needCreate||poseRev==0||sb.skinRev!=poseRev||v.skinned.size()!=v.size){
            v.skin_model();
            D3D11_MAPPED_SUBRESOURCE mapped{};
            require(context->Map(sb.stream.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped));
            auto* dst=static_cast<Viewport::Point*>(mapped.pData);
            for(unsigned i=0;i<v.size;++i){
                const V3 p=v.skinned[i];dst[i]={p.x,p.y,p.z,v.vertices[i].uv};
            }
            context->Unmap(sb.stream.Get(),0);
            sb.skinRev=poseRev;
            ++skinCalls;
        }
        bind(sb.stream.Get());
        context->IASetIndexBuffer(mesh.index.Get(),DXGI_FORMAT_R32_UINT,0);
        constants.actorTag=UINT(slot+1)<<26;constants.tintGain=gain;
        for(int i=0;i<v.section_count;++i){
            const auto& part=v.sections[i];
            if(!part.count)continue;
            constants.firstTri=part.start/3;
            context->UpdateSubresource(params.Get(),0,nullptr,&constants,0,0);
            context->PSSetShaderResources(0,1,mesh.textures[i].GetAddressOf());
            context->DrawIndexed(part.count,part.start,0);
        }
    }
};

// Asynchronous background rasterizer state for StageViewport.
// Keeps all CPU skinning, D3D11 draws, and GPU staging readbacks completely off the UI thread.
struct StageRaster {
    struct ActorInput {
        std::shared_ptr<Request> request;
        int boneCount{};
        uint64_t poseRev{};
        bool drawn{};
        Skeleton world{};
        FaceWeights expression{};
        std::array<int,5> tongue{};
    };
    struct Frame {
        int width{},height{};
        Observer camera{};
        float matrix[4][4]{};
        std::array<bool,6> drawn{};
        std::array<Skeleton,6> world{};
        std::vector<unsigned> pixels;
        std::vector<unsigned> hit;
        HRESULT error{};
    };
    std::mutex mutex;
    std::atomic<bool> cancelled{};
    int count{};
    // Request fields (written by UI thread under mutex)
    int reqWidth{},reqHeight{},reqSelected{};
    bool reqDim{true},requested{};
    Observer reqCamera{};
    std::array<ActorInput,6> reqActors{};
    // Ready fields (written by worker thread under mutex, swapped out by UI thread)
    bool hasReady{};
    Frame ready;
    // Worker-private state (only touched by run_stage_raster thread and destructor)
    StageGpu workerGpu;
    std::array<Viewport,6> workerActors{};
    std::array<uint64_t,6> workerSkinRev{};
    Viewport workerImage;
};

inline std::atomic<std::shared_ptr<StageRaster>> stage_raster_pending;

inline void run_stage_raster(){
    auto job=stage_raster_pending.exchange(nullptr);
    if(!job||job->cancelled.load(std::memory_order_acquire))return;
    int count{},w{},h{},selected{};
    bool dim{};
    Observer cam{};
    std::array<bool,6> drawn{};
    std::array<uint64_t,6> inPoseRev{};
    std::array<std::shared_ptr<Request>,6> inReq{};
    std::array<Skeleton,6> inWorld{};
    std::array<FaceWeights,6> inExpression{};
    std::array<std::array<int,5>,6> inTongue{};
    {
        std::scoped_lock lock(job->mutex);
        if(!job->requested||job->cancelled.load(std::memory_order_acquire))return;
        job->requested=false;
        count=job->count;w=job->reqWidth;h=job->reqHeight;
        selected=job->reqSelected;dim=job->reqDim;cam=job->reqCamera;
        for(int k=0;k<count;++k){
            const auto& src=job->reqActors[size_t(k)];
            drawn[size_t(k)]=src.drawn;
            inPoseRev[size_t(k)]=src.poseRev;
            inReq[size_t(k)]=src.request;
            if(src.drawn&&src.boneCount>0){
                std::copy_n(src.world.begin(),src.boneCount,inWorld[size_t(k)].begin());
                inExpression[size_t(k)]=src.expression;
                inTongue[size_t(k)]=src.tongue;
            }
        }
    }
    if(w<=0||h<=0||job->cancelled.load(std::memory_order_acquire))return;
    HRESULT hr=S_OK;
    auto& img=job->workerImage;
    img.width=w;img.height=h;
    float matrix[4][4]{};
    try{
        job->workerGpu.begin(img,cam);
        std::memcpy(matrix,job->workerGpu.constants.matrix,sizeof(matrix));
        for(int k=0;k<count;++k){
            if(!drawn[size_t(k)]||!inReq[size_t(k)])continue;
            auto& v=job->workerActors[size_t(k)];
            if(v.request!=inReq[size_t(k)]){
                v.release();
                v.request=inReq[size_t(k)];
            }
            if(v.poll()!=1){drawn[size_t(k)]=false;continue;}
            std::copy_n(inWorld[size_t(k)].begin(),v.bone_count,v.world.begin());
            v.expression=inExpression[size_t(k)];
            v.tongue=inTongue[size_t(k)];
            const float gain=(dim&&selected!=k)?.68f:1.f;
            job->workerGpu.actor(v,k,gain,inPoseRev[size_t(k)]);
        }
        if(job->cancelled.load(std::memory_order_acquire))return;
        job->workerGpu.download(img);
    }catch(HRESULT code){
        hr=code;
        job->workerGpu={};
        img.hit.clear();
        img.pixels.clear();
    }
    if(job->cancelled.load(std::memory_order_acquire))return;
    {
        std::scoped_lock lock(job->mutex);
        auto& out=job->ready;
        out.width=w;out.height=h;out.camera=cam;out.error=hr;
        std::memcpy(out.matrix,matrix,sizeof(matrix));
        out.drawn=drawn;
        out.pixels.swap(img.pixels);
        out.hit.swap(img.hit);
        for(int k=0;k<count;++k){
            if(!drawn[size_t(k)])continue;
            const auto& v=job->workerActors[size_t(k)];
            if(v.bone_count>0)std::copy_n(v.world.begin(),v.bone_count,out.world[size_t(k)].begin());
        }
        job->hasReady=true;
    }
    first_frame.store(true,std::memory_order_release);
}

struct StageViewport {
    std::shared_ptr<const dance::Ensemble> ensemble;
    StagePool pool;
    std::array<Viewport,6> actors;
    std::array<Source,6> sources{};
    std::array<bool,6> visible{true,true,true,true,true,true};
    std::array<uint64_t,6> poseRev{};
    std::array<uint64_t,6> lastSample{};
    std::array<bool,6> lastMirrored{};
    std::array<Source,6> lastEvalSrc{};
    std::array<const void*,6> lastStageEditPtr{};
    const wuwa_live_timeline::TimelineEdit* lastEditPtr{};
    uint64_t lastEditVer{};
    float lastFaceTime{-1.f};
    bool lastAssistGaze{true};
    std::array<bool,6> faceInit{};
    std::array<bool,6> tongueInit{};
    Viewport portraitView;
    std::array<Skeleton,6> localPoses{};
    std::array<Skeleton,6> compWorlds{};
    std::vector<wuwa_live_timeline::ContactDiag> contactDiags;
    Viewport image;
    StageGpu gpu;
    Observer camera;
    int selected{},bone=-1,layout=1180;
    bool dim=true,fitOnLoad=true;
    HRESULT error{};

    // Snapshot of the exact frame currently displayed in image.pixels (used by pick & bone overlay).
    StageRaster::Frame shown;
    std::shared_ptr<StageRaster> raster;

    // Dirty tracking for skipping identical frames (zero work when paused & idle).
    struct RenderSig {
        int w{},h{},selected{};
        bool dim{},valid{};
        Observer cam{};
        std::array<bool,6> drawn{};
        std::array<uint64_t,6> poseRev{};
        bool operator==(const RenderSig& o)const{
            return valid==o.valid&&w==o.w&&h==o.h&&selected==o.selected&&dim==o.dim&&
                cam==o.cam&&drawn==o.drawn&&poseRev==o.poseRev;
        }
    } lastSubmitted{};

    void fit(int width,int height){
        V3 lo{},hi{};
        bool first=true;
        for(int k=0;k<ensemble->count;++k)if(drawn(k)){
            const auto& v=actors[size_t(k)];
            for(int j=0;j<22;++j){
                const auto p=v.world[v.indices[size_t(j)]].position;
                if(first){lo=hi=p;first=false;}
                lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
                hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
            }
        }
        if(first)return;
        camera.focus=(lo+hi)*.5f;
        const auto span=hi-lo;
        camera.distance=std::clamp(.6f*span.x+1.14f*std::max(span.y+80,(span.z+65)*width/std::max(1,height)),200.f,8000.f);
        fitOnLoad=false;
    }
    bool drawn(int k)const{
        const auto src=sources[size_t(k)];
        return visible[size_t(k)]&&(src==Source::Legacy||src==Source::Native||src==Source::Base);
    }
    bool any_loading()const{
        for(int k=0;k<ensemble->count;++k)
            if(sources[size_t(k)]==Source::Loading||sources[size_t(k)]==Source::Waiting)return true;
        return false;
    }
    explicit StageViewport(std::shared_ptr<const dance::Ensemble> project):ensemble(std::move(project)){
        for(int k=0;k<ensemble->count;++k)actors[size_t(k)].request=pool.acquire(k,ensemble->members[size_t(k)].model);
        image.texture=reinterpret_cast<uintptr_t>(this);
        nb::duo_pose.observingStage=true;
    }
    ~StageViewport(){
        nb::duo_pose.observingStage=false;
        stage_refresh_ms.store(0,std::memory_order_relaxed);
        portraitView.release();
        if(raster){
            raster->cancelled.store(true,std::memory_order_release);
            auto expected=raster;
            stage_raster_pending.compare_exchange_strong(expected,nullptr);
            raster.reset();
        }
    }
    // Lightweight 3D face thumbnail renderer sharing the selected actor's loaded Request (zero extra model loads).
    Viewport* active_portrait_viewport(int slot){
        if(!ensemble||slot<0||slot>=ensemble->count)return nullptr;
        auto& src=actors[size_t(slot)];
        if(!src.bones||!src.request)return nullptr;
        if(portraitView.request!=src.request){
            portraitView.release();
            portraitView.request=src.request;
            if(portraitView.poll()!=1){portraitView.release();return nullptr;}
        }
        portraitView.pump_portraits();
        return &portraitView;
    }
    void evaluate_actors(int w,int h,float time){
        auto& duo=nb::duo_pose;
        auto& player=dance::player;
        StageWorlds cast{};
        const bool current=duo.ensembleWorlds.read(cast)&&cast.generation&&cast.sample&&
            cast.generation==player.generation.load()&&player.ensemble.load()==ensemble&&
            cast.time==time&&player.seek.load()<0;
        nb::CrossRigs pair{};
        const bool paired=current&&duo.rigs.read(pair)&&pair.generation==cast.generation;
        const auto editSnap=player.timelineEdit.load(std::memory_order_acquire);
        const uint64_t editVer=player.timelineEditVer.load(std::memory_order_acquire);
        const bool editChanged=(editSnap.get()!=lastEditPtr)||(editVer!=lastEditVer);
        const bool assistGaze=player.assistGaze.load();
        const bool faceInputsChanged=editChanged||(assistGaze!=lastAssistGaze)||(time!=lastFaceTime);
        const bool hasContacts=editSnap&&!editSnap->contacts.empty();
        std::array<bool,6> mirrors{};
        std::array<bool,6> isNative{};
        float contactSup[wuwa_live_timeline::kMaxActors][2]{};
        for(int k=0;k<ensemble->count;++k){
            mirrors[size_t(k)]=player.mirror[size_t(k)].load();
            isNative[size_t(k)]=(ensemble->nativeMask&(1<<k))!=0;
        }
        if(hasContacts&&current){
            for(int k=0;k<ensemble->count;++k){
                nb::DuoPose::StagePose sp{};
                if(duo.stagePoses[size_t(k)].read(sp)&&sp.sample==cast.sample&&sp.generation==cast.generation&&sp.route==StageRoute::Native)
                    isNative[size_t(k)]=true;
            }
            wuwa_live_timeline::compute_contact_hand_suppression(
                editSnap.get(),ensemble->count,mirrors.data(),isNative.data(),time,contactSup);
        }
        bool anyReevaluated=editChanged;
        for(int k=0;k<ensemble->count;++k){
            auto& v=actors[size_t(k)];
            const int state=v.poll();
            if(state<=0){sources[size_t(k)]=state<0?Source::Failed:Source::Loading;continue;}
            if(!current){
                sources[size_t(k)]=(ensemble->nativeMask&(1<<k))?Source::NoNative:Source::Waiting;
                continue;
            }
            nb::DuoPose::StagePose pose{};
            duo.stagePoses[size_t(k)].read(pose);
            const bool exactPose=(pose.sample==cast.sample&&pose.generation==cast.generation&&pose.mirrored==mirrors[size_t(k)]);
            // Fast path: if same sample/mirror/edit and already evaluated cleanly, skip re-evaluating & keep poseRev unchanged!
            if(!editChanged&&cast.sample==lastSample[size_t(k)]&&mirrors[size_t(k)]==lastMirrored[size_t(k)]&&
               ((exactPose&&pose.editPtr==lastStageEditPtr[size_t(k)]&&(lastEvalSrc[size_t(k)]==Source::Legacy||lastEvalSrc[size_t(k)]==Source::Native))||
                (!exactPose&&lastEvalSrc[size_t(k)]==Source::Base))){
                sources[size_t(k)]=lastEvalSrc[size_t(k)];
                continue;
            }
            Skeleton prev{};
            const bool hadPose=poseRev[size_t(k)]!=0;
            if(hadPose)std::copy_n(v.world.begin(),v.bone_count,prev.begin());
            nb::CrossRig extra{};
            const auto* rig=k<2?(paired?(k?&pair.target:&pair.source):nullptr):
                (duo.castRig[size_t(k)].read(extra)?&extra:nullptr);
            const auto& mk=ensemble->members[size_t(k)];
            const int peerSlot=(mk.clip&&mk.clip->sides()==2)?(mk.clipSide==0?k+1:k-1):-1;
            const float* mySup=hasContacts?contactSup[k]:nullptr;
            const float* peSup=(hasContacts&&peerSlot>=0&&peerSlot<ensemble->count)?contactSup[peerSlot]:nullptr;
            sources[size_t(k)]=evaluate_stage(v,*ensemble,k,cast,mirrors[size_t(k)],pose,rig,
                &localPoses[size_t(k)],mySup,peSup);
            lastSample[size_t(k)]=cast.sample;
            lastMirrored[size_t(k)]=mirrors[size_t(k)];
            lastEvalSrc[size_t(k)]=sources[size_t(k)];
            lastStageEditPtr[size_t(k)]=exactPose?pose.editPtr:nullptr;
            anyReevaluated=true;
            if(sources[size_t(k)]==Source::Legacy||sources[size_t(k)]==Source::Native||sources[size_t(k)]==Source::Base){
                if(!hadPose||std::memcmp(prev.data(),v.world.data(),size_t(v.bone_count)*sizeof(Transform))!=0)
                    ++poseRev[size_t(k)];
            }
        }
        lastEditPtr=editSnap.get();
        lastEditVer=editVer;
        // Stage 2A / 2A-r2: evaluate 180-channel face + 5-axis tongue weights independently per actor slot.
        // Same-model actors share only read-only Request morph tables while keeping isolated per-slot Viewport state!
        for(int k=0;k<ensemble->count;++k){
            auto& v=actors[size_t(k)];
            const auto& mk=ensemble->members[size_t(k)];
            if(!v.bones||v.bone_count<=0||!mk.clip)continue;
            if(!faceInputsChanged&&faceInit[size_t(k)]&&tongueInit[size_t(k)])continue;
            FaceWeights nextFace{};
            const float fTime=(std::min)(time,mk.clip->duration());
            wuwa_live_timeline::eval_actor_face_180(mk.clip.get(),mk.clipSide,k,fTime,editSnap.get(),assistGaze,nextFace);
            std::array<int,5> nextTongue{};
            if(stage_model_supports_tongue(mk.model))
                wuwa_live_timeline::eval_actor_tongue(editSnap.get(),k,fTime,nextTongue);
            if(!faceInit[size_t(k)]||v.expression!=nextFace||!tongueInit[size_t(k)]||v.tongue!=nextTongue){
                v.expression=nextFace;
                v.tongue=nextTongue;
                faceInit[size_t(k)]=true;
                tongueInit[size_t(k)]=true;
                ++poseRev[size_t(k)];
            }
        }
        lastFaceTime=time;
        lastAssistGaze=assistGaze;
        // Stage 1C: solve Contact Locks for Base actors (live Legacy/Native actors already solved on game thread)
        // and always compute live ContactDiag (anchors, residual cm, unreachable/Native39 warnings) for the UI.
        if(!hasContacts||!current){
            contactDiags.clear();
        }else if(anyReevaluated||contactDiags.size()!=editSnap->contacts.size()){
            namespace tl=wuwa_live_timeline;
            const auto& lead=ensemble->members[0];
            if(lead.clip){
                const auto& origin=cast.world[0];
                const Q invOrigin=inverse(origin.rotation*lead.clip->parts[lead.clipSide].basis);
                tl::ContactActorView views[6]{};
                bool needBaseSolve=false;
                for(int k=0;k<ensemble->count;++k){
                    auto& v=actors[size_t(k)];
                    const auto src=sources[size_t(k)];
                    const bool ok=(src==Source::Legacy||src==Source::Native||src==Source::Base)&&v.bones&&v.bone_count>0;
                    auto& vw=views[k];
                    vw.isNative=(src==Source::Native)||((ensemble->nativeMask&(1<<k))!=0);
                    vw.mirrored=mirrors[size_t(k)];
                    if(!ok)continue;
                    const int model=ensemble->members[size_t(k)].model;
                    if(model<0||model>=int(std::size(wuwa_live_pose::detail_rigs)))continue;
                    vw.parents=dance::fabric_parents+dance::fabric_starts[model];
                    vw.mapped=v.indices.data();
                    vw.bind=v.bind.data();
                    vw.boneCount=v.bone_count;
                    vw.compWorld=compWorlds[size_t(k)].data();
                    tl::assemble_component_pose(localPoses[size_t(k)].data(),vw.compWorld,vw.parents,v.bone_count);
                    const auto& wk=cast.world[size_t(k)];
                    vw.stageShift=rotate(invOrigin,V3{float(wk.x-origin.x),float(wk.y-origin.y),float(wk.z-origin.z)});
                    vw.stageRot=unit(invOrigin*wk.rotation);
                    vw.stageScale=wk.scale;
                    if(src==Source::Base){
                        vw.local=localPoses[size_t(k)].data();
                        needBaseSolve=true;
                    }
                    vw.valid=true;
                }
                if(needBaseSolve){
                    std::array<Skeleton,6> before{};
                    for(int k=0;k<ensemble->count;++k)
                        if(sources[size_t(k)]==Source::Base&&actors[size_t(k)].bone_count>0)
                            std::copy_n(actors[size_t(k)].world.begin(),actors[size_t(k)].bone_count,before[size_t(k)].begin());
                    tl::solve_stage_contacts(editSnap.get(),time,views,ensemble->count,&contactDiags,true);
                    for(int k=0;k<ensemble->count;++k){
                        if(sources[size_t(k)]!=Source::Base||!views[k].valid)continue;
                        auto& v=actors[size_t(k)];
                        std::copy_n(localPoses[size_t(k)].begin(),v.bone_count,v.world.begin());
                        to_stage(v,cast,k,lead.clip->parts[lead.clipSide].basis);
                        if(std::memcmp(before[size_t(k)].data(),v.world.data(),size_t(v.bone_count)*sizeof(Transform))!=0)
                            ++poseRev[size_t(k)];
                    }
                }else{
                    tl::solve_stage_contacts(editSnap.get(),time,views,ensemble->count,&contactDiags,false);
                }
            }
        }
        if(fitOnLoad&&std::none_of(sources.begin(),sources.begin()+ensemble->count,
                [](Source s){return s==Source::Loading;}))fit(w,h);
    }

    // Current shoe-sole stage position for "取当前落点" (model-adaptive, mirror-aware).
    bool sole_stage_pos(int slot,wuwa_live_timeline::ContactLimb footLimb,bool mirrored,V3& outPos)const{
        if(!ensemble||slot<0||slot>=ensemble->count||shown.width<=0||!shown.drawn[size_t(slot)])return false;
        const auto& v=actors[size_t(slot)];
        if(!v.bones||v.bone_count<=0)return false;
        const auto eff=mirrored?wuwa_live_timeline::mirror_contact_limb(footLimb):footLimb;
        const int aj=wuwa_live_timeline::contact_limb_joint(eff);
        const int ab=v.indices[size_t(aj)];
        if(ab<0||ab>=v.bone_count)return false;
        const V3 soleLocal=wuwa_live_timeline::compute_sole_local_offset(v.bind.data(),v.bone_count,v.indices.data(),eff);
        const auto& t=shown.world[size_t(slot)][size_t(ab)];
        outPos=t.position+rotate(t.rotation,soleLocal);
        return wuwa_live_pose::finite(outPos);
    }
    RenderSig make_sig(int w,int h)const{
        RenderSig s{};
        s.w=w;s.h=h;s.selected=selected;s.dim=dim;s.cam=camera;s.valid=true;
        for(int k=0;k<ensemble->count;++k){
            s.drawn[size_t(k)]=drawn(k);
            s.poseRev[size_t(k)]=poseRev[size_t(k)];
        }
        return s;
    }
    // Synchronous render path (used by offline unit tests; preserves exact requested width/height).
    void render(int w,int h,float time){
        evaluate_actors(w,h,time);
        const auto sig=make_sig(w,h);
        if(sig==lastSubmitted&&image.width==w&&image.height==h&&!error)return;
        image.width=w;image.height=h;
        if(error)return;
        try{
            gpu.begin(image,camera);
            for(int k=0;k<ensemble->count;++k){
                if(drawn(k))
                    gpu.actor(actors[size_t(k)],k,dim&&selected!=k?.68f:1.f,poseRev[size_t(k)]);
            }
            gpu.download(image);
            lastSubmitted=sig;
            shown.width=w;shown.height=h;shown.camera=camera;shown.error=S_OK;
            std::memcpy(shown.matrix,gpu.constants.matrix,sizeof(shown.matrix));
            shown.hit=image.hit;
            for(int k=0;k<ensemble->count;++k){
                shown.drawn[size_t(k)]=drawn(k);
                if(drawn(k)){
                    const auto& v=actors[size_t(k)];
                    std::copy_n(v.world.begin(),v.bone_count,shown.world[size_t(k)].begin());
                }
            }
        }catch(HRESULT hr){error=hr;gpu={};image.hit.clear();shown.hit.clear();}
    }
    // Pull any completed background frame into image.pixels + shown without blocking.
    bool acquire(){
        if(!raster)return false;
        auto& job=*raster;
        std::scoped_lock lock(job.mutex);
        if(!job.hasReady)return image.width>0&&image.height>0&&!image.pixels.empty();
        job.hasReady=false;
        error=job.ready.error;
        if(!error){
            shown.width=job.ready.width;
            shown.height=job.ready.height;
            shown.camera=job.ready.camera;
            std::memcpy(shown.matrix,job.ready.matrix,sizeof(shown.matrix));
            shown.drawn=job.ready.drawn;
            shown.hit.swap(job.ready.hit);
            image.pixels.swap(job.ready.pixels);
            image.width=shown.width;
            image.height=shown.height;
            for(int k=0;k<ensemble->count;++k){
                if(shown.drawn[size_t(k)]){
                    const int bc=actors[size_t(k)].bone_count;
                    if(bc>0)std::copy_n(job.ready.world[size_t(k)].begin(),bc,shown.world[size_t(k)].begin());
                }
            }
        }else{
            image.pixels.clear();image.hit.clear();shown.hit.clear();
            image.width=image.height=0;
        }
        return image.width>0&&image.height>0&&!image.pixels.empty();
    }
    // Non-blocking UI path: evaluates lightweight pose/dirty state, acquires finished frame,
    // and submits to background run_raster() ONLY when pose/camera/visibility/size actually changed.
    bool present(int logicalW,int logicalH,float dpiScale,float time){
        int rw{},rh{};
        cap_stage_size(logicalW,logicalH,dpiScale,rw,rh);
        evaluate_actors(rw,rh,time);
        const bool haveFrame=acquire();
        if(error)return false;
        const auto sig=make_sig(rw,rh);
        if(sig==lastSubmitted)return haveFrame;
        if(!raster){
            raster=std::make_shared<StageRaster>();
            raster->count=ensemble->count;
        }
        {
            std::scoped_lock lock(raster->mutex);
            raster->reqWidth=rw;raster->reqHeight=rh;
            raster->reqSelected=selected;raster->reqDim=dim;raster->reqCamera=camera;
            for(int k=0;k<ensemble->count;++k){
                auto& dst=raster->reqActors[size_t(k)];
                dst.drawn=drawn(k);
                dst.poseRev=poseRev[size_t(k)];
                dst.request=actors[size_t(k)].request;
                dst.boneCount=actors[size_t(k)].bone_count;
                if(dst.drawn&&dst.boneCount>0){
                    std::copy_n(actors[size_t(k)].world.begin(),dst.boneCount,dst.world.begin());
                    dst.expression=actors[size_t(k)].expression;
                    dst.tongue=actors[size_t(k)].tongue;
                }
            }
            raster->requested=true;
        }
        lastSubmitted=sig;
        stage_raster_pending.store(raster);
        notify_raster();
        return haveFrame;
    }
    // Skin only a single vertex on demand for picking (eliminates multi-MB skinned copies per frame).
    static V3 skin_vertex(const Viewport& v,const Skeleton& world,unsigned vertIdx){
        const auto& vx=v.vertices[vertIdx];
        const V3 orig=vx.point;
        V3 p{};
        for(int j=0;j<4&&vx.weight[j]>0;++j){
            const int b=int(vx.bone[j]);
            const auto& ref=v.bind[size_t(b)];
            const auto& t=world[size_t(b)];
            const V3 ratio{t.scale.x/ref.scale.x,t.scale.y/ref.scale.y,t.scale.z/ref.scale.z};
            const auto dir=[&](V3 axis){
                return rotate(t.rotation,product(rotate(inverse(ref.rotation),axis),ratio));
            };
            const V3 mx=dir(axes[0]),my=dir(axes[1]),mz=dir(axes[2]);
            const V3 d=orig-ref.position;
            p=p+(t.position+mx*d.x+my*d.y+mz*d.z)*vx.weight[j];
        }
        return p;
    }
    // Intersect the eye ray with the original triangle on the currently displayed frame.
    void pick(int x,int y){
        const int pw=shown.width>0?shown.width:image.width;
        const int ph=shown.height>0?shown.height:image.height;
        const auto& hitBuf=shown.hit.empty()?image.hit:shown.hit;
        const auto& cam=shown.width>0?shown.camera:camera;
        if(x<0||y<0||x>=pw||y>=ph||hitBuf.empty())return;
        const unsigned code=hitBuf[size_t(y)*size_t(pw)+size_t(x)];
        const int slot=int(code>>26)-1;
        const unsigned tri=(code&0x3ffffffu)-1;
        if(slot<0||slot>=ensemble->count||!visible[size_t(slot)])return;
        auto& v=actors[size_t(slot)];
        if(!v.bones||tri>=v.request->data[4]/3)return;
        if(slot!=selected){selected=slot;bone=-1;return;}
        if(shown.width>0&&!shown.drawn[size_t(slot)])return;
        const auto& world=shown.width>0?shown.world[size_t(slot)]:v.world;
        const auto* t=v.triangles+3*tri;
        const auto a=skin_vertex(v,world,t[0]),b=skin_vertex(v,world,t[1]),c=skin_vertex(v,world,t[2]);
        const V3 delta=(cam.rolled_right()*(2*x+1.f-pw)+cam.rolled_up()*(ph-2*y-1.f))*(1.f/(pw*cam.effective_focal()));
        const V3 origin=cam.focus+cam.front()*cam.distance+(cam.perspective?V3{}:delta*cam.distance);
        const V3 ray=(cam.perspective?delta:V3{})-cam.front();
        const auto p=cross(ray,c-a),q=cross(origin-a,b-a);
        const float det=dot(b-a,p);
        if(std::abs(det)<1e-7f)return;
        const float u=dot(origin-a,p)/det,vv=dot(ray,q)/det;
        const float weights[]{1-u-vv,u,vv};
        std::array<float,512> scores{};
        for(int i=0;i<3;++i){
            const auto& vertex=v.vertices[t[i]];
            for(int j=0;j<4&&vertex.weight[j]>0;++j)
                scores[size_t(vertex.bone[j])]+=vertex.weight[j]*weights[i];
        }
        bone=int(std::max_element(scores.begin(),scores.end())-scores.begin());
    }
    void pick_logical(float mx,float my,float logicalW,float logicalH){
        if(logicalW<=0.f||logicalH<=0.f||shown.width<=0||shown.height<=0)return;
        const int px=std::clamp(int(mx*float(shown.width)/logicalW),0,shown.width-1);
        const int py=std::clamp(int(my*float(shown.height)/logicalH),0,shown.height-1);
        pick(px,py);
    }
    // Nearest distance (cm) from a selected actor's body joint to any other visible drawn actor's body joints.
    struct ProximityInfo {
        bool valid{};
        int partnerSlot{-1};
        int partnerJoint{-1};
        float distanceCm{9999.f};
        V3 selfPos{},partnerPos{};
    };
    ProximityInfo closest_partner_joint(int selSlot,int selJoint)const{
        ProximityInfo best{};
        if(!ensemble||selSlot<0||selSlot>=ensemble->count||selJoint<0||selJoint>=22)return best;
        if(shown.width<=0||!shown.drawn[size_t(selSlot)])return best;
        const auto& sv=actors[size_t(selSlot)];
        if(!sv.bones)return best;
        const V3 sp=shown.world[size_t(selSlot)][size_t(sv.indices[size_t(selJoint)])].position;
        for(int k=0;k<ensemble->count;++k){
            if(k==selSlot||!visible[size_t(k)]||!shown.drawn[size_t(k)])continue;
            const auto& ov=actors[size_t(k)];
            if(!ov.bones)continue;
            for(int j=0;j<22;++j){
                const V3 op=shown.world[size_t(k)][size_t(ov.indices[size_t(j)])].position;
                const float d=length(op-sp);
                if(d<best.distanceCm){
                    best={true,k,j,d,sp,op};
                }
            }
        }
        return best;
    }
};
}
