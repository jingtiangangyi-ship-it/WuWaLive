#pragma once

#include "layers/Response.hpp"
#include "Geometry.hpp"
namespace fabric_fit {
using namespace layers;
using namespace drape;

const int threads=std::clamp(int(std::thread::hardware_concurrency()/2),1,6);
#include "hinges.inl"
struct Selection{
    vector<Hinge> hinges;
    Surface surf;
    vector<int> owner,active,verts;
    int groups=0;
    bool linked[12][12]{};
    Selection(const Garment& g):surf(g),owner(g.count){
        auto& m=surf.source;
        for(auto& l:surf.layer)l={};
        static constexpr std::pair<int,int> roots[]={
#include "roots.inl"
        };
        bool main=false;
        for(auto [id,b]:roots)if(id==g.model.id){
            if(g.mesh.kind[b]==Skirt)main=true;
            else owner[b]=++groups;
        }
        if(main)++groups;
        for(int j=1;j<g.count;j++){
            if(main&&g.mesh.kind[j]==Skirt)owner[j]=groups;
            if(!owner[j]&&g.mesh.kind[j]==g.mesh.kind[g.parents[j]])owner[j]=owner[g.parents[j]];
            if(owner[j])active.push_back(j);
        }
        if(groups>=Leg)throw std::runtime_error("Check panel roots");
        vector<int> remap(m.samples.size(),-1);
        vector<SamplePoint> kept;
        for(auto face:m.triangles){
            int part=0;
            if(m.samples[face[0]].kind==Leg)part=Leg;
            else{
                float w[12]{};
                for(auto j:face){
                    auto& v=m.samples[j];
                    for(int k=0;k<4;k++)if(v.weight[k]>0)w[owner[v.bone[k]]]+=v.weight[k];
                }
                part=int(std::max_element(w,w+12)-w);
                if(!part||w[part]<1.5f)continue;
            }
            for(auto& j:face){
                if(remap[j]<0){
                    remap[j]=int(kept.size());
                    if(part!=Leg)verts.push_back(remap[j]);
                    kept.push_back(m.samples[j]);
                }
                j=remap[j];
            }
            surf.layer[part].faces.push_back(face);
        }
        m.samples.swap(kept);
        vector<int> previous(m.samples.size());
        for(int i=1;i<=groups;i++)for(auto tri:surf.layer[i].faces)for(auto j:tri){
            if(previous[j]&&previous[j]!=i)linked[previous[j]][i]=true;
            previous[j]=i;
        }
        std::cout<<"groups ";
        for(auto& l:surf.layer)if(!l.faces.empty()){
            l.split(m,0,int(l.faces.size()));
            std::cout<<l.faces.size()<<" ";
        }
        hinges=hingesFor(surf);
        std::cout<<" hinges "<<hinges.size()<<" verts "<<verts.size()<<std::endl;
    }
};
}

