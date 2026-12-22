#pragma once
#include "native_physics_actor.h"

// WuWaLive .36. Both components must use the same native actor definition.
namespace wuwa_live_native_bones::native36 {
struct Participant {
    wwp_playback::native_physics::Actor* actor;
    const char* model;
    const char* const* bones;
};
template<class Slots,class Connect>
bool attachScene(const Slots& sceneSlots,Connect connect){
    if(sceneSlots.empty()||sceneSlots.size()>2)return false;
    Participant cast[2]{};
    std::vector<const char*> boneLabels[2];
    for(size_t i=0;i<sceneSlots.size();++i){
        auto& a=*sceneSlots[i];
        if(!a.nativeRegistered||!a.nativePrepared||a.boneNames.size()!=a.native.topology.count||
           a.bodyModel.empty())return false;
        for(const auto& name:a.boneNames)boneLabels[i].push_back(name.c_str());
        cast[i]={&a.native,a.bodyModel.c_str(),boneLabels[i].data()};
    }
    return connect(cast,int(sceneSlots.size()),sizeof(wwp_playback::native_physics::Actor));
}
}


