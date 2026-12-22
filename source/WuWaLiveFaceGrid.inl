// The grid uses the same weights for the thumbnail, temporary preview and applied face.
int picker_tab_=0, built_tab_=-1;
using Weights=wuwa_live_pose::FaceWeights;
struct Tile { const char* zh; const char* en; Weights weights; };
std::array<Tile,wuwa_live_preview::portrait_slots> tiles_{};
int tile_count_=0;
Weights built_from_{};

void build_tiles(){
    static constexpr Choice eyes[]{
        {"自然","Natural",""},
        {"笑眼","Smile","E_Smile_L=0.94,E_Smile_R=0.94,B_Happy=0.35"},
        {"眨眼","Wink","E_Close_L=1,B_Cheerful=0.25"},
        {"委屈","Sad","B_Sad=0.95,E_Sad=0.6,Pupil_Down=0.09"},
        {"生气","Angry","E_Anger=0.75,B_Anger=0.9"},
        {"闭眼","Closed","E_Close=1"},
        {"睁大","Wide","E_Stare=0.82,B_Up_Add=0.3"},
        {"右眨眼","R wink","E_Close_R=1,B_Cheerful=0.25"}
    };
    static constexpr Choice lips[]{
        {"自然","Natural",""},
        {"浅笑","Smile","M_Smile_L=0.85,M_Smile_R=0.74"},
        {"露齿笑","Grin","M_ScaredTooth=0.42,M_Smile_L=0.71,M_Smile_R=0.71,UTooth=0.27","M_ScaredTooth"},
        {"咬牙","Clench","M_ScaredTooth=0.87","M_ScaredTooth"},
        {"开怀笑","Laugh","M_Laugh=0.78,M_Smile_L=0.59,M_Smile_R=0.59","M_Laugh"},
        {"小圆口","O","M_O=0.53","M_O"},
        {"鼓腮","Puff","M_Puff=0.95,M_pout_Up=0.4,M_pout_Down=0.45","M_Puff"},
        {"撇嘴","Frown","M_Ennui_L=0.8,M_Ennui_R=0.8"},
        {"微张","Parted","M_OpenSmall=0.62","M_OpenSmall"},
        {"抿嘴","Pressed","M_Close=0.62","M_Close"},
        {"噘嘴","Pout","M_pout_Up=0.7,M_pout_Down=0.7,P_M_Forward=0.18","M_pout_Up"},
        {"上齿","Teeth","UTooth=0.65,M_OpenSmall=0.23","UTooth"}
    };
    struct Mix {const char* zh;const char* en;int eye,lip;};
    static constexpr Mix quick[]{
        {"自然","Natural",0,0},{"轻轻一笑","Smile",0,1},{"露齿笑","Grin",0,2},{"笑弯了眼","Joy",1,4},
        {"俏皮眨眼","Wink",2,1},{"强颜欢笑","Bittersweet",3,1},{"委屈","Sad",3,7},{"咬牙","Clench",4,3},
        {"惊讶","Surprise",6,5},{"眨眼大笑","Wink laugh",2,4},{"不满","Annoyed",4,7},{"生气鼓腮","Puff",4,6}
    };
    tile_count_=0;
    auto tile=[&](const char* zh,const char* en,int eye,int lip){
        if(lip>=0&&lips[lip].required&&!has(lips[lip].required))return;
        if(eye==2&&!has("E_Close_L")){
            zh=lip==4?"眯眼大笑":"左眯眼";en=lip==4?"Squint laugh":"Left squint";
        }else if(eye==7&&!has("E_Close_R")){
            zh="右眯眼";en="Right squint";
        }
        auto& item=tiles_[tile_count_++];
        item={zh,en,cast_values_};
        std::map<std::string,float> map;
        if(eye>=0){
            neutral_part(map,schema_.channels,Part::eyes);
            neutral_part(map,schema_.channels,Part::brows);
            neutral_part(map,schema_.channels,Part::gaze);
            merge_recipe(map,eyes[eye].recipe,1,schema_.channels);
        }
        if(lip>=0){
            neutral_part(map,schema_.channels,Part::mouth);
            merge_recipe(map,lips[lip].recipe,1,schema_.channels);
        }
        for(size_t k=0;k<item.weights.size();++k){
            const auto it=map.find(wuwa_live_pose::expressions[k]);
            if(it!=map.end())item.weights[k]=it->second>0?it->second:-1.f;
        }
    };
    if(picker_tab_==0)for(auto& m:quick)tile(m.zh,m.en,m.eye,m.lip);
    if(picker_tab_==1)for(int i=0;i<int(std::size(eyes));++i)tile(eyes[i].zh,eyes[i].en,i,-1);
    if(picker_tab_==2)for(int i=0;i<int(std::size(lips));++i)tile(lips[i].zh,lips[i].en,-1,i);
    built_tab_=picker_tab_;built_from_=cast_values_;
}

bool draw_picker(wuwa_live_preview::Viewport& preview,bool zh){
    if(preview.faceTab>=0){picker_tab_=preview.faceTab;preview.faceTab=-1;}
    const char* labels[]{"快捷表情","眉眼","嘴型","完整工具","Quick","Eyes","Mouth","All tools"};
    const float width=ImGui::GetContentRegionAvail().x;
    const float top=ImGui::GetCursorPosY();
    for(int i=0;i<4;++i){
        if(i)ImGui::SameLine(0,0);
        ImGui::PushID(i);
        if(wuwa_live_ui::tab("##pick",labels[i+(zh?0:4)],picker_tab_==i,width/4))picker_tab_=i;
        ImGui::PopID();
    }
    ImGui::SetCursorPosY(top+38);
    if(picker_tab_==3)return false;
    if(built_tab_!=picker_tab_||built_from_!=cast_values_)build_tiles();
    const float cell=(width-18)/4;
    const float room=ImGui::GetContentRegionAvail().y;
    const float side=std::min({100.f,cell,std::max(50.f,(room-220.f)/3.f)});
    const float y0=ImGui::GetCursorPosY(),x0=ImGui::GetCursorPosX();
    int selected=-1;
    for(int i=0;i<tile_count_;++i){
        auto& tile=tiles_[i];
        ImGui::SetCursorPos({x0+(i%4)*(cell+6),y0+(i/4)*(side+32)});
        const auto pos=ImGui::GetCursorScreenPos();
        ImGui::PushID(i);
        ImGui::InvisibleButton("##face_tile",{cell,side+26});
        if(ImGui::IsItemActivated())selected=i;
        const bool hover=ImGui::IsItemHovered();
        const bool active=tile.weights==cast_values_;
        auto* draw=ImGui::GetWindowDrawList();
        const ImVec2 end(pos.x+cell,pos.y+side+26);
        draw->AddRectFilled(pos,end,active?IM_COL32(28,98,112,255):hover?IM_COL32(30,79,97,255):IM_COL32(36,47,63,255),5);
        if(ImGui::IsItemVisible()){
            auto id=preview.portrait(i,tile.weights);
            if(id)draw->AddImage(ImTextureRef(id),{pos.x+(cell-side)/2,pos.y},{pos.x+(cell+side)/2,pos.y+side});
        }
        if(active)draw->AddRect(pos,end,IM_COL32(104,220,233,255),5,0,2.f);
        wuwa_live_ui::FontScope small(13);
        const char* label=zh?tile.zh:tile.en;
        draw->AddText({pos.x+(cell-ImGui::CalcTextSize(label).x)*.5f,pos.y+side+4},IM_COL32_WHITE,label);
        ImGui::PopID();
    }
    ImGui::SetCursorPos({x0,y0+((tile_count_+3)/4)*(side+32)});
    if(selected>=0){
        edit_.values.clear();
        const auto& weights=tiles_[selected].weights;
        for(size_t k=0;k<weights.size();++k)if(weights[k]!=0)
            edit_.values[wuwa_live_pose::expressions[k]]=std::max(0.f,weights[k]);
        intensity_=1;active_key_.clear();reset_controls();sync_gaze();send();
    }
    wuwa_live_ui::muted(zh?"点击应用 · 点脸切换部位":"Click to apply · Tap face to switch");
    const float third=(width-12)/3;
    ImGui::Button(zh?"按住看原样":"Hold original",{third,28});
    if(ImGui::IsItemActive()){preview.audition=true;preview.trialFace={};}
    ImGui::SameLine(0,6);
    if(ImGui::Button(zh?"跟随动作":"Follow",{third,28}))reset();
    ImGui::SameLine(0,6);
    if(ImGui::Button(zh?"收藏当前":"Save face",{third,28})){
        using Files=wuwa_live_pose::PoseFiles;
        save_profile("Face-"+Files::utf8(Files::timestamp()),zh);
    }
    if(!feedback_.empty())ImGui::TextWrapped("%s",feedback_.c_str());
    return true;
}
