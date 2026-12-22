#pragma once
#include "WuWaLiveStudioState.hpp"
#include <Windows.h>
#include <future>
#include <chrono>

namespace wuwa_live_mmd {
namespace dance=wuwa_live_dance;
namespace fs=std::filesystem;
enum class Task { Refresh, Pick, Import, Album };
enum class Phase { Idle, Library, Dialog, Inspect, Extract, Audio, Motion, Fabric, Loading, NativeSetup };
enum class Cloth { Realtime, Ready, Cached, Prior, Fitted, FittedA, FittedB, Legacy, Embedded };

inline std::string utf8(const fs::path& path){
    auto s=path.u8string();
    return std::string(s.begin(),s.end());
}
inline bool supported_model(int model){
    return model==-1||(model>=0&&size_t(model+1)<std::size(dance::fabric_starts));
}
inline Cloth cloth_mode(const dance::Clip& clip){
    if(clip.cloth_baked)return Cloth::Embedded;
    if(clip.fabric[0].bones.empty())return clip.skirts[0].bones.empty()?Cloth::Realtime:Cloth::Legacy;
    if(clip.prior_fabric)return Cloth::Prior;
    if(!clip.fitted_sides)return Cloth::Cached;
    if(clip.fitted_sides==(1<<clip.sides())-1)return Cloth::Fitted;
    return clip.fitted_sides==1?Cloth::FittedA:Cloth::FittedB;
}
struct Files {
    std::string path,title;
    std::vector<std::string> bodies,cameras,sounds,faces,lips,gazes;
    bool empty()const{return bodies.empty();}
};
struct Request {
    Task task{Task::Refresh};
    fs::path folder;
    std::string selection;
    int model[2]{-1,-1},slot[2]{-1,-1},session[2]{};
    int lens{1};
    bool play{},recast{};
    int nativeMask{};
    bool current(const wuwa_live_duo::ActorStage& stage) const {
        for(int s=0;s<(model[1]<0?1:2);++s){
            const auto& actor=stage.actors[slot[s]];
            if(actor.session!=session[s]||actor.model!=model[s]||!actor.visible)return false;
        }
        return !stage.hand;
    }
};
struct Result {
    Task task{};
    std::string error,picked;
    std::vector<dance::Entry> library;
    Files files;
    fs::path folder;
    std::shared_ptr<dance::Clip> clip;
    Cloth cloth{};
    bool started{},prepared{};
    uint64_t nativeTicket{};
    int model[2]{-1,-1};
};
inline bool start_process(const fs::path& program,std::wstring args,const fs::path& working,
                          PROCESS_INFORMATION& process){
    std::wstring command=L"\""+program.wstring()+L"\" "+args;
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    if(!CreateProcessW(program.c_str(),command.data(),nullptr,nullptr,FALSE,
        CREATE_NO_WINDOW|BELOW_NORMAL_PRIORITY_CLASS,nullptr,working.c_str(),&startup,&process))return false;
    CloseHandle(process.hThread);
    return true;
}

// The panel only submits immutable requests. Disk reads, conversion and cache
// validation never run on the frame callback, pose callback or audio loop.
class Service {
    std::mutex guard,previewGuard;
    std::shared_ptr<const dance::Clip> preview;
    std::future<Result> future;
    Request request;
    std::shared_ptr<const Result> latest;
    std::atomic<bool> closing{},cancelNative{};
    bool launch_scene(const fs::path& root,const fs::path& motion,int mask,Result& result){
        namespace session=wuwa_live_session;
        auto& c=session::coordinator;
        auto& error=result.error;
        const auto dotnet=fs::path(L"C:/Program Files/dotnet/dotnet.exe");
        if(!fs::is_regular_file(dotnet)){error="native-package";return false;}
        for(const auto* item:{L"StudioSession.dll",L"StudioSession.runtimeconfig.json",L"rigs.json",
                L"runtime/scene_playback/scene_playback_observer.dll",
                L"runtime/scene_playback/WwPoser.ScenePlayback.ManagedBridge.dll",
                L"runtime/scene_playback/scene_playback_installer.exe",
                L"runtime/game_integration/observer_installer.exe",
                L"runtime/game_integration/native_graph_discovery.dll",
                L"runtime/game_integration/native_identity_bootstrap.dll",
                L"data/characters/owned_character_catalog.json"}){
            if(!fs::is_regular_file(root/item)){error="native-package";return false;}
        }
        auto deadline=GetTickCount64()+45000;
        while(c.state()==session::Phase::Draining&&!closing&&!cancelNative&&GetTickCount64()<deadline)Sleep(50);
        if(closing||cancelNative){error="cancel";return false;}
        const auto id=uint64_t(std::chrono::system_clock::now().time_since_epoch().count())|1ull;
        const auto job=root/L"jobs"/std::to_wstring(id);
        if(!fs::create_directories(job)||!c.reserve(id)){error="native-busy";return false;}
        auto quote=[](const fs::path& path){return L"\""+path.wstring()+L"\"";};
        const auto args=quote(root/L"StudioSession.dll")+L" play "+quote(root)+L" "+quote(job)+
            L" "+quote(result.folder)+L" "+quote(motion)+L" "+std::to_wstring(result.model[0])+
            L" "+std::to_wstring(result.model[1])+L" "+std::to_wstring(id)+L" "+std::to_wstring(mask);
        PROCESS_INFORMATION process{};
        if(!start_process(dotnet,args,root,process)){
            c.withdraw(id);error="native-start";return false;
        }
        deadline=GetTickCount64()+60000;
        while(!closing&&!cancelNative&&GetTickCount64()<deadline&&
              WaitForSingleObject(process.hProcess,40)==WAIT_TIMEOUT){
            if(c.armed(id)){
                CloseHandle(process.hProcess);result.nativeTicket=id;return true;
            }
        }
        CloseHandle(process.hProcess);c.withdraw(id);
        std::ofstream(job/L"cancel.flag").put('1');
        error=cancelNative||closing?"cancel":"native-start";return false;
    }
    std::atomic<Phase> phase_{Phase::Idle};
    std::atomic<int> progress_{-1};
    std::atomic<uint64_t> submitted{};
    static std::string line(const fs::path& path){
        std::ifstream in(path);
        std::string value;
        std::getline(in,value);
        return value;
    }
    DWORD run(const fs::path& program,const std::wstring& arguments,const fs::path& job){
        PROCESS_INFORMATION child{};
        const auto home=dance::directory.parent_path()/L"WuWaLiveMMD";
        if(!start_process(program,arguments,home,child))return ERROR_FILE_NOT_FOUND;
        DWORD code=ERROR_CANCELLED;
        while(!closing.load()){
            auto status=WaitForSingleObject(child.hProcess,100);
            if(status!=WAIT_TIMEOUT){
                if(status==WAIT_OBJECT_0)GetExitCodeProcess(child.hProcess,&code);
                break;
            }
            if(phase_==Phase::Fabric){
                int value;
                if(std::ifstream progressFile(job/L"progress.txt");progressFile>>value)progress_=value;
                continue;
            }
            const auto step=line(job/L"phase.txt");
            if(step=="scan")phase_=Phase::Inspect;
            if(step=="extract")phase_=Phase::Extract;
            if(step=="music")phase_=Phase::Audio;
            if(step=="motion")phase_=Phase::Motion;
        }
        CloseHandle(child.hProcess);
        return code;
    }
    bool helper(const std::string& body,Result& result){
        const auto home=dance::directory.parent_path()/L"WuWaLiveMMD";
        const auto python=home/L"runtime"/L"python.exe";
        if(!fs::is_regular_file(python)||!fs::is_regular_file(home/L"mmd.py")){
            result.error="tool";return false;
        }
        const auto id=std::to_wstring(std::chrono::system_clock::now().time_since_epoch().count());
        const auto job=home/L"jobs"/id;
        if(!fs::create_directories(job)){result.error="file";return false;}
        std::ofstream input(job/L"request.txt",std::ios::binary);
        input<<body;
        input.close();
        if(!input){result.error="file";return false;}
        const DWORD exit=run(python,L"-I -B -S -X utf8 mmd.py "+id,job);
        if(exit!=0){
            result.error=line(job/L"error.txt");
            if(result.error=="cancel"){
                cleanup(job);
            }else if(result.error.empty())result.error="helper";
            return false;
        }
        std::ifstream output(job/L"result.txt");
        if(result.task==Task::Pick){
            if(body.starts_with("track\n")){
                std::getline(output,result.picked);
                output.close();
                cleanup(job);
                return !result.picked.empty();
            }
            auto& files=result.files;
            std::getline(output,files.path);
            std::getline(output,files.title);
            std::string row;
            while(std::getline(output,row)){
                if(row.size()<3||row[1]!='\t')continue;
                if(row[0]=='B')files.bodies.push_back(row.substr(2));
                if(row[0]=='C')files.cameras.push_back(row.substr(2));
                if(row[0]=='A')files.sounds.push_back(row.substr(2));
                if(row[0]=='F')files.faces.push_back(row.substr(2));
                if(row[0]=='G')files.gazes.push_back(row.substr(2));
                if(row[0]=='L')files.lips.push_back(row.substr(2));
            }
            if(files.empty())result.error="body";
        }else{
            std::string name;
            std::getline(output,name);
            const fs::path album=std::u8string(name.begin(),name.end());
            if(!name.starts_with("MMD-")||album.has_parent_path())result.error="album";
            else result.folder=dance::directory/album;
        }
        output.close();
        if(result.error.empty())cleanup(job);
        return result.error.empty();
    }
    static void cleanup(const fs::path& job){
        std::error_code ec;
        for(const auto* file:{L"request.txt",L"result.txt",L"phase.txt",L"progress.txt",L"import.log",L"error.txt"})
            fs::remove(job/file,ec);
        fs::remove(job,ec);
    }
    Result prepare(const Request& req){
        Result result;
        result.task=req.task;
        result.folder=req.folder;
        if(req.task==Task::Pick){
            helper(req.selection.empty()?"pick":req.selection,result);
            return result;
        }
        if(req.task==Task::Refresh){
            result.library=dance::read_library();
            return result;
        }
        const int a=req.model[0],b=req.model[1];
        result.model[0]=a;result.model[1]=b;
        const auto ids="\n"+std::to_string(a)+"\n"+std::to_string(b);
        if(req.task==Task::Import){
            if(!helper(req.selection.starts_with("mix\n")?req.selection:"import\n"+req.selection,result))return result;
        }else if(req.recast){
            if(!helper("recast\n"+utf8(req.folder)+ids,result))return result;
        }
        if(closing)return result;
        phase_=Phase::Loading;
        result.library=dance::read_library();
        const auto item=std::find_if(result.library.begin(),result.library.end(),
            [&](const auto& e){return e.folder==result.folder;});
        if(item==result.library.end()){result.error="album";return result;}
        fs::path file;
        const auto pair=item->resolve(a,b,file);
        if(!fs::is_regular_file(file)){result.error="missing";return result;}
        auto clip=std::make_shared<dance::Clip>();
        if(!clip->load(file,a,b,pair.view)){result.error="validation";return result;}
        if(req.play){clip->prepare_floor();clip->prepare_gaze();}
        const auto nativeRoot=dance::directory.parent_path()/L"WuWaLiveMMD"/L"Native39";
        clip->nativeMask=req.play?req.nativeMask:0;
        const bool mixed=clip->nativeCount()==1&&clip->sides()==2;
        if(clip->nativeCount()<clip->sides()&&!clip->fabric_path.empty()&&(clip->prior_fabric||clip->fabric[0].bones.empty())){
            const auto exe=dance::directory.parent_path()/L"WuWaLiveMMD"/L"worker.exe";
            const auto args=L"\""+file.wstring()+L"\" "+std::to_wstring(a)+L" "+
                std::to_wstring(b)+L" "+std::to_wstring(pair.view);
            const auto id=std::to_wstring(std::chrono::system_clock::now().time_since_epoch().count());
            const auto job=exe.parent_path()/L"jobs"/id;
            std::error_code ec;
            if(fs::is_regular_file(exe,ec)&&fs::create_directories(job,ec)){
                const auto progressFile=(job/L"progress.txt").wstring();
                const auto command=args+L" --progress \""+progressFile+L"\"";
                if(req.play&&!mixed){
                    std::scoped_lock lock(previewGuard);
                    preview=clip;
                }
                phase_=Phase::Fabric;
                const bool baked=run(exe,command,job)==0;
                cleanup(job);
                if(req.play&&!mixed){
                    std::scoped_lock lock(previewGuard);
                    // A preview owns its live clip until stop. Never edit that clip
                    // on the worker or restart a completed preview from poll().
                    if(!preview){
                        result.cloth=baked?Cloth::Ready:cloth_mode(*clip);
                        result.prepared=true;
                        return result;
                    }
                    preview.reset();
                }
                if(!baked||!clip->read_fabric()){result.error="fabric";return result;}
            }
        }
        if(clip->nativeMask){
            phase_=Phase::NativeSetup;
            progress_=-1;
            if(!launch_scene(nativeRoot,file,clip->nativeMask,result))return result;
        }
        result.cloth=cloth_mode(*clip);
        result.prepared=true;
        if(req.play)result.clip=std::move(clip);
        return result;
    }
    bool start(const std::shared_ptr<const dance::Clip>& clip){
        auto& desk=wuwa_live_duo::desk;
        const auto state=wuwa_live_state::bus.read_status();
        if(!state.in_world||!state.host_ready||state.faulted||!wuwa_live_settings::store.get().enabled)return false;
        std::scoped_lock lock(desk.mutex);
        if(desk.enabled||!request.current(desk.stage))return false;
        const int a=request.slot[0],b=request.model[1]<0?a:request.slot[1];
        return desk.stage.play_mmd(a,b,request.lens,clip);
    }
public:
    Phase phase()const{return phase_.load();}
    bool busy()const{return phase()!=Phase::Idle;}
    int progress()const{return progress_.load();}
    unsigned elapsed()const{return unsigned((GetTickCount64()-submitted.load())/1000);}
    std::shared_ptr<const Result> latest_result(){
        std::scoped_lock lock(guard);
        return latest;
    }
    bool submit(Request req){
        std::scoped_lock lock(guard);
        if(closing||future.valid())return false;
        cancelNative=false;request=std::move(req);
        submitted=GetTickCount64();
        progress_=-1;
        phase_=request.task==Task::Pick?Phase::Dialog:request.task==Task::Refresh?Phase::Library:Phase::Loading;
        try{
            future=std::async(std::launch::async,[this,work=request]{return prepare(work);});
        }catch(const std::system_error&){
            phase_=Phase::Idle;
            return false;
        }
        return true;
    }
    bool can_preview(const wuwa_live_duo::ActorStage& stage){
        std::scoped_lock lock(guard,previewGuard);
        return preview&&request.play&&request.current(stage);
    }
    bool start_preview(){
        std::scoped_lock lock(guard,previewGuard);
        if(!preview||!request.play||closing||!start(preview))return false;
        preview.reset();
        request.play=false;
        return true;
    }
    void cancel_start(){
        std::scoped_lock lock(guard);
        cancelNative=true;request.play=false;
    }
    void poll(){
        if(!busy())return;
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock||!future.valid()||future.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        auto result=std::make_shared<Result>();
        try{
            *result=future.get();
        }catch(const fs::filesystem_error&){
            result->error="file";
        }catch(const std::bad_alloc&){
            result->error="memory";
        }
        if(request.play&&result->clip&&!closing){
            result->started=(!result->nativeTicket||wuwa_live_session::coordinator.armed(result->nativeTicket))&&start(result->clip);
            if(!result->started)result->error="changed";
        }
        if(result->nativeTicket&&!result->started)wuwa_live_session::coordinator.withdraw(result->nativeTicket);
        preview.reset(); // Future has joined, including on conversion failure.
        result->clip.reset();
        latest=std::move(result);
        phase_=Phase::Idle;
    }
    void shutdown(){
        closing=true;wuwa_live_session::coordinator.end();
        std::scoped_lock lock(guard);
        if(future.valid()){
            future.wait();
            future={};
        }
        preview.reset();
        phase_=Phase::Idle;
    }
    void enable(){closing=false;}
};
inline Service service;
} // namespace wuwa_live_mmd
