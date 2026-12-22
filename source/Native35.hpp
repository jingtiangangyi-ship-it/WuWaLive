#pragma once
#include "../third_party/WuWa-Poser/playback/native_kawaii_pose.h"
#include "../third_party/WuWa-Poser/engine_ue4/pose_full_body.h"
#include <vector>
#include <string>
namespace wuwa_live_native_bones::native35 {
namespace body=wwp_ue::full_body;
struct Candidate {
    int model;
    const char *mesh,*graph,*boneOrder,*signature;
    std::vector<int> roots;
};
inline const Candidate candidates[]={
#include "NativeGraphs.inl"
};
// Adapted from WuWa Poser NativeGraphBinding.Activation. Repeated groups matter.
struct Group {
    std::string type,alpha,curve;
    std::vector<std::string> roots;
};
inline std::string signature(std::vector<Group> groups){
    std::vector<std::string> rows;
    for(auto& g:groups){
        for(auto& name:g.roots)for(char& c:name)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        std::sort(g.roots.begin(),g.roots.end());
        std::string row=g.type+"|"+g.alpha+"|"+(g.alpha=="Curve"?g.curve:"")+"|";
        for(size_t i=0;i<g.roots.size();++i)row+=(i?",":"")+g.roots[i];
        rows.push_back(row);
    }
    std::sort(rows.begin(),rows.end());
    std::string result;
    for(size_t i=0;i<rows.size();++i)result+=(i?";":"")+rows[i];
    return result;
}
}
