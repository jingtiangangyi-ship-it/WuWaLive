#pragma once
#include "PreviewGeometry.hpp"
#include <array>
#include <span>

namespace preview_native {
// Only generated, embedded layouts enter this parser. Offsets are relative
// to the uncompressed UE file, independent of installation and pak location.
struct File {
    const char* path;
    int length;
    int offset;
    const Byte* digest;
    void parse(Cursor& c){
        path=reinterpret_cast<const char*>(c.p);
        c.p+=std::strlen(path)+1;
        length=c.next();
        offset=c.next();digest=c.p;c.p+=32;
    }
};
struct Material {
    int first,count,flags,size;
    const Byte* modes;
    File file;
};
struct ReadPlan {
    File mesh;
    std::array<Material,10> materials{};
    int count=0;
    explicit ReadPlan(const Byte* layout){
        Cursor c{layout};
        mesh.parse(c);
        c.p+=8*4;
        int bones=c.next();
        c.p+=2*4;
        count=c.next();
        c.p+=4*bones;
        for(int i=0;i<count;++i){
            c.p+=8;
            int entries=c.next();
            c.p+=entries*2;
        }
        c.p+=52*4;
        for(int i=0;i<count;++i){
            auto& m=materials[i];
            m.first=c.next();m.count=c.next();m.flags=c.next();
            if(m.flags==-1)continue;
            int modes=c.next();
            m.modes=modes?c.p:nullptr;
            c.p+=4*modes;
            m.size=c.next();
            m.file.parse(c);
        }
    }
};
// Driven by the existing frame counter. Do not consume a second file when
// several actors update in the same frame or the selection changes.
struct ReadQueue {
    uint64_t lastFrame=~uint64_t(0);
    const ReadPlan* plan{};
    unsigned remaining{};
    void select(const ReadPlan* next){
        plan=next;
        remaining=next?1u:0u;
        if(!next)return;
        for(int i=0;i<next->count;++i)
            if(next->materials[i].file.path)remaining|=2u<<i;
    }
    template<class Read>
    bool tick(uint64_t frame,Read readFile){
        if(!remaining || lastFrame==frame)return true;
        lastFrame=frame;
        int first=0;
        while(!(remaining&(1u<<first)))++first;
        const auto& file=first?plan->materials[first-1].file:plan->mesh;
        unsigned batch=1u<<first;
        if(first)for(int i=first;i<plan->count;++i)
            if((remaining&(2u<<i)) && !std::strcmp(file.path,plan->materials[i].file.path))
                batch|=2u<<i;
        remaining&=~batch;
        if(readFile(file,batch))return true;
        select(nullptr);
        return false;
    }
};
}

