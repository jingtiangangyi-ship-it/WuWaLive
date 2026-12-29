#pragma once
#include "WuWaLiveSharedState.hpp"
#include "WuWaLiveStudioState.hpp"
#include "WuWaLiveXpbdRebake.hpp"
#include <Windows.h>
#include <future>
#include <chrono>

namespace wuwa_live_mmd {
namespace dance=wuwa_live_dance;
namespace fs=std::filesystem;
enum class Task { Refresh, Pick, Import, Album };
enum class Phase { Idle, Library, Dialog, Inspect, Extract, Audio, Motion, Fabric, Loading, NativeSetup };
enum class Cloth { Realtime, Ready, Cached, Prior, Fitted, FittedA, FittedB, Legacy, Embedded, Xpbd };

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
    if(clip.fabric[0].is_wfc4)return Cloth::Xpbd;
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
struct GroupRequest {
    Task task{Task::Album};
    fs::path folder;
    std::string selection;
    int model[2]{-1,-1},slot[2]{-1,-1},session[2]{};
    int displayNumber[2]{1,2};
    bool ownStage{};
    bool recast{};
    bool reuseFirstFolder{};
    int nativeMask{};
    int nativeExplicitMask{};
    int dancers()const{return model[1]<0?1:2;}
};
struct Request {
    uint64_t studioTicket{};
    Task task{Task::Refresh};
    fs::path folder;
    std::string selection;
    int model[2]{-1,-1},slot[2]{-1,-1},session[2]{};
    int lens{1};
    bool play{},recast{};
    int nativeMask{};
    int groupCount{0}; // 0 = legacy single-group fields; 1..6 = project actor/duet tasks
    std::array<GroupRequest,dance::max_cast> groups{};
    std::shared_ptr<const wuwa_live_timeline::TimelineEdit> timelineEdit;
    bool current(const wuwa_live_duo::ActorStage& stage) const {
        if(groupCount>0){
            for(int g=0;g<groupCount&&g<dance::max_cast;++g){
                const auto& gr=groups[g];
                for(int s=0;s<gr.dancers();++s){
                    if(gr.slot[s]<0||gr.slot[s]>=wuwa_live_duo::ActorStage::max_actors)return false;
                    const auto& actor=stage.actors[gr.slot[s]];
                    if(actor.session!=gr.session[s]||actor.model!=gr.model[s]||!actor.visible)return false;
                }
            }
            return !stage.hand;
        }
        for(int s=0;s<(model[1]<0?1:2);++s){
            if(slot[s]<0||slot[s]>=wuwa_live_duo::ActorStage::max_actors)return false;
            const auto& actor=stage.actors[slot[s]];
            if(actor.session!=session[s]||actor.model!=model[s]||!actor.visible)return false;
        }
        return !stage.hand;
    }
};
struct Result {
    uint64_t studioTicket{};
    std::weak_ptr<const dance::Ensemble> studioCast;
    Task task{};
    std::string error,picked;
    std::vector<dance::Entry> library;
    Files files;
    fs::path folder;
    std::array<fs::path,dance::max_cast> groupFolders{};
    int groupCount{0};
    std::shared_ptr<const dance::Clip> clip;
    std::shared_ptr<const dance::Ensemble> ensemble;
    Cloth cloth{};
    bool started{},prepared{};
    uint64_t nativeTicket{};
    int model[2]{-1,-1};
};
inline bool start_process(const fs::path& program,std::wstring args,const fs::path& working,
                          PROCESS_INFORMATION& process,HANDLE* outJob=nullptr){
    std::wstring command=L"\""+program.wstring()+L"\" "+args;
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    HANDLE job=nullptr;
    if(outJob){
        job=CreateJobObjectW(nullptr,nullptr);
        if(job){
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
            jeli.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job,JobObjectExtendedLimitInformation,&jeli,sizeof(jeli));
        }
    }
    const DWORD flags=CREATE_NO_WINDOW|(job?CREATE_SUSPENDED:0u);
    if(!CreateProcessW(program.c_str(),command.data(),nullptr,nullptr,FALSE,
        flags,nullptr,working.c_str(),&startup,&process)){
        if(job)CloseHandle(job);
        return false;
    }
    if(job){
        if(!AssignProcessToJobObject(job,process.hProcess)){CloseHandle(job);job=nullptr;}
        ResumeThread(process.hThread);
    }
    CloseHandle(process.hThread);
    if(outJob)*outJob=job;
    return true;
}

inline void prune_old_native_jobs(const fs::path& nativeRoot,uint64_t keepTicket=0){
    std::error_code ec;
    const auto jobsDir=nativeRoot/L"jobs";
    if(!fs::is_directory(jobsDir,ec))return;
    const auto keepName=keepTicket?std::to_wstring(keepTicket):std::wstring{};
    for(const auto& entry:fs::directory_iterator(jobsDir,ec)){
        if(ec)break;
        if(!entry.is_directory(ec))continue;
        if(!keepName.empty()&&entry.path().filename().wstring()==keepName)continue;
        std::error_code rec;
        fs::remove_all(entry.path(),rec);
    }
}

struct CacheStats {
    uint64_t junkBytes{};
    uint64_t recomputeBytes{};
    uint32_t junkFiles{};
    uint32_t recomputeFiles{};
    uint32_t skippedLocked{};
};

inline bool is_obsolete_fabric_dir(const std::wstring& name){
    return name==L".fabric23"||name==L".fabric25"||name==L".fabric28"||
           name==L".fabric31"||name==L".fabric40r12"||name==L".fabric40r13";
}

inline void measure_tree(const fs::path& root,uint64_t& bytes,uint32_t& files){
    std::error_code ec;
    if(!fs::exists(root,ec))return;
    if(fs::is_regular_file(root,ec)){
        const auto sz=fs::file_size(root,ec);
        if(!ec){bytes+=sz;++files;}
        return;
    }
    if(!fs::is_directory(root,ec))return;
    for(fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,ec),end;
        !ec&&it!=end;it.increment(ec)){
        std::error_code fec;
        if(it->is_regular_file(fec)){
            const auto sz=it->file_size(fec);
            if(!fec){bytes+=sz;++files;}
        }
    }
}

inline CacheStats scan_cache_stats(){
    CacheStats st{};
    const auto home=dance::directory.parent_path()/L"WuWaLiveMMD";
    measure_tree(home/L"Native39"/L"jobs",st.junkBytes,st.junkFiles);
    measure_tree(home/L"jobs",st.junkBytes,st.junkFiles);
    std::error_code ec;
    if(!fs::is_directory(dance::directory,ec))return st;
    for(fs::directory_iterator it(dance::directory,fs::directory_options::skip_permission_denied,ec),end;
        !ec&&it!=end;it.increment(ec)){
        std::error_code dec;
        if(!it->is_directory(dec))continue;
        const auto album=it->path();
        if(album.filename().wstring()==L"edits")continue;
        for(fs::directory_iterator sub(album,fs::directory_options::skip_permission_denied,dec),send;
            !dec&&sub!=send;sub.increment(dec)){
            std::error_code sec;
            const auto sp=sub->path();
            const auto name=sp.filename().wstring();
            if(sub->is_directory(sec)&&is_obsolete_fabric_dir(name)){
                measure_tree(sp,st.junkBytes,st.junkFiles);
            }else if(sub->is_directory(sec)&&(name==L".fabric40xpbd6"||name==L".native_body_cache")){
                for(fs::directory_iterator fIt(sp,fs::directory_options::skip_permission_denied,sec),fEnd;
                    !sec&&fIt!=fEnd;fIt.increment(sec)){
                    std::error_code fec;
                    if(!fIt->is_regular_file(fec))continue;
                    const auto sz=fIt->file_size(fec);
                    if(fec)continue;
                    if(fIt->path().extension()==L".tmp"){st.junkBytes+=sz;++st.junkFiles;}
                    else{st.recomputeBytes+=sz;++st.recomputeFiles;}
                }
            }
        }
        // Only count .wls/.wld/.wlc as safely recomputable if original source VMD exists inside an MMD-* album!
        std::error_code srcEc;
        const auto folderName=album.filename().wstring();
        if(folderName.rfind(L"MMD-",0)==0&&fs::is_regular_file(album/L"source"/L"lead.vmd",srcEc)){
            for(fs::directory_iterator sub(album,fs::directory_options::skip_permission_denied,srcEc),send;
                !srcEc&&sub!=send;sub.increment(srcEc)){
                std::error_code fec;
                if(!sub->is_regular_file(fec))continue;
                const auto ext=sub->path().extension().wstring();
                if(ext==L".wls"||ext==L".wld"||ext==L".wlc"){
                    const auto sz=sub->file_size(fec);
                    if(!fec){st.recomputeBytes+=sz;++st.recomputeFiles;}
                }
            }
        }
    }
    return st;
}

inline uint64_t remove_path_counting(const fs::path& p,uint32_t& skippedLocked){
    uint64_t beforeBytes=0;uint32_t beforeFiles=0;
    measure_tree(p,beforeBytes,beforeFiles);
    std::error_code ec;
    fs::remove_all(p,ec);
    if(ec)++skippedLocked;
    uint64_t afterBytes=0;uint32_t afterFiles=0;
    measure_tree(p,afterBytes,afterFiles);
    return beforeBytes>afterBytes?(beforeBytes-afterBytes):0ull;
}

inline uint64_t clean_junk_cache(uint32_t& skippedLocked){
    skippedLocked=0;
    uint64_t freed=0;
    const auto home=dance::directory.parent_path()/L"WuWaLiveMMD";
    for(const auto& jroot:{home/L"Native39"/L"jobs",home/L"jobs"}){
        std::error_code ec;
        if(!fs::is_directory(jroot,ec))continue;
        for(fs::directory_iterator it(jroot,fs::directory_options::skip_permission_denied,ec),end;
            !ec&&it!=end;it.increment(ec)){
            freed+=remove_path_counting(it->path(),skippedLocked);
        }
    }
    std::error_code ec;
    if(fs::is_directory(dance::directory,ec)){
        for(fs::directory_iterator it(dance::directory,fs::directory_options::skip_permission_denied,ec),end;
            !ec&&it!=end;it.increment(ec)){
            std::error_code dec;
            if(!it->is_directory(dec))continue;
            const auto album=it->path();
            if(album.filename().wstring()==L"edits")continue;
            for(fs::directory_iterator sub(album,fs::directory_options::skip_permission_denied,dec),send;
                !dec&&sub!=send;sub.increment(dec)){
                std::error_code sec;
                const auto sp=sub->path();
                const auto name=sp.filename().wstring();
                if(sub->is_directory(sec)&&is_obsolete_fabric_dir(name)){
                    freed+=remove_path_counting(sp,skippedLocked);
                }else if(sub->is_directory(sec)&&(name==L".fabric40xpbd6"||name==L".native_body_cache")){
                    for(fs::directory_iterator fIt(sp,fs::directory_options::skip_permission_denied,sec),fEnd;
                        !sec&&fIt!=fEnd;fIt.increment(sec)){
                        std::error_code fec;
                        if(fIt->is_regular_file(fec)&&fIt->path().extension()==L".tmp"){
                            freed+=remove_path_counting(fIt->path(),skippedLocked);
                        }
                    }
                }
            }
        }
    }
    return freed;
}

inline uint64_t clean_recompute_cache(uint32_t& skippedLocked){
    uint64_t freed=clean_junk_cache(skippedLocked);
    std::error_code ec;
    if(!fs::is_directory(dance::directory,ec))return freed;
    for(fs::directory_iterator it(dance::directory,fs::directory_options::skip_permission_denied,ec),end;
        !ec&&it!=end;it.increment(ec)){
        std::error_code dec;
        if(!it->is_directory(dec))continue;
        const auto album=it->path();
        if(album.filename().wstring()==L"edits")continue;
        // Always safe to clear current XPBD cloth cache & compiled Native39 body cache (re-bakes automatically).
        for(const auto* cdir:{L".fabric40xpbd6",L".native_body_cache"}){
            const auto dirPath=album/cdir;
            if(fs::is_directory(dirPath,dec))freed+=remove_path_counting(dirPath,skippedLocked);
        }
        // Only remove .wls/.wld/.wlc/.retarget-v3 in imported MMD-* albums with source/lead.vmd!
        // Preserves built-in YOU & ME (.part), source/*.vmd, music.pcm, album.txt, and projects-v1.txt.
        const auto folderName=album.filename().wstring();
        if(folderName.rfind(L"MMD-",0)==0&&fs::is_regular_file(album/L"source"/L"lead.vmd",dec)){
            const auto tagDir=album/L".retarget-v3";
            if(fs::is_directory(tagDir,dec))freed+=remove_path_counting(tagDir,skippedLocked);
            for(fs::directory_iterator sub(album,fs::directory_options::skip_permission_denied,dec),send;
                !dec&&sub!=send;sub.increment(dec)){
                std::error_code fec;
                if(!sub->is_regular_file(fec))continue;
                const auto ext=sub->path().extension().wstring();
                if(ext==L".wls"||ext==L".wld"||ext==L".wlc"){
                    freed+=remove_path_counting(sub->path(),skippedLocked);
                }
            }
        }
    }
    return freed;
}

inline fs::path resolve_native_dotnet(const fs::path& root){
    std::error_code ec;
    const auto bundled=root/L"dotnet"/L"dotnet.exe";
    if(fs::is_regular_file(bundled,ec))return bundled;
    const auto system=fs::path(L"C:/Program Files/dotnet/dotnet.exe");
    if(fs::is_regular_file(system,ec))return system;
    return {};
}
enum class NativeHostRegion { None, CnBili, Global };

inline NativeHostRegion detect_native_host_region(){
    // Inside Client-Win64-Shipping.exe, verify CN/Bili 4.0 or Global 4.0 function witnesses before enabling Native39
    // so unrecognized builds (e.g. a shifted Steam/future build) fall back cleanly to XPBD without startup delay.
    wchar_t hostPath[MAX_PATH]{};
    const DWORD len=GetModuleFileNameW(nullptr,hostPath,MAX_PATH);
    if(!len||len>=MAX_PATH)return NativeHostRegion::CnBili;
    const auto exe=fs::path(hostPath).filename().wstring();
    if(_wcsicmp(exe.c_str(),L"Client-Win64-Shipping.exe")!=0)return NativeHostRegion::CnBili;
    static constexpr uint8_t kLocalToComp[16]{
        0x48,0x89,0x5c,0x24,0x18,0x48,0x89,0x74,0x24,0x20,0x55,0x57,0x41,0x56,0x48,0x8d};
    static constexpr uint8_t kAllocSerial[16]{
        0x40,0x57,0x48,0x83,0xec,0x30,0x4c,0x8b,0xc9,0x3b,0x51,0x24,0x7d,0x2b,0x8b,0xc2};
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!base)return NativeHostRegion::None;
    auto check=[&](uint64_t rva,const uint8_t* expected)->bool{
        uint8_t buf[16]{};SIZE_T got=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<LPCVOID>(base+rva),buf,16,&got)&&
               got==16&&std::memcmp(buf,expected,16)==0;
    };
    if(check(0x53faf90ull,kLocalToComp)&&check(0x3946210ull,kAllocSerial))return NativeHostRegion::CnBili;
    if(check(0x53e9740ull,kLocalToComp)&&check(0x3930720ull,kAllocSerial))return NativeHostRegion::Global;
    return NativeHostRegion::None;
}
inline bool native_package_ready(){
    std::error_code ec;
    const auto region=detect_native_host_region();
    if(region==NativeHostRegion::None)return false;
    const auto root=dance::directory.parent_path()/L"WuWaLiveMMD"/L"Native39";
    if(resolve_native_dotnet(root).empty())return false;
    for(const auto* sharedItem:{L"rigs.json",
            L"runtime/scene_playback/scene_playback_installer.exe",
            L"runtime/game_integration/observer_installer.exe",
            L"data/characters/owned_character_catalog.json"}){
        if(!fs::is_regular_file(root/sharedItem,ec))return false;
    }
    const auto regionRoot=region==NativeHostRegion::Global?(root/L"global"):root;
    for(const auto* item:{L"StudioSession.dll",L"StudioSession.runtimeconfig.json",
            L"runtime/scene_playback/scene_playback_observer.dll",
            L"runtime/scene_playback/WwPoser.ScenePlayback.ManagedBridge.dll",
            L"runtime/game_integration/native_graph_discovery.dll",
            L"runtime/game_integration/native_identity_bootstrap.dll"}){
        if(!fs::is_regular_file(regionRoot/item,ec))return false;
    }
    if(region==NativeHostRegion::Global&&
       !fs::is_regular_file(regionRoot/L"data/runtime_contracts/native_functions_3_8.json",ec))return false;
    return true;
}

inline int resolve_physics(int choice,int model,bool nativeReady){
    return nativeReady?dance::resolvePhysics(choice,model):dance::Local;
}

// The panel only submits immutable requests. Disk reads, conversion and cache
// validation never run on the frame callback, pose callback or audio loop.
class Service {
    std::mutex guard,previewGuard;
    std::shared_ptr<const dance::Clip> preview;
    std::future<Result> future;
    Request request;
    std::shared_ptr<const Result> latest;
    std::atomic<bool> closing{},cancelNative{},cancelBake{};
    std::atomic<uint64_t> jobSeq_{0};
    struct NativeMemberSpec {
        int castIdx{};
        int groupIdx{};
        int side{};
        int model{};
        int view{-1};
        bool explicitNative{};
        fs::path album;
        fs::path clipFile;
    };
    bool launch_native_cast(const fs::path& root,const std::vector<NativeMemberSpec>& cast,Result& result){
        namespace session=wuwa_live_session;
        auto& c=session::coordinator;
        auto& error=result.error;
        if(cast.empty()||cast.size()>size_t(dance::max_cast)){error="native-start";return false;}
        const auto dotnet=resolve_native_dotnet(root);
        if(dotnet.empty()){error="native-package";return false;}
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
        while(c.state()==session::Phase::Draining&&!closing&&!cancelNative&&!cancelBake&&GetTickCount64()<deadline)Sleep(50);
        if(closing||cancelNative||cancelBake){error="cancel";return false;}
        const auto id=(uint64_t(std::chrono::system_clock::now().time_since_epoch().count())+((++jobSeq_)<<1))|1ull;
        prune_old_native_jobs(root,id);
        const auto job=root/L"jobs"/std::to_wstring(id);
        if(!fs::create_directories(job)||!c.reserve(id)){error="native-busy";return false;}
        const auto castFile=job/L"cast.tsv";
        {
            std::ofstream out(castFile,std::ios::binary|std::ios::trunc);
            for(const auto& m:cast){
                out<<m.model<<'\t'<<utf8(m.album)<<'\t'<<utf8(m.clipFile)<<'\t'<<m.side<<'\t'<<m.view<<'\n';
            }
            out.close();
            if(!out){c.withdraw(id);error="file";return false;}
        }
        auto quote=[](const fs::path& path){return L"\""+path.wstring()+L"\"";};
        const auto sessionDll=detect_native_host_region()==NativeHostRegion::Global
            ?(root/L"global"/L"StudioSession.dll"):(root/L"StudioSession.dll");
        const auto args=quote(sessionDll)+L" play-cast "+quote(root)+L" "+quote(job)+
            L" "+quote(castFile)+L" "+std::to_wstring(id);
        PROCESS_INFORMATION process{};
        if(!start_process(dotnet,args,root,process)){
            c.withdraw(id);error="native-start";return false;
        }
        deadline=GetTickCount64()+45000ull+25000ull*cast.size();
        while(!closing&&!cancelNative&&!cancelBake&&GetTickCount64()<deadline&&
              WaitForSingleObject(process.hProcess,40)==WAIT_TIMEOUT){
            if(c.armed(id)){
                CloseHandle(process.hProcess);result.nativeTicket=id;return true;
            }
        }
        std::ofstream(job/L"cancel.flag").put('1');
        if(cancelNative||cancelBake||closing){
            if(WaitForSingleObject(process.hProcess,350)==WAIT_TIMEOUT)TerminateProcess(process.hProcess,ERROR_CANCELLED);
        }
        CloseHandle(process.hProcess);c.withdraw(id);
        error=cancelNative||cancelBake||closing?"cancel":"native-start";return false;
    }
    std::atomic<Phase> phase_{Phase::Idle};
    std::atomic<int> progress_{-1},groupIndex_{0},groupTotal_{0};
    std::atomic<uint64_t> submitted{};
    static std::string line(const fs::path& path){
        std::ifstream in(path);
        std::string value;
        std::getline(in,value);
        return value;
    }
    DWORD run(const fs::path& program,const std::wstring& arguments,const fs::path& job,bool updatePhase=true){
        PROCESS_INFORMATION child{};
        HANDLE jobObj=nullptr;
        const auto home=dance::directory.parent_path()/L"WuWaLiveMMD";
        if(!start_process(program,arguments,home,child,&jobObj))return ERROR_FILE_NOT_FOUND;
        DWORD code=ERROR_CANCELLED;
        bool aborted=false;
        while(!closing.load()){
            if(cancelBake.load()){
                aborted=true;
                if(jobObj){CloseHandle(jobObj);jobObj=nullptr;}
                TerminateProcess(child.hProcess,ERROR_CANCELLED);
                WaitForSingleObject(child.hProcess,1500);
                code=ERROR_CANCELLED;
                break;
            }
            auto status=WaitForSingleObject(child.hProcess,50);
            if(status!=WAIT_TIMEOUT){
                if(status==WAIT_OBJECT_0)GetExitCodeProcess(child.hProcess,&code);
                break;
            }
            if(!updatePhase)continue;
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
        if(!aborted&&closing.load()){
            if(jobObj){CloseHandle(jobObj);jobObj=nullptr;}
            TerminateProcess(child.hProcess,ERROR_CANCELLED);
            WaitForSingleObject(child.hProcess,1000);
        }
        if(jobObj)CloseHandle(jobObj);
        CloseHandle(child.hProcess);
        return code;
    }
    bool helper(const std::string& body,Result& result,bool updatePhase=true){
        const auto home=dance::directory.parent_path()/L"WuWaLiveMMD";
        const auto python=home/L"runtime"/L"python.exe";
        if(!fs::is_regular_file(python)||!fs::is_regular_file(home/L"mmd.py")){
            result.error="tool";return false;
        }
        if(cancelBake.load()||closing.load()){result.error="cancel";return false;}
        const auto id=std::to_wstring(uint64_t(std::chrono::system_clock::now().time_since_epoch().count())+((++jobSeq_)*1000ull));
        const auto job=home/L"jobs"/id;
        if(!fs::create_directories(job)){result.error="file";return false;}
        std::ofstream input(job/L"request.txt",std::ios::binary);
        input<<body;
        input.close();
        if(!input){result.error="file";return false;}
        const DWORD exit=run(python,L"-I -B -S -X utf8 mmd.py "+id,job,updatePhase);
        if(exit!=0){
            if(cancelBake.load()||closing.load()||exit==ERROR_CANCELLED){
                result.error="cancel";
                cleanup(job);
                return false;
            }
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
        fs::remove_all(job,ec);
    }
    struct PreparedGroup {
        std::shared_ptr<dance::Clip> clip;
        fs::path folder;
        fs::path clipFile;
        int view{-1};
        int model[2]{-1,-1};
    };
    bool bake_group_fabric(PreparedGroup& pg,bool allowPlay,bool allowPreview,Result& result,bool& previewClaimed){
        auto& clip=pg.clip;
        if(!clip)return false;
        const bool mixed=clip->nativeCount()==1&&clip->sides()==2;
        bool allHaveFabric=clip->xpbd_fabric;
        if(!allHaveFabric){
            allHaveFabric=true;
            for(int s=0;s<clip->sides();++s)
                if(clip->fabric_bones(s,true).empty()){allHaveFabric=false;break;}
        }
        if(clip->nativeCount()<clip->sides()&&allHaveFabric&&!clip->fabric_path.empty()&&
           (clip->prior_fabric||clip->fabric[0].bones.empty())){
            // A preceding group may have finished baking after this clip loaded.
            if(clip->xpbd_fabric&&clip->reuse_fabric()){
                result.cloth=cloth_mode(*clip);
                return true;
            }
            const bool useXpbd=clip->xpbd_fabric;
            const auto xroot=dance::xpbd_root();
            const auto exe=useXpbd?(xroot/L"xpbd_solver.exe"):(dance::directory.parent_path()/L"WuWaLiveMMD"/L"worker.exe");
            const auto args=useXpbd
                ?(L"--native \""+pg.clipFile.wstring()+L"\" "+std::to_wstring(pg.model[0])+L" "+std::to_wstring(pg.model[1])+L" "+
                  std::to_wstring(pg.view)+L" \""+(xroot/L"assets").wstring()+L"\" \""+clip->fabric_path.wstring()+L"\"")
                :(L"\""+pg.clipFile.wstring()+L"\" "+std::to_wstring(pg.model[0])+L" "+std::to_wstring(pg.model[1])+L" "+std::to_wstring(pg.view));
            const auto id=std::to_wstring(uint64_t(std::chrono::system_clock::now().time_since_epoch().count())+((++jobSeq_)*1000ull));
            const auto job=(dance::directory.parent_path()/L"WuWaLiveMMD")/L"jobs"/id;
            std::error_code ec;
            if(fs::is_regular_file(exe,ec)&&fs::create_directories(job,ec)){
                const auto progressFile=(job/L"progress.txt").wstring();
                const auto command=args+L" --progress \""+progressFile+L"\"";
                if(allowPlay&&allowPreview&&!mixed){
                    std::scoped_lock lock(previewGuard);
                    preview=clip;
                }
                phase_=Phase::Fabric;
                const DWORD rc=run(exe,command,job);
                const bool baked=(rc==0);
                cleanup(job);
                if(!baked){
                    // Remove any partial .tmp files left behind on abort/crash.
                    const auto fdir=clip->fabric_path.parent_path();
                    if(fs::is_directory(fdir,ec)){
                        for(const auto& de:fs::directory_iterator(fdir,ec)){
                            if(!ec&&de.is_regular_file(ec)&&de.path().extension()==L".tmp"){
                                std::error_code rec;fs::remove(de.path(),rec);
                            }
                        }
                    }
                }
                if(allowPlay&&allowPreview&&!mixed){
                    std::scoped_lock lock(previewGuard);
                    // A preview owns its live clip until stop. Never edit that clip
                    // on the worker or restart a completed preview from poll().
                    if(!preview){
                        result.cloth=baked?Cloth::Ready:cloth_mode(*clip);
                        result.prepared=true;
                        previewClaimed=true;
                        return true;
                    }
                    preview.reset();
                }
                if(cancelBake.load()||closing.load()||rc==ERROR_CANCELLED){result.error="cancel";return false;}
                if(!baked||!clip->read_fabric()){result.error="fabric";return false;}
            }
        }
        result.cloth=cloth_mode(*clip);
        return true;
    }
    bool prepare_group_motion(const GroupRequest& gr,bool allowPlay,Result& result,PreparedGroup& pg,bool updatePhase=true){
        result.folder=gr.folder;
        const int a=gr.model[0],b=gr.model[1];
        result.model[0]=a;result.model[1]=b;
        pg.model[0]=a;pg.model[1]=b;
        const auto ids="\n"+std::to_string(a)+"\n"+std::to_string(b);
        const auto targetFile=b<0?(std::to_wstring(a)+L".wls"):(std::to_wstring(a)+L"-"+std::to_wstring(b)+L".wld");
        std::error_code recEc;
        const bool hasRetargetOk=!gr.folder.empty()&&fs::is_regular_file(gr.folder/L".retarget-v3"/(targetFile+L".ok"),recEc);
        const bool hasTargetFile=!gr.folder.empty()&&fs::is_regular_file(gr.folder/targetFile,recEc);
        const bool needRetargetUpgrade=(gr.task!=Task::Import)
            &&!gr.folder.empty()
            &&fs::is_regular_file(gr.folder/L"source"/L"lead.vmd",recEc)
            &&fs::is_regular_file(gr.folder/L"album.txt",recEc)
            &&!hasRetargetOk;
        // Skip spawning Python when a requested recast already has an up-to-date target clip on disk!
        bool needRecast=gr.recast;
        if(needRecast&&hasTargetFile&&hasRetargetOk){
            // Verify album.txt is already 13 lines (no face upgrade needed).
            std::ifstream af(gr.folder/L"album.txt");
            int lines=0;std::string ln;
            while(std::getline(af,ln))++lines;
            if(lines>=13||!fs::is_regular_file(gr.folder/L"source"/L"lead.vmd",recEc))needRecast=false;
        }
        if(gr.task==Task::Import){
            if(!helper(gr.selection.starts_with("mix\n")?gr.selection:"import\n"+gr.selection,result,updatePhase))return false;
        }else if(needRecast||needRetargetUpgrade){
            if(!helper("recast\n"+utf8(gr.folder)+ids,result,updatePhase))return false;
        }
        if(closing||cancelBake){result.error="cancel";return false;}
        if(updatePhase)phase_=Phase::Loading;
        result.library=dance::read_library();
        const auto item=std::find_if(result.library.begin(),result.library.end(),
            [&](const auto& e){return e.folder==result.folder;});
        if(item==result.library.end()){result.error="album";return false;}
        fs::path file;
        const auto pair=item->resolve(a,b,file);
        if(!fs::is_regular_file(file)){result.error="missing";return false;}
        auto clip=std::make_shared<dance::Clip>();
        if(!clip->load(file,a,b,pair.view)){result.error="validation";return false;}
        if(allowPlay){clip->prepare_floor();clip->prepare_gaze();clip->scan_performance();}
        clip->nativeMask=allowPlay?gr.nativeMask:0;
        pg.clip=std::move(clip);
        pg.folder=result.folder;
        pg.clipFile=std::move(file);
        pg.view=pair.view;
        return true;
    }
    Result prepare(const Request& req){
        Result result;
        result.task=req.task;
        result.folder=req.folder;
        if(req.task==Task::Pick){
            struct PickerScope {
                explicit PickerScope(bool external){wuwa_live_state::mmd_picker_open=external;}
                ~PickerScope(){wuwa_live_state::mmd_picker_open=false;}
            } pickerScope(req.selection.empty()||(req.selection.starts_with("track\n")&&req.selection.size()==7));
            helper(req.selection.empty()?"pick":req.selection,result);
            return result;
        }
        if(req.task==Task::Refresh){
            result.library=dance::read_library();
            return result;
        }
        int total=req.groupCount;
        std::array<GroupRequest,dance::max_cast> work{};
        if(total<=0){
            total=1;
            auto& gr=work[0];
            gr.task=req.task;gr.folder=req.folder;gr.selection=req.selection;
            gr.model[0]=req.model[0];gr.model[1]=req.model[1];
            gr.slot[0]=req.slot[0];gr.slot[1]=req.slot[1];
            gr.session[0]=req.session[0];gr.session[1]=req.session[1];
            gr.recast=req.recast;gr.nativeMask=req.nativeMask;
        }else{
            total=(std::min)(total,dance::max_cast);
            for(int g=0;g<total;++g)work[g]=req.groups[g];
        }
        groupTotal_=total;
        std::array<PreparedGroup,dance::max_cast> prepared{};
        std::vector<NativeMemberSpec> nativeCast;
        int memberCursor=0;
        // Stage 1: Prepare group 0 first (establishes shared album folder if reuseFirstFolder is set).
        groupIndex_=0;progress_=-1;
        if(!prepare_group_motion(work[0],req.play,result,prepared[0],true))return result;
        result.groupFolders[0]=prepared[0].folder;

        // Stage 2: For 2..6 actor projects, run Python retargeting for remaining groups in parallel (up to 3 workers)
        // so multi-actor motion conversion scales cleanly across CPU cores!
        if(total>1){
            for(int g=1;g<total;++g){
                if(work[g].reuseFirstFolder&&!result.groupFolders[0].empty()){
                    work[g].task=Task::Album;
                    work[g].folder=result.groupFolders[0];
                    work[g].recast=true;
                }
            }
            phase_=Phase::Motion;
            std::array<Result,dance::max_cast> subRes{};
            std::array<bool,dance::max_cast> subOk{};
            const int maxPar=(std::min)(3,total-1);
            for(int batch=1;batch<total;batch+=maxPar){
                const int batchEnd=(std::min)(total,batch+maxPar);
                groupIndex_=batch;
                std::vector<std::future<void>> futs;
                futs.reserve(size_t(batchEnd-batch));
                for(int g=batch;g<batchEnd;++g){
                    futs.push_back(std::async(std::launch::async,[&,g](){
                        subRes[g].task=work[g].task;
                        subOk[g]=prepare_group_motion(work[g],req.play,subRes[g],prepared[g],false);
                    }));
                }
                for(auto& f:futs)f.wait();
                for(int g=batch;g<batchEnd;++g){
                    if(!subOk[g]){
                        result.error=subRes[g].error.empty()?"motion":subRes[g].error;
                        return result;
                    }
                    result.groupFolders[g]=prepared[g].folder;
                }
                if(closing||cancelBake){result.error="cancel";return result;}
            }
            result.library=dance::read_library();
        }

        // Stage 3: Bake XPBD cloth sequentially so xpbd_solver.exe saturates all CPU cores cleanly.
        for(int g=0;g<total;++g){
            if(closing||cancelBake){result.error="cancel";return result;}
            groupIndex_=g;progress_=-1;
            const auto& gr=work[g];
            bool previewClaimed=false;
            if(!bake_group_fabric(prepared[g],req.play,total==1,result,previewClaimed))return result;
            if(previewClaimed){
                result.groupCount=1;
                result.folder=result.groupFolders[0];
                return result;
            }
            const int d=gr.dancers();
            for(int s=0;s<d&&memberCursor<dance::max_cast;++s,++memberCursor){
                if(req.play&&(gr.nativeMask&(1<<s))){
                    nativeCast.push_back({memberCursor,g,s,gr.model[s],prepared[g].view,
                        (gr.nativeExplicitMask&(1<<s))!=0,prepared[g].folder,prepared[g].clipFile});
                }
            }
        }
        int activeNativeMask=0;
        if(req.play&&!nativeCast.empty()){
            const auto nativeRoot=dance::directory.parent_path()/L"WuWaLiveMMD"/L"Native39";
            phase_=Phase::NativeSetup;
            progress_=-1;
            if(launch_native_cast(nativeRoot,nativeCast,result)){
                for(const auto& nm:nativeCast)activeNativeMask|=(1<<nm.castIdx);
            }else{
                const bool anyExplicit=std::any_of(nativeCast.begin(),nativeCast.end(),
                    [](const NativeMemberSpec& m){return m.explicitNative;});
                if(anyExplicit||result.error=="cancel"||result.error=="native-busy")return result;
                // All native choices were Automatic: seamlessly fall back to offline XPBD instead of failing playback!
                result.error.clear();
                activeNativeMask=0;
                for(int g=0;g<total;++g){
                    if(!prepared[g].clip||!prepared[g].clip->nativeMask)continue;
                    prepared[g].clip->nativeMask=0;
                    groupIndex_=g;progress_=-1;
                    bool dummyPreview=false;
                    if(!bake_group_fabric(prepared[g],req.play,false,result,dummyPreview))return result;
                }
            }
        }
        auto ens=std::make_shared<dance::Ensemble>();
        ens->nativeMask=activeNativeMask;
        for(int g=0;g<total;++g){
            const auto& gr=work[g];
            const auto& gClip=prepared[g].clip;
            if(!gClip)continue;
            const int leadIdx=ens->count;
            for(int s=0;s<gr.dancers()&&ens->count<dance::max_cast;++s){
                ens->members[ens->count++]={gClip,s,g,leadIdx,gr.slot[s],gr.model[s],gr.displayNumber[s],gr.ownStage};
            }
            ens->duration=(std::max)(ens->duration,gClip->duration());
            if(!ens->primaryClip)ens->primaryClip=gClip;
        }
        result.groupCount=total;
        result.folder=result.groupFolders[0];
        result.prepared=true;
        if(req.play&&ens->count>0&&ens->primaryClip){
            result.clip=ens->primaryClip;
            result.ensemble=std::move(ens);
        }
        return result;
    }
    bool start_ensemble(const std::shared_ptr<const dance::Ensemble>& ens){
        auto& desk=wuwa_live_duo::desk;
        const auto state=wuwa_live_state::bus.read_status();
        if(!state.in_world||!state.host_ready||state.faulted||!wuwa_live_settings::store.get().enabled)return false;
        std::scoped_lock lock(desk.mutex);
        if(desk.enabled||!request.current(desk.stage))return false;
        dance::player.publish_timeline_edit(request.timelineEdit);
        return desk.stage.play_mmd_ensemble(ens,request.lens,request.studioTicket!=0);
    }
    bool start(const std::shared_ptr<const dance::Clip>& clip){
        auto& desk=wuwa_live_duo::desk;
        const auto state=wuwa_live_state::bus.read_status();
        if(!state.in_world||!state.host_ready||state.faulted||!wuwa_live_settings::store.get().enabled)return false;
        std::scoped_lock lock(desk.mutex);
        if(desk.enabled||!request.current(desk.stage))return false;
        dance::player.publish_timeline_edit(request.timelineEdit);
        if(request.groupCount==1){
            const auto& gr=request.groups[0];
            auto ens=std::make_shared<dance::Ensemble>();
            ens->count=gr.dancers();
            ens->nativeMask=clip->nativeMask;
            ens->duration=clip->duration();
            ens->primaryClip=clip;
            for(int s=0;s<gr.dancers();++s)
                ens->members[s]={clip,s,0,0,gr.slot[s],gr.model[s],gr.displayNumber[s],gr.ownStage};
            return desk.stage.play_mmd_ensemble(std::move(ens),request.lens);
        }
        const int a=request.slot[0],b=request.model[1]<0?a:request.slot[1];
        return desk.stage.play_mmd(a,b,request.lens,clip);
    }
public:
    Phase phase()const{return phase_.load();}
    bool busy()const{return phase()!=Phase::Idle;}
    int progress()const{return progress_.load();}
    int group_index()const{return groupIndex_.load();}
    int group_total()const{return groupTotal_.load();}
    unsigned elapsed()const{return unsigned((GetTickCount64()-submitted.load())/1000);}
    std::shared_ptr<const Result> latest_result(){
        std::scoped_lock lock(guard);
        return latest;
    }
    bool submit(Request req){
        std::scoped_lock lock(guard);
        if(closing||future.valid())return false;
        cancelNative=false;cancelBake=false;request=std::move(req);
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
        if(!preview||request.studioTicket||!request.play||closing||!start(preview))return false;
        preview.reset();
        request.play=false;
        return true;
    }
    void cancel_start(){
        std::scoped_lock lock(guard);
        cancelNative=true;request.play=false;
    }
    void abort_baking(){
        std::scoped_lock lock(guard);
        cancelNative=true;cancelBake=true;request.play=false;
    }
    void poll(){
        rebake_poll_hook();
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
        result->studioTicket=request.studioTicket;
        if(request.studioTicket)result->studioCast=result->ensemble;
        if(request.play&&(result->ensemble||result->clip)&&!closing){
            const bool armed=!result->nativeTicket||wuwa_live_session::coordinator.armed(result->nativeTicket);
            result->started=armed&&(result->ensemble?start_ensemble(result->ensemble):start(result->clip));
            if(!result->started)result->error="changed";
        }
        if(result->nativeTicket&&!result->started)wuwa_live_session::coordinator.withdraw(result->nativeTicket);
        preview.reset(); // Future has joined, including on conversion failure.
        result->clip.reset();
        result->ensemble.reset();
        latest=std::move(result);
        groupIndex_=0;groupTotal_=0;
        phase_=Phase::Idle;
    }
    void shutdown(){
        closing=true;wuwa_live_session::coordinator.end();
        rebake_shutdown_hook();
        std::scoped_lock lock(guard);
        if(future.valid()){
            future.wait();
            future={};
        }
        preview.reset();
        phase_=Phase::Idle;
    }
    void enable(){closing=false;rebake_enable_hook();}
    static void rebake_poll_hook();
    static void rebake_shutdown_hook();
    static void rebake_enable_hook();
};
inline Service service;

// Stage 3B: Dedicated asynchronous XPBD rebake task coordinator (Job Object, progress,
// cancellation, project-generation & poseHash mismatch guards, and on-disk cache remount).
struct RebakeRequest {
    std::shared_ptr<const dance::Ensemble> ensemble;
    uint64_t generation{};
    std::shared_ptr<const wuwa_live_timeline::TimelineEdit> edit;
    std::array<bool, dance::max_cast> mirrors{};
    wuwa_live_native_bones::DuoPose::CastWorlds worlds{};
    bool hasWorlds{};
};

struct RebakeSnapshot {
    bool running{};
    int progress{-1};
    int groupDone{};
    int groupTotal{};
    uint64_t ticket{};
    uint64_t lastCompletedTicket{};
    std::string lastError;
    bool lastApplied{};
    bool lastStale{};
};

class RebakeService {
    std::mutex guard;
    std::future<void> future;
    std::atomic<bool> running_{false}, cancel_{false}, closing_{false};
    std::atomic<int> progress_{-1}, groupDone_{0}, groupTotal_{0};
    std::atomic<uint64_t> seq_{0}, activeTicket_{0};
    std::atomic<uint64_t> jobSeq_{0};

    // Cached WXR1 solver capability probe (invalidated automatically if xpbd_solver.exe size/mtime changes).
    std::mutex probeGuard;
    bool probeValid_{false};
    bool probeSupported_{false};
    uint64_t probeSize_{0};
    fs::file_time_type probeMtime_{};

    struct PendingCommit {
        bool ready{};
        uint64_t ticket{};
        RebakeRequest req;
        std::array<wuwa_live_rebake::GroupPoseHash, dance::max_cast> keys{};
        int keyCount{};
        std::shared_ptr<dance::RebakeCache> built;
        std::string error;
    };
    PendingCommit pending_{};
    uint64_t lastCompletedTicket_{0};
    std::string lastError_;
    bool lastApplied_{false}, lastStale_{false};

    DWORD run_solver(const fs::path& exe, const std::wstring& args, const fs::path& jobDir, int groupIdx, int groupCount) {
        PROCESS_INFORMATION child{};
        HANDLE jobObj = nullptr;
        const auto home = dance::directory.parent_path() / L"WuWaLiveMMD";
        if (!start_process(exe, args, home, child, &jobObj)) return ERROR_FILE_NOT_FOUND;
        DWORD code = ERROR_CANCELLED;
        while (!closing_.load(std::memory_order_acquire)) {
            if (cancel_.load(std::memory_order_acquire)) {
                if (jobObj) { CloseHandle(jobObj); jobObj = nullptr; }
                TerminateProcess(child.hProcess, ERROR_CANCELLED);
                WaitForSingleObject(child.hProcess, 1500);
                code = ERROR_CANCELLED;
                break;
            }
            const DWORD st = WaitForSingleObject(child.hProcess, 50);
            if (st != WAIT_TIMEOUT) {
                if (st == WAIT_OBJECT_0) GetExitCodeProcess(child.hProcess, &code);
                break;
            }
            int pct = -1;
            if (std::ifstream pf(jobDir / L"progress.txt"); pf >> pct) {
                pct = std::clamp(pct, 0, 100);
                const int overall = (groupIdx * 100 + pct) / (std::max)(1, groupCount);
                progress_.store(std::clamp(overall, 0, 99), std::memory_order_relaxed);
            }
        }
        if (closing_.load(std::memory_order_acquire)) {
            if (jobObj) { CloseHandle(jobObj); jobObj = nullptr; }
            TerminateProcess(child.hProcess, ERROR_CANCELLED);
            WaitForSingleObject(child.hProcess, 1000);
        }
        if (jobObj) CloseHandle(jobObj);
        CloseHandle(child.hProcess);
        return code;
    }

    static void cleanup_dir(const fs::path& dir) noexcept {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static void cleanup_stray_tmp(const fs::path& fabricDir) noexcept {
        std::error_code ec;
        if (!fs::is_directory(fabricDir, ec)) return;
        for (const auto& de : fs::directory_iterator(fabricDir, ec)) {
            if (!ec && de.is_regular_file(ec) && de.path().extension() == L".tmp") {
                std::error_code rec;
                fs::remove(de.path(), rec);
            }
        }
    }

    void worker(uint64_t ticket, RebakeRequest req) {
        PendingCommit out{};
        out.ready = true;
        out.ticket = ticket;
        out.req = req;
        auto built = std::make_shared<dance::RebakeCache>();
        built->generation = req.generation;

        const auto& ens = *req.ensemble;
        const auto xroot = dance::xpbd_root();
        const auto exe = xroot / L"xpbd_solver.exe";
        const auto xpaDir = xroot / L"assets";
        std::error_code ec;
        if (!fs::is_regular_file(exe, ec)) {
            out.error = "no_solver";
        } else if (!solver_supports_wxr1()) {
            out.error = "old_solver";
        } else {
            // Collect unique group indices in Ensemble
            int groups[dance::max_cast]{};
            int gCount = 0;
            for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
                const int g = ens.members[size_t(k)].groupIndex;
                bool seen = false;
                for (int i = 0; i < gCount; ++i) if (groups[i] == g) { seen = true; break; }
                if (!seen) groups[gCount++] = g;
            }
            // Precompute keys and count groups actually requiring rebake/mount
            struct PlanItem {
                wuwa_live_rebake::GroupPoseHash key;
                fs::path targetWfc;
                bool needsBake{};
            };
            std::vector<PlanItem> plan;
            int bakeTotal = 0;
            for (int i = 0; i < gCount; ++i) {
                const auto k = wuwa_live_rebake::compute_group_pose_hash(
                    ens, groups[i], req.edit.get(), req.mirrors.data(), req.hasWorlds ? &req.worlds : nullptr);
                if (!k.supported || !k.hasBodyDelta) continue;
                const auto& clip = *ens.members[size_t(k.slots[0])].clip;
                const fs::path wfc = wuwa_live_rebake::rebake_cache_path(clip.fabric_path, k.hash);
                std::array<dance::SkirtBake, 2> existingTracks{};
                const bool hitDisk = !wfc.empty() && fs::is_regular_file(wfc, ec) &&
                                     wuwa_live_rebake::load_rebake_wfc4_file(wfc, clip, existingTracks);
                if (hitDisk) {
                    for (int s = 0; s < k.sideCount; ++s) {
                        const int slot = k.slots[s];
                        built->valid[size_t(slot)] = true;
                        built->poseHash[size_t(slot)] = k.hash;
                        built->mirrored[size_t(slot)] = req.mirrors[size_t(slot)];
                        built->track[size_t(slot)] = std::move(existingTracks[size_t(s)]);
                    }
                    if (out.keyCount < dance::max_cast) out.keys[size_t(out.keyCount++)] = k;
                } else {
                    plan.push_back({k, wfc, true});
                    ++bakeTotal;
                }
            }
            groupTotal_.store(bakeTotal, std::memory_order_relaxed);
            groupDone_.store(0, std::memory_order_relaxed);
            progress_.store(bakeTotal > 0 ? 1 : 100, std::memory_order_relaxed);

            const auto home = dance::directory.parent_path() / L"WuWaLiveMMD";
            for (int bi = 0; bi < int(plan.size()); ++bi) {
                if (cancel_.load(std::memory_order_acquire) || closing_.load(std::memory_order_acquire)) {
                    out.error = "cancel";
                    break;
                }
                const auto& item = plan[size_t(bi)];
                const auto& k = item.key;
                const auto& clip = *ens.members[size_t(k.slots[0])].clip;
                const auto jid = L"rebake-" + std::to_wstring(
                    uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) + ((++jobSeq_) * 1000ull));
                const auto jobDir = home / L"jobs" / jid;
                if (!fs::create_directories(jobDir, ec)) {
                    out.error = "job_dir";
                    break;
                }
                const auto wxrPath = jobDir / L"rebake.wxr";
                const auto progressFile = jobDir / L"progress.txt";
                std::string exportErr;
                const bool exported = wuwa_live_rebake::export_group_wxr1(
                    ens, k.groupIndex, req.edit.get(), req.mirrors.data(),
                    req.hasWorlds ? &req.worlds : nullptr, xpaDir, wxrPath, exportErr, &cancel_);
                if (!exported) {
                    cleanup_dir(jobDir);
                    out.error = (cancel_.load() || closing_.load() || exportErr == "cancel") ? "cancel" : exportErr;
                    break;
                }
                const int lead = k.models[0];
                const int reply = k.sideCount == 2 ? k.models[1] : -1;
                const std::wstring args = L"--native \"" + wxrPath.wstring() + L"\" " +
                    std::to_wstring(lead) + L" " + std::to_wstring(reply) + L" -1 \"" +
                    xpaDir.wstring() + L"\" \"" + item.targetWfc.wstring() + L"\" --progress \"" +
                    progressFile.wstring() + L"\"";
                const DWORD rc = run_solver(exe, args, jobDir, bi, bakeTotal);
                cleanup_dir(jobDir);
                if (rc != 0 || cancel_.load(std::memory_order_acquire) || closing_.load(std::memory_order_acquire)) {
                    cleanup_stray_tmp(item.targetWfc.parent_path());
                    out.error = (cancel_.load() || closing_.load() || rc == ERROR_CANCELLED) ? "cancel" : "solver_failed";
                    break;
                }
                std::array<dance::SkirtBake, 2> tracks{};
                if (!wuwa_live_rebake::load_rebake_wfc4_file(item.targetWfc, clip, tracks)) {
                    out.error = "wfc4_verify_failed";
                    break;
                }
                for (int s = 0; s < k.sideCount; ++s) {
                    const int slot = k.slots[s];
                    built->valid[size_t(slot)] = true;
                    built->poseHash[size_t(slot)] = k.hash;
                    built->mirrored[size_t(slot)] = req.mirrors[size_t(slot)];
                    built->track[size_t(slot)] = std::move(tracks[size_t(s)]);
                }
                if (out.keyCount < dance::max_cast) out.keys[size_t(out.keyCount++)] = k;
                groupDone_.store(bi + 1, std::memory_order_relaxed);
                progress_.store(std::clamp(((bi + 1) * 100) / (std::max)(1, bakeTotal), 1, 99), std::memory_order_relaxed);
            }
        }
        if (out.error.empty()) out.built = std::move(built);
        {
            std::scoped_lock lock(guard);
            pending_ = std::move(out);
        }
        running_.store(false, std::memory_order_release);
    }

public:
    bool running() const noexcept { return running_.load(std::memory_order_acquire); }

    RebakeSnapshot snapshot() {
        std::scoped_lock lock(guard);
        return {
            running_.load(std::memory_order_acquire),
            progress_.load(std::memory_order_relaxed),
            groupDone_.load(std::memory_order_relaxed),
            groupTotal_.load(std::memory_order_relaxed),
            activeTicket_.load(std::memory_order_relaxed),
            lastCompletedTicket_,
            lastError_,
            lastApplied_,
            lastStale_
        };
    }

    // One-time cached probe verifying installed xpbd_solver.exe understands WXR1 task inputs.
    bool solver_supports_wxr1() {
        const auto exe = dance::xpbd_root() / L"xpbd_solver.exe";
        std::error_code ec;
        if (!fs::is_regular_file(exe, ec)) return false;
        const uint64_t sz = fs::file_size(exe, ec);
        const auto mt = fs::last_write_time(exe, ec);
        if (ec) return false;
        {
            std::scoped_lock lock(probeGuard);
            if (probeValid_ && probeSize_ == sz && probeMtime_ == mt) return probeSupported_;
        }
        bool supported = false;
        const auto probeDir = fs::temp_directory_path(ec) /
            (L"wuwa_wxr1_probe_" + std::to_wstring(GetCurrentProcessId()));
        if (!ec && fs::create_directories(probeDir, ec)) {
            const auto probeFile = probeDir / L"probe.wxr";
            wuwa_live_wxr1::Wxr1Data w{};
            w.frames = 2; w.sides = 1;
            w.models[0] = 6;
            w.counts[0] = wuwa_live_pose::detail_rigs[6].count;
            w.basis[0][3] = 1.f;
            w.roots[0].assign(size_t(w.frames) * 3u, 0.f);
            w.quats[0].assign(size_t(w.frames) * size_t(w.counts[0]) * 4u, 0.f);
            for (size_t i = 0; i < w.quats[0].size(); i += 4u) w.quats[0][i + 3u] = 1.f;
            std::string werr;
            if (wuwa_live_wxr1::write_wxr1(probeFile, w, werr)) {
                PROCESS_INFORMATION child{};
                HANDLE jobObj = nullptr;
                const std::wstring args = L"--check-clip \"" + probeFile.wstring() + L"\" 6 -1 -1";
                if (start_process(exe, args, probeDir, child, &jobObj)) {
                    const DWORD ws = WaitForSingleObject(child.hProcess, 3000);
                    DWORD code = 99;
                    if (ws == WAIT_OBJECT_0 && GetExitCodeProcess(child.hProcess, &code)) supported = (code == 0);
                    else TerminateProcess(child.hProcess, 1);
                    if (jobObj) CloseHandle(jobObj);
                    CloseHandle(child.hProcess);
                }
            }
            cleanup_dir(probeDir);
        }
        {
            std::scoped_lock lock(probeGuard);
            probeValid_ = true;
            probeSupported_ = supported;
            probeSize_ = sz;
            probeMtime_ = mt;
        }
        return supported;
    }

    // Fast synchronous remount of any already-baked on-disk edit_*.wfc matching current poseHash.
    // Preserves non-edited groups on their base clip cache (never mutates Clip).
    bool mount_matching_disk_caches(const dance::Ensemble& ens, uint64_t generation,
                                    const wuwa_live_timeline::TimelineEdit* edit,
                                    const bool mirrors[dance::max_cast],
                                    const wuwa_live_native_bones::DuoPose::CastWorlds* worlds = nullptr) {
        auto snap = std::make_shared<dance::RebakeCache>();
        snap->generation = generation;
        bool anyMounted = false;
        int seenGroups[dance::max_cast]{};
        int seenN = 0;
        std::error_code ec;
        for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
            const int g = ens.members[size_t(k)].groupIndex;
            bool seen = false;
            for (int i = 0; i < seenN; ++i) if (seenGroups[i] == g) { seen = true; break; }
            if (seen) continue;
            seenGroups[seenN++] = g;
            const auto gh = wuwa_live_rebake::compute_group_pose_hash(ens, g, edit, mirrors, worlds);
            if (!gh.supported || !gh.hasBodyDelta) continue;
            const auto& clip = *ens.members[size_t(gh.slots[0])].clip;
            const fs::path wfc = wuwa_live_rebake::rebake_cache_path(clip.fabric_path, gh.hash);
            if (wfc.empty() || !fs::is_regular_file(wfc, ec)) continue;
            std::array<dance::SkirtBake, 2> tracks{};
            if (!wuwa_live_rebake::load_rebake_wfc4_file(wfc, clip, tracks)) continue;
            for (int s = 0; s < gh.sideCount; ++s) {
                const int slot = gh.slots[s];
                snap->valid[size_t(slot)] = true;
                snap->poseHash[size_t(slot)] = gh.hash;
                snap->mirrored[size_t(slot)] = mirrors ? mirrors[slot] : false;
                snap->track[size_t(slot)] = std::move(tracks[size_t(s)]);
            }
            anyMounted = true;
        }
        dance::player.publish_rebake_cache(anyMounted ? snap : nullptr);
        return anyMounted;
    }

    uint64_t start(RebakeRequest req) {
        if (!req.ensemble || closing_.load(std::memory_order_acquire)) return 0;
        std::scoped_lock lock(guard);
        if (future.valid()) {
            cancel_.store(true, std::memory_order_release);
            if (future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return 0;
            future.get();
        }
        cancel_.store(false, std::memory_order_release);
        pending_ = {};
        lastError_.clear();
        lastApplied_ = false;
        lastStale_ = false;
        progress_.store(0, std::memory_order_relaxed);
        groupDone_.store(0, std::memory_order_relaxed);
        groupTotal_.store(0, std::memory_order_relaxed);
        const uint64_t ticket = ++seq_;
        activeTicket_.store(ticket, std::memory_order_relaxed);
        running_.store(true, std::memory_order_release);
        try {
            future = std::async(std::launch::async, [this, ticket, work = std::move(req)]() mutable {
                worker(ticket, std::move(work));
            });
        } catch (const std::system_error&) {
            running_.store(false, std::memory_order_release);
            return 0;
        }
        return ticket;
    }

    void cancel() noexcept {
        cancel_.store(true, std::memory_order_release);
    }

    // Safely validate and atomically hot-swap completed rebake cache ONLY when generation,
    // ensemble identity, mirrors, and live poseHash STILL match (zero stale overwrite!).
    void poll() {
        std::unique_lock lock(guard, std::try_to_lock);
        if (!lock || !future.valid() || future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return;
        try { future.get(); } catch (...) {}
        PendingCommit c = std::move(pending_);
        pending_ = {};
        if (!c.ready) return;
        lastCompletedTicket_ = c.ticket;
        lastError_ = c.error;
        lastApplied_ = false;
        lastStale_ = false;
        if (!c.error.empty() || !c.built || cancel_.load(std::memory_order_acquire) || closing_.load(std::memory_order_acquire))
            return;

        // Verify live playback session still matches the rebake job's ensemble & generation!
        const auto liveEns = dance::player.ensemble.load();
        const uint64_t liveGen = dance::player.generation.load();
        if (!liveEns || liveEns != c.req.ensemble || liveGen != c.req.generation) {
            lastStale_ = true;
            return;
        }
        const auto liveEdit = dance::player.timelineEdit.load(std::memory_order_acquire);
        bool liveMirrors[dance::max_cast]{};
        for (int k = 0; k < liveEns->count && k < dance::max_cast; ++k)
            liveMirrors[k] = dance::player.mirror[size_t(k)].load();
        wuwa_live_native_bones::DuoPose::CastWorlds liveWorlds{};
        const bool hasLiveW = wuwa_live_native_bones::duo_pose.ensembleWorlds.read(liveWorlds) &&
                              liveWorlds.generation == liveGen;

        // Start from existing mounted RebakeCache (if same generation) so unrelated groups aren't lost
        auto prev = dance::player.rebakeCache.load(std::memory_order_acquire);
        auto next = std::make_shared<dance::RebakeCache>();
        if (prev && prev->generation == liveGen) *next = *prev;
        next->generation = liveGen;

        bool anyFresh = false;
        bool anyStale = false;
        for (int i = 0; i < c.keyCount; ++i) {
            const auto& bk = c.keys[size_t(i)];
            const auto cur = wuwa_live_rebake::compute_group_pose_hash(
                *liveEns, bk.groupIndex, liveEdit.get(), liveMirrors, hasLiveW ? &liveWorlds : (c.req.hasWorlds ? &c.req.worlds : nullptr));
            if (cur.hasBodyDelta && cur.hash == bk.hash) {
                for (int s = 0; s < bk.sideCount; ++s) {
                    const int slot = bk.slots[s];
                    next->valid[size_t(slot)] = true;
                    next->poseHash[size_t(slot)] = bk.hash;
                    next->mirrored[size_t(slot)] = liveMirrors[slot];
                    next->track[size_t(slot)] = std::move(c.built->track[size_t(slot)]);
                }
                anyFresh = true;
            } else {
                anyStale = true;
            }
        }
        lastStale_ = anyStale;
        if (anyFresh) {
            dance::player.publish_rebake_cache(std::move(next));
            lastApplied_ = true;
        }
    }

    void shutdown() {
        closing_.store(true, std::memory_order_release);
        cancel_.store(true, std::memory_order_release);
        std::scoped_lock lock(guard);
        if (future.valid()) {
            future.wait();
            future = {};
        }
        running_.store(false, std::memory_order_release);
    }

    void enable() noexcept {
        closing_.store(false, std::memory_order_release);
        cancel_.store(false, std::memory_order_release);
    }
};

inline RebakeService rebakeService;
inline void Service::rebake_poll_hook() { rebakeService.poll(); }
inline void Service::rebake_shutdown_hook() { rebakeService.shutdown(); }
inline void Service::rebake_enable_hook() { rebakeService.enable(); }
} // namespace wuwa_live_mmd
