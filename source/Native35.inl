namespace native35 {
struct Evaluation {
    uint64_t generation;
    uintptr_t mesh,asset,mainAnim;
    int side;
};
// One route per actor. Publish only after the animation host accepts input.
// A bound actor never gets late cached cloth, even on repeated final-pose reads.
class Route {
    std::mutex guard;
    Evaluation accepted{};
    uint64_t tick{};
public:
    void publish(Evaluation e,uint64_t frameTick){
        std::scoped_lock lock(guard);
        accepted=e;tick=frameTick;
    }
    void clear(){
        std::scoped_lock lock(guard);
        accepted={};tick=0;
    }
    enum class Mode { Legacy, Native, Missing };
    Mode mode(const CrossRig& rig,const choreography::Frame& frame,int side){
        std::scoped_lock lock(guard);
        if(!accepted.generation||accepted.generation!=frame.generation)return Mode::Legacy;
        return accepted.mesh==rig.mesh&&accepted.asset==rig.asset&&accepted.side==side&&
               tick==frame.tick?Mode::Native:Mode::Missing;
    }
    bool is_native(uint64_t generation,uint64_t frameTick){
        std::scoped_lock lock(guard);
        return accepted.generation&&accepted.generation==generation&&tick==frameTick;
    }
};
struct NoPostMagnet { void operator()(pose::Transform*) const noexcept {} };
template<class MirrorFn,class PostMagnetFn=NoPostMagnet>
inline bool finish(Route::Mode mode,const wuwa_live_dance::Clip& clip,const choreography::Frame& frame,
                   int side,const pose::Transform* evaluated,pose::Transform* output,int count,
                   bool pov,wuwa_live_dance::LiveFabric& fabric,bool cloth,const char*& applied,
                   bool ownStage,bool mirrored,MirrorFn&& mirrorPose,int castIndex=-1,
                   const wuwa_live_timeline::TimelineEdit* edit=nullptr,
                   const float* myContactSuppress=nullptr,const float* peerContactSuppress=nullptr,
                   PostMagnetFn&& postMagnet=PostMagnetFn{}){
    if(mode==Route::Mode::Missing)return false;
    auto applyEdit=[&](pose::Transform* dst){
        if(!edit||castIndex<0)return;
        const int model=side?clip.reply:clip.lead;
        if(model<0||model>=int(std::size(pose::detail_rigs)))return;
        const auto ep=wuwa_live_timeline::eval_actor_pose(edit,castIndex,frame.time);
        if(!ep.active)return;
        const auto& p=clip.parts[side];
        const auto& w=frame.world[side];
        const auto& origin=ownStage?w:frame.world[0];
        const pose::Q stage=origin.rotation*(ownStage?p.basis:clip.parts[0].basis);
        const pose::Q stageToComp=pose::unit(pose::inverse(w.rotation)*stage);
        wuwa_live_timeline::apply_pose_to_local(dst,count,pose::detail_rigs[model].mapped.data(),ep,stageToComp);
    };
    if(mode==Route::Mode::Native){
        std::copy_n(evaluated,count,output);
        applyEdit(output);
        postMagnet(output);
        applied="native";
        return true;
    }
    if(!clip.apply(frame,side,output,count,pov,ownStage,castIndex))return false;
    applyEdit(output);
    if(mirrored&&!mirrorPose(output))return false;
    const int peerActorSlot=(castIndex>=0&&clip.sides()==2)?(side==0?castIndex+1:castIndex-1):-1;
    applied=fabric.apply(clip,frame,side,output,cloth,ownStage,!mirrored,edit,castIndex,peerActorSlot,
                         myContactSuppress,peerContactSuppress,std::forward<PostMagnetFn>(postMagnet));
    return true;
}
// Validate the Studio actor before letting Poser evaluate its compiled motion.
inline bool compatible(Evaluation e,const CrossRig& rig,int id,const std::string& meshName,
              const std::vector<std::string>& namesInOrder,const std::vector<int32_t>& parents,const std::vector<Group>& groups){
        body::Topology topology{};
        if(!e.generation||!e.mainAnim||!e.mesh||!e.asset||e.side<0||e.side>1||
           e.mesh!=rig.mesh||e.asset!=rig.asset||rig.count<1||rig.count>512||
           parents.size()!=size_t(rig.count)||!body::PrepareTopology(parents,&topology))return false;
        std::string order;
        for(auto& name:namesInOrder)order+=(order.empty()?"":",")+name;
        const auto sig=signature(groups);
        for(auto& profile:candidates){
            if(id!=profile.model||meshName!=profile.mesh||order!=profile.boneOrder||sig!=profile.signature)continue;
            if(wuwa_live_dance::fabric_starts[id+1]-wuwa_live_dance::fabric_starts[id]!=rig.count||
               !std::equal(parents.begin(),parents.end(),wuwa_live_dance::fabric_parents+wuwa_live_dance::fabric_starts[id]))return false;
            std::array<uint8_t,512> command{};
            for(int bone:rig.index){
                if(bone<0||bone>=rig.count)return false;
                for(;bone>=0;bone=parents[bone])command[bone]=1;
            }
            for(int root:profile.roots)if(root>=rig.count||command[root])return false;
            return true;
        }
        return false;
}
}
