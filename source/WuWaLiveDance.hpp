#pragma once
#include "WuWaLivePoseMath.hpp"
#include "WuWaLiveSession.hpp"
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>
#include <string>
#include <mutex>
#include <map>
#include "WuWaLiveRoll.hpp"
#include "WuWaLiveClothSdf.hpp"

namespace wuwa_live_dance {
using namespace wuwa_live_pose;
namespace fs=std::filesystem;
struct View {V3 center,ray;float distance,fov;};
struct Sample {float a; int i,j;};
struct Part {
    int count{};
    int indices[24]{};
    Q basis{};
    std::vector<V3> bind;
    std::vector<float> data;
    template<class Rig> bool matches(const Rig& rig)const{
        return count==rig.count&&std::equal(indices,indices+24,rig.index.begin());
    }
    const float* at(int i)const{return data.data()+size_t(i)*(3+4*count);}
};
// Paired local-rotation corrections. The ordered bone list is derived from
// our rig, never from the file. A partial or mismatched pair stays on live cloth.
struct SkirtBake {
    std::vector<int> bones;
    std::vector<Q> values;
    bool read(std::ifstream& in,int model,int frames){
        using namespace wuwa_live_sdf;
        for(int i=chain_ranges[model];i<chain_ranges[model+1];++i){
            const auto& chain=skirt_chains[i];
            if(chain.parent_chain>=0)continue;
            for(int b=chain.bone_start;b<chain.bone_end;++b)
                bones.push_back(skirt_cbones[b].bone);
        }
        int count{};
        if(!in.read(reinterpret_cast<char*>(&count),4)||count<=0||size_t(count)!=bones.size())return false;
        values.resize(size_t(frames)*count);
        if(!in.read(reinterpret_cast<char*>(values.data()),std::streamsize(values.size()*sizeof(Q))))return false;
        for(auto q:values)if(!(std::abs(norm2(q)-1.f)<.001f))return false;
        return true;
    }
};
inline std::atomic<bool> wideFraming{true};
inline std::atomic<float> heightTrim[2]{};
enum PhysicsChoice { Automatic, Native, Local };
#include "PhysicsProfiles.inl"
static_assert(std::size(outfits)==std::size(detail_rigs));
inline int resolvePhysics(int choice,int model){
    return choice==Automatic?outfits[model]:choice;
}
struct Clip {
    int nativeMask{};
    int nativeSide(int index)const{return nativeMask==2?1:index;}
    int nativeCount()const{return (nativeMask&1)+((nativeMask>>1)&1);}
    float floorShift[2]{};
    bool playback{};
    float height(int side)const{return playback?floorShift[side]+heightTrim[side].load():0.f;}
    // Estimate one stage offset from planted shoes. Constant translation
    // preserves the full jump, lift and landing trajectories.
    void prepare_floor(){
        struct Support {int model,bone;V3 local;};
        static constexpr Support supports[]={
#include "WuWaLiveSoles.inl"
        };
        for(int s=0;s<sides();s++){
            const int id=s?reply:lead;
            const auto& p=parts[s];
            if(id<0||id>=int(std::size(detail_rigs))||p.count!=detail_rigs[id].count)continue;
            const auto* parent=fabric_parents+fabric_starts[id];
            std::vector<Support> sole;
            for(auto pt:supports)if(pt.model==id)sole.push_back(pt);
            if(sole.empty())continue;
            std::vector<float> heights;
            std::vector<V3> pos(p.count);
            std::vector<Q> rot(p.count);
            int last=0;
            for(auto pt:sole)last=std::max(last,pt.bone);
            for(int f=0;f<frames;f+=std::max(1,frames/240)){
                const float* data=p.at(f);
                for(int j=0;j<=last;j++){
                    const float* q=data+3+4*j;
                    Q local{q[0],q[1],q[2],q[3]};
                    if(!j){
                        pos[j]=p.bind[j]+V3{data[0],data[1],data[2]};
                        rot[j]=local;
                    }else{
                        pos[j]=pos[parent[j]]+rotate(rot[parent[j]],p.bind[j]);
                        rot[j]=unit(rot[parent[j]]*local);
                    }
                }
                float low=1.e6f;
                for(auto pt:sole)low=std::min(low,(pos[pt.bone]+rotate(rot[pt.bone],pt.local)).z);
                if(std::abs(low)<6.f)heights.push_back(low);
            }
            if(heights.size()>=8){
                auto mid=heights.begin()+heights.size()/2;
                std::nth_element(heights.begin(),mid,heights.end());
                floorShift[s]=std::clamp(-*mid,-4.f,4.f);
            }
        }
        playback=true;
    }
    SkirtBake skirts[2], fabric[2];
    fs::path fabric_path;
    unsigned char fitted_sides{},face_sides{};
    int sides()const{return reply<0?1:2;}
    bool prior_fabric{},layered_fabric{};
    bool read_fabric(const fs::path& previous={});
    std::vector<int> fabric_bones(int side,bool includeExtras)const;
    static uint64_t checksum(const SkirtBake* tracks,int sides,unsigned char fitted);

    std::string skirt_name()const{
        // Fingerprint both decoded motion tracks, including bind offsets.
        uint64_t id=14695981039346656037ull;
        auto mix=[&](const void* ptr,size_t bytes){
            auto p=static_cast<const unsigned char*>(ptr);
            for(size_t i=0;i<bytes;++i)id=(id^p[i])*1099511628211ull;
        };
        for(const auto& p:parts){
            mix(&p.basis,sizeof(Q));
            mix(p.bind.data(),p.bind.size()*sizeof(V3));
            mix(p.data.data(),p.data.size()*sizeof(float));
        }
        return std::to_string(lead)+"-"+std::to_string(reply)+"-"+std::to_string(id)+".wsk";
    }
    void read_skirts(const fs::path& dir){
        skirts[0]={};skirts[1]={};
        std::error_code ec;
        if(cloth_baked||!fs::is_directory(dir,ec))return;
        std::ifstream in(dir/skirt_name(),std::ios::binary);
        int header[2]{};
        if(!in.read(reinterpret_cast<char*>(header),8)||std::memcmp(header,"WSK1",4)||header[1]!=frames)return;
        SkirtBake pair[2];
        if(!pair[0].read(in,lead,frames)||!pair[1].read(in,reply,frames)||in.peek()!=EOF)return;
        skirts[0]=std::move(pair[0]);skirts[1]=std::move(pair[1]);
    }
    int frames{},lead{},reply{},rate{};
    bool cloth_baked{},has_clean_cam{},has_music{};
    std::vector<View> camera;
    std::vector<float> cam_roll;
    std::vector<char> pcm;
    static constexpr int kExprCount = 180;
    static_assert(std::size(wuwa_live_pose::expressions) == kExprCount, "WW 180 expression count");
    std::vector<unsigned char> faces;
    std::vector<uint16_t> v2_ch_ids;
    std::vector<unsigned char> faces_v2;
    std::array<int16_t, kExprCount> v2_slot{};
    bool v2_format{};
    bool has_faces_v2()const{return v2_format;}
#include "WuWaLiveDanceGaze.inl"
    int face_word_v2(float time,int word,bool assist=true)const{
        if(!has_faces_v2()||word<0||word>=90)return 0;
        const int side=word/45, w=word%45;
        const int n_ch=int(v2_ch_ids.size());
        const auto t=sample(time);
        const float fade=smooth_weight(time/.28f)*smooth_weight((duration()-time)/.28f);
        unsigned packed=0;
        for(int j=0;j<4;++j){
            const int cid=4*w+j;
            if(cid>=kExprCount)break;
            if(cid>=18&&cid<=21&&!gaze[side].empty()){
                if(assist||(authored_gaze&(1<<side))){
                    const int axis=cid-18;
                    const float v=gaze[side][t.i][axis]*(1.f-t.a)+gaze[side][t.j][axis]*t.a;
                    packed|=unsigned(v*fade+.5f)<<(8*j);
                }
                continue;
            }
            const int slot=v2_slot[cid];
            if(slot<0)continue;
            const size_t base_i=(size_t(t.i)*2+size_t(side))*size_t(n_ch)+size_t(slot);
            const size_t base_j=(size_t(t.j)*2+size_t(side))*size_t(n_ch)+size_t(slot);
            const float v=(faces_v2[base_i]*(1.f-t.a)+faces_v2[base_j]*t.a)/255.f;
            packed|=unsigned(std::clamp(v*fade,0.f,1.f)*255.f+.5f)<<(8*j);
        }
        return static_cast<int>(packed);
    }
    int face_word(float time,int word)const{
        if(word<0||word>=6||faces.empty())return 0;
        const auto t=sample(time);
        const float fade=smooth_weight(time/.28f)*smooth_weight((duration()-time)/.28f);
        auto ch=[&](int side_ch,int idx){
            const int c=side_ch*12+idx;
            return (faces[24*t.i+c]*(1-t.a)+faces[24*t.j+c]*t.a)/255.f;
        };
        unsigned packed=0;
        for(int j=0;j<4;++j){
            const int channel=4*word+j;
            const int s_idx=channel/12, c_idx=channel%12;
            const float v=ch(s_idx,c_idx);
            packed|=unsigned(std::clamp(v*fade,0.f,1.f)*255.f+.5f)<<(8*j);
        }
        return static_cast<int>(packed);
    }
    Part parts[2];
    float duration()const{return float(frames-1)/60.f;}
    Sample sample(float time)const{
        const float f=std::clamp(time*60.f,0.f,float(frames-1));
        const int i=int(f);
        return {f-float(i),i,(std::min)(frames-1,i+1)};
    }
    bool load(const fs::path& file,int first,int second,int lens=-1){
        if(first<0||second< -1||(second==-1&&lens>=0))return false;
        std::ifstream in(file,std::ios::binary);
        auto read=[&](void* dst,size_t size){return bool(in.read(static_cast<char*>(dst),std::streamsize(size)));};
        int header[6]{};
        if(lens>=0){
            int viewHeader[4];
            if(!read(viewHeader,sizeof(viewHeader))||std::memcmp(viewHeader,"WLV1",4))return false;
            header[1]=viewHeader[1];header[4]=viewHeader[2];header[5]=viewHeader[3];
        }else if(!read(header,sizeof(header))||std::memcmp(header,second==-1?"WLS1":"WLD1",4)||header[2]!=first||header[3]!=second)return false;
        frames=header[1];lead=first;reply=second;rate=header[4];
        if(frames<2||frames>108000||rate<8000||rate>96000||header[5]<=0||header[5]>256*1024*1024||header[5]%4)return false;
        camera.resize(frames);
        if(!read(camera.data(),camera.size()*sizeof(View)))return false;
        for(const auto& v:camera)if(!finite(v.center)||!finite(v.ray)||!(v.fov>0&&v.fov<180)||!std::isfinite(v.distance))return false;
        for(int side=0;side<sides();++side){
            auto& p=parts[side];
            if(lens>=0){
                if(in.peek()!=EOF)return false;
                in.close();
                const int id=side?second:first;
                in.open(file.parent_path()/(std::to_string(id)+"-"+std::to_string(side)+".part"),std::ios::binary);
                int slot[4];
                if(!read(slot,sizeof(slot))||std::memcmp(slot,"WLP1",4)||slot[1]!=id||slot[2]!=side||slot[3]!=frames)return false;
            }
            if(!read(&p.count,4)||p.count<54||p.count>max_bones||!read(p.indices,sizeof(p.indices))||
               !read(&p.basis,sizeof(Q))||!(std::abs(norm2(p.basis)-1)<.001f))return false;
            p.bind.resize(p.count);
            if(!read(p.bind.data(),sizeof(V3)*p.count))return false;
            for(auto v:p.bind)if(!finite(v))return false;
            size_t total=size_t(frames)*(3+4*p.count);
            if(total>128*1024*1024)return false;
            p.data.resize(total);
            if(!read(p.data.data(),total*4))return false;
            for(int f=0;f<frames;++f){
                auto s=p.at(f);
                if(!finite({s[0],s[1],s[2]})||length(V3{s[0],s[1],s[2]})>5000)return false;
                for(int k=3;k<3+4*p.count;k+=4)
                    if(!(std::abs(norm2(Q{s[k],s[k+1],s[k+2],s[k+3]})-1)<.002f))return false;
            }
        }
        if(in.peek()!=EOF)return false;
        for(int side=0;side<sides();++side){
            const int id=side?second:first;
            const auto& part=parts[side];
            if(id<0||id>=int(std::size(detail_rigs))||detail_rigs[id].count!=part.count||
                !std::equal(part.indices+2,part.indices+24,detail_rigs[id].mapped.begin()))return false;
            distributeRoll(parts[side],id,frames);
        }
        const auto folder=lens>=0?file.parent_path().parent_path():file.parent_path();
        std::error_code baked_ec;
        cloth_baked=fs::is_regular_file(folder/L"cloth-baked.txt",baked_ec);
        // Optional clean camera sidecar WLC1 (`camera-ex.bin`): pure original VMD camera with
        // exact vertical FOV, exact roll (deg), and zero refocus/compose spikes.
        cam_roll.clear();
        has_clean_cam=false;
        {
            std::error_code cam_ec;
            auto cam_file=folder/L"camera-ex.bin";
            if(lens<0){
                auto local=file;
                local.replace_extension(L".wlc");
                if(fs::is_regular_file(local,cam_ec))cam_file=local;
            }
            if(fs::is_regular_file(cam_file,cam_ec)){
                std::ifstream cs(cam_file,std::ios::binary);
                int ch[2]{};
                if(cs.read(reinterpret_cast<char*>(ch),sizeof(ch))&&!std::memcmp(ch,"WLC1",4)&&ch[1]==frames){
                    std::vector<float> buf(size_t(frames)*9);
                    if(cs.read(reinterpret_cast<char*>(buf.data()),buf.size()*4)&&cs.peek()==EOF){
                        bool ok=true;
                        for(int f=0;f<frames&&ok;++f){
                            const float* p=buf.data()+size_t(f)*9;
                            for(int k=0;k<9;++k)if(!std::isfinite(p[k])){ok=false;break;}
                            if(ok&&(std::abs(p[6])<1e-4f||p[7]<=1.f||p[7]>=179.f||length({p[3],p[4],p[5]})<1e-4f))ok=false;
                        }
                        if(ok){
                            cam_roll.resize(frames);
                            for(int f=0;f<frames;++f){
                                const float* p=buf.data()+size_t(f)*9;
                                camera[f]={{p[0],p[1],p[2]},{p[3],p[4],p[5]},p[6],p[7]};
                                cam_roll[f]=p[8];
                            }
                            has_clean_cam=true;
                        }
                    }
                }
            }
        }
        const auto facial=folder/L"face.bin";
        faces.clear();
        v2_format=false;
        v2_ch_ids.clear();
        faces_v2.clear();
        v2_slot.fill(-1);
        if(fs::exists(facial)){
            std::ifstream stream(facial,std::ios::binary);
            char magic[4]{};
            if(!stream.read(magic,4))return false;
            if(!std::memcmp(magic,"WLF2",4)){
                v2_format=true;
                int hdr2[2]{};
                if(!stream.read(reinterpret_cast<char*>(hdr2),sizeof(hdr2)))return false;
                const int f_cnt=hdr2[0], n_ch=hdr2[1];
                if(f_cnt!=frames||n_ch<0||n_ch>kExprCount)return false;
                v2_ch_ids.resize(n_ch);
                if(n_ch>0&&!stream.read(reinterpret_cast<char*>(v2_ch_ids.data()),size_t(n_ch)*sizeof(uint16_t)))return false;
                for(int k=0;k<n_ch;++k){
                    const uint16_t cid=v2_ch_ids[k];
                    if(cid>=kExprCount||v2_slot[cid]>=0)return false;
                    v2_slot[cid]=static_cast<int16_t>(k);
                }
                faces_v2.resize(size_t(frames)*2*size_t(n_ch));
                if(!faces_v2.empty()&&!stream.read(reinterpret_cast<char*>(faces_v2.data()),faces_v2.size()))return false;
                if(stream.peek()!=EOF)return false;
                // Generic mocap resting-eyelid normalization on WLF2 (E_Close / E_Close_L / E_Close_R).
                const int sl_c=v2_slot[6], sl_l=v2_slot[7], sl_r=v2_slot[8];
                if(frames>=30&&(sl_c>=0||(sl_l>=0&&sl_r>=0))){
                    std::vector<unsigned char> col(frames);
                    for(int s=0;s<2;++s){
                        int p20[2]{0,0};
                        const int s_pair[2]={sl_l>=0?sl_l:sl_c, sl_r>=0?sl_r:sl_c};
                        for(int c=0;c<2;++c){
                            for(int f=0;f<frames;++f)col[f]=faces_v2[(size_t(f)*2+size_t(s))*size_t(n_ch)+size_t(s_pair[c])];
                            const size_t kk=size_t(frames/5);
                            std::nth_element(col.begin(),col.begin()+kk,col.end());
                            p20[c]=int(col[kk]);
                        }
                        const int base=std::min(p20[0],p20[1]);
                        if(base>13&&base<200){
                            const float inv=255.f/float(255-base);
                            const int norm_slots[3]={sl_c,sl_l,sl_r};
                            for(int ns:norm_slots){
                                if(ns<0)continue;
                                for(int f=0;f<frames;++f){
                                    auto& b=faces_v2[(size_t(f)*2+size_t(s))*size_t(n_ch)+size_t(ns)];
                                    b=static_cast<unsigned char>(std::clamp((float(b)-float(base))*inv,0.f,255.f)+.5f);
                                }
                            }
                        }
                    }
                }
            }else{
                faces.resize(24*frames);
                std::memcpy(faces.data(),magic,4);
                if(!stream.read(reinterpret_cast<char*>(faces.data()+4),faces.size()-4)||stream.peek()!=EOF)return false;
                if(frames>=30){
                    std::vector<unsigned char> col(frames);
                    for(int s=0;s<2;++s){
                        int p20[2]{};
                        for(int ch=0;ch<2;++ch){
                            for(int f=0;f<frames;++f)col[f]=faces[24*f+s*12+ch];
                            const size_t k=size_t(frames/5);
                            std::nth_element(col.begin(),col.begin()+k,col.end());
                            p20[ch]=int(col[k]);
                        }
                        const int base=std::min(p20[0],p20[1]);
                        if(base>13&&base<200){
                            const float inv=255.f/float(255-base);
                            for(int f=0;f<frames;++f){
                                for(int ch=0;ch<2;++ch){
                                    auto& b=faces[24*f+s*12+ch];
                                    b=static_cast<unsigned char>(std::clamp((float(b)-float(base))*inv,0.f,255.f)+.5f);
                                }
                            }
                        }
                    }
                }
            }
        }
        // A silent 12-channel file is also emitted when no face was provided.
        // Report the actual signals after eyelid normalization, per performer.
        face_sides=0;
        const auto& samples=has_faces_v2()?faces_v2:faces;
        const auto stride=has_faces_v2()?v2_ch_ids.size():size_t(12);
        for(int s=0;s<sides();++s){
            for(size_t i=s*stride;i<samples.size();i+=2*stride){
                if(std::any_of(samples.begin()+i,samples.begin()+i+stride,[](auto value){return value!=0;})){
                    face_sides|=static_cast<unsigned char>(1<<s);
                    break;
                }
            }
        }
        skirts[0]={};skirts[1]={};
        fabric[0]={};fabric[1]={};
        fabric_path.clear();fitted_sides=0;prior_fabric=layered_fabric=false;
        if(!cloth_baked){
            const auto key=fs::path(skirt_name()).replace_extension(".wfc");
            fabric_path=folder/L".fabric31"/key;
            read_fabric();
        }
        std::ifstream audio(folder/L"music.pcm",std::ios::binary);
        pcm.resize(header[5]);
        if(!audio.read(pcm.data(),header[5])||audio.peek()!=EOF)return false;
        has_music=std::any_of(pcm.begin(),pcm.end(),[](char byte){return byte!=0;});
        return true;
    }
    bool transition(float t)const{return t<.28f||t>duration()-.28f;}
    template<class Frame> bool apply(const Frame& f,int side,Transform* dst,int n,bool firstPerson=false)const{
        const auto& p=parts[side];
        if(n!=p.count)return false;
        const auto t=sample(f.time);
        const float* a=p.at(t.i);const float* b=p.at(t.j);
        const auto& w=f.world[side];const auto& origin=f.world[0];
        const Q stage=origin.rotation*parts[0].basis;
        const Q relative=inverse(w.rotation)*stage*inverse(p.basis);
        const V3 shift{float(origin.x-w.x),float(origin.y-w.y),float(origin.z-w.z)};
        if(!(length(shift)<4400&&std::abs(w.scale.x-1)<.001f&&std::abs(w.scale.y-1)<.001f&&std::abs(w.scale.z-1)<.001f))return false;
        // During a confirmed POV the viewed body must share the camera's authored
        // stage space, not travel hundreds of cm from its idle placement in 280 ms.
        const float weight=firstPerson?1.f:smooth_weight(f.time/.28f)*smooth_weight((duration()-f.time)/.28f);
        for(int j=0;j<n;++j){
            const int k=3+4*j;
            Q q=slerp({a[k],a[k+1],a[k+2],a[k+3]},{b[k],b[k+1],b[k+2],b[k+3]},t.a);
            V3 pos=p.bind[j];
            if(!j){
                q=relative*q;
                pos=rotate(inverse(w.rotation),shift+V3{0,0,height(side)})+rotate(relative,pos+V3{a[0],a[1],a[2]}*(1-t.a)+V3{b[0],b[1],b[2]}*t.a);
            }
            dst[j].position=dst[j].position*(1-weight)+pos*weight;
            dst[j].rotation=slerp(dst[j].rotation,q,weight);
        }
        return true;
    }
    bool is_camera_cut(int i,int j)const{
        const auto& a=camera[i];const auto& b=camera[j];
        const float ra=cam_roll.empty()?0.f:cam_roll[i];
        const float rb=cam_roll.empty()?0.f:cam_roll[j];
        const V3 pa=a.center-unit(a.ray)*(a.distance>0?-1.f:1.f)*std::abs(a.distance);
        const V3 pb=b.center-unit(b.ray)*(b.distance>0?-1.f:1.f)*std::abs(b.distance);
        return dot(unit(a.ray),unit(b.ray))<.90f||
               length(b.center-a.center)>45.f||
               length(pb-pa)>45.f||
               std::abs(b.distance-a.distance)>65.f||
               std::abs(b.fov-a.fov)>4.f||
               std::abs(std::remainder(rb-ra,360.f))>3.f;
    }
    bool is_cut_transition(float prev_time,float cur_time)const{
        if(camera.empty())return true;
        const int i=sample(prev_time).i;
        const int j=sample(cur_time).i;
        if(i==j)return false;
        const int lo=std::min(i,j), hi=std::max(i,j);
        if(hi-lo>4)return true;
        for(int k=lo;k<hi;++k)if(is_camera_cut(k,k+1))return true;
        return false;
    }
    template<class Frame> void view(const Frame& f,float* out,float verticalTangent=.36397023f)const{
        const auto& w=f.world[0];
        const auto t=sample(f.time);
        auto v=camera[t.i];
        const auto& next=camera[t.j];
        // Keep hard cuts discrete. Smooth motion between adjacent camera samples.
        if(!is_camera_cut(t.i,t.j)){
            v.center=v.center*(1-t.a)+next.center*t.a;
            v.ray=v.ray*(1-t.a)+next.ray*t.a;
            v.distance+=(next.distance-v.distance)*t.a;
            v.fov+=(next.fov-v.fov)*t.a;
        }
        const auto stage=w.rotation*parts[0].basis;
        const auto dir=rotate(stage,unit(v.ray))*(v.distance>0?-1.f:1.f);
        const auto pos=rotate(stage,v.center)-dir*(std::abs(v.distance)*std::tan(.5f*v.fov*radians)/verticalTangent);
        out[0]=float(w.x)+pos.x;out[1]=float(w.y)+pos.y;out[2]=float(w.z)+pos.z;
        out[3]=std::atan2(dir.z,std::hypot(dir.x,dir.y))/radians;
        out[4]=std::atan2(dir.y,dir.x)/radians;
    }
    // Clip-based fallback, relative to actor A.
    // Works universally across FemaleS (105cm), FemaleM (121cm), FemaleXL (142cm), and Male (160cm)!
    V3 head_eye_stage(int side,const Sample& t,const Q& stage)const{
        const int id=side?reply:lead;
        const auto& p=parts[side];
        if(id<0||id>=int(std::size(detail_rigs))||p.count!=detail_rigs[id].count)return {0.f,0.f,130.f};
        const auto* par=fabric_parents+fabric_starts[id];
        int chain[32]{};int n=0;
        int cur=detail_rigs[id].mapped[5]; // head bone
        while(cur>=0&&n<32){chain[n++]=cur;cur=par[cur];}
        if(!n)return {0.f,0.f,130.f};
        const float* a=p.at(t.i);const float* b=p.at(t.j);
        const Q rel=inverse(stage)*stage*inverse(p.basis); // p -> stage space
        const Q p_to_stage=stage*inverse(p.basis);
        Q q{};V3 pos{};
        for(int ci=n-1;ci>=0;--ci){
            const int j=chain[ci];
            const int k=3+4*j;
            Q qj=slerp({a[k],a[k+1],a[k+2],a[k+3]},{b[k],b[k+1],b[k+2],b[k+3]},t.a);
            if(ci==n-1){
                q=unit(p_to_stage*qj);
                pos=rotate(p_to_stage,p.bind[0]+V3{a[0],a[1],a[2]}*(1-t.a)+V3{b[0],b[1],b[2]}*t.a);
            }else{
                pos=pos+rotate(q,p.bind[j]);
                q=unit(q*qj);
            }
        }
        (void)rel;
        return pos+V3{0,0,height(side)}+rotate(q,V3{6.1f,0.f,3.9f}); // average eyes.json eye-center offset in head bone space!
    }
    // Sample the head pivot and heading independently. Eye placement happens
    // after the view direction is known, so a quick head turn cannot orbit the eye.
    template<class Frame>
    bool pov_anchor(const Frame& f,int side,const V3& local_fwd,const Q& ref_head,const Q& ref_chest,
                    float eval_time,float* out5)const{
        const int id=side?reply:lead;
        const auto& p=parts[side];
        if(id<0||id>=int(std::size(detail_rigs))||p.count!=detail_rigs[id].count)return false;
        const auto* par=fabric_parents+fabric_starts[id];
        const int head_b=detail_rigs[id].mapped[5];
        const int chest_b=detail_rigs[id].mapped[3];
        int chain[32]{};int n=0;
        int cur=head_b;
        while(cur>=0&&n<32){chain[n++]=cur;cur=par[cur];}
        if(!n)return false;
        const auto t=sample(eval_time);
        const float* a=p.at(t.i);const float* b=p.at(t.j);
        const auto& origin=f.world[0];
        const Q stage=origin.rotation*parts[0].basis;
        const Q p_to_stage=unit(stage*inverse(p.basis));
        Q q{},q_chest{};V3 pos{};
        bool have_chest=false;
        for(int ci=n-1;ci>=0;--ci){
            const int j=chain[ci];
            const int k=3+4*j;
            Q qj=slerp({a[k],a[k+1],a[k+2],a[k+3]},{b[k],b[k+1],b[k+2],b[k+3]},t.a);
            if(ci==n-1){
                q=unit(p_to_stage*qj);
                pos=rotate(p_to_stage,p.bind[0]+V3{a[0],a[1],a[2]}*(1.f-t.a)+V3{b[0],b[1],b[2]}*t.a);
            }else{
                pos=pos+rotate(q,p.bind[j]);
                q=unit(q*qj);
            }
            if(j==chest_b){q_chest=q;have_chest=true;}
        }
        const Q turn_head=unit(q*inverse(ref_head));
        const Q turn_chest=have_chest?unit(q_chest*inverse(ref_chest)):turn_head;
        const V3 head_fwd=unit(rotate(turn_head,local_fwd));
        const V3 chest_fwd=unit(rotate(turn_chest,local_fwd));
        out5[0]=float(origin.x)+pos.x;
        out5[1]=float(origin.y)+pos.y;
        out5[2]=float(origin.z)+pos.z+height(side);
        // Blend 62% chest forward + 38% head forward horizontally so fast 90-deg head whips never violently yank yaw.
        V3 g_xy{chest_fwd.x*0.62f+head_fwd.x*0.38f,chest_fwd.y*0.62f+head_fwd.y*0.38f,0.f};
        if(length(g_xy)<1e-4f)g_xy=V3{head_fwd.x,head_fwd.y,0.f};
        out5[3]=std::atan2(head_fwd.z,std::hypot(head_fwd.x,head_fwd.y))/radians;
        out5[4]=std::atan2(g_xy.y,g_xy.x)/radians;
        return true;
    }
    template<class Frame>
    bool dance_view(const Frame& frame,int side,const V3& forward,const Q& head,const Q& chest,
                    float time,float* out)const{
        V3 pos{};
        float pitch=0.f,x=0.f,y=0.f;
        // Symmetric sampling also works on pause and seek without trailing a fast slide.
        for(int i=-4;i<=4;++i){
            const float weight=float(5-std::abs(i))/25.f;
            float p[5];
            if(!pov_anchor(frame,side,forward,head,chest,time+i/60.f,p))return false;
            pos=pos+V3{p[0],p[1],p[2]}*weight;
            pitch+=weight*p[3];
            x+=weight*std::cos(p[4]*radians);
            y+=weight*std::sin(p[4]*radians);
        }
        out[0]=pos.x;out[1]=pos.y;out[2]=pos.z;
        out[3]=pitch;out[4]=std::atan2(y,x)/radians;
        return true;
    }
    // V4 camera output: [x, y, z, pitch, yaw, roll_deg (UE LH), hfov_deg] + exact hard-cut flag.
    // Includes universal height-adaptive eye framing on close-up shots (never loses shorter girls' faces!).
    template<class Frame> void view_v4(const Frame& f,float* out7,float aspect,bool& out_cut,const V3* faces=nullptr)const{
        const auto& w=f.world[0];
        const auto t=sample(f.time);
        auto v=camera[t.i];
        const auto& next=camera[t.j];
        float roll=cam_roll.empty()?0.f:cam_roll[t.i];
        const float roll_next=cam_roll.empty()?0.f:cam_roll[t.j];
        out_cut=is_camera_cut(t.i,t.j);
        if(!out_cut){
            v.center=v.center*(1-t.a)+next.center*t.a;
            v.ray=v.ray*(1-t.a)+next.ray*t.a;
            v.distance+=(next.distance-v.distance)*t.a;
            v.fov+=(next.fov-v.fov)*t.a;
            roll=roll+std::remainder(roll_next-roll,360.f)*t.a;
        }
        const float vtan=std::tan(.5f*v.fov*radians);
        const float raw_hfov=2.f*std::atan(vtan*aspect)/radians;
        const float hfov=std::clamp(raw_hfov,8.f,120.f);
        const float dist_base=std::abs(v.distance)*(vtan*aspect/std::tan(.5f*hfov*radians));
        const auto stage=w.rotation*parts[0].basis;
        V3 dir=rotate(stage,unit(v.ray))*(v.distance>0?-1.f:1.f);
        const V3 tgt=rotate(stage,v.center);
        V3 pos=tgt-dir*dist_base;

        // 1) Universal ground-clearance clamp: prevents ANY dance VMD from dipping beneath the floor!
        if(pos.z<18.f){
            pos.z=18.f;
            const V3 redir=tgt-pos;
            if(length(redir)>1.f)dir=unit(redir);
        }

        // Aim close-ups at the submitted head pose. Keep the authored lens and camera path.
        {
            const V3 e0=faces?faces[0]:head_eye_stage(0,t,stage);
            const V3 e1=sides()==2?(faces?faces[1]:head_eye_stage(1,t,stage)):e0;
            V3 right=cross(V3{0.f,0.f,1.f},dir);
            if(length(right)<1e-4f)right={0.f,1.f,0.f};
            else right=unit(right);
            const V3 up=cross(dir,right);
            const V3 es[2]{e0,e1};
            float ws[2]{},ax[2]{},ay[2]{},zs[2]{},min_ang=99.f,wsum=0.f,zsum=0.f;
            const float c=std::cos(roll*radians),sn=std::sin(roll*radians);
            float cost[2]{},best=1.e6f;
            for(int s=0;s<sides();++s){
                const V3 rel=es[s]-pos;
                zs[s]=dot(rel,dir);
                ax[s]=std::atan2(dot(rel,right),std::max(zs[s],10.f));
                ay[s]=std::atan2(dot(rel,up),std::max(zs[s],10.f));
                const float ang=std::hypot(ax[s],ay[s]);
                if(zs[s]<=25.f)continue;
                min_ang=std::min(min_ang,ang);
                // Measure separation in screen space. A partner outside the shot
                // should not drag a tight portrait towards the middle of the pair.
                const float x=dot(rel,right),y=dot(rel,up);
                const float halfHeight=std::max(1.f,zs[s]*vtan);
                const float screenX=(x*c+y*sn)/(aspect*halfHeight);
                const float screenY=(y*c-x*sn)/halfHeight;
                cost[s]=std::hypot(screenX,screenY);
                best=std::min(best,cost[s]);
            }
            for(int s=0;s<sides();++s){
                if(zs[s]<=25.f)continue;
                const float wz=smooth_weight((zs[s]-25.f)/25.f);
                const float gap=cost[s]-best;
                ws[s]=std::exp(-3.f*gap)*wz;
                wsum+=ws[s];
                zsum+=ws[s]*zs[s];
            }
            if(wsum>.001f){
                const float z_avg=zsum/wsum;
                const float half_h_face=z_avg*vtan;
                // Strictly bust/face close-ups at actual dancer depth!
                const float cu=smooth_weight((82.f-half_h_face)/32.f);
                // Test intent at the selected subject, even when a taller partner is off screen.
                const float ray_z_at_face=pos.z+dir.z*z_avg;
                const float above=(ws[0]*e0.z+ws[1]*e1.z)/wsum-ray_z_at_face;
                const float head_gate=smooth_weight((48.f-above)/16.f);
                // Fade out smoothly on distant scenic shots where no character is near the lens.
                const float ang_gate=smooth_weight((0.60f-min_ang)/0.25f);
                const float amt=cu*head_gate*ang_gate;
                if(amt>.001f){
                    const float ax_avg=(ws[0]*ax[0]+ws[1]*ax[1])/wsum;
                    const float ay_avg=(ws[0]*ay[0]+ws[1]*ay[1])/wsum;
                    const float headroom=0.04f*v.fov*radians;
                    const float sx=std::clamp(ax_avg,-0.34f,0.34f)*amt;
                    const float sy=std::clamp(ay_avg-headroom,-0.34f,0.34f)*amt;
                    dir=unit(dir+right*std::tan(sx)+up*std::tan(sy));
                }
            }
        }

        if(has_clean_cam&&wideFraming.load()){
            V3 center{};
            for(int s=0;s<sides();s++){
                auto eye=head_eye_stage(s,t,stage);
                center=center+eye;
            }
            center=center*(1.f/sides());
            float depth=dot(center-pos,dir);
            float farWeight=smooth_weight((depth*vtan-90.f)/65.f);
            if(farWeight>0){
                auto right=unit(cross(V3{0,0,1},dir));
                float drift=dot(center-pos,right);
                float margin=depth*vtan*aspect*.08f;
                pos=pos+right*((drift-std::clamp(drift,-margin,margin))*farWeight);
            }
        }
        out7[0]=float(w.x)+pos.x;out7[1]=float(w.y)+pos.y;out7[2]=float(w.z)+pos.z;
        out7[3]=std::clamp(std::atan2(dir.z,std::hypot(dir.x,dir.y))/radians,-89.f,89.f);
        out7[4]=std::atan2(dir.y,dir.x)/radians;
        // MMD LH (+Z roll lifts right up) -> UE LH (+roll tilts right down): exact negation!
        out7[5]=std::clamp(std::remainder(-roll,360.f),-180.f,180.f);
        out7[6]=hfov;
    }
};
// Follow a moving target using actual render intervals. Rebase at cuts and seeks.
struct CameraFollow {
    uint64_t generation{};
    int mode{};
    double previous{};
    float clock{},value[7]{};
    float pov_vel[5]{},fwd_pit{},fwd_yaw{};
    float pov_anim_base{-1.f},pov_render_t{-1.f};
    double pov_anim_wall{};
    // Advance on the rendering clock between animation publications. Correct phase
    // gradually instead of jumping to the next tick and then nearly standing still.
    float pov_eval_time(float anim_time,double now,bool paused,bool reset,float tempo=1.f){
        const float dt=float(now-previous);
        if(reset||paused||pov_anim_base<0.f||dt<0||dt>.1f||
           std::abs(anim_time-pov_anim_base)>.25f||anim_time<pov_anim_base-.05f){
            pov_anim_base=pov_render_t=anim_time;
            pov_anim_wall=now;
            return anim_time;
        }
        const float next=pov_render_t+dt*tempo;
        if(anim_time>pov_anim_base){
            pov_anim_base=anim_time;
            pov_anim_wall=now;
        }
        const float age=float(std::clamp(now-pov_anim_wall,0.,.03));
        const float error=pov_anim_base+age*tempo-next;
        const float correction=std::clamp(error*(1.f-std::exp(-dt/.065f)),-dt*.25f,dt*.25f);
        const float limit=pov_anim_base+.03f*tempo;
        pov_render_t=std::max(pov_render_t,std::min(next+correction,limit));
        return pov_render_t;
    }
    static void crit_damp(float& val,float& vel,float target,float smooth_time,float fdt,bool is_ang=false){
        const float omega=2.f/smooth_time;
        const float x=omega*fdt;
        const float exp_f=1.f/(1.f+x+0.48f*x*x+0.235f*x*x*x);
        const float change=is_ang?std::remainder(val-target,360.f):(val-target);
        const float temp=(vel+omega*change)*fdt;
        vel=(vel-omega*temp)*exp_f;
        val=target+(change+temp)*exp_f;
        if(is_ang)val=std::remainder(val,360.f);
    }
    void filter(float* pose,uint64_t session,int lens,float time,double now,bool force_cut=false){
        const double dt=now-previous;
        const float dx=pose[0]-value[0],dy=pose[1]-value[1],dz=pose[2]-value[2];
        const bool reset=force_cut||generation!=session||mode!=lens||dt>.12||dt<0||std::abs(time-clock)>.12f||
            dx*dx+dy*dy+dz*dz>100.f*100.f||std::abs(std::remainder(pose[4]-value[4],360.f))>25.f;
        for(int i=0;i<5;i++){
            const float tau=lens==3?.016f:(i<3?.017f:.046f);
            const float delta=i==4?std::remainder(pose[i]-value[i],360.f):pose[i]-value[i];
            value[i]=reset?pose[i]:value[i]+delta*(1.f-std::exp(-float(dt)/tau));
            if(i==4)value[i]=std::remainder(value[i],360.f);
            pose[i]=value[i];
        }
        generation=session;mode=lens;previous=now;clock=time;
    }
    // Single silky V4 filter (absorbs animation-vs-render thread cadence aliasing while snapping on cuts!).
    void filter7(float* pose7,uint64_t session,int lens,float time,double now,bool force_cut){
        const double dt=now-previous;
        const float dx=pose7[0]-value[0],dy=pose7[1]-value[1],dz=pose7[2]-value[2];
        const bool reset=force_cut||generation!=session||mode!=lens||dt>.12||dt<0||std::abs(time-clock)>.12f||
            dx*dx+dy*dy+dz*dz>100.f*100.f||std::abs(std::remainder(pose7[4]-value[4],360.f))>25.f;
        const float a=reset?1.f:(1.f-std::exp(-float(dt)/.014f));
        for(int i=0;i<7;++i){
            const bool is_ang=(i==4||i==5);
            const float delta=is_ang?std::remainder(pose7[i]-value[i],360.f):(pose7[i]-value[i]);
            value[i]=reset?pose7[i]:(value[i]+delta*a);
            if(is_ang)value[i]=std::remainder(value[i],360.f);
            pose7[i]=value[i];
        }
        generation=session;mode=lens;previous=now;clock=time;
    }
    // The rendered heading includes the user's look offset. Keep the actual
    // neck opening behind the eye even when a dancer turns away from that heading.
    static void place_eye(float* pose,V3 head,V3 neck,float size,float pitch,float yaw,float aspect){
        const float fx=std::cos(yaw*radians),fy=std::sin(yaw*radians);
        const float half=std::atan(std::tan(pose[6]*.5f*radians)/std::clamp(aspect,1.25f,2.6f));
        const float down=std::clamp(half-pitch*radians,.2f,1.97f);
        const float cot=std::cos(down)/std::sin(down);
        const float z=pose[2]+7.5f*size;
        const auto clearance=[&](V3 center,float radius){
            const float reach=(z-center.z)*std::min(0.f,cot);
            return (center.x-pose[0])*fx+(center.y-pose[1])*fy+radius*size-reach;
        };
        float distance=9.0f*size;
        for(float limit:{clearance(head,7.0f),clearance(neck,5.5f)}){
            const float gap=std::max(0.f,2.f-std::abs(limit-distance));
            distance=std::max(limit,distance)+gap*gap*.125f;
        }
        pose[0]+=distance*fx;pose[1]+=distance*fy;pose[2]=z;
    }
    // Limit the actual angular step as well as velocity.
    void filter_pov_smooth(float* pose7,float& look_pit,float& look_yaw,const float* world_origin,
                           uint64_t session,int lens,float time,double now,bool force_cut){
        const double dt=now-previous;
        float tgt[3]{pose7[0],pose7[1],pose7[2]};
        if(world_origin){for(int i=0;i<3;++i)tgt[i]+=world_origin[i];}
        const float dx=tgt[0]-value[0],dy=tgt[1]-value[1],dz=tgt[2]-value[2];
        const bool reset=force_cut||generation!=session||mode!=lens||dt>.25||dt<0||std::abs(time-clock)>.35f||
            dx*dx+dy*dy+dz*dz>260.f*260.f;
        const float fdt=float(std::clamp(dt,0.0,0.05));
        const float calm_pit=std::clamp(pose7[3]*0.32f,-24.f,24.f);
        if(reset){
            for(int i=0;i<3;++i){value[i]=tgt[i];pov_vel[i]=0.f;}
            value[3]=calm_pit;pov_vel[3]=0.f;
            value[4]=std::remainder(pose7[4],360.f);pov_vel[4]=0.f;
            value[5]=0.f;value[6]=pose7[6];
            fwd_pit=look_pit;fwd_yaw=std::remainder(look_yaw,360.f);
        }else{
            for(int i=0;i<3;++i)value[i]=tgt[i];
            crit_damp(value[3],pov_vel[3],calm_pit,0.120f,fdt,false);
            const float yaw_err=std::clamp(std::remainder(pose7[4]-value[4],360.f),-45.f,45.f);
            const float before=value[4];
            const float yaw_goal=std::remainder(before+yaw_err,360.f);
            crit_damp(value[4],pov_vel[4],yaw_goal,0.140f,fdt,true);
            const float step=std::remainder(value[4]-before,360.f);
            const float bound=175.f*fdt;
            value[4]=std::remainder(before+std::clamp(step,-bound,bound),360.f);
            pov_vel[4]=std::clamp(pov_vel[4],-175.f,175.f);
            const float a_fwd=1.f-std::exp(-fdt/0.045f);
            fwd_pit+=(look_pit-fwd_pit)*a_fwd;
            fwd_yaw=std::remainder(fwd_yaw+std::remainder(look_yaw-fwd_yaw,360.f)*a_fwd,360.f);
        }
        pose7[3]=value[3];pose7[4]=value[4];pose7[5]=0.f;
        look_pit=fwd_pit;look_yaw=fwd_yaw;
        generation=session;mode=lens;previous=now;clock=time;
    }
    // Gimbal-stabilized first-person observation POV filter:
    // absorbs high-frequency head bob/whip while staying responsive on smooth turns.
    void filter_pov7(float* pose7,uint64_t session,int lens,float time,double now,bool force_cut){
        const double dt=now-previous;
        const float dx=pose7[0]-value[0],dy=pose7[1]-value[1],dz=pose7[2]-value[2];
        const bool reset=force_cut||generation!=session||mode!=lens||dt>.15||dt<0||std::abs(time-clock)>.15f||
            dx*dx+dy*dy+dz*dz>120.f*120.f||std::abs(std::remainder(pose7[4]-value[4],360.f))>90.f;
        const float fdt=float(std::clamp(dt,0.0,0.08));
        const float a_pos=reset?1.f:(1.f-std::exp(-fdt/.085f));
        const float a_pit=reset?1.f:(1.f-std::exp(-fdt/.180f));
        const float a_yaw=reset?1.f:(1.f-std::exp(-fdt/.140f));
        const float a_fov=reset?1.f:(1.f-std::exp(-fdt/.160f));
        for(int i=0;i<3;++i){
            value[i]=reset?pose7[i]:(value[i]+(pose7[i]-value[i])*a_pos);
            pose7[i]=value[i];
        }
        value[3]=reset?pose7[3]:(value[3]+(pose7[3]-value[3])*a_pit);
        pose7[3]=value[3];
        const float dyaw=std::remainder(pose7[4]-value[4],360.f);
        value[4]=reset?std::remainder(pose7[4],360.f):std::remainder(value[4]+dyaw*a_yaw,360.f);
        pose7[4]=value[4];
        value[5]=0.f;pose7[5]=0.f; // level horizon (zero dizzying roll)
        value[6]=reset?pose7[6]:(value[6]+(pose7[6]-value[6])*a_fov);
        pose7[6]=value[6];
        generation=session;mode=lens;previous=now;clock=time;
    }
};
struct Player {
    std::atomic<std::shared_ptr<const Clip>> active;
    std::atomic<float> povFov{86};
    std::atomic<bool> recenter{},hideSpectator{true};
    std::atomic<float> time{},seek{-1},tempo{1},volume{.65f},audio_delay{},loop_from{},loop_to{-1};
    std::atomic<const char*> appliedPhysics[2]{};
    std::atomic<bool> assistGaze{true},liveFabric{true},loop{},music{true},camera{true},paused{},sound_error{};
    std::atomic<uint64_t> tick{},generation{};
    float previous{};
    void start(std::shared_ptr<const Clip> clip){
        heightTrim[0]=heightTrim[1]=0.f;
        for(auto& route:appliedPhysics)route=nullptr;
        time=0;seek=-1;tick=0;generation=0;paused=false;sound_error=false;recenter=false;
        loop_from=0;loop_to=-1;audio_delay=0;
        active.store(std::move(clip));
    }
    void stop(){wuwa_live_session::coordinator.end();active.store(nullptr);tick=0;}
    bool advance(float clock,float duration,uint64_t now){
        if(wuwa_live_session::coordinator.state()==wuwa_live_session::Phase::Starting){
            previous=clock;tick=0;return true;
        }
        float value=seek.exchange(-1);
        const bool playing=!paused.load();
        if(value<0)value=time.load()+(playing?(std::max)(0.f,clock-previous):0.f);
        previous=clock;
        const bool repeat=loop.load();
        const float from=repeat?loop_from.load():0.f;
        const float to=repeat?loop_to.load():-1.f;
        const float end=to>from?to:duration;
        if(playing&&value>=end){
            if(!repeat||end<=from){tick=0;return false;}
            value=from+std::fmod(value-from,end-from);
        }
        value=std::clamp(value,0.f,duration);
        time.store(value);tick.store(now);return true;
    }
};
inline Player player;
inline fs::path directory;
struct PairInfo {int view{-1};bool similar{};};
struct Entry {
    std::string name;
    fs::path folder;
    std::map<std::pair<int,int>,PairInfo> pairs;
    int dancers{2};
    bool imported{},upgradeFace{};
    int extras{};
    std::string mediaKey;
    std::string track[2],cameraTrack,audioTrack;
    std::array<std::string,12> media{};
    int cameraSide{},audioSide{};
    PairInfo resolve(int first,int second,fs::path& file)const{
        if(second<0){
            file=folder/(std::to_string(first)+".wls");
            return {};
        }
        file=folder/(std::to_string(first)+"-"+std::to_string(second)+".wld");
        std::error_code ec;
        const auto it=pairs.find({first,second});
        PairInfo info=it==pairs.end()?PairInfo{}:it->second;
        if(fs::is_regular_file(file,ec)){info.view=-1;return info;}
        if(info.view>=0)file=folder/L"slots"/(std::to_string(info.view)+".view");
        return info;
    }
};
inline std::vector<Entry> read_library(){
    std::vector<Entry> result;
    std::error_code ec;
    for(fs::directory_iterator it(directory,ec),end;!ec&&it!=end;it.increment(ec)){
        if(!it->is_directory(ec)||!fs::is_regular_file(it->path()/L"music.pcm",ec)){
            ec.clear();
            continue;
        }
        Entry item;
        item.folder=it->path();
        auto name=item.folder.filename().u8string();
        item.name.assign(name.begin(),name.end());
        std::ifstream info(item.folder/L"album.txt");
        std::string header,mode;
        if(std::getline(info,header)&&header=="WLM1"&&std::getline(info,mode)&&
           (mode=="1"||mode=="2")&&std::getline(info,item.name)){
            item.dancers=mode=="1"?1:2;
            item.imported=true;
            for(auto& track:item.track)std::getline(info,track);
            std::getline(info,item.cameraTrack);
            std::getline(info,item.audioTrack);
            std::string extra;
            item.media[0]=item.track[0];item.media[1]=item.track[1];
            item.media[2]=item.cameraTrack;item.media[3]=item.audioTrack;
            int count=0;
            while(std::getline(info,extra)){
                if(count<6)item.media[4+count]=extra;
                if(!extra.empty())++item.extras;
                ++count;
            }
            std::ifstream tracks(item.folder/L"tracks.txt");
            if(tracks){
                for(auto& mediaName:item.media)std::getline(tracks,mediaName);
                std::string cameraSide,audioSide;
                std::getline(tracks,cameraSide);std::getline(tracks,audioSide);
                item.cameraSide=cameraSide=="1";item.audioSide=audioSide=="1";
            }
            item.upgradeFace=count<6&&fs::is_regular_file(item.folder/L"source"/L"lead.vmd",ec);
            const auto stem=std::string(name.begin(),name.end());
            if(stem.starts_with("MMD-")&&stem.size()>20&&stem[stem.size()-17]=='-'){
                const auto id=stem.substr(stem.size()-16);
                if(id.find_first_not_of("0123456789abcdef")==std::string::npos)item.mediaKey=id;
            }
        }
        if(!item.imported){
            std::ifstream sources(item.folder/L"source"/L"legacy.txt");
            if(sources)for(int k=0;k<4;k++)std::getline(sources,item.media[k]);
        }
        std::ifstream table(item.folder/L"slots"/L"pairs.txt");
        int a,b,v,similar;
        while(table>>a>>b>>v>>similar)
            if(v>=0)item.pairs[{a,b}]={v,similar!=0};
        for(const auto& file:fs::directory_iterator(item.folder)){
            const auto ext=file.path().extension();
            if(ext!=L".wls"&&ext!=L".wld")continue;
            if(ext==L".wls"){
                if(swscanf_s(file.path().stem().c_str(),L"%d",&a)==1){
                    item.dancers=1;
                    item.pairs[{a,-1}]={};
                }
            }else if(swscanf_s(file.path().stem().c_str(),L"%d-%d",&a,&b)==2){
                item.pairs[{a,b}].view=-1;
            }
        }
        if(!item.mediaKey.empty()){
            auto same=std::find_if(result.begin(),result.end(),[&](const Entry& e){return e.mediaKey==item.mediaKey;});
            if(same!=result.end()){
                // Keep both folders on disk. Prefer the one with the most companion tracks.
                const auto& incoming=item.folder.native();
                const auto& previous=same->folder.native();
                if(item.extras>same->extras||(item.extras==same->extras&&(incoming.size()<previous.size()||(incoming.size()==previous.size()&&incoming>previous))))
                    *same=std::move(item);
                continue;
            }
        }
        if(item.imported||!item.pairs.empty())result.push_back(std::move(item));
    }
    std::sort(result.begin(),result.end(),[](const Entry& a,const Entry& b){return a.name<b.name;});
    return result;
}
}
#include "WuWaLiveDanceFabric.hpp"

