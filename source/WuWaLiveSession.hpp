#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
namespace wuwa_live_session {
enum class Phase { Idle, Armed, Starting, Playing, Draining };
enum Event : unsigned { Arm, Poll, Ready, Stop, Released };
enum Reply : unsigned { Denied, Wait, Run, Cancel };
class Coordinator {
    std::mutex lock;
    std::vector<std::string> models;
    uint64_t owner{},since{},expected{};
    std::atomic<Phase> phase{Phase::Idle};
    static bool matches(std::string_view path,const std::string& model){
        return model.empty()?path.empty():path.size()>model.size()&&
            path[path.size()-model.size()-1]=='.'&&path.ends_with(model);
    }
    static bool parse_models(const char* a,const char* b,std::vector<std::string>& out){
        out.clear();
        if(!a||!*a||!b)return false;
        if(std::string_view(b)=="@list"){
            std::string_view sv(a);
            while(!sv.empty()){
                const auto comma=sv.find(',');
                const auto part=sv.substr(0,comma);
                if(part.empty()||out.size()>=6)return false;
                out.emplace_back(part);
                if(comma==std::string_view::npos)break;
                sv.remove_prefix(comma+1);
            }
            return !out.empty();
        }
        out.emplace_back(a);
        if(*b)out.emplace_back(b);
        return true;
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
            std::vector<std::string> parsed;
            if(phase!=Phase::Idle||!parse_models(a,b,parsed))return Denied;
            expected=0;models=std::move(parsed);owner=id;phase=Phase::Armed;
            return Wait;
        }
        if(id!=owner)return Denied;
        if(event==Released){owner=0;models.clear();phase=Phase::Idle;return Wait;}
        const uint64_t startLimit=30000ull+(models.size()>1?(models.size()-1)*20000ull:0ull);
        if(event==Stop||(phase==Phase::Starting&&now-since>startLimit))phase=Phase::Draining;
        if(phase==Phase::Draining)return Cancel;
        if(event==Ready&&phase==Phase::Starting)phase=Phase::Playing;
        return phase==Phase::Armed?Wait:Run;
    }
    bool begin_cast(const std::vector<std::string_view>& paths,uint64_t now){
        std::scoped_lock guard(lock);
        if(phase!=Phase::Armed||paths.empty()||paths.size()!=models.size())return false;
        for(size_t i=0;i<models.size();++i)
            if(!matches(paths[i],models[i]))return false;
        since=now;phase=Phase::Starting;return true;
    }
    bool begin(std::string_view a,std::string_view b,uint64_t now){
        std::vector<std::string_view> paths;
        if(!a.empty())paths.push_back(a);
        if(!b.empty())paths.push_back(b);
        return begin_cast(paths,now);
    }
    void end(){
        std::scoped_lock guard(lock);
        if(phase==Phase::Armed||phase==Phase::Starting||phase==Phase::Playing)phase=Phase::Draining;
    }
    Phase state()const{return phase.load();}
};
inline Coordinator coordinator;
}

