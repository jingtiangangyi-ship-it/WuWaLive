    std::array<char,80> partner_filter_{};
    int duo_page_=0; // 0=互动, 1=站位, 2=动作, 3=表情, 4=场景
    std::array<int,wuwa_live_duo::max_guests> editor_sessions_{-1,-1,-1};
    int selected_actor_=0; // -1=player, 0=partner 1, 1=partner 2, 2=partner 3
    int stage_slot_=0; // active companion being placed on 2D stage (0..2)
    int picker_slot_=0; // which companion slot the avatar grid picker is choosing for (0..2)
    bool partner_picker_open_=false;
    size_t partner_picker_page_=0;
    bool stage_expanded_=false; // true = large 760px logical precision 2D stage window
    int stage_zoom_=0; // 0=1x (±3.6m), 1=2x (±1.8m), 2=4x (±0.9m)
    int stage_grid_snap_=0; // 0=free, 1=5cm, 2=10cm
    bool stage_exact_open_=false;
    int stage_drag_mode_=0; // 0=none, 1=move XY, 2=rotate yaw
    int stage_drag_slot_=0;
    ULONGLONG stage_last_push_ms_=0;
    bool stage_drag_has_pending_=false;
    float stage_pending_side_=0.f,stage_pending_fwd_=0.f,stage_pending_yaw_=0.f;
    ImVec2 stage_drag_origin_{};
    float stage_drag_side_=0.f,stage_drag_fwd_=0.f;
    bool stage_drag_from_token_=false;
    struct MotionFilter {
        bool current=true,favorites=false;
        int source=0;
        size_t page=0;
        wuwa_live_catalog::LibraryCategory category{};
        std::array<char,96> query{};
    };
    std::array<MotionFilter,wuwa_live_duo::max_guests> partner_filter_states_{};

    static ImU32 actor_accent(int actor){
        switch(actor){
        case -1: return IM_COL32(77,208,225,255);  // Player: Cyan
        case 0:  return IM_COL32(238,162,114,255); // Partner 1: Amber
        case 1:  return IM_COL32(185,142,255,255); // Partner 2: Violet
        default: return IM_COL32(92,224,168,255);  // Partner 3: Mint
        }
    }
    static ImU32 actor_accent_bright(int actor){
        switch(actor){
        case -1: return IM_COL32(146,232,244,255);
        case 0:  return IM_COL32(250,204,168,255);
        case 1:  return IM_COL32(218,194,255,255);
        default: return IM_COL32(158,244,208,255);
        }
    }
    static ImU32 actor_sel_bg(int actor){
        switch(actor){
        case -1: return IM_COL32(24,52,64,255);
        case 0:  return IM_COL32(60,42,32,255);
        case 1:  return IM_COL32(46,35,68,255);
        default: return IM_COL32(26,56,46,255);
        }
    }
    static ImVec4 actor_text_col(int actor){
        const ImU32 c=actor_accent_bright(actor);
        return ImVec4(((c>>IM_COL32_R_SHIFT)&255)/255.f,((c>>IM_COL32_G_SHIFT)&255)/255.f,
                      ((c>>IM_COL32_B_SHIFT)&255)/255.f,1.f);
    }
    static std::string actor_tag(int actor,bool zh){
        if(actor==-1)return zh?"主角":"Player";
        if(actor==0)return zh?"搭档1":"P1";
        if(actor==1)return zh?"搭档2":"P2";
        return zh?"搭档3":"P3";
    }
    static std::string actor_display_name(int actor,const wuwa_live_state::RuntimeStatus& st,
        const wuwa_live_duo::Scene& s,uint32_t lang){
        if(actor==-1)return wuwa_live_catalog::catalog.display_badge(st.role_id,st.role_key,{},lang);
        const auto& r=wuwa_live_duo::roles[s.slot_model(actor)];
        return lang==0?r.zh:r.en;
    }

    void select_actor(int actor){
        if(actor<-1||actor>=wuwa_live_duo::max_guests)return;
        if(selected_actor_!=actor){
            selected_actor_=actor;
            host_roles_open_=false;
            library_entry_.clear();
        }
        if(actor>=0)stage_slot_=actor;
    }

    void swap_partner_filter(int slot){
        if(slot<0||slot>=wuwa_live_duo::max_guests)return;
        auto& f=partner_filter_states_[slot];
        std::swap(current_role_filter_,f.current);
        std::swap(action_favorites_,f.favorites);
        std::swap(source_role_,f.source);
        std::swap(library_page_,f.page);
        std::swap(library_category_,f.category);
        std::swap(library_search_,f.query);
    }

    static float wrap_deg(float deg){
        while(deg>180.f)deg-=360.f;
        while(deg<-180.f)deg+=360.f;
        return deg;
    }

    static float snap_yaw(float deg,float face_player_deg){
        const float targets[]{0.f,90.f,-90.f,180.f,-180.f,face_player_deg};
        for(const float target:targets){
            if(std::fabs(wrap_deg(deg-target))<=4.5f)return wrap_deg(target);
        }
        return wrap_deg(deg);
    }

    static float snap_coord(float value,int grid_snap){
        if(grid_snap==1)return std::round(value/5.f)*5.f;
        if(grid_snap==2)return std::round(value/10.f)*10.f;
        return value;
    }

    static std::string clip_text_to_width(const std::string& text,float max_w){
        if(ImGui::CalcTextSize(text.c_str()).x<=max_w)return text;
        std::string out=text;
        while(!out.empty()){
            size_t start=out.size()-1;
            while(start&&(static_cast<unsigned char>(out[start])&0xc0)==0x80)--start;
            out.resize(start);
            if(out.empty()||ImGui::CalcTextSize((out+"…").c_str()).x<=max_w)break;
        }
        return out.empty()?std::string("…"):(out+"…");
    }

    // All studio pages use the same four positions. Slot zero is the player here.
    int render_squad_stage_cards(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,uint64_t texture,
        wuwa_live_duo::Scene& s,bool& enabled,const wuwa_live_catalog::Entry* active_main){
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        const float width=ImGui::GetContentRegionAvail().x,card=(width-18)/4;
        int result=0;
        for(int i=0;i<4;++i){
            const int actor=i-1;
            if(i)ImGui::SameLine(0,6);
            ImGui::PushID(i);
            if(actor>=1&&!s.slot_active(actor)){
                const auto label="+ "+actor_tag(actor,zh);
                if(ui::choice(label.c_str(),false,ImVec2(card,56+ImGui::GetFontSize()*1.45f))){
                    auto& extra=s.extra[actor-1];
                    extra.active=true;extra.track={};
                    extra.side=actor==1?-110.f:0.f;extra.forward=actor==1?0.f:135.f;
                    extra.yaw=actor==1?0.f:180.f;extra.height=0;extra.snap=true;++extra.placement;
                    enabled=true;select_actor(actor);
                    partner_picker_open_=false;
                    result|=(1<<actor)|(1<<(8+actor));
                }
            }else{
                const int role=actor<0?st.role_id:wuwa_live_duo::roles[s.slot_model(actor)].id;
                auto name=actor_display_name(actor,st,s,lang);
                if(avatar_card("##studioActor",name.c_str(),role,texture,card,selected_actor_==actor)){
                    select_actor(actor);partner_picker_open_=false;
                }
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)){
                    const auto* motion=actor<0?active_main:wuwa_live_catalog::catalog.find_by_id(s.slot_track(actor).action);
                    ImGui::SetTooltip("%s · %s",actor_tag(actor,zh).c_str(),motion?motion->label(lang).c_str():(zh?"待机":"Idle"));
                }
            }
            ImGui::PopID();
        }
        int slot=selected_actor_;
        const auto title=actor_tag(slot,zh)+" · "+actor_display_name(slot,st,s,lang);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(actor_text_col(slot),"%s",clip_text_to_width(title,width-165).c_str());
        ImGui::SameLine(width-148);
        ImGui::BeginDisabled(slot<0||s.hand!=0);
        if(ui::choice(zh?"换人":"Swap",partner_picker_open_,ImVec2(72,34))){
            partner_picker_open_=!partner_picker_open_;picker_slot_=slot;
            partner_filter_.fill(0);partner_picker_page_=0;
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0,6);
        ImGui::BeginDisabled(slot<1||s.hand!=0);
        if(ui::choice(zh?"移除":"Remove",false,ImVec2(70,34))){
            s.set_slot_active(slot,false);s.slot_track(slot)={};
            s.normalize_pair();select_actor(0);partner_picker_open_=false;
            result|=(1<<slot)|(1<<(8+slot))|1;
        }
        ImGui::EndDisabled();
        return result;
    }

    // 6-column searchable avatar grid picker for the target companion slot.
    bool render_partner_avatar_picker(uint32_t lang,uint64_t texture,wuwa_live_duo::Scene& s,int slot){
        int model=s.slot_model(slot);
        const auto title=lang==0?("为 "+actor_tag(slot,true)+" 选择角色"):("Choose role for "+actor_tag(slot,false));
        if(!pick_stage_model(lang,texture,title,model))return false;
        s.change_partner_slot(slot,model);
        return true;
    }

    bool pick_stage_model(uint32_t lang,uint64_t texture,const std::string& title,int& model,bool mmd=false){
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        bool picked=false;
        if(ui::section("##squad_partner_picker")){
            const float avail=ImGui::GetContentRegionAvail().x;
            ui::line(title.c_str(),13);
            ImGui::SetNextItemWidth(avail-66.f);
            if(ui::input_with_hint("##partner_grid_q",zh?"搜索角色名":"Search role",partner_filter_.data(),partner_filter_.size())){
                partner_picker_page_=0;
            }
            if(model>=0)ImGui::SameLine(0,6.f);
            if(model>=0 && ui::choice(zh?"收起":"Close",false,ImVec2(60.f,28.f))){
                partner_picker_open_=false;
            }
            const auto lower_str=[](const char* text){
                std::string out(text?text:"");
                for(char& c:out)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
                return out;
            };
            const auto q=lower_str(partner_filter_.data());
            std::vector<int> indices;
            indices.reserve(std::size(wuwa_live_duo::roles));
            for(int i=0;i<int(std::size(wuwa_live_duo::roles));++i){
                if(!wuwa_live_duo::owns_model(i)||(mmd&&!wuwa_live_mmd::supported_model(i)))continue;
                const auto& r=wuwa_live_duo::roles[i];
                if(!q.empty()&&lower_str(r.zh).find(q)==std::string::npos
                   &&lower_str(r.en).find(q)==std::string::npos)continue;
                indices.push_back(i);
            }
            if(indices.empty()&&q.empty())ui::muted(zh?"暂无已确认持有的角色或服装":"No confirmed characters or outfits.");
            constexpr size_t cols=6,per_page=18;
            const size_t pages=indices.empty()?1:(indices.size()+per_page-1)/per_page;
            if(partner_picker_page_>=pages)partner_picker_page_=pages-1;
            const float cell=(avail-float(cols-1)*5.f)/float(cols);
            const size_t begin=partner_picker_page_*per_page;
            const size_t end=(std::min)(indices.size(),begin+per_page);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(5.f,5.f));
            for(size_t k=begin;k<end;++k){
                if((k-begin)%cols)ImGui::SameLine();
                const int idx=indices[k];
                const auto& r=wuwa_live_duo::roles[idx];
                char id[32]{};
                std::snprintf(id,sizeof(id),"##pgrid_%d",idx);
                if(avatar_card(id,zh?r.zh:r.en,r.id,texture,cell,idx==model)){
                    if(idx!=model){
                        model=idx;
                        picked=true;
                    }
                    partner_picker_open_=false;
                }
            }
            ImGui::PopStyleVar();
            if(indices.empty())ui::muted(zh?"没有匹配的角色":"No matching roles");
            if(pages>1)ui::pager("##partner_grid_pages",partner_picker_page_,indices.size(),per_page,zh);
        }
        ui::end_section();
        return picked;
    }

    // Draw vector expand / collapse arrows without relying on special Unicode glyphs.
    static void draw_expand_icon(ImDrawList* dl,ImVec2 center,float r,ImU32 col){
        // Top-right corner arrow
        dl->AddLine(ImVec2(center.x+1.f,center.y-1.f),ImVec2(center.x+r,center.y-r),col,1.5f);
        dl->AddLine(ImVec2(center.x+r,center.y-r),ImVec2(center.x+r-4.f,center.y-r),col,1.5f);
        dl->AddLine(ImVec2(center.x+r,center.y-r),ImVec2(center.x+r,center.y-r+4.f),col,1.5f);
        // Bottom-left corner arrow
        dl->AddLine(ImVec2(center.x-1.f,center.y+1.f),ImVec2(center.x-r,center.y+r),col,1.5f);
        dl->AddLine(ImVec2(center.x-r,center.y+r),ImVec2(center.x-r+4.f,center.y+r),col,1.5f);
        dl->AddLine(ImVec2(center.x-r,center.y+r),ImVec2(center.x-r,center.y+r-4.f),col,1.5f);
    }

    // Core interactive multi-character 2D top-down stage radar.
    // Supports dragging ANY of the 1..3 active companions on the same canvas + rotating yaw via knob / wheel / right-drag.
    // Returns bitmask of modified companion slots (bit 0..2).
    int render_stage_radar_canvas(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,uint64_t texture,
        wuwa_live_duo::Scene& s,float pad_w,float pad_h,bool big_mode){
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        int dirty_mask=0;
        if(stage_slot_<0||stage_slot_>=wuwa_live_duo::max_guests||!s.slot_active(stage_slot_))stage_slot_=0;

        const float max_cm=stage_zoom_==2?90.f:(stage_zoom_==1?180.f:360.f);
        const float ring_step=stage_zoom_==2?30.f:(stage_zoom_==1?60.f:120.f);
        const float grid_step=stage_zoom_==2?15.f:(stage_zoom_==1?30.f:60.f);

        const ImVec2 pad_lo=ImGui::GetCursorScreenPos();
        const ImVec2 pad_hi(pad_lo.x+pad_w,pad_lo.y+pad_h);
        const ImVec2 center(pad_lo.x+pad_w*0.5f,pad_lo.y+pad_h*0.5f);
        const float radius_px=(std::min)(pad_w,pad_h)*0.5f-(big_mode?24.f:18.f);
        const float px_per_cm=radius_px/max_cm;

        auto stage_to_screen=[&](float side_cm,float fwd_cm){
            const float distance=std::hypot(side_cm,fwd_cm);
            const float scale=distance>max_cm?radius_px/distance:px_per_cm;
            return ImVec2(center.x+side_cm*scale,center.y-fwd_cm*scale);
        };

        ImGui::InvisibleButton(big_mode?"##stage_radar_big":"##stage_radar_pad",ImVec2(pad_w,pad_h),
            ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
        const bool hovered=ImGui::IsItemHovered();
        const auto& io=ImGui::GetIO();
        const ImVec2 mp=io.MousePos;

        const float token_r=big_mode?18.f:14.5f;
        const float knob_dist=big_mode?30.f:24.f;
        const float knob_r=big_mode?6.5f:5.5f;
        constexpr float deg2rad=3.14159265358979323846f/180.f;

        auto knob_pos_for=[&](int slot){
            const ImVec2 gp=stage_to_screen(s.slot_side(slot),s.slot_forward(slot));
            const float rad=s.slot_yaw(slot)*deg2rad;
            return ImVec2(gp.x+std::sin(rad)*knob_dist,gp.y-std::cos(rad)*knob_dist);
        };

        if(ImGui::IsItemClicked(ImGuiMouseButton_Left)){
            // First test selected slot's yaw handle knob
            const ImVec2 sel_knob=knob_pos_for(stage_slot_);
            const float kd=std::hypot(mp.x-sel_knob.x,mp.y-sel_knob.y);
            if(kd<=14.f){
                stage_drag_mode_=2;
                stage_drag_slot_=stage_slot_;
            }else{
                // Hit-test active companion tokens (closest wins; prefer current selected on tie)
                int hit_slot=-1;
                float best_d=token_r+8.f;
                for(int i=0;i<wuwa_live_duo::max_guests;++i){
                    if(!s.slot_active(i))continue;
                    const ImVec2 gp=stage_to_screen(s.slot_side(i),s.slot_forward(i));
                    const float d=std::hypot(mp.x-gp.x,mp.y-gp.y);
                    if(d<=best_d){best_d=d;hit_slot=i;}
                }
                if(hit_slot>=0){
                    stage_slot_=hit_slot;
                    select_actor(hit_slot);
                    stage_drag_slot_=hit_slot;
                }else{
                    stage_drag_slot_=stage_slot_;
                }
                stage_drag_from_token_=hit_slot>=0;
                stage_drag_origin_=mp;
                stage_drag_side_=s.slot_side(stage_drag_slot_);
                stage_drag_fwd_=s.slot_forward(stage_drag_slot_);
                stage_drag_mode_=1;
            }
        }
        if(ImGui::IsItemClicked(ImGuiMouseButton_Right)){
            stage_drag_mode_=2;
            stage_drag_slot_=stage_slot_;
        }
        if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)&&!ImGui::IsMouseDown(ImGuiMouseButton_Right)){
            if(stage_drag_mode_!=0 && stage_drag_has_pending_){
                const int sl=stage_drag_slot_;
                if(stage_drag_mode_==1){
                    s.slot_side(sl)=stage_pending_side_;
                    s.slot_forward(sl)=stage_pending_fwd_;
                }else if(stage_drag_mode_==2){
                    s.slot_yaw(sl)=stage_pending_yaw_;
                }
                ++s.slot_placement(sl);
                dirty_mask|=(1<<sl);
                stage_drag_has_pending_=false;
                stage_last_push_ms_=0;
            }
            stage_drag_mode_=0;
        }

        if(stage_drag_mode_==1&&ImGui::IsMouseDown(ImGuiMouseButton_Left)&&
           (!stage_drag_from_token_||ImGui::IsMouseDragging(ImGuiMouseButton_Left,1.f))){
            const int sl=stage_drag_slot_;
            const float ns_base=stage_drag_from_token_?stage_drag_side_+(mp.x-stage_drag_origin_.x)/px_per_cm
                :std::clamp((mp.x-center.x)/px_per_cm,-500.f,500.f);
            const float nf_base=stage_drag_from_token_?stage_drag_fwd_-(mp.y-stage_drag_origin_.y)/px_per_cm
                :std::clamp(-(mp.y-center.y)/px_per_cm,-500.f,500.f);
            float ns=ns_base,nf=nf_base;
            ns=snap_coord(ns,stage_grid_snap_);
            nf=snap_coord(nf,stage_grid_snap_);
            if(std::fabs(ns)<=6.f&&stage_grid_snap_==0)ns=0.f;
            if(std::fabs(nf)<=6.f&&stage_grid_snap_==0)nf=0.f;
            if(std::fabs(ns-s.slot_side(sl))>.05f||std::fabs(nf-s.slot_forward(sl))>.05f){
                stage_pending_side_=ns;
                stage_pending_fwd_=nf;
                const ULONGLONG now_ms=GetTickCount64();
                if(!stage_last_push_ms_||now_ms-stage_last_push_ms_>=33){
                    s.slot_side(sl)=ns;
                    s.slot_forward(sl)=nf;
                    ++s.slot_placement(sl);
                    dirty_mask|=(1<<sl);
                    stage_last_push_ms_=now_ms;
                    stage_drag_has_pending_=false;
                }else{
                    stage_drag_has_pending_=true;
                }
            }
        }else if(stage_drag_mode_==2&&(ImGui::IsMouseDown(ImGuiMouseButton_Left)||ImGui::IsMouseDown(ImGuiMouseButton_Right))){
            const int sl=stage_drag_slot_;
            const ImVec2 gp=stage_to_screen(s.slot_side(sl),s.slot_forward(sl));
            const float dx=mp.x-gp.x,dy=mp.y-gp.y;
            if(dx*dx+dy*dy>25.f){
                float deg=std::atan2(dx,-dy)*(180.f/3.14159265358979323846f);
                const float face_deg=std::atan2(-s.slot_side(sl),-s.slot_forward(sl))*(180.f/3.14159265358979323846f);
                deg=io.KeyShift?wrap_deg(std::round(deg)):snap_yaw(deg,face_deg);
                if(std::fabs(deg-s.slot_yaw(sl))>.1f){
                    stage_pending_yaw_=deg;
                    const ULONGLONG now_ms=GetTickCount64();
                    if(!stage_last_push_ms_||now_ms-stage_last_push_ms_>=33){
                        s.slot_yaw(sl)=deg;
                        ++s.slot_placement(sl);
                        dirty_mask|=(1<<sl);
                        stage_last_push_ms_=now_ms;
                        stage_drag_has_pending_=false;
                    }else{
                        stage_drag_has_pending_=true;
                    }
                }
            }
        }
        if(hovered&&std::fabs(io.MouseWheel)>0.01f){
            const int sl=stage_slot_;
            const float step=io.KeyShift?1.f:5.f;
            s.slot_yaw(sl)=wrap_deg(s.slot_yaw(sl)+(io.MouseWheel>0?step:-step));
            ++s.slot_placement(sl);
            dirty_mask|=(1<<sl);
        }

        // --- Render the 2D stage radar ---
        auto* draw=ImGui::GetWindowDrawList();
        draw->PushClipRect(pad_lo,pad_hi,true);
        draw->AddRectFilled(pad_lo,pad_hi,IM_COL32(13,18,26,255),8.f);

        // Subtle precision coordinate grid (especially crisp in big mode)
        const ImU32 grid_col=big_mode?IM_COL32(28,38,52,180):IM_COL32(24,33,45,130);
        for(float g=grid_step;g<max_cm*1.4f;g+=grid_step){
            const float d=g*px_per_cm;
            if(center.x+d<pad_hi.x)draw->AddLine(ImVec2(center.x+d,pad_lo.y),ImVec2(center.x+d,pad_hi.y),grid_col,1.f);
            if(center.x-d>pad_lo.x)draw->AddLine(ImVec2(center.x-d,pad_lo.y),ImVec2(center.x-d,pad_hi.y),grid_col,1.f);
            if(center.y+d<pad_hi.y)draw->AddLine(ImVec2(pad_lo.x,center.y+d),ImVec2(pad_hi.x,center.y+d),grid_col,1.f);
            if(center.y-d>pad_lo.y)draw->AddLine(ImVec2(pad_lo.x,center.y-d),ImVec2(pad_hi.x,center.y-d),grid_col,1.f);
        }

        // Main X/Y axes
        draw->AddLine(ImVec2(pad_lo.x+10.f,center.y),ImVec2(pad_hi.x-10.f,center.y),IM_COL32(48,64,84,185),1.1f);
        draw->AddLine(ImVec2(center.x,pad_lo.y+10.f),ImVec2(center.x,pad_hi.y-10.f),IM_COL32(48,64,84,185),1.1f);

        // Concentric distance rings + meter labels along lower-right 45 deg diagonal (never colliding with Right label)
        for(float ring=ring_step;ring<=max_cm+0.5f;ring+=ring_step){
            const float r_px=ring*px_per_cm;
            draw->AddCircle(center,r_px,IM_COL32(52,70,92,165),64,1.0f);
            char lb[16]{};
            std::snprintf(lb,sizeof(lb),"%.1fm",ring*0.01f);
            ui::FontScope f(10);
            const float diag=r_px*0.7071f;
            draw->AddText(ImVec2(center.x+diag-10.f,center.y+diag-4.f),IM_COL32(106,126,148,195),lb);
        }

        // Cardinal direction labels
        {
            ui::FontScope f(11);
            const char* fwd_txt=zh?"前方 (+前)":"Front";
            const char* back_txt=zh?"后方":"Back";
            const char* left_txt=zh?"左":"L";
            const char* right_txt=zh?"右":"R";
            draw->AddText(ImVec2(center.x-ImGui::CalcTextSize(fwd_txt).x*0.5f,pad_lo.y+4.f),IM_COL32(126,154,182,210),fwd_txt);
            draw->AddText(ImVec2(center.x-ImGui::CalcTextSize(back_txt).x*0.5f,pad_hi.y-16.f),IM_COL32(106,122,142,185),back_txt);
            draw->AddText(ImVec2(pad_lo.x+6.f,center.y-15.f),IM_COL32(106,122,142,185),left_txt);
            draw->AddText(ImVec2(pad_hi.x-ImGui::CalcTextSize(right_txt).x-6.f,center.y-15.f),IM_COL32(106,122,142,185),right_txt);
        }

        // Draw subtle dashed link between active pair_a and pair_b if interacting
        if(s.hand!=0&&s.actor_present(s.pair_a)&&s.actor_present(s.pair_b)){
            const ImVec2 pa=s.pair_a==-1?center:stage_to_screen(s.slot_side(s.pair_a),s.slot_forward(s.pair_a));
            const ImVec2 pb=s.pair_b==-1?center:stage_to_screen(s.slot_side(s.pair_b),s.slot_forward(s.pair_b));
            draw->AddLine(pa,pb,IM_COL32(255,214,132,190),2.0f);
        }

        // Draw Player token at center (facing UP)
        {
            const float pr=big_mode?16.f:13.f;
            // Facing beam UP
            draw->AddTriangleFilled(
                ImVec2(center.x,center.y-pr-10.f),
                ImVec2(center.x-5.5f,center.y-pr-1.f),
                ImVec2(center.x+5.5f,center.y-pr-1.f),
                actor_accent(-1));
            draw->AddCircleFilled(center,pr+2.f,IM_COL32(14,26,36,240),28);
            if(const auto* uv=wuwa_live_avatars::find(st.role_id);uv&&texture&&avatar_draw_available()){
                draw->AddImageRounded(ImTextureRef(texture),
                    ImVec2(center.x-pr,center.y-pr),ImVec2(center.x+pr,center.y+pr),
                    ImVec2(uv->u0,uv->v0),ImVec2(uv->u1,uv->v1),IM_COL32_WHITE,pr);
            }else{
                draw->AddCircleFilled(center,pr,IM_COL32(34,76,92,255),24);
            }
            draw->AddCircle(center,pr+1.2f,actor_accent(-1),28,2.0f);
        }

        // Draw all active companion tokens (unselected first, selected last so it stays on top)
        int draw_order[wuwa_live_duo::max_guests]{};
        int draw_count=0;
        for(int i=0;i<wuwa_live_duo::max_guests;++i)if(s.slot_active(i)&&i!=stage_slot_)draw_order[draw_count++]=i;
        if(s.slot_active(stage_slot_))draw_order[draw_count++]=stage_slot_;

        for(int k=0;k<draw_count;++k){
            const int i=draw_order[k];
            const bool is_sel=(i==stage_slot_);
            const ImVec2 gp=stage_to_screen(s.slot_side(i),s.slot_forward(i));
            const float rad=s.slot_yaw(i)*deg2rad;
            const ImVec2 dir(std::sin(rad),-std::cos(rad));
            const ImVec2 perp(-dir.y,dir.x);
            const ImU32 accent=actor_accent(i);
            const ImU32 bright=actor_accent_bright(i);
            const float distance=std::hypot(s.slot_side(i),s.slot_forward(i));
            const bool beyond=distance>max_cm;

            if(beyond){
                const ImVec2 outward(s.slot_side(i)/distance,-s.slot_forward(i)/distance);
                const ImVec2 tip(center.x+outward.x*(radius_px+16.f),center.y+outward.y*(radius_px+16.f));
                const ImVec2 base(tip.x-9.f*outward.x,tip.y-9.f*outward.y);
                draw->AddTriangleFilled(tip,ImVec2(base.x-outward.y*5.f,base.y+outward.x*5.f),
                    ImVec2(base.x+outward.y*5.f,base.y-outward.x*5.f),bright);
            }

            // Distance line to player for selected token
            if(is_sel){
                draw->AddLine(center,gp,IM_COL32(160,188,214,70),1.2f);
            }

            // Facing wedge cone
            const float cone_len=token_r+(is_sel?14.f:10.f);
            draw->AddTriangleFilled(
                ImVec2(gp.x+dir.x*cone_len,gp.y+dir.y*cone_len),
                ImVec2(gp.x+dir.x*(token_r+1.f)+perp.x*6.f,gp.y+dir.y*(token_r+1.f)+perp.y*6.f),
                ImVec2(gp.x+dir.x*(token_r+1.f)-perp.x*6.f,gp.y+dir.y*(token_r+1.f)-perp.y*6.f),
                is_sel?bright:accent);

            // Outer selection halo
            if(is_sel){
                draw->AddCircle(gp,token_r+5.f,(accent&0x00FFFFFFu)|0x55000000u,32,2.2f);
            }
            draw->AddCircleFilled(gp,token_r+1.5f,IM_COL32(14,20,28,240),32);
            const auto& r=wuwa_live_duo::roles[s.slot_model(i)];
            if(const auto* uv=wuwa_live_avatars::find(r.id);uv&&texture&&avatar_draw_available()){
                draw->AddImageRounded(ImTextureRef(texture),
                    ImVec2(gp.x-token_r,gp.y-token_r),ImVec2(gp.x+token_r,gp.y+token_r),
                    ImVec2(uv->u0,uv->v0),ImVec2(uv->u1,uv->v1),IM_COL32_WHITE,token_r);
            }else{
                draw->AddCircleFilled(gp,token_r,actor_sel_bg(i),24);
            }
            draw->AddCircle(gp,token_r+1.f,is_sel?bright:accent,32,is_sel?2.2f:1.5f);

            // Slot number pill at bottom-right of avatar token
            {
                const ImVec2 bp(gp.x+token_r*0.72f,gp.y+token_r*0.72f);
                draw->AddCircleFilled(bp,7.f,IM_COL32(16,22,30,245),16);
                draw->AddCircle(bp,7.f,accent,16,1.2f);
                char num[4]{static_cast<char>('1'+i),0};
                ui::FontScope f(10);
                const auto ns=ImGui::CalcTextSize(num);
                draw->AddText(ImVec2(bp.x-ns.x*0.5f,bp.y-ns.y*0.5f),bright,num);
            }

            // Yaw drag knob for selected token
            if(is_sel){
                const ImVec2 knob(gp.x+dir.x*knob_dist,gp.y+dir.y*knob_dist);
                draw->AddCircleFilled(knob,knob_r,IM_COL32(18,26,36,245),16);
                draw->AddCircle(knob,knob_r,bright,16,1.8f);
                draw->AddCircleFilled(knob,2.2f,bright,10);
            }

            // Crisp floating name tag below token in big mode
            if(big_mode&&!beyond){
                ui::FontScope f(11);
                const char* nm=zh?r.zh:r.en;
                const auto ts=ImGui::CalcTextSize(nm);
                const ImVec2 tmin(gp.x-ts.x*0.5f-5.f,gp.y+token_r+5.f);
                const ImVec2 tmax(gp.x+ts.x*0.5f+5.f,tmin.y+ts.y+3.f);
                draw->AddRectFilled(tmin,tmax,IM_COL32(15,21,30,220),4.f);
                draw->AddText(ImVec2(tmin.x+5.f,tmin.y+1.5f),is_sel?bright:IM_COL32(204,218,232,235),nm);
            }
        }

        for(int k=0;k<draw_count;++k){
            const int i=draw_order[k];
            const float distance=std::hypot(s.slot_side(i),s.slot_forward(i));
            if(distance<=max_cm)continue;
            const auto gp=stage_to_screen(s.slot_side(i),s.slot_forward(i));
            ui::FontScope f(11);
            char distance_text[32]{};
            std::snprintf(distance_text,sizeof(distance_text),"%.1f m",distance*.01f);
            const auto ts=ImGui::CalcTextSize(distance_text);
            const float x=std::clamp(gp.x-ts.x*.5f,pad_lo.x+6.f,pad_hi.x-ts.x-6.f);
            const float above=gp.y-token_r-ts.y-5.f;
            const float y=above>=pad_lo.y+4.f?above:gp.y+token_r+6.f;
            draw->AddRectFilled(ImVec2(x-4.f,y-2.f),ImVec2(x+ts.x+4.f,y+ts.y+2.f),IM_COL32(15,21,30,240),4.f);
            draw->AddText(ImVec2(x,y),actor_accent_bright(i),distance_text);
        }

        draw->AddRect(pad_lo,pad_hi,hovered?IM_COL32(82,112,146,255):IM_COL32(47,59,76,255),8.f,0,1.2f);
        draw->PopClipRect();
        return dirty_mask;
    }

    static float stage_edit_limit(float current,float normal){
        return std::abs(current)<=normal?normal:(std::max)(normal*10.f,std::abs(current)+normal);
    }

    using StageLivePoses=std::array<wuwa_live_duo::LivePose,wuwa_live_duo::max_guests>;

    static void seed_stage_positions(wuwa_live_duo::Scene& s,const StageLivePoses& live,int skip_mask){
        for(int i=0;i<wuwa_live_duo::max_guests;++i){
            if(!s.slot_active(i)||!live[i].valid||(skip_mask&(1<<i)))continue;
            live[i].copy_to(s,i);
            // The live height is relative to the player's mesh, so applying a floor offset would move the guest vertically.
            s.slot_snap(i)=false;
        }
    }

    // Vertical height ruler for currently selected companion slot.
    bool render_height_ruler(wuwa_live_duo::Scene& s,int slot,float width,float height,bool zh){
        namespace ui=wuwa_live_ui;
        bool changed=false;
        ImGui::BeginGroup();
        const ImVec2 h_lo=ImGui::GetCursorScreenPos();
        const float bar_h=height-26.f;
        const float height_limit=stage_edit_limit(s.slot_height(slot),250.f);
        const ImVec2 h_hi(h_lo.x+width,h_lo.y+bar_h);
        ImGui::InvisibleButton("##stage_height_ruler",ImVec2(width,bar_h));
        if(ImGui::IsItemActive()&&ImGui::IsMouseDown(ImGuiMouseButton_Left)){
            const float norm=std::clamp(1.f-(ImGui::GetIO().MousePos.y-(h_lo.y+10.f))/(bar_h-20.f),0.f,1.f);
            float nh=(2.f*norm-1.f)*height_limit;
            nh=snap_coord(nh,stage_grid_snap_);
            if(std::fabs(nh)<=7.f)nh=0.f;
            if(std::fabs(nh-s.slot_height(slot))>.1f){
                s.slot_height(slot)=nh;
                ++s.slot_placement(slot);
                changed=true;
            }
        }
        auto* draw=ImGui::GetWindowDrawList();
        const ImU32 accent=actor_accent(slot);
        const ImU32 bright=actor_accent_bright(slot);
        draw->AddRectFilled(h_lo,h_hi,IM_COL32(15,21,29,255),7.f);
        draw->AddRect(h_lo,h_hi,IM_COL32(47,59,76,255),7.f);
        const float track_x=h_lo.x+width*0.5f;
        const float top_y=h_lo.y+12.f,bot_y=h_hi.y-12.f,mid_y=(top_y+bot_y)*0.5f;
        draw->AddLine(ImVec2(track_x,top_y),ImVec2(track_x,bot_y),IM_COL32(52,68,88,255),2.f);
        draw->AddLine(ImVec2(track_x-8.f,mid_y),ImVec2(track_x+8.f,mid_y),IM_COL32(92,118,142,220),1.2f);
        const float h_norm=std::clamp((s.slot_height(slot)/height_limit+1.f)*.5f,0.f,1.f);
        const float thumb_y=bot_y-h_norm*(bot_y-top_y);
        draw->AddLine(ImVec2(track_x,mid_y),ImVec2(track_x,thumb_y),accent,3.f);
        draw->AddCircleFilled(ImVec2(track_x,thumb_y),6.5f,bright,16);
        {
            ui::FontScope f(10);
            char hbuf[16]{};
            std::snprintf(hbuf,sizeof(hbuf),"%+.0f",s.slot_height(slot));
            const auto ts=ImGui::CalcTextSize(hbuf);
            draw->AddText(ImVec2(h_lo.x+(width-ts.x)*0.5f,h_lo.y+2.f),IM_COL32(176,194,212,235),hbuf);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(2.f,2.f));
        if(ui::choice(zh?"归0":"0",std::fabs(s.slot_height(slot))<0.5f,ImVec2(width,22.f))){
            s.slot_height(slot)=0.f;
            ++s.slot_placement(slot);
            changed=true;
        }
        ImGui::PopStyleVar();
        ImGui::EndGroup();
        return changed;
    }

    // Regular in-panel 2D Stage tab (larger 292px radar + zoom + quick formations + "Expand Big Stage" button).
    int render_2d_placement_stage(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,uint64_t texture,
        wuwa_live_duo::Scene& s,float width){
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        int dirty_mask=0;
        if(stage_slot_<0||stage_slot_>=wuwa_live_duo::max_guests||!s.slot_active(stage_slot_))stage_slot_=0;
        int sl=stage_slot_;

        // Top toolbar: Zoom 1x/2x/4x + Prominent "放大精调" button to open the large 760px precision window
        {
            ui::FontScope f(12);
            const std::string cur_lbl=actor_tag(sl,zh)+" · "+actor_display_name(sl,st,s,lang);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(actor_text_col(sl),"%s",clip_text_to_width(cur_lbl,width-214.f).c_str());
        }
        ImGui::SameLine();
        const float zoom_w=34.f;
        const float exp_w=zh?92.f:98.f;
        ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-exp_w-zoom_w*3.f-12.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(3.f,2.f));
        const char* ztxt[]{"1x","2x","4x"};
        for(int z=0;z<3;++z){
            if(z)ImGui::SameLine(0,2.f);
            if(ui::choice(ztxt[z],stage_zoom_==z,ImVec2(zoom_w,24.f)))stage_zoom_=z;
        }
        ImGui::SameLine(0,6.f);
        {
            const ImVec2 bmin=ImGui::GetCursorScreenPos();
            const ImVec2 bmax(bmin.x+exp_w,bmin.y+24.f);
            const bool clicked=ImGui::InvisibleButton("##expand_big_stage",ImVec2(exp_w,24.f));
            const bool hov=ImGui::IsItemHovered();
            auto* dl=ImGui::GetWindowDrawList();
            dl->AddRectFilled(bmin,bmax,hov?IM_COL32(42,84,104,255):IM_COL32(28,62,78,255),5.f);
            dl->AddRect(bmin,bmax,IM_COL32(92,208,228,230),5.f,0,1.2f);
            draw_expand_icon(dl,ImVec2(bmin.x+13.f,bmin.y+12.f),5.f,IM_COL32(158,238,250,255));
            ui::FontScope f(12);
            const char* etxt=zh?"大窗精调":"Big Stage";
            const auto ts=ImGui::CalcTextSize(etxt);
            dl->AddText(ImVec2(bmin.x+24.f+(exp_w-26.f-ts.x)*0.5f,bmin.y+(24.f-ts.y)*0.5f),IM_COL32(226,248,255,255),etxt);
            if(clicked)stage_expanded_=true;
        }
        ImGui::PopStyleVar();

        // Large in-panel 2D radar (272px tall) + right 42px height ruler
        const float h_w=42.f;
        const float gap=8.f;
        const float pad_w=(std::max)(180.f,width-h_w-gap);
        const float pad_h=272.f;

        dirty_mask|=render_stage_radar_canvas(st,lang,texture,s,pad_w,pad_h,false);
        sl=stage_slot_;
        ImGui::SameLine(0,gap);
        if(render_height_ruler(s,sl,h_w,pad_h,zh))dirty_mask|=(1<<sl);

        // Live coordinate readout strip
        {
            ui::FontScope f(12);
            char info[128]{};
            std::snprintf(info,sizeof(info),zh?"左右 %+.0fcm · 前后 %+.0fcm · 高度 %+.0fcm · 朝向 %.0f°"
                :"Side %+.0f · Fwd %+.0f · H %+.0f · Yaw %.0f°",
                s.slot_side(sl),s.slot_forward(sl),s.slot_height(sl),s.slot_yaw(sl));
            ImGui::TextColored(ImVec4(174.f/255.f,196.f/255.f,216.f/255.f,1.f),"%s",info);
        }

        // Quick facing row for selected companion
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(4.f,3.f));
        const float q4=(width-18.f)*0.25f;
        const float face_deg=wrap_deg(std::atan2(-s.slot_side(sl),-s.slot_forward(sl))*(180.f/3.14159265358979323846f));
        if(ui::choice(zh?"面向主角":"Face me",std::fabs(wrap_deg(s.slot_yaw(sl)-face_deg))<3.f,ImVec2(q4,28.f))){
            s.slot_yaw(sl)=face_deg;++s.slot_placement(sl);dirty_mask|=(1<<sl);
        }
        ImGui::SameLine(0,6.f);
        if(ui::choice(zh?"同向 0°":"Same 0°",std::fabs(s.slot_yaw(sl))<3.f,ImVec2(q4,28.f))){
            s.slot_yaw(sl)=0.f;++s.slot_placement(sl);dirty_mask|=(1<<sl);
        }
        ImGui::SameLine(0,6.f);
        if(ui::choice(zh?"自动贴地":"Ground",s.slot_snap(sl),ImVec2(q4,28.f))){
            s.slot_snap(sl)=!s.slot_snap(sl);++s.slot_placement(sl);dirty_mask|=(1<<sl);
        }
        ImGui::SameLine(0,6.f);
        if(ui::choice(zh?"回到身旁":"Reset",false,ImVec2(q4,28.f))){
            s.place_slot(sl,0);dirty_mask|=(1<<sl);
        }

        // Multi-character formation presets
        const char* form_zh[]{"一字排开","半圆合影","V字小队","围坐聚会"};
        const char* form_en[]{"Line","Arc","V-Squad","Circle"};
        for(int fi=0;fi<4;++fi){
            if(fi)ImGui::SameLine(0,6.f);
            if(ui::choice((zh?form_zh:form_en)[fi],false,ImVec2(q4,28.f))){
                s.apply_formation(fi);
                dirty_mask|=0x7;
            }
        }
        ImGui::PopStyleVar();

        // Collapsible exact numeric sliders
        {
            const ImVec2 tmin=ImGui::GetCursorScreenPos();
            const float th=24.f;
            const bool clicked=ImGui::InvisibleButton("##toggle_exact_sliders",ImVec2(width,th));
            const bool hov=ImGui::IsItemHovered();
            auto* dl=ImGui::GetWindowDrawList();
            if(hov)dl->AddRectFilled(tmin,ImVec2(tmin.x+width,tmin.y+th),IM_COL32(28,38,50,180),4.f);
            const ImVec2 tc(tmin.x+10.f,tmin.y+th*0.5f);
            if(stage_exact_open_){
                dl->AddTriangleFilled(ImVec2(tc.x-4.f,tc.y-2.f),ImVec2(tc.x+4.f,tc.y-2.f),ImVec2(tc.x,tc.y+3.5f),IM_COL32(158,176,196,255));
            }else{
                dl->AddTriangleFilled(ImVec2(tc.x-2.f,tc.y-4.f),ImVec2(tc.x-2.f,tc.y+4.f),ImVec2(tc.x+3.5f,tc.y),IM_COL32(158,176,196,255));
            }
            ui::FontScope f(12);
            const char* lbl=zh?"展开精确数值滑条":"Exact numeric sliders";
            dl->AddText(ImVec2(tmin.x+20.f,tmin.y+(th-ImGui::CalcTextSize(lbl).y)*0.5f),IM_COL32(166,182,200,255),lbl);
            if(clicked)stage_exact_open_=!stage_exact_open_;
        }
        if(stage_exact_open_){
            auto slider_row=[&](const char* id,const char* label,float& v,float lo,float hi,const char* unit){
                ImGui::TextUnformatted(label);ImGui::SameLine();ImGui::Text("%.0f%s",v,unit);
                if(hi!=180.f){hi=stage_edit_limit(v,hi);lo=-hi;}
                if(ui::slider(id,&v,lo,hi)){++s.slot_placement(sl);dirty_mask|=(1<<sl);}
            };
            slider_row("##ex_side",zh?"左右":"Side",s.slot_side(sl),-500.f,500.f," cm");
            slider_row("##ex_fwd",zh?"前后":"Forward",s.slot_forward(sl),-500.f,500.f," cm");
            slider_row("##ex_height",zh?"高度":"Height",s.slot_height(sl),-250.f,250.f," cm");
            slider_row("##ex_yaw",zh?"朝向":"Yaw",s.slot_yaw(sl),-180.f,180.f,"°");
        }
        return dirty_mask;
    }

    // Expanded 760px logical precision 2D stage window (opened by clicking "大窗精调").
    void render_expanded_stage_window(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,uint64_t texture){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        const bool zh=lang==0;
        auto& d=duo::desk;
        duo::Scene s;
        StageLivePoses live{};
        std::array<int,duo::max_guests> slot_revs{};
        bool enabled=false;
        int rev=0;
        {
            std::scoped_lock lock(d.mutex);
            s=d.scene;enabled=d.enabled;rev=d.revision;
            for(int i=0;i<duo::max_guests;++i){
                slot_revs[i]=d.slots[i].revision;
                if(d.slots[i].away)live[i]=d.slots[i].live;
            }
        }
        if(stage_slot_<0||stage_slot_>=duo::max_guests||!s.slot_active(stage_slot_))stage_slot_=0;
        int dirty_mask=0,restart_mask=0;

        const float avail=ImGui::GetContentRegionAvail().x;
        // Header strip: Title + 4-actor quick selector + Zoom + Grid snap + Back button
        {
            ui::FontScope f(15);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(zh?"2D 俯视大舞台精调":"Precision 2D Stage");
        }
        ImGui::SameLine(0,12.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(6.f,3.f));
        for(int i=0;i<duo::max_guests;++i){
            if(i)ImGui::SameLine(0,4.f);
            const bool active=s.slot_active(i);
            const std::string lbl=active
                ?(actor_tag(i,zh)+" "+clip_text_to_width(actor_display_name(i,st,s,lang),56.f))
                :(zh?("+ "+actor_tag(i,true)):("+ "+actor_tag(i,false)));
            const bool selected=active&&stage_slot_==i;
            if(selected){
                ImGui::PushStyleColor(ImGuiCol_Button,actor_sel_bg(i));
                ImGui::PushStyleColor(ImGuiCol_Border,actor_accent(i));
            }
            if(ImGui::Button((lbl+"###exp_slot_"+std::to_string(i)).c_str(),ImVec2(0,26.f))){
                if(!active){
                    auto& eg=s.extra[i-1];
                    eg.active=true;eg.track={};
                    if(i==1){eg.side=-110.f;eg.forward=0.f;eg.height=0.f;eg.yaw=0.f;}
                    else{eg.side=0.f;eg.forward=135.f;eg.height=0.f;eg.yaw=180.f;}
                    eg.snap=true;++eg.placement;enabled=true;
                    dirty_mask|=(1<<i);restart_mask|=(1<<i);
                }
                stage_slot_=i;
                select_actor(i);
            }
            if(selected)ImGui::PopStyleColor(2);
        }
        ImGui::SameLine();
        const float back_w=zh?94.f:98.f;
        ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-back_w);
        if(ui::choice(zh?"返回主面板":"Back to Panel",true,ImVec2(back_w,26.f))){
            stage_expanded_=false;
        }
        ImGui::PopStyleVar();
        ImGui::Separator();

        // Responsive precision layout: two-column when wide (>=620px), graceful single-column in fixed-width overlays (e.g. ReShade).
        const bool two_col=avail>=620.f;
        const float right_w=two_col?224.f:avail;
        const float gap=12.f;
        const float pad_sz=two_col?(std::max)(340.f,(std::min)(476.f,avail-right_w-gap)):(std::max)(260.f,(std::min)(420.f,avail));

        seed_stage_positions(s,live,dirty_mask);
        dirty_mask|=render_stage_radar_canvas(st,lang,texture,s,pad_sz,pad_sz,true);
        if(two_col)ImGui::SameLine(0,gap);

        const int sl=stage_slot_;
        ImGui::BeginGroup();
        ImGui::PushItemWidth(right_w);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(4.f,4.f));

        // Selected actor card summary
        {
            ui::FontScope f(14);
            ImGui::TextColored(actor_text_col(sl),"%s · %s",
                actor_tag(sl,zh).c_str(),actor_display_name(sl,st,s,lang).c_str());
        }
        {
            ui::FontScope f(11);
            ImGui::TextDisabled("%s",zh?"左键拖移 · 滚轮/右键转 · Shift 1°":"Drag move · Wheel/R-drag · Shift 1°");
        }

        // Zoom & Grid Snap selectors
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(4.f,2.f));
        {
            ui::FontScope f(11);
            ImGui::TextDisabled("%s",zh?"视野缩放":"Zoom");
            const float bw=(right_w-8.f)/3.f;
            const char* z_zh[]{"1x 全景","2x 精调","4x 微距"};
            const char* z_en[]{"1x Wide","2x Mid","4x Fine"};
            for(int z=0;z<3;++z){
                if(z)ImGui::SameLine(0,4.f);
                if(ui::choice((zh?z_zh:z_en)[z],stage_zoom_==z,ImVec2(bw,24.f)))stage_zoom_=z;
            }
            ImGui::TextDisabled("%s",zh?"网格吸附":"Grid snap");
            const char* g_zh[]{"自由","5cm","10cm"};
            const char* g_en[]{"Free","5cm","10cm"};
            for(int g=0;g<3;++g){
                if(g)ImGui::SameLine(0,4.f);
                if(ui::choice((zh?g_zh:g_en)[g],stage_grid_snap_==g,ImVec2(bw,24.f)))stage_grid_snap_=g;
            }
        }

        // Exact numeric nudge sliders
        auto nudge_row=[&](const char* id,const char* label,float& v,float lo,float hi,float step,const char* fmt){
            if(hi!=180.f){hi=stage_edit_limit(v,hi);lo=-hi;}
            ui::FontScope f(12);
            ImGui::Text("%s",label);ImGui::SameLine();
            char vb[24]{};std::snprintf(vb,sizeof(vb),fmt,v);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+(std::max)(0.f,right_w-ImGui::CalcTextSize(label).x-ImGui::CalcTextSize(vb).x-70.f));
            ImGui::TextColored(actor_text_col(sl),"%s",vb);
            ImGui::SameLine(0,4.f);
            if(ImGui::Button((std::string("-##m")+id).c_str(),ImVec2(22.f,19.f))){
                v=std::clamp(v-step,lo,hi);++s.slot_placement(sl);dirty_mask|=(1<<sl);
            }
            ImGui::SameLine(0,2.f);
            if(ImGui::Button((std::string("+##p")+id).c_str(),ImVec2(22.f,19.f))){
                v=std::clamp(v+step,lo,hi);++s.slot_placement(sl);dirty_mask|=(1<<sl);
            }
            if(ui::slider((std::string("##bs_")+id).c_str(),&v,lo,hi,right_w)){
                ++s.slot_placement(sl);dirty_mask|=(1<<sl);
            }
        };
        nudge_row("s",zh?"左右":"Side",s.slot_side(sl),-500.f,500.f,2.f,"%+.0f cm");
        nudge_row("f",zh?"前后":"Fwd",s.slot_forward(sl),-500.f,500.f,2.f,"%+.0f cm");
        nudge_row("h",zh?"高度":"Height",s.slot_height(sl),-250.f,250.f,2.f,"%+.0f cm");
        nudge_row("y",zh?"朝向":"Yaw",s.slot_yaw(sl),-180.f,180.f,5.f,"%.0f°");

        // Facing & Ground quick row
        const float half_r=(right_w-6.f)*0.5f;
        const float face_deg=wrap_deg(std::atan2(-s.slot_side(sl),-s.slot_forward(sl))*(180.f/3.14159265358979323846f));
        if(ui::choice(zh?"面向主角":"Face me",std::fabs(wrap_deg(s.slot_yaw(sl)-face_deg))<3.f,ImVec2(half_r,25.f))){
            s.slot_yaw(sl)=face_deg;++s.slot_placement(sl);dirty_mask|=(1<<sl);
        }
        ImGui::SameLine(0,6.f);
        if(ui::choice(zh?"自动贴地":"Ground",s.slot_snap(sl),ImVec2(half_r,25.f))){
            s.slot_snap(sl)=!s.slot_snap(sl);++s.slot_placement(sl);dirty_mask|=(1<<sl);
        }

        // Formation presets (2x2)
        {
            ui::FontScope f(11);
            ImGui::TextDisabled("%s",zh?"一键小队队形":"Squad formations");
        }
        const char* form_zh[]{"一字排开","半圆合影","V字小队","围坐聚会"};
        const char* form_en[]{"Line","Arc","V-Squad","Circle"};
        for(int fi=0;fi<4;++fi){
            if(fi==1||fi==3)ImGui::SameLine(0,6.f);
            if(ui::choice((zh?form_zh:form_en)[fi],false,ImVec2(half_r,25.f))){
                s.apply_formation(fi);dirty_mask|=0x7;
            }
        }
        ImGui::PopStyleVar(2);
        ImGui::PopItemWidth();
        ImGui::EndGroup();

        if(dirty_mask||restart_mask){
            std::scoped_lock lock(d.mutex);
            if(rev==d.revision){
                const bool starting=enabled&&!d.enabled;
                d.enabled=enabled;
                for(int i=0;i<duo::max_guests;++i){
                    if(!(dirty_mask&(1<<i))||slot_revs[i]!=d.slots[i].revision)continue;
                    const bool restart=(restart_mask&(1<<i))!=0;
                    if(restart)d.scene.extra[i-1]=std::move(s.extra[i-1]);
                    else{
                        if(live[i].valid&&s.slot_snap(i))s.slot_height(i)=0;
                        d.scene.copy_slot_placement(i,s);
                    }
                    if(!starting)d.update_slot(i,restart);
                }
                if(restart_mask && d.scene.mirror && !st.loading){
                    const auto* body=wuwa_live_catalog::catalog.active_body(st.active_asset_path);
                    if(body && d.scene.accepts_any(*body)){
                        d.scene.link_motion(*body,wuwa_live_state::bus.library_rate_percent.load()*.01f,d.scene.main.time,st.paused);
                        d.update(starting);
                        return;
                    }
                }
                if(starting)d.update(true);
            }
        }
    }

    // Free-choice interaction pair selector: Pick ANY active Actor A (initiator) and ANY active Actor B (receiver).
    bool render_pair_selector(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,wuwa_live_duo::Scene& s,float width){
        namespace ui=wuwa_live_ui;
        const bool zh=lang==0;
        bool changed=false;
        s.normalize_pair();

        // Collect all currently active actors on stage (-1, 0, and active 1/2)
        int actors[4]{};
        int count=0;
        actors[count++]=-1;
        for(int i=0;i<wuwa_live_duo::max_guests;++i)if(s.slot_active(i))actors[count++]=i;

        if(ui::section("##squad_pair_select")){
            const float swap_w=zh?62.f:64.f;
            {
                ui::FontScope f(12);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(zh?"选择互动双方（支持任意两人）":"Choose interaction pair (any 2 actors)");
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetWindowWidth()-ImGui::GetStyle().WindowPadding.x-swap_w-10.f);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(4.f,2.f));
                if(ui::choice(zh?"互换":"Swap",false,ImVec2(swap_w,22.f))){
                    s.swap_pair();changed=true;
                }
                ImGui::PopStyleVar();
            }
            const float row_avail=ImGui::GetContentRegionAvail().x;
            const float lbl_w=zh?52.f:46.f;
            const float pill_w=(row_avail-lbl_w-float(count-1)*4.f)/float(count);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(3.f,3.f));

            auto draw_row=[&](const char* row_lbl,int& current,int other_val,const char* id_prefix){
                {
                    ui::FontScope f(12);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextDisabled("%s",row_lbl);
                }
                ImGui::SameLine(lbl_w+8.f);
                for(int k=0;k<count;++k){
                    if(k)ImGui::SameLine(0,4.f);
                    const int a=actors[k];
                    const bool sel=(current==a);
                    const bool dis=(other_val==a);
                    const std::string tag=actor_tag(a,zh);
                    ImGui::BeginDisabled(dis);
                    if(sel){
                        ImGui::PushStyleColor(ImGuiCol_Button,actor_sel_bg(a));
                        ImGui::PushStyleColor(ImGuiCol_Border,actor_accent(a));
                        ImGui::PushStyleColor(ImGuiCol_Text,actor_text_col(a));
                    }
                    if(ImGui::Button((tag+"###"+id_prefix+std::to_string(k)).c_str(),ImVec2(pill_w,26.f))){
                        current=a;changed=true;
                    }
                    if(sel)ImGui::PopStyleColor(3);
                    ImGui::EndDisabled();
                }
            };

            draw_row(zh?"主动方":"Actor A",s.pair_a,s.pair_b,"pa_");
            draw_row(zh?"被动方":"Actor B",s.pair_b,s.pair_a,"pb_");
            ImGui::PopStyleVar();

            if(s.pair_a>=0&&s.pair_b>=0){
                ui::FontScope f(11);
                ImGui::TextColored(ImVec4(.88f,.78f,.50f,1.f),"%s",
                    zh?"主角未参演 · 两位搭档互动时主角可自由走动拍照":"Player free to walk & shoot while companions interact");
            }
        }
        ui::end_section();
        (void)st;(void)width;
        return changed;
    }

    std::array<char,64> scene_name_{};
    std::vector<std::wstring> scenes_;
    std::string scene_message_;

    void render_duo(const wuwa_live_state::RuntimeStatus& st,uint32_t lang,uint64_t texture) {
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        using Files=wuwa_live_pose::PoseFiles;
        auto& d=duo::desk;
        auto& bus=wuwa_live_state::bus;
        const bool zh=lang==0;
        const float width=ImGui::GetContentRegionAvail().x;
        const bool ready=st.in_world&&st.host_ready&&!st.faulted&&wuwa_live_settings::store.get().enabled;
        duo::Scene s;
        int rev=0;
        std::array<int,duo::max_guests> sessions{};
        std::array<bool,duo::max_guests> visibles{};
        std::array<bool,duo::max_guests> aways{};
        StageLivePoses live{};
        std::array<int,duo::max_guests> slot_revs{};
        std::array<float,duo::max_guests> lengths{};
        bool enabled=false,moving=false;
        float primary=0;
        std::string message;
        {
            std::scoped_lock lock(d.mutex);
            s=d.scene;enabled=d.enabled;message=d.status;rev=d.revision;
            primary=d.primary_length;moving=d.moving;
            sessions[0]=d.session;visibles[0]=d.visible;aways[0]=d.away;lengths[0]=d.guest_length;
            for(int i=0;i<duo::max_guests;++i){
                slot_revs[i]=d.slots[i].revision;
                if(d.slots[i].away)live[i]=d.slots[i].live;
            }
            for(int i=1;i<duo::max_guests;++i){
                sessions[i]=d.slots[i].session;
                visibles[i]=d.slots[i].visible;
                aways[i]=d.slots[i].away;
                lengths[i]=d.slots[i].length;
            }
        }
        s.normalize_pair();
        if(selected_actor_>=0&&!s.slot_active(selected_actor_))selected_actor_=0;
        if(stage_slot_<0||stage_slot_>=duo::max_guests||!s.slot_active(stage_slot_))stage_slot_=0;

        int dirty_mask=0,restart_mask=0;
        bool global_changed=false,global_restart=false;
        const auto* active=wuwa_live_catalog::catalog.active_body(st.active_asset_path);
        const auto relink=[&](){
            if(!s.mirror||!enabled||!active||st.loading||!s.accepts_any(*active))return;
            s.link_motion(*active,bus.library_rate_percent.load()*.01f,s.main.time,st.paused);
        };

        const bool holding=enabled&&s.hand!=0;

        const bool initial_enabled=enabled;
        // 1. Shared four-slot strip.
        const int card_res=render_squad_stage_cards(st,lang,texture,s,enabled,active);
        if(card_res){
            dirty_mask|=(card_res&0x7);
            restart_mask|=((card_res>>8)&0x7);
            if(enabled&&!initial_enabled){global_changed=global_restart=true;}
            if((card_res&(0x7<<8))&&s.mirror){relink();dirty_mask|=0x7;}
        }

        // 2. Primary Squad Control Strip
        if(!holding){
            const float start_w=zh?112.f:116.f;
            const float mirror_w=zh?80.f:80.f;
            ImGui::BeginDisabled(!enabled&&!ready);
            if(ui::choice(enabled?(zh?"结束同台":"End Stage"):(zh?"开始同台":"Start Stage"),enabled,ImVec2(start_w,30.f))){
                enabled=!enabled;global_restart=global_changed=true;
                s.main={};s.cue=s.transport=0;
                for(int i=0;i<duo::max_guests;++i){
                    auto& gt=s.slot_track(i);
                    gt.paused=false;gt.time=0;gt.seek=0;gt.step=0;
                }
                if(enabled){
                    if(s.mirror)for(int i=0;i<duo::max_guests;++i)s.slot_track(i).action.clear();
                    relink();
                }else{
                    partner_picker_open_=false;
                    stage_expanded_=false;
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0,6.f);
            if(ui::choice(zh?"镜像同步":"Mirror",s.mirror,ImVec2(mirror_w,30.f))){
                s.mirror=!s.mirror;dirty_mask|=0x7;
                if(s.mirror){s.delay=0;relink();}
            }
            bool any_away=false;
            for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i)&&aways[i])any_away=true;
            if(enabled&&any_away&&!global_restart){
                ImGui::SameLine(0,6.f);
                ImGui::BeginDisabled(moving);
                if(ui::choice(zh?"全员召回":"Recall all",true,ImVec2(zh?86.f:92.f,30.f))){
                    s.apply_formation(0);
                    dirty_mask|=0x7;
                }
                ImGui::EndDisabled();
            }

            if(partner_picker_open_){
                if(render_partner_avatar_picker(lang,texture,s,picker_slot_)){
                    relink();
                    dirty_mask|=0x7;
                    restart_mask|=(1<<picker_slot_);
                }
            }

            if(enabled&&any_away&&!global_restart){
                ui::muted(moving?(zh?"搭档原地等候中":"Companions stay in place")
                    :(zh?"已走开 · 点「全员召回」将场上角色拉回身旁":"Companions stayed behind · click Recall all"));
            }else if(!message.empty()){
                const char* hint=message.c_str();
                if(s.kind>=duo::Piggyback&&message=="HAND_RANGE")hint=zh?"身高差或地形超出当前动作范围":"Height or terrain out of range";
                else if(s.kind>=duo::Piggyback&&message=="HAND_LOST")hint=zh?"动作已中止，请站稳后重试":"Stopped. Stand still and retry.";
                else if(s.kind==2&&message=="HAND_RANGE")hint=zh?"当前身高差或地形不适合公主抱":"Height or terrain unsuitable for a carry";
                else if(s.kind==2&&message=="HAND_LOST")hint=zh?"公主抱已中止，请站稳后重试":"Carry stopped. Stand still and retry.";
                else if(s.kind==1&&message=="HAND_RANGE")hint=zh?"当前身高差或地形不适合拥抱":"Too far apart for a hug";
                else if(s.kind==1&&message=="HAND_LOST")hint=zh?"拥抱已中止，请站稳后重试":"Hug stopped. Stand still and retry.";
                else if(message=="HAND_RANGE")hint=zh?"当前身高或地形不适合低位牵手":"Height or terrain out of reach";
                else if(message=="HAND_LOST")hint=zh?"牵手已中止，请站稳后重试":"Contact lost. Stand still and retry.";
                else if(message=="PAIR_PROPS")hint=zh?"含道具或特效 · 已改为同向合演":"Props or effects · matching motion";
                else if(message=="PAIR_UNAVAILABLE")hint=zh?"当前骨架无法进行双人互动":"Pair pose unavailable";
                else if(message=="NO_GROUND")hint=zh?"未找到地面，沿用主角高度":"Ground not found";
                else if(zh){
                    if(message=="FIRST_PERSON")hint="切回第三人称后可开始同台";
                    else if(message=="COMBAT")hint="战斗中已退出同台";
                    else if(message=="CINEMA")hint="请先退出电影模式";
                    else if(message=="PLOT"||message=="PHOTO")hint="当前场景不支持同台";
                    else if(message=="MOVE_STATE"||message=="MOVE_INPUT"||message=="POSITION_STATE")hint="请站稳后重新开始";
                }
                ui::muted(hint);
            }else if(enabled&&!visibles[0]){
                ui::muted(zh?"正在准备场上角色…":"Preparing stage actors...");
            }
        }

        {
            ImGui::Separator();
            ImGui::PushID(duo_page_);
            if(duo_page_==0){
                const float half=(width-6.f)*.5f;
                if(!enabled){
                    ui::muted(zh?"同台仅同步动作。双人互动请使用自由演员。":"Use the free cast for pair interactions.");
                }else{
                    ImGui::TextUnformatted(zh?"搭档延迟":"Companion delay");
                    ImGui::SameLine();ImGui::Text("%.2f s",s.delay);
                    if(ui::slider("##lag",&s.delay,0.f,5.f))dirty_mask|=0x7;
                    const auto* body=wuwa_live_catalog::catalog.active_body(st.active_asset_path);
                    bool any_sync=false;
                    for(int i=0;i<duo::max_guests;++i)if(visibles[i]&&lengths[i]>0){any_sync=true;break;}
                    const bool both=enabled&&any_sync&&!global_restart&&!st.loading&&body&&primary>0;
                    if(both){
                        auto cue=[&](float time,bool hold){
                            s.main.action=body->id;
                            const float rate=bus.library_rate_percent.load()*.01f;
                            s.main.rate=rate;
                            for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i))s.slot_track(i).rate=rate;
                            s.together(time,hold);dirty_mask|=0x7;
                        };
                        if(ui::choice(zh?"全员从头合演":"Sync start all",false,ImVec2(half,32.f)))cue(0,false);
                        ImGui::SameLine(0,6.f);
                        if(ui::choice(st.paused?(zh?"一起继续":"Resume all"):(zh?"一起暂停":"Pause all"),st.paused,ImVec2(half,32.f))){
                            s.main.paused=!st.paused;
                            for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i))s.slot_track(i).paused=s.main.paused;
                            ++s.transport;dirty_mask|=0x7;
                        }
                        if(ui::slider("##both",&s.main.time,0,(std::max)(primary,.001f)))cue(s.main.time,true);
                        ImGui::Text("%.2f / %.2f s",s.main.time,primary);
                        ui::muted(zh?"进度以主角为准":"Player timeline");
                    }else ui::muted(zh?"在「动作」页给场上角色选好动作后可在此全员同步合演":"Assign motions on the Motion tab to sync squad");
                }
            }else if(duo_page_==1){
                // --- Tab 1: 站位 (Larger 2D Interactive Top-Down Stage Radar + Big Stage Popout Button) ---
                auto draft=s;
                seed_stage_positions(draft,live,dirty_mask);
                const int edited=render_2d_placement_stage(st,lang,texture,draft,width);
                if(edited&&!dirty_mask&&!restart_mask&&!global_changed){
                    std::scoped_lock lock(d.mutex);
                    if(rev==d.revision){
                        for(int i=0;i<duo::max_guests;++i){
                            if(!(edited&(1<<i))||!s.slot_active(i)||slot_revs[i]!=d.slots[i].revision)continue;
                            if(live[i].valid&&draft.slot_snap(i))draft.slot_height(i)=0;
                            d.scene.copy_slot_placement(i,draft);
                            d.update_slot(i);
                        }
                    }
                }else{
                    for(int i=0;i<duo::max_guests;++i)
                        if(edited&(1<<i))s.copy_slot_placement(i,draft);
                    dirty_mask|=edited;
                }
            }else if(duo_page_==2||duo_page_==3){
                // --- Tab 2: 动作 / Tab 3: 表情 (Scoped to selected_actor_: -1 Player, 0..2 Partner 1..3) ---
                const bool is_guest=(selected_actor_>=0);
                const int slot=is_guest?selected_actor_:0;
                const bool slot_visible=!is_guest||visibles[slot];
                if(!enabled&&is_guest){
                    ui::muted(zh?"请先点上方「开始同台」生成搭档，再为其配置动作或表情":"Click Start Stage above to spawn companions first");
                }
                ImGui::BeginDisabled((!enabled&&is_guest)||(enabled&&is_guest&&(!slot_visible||global_restart||(restart_mask&(1<<slot)))));
                ImGui::PushID(selected_actor_+10);
                auto target=st;
                const bool mirror_linked=s.mirror;
                auto& t=(is_guest&&!(duo_page_==2&&mirror_linked))?s.slot_track(slot):s.main;
                if(is_guest){
                    const auto& r=duo::roles[s.slot_model(slot)];
                    target.role_id=r.id;target.skin_id=0;target.mesh_path=r.mesh;target.skeleton_path=r.skeleton;
                    target.last_error.clear();target.stage="STUDIO";
                }
                if(duo_page_==2){
                    float duration=(is_guest&&!mirror_linked)?lengths[slot]:primary;
                    if(!is_guest||mirror_linked){
                        t.paused=st.paused;t.rate=bus.library_rate_percent.load()*.01f;
                        if(!st.loading)t.action=active?active->id:"";
                    }
                    ImGui::BeginDisabled(duration<=0);
                    if(ui::choice(t.paused?(zh?"继续":"Play"):(zh?"暂停":"Pause"),t.paused,ImVec2(64.f,30.f))){
                        t.paused=!t.paused;
                        if(!mirror_linked)s.cue=0;
                        if(mirror_linked){
                            for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i))s.slot_track(i).paused=t.paused;
                            ++s.transport;dirty_mask|=0x7;
                        }
                        else if(!is_guest){bus.request_toggle_pause();dirty_mask|=1;}
                        else dirty_mask|=(1<<slot);
                    }
                    ImGui::SameLine();
                    auto seek=[&](float time,int step=0){
                        time=std::clamp(time,0.f,(std::max)(0.f,duration-.001f));
                        if(mirror_linked){
                            s.together(time,true);
                            s.main.step=step;
                            for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i))s.slot_track(i).step=step;
                            dirty_mask|=0x7;
                        }
                        else{s.cue=0;t.step=step;t.time=time;t.paused=true;++t.seek;dirty_mask|=(is_guest?(1<<slot):1);}
                    };
                    if(ImGui::Button(zh?"上一帧":"-1f"))seek(t.time,-1);
                    ImGui::SameLine();if(ImGui::Button(zh?"下一帧":"+1f"))seek(t.time,1);
                    ImGui::SameLine();ImGui::Text("%.2f / %.2f",t.time,duration);
                    ImGui::SameLine();
                    if(ImGui::Button(zh?"回到待机":"Reset pose")){
                        if(!is_guest||mirror_linked)bus.request_stop();
                        auto reset=[](duo::Track& track){
                            track.action.clear();track.time=0;track.paused=false;track.step=0;track.seek=0;
                        };
                        if(is_guest||mirror_linked){
                            if(mirror_linked){for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i)){reset(s.slot_track(i));dirty_mask|=(1<<i);}}
                            else{reset(s.slot_track(slot));dirty_mask|=(1<<slot);}
                        }
                        if(!is_guest||mirror_linked){reset(s.main);dirty_mask|=1;}
                        s.cue=0;
                    }
                    if(ui::slider("##scrub",&t.time,0,(std::max)(duration,.001f)))seek(t.time);
                    ImGui::EndDisabled();
                    ImGui::Text("%.2f×",t.rate);ImGui::SameLine();
                    if(ui::slider("##duo_rate",&t.rate,.25f,2.f,width-86.f)){
                        if(mirror_linked){for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i)){s.slot_track(i).rate=t.rate;dirty_mask|=(1<<i);}}
                        if(!is_guest||mirror_linked){bus.request_set_rate(t.rate);library_rate_=t.rate;dirty_mask|=1;}
                        else dirty_mask|=(1<<slot);
                    }
                    ImGui::Separator();
                    if(is_guest)swap_partner_filter(slot);
                    if(current_role_filter_)source_role_=target.role_id;
                    library_entry_=t.action;
                    DuoPicker picker{s,st,selected_actor_};
                    render_actions_inline(target,lang,ready,texture,&picker);
                    if(is_guest)swap_partner_filter(slot);
                    if(picker.picked){
                        if(mirror_linked)dirty_mask|=0x7;
                        else{
                            s.cue=0;
                            if(is_guest){t.seek=0;dirty_mask|=(1<<slot);}
                            else dirty_mask|=1;
                        }
                    }
                }else if(is_guest){
                    auto& guest=wuwa_live_state::guest_buses[slot];
                    auto& gedit=wuwa_live_face::guest_editors[slot];
                    auto schema=guest.read_face_schema();
                    auto has=[&](const char* key){return std::find(schema.channels.begin(),schema.channels.end(),key)!=schema.channels.end();};
                    target.face_capabilities=(has("E_Close_L")||has("E_Smile_L")?1:0)|(has("E_Close_R")||has("E_Smile_R")?2:0)
                        |(has("B_Puzzled_L")&&has("B_Puzzled_R")?4:0);
                    guest.update_status(target);
                    if(visibles[slot]&&schema.matches(target)&&sessions[slot]!=editor_sessions_[slot]){
                        gedit.restore_scene(t.face,target.role_id);
                        editor_sessions_[slot]=sessions[slot];
                    }
                    auto before=guest.read_commands().second.seq;
                    gedit.draw_inline(lang);
                    auto face=guest.read_commands().second;
                    if(face.seq!=before){t.face=face.asset_path;dirty_mask|=(1<<slot);}
                }else{
                    wuwa_live_face::editor.draw_inline(lang);
                }
                ImGui::PopID();ImGui::EndDisabled();
            }else if(duo_page_==5){
                ui::line(zh?"自由摆姿":"Free posing");
                ImGui::TextWrapped("%s",zh?"骨骼精调需要自由演员。关闭玩家参与可恢复暂存的演员和姿势。":"Bone controls require a free actor. Leave player participation to return to your cast.");
                ImGui::BeginDisabled(holding||!ready);
                if(parked_.active()){
                    if(ui::choice(zh?"恢复自由布景":"Restore free cast",false,ImVec2(width,30)))participation(false);
                }else{
                    ImGui::TextWrapped("%s",zh?"可带入搭档的服装、表情和兼容动作。站位限制在自由舞台范围内，不复制玩家。":"Copy partners, expressions and compatible motions within stage bounds. The player stays out.");
                    if(ui::choice(zh?"将搭档转为自由演员":"Pose partners",false,ImVec2(width,30)))pose_partners();
                }
                ImGui::EndDisabled();
            }else{
                // --- Tab 4: 场景 (2~4 Character Squad Scenes, compatible with Duo1/Duo2) ---
                ImGui::SetNextItemWidth(width-88.f);
                ui::input_with_hint("##scene_name",zh?"场景名称":"Scene name",scene_name_.data(),scene_name_.size());
                ImGui::SameLine(0,6.f);
                bool any_away_save=false;
                for(int i=0;i<duo::max_guests;++i)if(s.slot_active(i)&&aways[i])any_away_save=true;
                const bool placement_fits_save=s.placement_fits_save();
                ImGui::BeginDisabled(!visibles[0]||!enabled||st.loading||!ready||any_away_save||!placement_fits_save);
                if(ImGui::Button(zh?"保存":"Save",ImVec2(82.f,32.f))){
                    const auto* entry=wuwa_live_catalog::catalog.active_body(st.active_asset_path);
                    s.main.action=entry?entry->id:"";
                    s.main.paused=st.paused;s.main.rate=bus.library_rate_percent.load()*.01f;
                    s.main.face=st.expression_id?bus.read_commands().second.asset_path:"M|CLEAR";
                    if(!s.main.face.starts_with("M|"))s.main.face="M|CLEAR";
                    bool ok=(!st.playing||entry)&&d.files.save_text(Files::wide(scene_name_.data()),s.encode(st.mesh_path));
                    scene_message_=ok?(zh?"已保存多人场景":"Squad scene saved"):(zh?"请检查名称、重名或当前动作":"Check name, duplicate or motion");
                    if(ok)scenes_=d.files.list();
                }
                ImGui::EndDisabled();
                if(any_away_save)ui::muted(zh?"先全员召回或重新站位，再保存场景":"Recall or reposition before saving");
                else if(!placement_fits_save)ui::muted(zh?"站位超出场景保存范围，请先调整位置":"Reposition companions within the saved scene range");
                if(!scene_message_.empty())ImGui::TextWrapped("%s",scene_message_.c_str());
                ui::muted(zh?"支持保存 2~4 人小队与旧版双人场景 · 按主角与服装匹配":"Saves 2-4 actor squad & legacy duo scenes");
                ImGui::BeginDisabled(!ready);
                for(const auto& name:scenes_){
                    if(!ImGui::Button(Files::utf8(name).c_str(),ImVec2(width,32.f)))continue;
                    std::string text;duo::Scene loaded;
                    if(!d.files.load_text(name,text)||!duo::Scene::decode(text,st.mesh_path,loaded)){
                        scene_message_=zh?"主角或服装不符，或场景无效":"Mismatched player, outfit or invalid scene";continue;
                    }
                    auto* e=wuwa_live_catalog::catalog.find_by_id(loaded.main.action);
                    auto path=e?wuwa_live_catalog::catalog.library_command(*e,st.role_id,st.skeleton_path,1):std::string{};
                    if(e&&path.empty()){scene_message_=zh?"主角动作不可用":"Unavailable motion";continue;}
                    loaded.main.seek=s.main.seek+1;
                    for(int i=0;i<duo::max_guests;++i)if(loaded.slot_active(i))loaded.slot_track(i).seek=1;
                    s=std::move(loaded);enabled=global_restart=global_changed=true;
                    bus.request_set_rate(s.main.rate);library_rate_=s.main.rate;
                    if(e)bus.request_play(path,1);else bus.request_stop();
                    wuwa_live_face::editor.restore_scene(s.main.face,st.role_id);
                    bus.request_face(s.main.face.empty()?"M|CLEAR":s.main.face);
                    scene_message_=zh?"已请求恢复多人场景":"Restoring squad scene";
                }
                ImGui::BeginDisabled(holding);
                if(ui::choice(zh?"查看自由演员场景与姿势":"Open free cast scenes and poses",false,ImVec2(width,28)))participation(false);
                ImGui::EndDisabled();
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }

        if(global_changed||dirty_mask||restart_mask){
            std::scoped_lock lock(d.mutex);
            if(rev==d.revision){
                if(global_changed||global_restart){
                    for(int i=0;i<duo::max_guests;++i){
                        if(s.slot_track(i).action!=d.scene.slot_track(i).action){
                            if(i==0){d.guest_length=0;d.visible=false;}
                            d.slots[i].length=0;d.slots[i].visible=false;
                        }
                    }
                    d.scene=std::move(s);
                    d.enabled=enabled;
                    d.update(global_restart);
                }else{
                    for(int i=0;i<duo::max_guests;++i){
                        if(s.slot_track(i).action!=d.scene.slot_track(i).action){
                            if(i==0){d.guest_length=0;d.visible=false;}
                            d.slots[i].length=0;d.slots[i].visible=false;
                        }
                    }
                    d.scene=std::move(s);
                    d.enabled=enabled;
                    for(int i=0;i<duo::max_guests;++i){
                        if((dirty_mask&(1<<i))||(restart_mask&(1<<i))){
                            d.update_slot(i,(restart_mask&(1<<i))!=0);
                        }
                    }
                }
            }
        }
    }
