    wuwa_live_duo::ActorStage parked_;
    int pair_other_=-1;
    void studio_page(int page){
        static constexpr int player_pages[]{1,2,5,4,3,0};
        if(page==6&&duo_mode_)page=5;
        if(page==6)enter_mmd();
        else close_project_side_pane();
        cast_page_=page;
        duo_page_=page==6?0:player_pages[page];
        partner_picker_open_=false;
        partner_filter_.fill(0);partner_picker_page_=0;
        if(page==3){
            auto& desk=wuwa_live_duo::desk;
            if(duo_mode_)scenes_=desk.files.list();
            else captures_=desk.captures.list();
            scene_message_.clear();capture_result_.clear();
        }
        if(page==4){
            wuwa_live_face::editor.refresh_profiles();
        }
    }
    // The two native timelines must never own the same stage simultaneously.
    void participation(bool player){
        auto& d=wuwa_live_duo::desk;
        {
            std::scoped_lock lock(d.mutex);
            if(player){
                if(d.stage.active()){
                    parked_=d.stage;
                    d.stage.clear();
                }
            }else{
                if(d.scene.hand&&d.enabled)return;
                if(d.enabled){d.enabled=false;d.update(true);}
                if(parked_.active()){
                    d.stage.resume_cast(parked_);
                    parked_={};
                }
            }
        }
        actor_mode_=!player;duo_mode_=player;
        stage_expanded_=cast_large_=false;
        studio_page(cast_page_);
    }
    void pose_partners(){
        auto& d=wuwa_live_duo::desk;
        std::scoped_lock lock(d.mutex);
        if(d.scene.hand||parked_.active()||d.stage.active())return;
        if(d.enabled){d.enabled=false;d.update(true);}
        for(int slot=0;slot<wuwa_live_duo::max_guests;++slot){
            if(!d.scene.slot_active(slot)||!wuwa_live_duo::owns_model(d.scene.slot_model(slot)))continue;
            const int model=d.scene.slot_model(slot);
            d.stage.assign(slot,model);
            auto& a=d.stage.actors[slot];
            const auto& track=d.scene.slot_track(slot);
            a.side=std::clamp(d.scene.slot_side(slot),-500.f,500.f);
            a.forward=std::clamp(d.scene.slot_forward(slot),-500.f,500.f);
            a.height=std::clamp(d.scene.slot_height(slot),-200.f,300.f);
            a.yaw=wuwa_live_duo::wrap_degrees(d.scene.slot_yaw(slot));
            const auto* motion=wuwa_live_catalog::catalog.find_by_id(track.action);
            if(motion&&!wuwa_live_duo::studio_command(wuwa_live_duo::roles[model],motion).empty())a.action=track.action;
            if(track.rate==.25f||track.rate==.5f)a.rate=track.rate;
            // Adapt the saved recipe using the exact model channels, never the player's bus.
            auto& editor=wuwa_live_face::cast_editors[slot];
            editor.import_cast_face(a.session,model,wuwa_live_duo::roles[model].id,track.face,a.offsets.face);
            d.stage.seek_pose(slot,a.action.empty()?0.f:track.time,0);
        }
        select_cast(std::max(0,selected_actor_),false);
        actor_mode_=true;duo_mode_=false;partner_picker_open_=false;
    }
    #include "WuWaLiveMmdPanel.inl"
    void draw_free_pair(wuwa_live_duo::ActorStage& snapshot,int i,float width,bool zh){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& d=duo::desk;
        if(snapshot.hand&&snapshot.kind==duo::Duet){
            if(ui::choice(zh?"正在播放 · 打开 MMD":"Open MMD player",true,{width,34}))studio_page(6);
            return;
        }
        if(snapshot.hand){i=snapshot.lead;pair_other_=snapshot.reply;}
        const auto& a=snapshot.actors[i];
        constexpr int N=duo::ActorStage::max_actors;
        if(pair_other_==i||pair_other_<0||pair_other_>=N||snapshot.actors[pair_other_].model<0){
            pair_other_=-1;
            for(int k=0;k<N;++k)if(k!=i&&snapshot.actors[k].model>=0){pair_other_=k;break;}
        }
        if(pair_other_<0){ui::muted(zh?"请再添加一名自由演员":"Add one more actor.");return;}
        const auto& lead=duo::roles[a.model];
        ImGui::Text(zh?"主动方 %d · %s   →   选择回应方":"Lead %d · %s   →   Partner",i+1,zh?lead.zh:lead.en);
        int n=0;
        for(int k=0;k<N;++k)if(k!=i&&snapshot.actors[k].model>=0)++n;
        ImGui::BeginDisabled(snapshot.hand!=0);
        bool first=true;
        for(int k=0;k<N;++k)if(k!=i&&snapshot.actors[k].model>=0){
            if(!first)ImGui::SameLine(0,6);
            first=false;
            const auto& role=duo::roles[snapshot.actors[k].model];
            auto name=std::to_string(k+1)+" · "+(zh?role.zh:role.en);
            if(ui::choice(name.c_str(),k==pair_other_,{(width-6*(n-1))/n,26}))pair_other_=k;
        }
        ImGui::EndDisabled();
        const int j=pair_other_;
        const auto& b=snapshot.actors[j];
        const float cell=(width-12)/3;
        const char* names[]{"轻牵手","拥抱","公主抱","背人","背后拥抱","摸头","击掌","双人托举","探戈下腰","走近握手","手势交谈"};
        const char* english[]{"Hold hands","Hug","Bridal carry","Piggyback","Back hug","Head pat","High five","Partner lift","Tango dip","Handshake","Conversation"};
        const auto title=zh?names:english;
        auto update=[&](auto fn){
            std::scoped_lock lock(d.mutex);
            if(!d.enabled&&d.stage.actors[i].revision==a.revision&&d.stage.actors[j].revision==b.revision)fn(d.stage);
        };
        ImGui::BeginDisabled(!a.visible||!b.visible);
        for(int k=0;k<int(std::size(names));++k){
            if(k%3)ImGui::SameLine(0,6);
            if(ui::choice(title[k],snapshot.hand&&snapshot.kind==k,{cell,29}))
                update([&](auto& st){st.play_pair(i,j,k);});
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"MMD 播放器":"MMD",false,{cell,29}))studio_page(6);
        if(snapshot.queued>=0)ImGui::Text(zh?"收势后接 · %s":"Next · %s",title[snapshot.queued]);
        else if(!snapshot.pair_error.empty())ui::muted(zh?"动作中止，请检查演员骨架、身高差和站位范围":"Check rig, height difference and stage bounds.");
        float tempo=snapshot.tempo;
        ImGui::Text(zh?"速度 %.2fx":"Rate %.2fx",tempo);ImGui::SameLine(110);
        if(ui::slider("##pairtempo",&tempo,.35f,1.6f,width-114))
            update([&](auto& st){st.tempo=tempo;if(st.hand)st.publish(i);});
        if(snapshot.hand){
            ImGui::BeginDisabled(snapshot.hand==3);
            if(ui::choice(snapshot.hand==2?(zh?"继续":"Resume"):(zh?"暂停":"Pause"),snapshot.hand==2,{(width-6)/2,28}))
                update([&](auto& st){st.hand=st.hand==2?1:2;st.publish(i);});
            ImGui::EndDisabled();
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"结束互动":"End",false,{(width-6)/2,28}))
                update([&](auto& st){st.hand=3;st.queued=-1;st.publish(i);});
        }
        auto& view=duo::interaction_view;
        if(view.available.load()){
            const char* lens[]{zh?"原镜头":"Normal",zh?"主动方视角":"Lead POV",zh?"回应方视角":"Partner POV"};
            for(int side=0;side<3;++side){
                if(side)ImGui::SameLine(0,6);
                if(ui::choice(lens[side],view.choice.load()==side,{cell,28})){view.choice.store(side);}
            }
            if(snapshot.hand&&view.choice.load()&&!view.applied.load())ui::muted(zh?"等待视角，请确认相机第一人称功能已启用":"Waiting for camera. Enable first person in WuWaCamera.");
        }
        if(!snapshot.hand){
            const char* labels[]{zh?"面对面":"Face each other",zh?"并肩":"Side by side",zh?"背靠背":"Back to back"};
            for(int k=0;k<3;++k){
                if(k)ImGui::SameLine(0,6);
                if(ui::choice(labels[k],false,{cell,28})){
                    const float yaw=(a.yaw+(k==1?90.f:k==2?180.f:0.f))*wuwa_live_pose::radians;
                    const float gap=k==0?85.f:k==1?58.f:43.f;
                    const float dx=gap*std::sin(yaw),dy=gap*std::cos(yaw);
                    auto& other=snapshot.actors[j];
                    other.side=a.side+dx;other.forward=a.forward+dy;
                    other.yaw=duo::wrap_degrees(a.yaw+(k==1?0.f:180.f));
                    snapshot.transform((1<<i)|(1<<j),0,0,0,0);
                    update([&](auto& st){st.apply_positions(snapshot);});
                }
            }
        }
    }
#ifdef WUWA_EMBEDDED_PREVIEW
    // Same S_* names drive different geometry on other outfits. Match the audited LOD0 range.
    bool tongue_shape(int model,wuwa_live_pose::JointOffsets& values,bool zh,bool& active){
        using namespace wuwa_live_pose;
        struct Binding { int model; const char* name; int vertices; };
        static constexpr Binding bindings[]{
            {18,"S_14",537},{22,"S_09",539},{24,"S_08",440},
            {39,"S_32",295},{46,"S_04",548},{69,"S_03",637},{71,"S_03",927}
        };
        for(const auto& binding:bindings){
            if(binding.model!=model)continue;
            const auto& shapes=wuwa_live_preview::shapes[model];
            size_t tongue=0,mouth=0;
            while(tongue<values.face.size()&&std::string_view(expressions[tongue])!=binding.name)++tongue;
            while(mouth<values.face.size()&&std::string_view(expressions[mouth])!="M_O")++mouth;
            if(tongue==values.face.size()||shapes[tongue].count!=binding.vertices||
               mouth==values.face.size()||!shapes[mouth].count)return false;
            float& weight=values.face[tongue];
            active=weight>0;
            const float width=ImGui::GetContentRegionAvail().x;
            if(wuwa_live_ui::choice(zh?(active?"收回舌头":"吐舌 · 形变试验"):
                    (active?"Retract tongue":"Tongue · experimental"),active,ImVec2(width,27))){
                weight=active?0.f:1.f;
                return true;
            }
            if(!active){
                wuwa_live_ui::muted(model==39?(zh?"配合张口查看舌尖":"Open mouth to reveal tip"):
                    (zh?"会带动嘴唇或牙齿":"Also moves lips or teeth"));
                return false;
            }
            const float half=(width-6)*.5f;
            ImGui::SetNextItemWidth(half);
            bool changed=ImGui::SliderFloat("##tongue_shape",&weight,.01f,1.f,zh?"伸出 %.2f":"Reach %.2f",ImGuiSliderFlags_NoInput);
            ImGui::SameLine(0,6);
            ImGui::SetNextItemWidth(half);
            float gap=std::max(0.f,values.face[mouth]);
            if(ImGui::SliderFloat("##tongue_gap",&gap,0.f,1.f,zh?"张口 %.2f":"Open %.2f",ImGuiSliderFlags_NoInput)){
                values.face[mouth]=gap;
                changed=true;
            }
            return changed;
        }
        return false;
    }
#include "WuWaLiveTongueCanvas.inl"
#if __has_include("WuWaLiveOral.hpp")
    bool vertex_tongue(int model,wuwa_live_pose::JointOffsets& values,bool zh){
        using namespace wuwa_live_pose;
        if(model<0||model==23||model>=int(std::size(wuwa_live_preview::oralRanges))||
           model>=int(std::size(wuwa_live_preview::oralModels))||!wuwa_live_preview::oralRanges[model].count)return false;
        size_t mouth=0;
        while(mouth<values.face.size()&&std::string_view(expressions[mouth])!="M_O")++mouth;
        if(mouth==values.face.size()||!wuwa_live_preview::shapes[model][mouth].count)return false;
        auto& t=values.tongue;
        const float width=ImGui::GetContentRegionAvail().x;
        if(wuwa_live_ui::choice(zh?(t[0]?"收回舌头":"吐舌 · 独立调节"):(t[0]?"Retract tongue":"Tongue · independent"),
                                t[0]!=0,ImVec2(width,27))){
            if(t[0])t={};
            else{
                t={85,12};
                if(values.face[mouth]<=0)values.face[mouth]=.72f;
            }
            return true;
        }
        if(!t[0])return false;
        const float third=(width-12)/3;
        ImGui::SetNextItemWidth(third);
        bool changed=ImGui::SliderInt("##vertex_reach",&t[0],1,100,zh?"伸出 %d":"Reach %d",ImGuiSliderFlags_NoInput);
        ImGui::SameLine(0,6);ImGui::SetNextItemWidth(third);
        changed|=ImGui::SliderInt("##vertex_curl",&t[1],-100,100,zh?"舌尖 %d":"Tip %d",ImGuiSliderFlags_NoInput);
        ImGui::SameLine(0,6);ImGui::SetNextItemWidth(third);
        float gap=std::max(0.f,values.face[mouth]);
        if(ImGui::SliderFloat("##vertex_open",&gap,0.f,1.f,zh?"张口 %.2f":"Open %.2f",ImGuiSliderFlags_NoInput)){
            values.face[mouth]=gap;
            changed=true;
        }
        if(ImGui::TreeNodeEx("##tongue_detail",ImGuiTreeNodeFlags_SpanAvailWidth,"%s",zh?"舌形精调":"Tongue shape")){
            if(ImGui::IsItemToggledOpen())ImGui::SetScrollHereY(.05f);
            const float inner=ImGui::GetContentRegionAvail().x;
            const float cell=(inner-12)/3;
            if(wuwa_live_ui::choice(zh?"卷舌":"Roll",false,ImVec2(cell,26))){
                t[1]=50;t[2]=0;t[3]=10;t[4]=90;changed=true;
            }
            ImGui::SameLine(0,6);
            if(wuwa_live_ui::choice(zh?"上翘":"Lift",false,ImVec2(cell,26))){
                t[1]=85;t[2]=0;t[3]=-20;t[4]=10;changed=true;
            }
            ImGui::SameLine(0,6);
            if(wuwa_live_ui::choice(zh?"复位舌形":"Reset",false,ImVec2(cell,26))){
                t[1]=12;t[2]=t[3]=t[4]=0;changed=true;
            }
            const char* tabs[]={zh?"正面":"Front",zh?"侧面":"Side",zh?"滑条":"Sliders"};
            for(int tab=0;tab<3;++tab){
                if(tab)ImGui::SameLine(0,6);
                if(wuwa_live_ui::choice(tabs[tab],tongue_view_==tab,ImVec2(cell,24)))tongue_view_=tab;
            }
            if(tongue_view_!=2)changed|=tongue_canvas(model,t,gap,zh);
            else{
                ImGui::SetNextItemWidth(inner);
                changed|=ImGui::SliderInt("##tongue_side",&t[2],-100,100,zh?"左右摆动  %+d":"Side  %+d",ImGuiSliderFlags_NoInput);
                ImGui::SetNextItemWidth(inner);
                changed|=ImGui::SliderInt("##tongue_arch",&t[3],-100,100,zh?"舌面拱起  %+d":"Arch  %+d",ImGuiSliderFlags_NoInput);
                ImGui::SetNextItemWidth(inner);
                changed|=ImGui::SliderInt("##tongue_roll",&t[4],-100,100,zh?"两侧卷起  %+d":"Edge roll  %+d",ImGuiSliderFlags_NoInput);
            }
            ImGui::TreePop();
        }
        return changed;
    }
#else
    bool vertex_tongue(int,wuwa_live_pose::JointOffsets&,bool){return false;}
#endif
    // Only the verified head-local rig has five independently weighted tongue bones.
    // Local +X is up and -Y points out of the mouth. Distant LODs omit their weights.
    bool tongue_controls(int model,wuwa_live_pose::JointOffsets& values,bool expressionChanged,bool zh){
        using namespace wuwa_live_pose;
        if(!viewport_.request||viewport_.request->model!=model)return false;
        if(values.tongue[0])return vertex_tongue(model,values,zh);
        if(model!=33){
            bool active=false;
            if(tongue_shape(model,values,zh,active))return true;
            if(active)return false;
            return vertex_tongue(model,values,zh);
        }
        const auto& rig=detail_rigs[model];
        constexpr const char* tongueNames[]{"Bone_Tongue001","Bone_Tongue002","Bone_Tongue003","Bone_Tongue004","Bone_Tongue005"};
        constexpr V3 shifts[]{{.08f,-.04f,0},{.21f,-.23f,0},{.42f,-.47f,0},{.62f,-.84f,0},{.69f,-1.23f,0}};
        int ids[5]{},present=0;
        float reach=1.f,curl=0.f;
        auto shift=[&](int i){
            V3 v=shifts[i];
            v.y*=reach;
            v.x+=curl*(i==4?.29f:i==3?.11f:0.f);
            return v;
        };
        bool preset=true;
        for(int i=0;i<5;++i){
            int j=rig.start;
            while(j<rig.end&&std::string_view(details[j].name)!=tongueNames[i])++j;
            if(j==rig.end)return false;
            ids[i]=details[j].index;
            int at=values.find(ids[i]);
            if(at>=0){
                ++present;
                const auto& change=values.changes[at];
                if(i==0)reach=change.shift.y/shifts[0].y;
                if(i==3)curl=(change.shift.x-shifts[3].x)/.11f;
                if(adjusted(change.rotation)||length(change.shift-shift(i))>.001f)preset=false;
            }
        }
        if(present!=5||reach<.449f||reach>1.401f||std::abs(curl)>1.001f)preset=false;
        const bool custom=present&&!preset;
        const bool full=!preset&&values.used+5>int(values.changes.size());
        ImGui::BeginDisabled(custom||full);
        const bool click=wuwa_live_ui::choice(zh?(preset?"收回舌头":"吐舌 · 近景试验"):(preset?"Retract tongue":"Tongue · close range"),preset,
            ImVec2(ImGui::GetContentRegionAvail().x,27));
        ImGui::EndDisabled();
        if(custom||full)wuwa_live_ui::muted(zh?"请先清除舌骨手调或腾出 5 个骨骼位":"Clear tongue edits or free 5 bone slots");
        bool tuned=false;
        if(preset){
            const float half=(ImGui::GetContentRegionAvail().x-6)*.5f;
            ImGui::SetNextItemWidth(half);
            tuned=ImGui::SliderFloat("##tongue_reach",&reach,.45f,1.4f,zh?"伸出 %.2f":"Reach %.2f",ImGuiSliderFlags_NoInput);
            ImGui::SameLine(0,6);
            ImGui::SetNextItemWidth(half);
            tuned|=ImGui::SliderFloat("##tongue_tip",&curl,-1.f,1.f,zh?"舌尖 %.2f":"Tip %.2f",ImGuiSliderFlags_NoInput);
        }else if(!custom&&!full)wuwa_live_ui::muted(zh?"舌头仅看游戏近景 · 用素材库保存":"Game close-up only · save as pose");
        size_t mouth=0;
        while(mouth<values.face.size()&&std::string_view(expressions[mouth])!="M_O")++mouth;
        if(mouth==values.face.size())return false;
        if(!click&&!present&&vertex_tongue(model,values,zh))return true;
        if(!click&&!tuned&&!(preset&&expressionChanged&&values.face[mouth]!=1.f))return false;
        for(int i=0;i<5;++i)modify_detail(values,{ids[i],{},preset&&!tuned?V3{}:shift(i)});
        if(tuned)return true;
        if(!preset){
            for(size_t k=0;k<values.face.size();++k)
                if(wuwa_live_face::belongs(expressions[k],wuwa_live_face::Part::mouth)&&wuwa_live_preview::shapes[model][k].count)
                    values.face[k]=-1.f;
            values.face[mouth]=1;
        }else if(click&&values.face[mouth]==1.f)values.face[mouth]=0;
        return true;
    }
#endif
    void face_material_controls(const wuwa_live_duo::ActorStage::Actor& actor,int i,bool zh){
        namespace ui=wuwa_live_ui;
        int mask=actor.face_effects;
        int length=actor.trail_length;
        bool motion=actor.trail_motion;
        if(actor.model!=23){
            const float w=(ImGui::GetContentRegionAvail().x-12)/3;
            if(mask&4){
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(3,1));
                ImGui::SetNextItemWidth(w*2);
                ImGui::SliderInt("##length",&length,5,100,zh?"泪痕长度 %d%%":"Length %d%%",ImGuiSliderFlags_AlwaysClamp);
                ImGui::SameLine(0,6);
                ImGui::Checkbox(zh?"动态":"Animate",&motion);
                ImGui::PopStyleVar();
            }else ui::line(zh?"面部效果":"Face effects");
            if(ui::choice(zh?"脸红":"Blush",(mask&1)!=0,ImVec2(w,28)))mask^=1;
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"含泪":"Watery eyes",(mask&2)!=0,ImVec2(w,28)))mask^=2;
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"泪痕":"Tear trails",(mask&4)!=0,ImVec2(w,28)))mask^=4;
        }
        wuwa_live_face::Editor::draw_expr_fx_buttons(zh,i,wuwa_live_state::bus);
        if(actor.model==23||(mask==actor.face_effects&&length==actor.trail_length&&motion==actor.trail_motion))return;
        auto& d=wuwa_live_duo::desk;
        std::scoped_lock lock(d.mutex);
        auto& current=d.stage.actors[i];
        if(d.enabled||current.session!=actor.session||current.revision!=actor.revision)return;
        current.face_effects=mask;
        current.trail_length=length;
        current.trail_motion=motion;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(current.preview&&auto_save_)save_pending_=true;
#endif
        d.stage.publish(i);
    }
    void draw_free_face(const wuwa_live_duo::ActorStage::Actor& a,int i,uint32_t lang,bool large){
        namespace ui=wuwa_live_ui;
#ifdef WUWA_EMBEDDED_PREVIEW
        const bool zh=lang==0;
        if(!large){
            if(ui::choice(zh?"3D 面部特写 · 定格":"3D close-up · Freeze",false,ImVec2(ImGui::GetContentRegionAvail().x,28))){
                bone_part_=0;toggle_preview(i,a.session);
                if(viewport_.open){detail_group(0);viewport_.zoom=6.2f;}
            }
        }
#else
        (void)large;
#endif
        auto adjusted=a.offsets;
        ImGui::PushID(i);
        bool changed=wuwa_live_face::cast_editors[i].draw_cast(lang,a.session,a.model,wuwa_live_duo::roles[a.model].id,adjusted.face,large
#ifdef WUWA_EMBEDDED_PREVIEW
            ,large?&viewport_:nullptr
#endif
            ,i);
#ifdef WUWA_EMBEDDED_PREVIEW
        if(large)changed|=tongue_controls(a.model,adjusted,changed,lang==0);
#endif
        face_material_controls(a,i,lang==0);
        ImGui::PopID();
        if(!changed)return;
        auto& d=wuwa_live_duo::desk;
        std::scoped_lock lock(d.mutex);
        auto& current=d.stage.actors[i];
        if(d.enabled||current.revision!=a.revision||current.session!=a.session)return;
        current.offsets=adjusted;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(large&&auto_save_)save_pending_=true;
#endif
        d.stage.publish(i);
    }
#ifdef WUWA_EMBEDDED_PREVIEW
    void draw_face_view(const wuwa_live_duo::ActorStage::Actor& a,uint32_t lang){
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        if(ui::choice(zh?"收起特写":"Back",true,ImVec2(96,30))){toggle_preview(actor_selection_,a.session);return;}
        ImGui::SameLine();
        if(ui::choice(zh?"正面":"Front",false,ImVec2(72,30))){detail_group(0);viewport_.zoom=6.2f;}
        ImGui::SameLine();
        editor_size(zh);
        ImGui::SameLine();save_button(zh);
        file_tools(a,actor_selection_,zh,false);
        ImGui::SameLine();
        ui::muted(zh?"左拖环绕 · 滚轮缩放 · 右拖平移":"Drag to orbit · Wheel zoom · Right drag to pan");
        auto values=a.offsets;
        float width=ImGui::GetContentRegionAvail().x;
        float panel=std::clamp(width*.43f,390.f,510.f);
        preview_map(values,width-panel-12,zh,a.rig_failed);
        ImGui::SameLine(0,12);
        ImGui::BeginChild("##closeup",ImVec2(panel,0));
        if(saves_open_)draw_saves(a,actor_selection_,zh);
        else {
            draw_free_face(a,actor_selection_,lang,true);
            if(!capture_result_.empty())ImGui::TextWrapped("%s",capture_result_.c_str());
        }
        ImGui::EndChild();
    }
#endif
