#include "model.hpp"
#include <future>
#include "drape/Guide.hpp"
#include "drape/Solver.hpp"
#include "drape/WindowSearch.hpp"
#include "drape/Project.hpp"
#include "layers/Response.hpp"

namespace dance=wuwa_live_dance;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
using StageFrame=n::choreography::Frame;
using Tracks=std::array<dance::SkirtBake,2>;

struct Progress {
    fs::path file;
    int previous=-1,baseEnd=90;
    void base(int percent){report(percent*baseEnd/100);}
    void report(int percent){
        if(file.empty()||percent==previous)return;
        previous=percent;
        std::ofstream(file,std::ios::binary)<<percent;
    }
};

#include "physics/Contact.hpp"

struct Bake {
    dance::Clip& clip;
    const std::map<int,Model>& models;
    Progress& progress;
    StageFrame stage{};
    Tracks output;
    int sides;
    unsigned char fitted{};
    Bake(dance::Clip& source,const std::map<int,Model>& m,Progress& p)
        :clip(source),models(m),progress(p),sides(source.sides()){
        stage.generation=1;
        for(int side=0;side<sides;++side){
            const auto& actor=model(side);
            if(!clip.parts[side].matches(actor.rig))throw std::runtime_error("Bind pose mismatch");
            stage.world[side]={0,0,0,inverse(clip.parts[side].basis),{1,1,1}};
            output[side].bones=clip.fabric_bones(side,false);
            output[side].values.resize(output[side].bones.size()*clip.frames);
        }
    }
    const Model& model(int side)const{return models.at(side?clip.reply:clip.lead);}
    // Run the same 60 Hz hair, garment and accessory solver as the player.
    void sample(){
        // Both solvers read the original clip for their partner pose. Only
        // their own state and output track advance, strictly in frame order.
        auto run=[&](int side,bool report){
            auto solver=std::make_unique<dance::LiveFabric>();
            auto frame=stage;
            const auto& actor=model(side);
            auto& track=output[side];
            for(int f=0;f<clip.frames;++f){
                frame.time=f/60.f;
                auto local=actor.base;
                if(!clip.apply(frame,side,local.data(),actor.rig.count))throw std::runtime_error("Motion sample failed");
                solver->apply(clip,frame,side,local.data(),true);
                for(size_t k=0;k<track.bones.size();++k){
                    auto q=local[track.bones[k]].rotation;
                    if(!(std::abs(norm2(q)-1.f)<.001f))throw std::runtime_error("Invalid garment rotation");
                    track.values[f*track.bones.size()+k]=q;
                }
                if(report&&!(f%32))progress.base(99*f/clip.frames);
            }
        };
        const unsigned mask=(1u<<sides)-1;
        if(mask==3){
            auto peer=std::async(std::launch::async,run,1,false);
            run(0,true);
            peer.get();
        }else run(mask==1?0:1,true);
    }
    void compute(){
        // Cache the approved primary solve directly. No fitted skirt replay.
        constexpr int start=26;
        progress.baseEnd=start;
        sample();
        for(int s=0;s<sides;++s)clip.fabric[s]=std::move(output[s]);
        const auto begin=Clock::now();
        progress.report(start);
        layers::addAttachments(clip);
        for(int s=0;s<sides;++s)output[s]=clip.fabric[s];
        if(clip.frames>=64){
            layers::Take take(clip,models,{});
            const int threads=std::clamp(int(std::thread::hardware_concurrency()/2),1,6);
            layers::bake(take,threads,output,[&](int done){
                progress.report(start+(74-start)*done/clip.frames);
            });
        }
        if(clip.frames>=64&&sides==2){
            progress.report(75);
            for(int s=0;s<sides;s++)clip.fabric[s]=std::move(output[s]);
            layers::Take take(clip,models,{});
            fabric_fit::compute(take,clip);
            for(int s=0;s<sides;s++)output[s]=std::move(clip.fabric[s]);
        }
        std::cout<<"layers seconds="
                 <<std::chrono::duration<double>(Clock::now()-begin).count()<<std::endl;
    }
    void compare(const Tracks& cached,unsigned char expected){
        if(expected!=fitted)throw std::runtime_error("Fitted actor mask changed");
        float worst=0;
        for(int side=0;side<sides;++side){
            const auto& ref=cached[side];
            const auto& result=output[side];
            if(ref.bones!=result.bones||ref.values.size()!=result.values.size())throw std::runtime_error("Track layout changed");
            for(size_t i=0;i<ref.values.size();++i){
                auto q=inverse(result.values[i])*ref.values[i];
                worst=std::max(worst,length(V3{q.x,q.y,q.z}));
            }
        }
        std::cout<<"verify max_sin_half="<<worst<<std::endl;
        if(!(worst<.001f))throw std::runtime_error("Replay does not match recomputation");
    }
    bool save(){
        fs::create_directories(clip.fabric_path.parent_path());
        auto temp=clip.fabric_path;
        temp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        std::ofstream out(temp,std::ios::binary);
        out<<"WFC3"<<clip.fabric_path.filename().string();
        out.write(reinterpret_cast<const char*>(&fitted),1);
        for(auto& t:output)if(!t.values.empty())
            out.write(reinterpret_cast<const char*>(t.values.data()),t.values.size()*sizeof(Q));
        const auto hash=dance::Clip::checksum(output.data(),sides,fitted);
        out.write(reinterpret_cast<const char*>(&hash),sizeof(hash));
        out.close();
        if(!out){fs::remove(temp);return false;}
        fs::rename(temp,clip.fabric_path);
        return clip.read_fabric()&&clip.fitted_sides==fitted;
    }
};
int wmain(int argc,wchar_t** argv)try{
    const bool verify=argc==6&&std::wstring(argv[5])==L"--verify";
    const bool validate=argc==6&&std::wstring(argv[5])==L"--check";
    Progress progress;
    if(argc==7&&std::wstring(argv[5])==L"--progress")progress.file=argv[6];
    else if(argc!=5&&!verify&&!validate)return 2;
    const auto start=Clock::now();
    const int a=std::stoi(argv[2]),b=std::stoi(argv[3]);
    dance::Clip clip;
    if(!clip.load(argv[1],a,b,std::stoi(argv[4])))return 3;
    if(validate)return 0;
    const bool hit=!clip.prior_fabric&&!clip.fabric[0].bones.empty();
    std::cout<<"frames="<<clip.frames<<" cached="<<hit<<" mask="<<int(clip.fitted_sides)<<std::endl;
    if(clip.fabric_path.empty()||(hit&&!verify))return 0;
    if(verify&&!hit)return 10;
    std::ifstream input("input.txt");
    std::map<int,Model> models;
    for(Model m;m.load(input);)models.emplace(m.id,m);
    if(models.empty())return 4;
    Bake bake(clip,models,progress);
    for(int s=0;s<clip.sides();++s)if(bake.output[s].bones.empty())return 5;
    Tracks original;
    if(verify)for(int s=0;s<clip.sides();++s){
        original[s]=std::move(clip.fabric[s]);
        clip.fabric[s]={};
    }
    bake.compute();
    if(verify)bake.compare(original,clip.fitted_sides);
    else if(!bake.save())return 9;
    progress.report(100);
    std::cout<<(verify?"verified":"built")<<" WFC3 mask="<<int(bake.fitted)
             <<" total_s="<<std::chrono::duration<double>(Clock::now()-start).count()
             <<" bytes="<<fs::file_size(clip.fabric_path)<<std::endl;
    return 0;
}catch(const std::exception& error){
    std::cerr<<"MMD physics: "<<error.what()<<std::endl;
    return 8;
}
