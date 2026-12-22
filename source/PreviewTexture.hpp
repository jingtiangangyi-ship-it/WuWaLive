#pragma once
#include "PreviewReadPlan.hpp"
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"
namespace preview_native {
// BC7Prep groups blocks by mode. Reassemble endpoint fields in BC7 order.
struct Block {
    alignas(8) Byte data[16]{};
    unsigned get(int bit,int n)const{
        unsigned v=data[bit/8];
        if(bit%8+n>8)v|=unsigned(data[bit/8+1])<<8;
        return (v>>(bit%8))&((1u<<n)-1);
    }
    void set(int bit,int n,unsigned v){
        unsigned mask=((1u<<n)-1)<<(bit%8);
        v=(v<<(bit%8))&mask;
        auto p=data+bit/8;
        p[0]=Byte((p[0]&~mask)|v);
        if(mask>255)p[1]=Byte((p[1]&~(mask>>8))|(v>>8));
    }
};
inline Block reorder(const Block& src,int mode,bool delta){
    Block dst=src;
    unsigned c[4][6]{};
    const int endpoints[]={6,4,6,4,2,2,2,4};
    const int bits[]={4,6,5,7,5,7,7,5};
    const int starts[]={5,8,9,10,8,8,7,14};
    int n=endpoints[mode],w=bits[mode],offset=starts[mode];
    dst.set(0,mode+1,1u<<mode);
    int rotation=0;
    switch(mode){
    case 0:dst.set(1,4,src.get(72,4));break;
    case 1:dst.set(2,6,src.get(72,6));break;
    case 4:case 5:
        rotation=src.get(mode==4?48:64,2);
        dst.set(mode+1,2,rotation);
        if(mode==4)dst.set(7,1,src.get(42,1));
        break;
    case 7:dst.set(8,6,src.get(92,6));break;
    }
    for(int i=0;i<n;i++){
        for(int j=0;j<3;j++){
            unsigned& value=c[j][i];
            switch(mode){
            case 0:value=src.get(j*24+i*4,4);break;
            case 1:value=j?(src.get(i*16+j*5+1,5)*2+src.get(64+i*2+j-1,1)):src.get(i*16,6);break;
            case 2:value=src.get(i*16+1+j*5,5);break;
            case 3:value=src.get(i*24+j*8,7);break;
            case 4:value=src.get(2+j*10+i*5,5);break;
            case 5:case 6:value=src.get((delta?i*4+j:j*2+i)*8+(mode==5),7);break;
            case 7:value=delta?src.get(i*16+1+j*5,5):
                src.get((j*4+i)*4,4)*2+src.get(76+j*4+i,1);break;
            }
        }
        if(delta){
            auto y=c[0][i];c[0][i]=y+c[1][i];c[1][i]=y;c[2][i]+=y;
        }
        if(mode==2)dst.set(3+i,1,src.get(16*i,1));
        if(mode==4)c[3][i]=src.get(32+5*i,5);
        if(mode==5)c[3][i]=src.get(delta?24+32*i:48+8*i,8);
        if(mode==6)c[3][i]=src.get(delta?24+32*i:48+8*i,7);
        if(mode==7){
            c[3][i]=delta?src.get(72+i*5,5):src.get(48+i*4,4)*2+src.get(88+i,1);
            // Match the two retained delta p-bits of the reference decoder.
            dst.set(94+i,1,delta&&i>1?0:src.get(delta?16*i:72+i,1));
        }
        if(rotation)std::swap(c[rotation-1][i],c[3][i]);
        if(mode==4)c[3][i]=2*c[3][i]+src.get(i,1);
        if(mode==5)for(int j=0;j<4;++j){
            if(rotation&&j==3)c[j][i]=src.get(delta?i*32+(rotation-1)*8:16*(rotation-1)+8*i,1)+2*c[j][i];
            if(j==rotation-1)c[j][i]>>=1;
        }
    }
    if(mode==3)for(int i=0;i<8;i++)dst.set(i<6?4+i:88+i,1,src.get(8*i+7,1));
    for(int j=0;j<(mode>=4?4:3);j++){
        int width=j==3&&mode<=5?w+1:w;
        for(int i=0;i<n;i++){dst.set(offset,width,c[j][i]);offset+=width;}
    }
    return dst;
}
struct SdTexture {
    int length,offset,size,width,flags;
    int modes[10];
    Byte digest[32];
};
#include "PreviewSdData.inc"

template<int Width=512>
inline bool texture(const Material& m,const Byte* source,unsigned* rgba,Byte* check=nullptr){
    constexpr int columns=Width/4;
    constexpr int blocks=columns*columns;
    constexpr int split[]={8,8,12,12,6,8,8,12,0,0};
    int count[10]{},start[10]{},used[10]{},size=0;
    for(int k=0;k<10;k++){
        count[k]=read<int>(m.modes+4*k);
        start[k]=size;size+=count[k]*(k==9?4:16);
    }
    if(size+blocks/2>m.size)return false;
    for(int i=0;i<blocks;i++){
        int k=(source[size+i/2]>>(4*(i%2)))&15;
        if(k>=10||used[k]>=count[k])return false;
        int id=used[k]++;
        auto p=source+start[k];
        auto dest=rgba+(i/columns)*4*512+i%columns*4;
        bool delta=(m.flags&65536)!=0;
        if(k==9){
            p+=4*id;
            unsigned color=delta?(Byte(p[0]+p[1])|(unsigned(p[0])<<8)|(unsigned(Byte(p[0]+p[2]))<<16)|(unsigned(p[3])<<24)):read<unsigned>(p);
            for(int y=0;y<4;y++)std::fill_n(dest+512*y,4,color);
            continue;
        }
        Block src;
        int first=(m.flags&(1<<k))?split[k]:0;
        std::memcpy(src.data,p+first*id,first);
        std::memcpy(src.data+first,p+first*count[k]+(16-first)*id,16-first);
        auto bc=k==8?src:reorder(src,k,delta);
        if(check)std::memcpy(check+i*16,bc.data,16);
        bcdec_bc7(bc.data,dest,512*4);
    }
    // The renderer always samples a 512-square surface. Expand backwards
    // into that same allocation so unread pixels are never overwritten.
    if constexpr(Width<512){
        constexpr int scale=512/Width;
        for(int y=511;y>=0;--y)
            for(int x=511;x>=0;--x)
                rgba[y*512+x]=rgba[(y/scale)*512+x/scale];
    }
    return true;
}
}

