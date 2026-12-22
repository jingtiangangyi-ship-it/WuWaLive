    bool full_rig_=false,face_panel_=false;
    bool isolate_hand_=true;
    int studio_size_=3,detail_group_=-1,detail_pick_=-1;
    void editor_size(bool zh){
        const char* names[]{"半屏","大窗","全屏","小窗","Half","Large","Full","Small"};
        ImGui::SetNextItemWidth(83);
        if(ImGui::BeginCombo("##editor_size",names[studio_size_+(zh?0:4)])){
            for(int i:{3,1,0,2})
                if(ImGui::Selectable(names[i+(zh?0:4)],studio_size_==i))studio_size_=i;
            ImGui::EndCombo();
        }
    }
    bool shift_detail_=false,tip_drag_=false;
    std::vector<int> detail_list_;
    void select_detail(int item,bool focus){
        detail_pick_=item;
        if(focus&&item>=0){
            viewport_.focus=52+wuwa_live_pose::details[item].index;
            viewport_.zoom=detail_group_==0?11.f:detail_group_==4?13.f:4.f;
            viewport_.dirty=true;
        }
    }
    void detail_group(int group){
        using namespace wuwa_live_pose;
        viewport_.solo=0;
        detail_group_=group;detail_list_.clear();detail_pick_=-1;
        const auto& rig=detail_rigs[viewport_.request->model];
        for(int i=rig.start;i<rig.end;++i)if(details[i].group==group)detail_list_.push_back(i);
        shift_detail_=group==0||(!pose_mode_&&group<4);
        if(!detail_list_.empty())select_detail(detail_list_.front(),false);
        face_panel_=group==0;
        viewport_.home();
        if(group==0||group==1){viewport_.focus=5;viewport_.zoom=group==0?8.f:5.f;}
        if(group==4)select_detail(detail_pick_,true);
    }
    bool modify_detail(JointOffsets& values,wuwa_live_pose::BoneChange item){
        using namespace wuwa_live_pose;
        int at=values.find(item.index);
        if(!adjusted(item.rotation)&&!adjusted(item.shift)){
            if(at<0)return false;
            values.changes[at]=values.changes[--values.used];
            return true;
        }
        if(at<0){
            if(values.used==int(values.changes.size()))return false;
            at=values.used++;
        }
        values.model=viewport_.request->model;
        values.changes[at]=item;
        return true;
    }
    wuwa_live_pose::BoneChange detail_value(const JointOffsets& values)const{
        int index=wuwa_live_pose::details[detail_pick_].index,at=values.find(index);
        return at<0?wuwa_live_pose::BoneChange{index,{},{}}:values.changes[at];
    }
    std::string detail_label(int k,bool zh,bool localized=false)const{
        const auto& bone=wuwa_live_pose::details[k];
        if(bone.group==6||!zh||(pose_mode_==2&&!localized))return bone.name;
        static constexpr const char* groups[]{"面部","发束","裙摆","饰品","指腕","辅助骨"};
        std::string_view raw=bone.name;
        auto has=[&](const char* text){return raw.find(text)!=std::string_view::npos;};
        const char* region=has("Cheek")?"脸颊":has("FaceLine")?"脸型":has("Eyebrow")?"眉毛":has("EyeLine")?"眼周":
            has("Mouth")?"嘴部":has("LiuHai")?"刘海":has("fabin")?"鬓发":has("ErHuan")?"耳环":
            has("UpArmTwist")?"上臂扭转":has("ForeTwist")?"前臂扭转":has("ThighTwist")?"大腿扭转":
            has("CalfTwist")?"小腿扭转":has("HandTwist")?"腕部扭转":has("Calf")?"小腿修形":
            has("_Leg_")?"髋部修形":has("Chest")?"胸部修形":has("Shoulder")?"肩部修形":
            has("Knee")?"膝部修形":has("_Elbow_")?"肘部修形":has("Pelvis")?"骨盆修形":groups[bone.group];
        const char* side=has("_L_")||raw.ends_with("_L")||raw.starts_with("Bip001L")||raw.starts_with("L_")?"左":has("_R_")||raw.ends_with("_R")||raw.starts_with("Bip001R")||raw.starts_with("R_")?"右":"";
        const auto& rig=wuwa_live_pose::detail_rigs[viewport_.request->model];
        return std::string(side)+region+" "+std::to_string(k-rig.start+1);
    }
    bool detail_map(JointOffsets& values,ImDrawList* draw,ImVec2 start,float w,float h,bool over,bool zh){
        using namespace wuwa_live_pose;
        auto& view=viewport_;
        const auto& io=ImGui::GetIO();
        auto point=[&](int i){
            auto p=view.joint(i);
            return ImVec2(start.x+p.x*w/view.width,start.y+p.y*h/view.height);
        };
        int hover=-1;
        float distance=13;
        auto exposed=[&](int i){return xray_||view.visible(i,detail_group_==0?3.f:2.6f);};
        if(over&&!pose_mode_){
            auto hit=view.surface((io.MousePos.x-start.x)*view.width/w,(io.MousePos.y-start.y)*view.height/h);
            for(int k:detail_list_)if(details[k].index==hit.bone&&exposed(hit.bone)){hover=k;break;}
        }
        if(view.markers)for(int k:detail_list_){
            const int i=details[k].index,parent=view.bones[i].parent;
            if(!exposed(i))continue;
            auto p=point(i);
            if(parent>=0&&detail_group_!=0&&exposed(parent)&&(pose_mode_||detail_pick_==k))draw->AddLine(point(parent),p,IM_COL32(91,211,225,105),1.4f);
            const auto d=std::hypot(io.MousePos.x-p.x,io.MousePos.y-p.y);
            if(over&&d<distance){distance=d;hover=k;}
            draw->AddCircleFilled(p,5.5f,IM_COL32(14,28,40,185));
            draw->AddCircleFilled(p,4,values.find(i)>=0?IM_COL32(255,176,81,255):IM_COL32(112,217,239,220));
        }
        if(view.markers&&detail_pick_>=0&&exposed(details[detail_pick_].index))draw->AddCircle(point(details[detail_pick_].index),10,IM_COL32_WHITE,20,2);
        if(rings_&&!shift_detail_&&detail_pick_>=0&&(grabbed_axis_>=0||exposed(details[detail_pick_].index))){
            auto v=detail_value(values);
            if(rotation_tool(draw,start,v.index,v.rotation,over)){
                view.grab=false;
                return ImGui::IsMouseDragging(0,2)&&modify_detail(values,v);
            }
        }
        if(hover>=0){
            draw->AddCircle(point(details[hover].index),12,IM_COL32(255,206,99,255),24,2);
            ImGui::SetTooltip("%s",detail_label(hover,zh).c_str());
        }
        if(ImGui::IsItemClicked(0)||ImGui::IsItemClicked(1)){
            view.grab=hover>=0;
            if(view.grab)select_detail(hover,ImGui::IsMouseDoubleClicked(0));
        }
        bool right=ImGui::IsMouseDown(1);
        if(!ImGui::IsItemActive()||!ImGui::IsMouseDragging(right?1:0,2))return false;
        view.dirty=true;
        if(view.grab&&detail_pick_>=0){
            auto v=detail_value(values);
            if(shift_detail_){
                const int parent=view.bones[v.index].parent;
                auto delta=right?view.front*io.MouseDelta.y:view.right*io.MouseDelta.x-view.up*io.MouseDelta.y;
                delta=rotate(inverse(view.world[parent].rotation),delta)*((io.KeyShift||bone_fine_?32.f:190.f)/(h*view.zoom));
                const float limit=detail_group_==0?1.5f:10.f;
                v.shift=v.shift+delta;
                for(auto p:{&v.shift.x,&v.shift.y,&v.shift.z})*p=std::clamp(*p,-limit,limit);
            }else drag_joint(v.rotation,right);
            return modify_detail(values,v);
        }
        if(right){
            view.focus=-2;
            view.center=view.center+(view.up*io.MouseDelta.y-view.right*io.MouseDelta.x)*(190.f/(view.zoom*h));
        }else{
            view.yaw+=io.MouseDelta.x*.01f;
            view.pitch=std::clamp(view.pitch+io.MouseDelta.y*.01f,-1.55f,1.55f);
        }
        return false;
    }
    bool detail_controls(JointOffsets& values,float width,bool zh){
        namespace ui=wuwa_live_ui;
        using namespace wuwa_live_pose;
        bool changed=false;
        if(detail_group_==2){
            if(fabric_supported(viewport_.request->model))
                changed|=ui::check(zh?"衣发物理":"Cloth and hair physics",&values.fabric);
            if(wuwa_live_pose::skirt_supported(viewport_.request->model)){
                bool fitted=values.skirt.x>0||values.skirt.y>0;
                ImGui::BeginDisabled(!viewport_.prepared);
                if(ui::choice(zh?"整理衣摆":"Fit clothing",fitted,ImVec2((width-6)*.5f,25))){
                    auto previous=values.skirt;
                    fit_skirt(values);
                    changed|=previous.x!=values.skirt.x||previous.y!=values.skirt.y;
                }
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"按双腿角度整理裙摆、衣襟或腰饰，保留手动偏移":"Fit panels and waist accessories to raised legs. Keeps manual edits.");
                ImGui::SameLine(0,6);
                ImGui::BeginDisabled(!fitted);
                if(ui::choice(zh?"取消整理":"Clear fit",false,ImVec2((width-6)*.5f,25))){
                    values.skirt={};changed=true;
                }
                ImGui::EndDisabled();
                ImGui::EndDisabled();
            }
        }
        if(detail_pick_<0){
            ImGui::TextWrapped("%s",zh?"该模型没有此类可编辑骨骼":"No matching bones on this model");
            return changed;
        }
        ImGui::Text(zh?"骨骼 %d · 已调 %d/128":"Bones %d · edited %d/128",int(detail_list_.size()),values.used);
        ImGui::SetNextItemWidth(width);
        if(ImGui::BeginCombo("##bones",detail_label(detail_pick_,zh).c_str())){
            for(int k:detail_list_){
                if(ImGui::Selectable(detail_label(k,zh).c_str(),k==detail_pick_))select_detail(k,true);
                if(k==detail_pick_)ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if(ui::choice(zh?"旋转":"Rotate",!shift_detail_,ImVec2(width*.48f,26)))shift_detail_=false;
        ImGui::SameLine();
        if(ui::choice(zh?"移动":"Move",shift_detail_,ImVec2(width*.48f,26)))shift_detail_=true;
        if(detail_group_==6)ImGui::TextWrapped("%s",zh?"无直接蒙皮权重，可能只影响子骨或挂件。":"No direct weights. May only affect children or attachments.");
        auto change=detail_value(values);
        auto& v=shift_detail_?change.shift:change.rotation;
        bool update=false;
        int axis=0;
        for(auto* f:{&v.x,&v.y,&v.z}){
            ImGui::PushID(axis);
            const float limit=shift_detail_?(detail_group_==0?1.5f:10.f):180.f;
            ImGui::Text("%c  %+.2f %s",'X'+axis++,*f,shift_detail_?"cm":"°");
            const float step=shift_detail_?.01f:.1f;
            if(ui::choice("-",false,ImVec2(26,23))){*f=std::max(-limit,*f-step);update=true;}
            ImGui::SameLine(0,4);
            update|=ui::slider("##value",f,-limit,limit,width-60);
            ImGui::SameLine(0,4);
            if(ui::choice("+",false,ImVec2(26,23))){*f=std::min(limit,*f+step);update=true;}
            ImGui::PopID();
        }
        if(ui::choice(zh?"复位此骨骼":"Reset bone",false,ImVec2(width,25))){change.rotation={};change.shift={};update=true;}
        if(update)changed|=modify_detail(values,change);
        if(values.used==int(values.changes.size()))ui::muted(zh?"已达上限，先复位一根骨骼":"Limit reached. Reset a bone.");
        return changed;
    }
    void flex(JointOffsets& values,int first,int digit,float amount,float spread,bool set){
        using namespace wuwa_live_pose;
        const auto& v=viewport_;
        auto pos=[&](int j){return v.bind[v.indices[j]].position;};
        const int root=first+digit*3;
        auto knuckle=[&](int d){
            int j=first+d*3;
            return pos(j+int(v.distal[(j-22)/3]>=0));
        };
        auto palm=unit(knuckle(2)-pos(first==22?9:13));
        auto across=unit(knuckle(4)-knuckle(1));
        auto toward=unit(cross(palm,across))*(first==22?1.f:-1.f);
        if(!digit)toward=unit(toward+across*1.25f);
        const int endBone=v.distal[(root-22)/3];
        const bool four=digit!=0&&endBone>=0;
        const int start=root+int(four);
        auto hinge=unit(cross(unit(pos(start+1)-pos(start)),toward));
        constexpr float weights[]{.92f,1.12f,.76f};
        auto direction=unit(pos(start+1)-pos(start));
        auto bend=[&](V3 a,V3 b){return std::atan2(dot(hinge,cross(a,b)),dot(a,b))/radians;};
        float natural[]{bend(palm,direction),bend(direction,unit(v.bind[four?endBone:v.indices[start+2]].position-pos(start+1))),0.f};
        if(four&&set)values[root]=angles(unit(inverse(unit(v.unedited[v.indices[root]]))*unit(v.bones[v.indices[root]].rotation)));
        for(int j=0;j<3;++j){
            const bool distal=four&&j==2;
            const int bone=distal?endBone:v.indices[start+j];
            const int at=values.find(bone);
            BoneChange extra=at<0?BoneChange{bone,{},{}}:values.changes[at];
            auto& value=distal?extra.rotation:values[start+j];
            auto inv=inverse(v.bind[bone].rotation);
            float angle=amount*weights[j]*(digit?1.f:.45f);
            if(set&&digit)angle-=natural[j];
            auto delta=axis_angle(rotate(inv,hinge),angle);
            if(!j)delta=axis_angle(rotate(inv,toward),spread)*delta;
            const auto base=set?inverse(unit(v.unedited[bone]))*unit(v.bones[bone].rotation):euler(value);
            value=angles(unit(base*delta));
            if(distal)modify_detail(values,extra);
        }
    }
    bool hand_controls(JointOffsets& values,float width,bool zh){
        namespace ui=wuwa_live_ui;
        const int start=bone_part_==1?22:37;
        auto& pick=bone_selected_[bone_part_];
        const char* digits[]{"拇","食","中","无名","小","Th","Idx","Mid","Ring","Lit"};
        const char* segments[]{"指根","中节","末节","Base","Middle","Tip"};
        const char* poses[]{"张开","放松","握拳","指向","比耶","Open","Rest","Fist","Point","V"};
        bool changed=false;
        for(int i=0;i<5;++i){
            if(i)ImGui::SameLine(0,3);
            if(ui::choice(digits[i+(zh?0:5)],(pick-start)/3==i,ImVec2((width-12)/5,25))){
                pick=start+i*3+(pick-start)%3;viewport_.focus=pick;viewport_.dirty=true;
            }
        }
        for(int i=0;i<3;++i){
            if(i)ImGui::SameLine(0,3);
            if(ui::choice(segments[i+(zh?0:3)],(pick-start)%3==i,ImVec2((width-6)/3,25))){
                pick=start+3*((pick-start)/3)+i;viewport_.focus=pick;viewport_.dirty=true;
            }
        }
        ImGui::BeginDisabled(!viewport_.bones);
        for(int i=0;i<5;++i){
            if(i)ImGui::SameLine(0,3);
            if(ui::choice(poses[i+(zh?0:5)],false,ImVec2((width-12)/5,25))){
                for(int d=0;d<5;++d){
                    const float bend=i==0?0.f:i==1?15.f+3*d:((i==3||i==4)&&d==1)||(i==4&&d==2)?0.f:73.f;
                    flex(values,start,d,bend,(i==4&&d==1?-10.f:i==4&&d==2?10.f:0.f)*(start==22?1.f:-1.f),true);
                }
                changed=true;
            }
        }
        if(ImGui::GetContentRegionAvail().y>385.f){
            for(int k=0;k<2;++k){
                if(k)ImGui::SameLine(0,4);
                const char* label=k?(zh?"左右拖 · 张开":"Drag / spread"):(zh?"左右拖 · 握合":"Drag / curl");
                ui::choice(label,false,ImVec2((width-4)/2,26));
                if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,2)){
                    const auto& io=ImGui::GetIO();
                    const float delta=io.MouseDelta.x*(io.KeyShift||bone_fine_?.05f:.3f);
                    for(int d=0;d<5;++d)flex(values,start,d,k?0.f:delta,k?(2-d)*delta*.35f:0.f,false);
                    changed=true;
                }
            }
        }
        ImGui::EndDisabled();
        ui::muted(zh?"金环上下弯整指 · 左右侧摆":"Gold ring: drag to curl / spread");
        if(values.used==int(values.changes.size()))ui::muted(zh?"高级骨骼已满":"Advanced bone limit");
        return changed;
    }
    bool rings_=false;
    int grabbed_axis_=-1;
    wuwa_live_pose::V2 tangent_{};
    bool rotation_tool(ImDrawList* draw,ImVec2 origin,int index,wuwa_live_pose::V3& value,bool over){
        using namespace wuwa_live_pose;
        auto& view=viewport_;
        const auto& io=ImGui::GetIO();
        const auto& bone=view.shown.world[index];
        const float radius=56.f*view.height/view.logicalHeight/view.shown.scale;
        auto project=[&](V3 point){
            auto p=view.screen(point);
            return ImVec2(origin.x+p.x*view.logicalHeight/view.height,origin.y+p.y*view.logicalHeight/view.height);
        };
        float closest=64.f;
        int hit=-1;
        V2 direction{};
        constexpr ImU32 colors[]{IM_COL32(255,124,117,230),IM_COL32(112,242,163,230),IM_COL32(100,181,255,230)};
        for(int axis=0;axis<3;++axis){
            Ring arc{bone.position,rotate(bone.rotation,axes[(axis+1)%3])*radius,
                rotate(bone.rotation,axes[(axis+2)%3])*radius};
            auto a=project(arc.point(0));
            for(int edge=1;edge<=ring_edges;++edge){
                auto b=project(arc.point(edge*(360.f/ring_edges)));
                draw->AddLine(a,b,colors[axis],grabbed_axis_==axis?4.f:2.f);
                const float dx=io.MousePos.x-(a.x+b.x)*.5f,dy=io.MousePos.y-(a.y+b.y)*.5f;
                const float d=dx*dx+dy*dy,len=std::hypot(b.x-a.x,b.y-a.y);
                if(over&&d<closest&&len>1){
                    closest=d;hit=axis;direction={(b.x-a.x)/len,(b.y-a.y)/len};
                }
                a=b;
            }
        }
        if(!ImGui::IsMouseDown(0))grabbed_axis_=-1;
        if(ImGui::IsItemClicked(0)){grabbed_axis_=hit;tangent_=direction;}
        if(grabbed_axis_<0||!ImGui::IsItemActive())return false;
        if(ImGui::IsMouseDragging(0,2)){
            float d=dot(tangent_,V2{io.MouseDelta.x,io.MouseDelta.y})*(bone_fine_||io.KeyShift?.1f:1.f);
            value=angles(unit(euler(value)*axis_angle(axes[grabbed_axis_],d)));
        }
        return true;
    }
