#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "WuWaLiveNativeBones.hpp"
#include <fstream>
#include <iostream>
#include <vector>
#include <stdexcept>
namespace n=wuwa_live_native_bones;
using namespace wuwa_live_pose;
struct Model{
 int id;
 n::CrossRig rig{};
 std::vector<Transform> base;
 V3 right,front;
 bool load(std::istream& f){
   int count;
   if(!(f>>id>>count>>rig.upper_neck))return false;
   rig.count=count;rig.mesh=id+1;rig.asset=id+100;
   for(int& i:rig.index)f>>i;
   for(int& i:rig.tip_index)f>>i;
   std::vector<int> parents(count);base.resize(count);auto cs=base;
   for(int i=0;i<count;++i){
     auto& t=base[i];auto& q=t.rotation;auto& p=t.position;auto& s=t.scale;
     f>>parents[i]>>q.x>>q.y>>q.z>>q.w>>p.x>>p.y>>p.z>>s.x>>s.y>>s.z;
     cs[i]=i?n::grip_compose(cs[parents[i]],t):t;
   }
   for(size_t i=0;i<n::cross_bones;++i){
     int ix=rig.index[i];rig.reference[i]=cs[ix];int p=parents[ix];
     if(i==7&&rig.upper_neck>=0)p=parents[p];
     rig.parent[i]=p<0?-1:int(std::find(rig.index.begin(),rig.index.end(),p)-rig.index.begin());
   }
   for(size_t i=0;i<8;++i)if(rig.tip_index[i]>=0)rig.tip_reference[i]=cs[rig.tip_index[i]];
   if(!f||!n::cross_rig_valid(rig))throw std::runtime_error("invalid rig");
   right=cs[rig.index[20]].position-cs[rig.index[16]].position;right.z=0;right=unit(right);front=cross(right,axes[2]);
   return true;
 }
 V3 world(V3 p)const{return {dot(p,front),dot(p,right),p.z};}
 V3 local(V3 p)const{return front*p.x+right*p.y+axes[2]*p.z;}
 V3 at(int i)const{return world(rig.reference[i].position);}
 float arm(int h)const{int a=9+4*h;return length(at(a)-at(a+1))+length(at(a+1)-at(a+2));}
 bool reach(int h,V3 goal)const{
   float d=length(at(9+4*h)-goal);
   return d<arm(h)*.95f&&d>std::abs(length(at(9+4*h)-at(10+4*h))-length(at(10+4*h)-at(11+4*h)))+.01f;
 }
};
