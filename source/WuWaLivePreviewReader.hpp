#pragma once
#include "WuWaLivePreview.hpp"
#include <Windows.h>
#include <bcrypt.h>
#include <memory>
#include <optional>
#include <cstdio>
#include <vector>
#include "WuWaLiveShapes.hpp"
#pragma warning(push)
#pragma warning(disable: 4244 4505 4456 4457 4706)
#include "PreviewTexture.hpp"
#include "PreviewMounted.hpp"
#include <string>
#pragma warning(pop)

namespace wuwa_live_preview {
void run_raster();
bool model_supports_tongue(int model) noexcept;
inline volatile LONG wake_raster{};
inline void notify_raster(){
    InterlockedExchange(&wake_raster,1);
    WakeByAddressSingle(const_cast<LONG*>(&wake_raster));
}
#pragma comment(lib,"synchronization.lib")
struct Request {
    static constexpr DWORD capacity=24*1024*1024;
    int model;
    std::unique_ptr<unsigned[]> data;
    struct Delta {unsigned index;wuwa_live_pose::V3 offset;};
    std::array<std::vector<Delta>,std::size(wuwa_live_pose::expressions)> shapesByChannel;
    std::atomic<int> status{};
    explicit Request(int id):model(id){}
};
inline std::atomic<std::shared_ptr<Request>> pending;
// Only the F11 thread submits stage requests. The existing loader consumes one
// at a time. Weak queue entries cannot keep a closed project alive.
inline std::array<std::atomic<std::weak_ptr<Request>>,6> stageQueue;
struct StagePool {
    std::array<std::shared_ptr<Request>,6> slots{};
    std::shared_ptr<Request> acquire(int slot,int model){
        for(const auto& item:slots)
            if(item&&item->model==model)return slots[slot]=item;
        auto item=std::make_shared<Request>(model);
        slots[slot]=item;
        stageQueue[slot].store(item);
        return item;
    }
};
using Receive=int(__cdecl*)(void*,const unsigned char*,int);
using ReadFileFn=int(*)(const char*,Receive,void*);
inline bool has_layout(int model){
    if(model<0)return false;
    HMODULE instance{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&pending),&instance))return false;
    return FindResourceW(instance,MAKEINTRESOURCEW(300+model),MAKEINTRESOURCEW(10))!=nullptr;
}
struct Loader {
    using Byte=preview_native::Byte;
    std::shared_ptr<Request> active;
    std::optional<preview_native::ReadPlan> plan;
    preview_native::ReadQueue queue;
    const Byte* layout{};
    ReadFileFn readFile{};
    ULONGLONG started{},slowest{};
    int error{};
    unsigned batch{},sections{};
    int material{},loaded{},missing{};
    bool bulk{};
    preview_native::MountedMip mip;
    static int __cdecl receiveMip(void* context,const Byte* bytes,int length){
        auto& loader=*static_cast<Loader*>(context);
        if(!loader.bulk)return loader.mip.parse(bytes,length)?0:26;
        auto& desc=loader.mip;
        auto m=loader.plan->materials[loader.material];
        if(!bytes||desc.offset>length||desc.size>length-desc.offset)return 27;
        m.flags=desc.flags;m.modes=desc.modes.data();m.size=desc.size;
        auto rgba=loader.active->data.get()+loader.sections+(2+512*512)*loader.material+2;
        const auto source=bytes+desc.offset;
        const bool ok=desc.width==512?preview_native::texture(m,source,rgba)
            :desc.width==256?preview_native::texture<256>(m,source,rgba)
                            :preview_native::texture<128>(m,source,rgba);
        return ok?0:24;
    }
    bool mounted()const{
        return active->model>=74&&active->model<74+int(std::size(preview_native::mountedDiffuse));
    }
    bool readMaterial(void (*log)(const char*)){
        const auto& paths=preview_native::mountedDiffuse[active->model-74];
        while(material<plan->count&&!paths[material])++material;
        if(material==plan->count)return false;
        const std::string path=std::string(paths[material])+(bulk?".ubulk":".uexp");
        const auto start=GetTickCount64();
        int result=readFile(path.c_str(),receiveMip,this);
        slowest=(std::max)(slowest,GetTickCount64()-start);
        if(!result&&!bulk){bulk=true;return true;}
        // Preserve the verified UHD entry if a mounted texture header is unavailable.
        const auto& original=plan->materials[material];
        if(result&&!bulk&&original.file.path){
            batch=2u<<material;
            result=readFile(original.file.path,receive,this);
        }
        if(result){
            char message[152];
            std::snprintf(message,sizeof(message),"PREVIEW_MATERIAL model=%d section=%d bulk=%d exit=%d",
                active->model,material,int(bulk),result);
            log(message);
            ++missing;
        }else ++loaded;
        bulk=false;
        ++material;
        return true;
    }
    static const Byte* resource(int model){
        HMODULE instance{};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&pending),&instance))return nullptr;
        auto r=FindResourceW(instance,MAKEINTRESOURCEW(300+model),MAKEINTRESOURCEW(10));
        return r?static_cast<const Byte*>(LockResource(LoadResource(instance,r))):nullptr;
    }
    static bool matches(const Byte* data,int length,const Byte* digest){
        Byte actual[32];
        return BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,const_cast<Byte*>(data),length,actual,32)==0
            && !std::memcmp(actual,digest,32);
    }
    static int __cdecl receive(void* context,const Byte* bytes,int length){
        return static_cast<Loader*>(context)->consume(bytes,length);
    }
    int consume(const Byte* bytes,int length){
        if(!bytes)return 20;
        if(batch==1){
            if(length!=plan->mesh.length||!matches(bytes,length,plan->mesh.digest))return 21;
            active->data=std::make_unique_for_overwrite<unsigned[]>(Request::capacity/4);
            auto out=active->data.get();
            int result=preview_native::geometry(layout,bytes,length,active->model,reinterpret_cast<Byte*>(out),Request::capacity);
            if(result)return 30+result;
            for(size_t key=0;key<active->shapesByChannel.size();++key){
                const auto& range=shapes[active->model][key];
                auto& entries=active->shapesByChannel[key];
                entries.reserve(range.count);
                for(int i=0;i<range.count;++i){
                    const auto* record=bytes+range.offset+28*i;
                    const auto vertex=preview_native::read<unsigned>(record+24);
                    if(vertex>=out[3])return 25;
                    entries.push_back({vertex,preview_native::read<wuwa_live_pose::V3>(record)});
                }
            }
            sections=out[0]/4;
            out[0]+=plan->count*(8+512*512*4);
            if(out[0]>Request::capacity)return 22;
            for(int i=0;i<plan->count;i++){
                auto part=out+sections+(2+512*512)*i;
                part[0]=plan->materials[i].first;
                part[1]=plan->materials[i].count;
                if(mounted()||!plan->materials[i].file.path){
                    // Soft distinct porcelain/clay RGBA tones (AABBGGRR) for meshes without bundled BC7 textures.
                    static constexpr unsigned clay_palette[]{
                        0xFFE6EBF2u,0xFFD0D7E2u,0xFFEADCD5u,0xFFC8D2DFu,
                        0xFFDADCE4u,0xFFC2C9D6u,0xFFEDE2DAu,0xFFCFD6E0u,
                        0xFFDCE0E8u,0xFFC5CCD8u
                    };
                    std::fill_n(part+2,512*512,clay_palette[i%10]);
                }
            }
            return 0;
        }
        for(int i=0;i<plan->count;++i)if(batch&(2u<<i)){
            auto m=plan->materials[i];
            int width=512;
            if(length!=m.file.length){
                const auto& sd=preview_native::sdTextures[preview_native::sdIndex[active->model][i]];
                if(length!=sd.length)return 23;
                m.file.offset=sd.offset;
                m.file.digest=sd.digest;
                m.size=sd.size;
                m.flags=sd.flags;
                m.modes=reinterpret_cast<const Byte*>(sd.modes);
                width=sd.width;
            }
            const auto source=bytes+m.file.offset;
            if(!matches(source,m.size,m.file.digest))return 23;
            auto rgba=active->data.get()+sections+(2+512*512)*i+2;
            const bool decoded=width==512 ? preview_native::texture(m,source,rgba)
                : width==256 ? preview_native::texture<256>(m,source,rgba)
                             : preview_native::texture<128>(m,source,rgba);
            if(!decoded)return 24;
        }
        return 0;
    }
    void poll(void (*log)(const char*)){
        if(active&&active.use_count()==1){queue.select(nullptr);active.reset();}
        if(!active){
            active=pending.exchange(nullptr);
            if(!active)for(auto& entry:stageQueue){
                active=entry.exchange({}).lock();
                if(active)break;
            }
            if(!active||active.use_count()==1){active.reset();return;}
            started=GetTickCount64();slowest=0;
            layout=resource(active->model);
            error=layout&&readFile?0:17;
            material=loaded=missing=0;bulk=false;
            if(!error){
                queue.select(&plan.emplace(layout));
                if(mounted()){
                    if(plan->count!=8)error=28;
                    queue.remaining=1;
                }
            }
        }
        if(!error){
            auto start=GetTickCount64();
            queue.tick(start,[&](const auto& file,unsigned mask){
                batch=mask;
                error=readFile(file.path,receive,this);
                return error==0;
            });
            slowest=(std::max)(slowest,GetTickCount64()-start);
            if(queue.remaining)return;
            if(!error&&mounted()){
                if(batch==1){batch=0;return;}
                if(readMaterial(log))return;
                char summary[128];
                std::snprintf(summary,sizeof(summary),"PREVIEW_TEXTURES model=%d loaded=%d missing=%d",active->model,loaded,missing);
                log(summary);
            }
        }
        char message[192]{};
        std::snprintf(message,sizeof(message),"PREVIEW_%s model=%d ms=%llu max_file_ms=%llu exit=%d",
            error?"FAILED":"READY",active->model,GetTickCount64()-started,slowest,error);
        log(message);
        active->status.store(error?-1:1);
        first_frame.store(true);
        active.reset();
    }
};
}

