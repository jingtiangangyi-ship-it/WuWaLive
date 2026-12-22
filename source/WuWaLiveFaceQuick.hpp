#pragma once
#include "WuWaLiveExpressions.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace wuwa_live_face {

enum class Part { eyes, mouth, brows, gaze };

inline bool belongs(std::string_view name,Part part) {
    switch(part) {
    case Part::eyes: return name.starts_with("E_");
    case Part::mouth: return name.starts_with("M_")||name.starts_with("P_M_")
        ||name=="UTooth"||name=="A"||name=="Aa"||name=="E"||name=="I"||name=="O"||name=="U";
    case Part::brows: return name.starts_with("B_");
    case Part::gaze: return name.starts_with("Pupil_");
    }
    return false;
}

struct Choice {
    const char* zh;
    const char* en;
    const char* recipe;
    const char* required{};
};

inline constexpr Choice eye_choices[]{
    {"自然","Natural",""}, {"半闭","Half closed","E_Close=0.5"},
    {"闭眼","Closed","E_Close=1"}, {"笑眼","Smiling","E_Smile_L=0.75,E_Smile_R=0.75"},
    {"睁大","Wide","E_Stare=0.65"}, {"左眨眼","Left wink","E_Close_L=0.9","E_Close_L"},
    {"右眨眼","Right wink","E_Close_R=0.9","E_Close_R"}
};
inline constexpr Choice mouth_choices[]{
    {"自然","Natural",""}, {"微笑","Smile","M_Smile_L=0.55,M_Smile_R=0.55"},
    {"大笑","Laugh","M_Smile_L=0.65,M_Smile_R=0.65,M_Laugh=0.5"},
    {"微张","Parted","M_OpenSmall=0.55"}, {"惊讶","Surprised","O=0.45,M_Scared=0.45"},
    {"抿嘴","Closed lips","M_Close=0.65","M_Close"},
    {"露齿笑","Grin","M_ScaredTooth=0.42,M_Smile_L=0.71,M_Smile_R=0.71,UTooth=0.27","M_ScaredTooth"},
    {"咬牙","Clench","M_ScaredTooth=0.87","M_ScaredTooth"},
    {"鼓腮","Puff","M_Puff=0.95,M_pout_Up=0.4,M_pout_Down=0.45","M_Puff"},
    {"噘嘴","Pout","M_pout_Up=0.7,M_pout_Down=0.7","M_pout_Up"}
};
inline constexpr Choice brow_choices[]{
    {"自然","Natural",""}, {"上扬","Raised","B_Up_Add=0.4,B_Happy=0.15"},
    {"皱眉","Frown","B_Anger=0.5,B_Down_Add=0.2"}, {"委屈","Sad","B_Sad=0.55"}
};

inline std::string_view eye_channel(std::string_view name,const std::vector<std::string>& channels) {
    if(std::find(channels.begin(),channels.end(),name)!=channels.end())return name;
    const auto side=name=="E_Close_L"?"E_Smile_L":name=="E_Close_R"?"E_Smile_R":"";
    return side[0]&&std::find(channels.begin(),channels.end(),side)!=channels.end()?std::string_view(side):std::string_view{};
}
inline void merge_recipe(std::map<std::string,float>& values,std::string_view recipe,float scale,const std::vector<std::string>& channels) {
    while(!recipe.empty()) {
        const auto end=recipe.find(','), equal=recipe.find('=');
        const auto item=recipe.substr(0,end);
        float value{};
        const auto key=eye_channel(item.substr(0,equal),channels);
        if(equal<item.size()&&std::from_chars(item.data()+equal+1,item.data()+item.size(),value).ec==std::errc{}
            &&!key.empty()) values[std::string(key)]=std::clamp(value*scale,0.f,1.35f);
        if(end==recipe.npos) break;
        recipe.remove_prefix(end+1);
    }
}

inline void follow_part(std::map<std::string,float>& values,Part part) {
    for(auto i=values.begin();i!=values.end();) {
        if(belongs(i->first,part)) i=values.erase(i); else ++i;
    }
}

inline void neutral_part(std::map<std::string,float>& values,const std::vector<std::string>& channels,Part part) {
    follow_part(values,part);
    for(const auto& channel:channels) if(belongs(channel,part)) values[channel]=0.f;
}

inline void choose_part(std::map<std::string,float>& values,const std::vector<std::string>& channels,
    Part part,const Choice& choice,float strength=1.f) {
    neutral_part(values,channels,part);
    merge_recipe(values,choice.recipe,strength,channels);
}

inline std::pair<float,float> gaze_point(float x,float y) {
    if(!std::isfinite(x)||!std::isfinite(y)) return {};
    const float radius=std::sqrt(x*x+y*y);
    if(radius>1.f) { x/=radius; y/=radius; }
    return {x,y};
}

inline constexpr const char* eye_axes[3][4]{
    {"Pupil_L","Pupil_R","Pupil_Up","Pupil_Down"},
    {"Pupil_Out_L","Pupil_In_L","Pupil_Up_L","Pupil_Down_L"},
    {"Pupil_In_R","Pupil_Out_R","Pupil_Up_R","Pupil_Down_R"}
};

inline bool separate_gaze(const std::vector<std::string>& channels) {
    for(int eye : {1,2})
        for(auto key:eye_axes[eye])
            if(std::find(channels.begin(),channels.end(),key)==channels.end()) return false;
    return true;
}

inline std::pair<float,float> read_gaze(const std::map<std::string,float>& values,int eye) {
    const auto value=[&](const char* key) {
        const auto it=values.find(key);
        return it==values.end()?0.f:it->second;
    };
    const auto point=[&](int index) {
        const auto& keys=eye_axes[index];
        return gaze_point((value(keys[1])-value(keys[0]))/.65f,(value(keys[3])-value(keys[2]))/.65f);
    };
    for(int index:{1,2}) for(auto key:eye_axes[index]) if(value(key)!=0.f) {
        if(eye) return point(eye);
        const auto left=point(1),right=point(2);
        return std::pair{(left.first+right.first)*.5f,(left.second+right.second)*.5f};
    }
    return point(0);
}

inline void set_gaze(std::map<std::string,float>& values,const std::vector<std::string>& channels,float x,float y,int eye=0) {
    const auto other=eye?read_gaze(values,3-eye):std::pair{0.f,0.f};
    for(const auto& axes:eye_axes) for(auto key:axes) values.erase(key);
    const auto write=[&](int index,std::pair<float,float> point) {
        const float weights[]{-point.first,point.first,-point.second,point.second};
        for(int i=0;i<4;++i) {
            const auto key=eye_axes[index][i];
            if(std::find(channels.begin(),channels.end(),key)!=channels.end())
                values[key]=std::max(0.f,weights[i])*.65f;
        }
    };
    if(eye) write(3-eye,other);
    write(eye,gaze_point(x,y));
}

inline int preset_category(int id) {
    switch(id) {
    case 1: case 2: case 3: case 5: case 6: case 9: case 14: case 15: case 16: case 17: case 18: case 19: case 34: case 35: case 38: case 42: case 44: return 1;
    case 11: case 20: case 31: case 43: return 3;
    case 12: case 40: return 4;
    case 7: case 8: case 21: case 39: return 5;
    default: return 2;
    }
}

inline std::string preset_key(int id) { return "p."+std::to_string(id); }
inline int preset_id(std::string_view key) {
    if(!key.starts_with("p.")) return -1;
    int id=-1;
    const auto result=std::from_chars(key.data()+2,key.data()+key.size(),id);
    return result.ec==std::errc{}&&result.ptr==key.data()+key.size()&&id>=0
        &&static_cast<size_t>(id)<wuwa_live_expressions::presets.size()?id:-1;
}
inline std::string profile_key(std::string_view name) {
    constexpr char hex[]="0123456789abcdef";
    std::string key="s.";
    for(unsigned char c:name) { key+=hex[c>>4]; key+=hex[c&15]; }
    return key;
}
inline std::string profile_name(std::string_view key) {
    if(!key.starts_with("s.")||key.size()<4||key.size()>514||key.size()%2) return {};
    std::string name;
    for(size_t i=2;i<key.size();i+=2) {
        unsigned c{};
        const auto result=std::from_chars(key.data()+i,key.data()+i+2,c,16);
        if(result.ec!=std::errc{}||result.ptr!=key.data()+i+2||c<32) return {};
        name+=static_cast<char>(c);
    }
    return name;
}
inline bool card_key(std::string_view key) { return preset_id(key)>=0||!profile_name(key).empty(); }

// Only this small, local library index is overwritten. User expression profiles
// retain their existing create-only save behaviour.
struct Library {
    std::vector<std::string> favorites,recent;
    bool favorite(std::string_view key) const { return std::find(favorites.begin(),favorites.end(),key)!=favorites.end(); }
    bool toggle(const std::string& key) {
        const auto found=std::find(favorites.begin(),favorites.end(),key);
        if(found!=favorites.end()) { favorites.erase(found); return true; }
        if(!card_key(key)||favorites.size()>=64) return false;
        favorites.push_back(key); return true;
    }
    void used(const std::string& key) {
        std::erase(recent,key); recent.insert(recent.begin(),key);
        if(recent.size()>8) recent.resize(8);
    }
    std::string encode() const {
        std::string text="{\"version\":1,\"favorites\":[";
        auto append=[&](const auto& keys) {
            bool comma=false;
            for(const auto& key:keys) { if(comma) text+=','; text+='"'; text+=key; text+='"'; comma=true; }
        };
        append(favorites); text+="],\"recent\":["; append(recent); return text+"]}\n";
    }
    static bool decode(std::string_view text,Library& output) {
        auto space=[&] { const auto n=text.find_first_not_of(" \t\r\n"); text.remove_prefix(n==text.npos?text.size():n); };
        auto take=[&](char c) { space(); if(text.empty()||text.front()!=c) return false; text.remove_prefix(1); return true; };
        auto string=[&](std::string& value) {
            if(!take('"')) return false;
            const auto end=text.find('"'); if(end==text.npos) return false;
            value=text.substr(0,end); text.remove_prefix(end+1); return true;
        };
        Library result; unsigned seen{};
        if(!take('{')) return false;
        do {
            std::string field; unsigned bit{};
            if(!string(field)||!take(':')) return false;
            if(field=="version") { bit=1; if(!take('1')) return false; }
            else {
                auto* list=field=="favorites"?&result.favorites:field=="recent"?&result.recent:nullptr;
                if(!list||!take('[')) return false;
                bit=field=="favorites"?2:4;
                if(!take(']')) {
                    do {
                        std::string key;
                        if(!string(key)||!card_key(key)||list->size()>=(bit==2?64u:8u)
                            ||std::find(list->begin(),list->end(),key)!=list->end()) return false;
                        list->push_back(std::move(key));
                    } while(take(','));
                    if(!take(']')) return false;
                }
            }
            if(seen&bit) return false; seen|=bit;
        } while(take(','));
        if(seen!=7||!take('}')) return false;
        space(); if(!text.empty()) return false;
        output=std::move(result); return true;
    }
};
} // namespace wuwa_live_face
