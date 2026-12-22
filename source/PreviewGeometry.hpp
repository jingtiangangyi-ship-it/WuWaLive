#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <DirectXPackedVector.h>

namespace preview_native {
using Byte=std::uint8_t;
template<class T> T read(const Byte* p){
    T result;
    std::memcpy(&result,p,sizeof result);
    return result;
}
struct Cursor {
    const Byte* p;
    int next(){int value=read<int>(p);p+=4;return value;}
};
struct Vertex {
    float xyz[3],normal[3],uv[2],bone[4],weight[4];
};
struct Bone {int parent;float position[3],rotation[4],scale[3];};
static_assert(sizeof(Vertex)==64 && sizeof(Bone)==44);

// The layout is generated offline. Raw bytes come from the mounted game file.
inline int geometry(const Byte* layout,const Byte* raw,int length,int model,Byte* out,int capacity){
    Cursor c{layout+std::strlen(reinterpret_cast<const char*>(layout))+1};
    if(c.next()!=length)return 1;
    const int bind=c.next();c.p+=32;
    const int pos=c.next(),index=c.next(),width=c.next(),skin=c.next(),slots=c.next();
    const int uv=c.next(),channels=c.next(),normal=c.next();
    const int bones=c.next(),vertices=c.next(),indices=c.next(),sections=c.next();
    const int bytes=58*4+bones*44+vertices*64+indices*4;
    if(bytes>capacity || slots>8 || slots<4)return 2;
    int header[]={bytes,model,bones,vertices,indices,sections};
    std::memcpy(out,header,sizeof header);
    auto skeleton=reinterpret_cast<Bone*>(out+58*4);
    auto points=reinterpret_cast<Vertex*>(skeleton+bones);
    auto triangles=reinterpret_cast<unsigned*>(points+vertices);
    for(int i=0;i<bones;i++){
        auto& b=skeleton[i];
        b.parent=c.next();
        const Byte* t=raw+bind+40*i;
        std::memcpy(b.rotation,t,16);
        std::memcpy(b.position,t+16,12);
        std::memcpy(b.scale,t+28,12);
    }
    for(int s=0;s<sections;s++){
        int start=c.next(),count=c.next(),size=c.next();
        auto map=c.p;
        c.p+=size*2;
        for(int i=start;i<start+count;i++){
            auto& v=points[i];
            v={};
            std::memcpy(v.xyz,raw+pos+i*12,12);
            for(int j=0;j<3;j++)v.normal[j]=(int(raw[normal+i*8+4+j]^128)-127.5f)/127.5f;
            for(int j=0;j<2;j++)v.uv[j]=DirectX::PackedVector::XMConvertHalfToFloat(
                read<uint16_t>(raw+uv+4*channels*i+2*j));
            auto inf=raw+skin+2*slots*i;
            for(int j=0;j<slots;j++){
                int w=inf[slots+j];
                if(!w)continue;
                if(inf[j]>=size)return 3;
                int k=0;
                while(k<4 && v.weight[k]>=w)++k;
                if(k==4)continue;
                for(int h=3;h>k;--h){v.weight[h]=v.weight[h-1];v.bone[h]=v.bone[h-1];}
                v.weight[k]=float(w);
                v.bone[k]=float(read<uint16_t>(map+inf[j]*2));
            }
            float total=0;
            for(float& w:v.weight){w/=255.f;total+=w;}
            if(!total)return 4;
            for(float& w:v.weight)w/=total;
        }
    }
    std::memcpy(out+24,c.p,52*4);
    for(int i=0;i<indices;i++){
        auto p=raw+index+i*width;
        triangles[i]=width==2?read<uint16_t>(p):read<unsigned>(p);
        if(triangles[i]>=unsigned(vertices))return 5;
    }
    return 0;
}
}

