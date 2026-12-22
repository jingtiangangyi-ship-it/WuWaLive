#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <cstdint>
namespace wuwa_live_session {
enum class Phase { Idle, Armed, Starting, Playing, Draining };
enum Event : unsigned { Arm, Poll, Ready, Stop, Released };
enum Reply : unsigned { Denied, Wait, Run, Cancel };
class Coordinator {
    std::mutex lock;
    std::string lead,reply;
    uint64_t owner{},since{},expected{};
    std::atomic<Phase> phase{Phase::Idle};
    static bool matches(std::string_view path,const std::string& model){
        return model.empty()?path.empty():path.size()>model.size()&&
            path[path.size()-model.size()-1]=='.'&&path.ends_with(model);
    }
public:
    bool reserve(uint64_t id){
        std::scoped_lock guard(lock);
        if(!id||expected||phase!=Phase::Idle)return false;
        expected=id;return true;
    }
    void withdraw(uint64_t id){
        std::scoped_lock guard(lock);
        if(expected==id)expected=0;
        if(owner==id&&phase==Phase::Armed)phase=Phase::Draining;
    }
    bool armed(uint64_t id){
        std::scoped_lock guard(lock);
        return owner==id&&phase==Phase::Armed;
    }
    unsigned host(unsigned event,uint64_t id,const char* a,const char* b,uint64_t now){
        std::scoped_lock guard(lock);
        if(!id)return Denied;
        if(event==Arm){
            // Managed sessions use an odd ticket. Legacy hosts use their aligned module handle.
            if((expected||id%2)&&expected!=id)return Denied;
            if(phase!=Phase::Idle||!a||!*a||!b)return Denied;
            expected=0;lead=a;reply=b;owner=id;phase=Phase::Armed;
            return Wait;
        }
        if(id!=owner)return Denied;
        if(event==Released){owner=0;phase=Phase::Idle;return Wait;}
        if(event==Stop||(phase==Phase::Starting&&now-since>30000))phase=Phase::Draining;
        if(phase==Phase::Draining)return Cancel;
        if(event==Ready&&phase==Phase::Starting)phase=Phase::Playing;
        return phase==Phase::Armed?Wait:Run;
    }
    bool begin(std::string_view a,std::string_view b,uint64_t now){
        std::scoped_lock guard(lock);
        if(phase!=Phase::Armed||!matches(a,lead)||!matches(b,reply))return false;
        since=now;phase=Phase::Starting;return true;
    }
    void end(){
        std::scoped_lock guard(lock);
        if(phase==Phase::Armed||phase==Phase::Starting||phase==Phase::Playing)phase=Phase::Draining;
    }
    Phase state()const{return phase.load();}
};
inline Coordinator coordinator;
}

