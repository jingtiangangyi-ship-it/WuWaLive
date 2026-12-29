template<class Bone>
inline bool matches_fabric_bones(const std::vector<Bone>& xb,const bool (&seen)[max_bones]){
    const int bn=static_cast<int>(xb.size());
    // Match the solver's radial brim supports, which remain in body layer 0.
    int children[max_bones]{};
    bool flex[max_bones]{};
    for(int j=0;j<bn;++j){
        const int parent=xb[j].p;
        if(parent>=j)return false;
        if(parent>=0&&xb[parent].k==xb[j].k)++children[parent];
    }
    for(int j=0;j<bn;++j){
        const int head=xb[j].p;
        if(xb[j].k||head<0||children[j]<4||xb[j].x[2]<xb[head].x[2]+6.f)continue;
        bool hasHair=false;
        int spokes=0;
        for(int h=0;h<bn;++h){
            if(xb[h].k==4&&xb[h].p==head)hasHair=true;
            if(xb[h].k||xb[h].p!=j||!children[h])continue;
            const float dx=xb[h].x[0]-xb[j].x[0],dy=xb[h].x[1]-xb[j].x[1];
            if(xb[h].x[2]-xb[j].x[2]<-3.f&&dx*dx+dy*dy>36.f)++spokes;
        }
        if(hasHair&&spokes==children[j])
            for(int h=j+1;h<bn;++h)if(!xb[h].k&&xb[h].p==j)flex[h]=true;
    }
    for(int j=0;j<bn;++j)if(seen[j]!=(xb[j].k!=0||flex[j]))return false;
    return true;
}

inline constexpr std::pair<int,int> extra_layers[]={
#include "WuWaLiveDanceExtras.inl"
};
inline std::vector<int> Clip::fabric_bones(int side,bool includeExtras)const{
    using namespace wuwa_live_sdf;
    using namespace wuwa_live_cloth;
    using namespace wuwa_live_piao;
    const int id=side?reply:lead;
    std::vector<int> bones;
    if(parts[side].count>512)return bones;
    if(!wuwa_live_sdf::supported(id)){
        if(id>=74 && fabric_supported(id)){
            for(int i=fabric_ranges[id];i<fabric_ranges[id+1];++i)
                bones.push_back(fabric_nodes[i].pivot);
        }
        return bones;
    }
    for(int i=chain_ranges[id];i<chain_ranges[id+1];++i){
        const auto& chain=skirt_chains[i];
        for(int k=chain.bone_start;k<chain.bone_end;++k)bones.push_back(skirt_cbones[k].bone);
    }
    for(int i=fit_node_ranges[id];i<fit_node_ranges[id+1];++i)
        if(fit_nodes[i].group==1)bones.push_back(fit_nodes[i].bone);
    for(int i=piao_ranges[id];i<piao_ranges[id+1];++i)bones.push_back(piao_nodes[i].bone);
    std::sort(bones.begin(),bones.end());
    bones.erase(std::unique(bones.begin(),bones.end()),bones.end());
    if(includeExtras)for(auto [model,bone]:extra_layers)if(model==id)bones.push_back(bone);
    return bones;
}
inline uint64_t Clip::checksum(const SkirtBake* tracks,int count,unsigned char fitted){
    uint64_t hash=(14695981039346656037ull^fitted)*1099511628211ull;
    for(int side=0;side<count;++side){
        const auto& v=tracks[side].values;
        auto bytes=reinterpret_cast<const unsigned char*>(v.data());
        for(size_t i=0;i<v.size()*sizeof(Q);++i)hash=(hash^bytes[i])*1099511628211ull;
    }
    return hash;
}
inline bool Clip::reuse_fabric(){
    // Keep the destination album's path for edits. Only share immutable base
    // tracks keyed by both decoded bodies, in the same solver generation.
    if(read_fabric())return true;
    const auto cache=fabric_path.parent_path();
    const auto album=cache.parent_path();
    std::error_code ec;
    fs::directory_iterator it(album.parent_path(),ec),end;
    for(;!ec&&it!=end;it.increment(ec)){
        const auto& other=it->path();
        if(other==album||!other.filename().wstring().starts_with(L"MMD-"))continue;
        std::error_code err;
        const auto file=other/cache.filename()/fabric_path.filename();
        if(fs::is_regular_file(file,err)&&read_fabric(file))return true;
    }
    return false;
}
inline bool Clip::read_fabric(const fs::path& previous){
    const auto target=previous.empty()?fabric_path:previous;
    std::ifstream in(target,std::ios::binary);
    if(!in)return false;
    char magic[4]{};
    if(!in.read(magic,4))return false;
    const bool shared=!previous.empty()&&previous.parent_path().filename()==L".fabric40xpbd6";
    if(shared&&(previous.filename()!=fabric_path.filename()||std::memcmp(magic,"WFC4",4)!=0))return false;
    if((previous.empty()||shared)&&std::memcmp(magic,"WFC4",4)==0){
        in.seekg(0,std::ios::end);
        const auto sz=in.tellg();
        if(sz<24||sz>(512ll<<20))return false;
        std::vector<unsigned char> buf(static_cast<size_t>(sz));
        in.seekg(0,std::ios::beg);
        if(!in.read(reinterpret_cast<char*>(buf.data()),static_cast<std::streamsize>(buf.size())))return false;
        uint64_t hash=14695981039346656037ull;
        for(size_t i=0;i+8<buf.size();++i)hash=(hash^buf[i])*1099511628211ull;
        uint64_t stored{};
        std::memcpy(&stored,buf.data()+buf.size()-8,sizeof(stored));
        if(hash!=stored)return false;
        int32_t ver{},file_sides{},file_frames{};
        std::memcpy(&ver,buf.data()+4,4);
        std::memcpy(&file_sides,buf.data()+8,4);
        std::memcpy(&file_frames,buf.data()+12,4);
        if(ver!=2||file_sides!=sides()||file_frames!=frames)return false;
        size_t off=16;
        SkirtBake tracks[2];
        for(int side=0;side<file_sides;++side){
            if(off+8>buf.size()-8)return false;
            int32_t model_id{},bone_count{};
            std::memcpy(&model_id,buf.data()+off,4);
            std::memcpy(&bone_count,buf.data()+off+4,4);
            off+=8;
            const int expected=side?reply:lead;
            if(model_id!=expected||bone_count<=0||bone_count>512||bone_count>parts[side].count)return false;
            const size_t ids_bytes=size_t(bone_count)*4;
            const size_t key_count=size_t(frames)*size_t(bone_count);
            const size_t keys_bytes=key_count*28;
            if(off+ids_bytes+keys_bytes>buf.size()-8)return false;
            auto& track=tracks[side];
            track.bones.resize(size_t(bone_count));
            std::memcpy(track.bones.data(),buf.data()+off,ids_bytes);
            off+=ids_bytes;
            bool seen[max_bones]{};
            for(int b:track.bones){
                if(b<=0||b>=parts[side].count||seen[b])return false;
                seen[b]=true;
            }
            track.values.resize(key_count);
            track.deltas.resize(key_count);
            for(size_t k=0;k<key_count;++k){
                float raw[7]{};
                std::memcpy(raw,buf.data()+off+k*28,28);
                for(float v:raw)if(!std::isfinite(v))return false;
                const Q q{raw[0],raw[1],raw[2],raw[3]};
                const V3 d{raw[4],raw[5],raw[6]};
                if(!(std::abs(norm2(q)-1.f)<.001f))return false;
                if(d.x*d.x+d.y*d.y+d.z*d.z>5.07f)return false;
                track.values[k]=q;
                track.deltas[k]=d;
            }
            off+=keys_bytes;
            track.is_wfc4=true;
            // Auto-detect forehead/temple bangs bones purely from XPA bind geometry (zero per-character hardcoding!)
            // Enables instant real-time "固定刘海" toggle during playback without rebaking.
            track.bang_mask.assign(size_t(bone_count),0);
            const auto xpa_file=xpbd_root()/L"assets"/(L"model_"+std::to_wstring(expected)+L".xpa");
            std::ifstream xf(xpa_file,std::ios::binary);
            if(xf){
                int32_t xh[6]{};
                if(xf.read(reinterpret_cast<char*>(xh),24)&&xh[0]==0x31415058&&xh[1]==expected&&xh[2]==parts[side].count){
                    struct XpaBone { int32_t p,k,branch; float depth; float q[4],t[3],g[4],x[3],scale[3],tip[3]; };
                    static_assert(sizeof(XpaBone)==96);
                    std::vector<XpaBone> xb(static_cast<size_t>(xh[2]));
                    if(xf.read(reinterpret_cast<char*>(xb.data()),std::streamsize(xb.size()*sizeof(XpaBone)))){
                        const int bn=xh[2];
                        if(!matches_fabric_bones(xb,seen))return false;
                        std::vector<float> sp(static_cast<size_t>(bn),0.f);
                        auto vlen=[](const float a[3]){return std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);};
                        for(int j=bn-1;j>=0;--j){
                            sp[static_cast<size_t>(j)]=(std::max)(sp[static_cast<size_t>(j)],vlen(xb[static_cast<size_t>(j)].tip));
                            const int p=xb[static_cast<size_t>(j)].p;
                            if(p>=0&&p<j&&xb[static_cast<size_t>(p)].k==xb[static_cast<size_t>(j)].k){
                                const float dx[3]={xb[static_cast<size_t>(j)].x[0]-xb[static_cast<size_t>(p)].x[0],xb[static_cast<size_t>(j)].x[1]-xb[static_cast<size_t>(p)].x[1],xb[static_cast<size_t>(j)].x[2]-xb[static_cast<size_t>(p)].x[2]};
                                sp[static_cast<size_t>(p)]=(std::max)(sp[static_cast<size_t>(p)],sp[static_cast<size_t>(j)]+vlen(dx));
                            }
                        }
                        for(int j=0;j<bn;++j){
                            const int p=xb[static_cast<size_t>(j)].p;
                            if(p>=0&&p<j&&xb[static_cast<size_t>(p)].k==xb[static_cast<size_t>(j)].k)sp[static_cast<size_t>(j)]=sp[static_cast<size_t>(p)];
                        }
                        for(size_t bi=0;bi<track.bones.size();++bi){
                            const int bj=track.bones[bi];
                            if(bj<0||bj>=bn||xb[static_cast<size_t>(bj)].k!=4||sp[static_cast<size_t>(bj)]>=16.f)continue;
                            int r=bj;
                            while(xb[static_cast<size_t>(r)].p>=0&&xb[static_cast<size_t>(r)].p<r&&xb[static_cast<size_t>(xb[static_cast<size_t>(r)].p)].k==4)r=xb[static_cast<size_t>(r)].p;
                            if(xb[static_cast<size_t>(r)].x[1]>-3.5f)track.bang_mask[bi]=1;
                        }
                    }
                }
            }
        }
        if(off+8!=buf.size())return false;
        prior_fabric=false;
        layered_fabric=true;
        fitted_sides=static_cast<unsigned char>((1u<<sides())-1u);
        for(int side=0;side<sides();++side)fabric[side]=std::move(tracks[side]);
        return true;
    }
    in.seekg(0,std::ios::beg);
    const bool old=previous.parent_path().filename()==L".fabric23";
    std::string key=fabric_path.filename().string();
    std::string header(key.size()+4,0);
    unsigned char fitted{};
    if(!in.read(header.data(),header.size())||header!=(old?"WFC2":"WFC3")+key||
       !in.read(reinterpret_cast<char*>(&fitted),1)||fitted>=(1u<<sides()))return false;
    SkirtBake tracks[2];
    for(int side=0;side<sides();++side){
        auto& track=tracks[side];
        track.bones=fabric_bones(side,!old);
        if(track.bones.empty())return false;
        track.values.resize(track.bones.size()*frames);
        if(!in.read(reinterpret_cast<char*>(track.values.data()),track.values.size()*sizeof(Q)))return false;
        for(auto q:track.values)if(!(std::abs(norm2(q)-1.f)<.001f))return false;
    }
    uint64_t hash{};
    if(!in.read(reinterpret_cast<char*>(&hash),sizeof(hash))||in.peek()!=EOF||hash!=checksum(tracks,sides(),fitted))return false;
    prior_fabric=!previous.empty();
    layered_fabric=prior_fabric&&!old;
    fitted_sides=fitted;
    for(int side=0;side<sides();++side)fabric[side]=std::move(tracks[side]);
    return true;
}
