#pragma once
#include "../third_party/WuWa-Poser/playback/live_body_scene.h"
#include "WuWaLiveNativeBones.hpp"

namespace wuwa_live_native_bones::native36 {
namespace host=wwp_playback::native_physics;
namespace dance=wuwa_live_dance;
namespace graph=native_graph_binding;

// The owner attaches before opening graph dispatch and detaches after drain.
// The actor stays owned by the animation host throughout the session.
class Track {
    native35::Evaluation key{};
    std::shared_ptr<const dance::Ensemble> ens;
    std::shared_ptr<const dance::Clip> clip;
    int castIdx{},groupLead{};
    bool ownStage{};
    uint64_t pendingTick{};
    bool pending{};
    std::array<host::Actor*,dance::max_cast> peers{};
    int peerCount{};
    static bool sample(void* data,host::Snapshot& timing,bool feed){
        auto& track=*static_cast<Track*>(data);
        track.pending=false;
        if(feed){
            for(int i=0;i<track.peerCount;++i){
                auto* peer=track.peers[i];
                if(peer&&(!peer->ready.load()||peer->error.load()||peer->admission_closed.load()))return false;
            }
        }
        const auto& key=track.key;
        choreography::Frame frame{};
        if(!track.current()||!duo_pose.hands.read(frame)||frame.generation!=key.generation||
           frame.kind!=wuwa_live_duo::Duet||GetTickCount64()>frame.tick+300)return false;
        // Keep the F11 clock and stage. Upstream owns all local motion and FK.
        DuoPose::CastWorlds cw{};
        const bool haveCw=duo_pose.ensembleWorlds.read(cw)&&cw.generation==frame.generation;
        const auto& world=haveCw?cw.world[track.castIdx]:frame.world[key.side];
        const auto& origin=track.ownStage?world:(haveCw?cw.world[track.groupLead]:frame.world[0]);
        const pose::V3 shift=track.ownStage?pose::V3{}:pose::V3{float(origin.x-world.x),float(origin.y-world.y),float(origin.z-world.z)};
        if(!(pose::length(shift)<4400&&std::abs(world.scale.x-1)<.001f&&
             std::abs(world.scale.y-1)<.001f&&std::abs(world.scale.z-1)<.001f))return false;
        const auto inv=pose::inverse(world.rotation);
        const auto offset=pose::rotate(inv,shift+pose::V3{0,0,track.clip->height(key.side,track.castIdx)});
        const double yawDeg=track.ownStage?0.0:[&]{
            const auto relative=inv*origin.rotation*track.clip->parts[0].basis*pose::inverse(track.clip->parts[key.side].basis);
            return 2.0*std::atan2(relative.z,relative.w)*180.0/3.141592653589793;
        }();
        timing.seconds=(std::min)(frame.time,track.clip->duration());
        timing.placement={offset.x,offset.y,offset.z,yawDeg,false};
        track.pendingTick=frame.tick;
        track.pending=feed;
        return true;
    }
    bool current()const{
        const auto mesh=(castIdx==0?duo_pose.player:(castIdx==1?duo_pose.partner:duo_pose.castMesh[castIdx])).load();
        return dance::player.generation.load()==key.generation&&dance::player.ensemble.load()==ens&&
            duo_pose.failed.load()!=key.generation&&mesh==key.mesh;
    }
    static void accepted(void* data){
        auto& track=*static_cast<Track*>(data);
        if(!std::exchange(track.pending,false)||!track.current())return;
        duo_pose.nativeRoute[track.castIdx].publish(track.key,track.pendingTick);
    }
public:
    bool prepare(host::Actor& actor,int index,const dance::EnsembleMember& mem,const CrossRig& rig,
                 uint64_t generation,const std::shared_ptr<const dance::Ensemble>& ensemble,
                 const char* model,const char* const* boneNames){
        const auto& b=actor.binding;
        const auto& target=actor.target;
        const int side=mem.clipSide;
        if(!model||!boneNames||!mem.clip||!actor.prepared||!actor.function_witnesses_verified.load()||
           actor.live_body.sample||actor.admission_closed.load()||actor.error.load()||
           actor.ready.load()||actor.warmup_samples.load()||!b.group_count||b.group_count>b.groups.size()||
           !b.converter_offset||!actor.node||b.target.address!=rig.mesh||b.main_anim.address!=target.main_anim||
           target.mesh!=rig.mesh||target.mesh_asset!=rig.asset||b.bone_count!=uint32_t(rig.count)||
           b.bone_count!=actor.topology.count||b.bone_count>512||!mem.clip->parts[side].matches(rig))return false;
        std::vector<native35::Group> groups;
        for(uint32_t i=0;i<b.group_count;++i){
            const auto& src=b.groups[i];
            const char* input=nullptr;
            switch(src.alpha_type){
                case ww_game_compat::AlphaTypeCurve:input="Curve";break;
                case ww_game_compat::AlphaTypeBool:input="Bool";break;
                case ww_game_compat::AlphaTypeFloat:input="Float";break;
                default:return false;
            }
            groups.push_back({"KawaiiPhysicsGroup",input,src.curve_name,src.root_bones});
        }
        std::vector<std::string> order;
        for(int i=0;i<rig.count;++i){
            if(!boneNames[i])return false;
            order.emplace_back(boneNames[i]);
        }
        ens=ensemble;
        clip=mem.clip;
        castIdx=index;
        groupLead=mem.groupLead;
        ownStage=mem.ownStage;
        key={generation,rig.mesh,rig.asset,target.main_anim,side};
        const auto first=actor.topology.parents.begin();
        return current()&&native35::compatible(key,rig,mem.model,model,order,
                                        std::vector<int32_t>(first,first+rig.count),groups);
    }
    host::BodySource callbacks(const Participant* cast,int count,int selfIdx){
        peerCount=0;
        for(int j=0;j<count;++j)if(j!=selfIdx&&cast[j].actor&&peerCount<dance::max_cast)peers[peerCount++]=cast[j].actor;
        return {this,sample,accepted};
    }
};
class Session {
    std::array<std::unique_ptr<Track>,dance::max_cast> tracks{};
    std::array<host::Actor*,dance::max_cast> owners{};
public:
    bool attach(const Participant* cast,int count){
        auto ens=dance::player.ensemble.load();
        CrossRigs pair{};
        for(auto* o:owners)if(o)return false;
        if(!cast||!ens||count<1||count>dance::max_cast||count!=ens->nativeCount()||
           !duo_pose.rigs.read(pair)||!pair.generation)return false;
        std::array<int,dance::max_cast> indices{};
        int found=0;
        for(int k=0;k<ens->count;++k)if(ens->nativeMask&(1<<k))indices[found++]=k;
        if(found!=count)return false;
        for(int i=0;i<count;++i){
            const int idx=indices[i];
            CrossRig rig{};
            if(idx==0)rig=pair.source;
            else if(idx==1)rig=pair.target;
            else if(!duo_pose.castRig[idx].read(rig))return false;
            tracks[idx]=std::make_unique<Track>();
            const auto& p=cast[i];
            if(!p.actor||!tracks[idx]->prepare(*p.actor,idx,ens->members[idx],rig,pair.generation,ens,p.model,p.bones)){
                for(auto& tr:tracks)tr.reset();
                return false;
            }
        }
        for(int i=0;i<count;++i){
            const int idx=indices[i];
            owners[idx]=cast[i].actor;
            owners[idx]->live_body=tracks[idx]->callbacks(cast,count,i);
        }
        return true;
    }
    bool detach(){
        for(auto* actor:owners)if(actor&&(!actor->admission_closed.load()||!host::Restored(*actor)))return false;
        for(int i=0;i<dance::max_cast;++i)if(owners[i]){
            duo_pose.nativeRoute[i].clear();
            owners[i]->live_body={};owners[i]=nullptr;tracks[i].reset();
        }
        return true;
    }
};
}
