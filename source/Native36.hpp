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
    std::shared_ptr<const dance::Clip> clip;
    uint64_t pendingTick{};
    bool pending{};
    host::Actor* peer{};
    static bool sample(void* data,host::Snapshot& timing,bool feed){
        auto& track=*static_cast<Track*>(data);
        track.pending=false;
        if(feed&&track.peer&&(!track.peer->ready.load()||track.peer->error.load()||
            track.peer->admission_closed.load()))return false;
        const auto& key=track.key;
        choreography::Frame frame{};
        if(!track.current()||!duo_pose.hands.read(frame)||frame.generation!=key.generation||
           frame.kind!=wuwa_live_duo::Duet||GetTickCount64()>frame.tick+300)return false;
        // Keep the F11 clock and stage. Upstream owns all local motion and FK.
        const auto& world=frame.world[key.side];
        const auto& origin=frame.world[0];
        const pose::V3 shift{float(origin.x-world.x),float(origin.y-world.y),float(origin.z-world.z)};
        if(!(pose::length(shift)<4400&&std::abs(world.scale.x-1)<.001f&&
             std::abs(world.scale.y-1)<.001f&&std::abs(world.scale.z-1)<.001f))return false;
        const auto inv=pose::inverse(world.rotation);
        const auto offset=pose::rotate(inv,shift+pose::V3{0,0,track.clip->height(key.side)});
        const auto relative=inv*origin.rotation*track.clip->parts[0].basis*pose::inverse(track.clip->parts[key.side].basis);
        timing.seconds=frame.time;
        timing.placement={offset.x,offset.y,offset.z,2.0*std::atan2(relative.z,relative.w)*180.0/3.141592653589793,false};
        track.pendingTick=frame.tick;
        track.pending=feed;
        return true;
    }
    bool current()const{
        return dance::player.generation.load()==key.generation&&dance::player.active.load()==clip&&
            duo_pose.failed.load()!=key.generation&&
            (key.side?duo_pose.partner:duo_pose.player).load()==key.mesh;
    }
    static void accepted(void* data){
        auto& track=*static_cast<Track*>(data);
        if(!std::exchange(track.pending,false)||!track.current())return;
        duo_pose.nativeRoute[track.key.side].publish(track.key,track.pendingTick);
    }
public:
    bool prepare(host::Actor& actor,int side,const CrossRigs& pair,const std::shared_ptr<const dance::Clip>& motion,
                 const char* model,const char* const* boneNames){
        const auto& b=actor.binding;
        const auto& target=actor.target;
        const auto& rig=side?pair.target:pair.source;
        if(!model||!boneNames||!actor.prepared||!actor.function_witnesses_verified.load()||
           actor.live_body.sample||actor.admission_closed.load()||actor.error.load()||
           actor.ready.load()||actor.warmup_samples.load()||!b.group_count||b.group_count>b.groups.size()||
           !b.converter_offset||!actor.node||b.target.address!=rig.mesh||b.main_anim.address!=target.main_anim||
           target.mesh!=rig.mesh||target.mesh_asset!=rig.asset||b.bone_count!=uint32_t(rig.count)||
           b.bone_count!=actor.topology.count||b.bone_count>512||!motion->parts[side].matches(rig))return false;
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
        clip=motion;
        key={pair.generation,rig.mesh,rig.asset,target.main_anim,side};
        const auto first=actor.topology.parents.begin();
        return current()&&native35::compatible(key,rig,side?clip->reply:clip->lead,model,order,
                                        std::vector<int32_t>(first,first+rig.count),groups);
    }
    host::BodySource callbacks(host::Actor* partner){peer=partner;return {this,sample,accepted};}
};
class Session {
    std::unique_ptr<Track> tracks[2];
    host::Actor* owners[2]{};
public:
    bool attach(const Participant* cast,int count){
        auto clip=dance::player.active.load();
        CrossRigs pair{};
        if(!cast||owners[0]||owners[1]||!clip||count!=clip->nativeCount()||count<1||count>2||
           !duo_pose.rigs.read(pair)||!pair.generation)return false;
        for(int i=0;i<count;++i){
            const int side=clip->nativeSide(i);
            tracks[side]=std::make_unique<Track>();
            const auto& p=cast[i];
            if(!p.actor||!tracks[side]->prepare(*p.actor,side,pair,clip,p.model,p.bones))return false;
        }
        for(int i=0;i<count;++i){
            const int side=clip->nativeSide(i);
            owners[side]=cast[i].actor;
            owners[side]->live_body=tracks[side]->callbacks(count==2?cast[1-i].actor:nullptr);
        }
        return true;
    }
    bool detach(){
        for(auto* actor:owners)if(actor&&(!actor->admission_closed.load()||!host::Restored(*actor)))return false;
        for(int i=0;i<2;++i)if(owners[i]){
            duo_pose.nativeRoute[i].clear();
            owners[i]->live_body={};owners[i]=nullptr;tracks[i].reset();
        }
        return true;
    }
};
}
