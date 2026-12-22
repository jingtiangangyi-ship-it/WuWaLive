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
#pragma warning(pop)

namespace wuwa_live_preview {
void run_raster();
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
using Receive=int(__cdecl*)(void*,const unsigned char*,int);
using ReadFileFn=int(*)(const char*,Receive,void*);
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
                part[1]=plan->materials[i].file.path?plan->materials[i].count:0;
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
            if(!active||active.use_count()==1){active.reset();return;}
            started=GetTickCount64();slowest=0;
            layout=resource(active->model);
            error=layout&&readFile?0:17;
            if(!error)queue.select(&plan.emplace(layout));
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

