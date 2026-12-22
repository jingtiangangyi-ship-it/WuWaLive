inline constexpr std::pair<int,int> extra_layers[]={
#include "WuWaLiveDanceExtras.inl"
};
inline std::vector<int> Clip::fabric_bones(int side,bool includeExtras)const{
    using namespace wuwa_live_sdf;
    using namespace wuwa_live_cloth;
    using namespace wuwa_live_piao;
    const int id=side?reply:lead;
    std::vector<int> bones;
    if(!wuwa_live_sdf::supported(id)||parts[side].count>512)return bones;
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
inline bool Clip::read_fabric(const fs::path& previous){
    const bool old=previous.parent_path().filename()==L".fabric23";
    std::ifstream in(previous.empty()?fabric_path:previous,std::ios::binary);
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
