#pragma once
#include "WuWaLiveSharedState.hpp"
#include "WuWaLiveSettings.hpp"
#include "WuWaLiveExpressions.hpp"
#include "WuWaLiveFaceQuick.hpp"
#include "WuWaLiveUiTheme.hpp"
#include "WuWaLivePoseFile.hpp"
#include "WuWaCameraExtensionAbi.h"
#include <map>
#include <set>
#include <span>
#ifdef WUWA_EMBEDDED_PREVIEW
#include "WuWaLiveViewport.hpp"
#endif

namespace wuwa_live_face {

inline constexpr int custom_id=1000;
inline bool valid_channel(std::string_view name) {
    return !name.empty() && name.size()<=96
        && name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")==name.npos;
}

struct Edit {
    int role{};
    bool pause_blink{true};
    std::map<std::string,float> values;
    std::string command() const {
        if(values.empty()) return "M|CLEAR";
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<"M|"<<custom_id<<"|100|"<<(pause_blink?1:0)<<'|';
        bool comma=false;
        for(const auto& [name,value]:values) {
            if(comma) out<<',';
            out<<name<<'='<<std::setprecision(5)<<value;
            comma=true;
        }
        return out.str();
    }
    std::string encode() const {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<"{\n\"version\":1,\n\"role\":"<<role<<",\n\"pause_blink\":"<<(pause_blink?1:0)<<",\n\"channels\":{";
        bool comma=false;
        for(const auto& [name,value]:values) {
            if(comma) out<<',';
            out<<'\n'<<'"'<<name<<"\":"<<std::setprecision(9)<<value;
            comma=true;
        }
        out<<"\n}}\n";
        return out.str();
    }
};

// Profiles contain numeric values and ASCII channel identifiers only. File names
// use the existing Unicode, bounded and reparse-safe preset file operations.
class FaceJson {
    std::string_view rest_;
    void space() { const auto n=rest_.find_first_not_of(" \r\n\t"); rest_.remove_prefix(n==rest_.npos?rest_.size():n); }
    bool take(char c) { space(); if(rest_.empty()||rest_.front()!=c) return false; rest_.remove_prefix(1); return true; }
    bool key(std::string& value) {
        if(!take('"')) return false;
        const auto end=rest_.find('"'); if(end==rest_.npos) return false;
        value=rest_.substr(0,end); rest_.remove_prefix(end+1); return take(':');
    }
    bool number(float& value) {
        space(); const auto start=rest_.data(), end=start+rest_.size();
        const auto result=std::from_chars(start,end,value);
        if(result.ec!=std::errc{}||result.ptr==start||!std::isfinite(value)) return false;
        rest_.remove_prefix(static_cast<size_t>(result.ptr-start)); return true;
    }
public:
    explicit FaceJson(std::string_view text):rest_(text) {}
    bool read(Edit& output) {
        Edit edit; unsigned seen=0;
        if(!take('{')) return false;
        do {
            std::string name; float value{};
            if(!key(name)) return false;
            unsigned bit{};
            if(name=="channels") {
                bit=8; if(!take('{')) return false;
                if(!take('}')) {
                    do {
                        if(!key(name)||!valid_channel(name)||!number(value)||value<0.f||value>1.35f
                            ||edit.values.size()>=256||!edit.values.emplace(name,value).second) return false;
                    } while(take(','));
                    if(!take('}')) return false;
                }
            } else {
                if(!number(value)) return false;
                if(name=="version") { bit=1; if(value!=1.f) return false; }
                else if(name=="role") { bit=2; if(value<1.f||value>100000.f||std::floor(value)!=value) return false; edit.role=static_cast<int>(value); }
                else if(name=="pause_blink") { bit=4; if(value!=0.f&&value!=1.f) return false; edit.pause_blink=value==1.f; }
                else return false;
            }
            if(seen&bit) return false; seen|=bit;
        } while(take(','));
        if(seen!=15||!take('}')) return false;
        space(); if(!rest_.empty()) return false;
        output=std::move(edit); return true;
    }
};

inline int category(std::string_view name) {
    if(name.starts_with("E_")) return 1;
    if(name.starts_with("Pupil_")) return 2;
    if(name.starts_with("B_")) return 3;
    if(name=="UTooth"||name.starts_with("M_")||name.starts_with("P_M_")||name.size()<=2) return 4;
    if(name.starts_with("P_Nose_"))return 6;
    if(name.starts_with("C_"))return 7;
    if(name.starts_with("L_")||name.starts_with("R_"))return 8;
    return 5;
}

inline const char* label(std::string_view name) {
    static constexpr std::pair<std::string_view,const char*> labels[]{
        {"E_Close","双眼闭合"},{"E_Close_L","左眼闭合"},{"E_Close_R","右眼闭合"},
        {"E_Squint_L","左眼眯眼"},{"E_Squint_R","右眼眯眼"},
        {"E_Stare","睁大眼睛"},{"E_Smile_L","左眼闭合 / 笑眼"},{"E_Smile_R","右眼闭合 / 笑眼"},
        {"E_Anger","眼部生气"},{"E_Sad","眼部难过"},{"E_Focus","凝视"},
        {"Pupil_Up","视线上移"},{"Pupil_Down","视线下移"},{"Pupil_L","视线左移"},{"Pupil_R","视线右移"},
        {"Pupil_Up_L","左眼上看"},{"Pupil_Up_R","右眼上看"},{"Pupil_Down_L","左眼下看"},{"Pupil_Down_R","右眼下看"},
        {"Pupil_In_L","左眼内转"},{"Pupil_In_R","右眼内转"},{"Pupil_Out_L","左眼外转"},{"Pupil_Out_R","右眼外转"},
        {"Pupil_Scale","瞳孔缩放形变"},{"M_OpenSmall","嘴巴微张"},{"M_A","嘴型 A"},{"M_O","嘴型 O"},
        {"A","发音 A"},{"Aa","发音 Aa"},{"E","发音 E"},{"I","发音 I"},{"O","发音 O"},{"U","发音 U"},
        {"M_Smile_L","左嘴角微笑"},{"M_Smile_R","右嘴角微笑"},{"M_Laugh","张嘴笑"},
        {"M_ScaredTooth","露齿 / 咬牙"},{"UTooth","上齿形变"},{"M_Puff","鼓腮"},{"M_Close","抿嘴"},
        {"M_pout_Up","上唇噘起"},{"M_pout_Down","下唇噘起"},{"P_M_Forward","嘴唇前伸"},
        {"P_M_jawLeft","下颌左移"},{"P_M_jawRight","下颌右移"},{"M_meow_L","左侧猫嘴"},{"M_meow_R","右侧猫嘴"},
        {"M_Ennui_L","左嘴角下压"},{"M_Ennui_R","右嘴角下压"},{"M_Scared","惊讶嘴型"},
        {"B_Happy","眉毛喜悦"},{"B_Anger","眉毛生气"},{"B_Sad","眉毛难过"},{"B_Flat","眉毛平展"},
        {"B_Up_Add","眉毛上提"},{"B_Down_Add","眉毛下压"},{"B_Inside_Add","眉头内收"}
    };
    for(const auto& [key,text]:labels) if(name==key) return text;
    return nullptr;
}

class Editor {
    wuwa_live_state::Bus* destination_=&wuwa_live_state::bus;
    wuwa_live_state::FaceSchema schema_;
    Edit edit_;
    wuwa_live_pose::PoseFiles files_,library_files_;
    inline static Library library_;
    inline static std::vector<std::string> imported_stars_;
    // The studio keeps a private editor per slot. Only the profile library is shared.
    int cast_session_=-1,cast_model_=-1,cast_slot_=-1;
    wuwa_live_pose::FaceWeights cast_values_{};
    bool cast_changed_=false;
    inline static std::vector<std::wstring> profiles_;
    std::vector<std::string> recent_view_;
    bool specials_{},split_eyes_{};
    int tab_{},filter_{},part_{},advanced_category_{},view_{};
    size_t card_page_{},channel_page_{};
    std::array<int,3> choices_{{-1,-1,-1}};
    std::array<float,3> strengths_{{1.f,1.f,1.f}};
    int gaze_eye_{};
    float intensity_{1.f},gaze_x_{},gaze_y_{};
    size_t host_channel_page_{};
    std::string active_key_,feedback_;
    std::array<char,96> search_{},name_{},face_search_{};

    void save_library() {
        if(!library_files_.save_text(L"library",library_.encode(),true)) feedback_="Unable to save face library";
    }
    void remember(const std::string& key) { library_.used(key); save_library(); }
    void reset_controls() { choices_={-1,-1,-1}; strengths_={1.f,1.f,1.f}; split_eyes_=false; gaze_eye_=0; }
    void sync_gaze() {
        const auto point=read_gaze(edit_.values,gaze_eye_);
        gaze_x_=point.first; gaze_y_=point.second;
    }
    void send() {
        if(cast_model_>=0){cast_changed_=true;return;}
        Edit output=edit_;
        for(auto& [key,value]:output.values) { (void)key; value=std::clamp(value*intensity_,0.f,1.35f); }
        auto command=output.command();
        if(command.size()>=8192) { feedback_="Too many channels in this profile"; return; }
        destination_->request_face(std::move(command));
    }
    bool available_key(std::string_view key) const {
        const int id=preset_id(key);
        if(id>=0) {
            const int capabilities=(!eye_channel("E_Close_L",schema_.channels).empty()?1:0)|(!eye_channel("E_Close_R",schema_.channels).empty()?2:0);
            return wuwa_live_expressions::supported(id,capabilities)
                &&(!id||preset_supported(wuwa_live_expressions::presets[id].recipe));
        }
        const auto wide=wuwa_live_pose::PoseFiles::wide(profile_name(key));
        return !wide.empty()&&std::find(profiles_.begin(),profiles_.end(),wide)!=profiles_.end();
    }
    void choose(Part part,const Choice& choice,int index) {
        choose_part(edit_.values,schema_.channels,part,choice,strengths_[static_cast<size_t>(part)]);
        choices_[static_cast<size_t>(part)]=index;
        if(part==Part::eyes) { split_eyes_=false; edit_.pause_blink=index!=0; }
        active_key_.clear(); send();
    }
public:
    void target(wuwa_live_state::Bus& destination){destination_=&destination;}
    void set_directory(const std::filesystem::path& game,bool initialize=true) {
        files_.set_directory(game,L"WuWaLiveFaces");
        library_files_.set_directory(game,L"WuWaLiveFaceLibrary");
        if(!initialize)return;
        refresh_profiles();
        library_={};
        std::string text;
        if(library_files_.load_text(L"library",text)&&!Library::decode(text,library_)) feedback_="Invalid face library index";
    }
    void refresh_profiles(){
        profiles_=files_.list();
        imported_stars_.clear();
        for(const auto& name:library_files_.list()){
            if(!name.ends_with(L"/library"))continue;
            Library stars;
            std::string text;
            if(!library_files_.load_text(name,text)||!Library::decode(text,stars))continue;
            const auto author=wuwa_live_pose::PoseFiles::utf8(name.substr(0,name.find(L'/')+1));
            for(const auto& key:stars.favorites){
                if(preset_id(key)>=0)imported_stars_.push_back(key);
                else if(auto item=profile_name(key);item.find('/')==item.npos)
                    imported_stars_.push_back(profile_key(author+item));
            }
        }
    }
    void use_recipe(std::string_view recipe,int role,int scale=100,bool pause_blink=false) {
        edit_.values.clear(); edit_.role=role; edit_.pause_blink=pause_blink;
        merge_recipe(edit_.values,recipe,1.f,schema_.channels);
        intensity_=static_cast<float>(scale)/100.f; active_key_.clear(); reset_controls(); sync_gaze();
    }
    void restore_scene(std::string_view command,int role) {
        if(cast_model_<0)sync(destination_->read_face_schema());
        if(command.empty()||command=="M|CLEAR"){use_recipe({},role);return;}
        const auto id=command.find('|',2);
        if(id==command.npos)return;
        const auto scale_end=command.find('|',id+1);
        if(scale_end==command.npos||scale_end+2>=command.size())return;
        int percent=0;
        if(std::from_chars(command.data()+id+1,command.data()+scale_end,percent).ec!=std::errc{}||percent<0||percent>130)return;
        use_recipe(command.substr(scale_end+3),role,percent,command[scale_end+1]=='1');
    }
    void sync(const wuwa_live_state::FaceSchema& schema) {
        if(schema.revision==schema_.revision) return;
        schema_=schema; edit_={}; edit_.role=schema.role; edit_.pause_blink=false;
        intensity_=1.f; active_key_.clear(); reset_controls(); sync_gaze(); feedback_.clear();
    }
    bool has(std::string_view name) const {
        return std::find(schema_.channels.begin(),schema_.channels.end(),name)!=schema_.channels.end();
    }
    bool preset_supported(std::string_view recipe) const {
        while(!recipe.empty()) {
            const auto end=recipe.find(','); const auto item=recipe.substr(0,end); const auto equal=item.find('=');
            if(equal!=item.npos&&!eye_channel(item.substr(0,equal),schema_.channels).empty()) return true;
            if(end==recipe.npos) break; recipe.remove_prefix(end+1);
        }
        return false;
    }
    std::string title(std::string_view key,uint32_t language) const {
        const int id=preset_id(key);
        return id>=0?wuwa_live_expressions::presets[id].labels[language<=5?language:0]:profile_name(key);
    }
    std::vector<std::string> cards(int tab=0) const {
        std::vector<std::string> keys;
        auto add=[&](const std::string& key) {
            if((preset_id(key)>=0||available_key(key))&&std::find(keys.begin(),keys.end(),key)==keys.end()) keys.push_back(key);
        };
        if(tab==0) {
            for(int id:{0,1,2,34,36,5,6,37}) add(preset_key(id));
        } else if(tab==1) { for(const auto& key:library_.favorites) add(key); for(const auto& key:imported_stars_)add(key); }
        else if(tab==2) { for(const auto& key:tab_==2?recent_view_:library_.recent) add(key); }
        else if(tab==3) {
            // Keep old IDs resolvable for favorites; vowels and gaze belong in fine controls.
            const auto show=[&](int id) {
                if(!filter_||preset_category(id)==filter_) add(preset_key(id));
            };
            for(int id=34;id<static_cast<int>(wuwa_live_expressions::presets.size());++id) show(id);
            for(int id:{0,1,2,3,4,5,6,8,9,10,11,12,13,15,16,17,18,20,21,31,32,33}) show(id);
        } else { for(const auto& name:profiles_) add(profile_key(wuwa_live_pose::PoseFiles::utf8(name))); }
        return keys;
    }
    void select(const std::string& key,const wuwa_live_state::RuntimeStatus& status,int scale=100) {
        if(!available_key(key)) return;
        const int id=preset_id(key);
        if(id>=0) {
            use_recipe(id==13&&(status.face_capabilities&wuwa_live_expressions::puzzled_pair)
                ?wuwa_live_expressions::puzzled_recipe:wuwa_live_expressions::presets[id].recipe,
                status.role_id,scale,wuwa_live_expressions::presets[id].disable_blink);
            if(cast_model_>=0)send();
            else destination_->request_face(wuwa_live_expressions::command(id,scale,status.face_capabilities));
        } else {
            std::string text; Edit loaded;
            if(!files_.load_text(wuwa_live_pose::PoseFiles::wide(profile_name(key)),text)||!FaceJson(text).read(loaded)) {
                feedback_="Invalid expression profile"; return;
            }
            std::map<std::string,float> mapped;
            for(const auto& [channel,value]:loaded.values){const auto actual=eye_channel(channel,schema_.channels);if(!actual.empty())mapped[std::string(actual)]=(std::max)(mapped[std::string(actual)],value);}
            loaded.values=std::move(mapped);
            if(loaded.values.empty()) { feedback_="This profile has no matching channels"; return; }
            loaded.role=status.role_id; edit_=std::move(loaded); intensity_=1.f; reset_controls(); sync_gaze(); send();
        }
        active_key_=key; remember(key);
    }
    void reset() { edit_.values.clear(); edit_.pause_blink=false; intensity_=1.f; active_key_.clear(); reset_controls(); sync_gaze(); send(); }
    bool save_profile(const std::string& name,bool zh) {
        Edit saved=edit_;
        for(auto& [key,value]:saved.values) { (void)key; value=std::clamp(value*intensity_,0.f,1.35f); }
        if(saved.values.empty()||!files_.save_text(wuwa_live_pose::PoseFiles::wide(name),saved.encode())) {
            feedback_=zh?"保存失败：名称无效、组合为空或同名已存在":"Cannot save this profile"; return false;
        }
        profiles_=files_.list(); const auto key=profile_key(name);
        if(!library_.favorite(key)) library_.toggle(key);
        active_key_=key; remember(key); feedback_=zh?"已保存到我的组合":"Saved to My profiles"; return true;
    }
    void draw_host(const WuWaCameraUiApiV1* ui,void* ctx,const wuwa_live_state::RuntimeStatus& status,uint32_t language) {
        sync(destination_->read_face_schema());
        const bool zh=language==0||language==5;
        const bool available=wuwa_live_settings::store.get().enabled&&status.host_ready&&status.in_world&&!status.faulted&&schema_.matches(status);
        float width=ui->get_avail_width(ctx);
        constexpr float gap=4.f;
        auto button=[&](const std::string& id,const char* text,float w,bool selected=false,bool enabled=true) {
            return ui->pill_button(ctx,id.c_str(),text,(std::max)(1.f,w),27.f,selected,available&&enabled)!=0;
        };
        const char* views_zh[]{"常用","收藏","最近","全部","组合"};
        const char* views_en[]{"Quick","Starred","Recent","All","Saved"};
        for(int i=0;i<5;++i) {
            if(i) ui->same_line(ctx,gap);
            if(button("##wl_face_view_"+std::to_string(i),(zh?views_zh:views_en)[i],(width-4*gap)/5.f,tab_==i)) {
                tab_=i; if(i==2) recent_view_=library_.recent;
            }
        }
        ui->vspace(ctx,6.f);
        if(ui->begin_scroll(ctx,"##wl_face_workspace",0.f,430.f)) {
            width=ui->get_avail_width(ctx);
            const auto keys=cards(tab_);
            const int columns=zh&&width>=400.f?4:2;
            const float cell=(ui->get_avail_width(ctx)-gap*(columns-1))/columns;
            for(size_t i=0;i<keys.size();++i) {
                if(i%columns) ui->same_line(ctx,gap);
                const int id=preset_id(keys[i]);
                const auto key=id>=0?"##wl_expr_"+std::to_string(id):"##wl_saved_"+keys[i];
                const auto name=title(keys[i],language);
                if(button(key,name.c_str(),cell,active_key_==keys[i])) select(keys[i],status);
            }
            ui->vspace(ctx,8.f);
            const char* parts_zh[]{"眼睛","嘴巴","眉毛","视线","精调"};
            const char* parts_en[]{"Eyes","Mouth","Brows","Gaze","Fine"};
            for(int i=0;i<5;++i) {
                if(i) ui->same_line(ctx,gap);
                if(button("##wl_face_part_"+std::to_string(i),(zh?parts_zh:parts_en)[i],(width-4*gap)/5.f,part_==i)) part_=i;
            }
            ui->vspace(ctx,6.f);
            int rows=0;
            if(part_<3) {
                const auto part=static_cast<Part>(part_);
                const auto choices=part==Part::eyes?std::span<const Choice>(eye_choices)
                    :part==Part::mouth?std::span<const Choice>(mouth_choices):std::span<const Choice>(brow_choices);
                int shown=0;
                for(size_t i=0;i<choices.size();++i) {
                    const auto& item=choices[i]; if(item.required&&!has(item.required)) continue;
                    if(shown++%columns) ui->same_line(ctx,gap);
                    if(button("##wl_face_choice_"+std::to_string(i),zh?item.zh:item.en,cell,choices_[part_]==static_cast<int>(i)))
                        choose(part,item,static_cast<int>(i));
                }
                rows=(shown+columns-1)/columns;
            } else if(part_==3) {
                const bool separate=separate_gaze(schema_.channels);
                if(separate) {
                    const char* eyes[]{zh?"双眼":"Both",zh?"左眼":"Left eye",zh?"右眼":"Right eye"};
                    for(int i=0;i<3;++i) {
                        if(i) ui->same_line(ctx,gap);
                        if(button("##wl_gaze_eye_"+std::to_string(i),eyes[i],(width-2*gap)/3.f,gaze_eye_==i)) {
                            gaze_eye_=i;
                            sync_gaze();
                        }
                    }
                }
                const char* labels_zh[]{"左上","上","右上","左","回正","右","左下","下","右下"};
                const char* labels_en[]{"Up-left","Up","Up-right","Left","Center","Right","Down-left","Down","Down-right"};
                for(int i=0;i<9;++i) {
                    if(i%3) ui->same_line(ctx,gap);
                    if(button("##wl_face_gaze_"+std::to_string(i),(zh?labels_zh:labels_en)[i],(width-2*gap)/3.f)) {
                        gaze_x_=static_cast<float>(i%3-1)*.7f; gaze_y_=static_cast<float>(i/3-1)*.7f;
                        set_gaze(edit_.values,schema_.channels,gaze_x_,gaze_y_,gaze_eye_); active_key_.clear(); send();
                    }
                }
                rows=separate?4:3;
            } else {
                std::vector<std::string> channels;
                for(const auto& channel:schema_.channels) if(label(channel)&&!channel.starts_with("L_")&&!channel.starts_with("R_")) channels.push_back(channel);
                static constexpr size_t page_size=3;
                const size_t count=(std::max)(size_t{1},(channels.size()+page_size-1)/page_size);
                host_channel_page_=(std::min)(host_channel_page_,count-1);
                for(size_t i=host_channel_page_*page_size;i<(std::min)(channels.size(),(host_channel_page_+1)*page_size);++i) {
                    const auto& key=channels[i];
                    const auto found=edit_.values.find(key); const float value=found==edit_.values.end()?0.f:found->second;
                    const std::string name=std::string(zh?label(key):key.c_str())+" "+std::to_string(static_cast<int>(std::lround(value*100.f)))+"%";
                    if(button("##wl_face_fine_minus_"+key,"−",38.f)) { edit_.values[key]=(std::max)(0.f,value-.05f); active_key_.clear(); send(); }
                    ui->same_line(ctx,gap);
                    if(button("##wl_face_fine_value_"+key,name.c_str(),width-84.f,found!=edit_.values.end())) {
                        if(found!=edit_.values.end()) edit_.values.erase(key); else edit_.values[key]=0.f;
                        active_key_.clear(); send();
                    }
                    ui->same_line(ctx,gap);
                    if(button("##wl_face_fine_plus_"+key,"+",38.f)) { edit_.values[key]=(std::min)(1.35f,value+.05f); active_key_.clear(); send(); }
                    ++rows;
                }
                if(button("##wl_face_channels_prev",zh?"上一组":"Previous",(width-gap)/2.f,false,host_channel_page_>0)) --host_channel_page_;
                ui->same_line(ctx,gap);
                if(button("##wl_face_channels_next",zh?"下一组":"Next",(width-gap)/2.f,false,host_channel_page_+1<count)) ++host_channel_page_;
                ++rows;
            }
            if(rows<4) ui->vspace(ctx,static_cast<float>(4-rows)*29.f);
            ui->vspace(ctx,6.f);
            if(part_<4) {
                if(button("##wl_face_follow",zh?"跟随动作":"Follow motion",(width-gap)/2.f)) {
                    follow_part(edit_.values,static_cast<Part>(part_)); if(part_==0) edit_.pause_blink=false;
                    if(part_<3) choices_[part_]=-1; active_key_.clear(); send();
                }
                ui->same_line(ctx,gap);
                if(button("##wl_face_neutral",zh?"恢复自然":"Natural",(width-gap)/2.f)) {
                    neutral_part(edit_.values,schema_.channels,static_cast<Part>(part_));
                    if(part_==0) edit_.pause_blink=false;
                    if(part_<3) choices_[part_]=0; active_key_.clear(); send();
                }
            }
            const float control=(width-2*gap)/3.f;
            if(button("##wl_face_intensity_minus",zh?"减弱":"Softer",control)) { intensity_=(std::max)(0.f,intensity_-.1f); send(); }
            ui->same_line(ctx,gap);
            const auto strength=(zh?"强度 ":"Strength ")+std::to_string(static_cast<int>(std::lround(intensity_*100.f)))+"%";
            if(button("##wl_face_intensity_value",strength.c_str(),control)) { intensity_=1.f; send(); }
            ui->same_line(ctx,gap);
            if(button("##wl_face_intensity_plus",zh?"加强":"Stronger",control)) { intensity_=(std::min)(1.3f,intensity_+.1f); send(); }
            if(button("##wl_face_save",zh?"保存组合":"Save profile",control)) {
                std::string name; size_t number=profiles_.size()+1;
                do { name=(zh?"表情组合-":"Face-")+std::to_string(number++); }
                while(std::find(profiles_.begin(),profiles_.end(),wuwa_live_pose::PoseFiles::wide(name))!=profiles_.end());
                save_profile(name,zh);
            }
            ui->same_line(ctx,gap);
            if(button("##wl_face_favorite",zh?"收藏当前":"Favorite",control,library_.favorite(active_key_),!active_key_.empty())) {
                if(library_.toggle(active_key_)) save_library();
            }
            ui->same_line(ctx,gap);
            if(button("##wl_face_stop",zh?"恢复默认":"Reset face",control)) reset();
            if(!feedback_.empty()) ui->text(ctx,feedback_.c_str(),WUWACAMERA_UI_COLOR_MUTED);
        }
        ui->end_scroll(ctx);
    }
#ifdef IMGUI_VERSION_NUM
private:
    void draw_card(const std::string& key,const wuwa_live_state::RuntimeStatus& status,uint32_t language,float width) {
        wuwa_live_ui::FontScope font(14);
        const bool zh=language==0;ImGui::PushID(key.c_str());
        const auto text=title(key,language);const bool selected=active_key_==key;
        ImGui::PushStyleColor(ImGuiCol_Button,selected?wuwa_live_ui::selected_bg_col():wuwa_live_ui::button_bg_col());
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign,ImVec2(0,0.5f));
        ImGui::BeginDisabled(!available_key(key));
        if(ImGui::Button((text+"###apply").c_str(),ImVec2(width-32,42)))select(key,status);
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))ImGui::SetTooltip("%s",text.c_str());
        ImGui::PopStyleVar();ImGui::SameLine(0,0);
        const bool favorite=library_.favorite(key);
        ImGui::PushStyleColor(ImGuiCol_Text,favorite?ImGui::GetStyleColorVec4(ImGuiCol_CheckMark):ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if(ImGui::Button(favorite?"★":"☆",ImVec2(32,42))){if(library_.toggle(key))save_library();}
        ImGui::PopStyleColor(2);
        if(ImGui::BeginPopupContextItem("##card_menu")){
            if(ImGui::MenuItem(favorite?(zh?"取消收藏":"Unfavorite"):(zh?"加入收藏":"Favorite"))){if(library_.toggle(key))save_library();}
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    void draw_library(const wuwa_live_state::RuntimeStatus& status,uint32_t language) {
        const bool zh=language==0;ImGui::PushID("library");
        if(wuwa_live_ui::section("##library_branch")){
            if(view_==0){
                const int ids[]{0,3,1,2};
                const char* names_zh[]{"常用","全部","收藏","最近"};
                const char* names_en[]{"Quick","All","Favorites","Recent"};
                {wuwa_live_ui::FontScope font(12);ImGui::TextDisabled("%s",zh?"范围":"View");}ImGui::SameLine(54);
                for(int i=0;i<4;++i){
                    if(i)ImGui::SameLine();
                    const std::string id="##scope_"+std::to_string(i);
                    if(wuwa_live_ui::filter(id.c_str(),(zh?names_zh:names_en)[i],tab_==ids[i])){tab_=ids[i];card_page_=0;if(tab_==2)recent_view_=library_.recent;}
                }
            }
            ImGui::SetNextItemWidth(-1.f);
            if(wuwa_live_ui::input_with_hint("##face_search",zh?"搜索表情":"Search expressions",face_search_.data(),face_search_.size()))card_page_=0;
            if(tab_==3){
                const char* moods_zh[]{"全部","开心","平静","生气","难过","惊讶"};
                const char* moods_en[]{"All","Happy","Calm","Angry","Sad","Surprised"};
                {wuwa_live_ui::FontScope font(12);ImGui::TextDisabled("%s",zh?"情绪":"Mood");}
                for(int i=0;i<6;++i){
                    const auto* label=(zh?moods_zh:moods_en)[i];
                    if(i==0||ImGui::GetCursorPosX()+ImGui::CalcTextSize(label).x+20>(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x)){if(i)ImGui::NewLine();ImGui::SameLine(54);}else ImGui::SameLine();
                    if(wuwa_live_ui::filter(("##mood_"+std::to_string(i)).c_str(),label,filter_==i)){filter_=i;card_page_=0;}
                }
            }
            auto keys=cards(tab_);
            if(face_search_[0])std::erase_if(keys,[&](const std::string& key){return wuwa_live_catalog::to_lower_ascii(title(key,language)).find(wuwa_live_catalog::to_lower_ascii(face_search_.data()))==std::string::npos;});
            card_page_=(std::min)(card_page_,keys.empty()?size_t{0}:(keys.size()-1)/8);
            const float width=(ImGui::GetContentRegionAvail().x-6)/2;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(6,6));
            for(size_t i=card_page_*8;i<(std::min)(keys.size(),card_page_*8+8);++i){if((i-card_page_*8)%2)ImGui::SameLine();draw_card(keys[i],status,language,width);}
            if(keys.empty())ImGui::TextWrapped("%s",zh?"这里还没有表情。星标收藏，或保存自己的组合。":"No expressions here. Star a preset or save a profile.");
            ImGui::PopStyleVar();
            wuwa_live_ui::pager("##face_pages",card_page_,keys.size(),8,zh);
        }
        wuwa_live_ui::end_section();ImGui::PopID();
    }
    void draw_gaze(bool zh) {
        if(separate_gaze(schema_.channels)) {
            const char* labels[]{zh?"双眼":"Both",zh?"左眼":"Left eye",zh?"右眼":"Right eye"};
            for(int i=0;i<3;++i) {
                if(i) ImGui::SameLine();
                if(wuwa_live_ui::choice(labels[i],gaze_eye_==i)) { gaze_eye_=i; sync_gaze(); }
            }
        } else wuwa_live_ui::muted(zh?"当前模型仅支持双眼联动":"Linked gaze only on this model");
        const float side=142.f,radius=70.f;
        ImGui::SetCursorPosX((ImGui::GetWindowWidth()-side)*.5f);
        ImGui::InvisibleButton("##gaze_pad",ImVec2(side,side),ImGuiButtonFlags_EnableNav);
        const auto lo=ImGui::GetItemRectMin(); const ImVec2 center(lo.x+side/2,lo.y+side/2);
        bool changed=false;
        if(ImGui::IsItemActive()&&ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const auto mouse=ImGui::GetIO().MousePos;
            const auto point=gaze_point((mouse.x-center.x)/radius,(mouse.y-center.y)/radius);
            gaze_x_=point.first; gaze_y_=point.second; changed=true;
        }
        if(ImGui::IsItemFocused()) {
            float x=gaze_x_,y=gaze_y_;
            if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) x-=.05f;
            if(ImGui::IsKeyPressed(ImGuiKey_RightArrow)) x+=.05f;
            if(ImGui::IsKeyPressed(ImGuiKey_UpArrow)) y-=.05f;
            if(ImGui::IsKeyPressed(ImGuiKey_DownArrow)) y+=.05f;
            if(x!=gaze_x_||y!=gaze_y_) { const auto point=gaze_point(x,y); gaze_x_=point.first; gaze_y_=point.second; changed=true; }
        }
        auto* draw=ImGui::GetWindowDrawList();
        const auto accent=ImGui::GetColorU32(ImGuiCol_CheckMark),border=ImGui::GetColorU32(ImGuiCol_Border);
        draw->AddCircleFilled(center,radius,ImGui::GetColorU32(ImGuiCol_FrameBg),48);
        draw->AddCircle(center,radius,border,48,1.f);
        draw->AddLine(ImVec2(center.x-radius,center.y),ImVec2(center.x+radius,center.y),border);
        draw->AddLine(ImVec2(center.x,center.y-radius),ImVec2(center.x,center.y+radius),border);
        draw->AddCircleFilled(ImVec2(center.x+gaze_x_*radius,center.y+gaze_y_*radius),6.f,accent,16);
        if(ImGui::Button(zh?"视线回正":"Center gaze")) { gaze_x_=gaze_y_=0.f; changed=true; }
        if(changed) { set_gaze(edit_.values,schema_.channels,gaze_x_,gaze_y_,gaze_eye_); active_key_.clear(); send(); }
    }
    void draw_parts(bool zh) {
        ImGui::PushID("parts");

        const char* names_zh[]{"眼睛","嘴巴","眉毛","视线"};
        const char* names_en[]{"Eyes","Mouth","Brows","Gaze"};
        const float cell=ImGui::GetContentRegionAvail().x*.25f;
        for(int i=0;i<4;++i){
            if(i)ImGui::SameLine(0,0);
            ImGui::PushID(i);
            if(wuwa_live_ui::tab("##feature",(zh?names_zh:names_en)[i],part_==i,cell))part_=i;
            ImGui::PopID();
        }
        ImGui::Spacing();
        const auto part=static_cast<Part>(part_);
        if(part==Part::gaze) { draw_gaze(zh);ImGui::PopID();return; }
        wuwa_live_ui::line(zh?"快速套用":"Quick choices",12,true);
        std::span<const Choice> choices=part==Part::eyes?std::span<const Choice>(eye_choices)
            :part==Part::mouth?std::span<const Choice>(mouth_choices):std::span<const Choice>(brow_choices);
        const float width=std::max(68.f,(ImGui::GetContentRegionAvail().x-3.f*ImGui::GetStyle().ItemSpacing.x)/4.f);
        int visible=0;
        for(size_t i=0;i<choices.size();++i) {
            const auto& item=choices[i];
            if(visible++%4) ImGui::SameLine();
            ImGui::BeginDisabled(item.required&&eye_channel(item.required,schema_.channels).empty());
            if(choices_[part_]==static_cast<int>(i)) ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            const bool clicked=ImGui::Button(zh?item.zh:item.en,ImVec2(width,30));
            if(choices_[part_]==static_cast<int>(i)) ImGui::PopStyleColor();
            if(clicked) choose(part,item,static_cast<int>(i));
            ImGui::EndDisabled();
        }
        if(part!=Part::eyes || !split_eyes_) {
            ImGui::BeginDisabled(choices_[part_]<=0);
            float strength=strengths_[part_]*100.f;
            wuwa_live_ui::line(zh?"程度":"Amount",12,true);ImGui::SameLine();ImGui::TextDisabled("%.0f%%",strength);
            if(wuwa_live_ui::slider("##part_strength",&strength,0.f,135.f)) {
                strengths_[part_]=strength/100.f; choose(part,choices[choices_[part_]],choices_[part_]);
            }
            ImGui::EndDisabled();
        }
        if(part==Part::eyes) {
            const std::string left_key(eye_channel("E_Close_L",schema_.channels)),right_key(eye_channel("E_Close_R",schema_.channels));
            const bool supported=!left_key.empty()||!right_key.empty();ImGui::BeginDisabled(!supported);
            if(wuwa_live_ui::check(zh?"分别调左右眼":"Separate eyelids",&split_eyes_)) {
                const float combined=edit_.values.contains("E_Close")?edit_.values["E_Close"]:0.f;
                const float left=edit_.values.contains(left_key)?edit_.values[left_key]:combined;
                const float right=edit_.values.contains(right_key)?edit_.values[right_key]:combined;
                neutral_part(edit_.values,schema_.channels,Part::eyes);
                if(split_eyes_) {if(!left_key.empty())edit_.values[left_key]=left;if(!right_key.empty())edit_.values[right_key]=right;}
                else if(has("E_Close")) edit_.values["E_Close"]=(left+right)*.5f;
                edit_.pause_blink=true; choices_[0]=-1; active_key_.clear(); send();
            }
            ImGui::EndDisabled();
            if(!supported)wuwa_live_ui::line(zh?"当前网格不支持独立左右闭眼":"This mesh has no separate eyelid channels",12,true);
            for(const auto& [key,text]:std::initializer_list<std::pair<std::string,const char*>>{
                {left_key,zh?"左眼闭合":"Left eyelid"},{right_key,zh?"右眼闭合":"Right eyelid"}}) {
                ImGui::BeginDisabled(key.empty());
                float value=edit_.values.contains(key)?edit_.values[key]*100.f:0.f;
                wuwa_live_ui::line(text,12,true);ImGui::SameLine();ImGui::TextDisabled("%.0f%%",value);
                if(wuwa_live_ui::slider(("##"+std::string(text)).c_str(),&value,0.f,100.f)) {
                    if(!split_eyes_){follow_part(edit_.values,Part::eyes);if(has("E_Close"))edit_.values["E_Close"]=0;split_eyes_=true;}
                    edit_.values[key]=value/100.f;edit_.pause_blink=true;choices_[0]=-1;active_key_.clear();send();
                }
                ImGui::EndDisabled();
            }
        }
        ImGui::Separator();
        wuwa_live_ui::line(zh?"细调":"Fine adjustments",12,true);
        sculpt_sliders(zh,part);
        ImGui::PopID();
    }
    void draw_advanced(bool zh) {
        namespace ui=wuwa_live_ui;ImGui::PushID("advanced");
        ui::line(zh?"完整通道":"All channels");ImGui::SameLine();
        {ui::FontScope font(12);char count[96]{};std::snprintf(count,sizeof(count),zh?"当前网格 · %zu 项":"Current mesh · %zu",schema_.channels.size());ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-ImGui::CalcTextSize(count).x);ImGui::TextDisabled("%s",count);}
        ui::muted(zh?"当前网格全部通道 · 未命名项保留原名":"All mesh channels; unnamed channels keep raw names");
        if(cast_model_<0&&ui::check(zh?"暂停自动眨眼":"Pause auto-blink",&edit_.pause_blink))send();
        ImGui::SetNextItemWidth(-1.f);
        if(wuwa_live_ui::input_with_hint("##face_filter",zh?"搜索名称或原始通道":"Search labels or raw channels",search_.data(),search_.size()))channel_page_=0;
        const char* names_zh[]{"全部","眼睑","视线","眉毛","嘴部","特殊","鼻部","脸型","身体形变"};
        const char* names_en[]{"All","Eyelids","Gaze","Brows","Mouth","Special","Nose","Face shape","Body morphs"};
        ImGui::TextDisabled("%s",zh?"部位":"Part");
        float cursor=54;
        for(int i:{0,1,2,3,4,6,7,8,5}){
            const char* text=(zh?names_zh:names_en)[i];const float width=ImGui::CalcTextSize(text).x+18;
            if(cursor+width>ImGui::GetWindowWidth()-12){ImGui::NewLine();cursor=54;}
            ImGui::SameLine(cursor);
            if(ui::filter(("##channel_group_"+std::to_string(i)).c_str(),text,advanced_category_==i)){advanced_category_=i;channel_page_=0;}
            cursor+=width+6;
        }
        std::vector<std::string> channels;
        for(const auto& channel:schema_.channels){
            const auto* text=label(channel);
            if(advanced_category_&&category(channel)!=advanced_category_)continue;
            if(search_[0]&&channel.find(search_.data())==channel.npos&&(!text||std::string_view(text).find(search_.data())==std::string_view::npos))continue;
            channels.push_back(channel);
        }
        if(advanced_category_==1){
            const auto left=eye_channel("E_Close_L",schema_.channels),right=eye_channel("E_Close_R",schema_.channels);
            const auto rank=[&](const std::string& key){return key==left?0:key==right?1:2;};
            std::stable_sort(channels.begin(),channels.end(),[&](const auto& a,const auto& b){return rank(a)<rank(b);});
        }
        channel_page_=(std::min)(channel_page_,channels.empty()?size_t{0}:(channels.size()-1)/5);
        for(size_t i=channel_page_*5;i<(std::min)(channels.size(),channel_page_*5+5);++i){
            const auto& key=channels[i];const char* text=label(key);ImGui::PushID(key.c_str());
            const float row_y=ImGui::GetCursorPosY();
            bool owned=edit_.values.contains(key);
            if(ui::check("##own",&owned)){if(owned)edit_.values[key]=0;else edit_.values.erase(key);active_key_.clear();send();}
            ImGui::SameLine();{ui::FontScope font(14);ImGui::TextUnformatted(zh&&text?text:key.c_str());}ImGui::SameLine(ImGui::GetWindowWidth()-80);
            float value=owned?edit_.values[key]*100:0;ImGui::SetNextItemWidth(64);
            bool changed;
            {ui::FontScope font(13);ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(4,7));changed=ImGui::InputFloat("##number",&value,0,0,"%.1f");ImGui::PopStyleVar();}
            ImGui::SetCursorPosY(row_y+25);ui::muted(key.c_str());
            ImGui::SetCursorPosY(row_y+47);
            changed|=ui::slider("##weight",&value,0,135);
            if(changed){edit_.values[key]=std::clamp(value/100,0.f,1.35f);reset_controls();sync_gaze();active_key_.clear();send();}
            ImGui::SetCursorPosY(row_y+74);ImGui::Separator();ImGui::SetCursorPosY(row_y+83);ImGui::PopID();
        }
        ui::pager("##channel_pages",channel_page_,channels.size(),5,zh);
        ImGui::TextDisabled(zh?"筛选 %zu / 总计 %zu":"Filtered %zu / Total %zu",channels.size(),schema_.channels.size());
        ui::muted(zh?"勾选接管 · 取消勾选交还动作 · 权重 0–135%":"Check to override; uncheck to release · 0–135%");
        ImGui::PopID();
    }

    void draw_profiles(const wuwa_live_state::RuntimeStatus& status,uint32_t language) {
        const bool zh=language==0;
        if(wuwa_live_ui::section("##profiles_branch")){
            wuwa_live_ui::line(zh?"我的组合":"My profiles");
            if(profiles_.empty()){
                ImGui::Dummy(ImVec2(0,12));
                wuwa_live_ui::line(zh?"还没有组合":"No saved profiles",14,true);
                wuwa_live_ui::line(zh?"调整表情后，在下方命名保存":"Adjust an expression, then name and save below",14,true);
                ImGui::Dummy(ImVec2(0,12));
            }
            std::wstring remove;
            for(const auto& name:profiles_){
                const auto utf8=wuwa_live_pose::PoseFiles::utf8(name),key=profile_key(utf8);
                ImGui::PushID(utf8.c_str());
                const float width=ImGui::GetContentRegionAvail().x;
                if(wuwa_live_ui::choice((utf8+"###apply").c_str(),active_key_==key,ImVec2(width-70,36)))select(key,status);
                if(name.find(L'/')==name.npos){
                    ImGui::SameLine();if(ImGui::Button(zh?"删除":"Delete",ImVec2(64,36)))remove=name;
                }
                ImGui::PopID();
            }
            if(!remove.empty()){
                if(files_.remove(remove)){
                    const auto key=profile_key(wuwa_live_pose::PoseFiles::utf8(remove));
                    std::erase(library_.favorites,key);std::erase(library_.recent,key);save_library();profiles_=files_.list();
                    if(active_key_==key)active_key_.clear();
                }else feedback_=zh?"删除失败":"Could not delete profile";
            }
        }wuwa_live_ui::end_section();
    }

public:
    void draw_inline(uint32_t language) {
        cast_model_=-1;cast_slot_=-1;
        const auto status=destination_->read_status();
        sync(destination_->read_face_schema());
        draw_content(language,status,wuwa_live_settings::store.get().enabled&&status.host_ready&&status.in_world&&!status.faulted&&schema_.matches(status));
    }
    static bool has_live_morph(int model,size_t k){
        return model>=0&&model<int(std::size(wuwa_live_preview::shapes))&&
            k<wuwa_live_pose::FaceWeights{}.size()&&wuwa_live_preview::shapes[model][k].count>0;
    }
    bool bind_cast(int slot_session,int model,int role){
        using namespace wuwa_live_pose;
        const bool replace=cast_session_!=slot_session||cast_model_!=model;
        if(replace){
            cast_model_=model;cast_session_=slot_session;
            schema_={};schema_.role=role;
            for(size_t k=0;k<cast_values_.size();++k)
                if(has_live_morph(model,k))schema_.channels.emplace_back(expressions[k]);
            channel_page_=card_page_=0;
            feedback_.clear();name_.fill(0);
        }
        return replace;
    }
    void collect_cast_face(){
        using namespace wuwa_live_pose;
        cast_values_={};
        for(size_t k=0;k<cast_values_.size();++k){
            auto it=edit_.values.find(expressions[k]);
            if(it==edit_.values.end()||!has_live_morph(cast_model_,k))continue;
            float value=std::clamp(it->second*intensity_,0.f,1.35f);
            cast_values_[k]=value>0?value:-1.f;
        }
    }
    void import_cast_face(int session,int model,int role,const std::string& recipe,wuwa_live_pose::FaceWeights& weights){
        bind_cast(session,model,role);
        use_recipe({},role);
        restore_scene(recipe,role);
        collect_cast_face();
        weights=cast_values_;
    }
    void sculpt_sliders(bool zh,Part part){
        namespace ui=wuwa_live_ui;
        struct Pair {const char *cn,*en,*single,*left,*right;};
        static constexpr Pair sliders[]{
            {"闭眼","Close","E_Close","E_Close_L","E_Close_R"},
            {"笑眼","Smile eyes","","E_Smile_L","E_Smile_R"},
            {"睁大","Wide","E_Stare","E_Stare_L","E_Stare_R"},
            {"眯眼","Squint","","E_Squint_L","E_Squint_R"},
            {"提眉","Raise","B_Up_Add","B_Up_Add_L","B_Up_Add_R"},
            {"压眉","Lower","B_Down_Add","B_Down_Add_L","B_Down_Add_R"},
            {"皱眉","Frown","B_Anger","B_Anger_L","B_Anger_R"},
            {"委屈","Sad","B_Sad","B_Sad_L","B_Sad_R"},
            {"嘴角上扬","Smile","","M_Smile_L","M_Smile_R"},
            {"嘴角下压","Downturn","","M_Ennui_L","M_Ennui_R"},
            {"张嘴","Open","M_OpenSmall","",""},
            {"抿嘴","Closed lips","M_Close","",""},
            {"大笑","Laugh","M_Laugh","",""},
            {"鼓腮","Puff","M_Puff","",""},
            {"撅上唇","Upper pout","M_pout_Up","",""},
            {"撅下唇","Lower pout","M_pout_Down","",""},
            {"惊讶","Surprise","M_Scared","",""},
            {"猫嘴","Cat smile","","M_meow_L","M_meow_R"},
            {"圆口","Round","O","",""},
            {"专注","Focus","E_Focus","",""},
            {"怒目","Glare","E_Anger","E_Anger_L","E_Anger_R"},
            {"垂眼","Sad eyes","E_Sad","E_Sad_L","E_Sad_R"},
            {"舒眉","Happy","B_Happy","B_Happy_L","B_Happy_R"},
            {"平眉","Flat","B_Flat","B_Flat_L","B_Flat_R"},
            {"疑惑","Puzzled","","B_Puzzled_L","B_Puzzled_R"}
        };
        auto value=[&](const char* key){
            auto it=edit_.values.find(key);
            return it==edit_.values.end()?0.f:it->second;
        };
        for(const auto& s:sliders){
            if(!belongs(*s.single?s.single:s.left,part))continue;
            bool both=*s.left&&has(s.left)&&has(s.right);
            bool single=*s.single&&has(s.single);
            if(!single&&!both)continue;
            ImGui::PushID(s.en);
            float amount=100.f*(both?(value(s.left)+value(s.right))*.5f:value(s.single));
            if(both&&single)amount=std::max(amount,100.f*value(s.single));
            ImGui::Text("%s   %.0f%%",zh?s.cn:s.en,amount);
            if(ui::slider("##pair",&amount,0,135)){
                if(single)edit_.values[s.single]=both?0.f:amount*.01f;
                if(both)edit_.values[s.left]=edit_.values[s.right]=amount*.01f;
                active_key_.clear();choices_[part_]=-1;send();
            }
            ImGui::PopID();
        }
    }
#ifdef WUWA_EMBEDDED_PREVIEW
#include "WuWaLiveFaceGrid.inl"
#endif
    bool draw_cast(uint32_t language,int slot_session,int model,int role,wuwa_live_pose::FaceWeights& weights,bool studio=false
#ifdef WUWA_EMBEDDED_PREVIEW
        ,wuwa_live_preview::Viewport* preview=nullptr
#endif
        ,int actor_slot=-1
        ){
        using namespace wuwa_live_pose;
        cast_slot_=actor_slot;
        const bool replace=bind_cast(slot_session,model,role);
        if(schema_.channels.empty()){
            ImGui::TextWrapped("%s",language==0?"这套模型没有可用的表情通道":"No expression channels on this model.");
            return false;
        }
        if(replace||weights!=cast_values_){
            use_recipe({},role);
            for(size_t k=0;k<weights.size();++k)
                if(weights[k]!=0)edit_.values[expressions[k]]=std::max(weights[k],0.f);
            sync_gaze();cast_values_=weights;
        }
        wuwa_live_state::RuntimeStatus status;
        status.role_id=role;
        status.face_capabilities=(has("E_Close_L")||has("E_Smile_L")?1:0)|(has("E_Close_R")||has("E_Smile_R")?2:0)
            |(has("B_Puzzled_L")&&has("B_Puzzled_R")?4:0);
        cast_changed_=false;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(replace){built_tab_=-1;picker_tab_=0;}
        const bool has_preview_shapes=model>=0&&model<int(std::size(wuwa_live_preview::shapes));
        if(!preview||!has_preview_shapes||!draw_picker(*preview,language==0))
#endif
            draw_content(language,status,true,studio);
        if(!cast_changed_)return false;
        collect_cast_face();
        if(cast_values_==weights)return false;
        weights=cast_values_;
        return true;
    }
private:
public:
    static void draw_expr_fx_buttons(bool zh,int slot,wuwa_live_state::Bus& bus){
        namespace ui=wuwa_live_ui;
        struct Item {const char *zh,*en,*path;};
        static constexpr Item common_bq[]{
            {"爱心","Heart","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_AiXin.DA_Fx_Group_BiaoQing_AiXin"},
            {"发抖","Tremble","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Fadou.DA_Fx_Group_BiaoQing_Fadou"},
            {"喝彩","Cheer","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Hecai.DA_Fx_Group_BiaoQing_Hecai"},
            {"警觉","Alert","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Jingjue.DA_Fx_Group_BiaoQing_Jingjue"},
            {"流汗","Sweat","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Liuhan.DA_Fx_Group_BiaoQing_Liuhan"},
            {"生气","Angry","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Shengqi.DA_Fx_Group_BiaoQing_Shengqi"},
            {"犯困","Sleep","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Sleep.DA_Fx_Group_BiaoQing_Sleep"},
            {"疑惑","Confused","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_BiaoQing_Yihuo.DA_Fx_Group_BiaoQing_Yihuo"},
        };
        static constexpr Item common_npc[]{
            {"爱心气泡","Heart bubble","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_AiXin.DA_Fx_Group_NPC_AiXin"},
            {"灵感灯泡","Lightbulb","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_Deng.DA_Fx_Group_NPC_Deng"},
            {"感叹号","Exclaim","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_GanTan.DA_Fx_Group_NPC_GanTan"},
            {"惊讶","Surprised","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_JingYa.DA_Fx_Group_NPC_JingYa"},
            {"冷汗","Cold sweat","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_LiuHan.DA_Fx_Group_NPC_LiuHan"},
            {"怒气","Anger vein","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_ShengQi.DA_Fx_Group_NPC_ShengQi"},
            {"思考","Thinking","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_SiKao.DA_Fx_Group_NPC_SiKao"},
            {"问号","Question","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_WenHao.DA_Fx_Group_NPC_WenHao"},
            {"无头绪","Clueless","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_WuTouXu.DA_Fx_Group_NPC_WuTouXu"},
            {"无语","Speechless","/Game/Aki/Effect/EffectGroup/Common/BiaoQing/DA_Fx_Group_NPC_WuYu.DA_Fx_Group_NPC_WuYu"},
        };
        static constexpr Item extra_fx[]{
            {"星光闪烁","Sparkle","/Game/Aki/Effect/EffectGroup/R2T1LuxierMd10011/DA_Fx_Group_Luxier_R1a_sp_Emoj.DA_Fx_Group_Luxier_R1a_sp_Emoj"},
            {"心动光环","Heart ring","/Game/Aki/Effect/EffectGroup/R2T1LuxierMd10011/DA_Fx_Group_Luxier_R1a_sp_Emoj1.DA_Fx_Group_Luxier_R1a_sp_Emoj1"},
            {"惊讶闪光","Shock flash","/Game/Aki/Effect/EffectGroup/R2T1LuoselaMd10011/DA_Fx_Group_S1A3_ZhenJingEmoj01.DA_Fx_Group_S1A3_ZhenJingEmoj01"},
            {"震惊波纹","Shock ripple","/Game/Aki/Effect/EffectGroup/R2T1LuoselaMd10011/DA_Fx_Group_S1A3_ZhenJingEmoj02.DA_Fx_Group_S1A3_ZhenJingEmoj02"},
            {"汗珠水滴","Water drops","/Game/Aki/Effect/EffectGroup/R2T1BulingMd10011/DA_Fx_Group_R1a_Biaoqing_S1a01_01.DA_Fx_Group_R1a_Biaoqing_S1a01_01"},
            {"漫画符号组","Comic icons","/Game/Aki/Effect/EffectGroup/R2T1LuoselaMd10011/DA_Fx_Group_Biaoqing_01.DA_Fx_Group_Biaoqing_01"},
            {"漫画波纹","Comic ripple","/Game/Aki/Effect/EffectGroup/R2T1XigelikaMd10011/DA_Fx_Group_S1A02_Emoji01.DA_Fx_Group_S1A02_Emoji01"},
            {"星辉光晕","Star halo","/Game/Aki/Effect/EffectGroup/R2T1XigelikaMd10011/DA_Fx_Group_S1A02_Emoji02.DA_Fx_Group_S1A02_Emoji02"},
        };
        const std::string prefix="FX|"+std::to_string(slot)+"|";
        auto draw_row=[&](const char* id,std::span<const Item> items,int cols){
            const float gap=6.f;
            const float w=(std::max)(48.f,(ImGui::GetContentRegionAvail().x-gap*(cols-1))/float(cols));
            ImGui::PushID(id);
            for(size_t i=0;i<items.size();++i){
                if(i%size_t(cols))ImGui::SameLine(0,gap);
                ImGui::PushID(static_cast<int>(i));
                if(ImGui::Button(zh?items[i].zh:items[i].en,ImVec2(w,26)))
                    bus.request_face(prefix+items[i].path);
                ImGui::PopID();
            }
            ImGui::PopID();
        };
        ImGui::PushID("expr_fx40_inline");
        ImGui::Spacing();
        const float avail=ImGui::GetContentRegionAvail().x;
        const float stop_w=zh?68.f:56.f;
        ui::line(zh?"头顶表情特效":"Head FX",12,true);
        ImGui::SameLine(std::max(100.f,avail-stop_w+ImGui::GetCursorPosX()));
        if(ImGui::Button(zh?"清除特效":"Clear",ImVec2(stop_w,22)))
            bus.request_face(prefix+"STOP");
        draw_row("bq",common_bq,4);
        draw_row("npc",common_npc,4);
        draw_row("ex",extra_fx,4);
        ImGui::PopID();
    }
private:
    void draw_content(uint32_t language,const wuwa_live_state::RuntimeStatus& status,bool available,bool studio=false){
        const bool zh=language==0;
        ImGui::BeginDisabled(!available);
        if(view_>3)view_=0;
        const char* names_zh[]{"表情库","五官","通道","我的组合"};
        const char* names_en[]{"Presets","Parts","Channels","Profiles"};
        const float width=ImGui::GetContentRegionAvail().x/4;
        const float nav_y=ImGui::GetCursorPosY();
        for(int i=0;i<4;++i){if(i)ImGui::SameLine(0,0);if(wuwa_live_ui::tab(("##face_view_"+std::to_string(i)).c_str(),(zh?names_zh:names_en)[i],view_==i,width)){view_=i;card_page_=0;}}
        ImGui::SetCursorPosY(nav_y+38);ImGui::Separator();ImGui::SetCursorPosY(nav_y+49);
        if(studio){
            const auto cell=(ImGui::GetContentRegionAvail().x-12)/3;
            if(ImGui::Button(zh?"收藏当前":"Save face",ImVec2(cell,26))){
                using Files=wuwa_live_pose::PoseFiles;
                save_profile("Face-"+Files::utf8(Files::timestamp()),zh);
            }
            ImGui::SameLine(0,6);
            if(ImGui::Button(zh?"固定五官":"Hold face",ImVec2(cell,26))){
                for(const auto& name:schema_.channels)
                    if(belongs(name,Part::eyes)||belongs(name,Part::mouth)||belongs(name,Part::brows)||belongs(name,Part::gaze))
                        edit_.values.try_emplace(name,0.f);
                send();
            }
            ImGui::SameLine(0,6);
            if(ImGui::Button(zh?"跟随动作":"Follow",ImVec2(cell,26)))reset();
            if(!feedback_.empty())ImGui::TextWrapped("%s",feedback_.c_str());
        }
        if(view_==0){if(tab_==4)tab_=0;draw_library(status,language);}
        else if(view_==1){if(part_==4)part_=0;if(wuwa_live_ui::section("##part_branch"))draw_parts(zh);wuwa_live_ui::end_section();}
        else if(view_==2){if(wuwa_live_ui::section("##channel_branch"))draw_advanced(zh);wuwa_live_ui::end_section();}
        else{tab_=4;draw_profiles(status,language);}
        wuwa_live_ui::line(zh?"当前表情":"Current expression");ImGui::SameLine();
        const auto current=active_key_.empty()?(zh?"自定义 / 自然":"Custom / Natural"):title(active_key_,language);
        {wuwa_live_ui::FontScope font(12);ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-ImGui::CalcTextSize(current.c_str()).x);ImGui::TextDisabled("%s",current.c_str());}
        float intensity=intensity_*100.f;
        {wuwa_live_ui::FontScope font(13);ImGui::TextDisabled("%s",zh?"整体强度":"Overall intensity");ImGui::SameLine(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-40);
        ImGui::TextDisabled("%.0f%%",intensity);
        }
        if(wuwa_live_ui::slider("##face_intensity",&intensity,0,130)){intensity_=intensity/100;send();}
        const float save_width=ImGui::CalcTextSize(zh?"保存组合":"Save profile").x+20;
        ImGui::SetNextItemWidth((std::max)(100.f,ImGui::GetContentRegionAvail().x-save_width-6));
        wuwa_live_ui::input_with_hint("##face_name",zh?"保存当前表情组合":"Name the current expression",name_.data(),name_.size());ImGui::SameLine();
        if(ImGui::Button(zh?"保存组合":"Save profile",ImVec2(save_width,32)))save_profile(name_.data(),zh);
        if(cast_model_<0){if(ImGui::Button(zh?"恢复自然":"Restore natural"))reset();ImGui::SameLine();}
        if(!studio&&ImGui::Button(zh?"跟随动作":"Follow animation"))reset();
        if(!studio&&!feedback_.empty())ImGui::TextWrapped("%s",feedback_.c_str());
        if(cast_model_<0)draw_expr_fx_buttons(zh,-1,*destination_);
        ImGui::EndDisabled();
    }

#endif
};

inline Editor editor;
inline std::array<Editor, 4> cast_editors;
inline std::array<Editor, 3> guest_editors;
inline Editor& guest_editor = guest_editors[0];
} // namespace wuwa_live_face
