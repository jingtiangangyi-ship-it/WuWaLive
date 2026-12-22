#include "model.hpp"
#include <string>
template<class T> void read(std::istream& f,T* data,size_t count){
 if(!f.read((char*)data,sizeof(T)*count))throw std::runtime_error("short input");
}
int main(int argc,char** argv)try{
 std::ifstream stream("input.txt");
 std::vector<Model> models;
 for(Model m;m.load(stream);)models.push_back(m);
 if(argc!=2)return 1;
 {
  constexpr bool trial=false;
  std::ifstream file(argv[1],std::ios::binary);
  int h[3]; read(file,h,3);
  std::ofstream cache(std::string(argv[1])+".local",std::ios::binary);
  cache.write((char*)h,sizeof(h));
  for(int role=1;role<=2;role++){
   int id=h[role];
   auto& m=models.at(id);
   int ix[54];read(file,ix,54);
   int frames=h[0],count=m.rig.count;
   std::vector<Q> q(frames*54);
   std::vector<V3> travel(frames);
   read(file,q.data(),q.size());read(file,travel.data(),travel.size());
   const auto parent=fabric_parents+fabric_starts[id];
   cache.write((char*)&count,4);
   // Filter the local rotations of skirt chains only. A centred kernel keeps
   // constant-speed motion in phase and preserves the original hierarchy.
   std::vector<int> skirt;
   auto detail=detail_rigs[id];
   for(int i=detail.start;i<detail.end;i++){
    auto d=details[i];
    if(d.group==2&&std::string_view(d.name).find("Tail")==std::string_view::npos)skirt.push_back(d.index);
   }
   std::vector<Q> history(frames*skirt.size());
   constexpr bool baseline=false;
   // Measure raw acceleration before the existing seven-tap filter. Spread the response around a local
   // acceleration peak so there is no binary switch at the threshold.
   auto smoothSkirt=[&](){
    const auto source=history;
    std::vector<float> gain(frames);
    // Several consecutive skirt hinges can rotate in the same frame. Use their
    // cumulative turn to broaden the time window for the whole connected strip.
    std::vector<int> slot(count,-1);
    for(size_t j=0;j<skirt.size();++j)slot[skirt[j]]=int(j);
    std::vector<float> fast(history.size(),0.f);
    for(int f=1;!trial&&f<frames;++f){
     for(int bone:skirt){
      float arc=0;
      int activeHinges=0;
      for(int b=bone;b>0 && slot[b]>=0;b=parent[b]){
       auto idx=f*skirt.size()+slot[b];
       auto a=source[idx],c=source[idx-skirt.size()];
       float d=fabsf(a.x*c.x+a.y*c.y+a.z*c.z+a.w*c.w);
       float step=2*sqrtf(std::max(0.f,2-2*d));
       arc+=step;
       if(step>.1f)++activeHinges;
      }
      if(activeHinges<2||arc<.32f)continue;
      float scale=std::min(1.f,(arc-.32f)/.23f);
      for(int b=bone;b>0 && slot[b]>=0;b=parent[b]){
       for(int offset=-13;offset<=13;++offset){
        if(f+offset<0||f+offset>=frames)continue;
        auto& influence=fast[(f+offset)*skirt.size()+slot[b]];
        influence=std::max(influence,scale*(.5f+.5f*cosf(.22439948f*offset)));
       }
      }
     }
    }
    for(size_t j=0;j<skirt.size();++j){
     auto at=[&](int f){return source[std::clamp(f,0,frames-1)*skirt.size()+j];};
     std::fill(gain.begin(),gain.end(),0.f);
     for(int f=1;f+1<frames;++f){
      Q a=at(f-1),b=at(f),c=at(f+1);
      float left=a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0?-1.f:1.f;
      float right=c.x*b.x+c.y*b.y+c.z*b.z+c.w*b.w<0?-1.f:1.f;
      auto diff=[&](float x,float y,float z){float d=x*left-2*y+z*right;return d*d;};
      float acc=2*sqrtf(diff(a.x,b.x,c.x)+diff(a.y,b.y,c.y)+diff(a.z,b.z,c.z)+diff(a.w,b.w,c.w));
      float g=std::clamp((acc-.004f)/.036f,0.f,1.f);
      g=g*g*(3-2*g);
      for(int k=-5;k<=5;++k){
       if(f+k>=0&&f+k<frames)gain[f+k]=std::max(gain[f+k],g*(.5f+.5f*cosf(.52359878f*k)));
      }
     }
     for(int f=0;f<frames;++f){
      Q ref=at(f),sum{0,0,0,0};
      for(int k=-4;k<=4;++k){
       Q v=at(f+k);
       const float weight=.1f*(1+cosf(.62831853f*k))*gain[f]+(k==0?1-gain[f]:0);
       const float w=ref.x*v.x+ref.y*v.y+ref.z*v.z+ref.w*v.w<0?-weight:weight;
       sum.x+=w*v.x;sum.y+=w*v.y;sum.z+=w*v.z;sum.w+=w*v.w;
      }
      auto idx=f*skirt.size()+j;
      const float response=fast[idx];
      if(response>0){
       sum.x*=1-response;sum.y*=1-response;sum.z*=1-response;sum.w*=1-response;
       for(int k=-11;k<=11;++k){
        auto v=at(f+k);
        float weight=response*(1+cosf(.26179939f*k))/24.f;
        if(ref.x*v.x+ref.y*v.y+ref.z*v.z+ref.w*v.w<0)weight=-weight;
        sum.x+=weight*v.x;sum.y+=weight*v.y;sum.z+=weight*v.z;sum.w+=weight*v.w;
       }
      }
      history[idx]=unit(sum);
     }
    }
   };
   for(int mode=1;mode<(baseline?2:3);mode++){
    if(mode==2)smoothSkirt();
    FabricMotion state{};
    std::fill_n(labPanelGain,512,1.f);

    for(int f=0;f<frames;f++){
     auto local=m.base;
     for(int j=0;j<54;j++)local.at(ix[j]).rotation=q[f*54+j];
     local[0].position=local[0].position+travel[f];
     if(mode)simulate_fabric(local.data(),id,&state,1,1000+f*1000/60,.82f);
     if(!baseline&&mode){
      for(size_t j=0;j<skirt.size();j++){
       auto& turn=local[skirt[j]].rotation;
       size_t index=f*skirt.size()+j;
       if(mode==1){history[index]=turn;continue;}
       constexpr float kernel[]={1,6,15,20,15,6,1};
       Q sum{0,0,0,0};
       for(int t=-3;t<=3;t++){
        auto sample=history[std::clamp(f+t,0,frames-1)*skirt.size()+j];
        float sign=sample.x*turn.x+sample.y*turn.y+sample.z*turn.z+sample.w*turn.w;
        float weight=sign<0?-kernel[t+3]:kernel[t+3];
        sum.x+=weight*sample.x;sum.y+=weight*sample.y;
        sum.z+=weight*sample.z;sum.w+=weight*sample.w;
       }
       turn=unit(sum);
      }
     }
     if(mode==1)continue;
     cache.write((char*)&local[0].position,12);
     for(auto& bone:local)cache.write((char*)&bone.rotation,16);
     if(!cache)return 9;
    }
   }
   std::cout<<"model "<<id<<" frames "<<frames<<" skirt bones "<<skirt.size()<<std::endl;
  }
 }
 return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 8;}
