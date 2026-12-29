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
#include "WuWaLiveVmdCamera.hpp"
#include "WuWaLiveStageCamera.hpp"
#include "WuWaLiveTimelineEval.hpp"

namespace wuwa_live_dance {
using namespace wuwa_live_pose;
namespace fs=std::filesystem;
inline fs::path directory;
inline fs::path xpbd_root(){
    if(directory.empty())return {};
    return directory.parent_path()/L"WuWaLiveMMD"/L"xpbd";
}
inline bool xpbd_ready_for(int first,int second){
    const auto root=xpbd_root();
    if(root.empty())return false;
    std::error_code ec;
    if(!fs::is_regular_file(root/L"xpbd_solver.exe",ec))return false;
    const auto has_asset=[&](int id){
        return id>=0&&fs::is_regular_file(root/L"assets"/(L"model_"+std::to_wstring(id)+L".xpa"),ec);
    };
    return has_asset(first)&&(second<0||has_asset(second));
}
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
    std::vector<V3> deltas;
    std::vector<unsigned char> bang_mask;
    bool is_wfc4{};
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
inline constexpr int max_cast=6;
inline std::atomic<float> heightTrim[max_cast]{};
enum PhysicsChoice { Automatic, Native, Local };
#include "PhysicsProfiles.inl"
static_assert(std::size(outfits)==std::size(detail_rigs));
// Models 0..75 have verified Native39 performance graphs & rigs.json profiles; model 76 (Aimoxishi) uses XPBD Local.
inline bool has_native_profile(int model){
    return model>=0&&model<=75&&size_t(model)<std::size(outfits);
}
inline int resolvePhysics(int choice,int model){
    if(!has_native_profile(model))return Local;
    return choice==Automatic?outfits[model]:choice;
}
struct Clip {
    cinematography::Rhythm rhythm;
    std::vector<cinematography::Mark> motion[2];
    void scan_performance();
    int nativeMask{};
    int nativeSide(int index)const{return nativeMask==2?1:index;}
    int nativeCount()const{return (nativeMask&1)+((nativeMask>>1)&1);}
    float floorShift[2]{};
    float camHeightOffset[2]{};
    bool playback{};
    float height(int side,int castIndex=-1)const{
        const int trimIdx=(castIndex>=0&&castIndex<max_cast)?castIndex:side;
        return playback?floorShift[side]+heightTrim[trimIdx].load():0.f;
    }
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
        prepare_camera_height_profile();
    }
    SkirtBake skirts[2], fabric[2];
    fs::path fabric_path;
    unsigned char fitted_sides{},face_sides{};
    int sides()const{return reply<0?1:2;}
    bool prior_fabric{},layered_fabric{},xpbd_fabric{};
    bool read_fabric(const fs::path& previous={});
    bool reuse_fabric();
    std::vector<int> fabric_bones(int side,bool includeExtras)const;
    static uint64_t checksum(const SkirtBake* tracks,int sides,unsigned char fitted);

    // Decoded tracks are immutable during playback. Timeline edits have a separate hash.
    std::string decodedMotionKey;
    std::string skirt_name()const{
        if(!decodedMotionKey.empty())return decodedMotionKey;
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
    VmdCamera vmd_cam;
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
        vmd_cam.clear();
        {
            std::error_code vmd_ec;
            fs::path vmd_file=folder/L"source"/L"camera.vmd";
            if(!fs::is_regular_file(vmd_file,vmd_ec))vmd_file=folder/L"camera.vmd";
            if(fs::is_regular_file(vmd_file,vmd_ec)&&vmd_cam.parse_file(vmd_file)){
                if(!vmd_cam.calibrate_against(camera))vmd_cam.clear();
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
        decodedMotionKey.clear();
        decodedMotionKey=skirt_name();
        fabric_path.clear();fitted_sides=0;prior_fabric=layered_fabric=xpbd_fabric=false;
        if(!cloth_baked){
            const auto key=fs::path(skirt_name()).replace_extension(".wfc");
            if(xpbd_ready_for(lead,reply)){
                xpbd_fabric=true;
                fabric_path=folder/L".fabric40xpbd6"/key;
            }else{
                fabric_path=folder/((lead==76||reply==76)?L".fabric40r13":(lead>=74||reply>=74)?L".fabric40r12":L".fabric31")/key;
            }
            read_fabric();
        }
        std::ifstream audio(folder/L"music.pcm",std::ios::binary);
        pcm.resize(header[5]);
        if(!audio.read(pcm.data(),header[5])||audio.peek()!=EOF)return false;
        has_music=std::any_of(pcm.begin(),pcm.end(),[](char byte){return byte!=0;});
        return true;
    }
    bool transition(float t)const{return t<.28f||t>duration()-.28f;}
    template<class Frame> bool apply(const Frame& f,int side,Transform* dst,int n,bool firstPerson=false,bool ownStage=false,int castIndex=-1)const{
        const auto& p=parts[side];
        if(n!=p.count)return false;
        const auto t=sample(f.time);
        const float* a=p.at(t.i);const float* b=p.at(t.j);
        const auto& w=f.world[side];const auto& origin=ownStage?w:f.world[0];
        const Q stage=origin.rotation*(ownStage?p.basis:parts[0].basis);
        const Q relative=ownStage?Q{}:(inverse(w.rotation)*stage*inverse(p.basis));
        const V3 shift=ownStage?V3{}:V3{float(origin.x-w.x),float(origin.y-w.y),float(origin.z-w.z)};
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
                pos=rotate(inverse(w.rotation),shift+V3{0,0,height(side,castIndex)})+rotate(relative,pos+V3{a[0],a[1],a[2]}*(1-t.a)+V3{b[0],b[1],b[2]}*t.a);
            }
            dst[j].position=dst[j].position*(1-weight)+pos*weight;
            dst[j].rotation=slerp(dst[j].rotation,q,weight);
        }
        return true;
    }
    void baked_cam_pose(int idx,V3& pos,V3& dir,float& roll,float& fov)const noexcept{
        const int k=std::clamp(idx,0,int(camera.size())-1);
        const auto& c=camera[k];
        dir=unit(c.ray)*(c.distance>0.f?-1.f:1.f);
        pos=c.center-dir*std::abs(c.distance);
        roll=cam_roll.empty()?0.f:cam_roll[k];
        fov=c.fov;
    }
    static V3 slerp_dir(V3 a,V3 b,float u)noexcept{
        a=unit(a);b=unit(b);
        const float d=std::clamp(dot(a,b),-1.f,1.f);
        if(d>0.9995f)return unit(a*(1.f-u)+b*u);
        if(d<-0.9995f)return a;
        const float ang=std::acos(d);
        const float s=std::sin(ang);
        return unit(a*(std::sin((1.f-u)*ang)/s)+b*(std::sin(u*ang)/s));
    }
    bool is_camera_cut(int i,int j)const{
        if(camera.empty())return true;
        if(vmd_cam.valid)return vmd_cam.has_cut_between(float(i)/60.f,float(j)/60.f);
        const int n=int(camera.size());
        i=std::clamp(i,0,n-1);j=std::clamp(j,0,n-1);
        if(i==j)return false;
        V3 pa{},da{},pb{},db{};float ra{},fa{},rb{},fb{};
        baked_cam_pose(i,pa,da,ra,fa);
        baked_cam_pose(j,pb,db,rb,fb);
        const V3 v_curr=pb-pa;
        const float dpos=length(v_curr);
        const float dang=std::acos(std::clamp(dot(da,db),-1.f,1.f))/radians;
        const float droll=std::abs(std::remainder(rb-ra,360.f));
        const float dfov=std::abs(fb-fa);
        if(dpos<=38.f&&dang<=18.f&&droll<=3.5f&&dfov<=3.5f)return false;
        // Second-order velocity-continuity check: high-speed whips/zooms match neighboring step velocity!
        auto neighbor_ok=[&](int n0,int n1){
            if(n0<0||n1<0||n0>=n||n1>=n||n0==n1)return false;
            V3 p0{},d0{},p1{},d1{};float r0{},f0{},r1{},f1{};
            baked_cam_pose(n0,p0,d0,r0,f0);
            baked_cam_pose(n1,p1,d1,r1,f1);
            const V3 vn=p1-p0;
            const float dn=length(vn);
            const float an=std::acos(std::clamp(dot(d0,d1),-1.f,1.f))/radians;
            const float rn=std::abs(std::remainder(r1-r0,360.f));
            const float fn=std::abs(f1-f0);
            const bool pos_ok=(dpos<=38.f)||(dn>1.f&&dpos<=2.35f*dn+18.f&&dot(v_curr,vn)/(dpos*dn)>0.68f);
            const bool ang_ok=(dang<=18.f)||(dang<=2.35f*an+8.f);
            const bool roll_ok=(droll<=3.5f)||(droll<=2.35f*rn+2.5f);
            const bool fov_ok=(dfov<=3.5f)||(dfov<=2.35f*fn+2.5f);
            return pos_ok&&ang_ok&&roll_ok&&fov_ok;
        };
        if(j==i+1&&(neighbor_ok(i-1,i)||neighbor_ok(j,j+1)))return false;
        return true;
    }
    bool shot_bounds(float time,float& lo,float& hi)const{
        if(camera.empty())return false;
        lo=0.f;hi=duration();
        bool found=false;
        auto boundary=[&](float at){
            if(at<=0.f||at>duration())return false;
            found=true;
            if(at<=time+1e-5f){lo=at;return false;}
            // Span ends are inclusive, the next shot owns its first sample.
            hi=at-.0005f;
            return true;
        };
        if(vmd_cam.valid){
            for(size_t k=1;k<vmd_cam.keys.size();++k)
                if(vmd_cam.cut_before[k]&&boundary(float(vmd_cam.keys[k].frame)/30.f))break;
        }else{
            for(int k=1;k<int(camera.size());++k)
                if(is_camera_cut(k-1,k)&&boundary(float(k)/60.f))break;
        }
        return found&&lo<=time&&time<=hi;
    }
    bool is_cut_transition(float prev_time,float cur_time)const{
        if(camera.empty())return true;
        if(vmd_cam.valid)return vmd_cam.has_cut_between(prev_time,cur_time);
        const int i=sample(prev_time).i;
        const int j=sample(cur_time).i;
        if(i==j)return false;
        const int lo=(std::min)(i,j), hi=(std::max)(i,j);
        if(hi-lo>4)return true;
        for(int k=lo;k<hi;++k)if(is_camera_cut(k,k+1))return true;
        return false;
    }
    void eval_camera_raw(float eval_time,V3& pivot,V3& dir,V3& pos,float& dist,float& fov,float& roll,bool& out_cut)const{
        if(vmd_cam.valid){
            const auto s=vmd_cam.eval(eval_time);
            pivot=s.pivot;dir=s.dir;pos=s.pos;dist=s.distance;fov=s.fov;roll=s.roll;out_cut=s.hard_cut;
            return;
        }
        const auto t=sample(eval_time);
        auto v=camera[t.i];
        const auto& next=camera[t.j];
        roll=cam_roll.empty()?0.f:cam_roll[t.i];
        const float roll_next=cam_roll.empty()?0.f:cam_roll[t.j];
        out_cut=is_camera_cut(t.i,t.j);
        V3 dir_a=unit(v.ray)*(v.distance>0.f?-1.f:1.f);
        if(!out_cut){
            const V3 dir_b=unit(next.ray)*(next.distance>0.f?-1.f:1.f);
            dir=slerp_dir(dir_a,dir_b,t.a);
            v.center=v.center*(1.f-t.a)+next.center*t.a;
            v.distance+=(next.distance-v.distance)*t.a;
            v.fov+=(next.fov-v.fov)*t.a;
            roll=roll+std::remainder(roll_next-roll,360.f)*t.a;
        }else{
            dir=dir_a;
        }
        pivot=v.center;
        dist=std::abs(v.distance);
        pos=pivot-dir*dist;
        fov=v.fov;
    }
    // Estimate per-actor clip-level portrait height offset (cm) so close-ups preserve
    // level authored framing across diverse source MMD heights and WuWa body proportions.
    void prepare_camera_height_profile(){
        camHeightOffset[0]=camHeightOffset[1]=0.f;
        if(camera.size()<2||frames<2)return;
        std::vector<float> samples[2];
        const int step=(std::max)(1,frames/240);
        constexpr float ref_aspect=16.f/9.f;
        for(int f=0;f<frames;f+=step){
            const float t_sec=float(f)/60.f;
            V3 piv{},dir{},pos{};float dist{},fov{},roll{};bool cut=false;
            eval_camera_raw(t_sec,piv,dir,pos,dist,fov,roll,cut);
            if(std::abs(dir.z)>0.45f)continue;
            const float vtan=std::tan(.5f*fov*radians);
            if(!(vtan>0.01f&&vtan<5.f))continue;
            V3 right=cross(V3{0.f,0.f,1.f},dir);
            if(length(right)<1e-4f)continue;
            right=unit(right);
            const V3 up=cross(dir,right);
            const auto ts=sample(t_sec);
            int best_s=-1;float best_cost=1e6f;V3 best_eye{};float best_z=0.f;
            for(int s=0;s<sides();++s){
                const V3 eye=head_eye_stage(s,ts,Q{});
                const V3 rel=eye-pos;
                const float z=dot(rel,dir);
                if(z<=25.f)continue;
                const float hh=z*vtan;
                if(hh>95.f)continue;
                const float sx=std::abs(dot(rel,right))/(ref_aspect*(std::max)(1.f,hh));
                const float sy=std::abs(dot(rel,up))/(std::max)(1.f,hh);
                const float cost=std::hypot(sx,sy);
                if(cost<best_cost){best_cost=cost;best_s=s;best_eye=eye;best_z=z;}
            }
            if(best_s>=0&&best_cost<1.15f){
                const float ray_z=pos.z+dir.z*best_z;
                const float dz=best_eye.z-ray_z;
                if(dz>=-32.f&&dz<=42.f)samples[best_s].push_back(dz);
            }
        }
        for(int s=0;s<sides();++s){
            if(samples[s].size()>=6){
                auto mid=samples[s].begin()+samples[s].size()/2;
                std::nth_element(samples[s].begin(),mid,samples[s].end());
                // Leave ~4 cm natural headroom above eye line on level close-ups.
                camHeightOffset[s]=std::clamp(*mid-4.f,-24.f,28.f);
            }
        }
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
                    float eval_time,float* out5,bool ownStage=false,int castIndex=-1)const{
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
        const auto& origin=ownStage?f.world[side]:f.world[0];
        const Q stage=origin.rotation*(ownStage?p.basis:parts[0].basis);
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
        out5[2]=float(origin.z)+pos.z+height(side,castIndex);
        // Blend 62% chest forward + 38% head forward horizontally so fast 90-deg head whips never violently yank yaw.
        V3 g_xy{chest_fwd.x*0.62f+head_fwd.x*0.38f,chest_fwd.y*0.62f+head_fwd.y*0.38f,0.f};
        if(length(g_xy)<1e-4f)g_xy=V3{head_fwd.x,head_fwd.y,0.f};
        out5[3]=std::atan2(head_fwd.z,std::hypot(head_fwd.x,head_fwd.y))/radians;
        out5[4]=std::atan2(g_xy.y,g_xy.x)/radians;
        return true;
    }
    template<class Frame>
    bool dance_view(const Frame& frame,int side,const V3& forward,const Q& head,const Q& chest,
                    float time,float* out,bool ownStage=false,int castIndex=-1)const{
        V3 pos{};
        float pitch=0.f,x=0.f,y=0.f;
        // Symmetric sampling also works on pause and seek without trailing a fast slide.
        for(int i=-4;i<=4;++i){
            const float weight=float(5-std::abs(i))/25.f;
            float p[5];
            if(!pov_anchor(frame,side,forward,head,chest,time+i/60.f,p,ownStage,castIndex))return false;
            pos=pos+V3{p[0],p[1],p[2]}*weight;
            pitch+=weight*p[3];
            x+=weight*std::cos(p[4]*radians);
            y+=weight*std::sin(p[4]*radians);
        }
        out[0]=pos.x;out[1]=pos.y;out[2]=pos.z;
        out[3]=pitch;out[4]=std::atan2(y,x)/radians;
        return true;
    }
    // Raw + framing correction split so CameraFollow can smooth only the small
    // framing offset while keeping the authored VMD trajectory 100% zero-lag!
    struct FramingDelta { V3 pos{}; float pitch{}, yaw{}; };

    // V4 camera output: [x, y, z, pitch, yaw, roll_deg (UE LH), hfov_deg] + exact hard-cut flag.
    // Mode 0 (default): Portrait-preserving parallel height match + deadzone safe-box guard.
    // Mode 1: Legacy angle-centering close-up framing.
    // Mode 2: Raw authored VMD camera (+ optional manual height/zoom trim).
    template<class Frame> void view_v4(const Frame& f,float* out7,float aspect,bool& out_cut,
                                       const V3* faces=nullptr,float eval_time=-1.f,
                                       FramingDelta* out_delta=nullptr,float* out_raw7=nullptr)const{
        const auto& w=f.world[0];
        const float time_sec=eval_time>=0.f?eval_time:f.time;
        const auto t=sample(time_sec);
        V3 piv_s{},dir_s{},pos_s{};float dist_s{},fov{},roll{};
        eval_camera_raw(time_sec,piv_s,dir_s,pos_s,dist_s,fov,roll,out_cut);

        const float vtan=std::tan(.5f*fov*radians);
        const float raw_hfov=2.f*std::atan(vtan*aspect)/radians;
        const float fov_off=std::clamp(camFovOffset.load(),-20.f,45.f);
        const float hfov=std::clamp(raw_hfov+fov_off,16.f,120.f);
        const float base_hfov=std::clamp(raw_hfov,8.f,120.f);
        const float fov_scale=(vtan*aspect/std::tan(.5f*base_hfov*radians));
        const float zoom=std::clamp(camZoomScale.load(),0.40f,3.00f);

        const auto stage=w.rotation*parts[0].basis;
        V3 dir=rotate(stage,dir_s);
        V3 tgt=rotate(stage,piv_s);
        V3 pos=tgt+rotate(stage,pos_s-piv_s)*(fov_scale*zoom);

        // 1) Universal ground-clearance clamp: prevents ANY dance VMD from dipping beneath the floor!
        if(pos.z<18.f){
            pos.z=18.f;
            const V3 redir=tgt-pos;
            if(length(redir)>1.f)dir=unit(redir);
        }

        const V3 raw_pos=pos;
        const float raw_pitch=std::clamp(std::atan2(dir.z,std::hypot(dir.x,dir.y))/radians,-89.f,89.f);
        const float raw_yaw=std::atan2(dir.y,dir.x)/radians;
        const float raw_roll=std::clamp(std::remainder(-roll,360.f),-180.f,180.f);

        const int mode=std::clamp(camFramingMode.load(),0,2);

        const V3 e0=faces?faces[0]:head_eye_stage(0,t,stage);
        const V3 e1=sides()==2?(faces?faces[1]:head_eye_stage(1,t,stage)):e0;

        if(mode==0){
            // Portrait-preserving parallel height match + deadzone safe-box guard.
            // Keeps authored level perspective and rule-of-thirds composition intact!
            V3 right=cross(V3{0.f,0.f,1.f},dir);
            if(length(right)<1e-4f)right={0.f,1.f,0.f};
            else right=unit(right);
            const V3 up=cross(dir,right);
            const V3 es[2]{e0,e1};
            float zs[2]{},cost[2]{},ws[2]{},best=1e6f,wsum=0.f,zsum=0.f;
            const float c=std::cos(roll*radians),sn=std::sin(roll*radians);
            for(int s=0;s<sides();++s){
                const V3 rel=es[s]-pos;
                zs[s]=dot(rel,dir);
                if(zs[s]<=25.f){cost[s]=1e6f;continue;}
                const float x=dot(rel,right),y=dot(rel,up);
                const float hh=(std::max)(1.f,zs[s]*vtan);
                const float scrX=(x*c+y*sn)/(aspect*hh);
                const float scrY=(y*c-x*sn)/hh;
                cost[s]=std::hypot(scrX,scrY);
                best=(std::min)(best,cost[s]);
            }
            for(int s=0;s<sides();++s){
                if(zs[s]<=25.f)continue;
                const float wz=smooth_weight((zs[s]-25.f)/25.f);
                // Sharp subject lock so an off-screen partner never pulls a solo close-up.
                ws[s]=std::exp(-6.f*(cost[s]-best))*wz;
                wsum+=ws[s];
                zsum+=ws[s]*zs[s];
            }
            if(wsum>0.001f){
                const float z_avg=zsum/wsum;
                const float hh_raw=z_avg*vtan;
                const V3 e_avg=(es[0]*ws[0]+es[1]*ws[1])*(1.f/wsum);
                const float ray_z_raw=pos.z+dir.z*z_avg;
                const float above_raw=e_avg.z-ray_z_raw;
                // Step 1: Parallel Z height compensation (0 deg pitch/yaw distortion!)
                const float cu_shift=smooth_weight((115.f-hh_raw)/45.f);
                const float head_gate=smooth_weight((56.f-above_raw)/18.f);
                const float clip_dz=(ws[0]*camHeightOffset[0]+ws[1]*camHeightOffset[1])/wsum;
                pos.z=(std::max)(18.f,pos.z+clip_dz*cu_shift*head_gate);

                // Step 2: Deadzone safe-box guard (zero intervention inside comfortable portrait box!)
                const V3 rel=e_avg-pos;
                const float zn=dot(rel,dir);
                if(zn>25.f){
                    const float hhn=(std::max)(1.f,zn*vtan);
                    const float xn=dot(rel,right),yn=dot(rel,up);
                    const float scr_x=(xn*c+yn*sn)/(aspect*hhn);
                    const float scr_y=(yn*c-xn*sn)/hhn;
                    const float guard_gate=smooth_weight((92.f-hhn)/30.f)*head_gate*
                                           smooth_weight((2.15f-std::hypot(scr_x,scr_y))/0.65f);
                    if(guard_gate>0.001f){
                        // Excess in rotated screen space beyond safe box [-0.58,+0.58] x [-0.40,+0.56]
                        const float ex_sx=scr_x>0.58f?(scr_x-0.58f):(scr_x<-0.58f?(scr_x+0.58f):0.f);
                        const float ex_sy=scr_y>0.56f?(scr_y-0.56f):(scr_y<-0.40f?(scr_y+0.40f):0.f);
                        if(std::abs(ex_sx)>1e-4f||std::abs(ex_sy)>1e-4f){
                            const float dx_scr=ex_sx*aspect*hhn;
                            const float dy_scr=ex_sy*hhn;
                            // Rotate back from rolled screen axes into camera (right, up) plane
                            const float dx_cam=dx_scr*c-dy_scr*sn;
                            const float dy_cam=dx_scr*sn+dy_scr*c;
                            const float shift_r=std::clamp(dx_cam*guard_gate,-20.f,20.f);
                            const float shift_u=std::clamp(dy_cam*guard_gate,-26.f,28.f);
                            pos=pos+right*shift_r+up*shift_u;
                            pos.z=(std::max)(18.f,pos.z);

                            // Only if extreme telephoto still leaves eye outside outer safe margin,
                            // add a gentle residual angle rescue (zero effect on normal close-ups!).
                            const V3 rel2=e_avg-pos;
                            const float zn2=(std::max)(10.f,dot(rel2,dir));
                            const float hhn2=(std::max)(1.f,zn2*vtan);
                            const float x2=dot(rel2,right),y2=dot(rel2,up);
                            const float sx2=(x2*c+y2*sn)/(aspect*hhn2);
                            const float sy2=(y2*c-x2*sn)/hhn2;
                            const float rx_s=sx2>0.66f?(sx2-0.66f):(sx2<-0.66f?(sx2+0.66f):0.f);
                            const float ry_s=sy2>0.62f?(sy2-0.62f):(sy2<-0.46f?(sy2+0.46f):0.f);
                            if(std::abs(rx_s)>1e-4f||std::abs(ry_s)>1e-4f){
                                const float rx_c=rx_s*aspect*c-ry_s*sn;
                                const float ry_c=rx_s*aspect*sn+ry_s*c;
                                const float ang_x=std::clamp(std::atan(rx_c*vtan)*guard_gate,-0.24f,0.24f);
                                const float ang_y=std::clamp(std::atan(ry_c*vtan)*guard_gate,-0.24f,0.24f);
                                dir=unit(dir+right*std::tan(ang_x)+up*std::tan(ang_y));
                            }
                        }
                    }
                }
            }
        }else if(mode==1){
            // Legacy strong eye-centering mode (preserved for users who prefer it).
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
                ax[s]=std::atan2(dot(rel,right),(std::max)(zs[s],10.f));
                ay[s]=std::atan2(dot(rel,up),(std::max)(zs[s],10.f));
                const float ang=std::hypot(ax[s],ay[s]);
                if(zs[s]<=25.f)continue;
                min_ang=(std::min)(min_ang,ang);
                const float x=dot(rel,right),y=dot(rel,up);
                const float halfHeight=(std::max)(1.f,zs[s]*vtan);
                const float screenX=(x*c+y*sn)/(aspect*halfHeight);
                const float screenY=(y*c-x*sn)/halfHeight;
                cost[s]=std::hypot(screenX,screenY);
                best=(std::min)(best,cost[s]);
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
                const float cu=smooth_weight((82.f-half_h_face)/32.f);
                const float ray_z_at_face=pos.z+dir.z*z_avg;
                const float above=(ws[0]*e0.z+ws[1]*e1.z)/wsum-ray_z_at_face;
                const float head_gate=smooth_weight((48.f-above)/16.f);
                const float ang_gate=smooth_weight((0.60f-min_ang)/0.25f);
                const float amt=cu*head_gate*ang_gate;
                if(amt>.001f){
                    const float ax_avg=(ws[0]*ax[0]+ws[1]*ax[1])/wsum;
                    const float ay_avg=(ws[0]*ay[0]+ws[1]*ay[1])/wsum;
                    const float headroom=0.04f*fov*radians;
                    const float sx=std::clamp(ax_avg,-0.34f,0.34f)*amt;
                    const float sy=std::clamp(ay_avg-headroom,-0.34f,0.34f)*amt;
                    dir=unit(dir+right*std::tan(sx)+up*std::tan(sy));
                }
            }
        }

        if((has_clean_cam||vmd_cam.valid)&&wideFraming.load()&&mode!=2){
            const V3 center=sides()==2?((e0+e1)*0.5f):e0;
            const float depth=dot(center-pos,dir);
            const float farWeight=smooth_weight((depth*vtan-90.f)/65.f);
            if(farWeight>0.f){
                V3 right=cross(V3{0.f,0.f,1.f},dir);
                if(length(right)>1e-4f){
                    right=unit(right);
                    const float drift=dot(center-pos,right);
                    const float margin=depth*vtan*aspect*.08f;
                    pos=pos+right*((drift-std::clamp(drift,-margin,margin))*farWeight);
                }
            }
        }

        // Apply live user manual height & stage-aligned X/Y shift AFTER auto framing so wideFraming never fights user sliders!
        // Stage space (verified by convert.py): +X is stage front, -Y is screen-right when facing stage.
        V3 user_shift{};
        const float off_x=std::clamp(camOffsetX.load(),-300.f,300.f);
        const float off_y=std::clamp(camOffsetY.load(),-300.f,300.f);
        const float manual_dz=std::clamp(camHeightTrim.load(),-150.f,200.f);
        if(std::abs(off_x)>1e-3f||std::abs(off_y)>1e-3f){
            V3 st_fwd=rotate(stage,V3{1.f,0.f,0.f});st_fwd.z=0.f;
            st_fwd=length(st_fwd)>1e-4f?unit(st_fwd):V3{1.f,0.f,0.f};
            V3 scr_right=cross(V3{0.f,0.f,1.f},st_fwd*-1.f);scr_right.z=0.f;
            scr_right=length(scr_right)>1e-4f?unit(scr_right):V3{0.f,-1.f,0.f};
            user_shift=scr_right*off_x+st_fwd*off_y;
        }
        const V3 adj_raw_pos{raw_pos.x+user_shift.x,raw_pos.y+user_shift.y,(std::max)(18.f,raw_pos.z+manual_dz)};
        pos={pos.x+user_shift.x,pos.y+user_shift.y,(std::max)(18.f,pos.z+manual_dz)};
        if(out_raw7){
            out_raw7[0]=float(w.x)+adj_raw_pos.x;out_raw7[1]=float(w.y)+adj_raw_pos.y;out_raw7[2]=float(w.z)+adj_raw_pos.z;
            out_raw7[3]=raw_pitch;out_raw7[4]=raw_yaw;out_raw7[5]=raw_roll;out_raw7[6]=hfov;
        }

        const float final_pitch=std::clamp(std::atan2(dir.z,std::hypot(dir.x,dir.y))/radians,-89.f,89.f);
        const float final_yaw=std::atan2(dir.y,dir.x)/radians;
        if(out_delta){
            out_delta->pos=pos-adj_raw_pos;
            out_delta->pitch=final_pitch-raw_pitch;
            out_delta->yaw=std::remainder(final_yaw-raw_yaw,360.f);
        }
        out7[0]=float(w.x)+pos.x;out7[1]=float(w.y)+pos.y;out7[2]=float(w.z)+pos.z;
        out7[3]=final_pitch;
        out7[4]=final_yaw;
        // MMD LH (+Z roll lifts right up) -> UE LH (+roll tilts right down): exact negation!
        out7[5]=raw_roll;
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
    float track_anim_base{-1.f},track_render_t{-1.f};
    double track_anim_wall{},track_prev_now{};
    Clip::FramingDelta track_delta{};
    V3 live_face_delta[2]{};
    // Phase-locked continuous render clock for track camera: eliminates 60Hz-anim vs 120Hz-render
    // beat judder while snapping cleanly across true VMD hard cuts and seeks.
    float track_eval_time(float anim_time,double now,bool paused,bool reset,float tempo,const Clip& clip){
        const double raw_dt=now-track_prev_now;
        track_prev_now=now;
        const float dt=float(raw_dt);
        if(reset||paused||track_anim_base<0.f||raw_dt<0.||raw_dt>.12||
           std::abs(anim_time-track_anim_base)>.25f||anim_time<track_anim_base-.05f){
            track_anim_base=track_render_t=anim_time;
            track_anim_wall=now;
            return anim_time;
        }
        const float next=track_render_t+dt*tempo;
        if(anim_time>track_anim_base){
            track_anim_base=anim_time;
            track_anim_wall=now;
        }
        const float age=float(std::clamp(now-track_anim_wall,0.,.035));
        const float target_t=track_anim_base+age*tempo;
        const float error=target_t-next;
        const float correction=std::clamp(error*(1.f-std::exp(-dt/.065f)),-dt*.25f,dt*.25f);
        const float limit=(std::min)(clip.duration(),track_anim_base+.035f*tempo);
        const float candidate=std::clamp(next+correction,track_render_t,limit);
        // Never drift across a hard cut boundary prematurely before anim_time reaches it.
        if(clip.is_cut_transition(track_render_t,candidate)&&!clip.is_cut_transition(track_render_t,anim_time)){
            return track_render_t;
        }
        track_render_t=candidate;
        return track_render_t;
    }
    // Smooth live head-pose offset relative to clip FK baseline (gracefully decays to 0 on stale frames,
    // eliminating instant source-switch twitches on close-ups!).
    V3 blend_live_face(int side,const V3& clip_eye,const V3* live_eye,double dt,bool cut){
        if(side<0||side>=2)return clip_eye;
        const V3 target=live_eye?(*live_eye-clip_eye):V3{};
        if(cut||dt<=0.||dt>.12){
            live_face_delta[side]=live_eye?target:V3{};
        }else{
            const float a=1.f-std::exp(-float(dt)/.040f);
            live_face_delta[side]=live_face_delta[side]+(target-live_face_delta[side])*a;
        }
        return clip_eye+live_face_delta[side];
    }
    // Smooth ONLY the small portrait/wide framing correction delta (45ms), keeping the raw VMD
    // trajectory 100% zero-lag and eliminating false 100cm/25deg filter7 resets on high-speed whips!
    void compose_track_v4(float* out7,const float* raw7,const Clip::FramingDelta& delta,
                          uint64_t session,float eval_time,double now,bool force_cut){
        const double dt=now-previous;
        const bool reset=force_cut||generation!=session||mode!=3||dt>.12||dt<0.;
        const float a=reset?1.f:(1.f-std::exp(-float(dt)/.045f));
        if(reset){
            track_delta=delta;
        }else{
            track_delta.pos=track_delta.pos+(delta.pos-track_delta.pos)*a;
            track_delta.pitch+=(delta.pitch-track_delta.pitch)*a;
            track_delta.yaw=std::remainder(track_delta.yaw+std::remainder(delta.yaw-track_delta.yaw,360.f)*a,360.f);
        }
        out7[0]=raw7[0]+track_delta.pos.x;
        out7[1]=raw7[1]+track_delta.pos.y;
        out7[2]=raw7[2]+track_delta.pos.z;
        out7[3]=std::clamp(raw7[3]+track_delta.pitch,-89.f,89.f);
        out7[4]=std::remainder(raw7[4]+track_delta.yaw,360.f);
        out7[5]=raw7[5];
        out7[6]=raw7[6];
        for(int i=0;i<7;++i)value[i]=out7[i];
        generation=session;mode=3;previous=now;clock=eval_time;
    }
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
    // Keep the full dancer in the shadow pass. Clear the posed skull and
    // neck even when the upper or lower frustum edge swings behind vertical.
    static void place_eye(float* pose,V3 skull,V3 neck,float size,float pitch,float yaw,float aspect){
        const float fx=std::cos(yaw*radians),fy=std::sin(yaw*radians);
        const float half=std::atan(std::tan(pose[6]*.5f*radians)/std::clamp(aspect,1.25f,2.6f));
        const float tilt=std::clamp(pitch,-89.f,89.f)*radians;
        const float edge=std::copysign(std::max(0.f,std::abs(tilt)+half-90.f*radians),tilt);
        const float z=pose[2]+7.5f*size;
        const auto clearance=[&](V3 center,float radius){
            const float projected=radius/std::cos(edge)+(center.z-z)*std::tan(edge);
            return (center.x-pose[0])*fx+(center.y-pose[1])*fy+std::max(radius,projected);
        };
        float distance=9.0f*size;
        for(float limit:{clearance(skull,13.5f),clearance(neck,5.5f*size)}){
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
struct EnsembleMember {
    std::shared_ptr<const Clip> clip;
    int clipSide{};
    int groupIndex{};
    int groupLead{};
    int stageSlot{-1};
    int model{-1};
    int displayNumber{}; // 1..6 project actor number
    bool ownStage{};
};
struct Ensemble {
    int count{};
    int nativeMask{}; // bit k (0..5) = ensemble member k runs Native39 physics
    float duration{};
    std::shared_ptr<const Clip> primaryClip;
    std::array<EnsembleMember,max_cast> members{};
    int nativeCount()const{
        int n=0;
        for(int k=0;k<count&&k<max_cast;++k)if(nativeMask&(1<<k))++n;
        return n;
    }
};
#include "WuWaLiveShotAnalysis.inl"
#include "WuWaLiveMmdCuts.inl"
struct LiveStageCamera {
    wuwa_live_timeline::StageCameraPose base{};
    bool hasBase{};
    uint64_t generation{};
    float eye[3]{300.f, 0.f, 125.f};
    float dir[3]{-1.f, 0.f, 0.f};
    float pitch{}, yaw{180.f}, roll{}, hfov{60.f}, focusDist{300.f};
    uint8_t source{}; // 0=none, 1=free, 2=vmd, 3=director, 4=timeline, 5=pov
    bool valid{};
};
struct RebakeCache {
    uint64_t generation{};
    std::array<uint64_t,max_cast> poseHash{};
    std::array<bool,max_cast> valid{};
    std::array<bool,max_cast> mirrored{};
    std::array<SkirtBake,max_cast> track{};
};
struct Player {
    std::atomic<std::shared_ptr<const Clip>> active;
    std::atomic<std::shared_ptr<const Ensemble>> ensemble;
    std::atomic<std::shared_ptr<const wuwa_live_timeline::TimelineEdit>> timelineEdit;
    std::atomic<uint64_t> timelineEditVer{1};
    std::atomic<std::shared_ptr<const RebakeCache>> rebakeCache;
    std::atomic<uint64_t> rebakeCacheVer{1};
    std::atomic<uint32_t> liveCamSeq{0};
    LiveStageCamera liveCamData{};
    void publish_rebake_cache(std::shared_ptr<const RebakeCache> snap){
        rebakeCache.store(std::move(snap),std::memory_order_release);
        rebakeCacheVer.fetch_add(1,std::memory_order_release);
    }
    void publish_live_stage_camera(const LiveStageCamera& cam) noexcept {
        const uint32_t s = liveCamSeq.load(std::memory_order_relaxed);
        liveCamSeq.store(s + 1u, std::memory_order_release);
        liveCamData = cam;
        liveCamSeq.store(s + 2u, std::memory_order_release);
    }
    bool read_live_stage_camera(LiveStageCamera& out) const noexcept {
        for (int tries = 0; tries < 4; ++tries) {
            const uint32_t s0 = liveCamSeq.load(std::memory_order_acquire);
            if (s0 & 1u) continue;
            const LiveStageCamera copy = liveCamData;
            const uint32_t s1 = liveCamSeq.load(std::memory_order_acquire);
            if (s0 == s1) { out = copy; return copy.valid; }
        }
        return false;
    }
    std::shared_ptr<const wuwa_live_timeline::TimelineEdit> publish_timeline_edit(
        std::shared_ptr<const wuwa_live_timeline::TimelineEdit> snap){
        auto prev=timelineEdit.exchange(std::move(snap),std::memory_order_acq_rel);
        timelineEditVer.fetch_add(1,std::memory_order_release);
        return prev;
    }
    std::atomic<float> povFov{86};
    std::atomic<bool> recenter{},hideSpectator{true};
    std::atomic<float> time{},seek{-1},tempo{1},volume{.65f},audio_delay{},loop_from{},loop_to{-1};
    std::atomic<const char*> appliedPhysics[max_cast]{};
    std::atomic<bool> assistGaze{true},liveFabric{true},lockBangs{false},loop{},music{true},camera{true},paused{},sound_error{};
    std::atomic<bool> keepStagePlacement{false};
    std::atomic<bool> mirror[max_cast]{};
    std::atomic<uint64_t> tick{},generation{};
    float previous{};
    std::atomic<std::shared_ptr<const cinematography::Programs>> shotPlan;
    void start_ensemble(std::shared_ptr<const Ensemble> ens,std::shared_ptr<const cinematography::Programs> plan={}){
        shotPlan.store(std::move(plan));
        for(auto& trim:heightTrim)trim=0.f;
        for(auto& route:appliedPhysics)route=nullptr;
        publish_rebake_cache(nullptr);
        publish_live_stage_camera(LiveStageCamera{});
        performanceActive=false;time=0;seek=-1;tick=0;generation=0;paused=false;sound_error=false;recenter=false;
        loop_from=0;loop_to=-1;audio_delay=0;
        auto primary=ens?(ens->primaryClip?ens->primaryClip:ens->members[0].clip):std::shared_ptr<const Clip>{};
        ensemble.store(std::move(ens));
        active.store(std::move(primary));
    }
    void start(std::shared_ptr<const Clip> clip){
        if(!clip){stop();return;}
        auto ens=std::make_shared<Ensemble>();
        ens->count=clip->sides();
        ens->nativeMask=clip->nativeMask;
        ens->duration=clip->duration();
        ens->primaryClip=clip;
        const bool own=keepStagePlacement.load();
        for(int s=0;s<ens->count;++s){
            ens->members[s]={clip,s,0,0,-1,s?clip->reply:clip->lead,s+1,own};
        }
        start_ensemble(std::move(ens));
    }
    void stop(){shotPlan.store(nullptr);performanceActive=false;stageCutFade=0;stageDefocus=0;wuwa_live_session::coordinator.end();active.store(nullptr);ensemble.store(nullptr);publish_timeline_edit(nullptr);publish_rebake_cache(nullptr);publish_live_stage_camera(LiveStageCamera{});tick=0;}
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
            if(!repeat||end<=from){performanceActive=false;tick=0;return false;}
            value=from+std::fmod(value-from,end-from);
        }
        value=std::clamp(value,0.f,duration);
        time.store(value);tick.store(now);performanceActive=true;return true;
    }
};
inline Player player;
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

