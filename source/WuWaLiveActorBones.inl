    using JointOffsets=wuwa_live_pose::JointOffsets;
    struct JointHistory {
        int session=-1;
        std::string action;
        std::vector<JointOffsets> undo,redo;
        bool dragging=false;
        void begin(const JointOffsets& previous){
            if(undo.size()==64)undo.erase(undo.begin());
            undo.push_back(previous);
            redo.clear();
        }
    };
    std::array<JointHistory,4> bone_history_;
    int bone_part_=0;
    std::array<int,3> bone_selected_{5,25,40};
    bool bone_fine_=false,joint_grabbed_=false;
    static std::string joint_label(int j,bool zh){
        static const char* cn[]{"骨盆","下腰","中腰","胸部","颈部","头部","左锁骨","左上臂","左前臂","左手腕",
            "右锁骨","右上臂","右前臂","右手腕","左大腿","左小腿","左脚踝","左脚趾","右大腿","右小腿","右脚踝","右脚趾"};
        static const char* en[]{"Pelvis","Lower spine","Spine","Chest","Neck","Head","L clavicle","L upper arm","L forearm","L wrist",
            "R clavicle","R upper arm","R forearm","R wrist","L thigh","L calf","L ankle","L toes","R thigh","R calf","R ankle","R toes"};
        if(j<22)return zh?cn[j]:en[j];
        static const char* digits[]{"拇指","食指","中指","无名指","小指","Thumb","Index","Middle","Ring","Little"};
        return std::string(digits[(zh?0:5)+(j-22)%15/3])+" "+std::to_string(1+(j-22)%3);
    }
    bool joint_map(JointOffsets& values,float w,bool zh){
        namespace pose=wuwa_live_pose;
        const auto origin=ImGui::GetCursorScreenPos();
        const float h=294.f;
        ImGui::InvisibleButton("##joint_map",ImVec2(w,h),ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin,ImVec2(origin.x+w,origin.y+h),IM_COL32(12,21,32,255),8);
        const auto& io=ImGui::GetIO();
        const bool hand=bone_part_!=0;
        const int first=hand?22+(bone_part_-1)*15:0;
        const int count=hand?15:22;
        int& selected=bone_selected_[bone_part_];
        // Front view. Markers are selectors, not a projection of the animated mesh.
        static const ImVec2 body[]={{100,140},{100,120},{100,100},{100,80},{100,59},{100,30},
            {124,77},{144,86},{163,120},{179,155},{76,77},{56,86},{37,120},{21,155},
            {121,152},{127,203},{131,252},{148,268},{79,152},{73,203},{69,252},{52,268}};
        static const ImVec2 fingers[]={{54,180},{34,155},{18,129},{71,123},{65,87},{61,54},{104,112},{104,70},{104,32},
            {137,122},{142,86},{146,54},{166,143},{173,117},{180,91}};
        std::array<ImVec2,22> points{};
        int hover=-1;
        float distance=14;
        const bool over=ImGui::IsItemHovered();
        const ImVec2 wrist(origin.x+w*.52f,origin.y+249);
        for(int n=0;n<count;++n){
            auto q=hand?fingers[n]:body[n];
            if(bone_part_==2)q.x=200-q.x;
            auto& p=points[n];
            p=ImVec2(origin.x+w*q.x/200,origin.y+q.y);
            const int parent=hand?(n%3?n-1:-1):pose::links[n];
            if(hand||parent>=0)draw->AddLine(parent<0?wrist:points[parent],p,IM_COL32(72,103,128,255),hand?7.f:6.f);
            const float d=std::hypot(p.x-io.MousePos.x,p.y-io.MousePos.y);
            if(over && d<distance){hover=first+n;distance=d;}
        }
        if(ImGui::IsItemClicked(0)||ImGui::IsItemClicked(1)){
            joint_grabbed_=hover>=0;
            if(joint_grabbed_)selected=hover;
        }
        for(int n=0;n<count;++n){
            const auto p=points[n];
            const int id=first+n;
            if(id==selected)draw->AddCircle(p,10,IM_COL32(91,226,241,255),24,2.f);
            const auto color=id==selected?IM_COL32(91,226,241,255):pose::adjusted(values[id])?
                IM_COL32(255,188,109,255):IM_COL32(175,198,216,255);
            draw->AddCircleFilled(p,id==hover?8.f:6.f,color,20);
        }
        if(!hand){
            draw->AddText(ImVec2(origin.x+10,origin.y+12),IM_COL32(151,179,202,255),zh?"右":"R");
            draw->AddText(ImVec2(origin.x+w-26,origin.y+12),IM_COL32(151,179,202,255),zh?"左":"L");
        }
        if(hover>=0&&!ImGui::IsItemActive())ImGui::SetTooltip("%s",joint_label(hover,zh).c_str());
        if(!joint_grabbed_||!ImGui::IsItemActive())return false;
        const bool right=ImGui::IsMouseDown(1);
        if(!ImGui::IsMouseDragging(right?1:0,2))return false;
        return drag_joint(values[selected],right);
    }
    bool drag_joint(wuwa_live_pose::V3& v,bool right){
        namespace pose=wuwa_live_pose;
        const auto& io=ImGui::GetIO();
        const float sensitivity=(bone_fine_||io.KeyShift)?.1f:.6f;
        const auto before=v;
        const float dx=io.MouseDelta.x*sensitivity,dy=io.MouseDelta.y*sensitivity;
        if(right)v.x=std::clamp(v.x+dx,-180.f,180.f);
        else{
            v.y=std::clamp(v.y-dy,-180.f,180.f);
            v.z=std::clamp(v.z+dx,-180.f,180.f);
        }
        return pose::adjusted(v-before);
    }

#ifdef WUWA_EMBEDDED_PREVIEW
    #include "WuWaLiveDetailControls.inl"
    #include "WuWaLivePuppet.inl"
    #include "WuWaLivePosePresets.inl"
    int preview_serial_=0;
    #include "WuWaLivePoseLibrary.inl"
    void toggle_preview(int slot,int session){
        saves_open_=save_pending_=false;file_task_=FileTask::none;
        selected_save_.clear();
        auto& desk=wuwa_live_duo::desk;
        auto& snap=wuwa_live_preview::snapshot;
        const bool opening=!viewport_.open;
        int model=-1;
        {
            std::scoped_lock lock(desk.mutex,snap.mutex);
            auto& actor=desk.stage.actors[slot];
            if(actor.session==session&&!desk.enabled&&actor.model>=0){
                model=actor.model;
                actor.preview=opening;
                actor.held=true;
                desk.stage.publish(slot);
                snap.slot=opening?slot:-1;
                snap.session=session;snap.revision=actor.revision;snap.count=0;
            }else if(opening)return;
        }
        detail_group_=-1;detail_pick_=-1;tip_drag_=false;
        face_panel_=full_rig_=false;
        xray_=false;nav_drag_=false;grabbed_axis_=-1;
        capture_result_.clear();
        viewport_.open=opening;
        if(!opening){viewport_.release();return;}
        viewport_.load(model);
        viewport_.solo=isolate_hand_?bone_part_:0;
        viewport_.session=session;
        wuwa_live_preview::applied.store(0);
        preview_serial_=0;
        viewport_.home();
        if(bone_part_)viewport_.palm_view(bone_part_);
    }
    void close_preview(){
        if(viewport_.open)toggle_preview(actor_selection_,viewport_.session);
    }
    bool preview_map(JointOffsets& values,float w,bool zh,bool failed){
        namespace pv=wuwa_live_preview;
        auto& view=viewport_;
        const int status=view.poll();
        auto& local=view.inputPose;
        view.prepared=false;
        int count;
        {
            auto& snap=pv::snapshot;
            std::scoped_lock lock(snap.mutex);
            count=snap.count;
            if(count>0&&status>0){
                if(count!=view.bone_count||snap.mapped!=view.indices)count=-1;
                else std::copy_n(snap.local.begin(),count,local.begin());
            }
        }
        const float h=std::max(245.f,ImGui::GetContentRegionAvail().y-86.f);
        const ImVec2 start=ImGui::GetCursorScreenPos(),end(start.x+w,start.y+h);
        ImGui::InvisibleButton("##orbit",ImVec2(w,h),ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
        auto* draw=ImGui::GetWindowDrawList();
        if(status<=0){
            draw->AddText(ImVec2(start.x+18,start.y+28),IM_COL32_WHITE,status<0?
                (zh?"本地资源读取失败，请收起 3D 查看日志":"Local model unavailable. Check the log."):
                (zh?"正在后台读取本地模型和贴图…":"Reading local mesh and textures..."));
            return false;
        }
        if(count<=0 || failed){
            draw->AddText(ImVec2(start.x+18,start.y+28),IM_COL32_WHITE,failed||count<0?
                (zh?"骨架不匹配，请收起后检查演员":"Rig mismatch. Check actor."):
                (zh?"正在读取定格姿态…":"Waiting for paused pose..."));
            return false;
        }
        const auto& io=ImGui::GetIO();
        const bool over=ImGui::IsItemHovered();
        if(over && io.MouseWheel!=0){
            view.zoom=std::clamp(view.zoom*std::pow(1.17f,io.MouseWheel),.3f,32.f);
            view.dirty=true;
        }
        // Bound color + picking readback even when the panel fills a 4K desktop.
        const float resolution=std::min(io.DisplayFramebufferScale.y,std::sqrt(1200000.f/(w*h)));
        const int width=int(std::lround(w*resolution));
        const int height=int(std::lround(h*resolution));
        view.logicalHeight=h;view.prepared=true;
        if(view.audition){
            auto trial=values;
            trial.face=view.trialFace;
            view.prepare(local,trial,width,height);
            view.audition=false;
        }else view.prepare(local,values,width,height);
        const bool ready=view.acquire();
        if(ready){
            draw->PushClipRect(start,end,true);
            stage_floor(draw,start,w,h);
            draw->PopClipRect();
        }
        draw->AddImage(ImTextureRef(view.texture),start,end);
        if(!ready){
            draw->AddText(ImVec2(start.x+20,start.y+24),IM_COL32_WHITE,zh?"准备视口…":"Preparing viewport...");
            return false;
        }
        draw->PushClipRect(start,end,true);
        if(compass(draw,start,w,zh,over)){
            draw->PopClipRect();
            return false;
        }
        if(!ImGui::IsMouseDown(0))grabbed_axis_=-1;
        if(pose_mode_==2&&full_rig_&&!face_panel_&&cast_page_!=4){
            draw_full_rig(draw,start,w,h,over,zh);
            if(ImGui::IsItemClicked(0)){view.grab=false;draw->PopClipRect();return false;}
        }
        if(cast_page_==4||face_panel_){
            if(over&&!ImGui::IsMouseDragging(0,4.f)){
                auto head=view.joint(view.indices[5]);
                float dx=((io.MousePos.x-start.x)*width/w-head.x)/view.shown.scale;
                float dy=((io.MousePos.y-start.y)*height/h-head.y)/view.shown.scale;
                if(std::abs(dx)<6.5f&&dy>-6.f&&dy<3.f){
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if(ImGui::IsItemDeactivated()&&io.MouseDragMaxDistanceSqr[0]<16.f)
                        view.faceTab=dy>-.65f?2:1;
                }
            }
            if(ImGui::IsItemActive()&&(io.MouseDelta.x||io.MouseDelta.y)){
                if(ImGui::IsMouseDown(1)){
                    view.focus=-2;
                    view.center=view.center+(view.up*io.MouseDelta.y-view.right*io.MouseDelta.x)*(190.f/(view.zoom*h));
                }else{
                    view.yaw+=io.MouseDelta.x*.01f;
                    view.pitch=std::clamp(view.pitch+io.MouseDelta.y*.01f,-1.55f,1.55f);
                }
                view.dirty=true;
            }
            draw->PopClipRect();
            return false;
        }
        if(detail_group_>=0){
            const bool changed=detail_map(values,draw,start,w,h,over,zh);
            draw->PopClipRect();
            return changed;
        }
        int& selected=bone_selected_[bone_part_];
        int hover=-1;
        float nearest=13;
        const int first=bone_part_==0?0:bone_part_==1?22:37;
        const int last=bone_part_==0?22:first+15;
        ImVec2 positions[52];
        for(int j=0;j<52;++j){
            const auto v=view.joint(view.indices[j]);
            positions[j]={start.x+v.x*w/view.width,start.y+v.y*h/view.height};
        }
        bool shown[52]{};
        for(int j=first;j<last;++j){
            if(!pose_mode_&&!first&&(j==1||j==2||j==4||j==6||j==10||j==17||j==21))continue;
            const float radius=first?1.8f:j<=5?18.f:view.endpoint(j)?6.f:10.f;
            shown[j]=xray_||view.visible(view.indices[j],radius);
        }
        const bool rotating=rings_&&(shown[selected]||grabbed_axis_>=0)&&rotation_tool(draw,start,view.indices[selected],values[selected],over);
        if(view.markers)for(int j=first;j<last;++j){
            if(!shown[j])continue;
            const auto p=positions[j];
            const float d=std::hypot(p.x-io.MousePos.x,p.y-io.MousePos.y);
            if(over && d<nearest){nearest=d;hover=j;}
        }
        if(over&&!pose_mode_&&hover<0){
            auto hit=view.surface((io.MousePos.x-start.x)*width/w,(io.MousePos.y-start.y)*height/h);
            int slot=view.body_slot(hit.bone);
            if(!first){
                if(slot>=22)slot=slot<37?9:13;
                if(slot==17||slot==21)--slot;
                if(slot==4)slot=5;
                if(slot==1||slot==2)slot=3;
                if(slot==6||slot==10)++slot;
            }
            if(slot>=first&&slot<last&&shown[slot]){
                // Clothing can be skinned straight to the torso even below the knees.
                const auto p=positions[slot];
                float radius=first?5.f:slot==5?19.f:view.endpoint(slot)?22.f:32.f;
                if(std::hypot(p.x-io.MousePos.x,p.y-io.MousePos.y)<=radius*view.shown.scale*h/height)
                    hover=slot;
            }
        }
        int ring=-1;
        if(first&&view.markers)for(int j=first+2;j<last;j+=3){
            if(!shown[j])continue;
            auto p=positions[j],b=positions[j-1];
            const int tip=view.distal[(j-22)/3];
            if(tip>=0){
                if(!xray_&&!view.visible(tip,1.8f))continue;
                auto distal=view.joint(tip);
                b=p;p=ImVec2(start.x+distal.x*w/view.width,start.y+distal.y*h/view.height);
                draw->AddLine(b,p,IM_COL32(78,211,240,158),2);
            }
            const float gain=std::max(.85f,19.f/std::max(1.f,std::hypot(p.x-b.x,p.y-b.y)));
            ImVec2 endPoint(p.x+(p.x-b.x)*gain,p.y+(p.y-b.y)*gain);
            draw->AddLine(p,endPoint,IM_COL32(255,193,100,175),2);
            draw->AddCircle(endPoint,8,IM_COL32(255,193,100,255),24,3);
            const float distance=std::hypot(io.MousePos.x-endPoint.x,io.MousePos.y-endPoint.y);
            if(over&&distance<nearest){nearest=distance;ring=j;hover=j;}
        }
        if(ImGui::IsItemClicked(0)||ImGui::IsItemClicked(1)){
            tip_drag_=!rotating&&ring>=0;
            view.grab=!rotating&&hover>=0;
            if(view.grab){
                selected=hover;
                if(view.endpoint(selected)){
                    view.pole=view.world[view.indices[selected-1]].position;
                    view.goal=view.world[view.indices[selected]].position;
                }
            }
            if(view.grab && ImGui::IsMouseDoubleClicked(0)){
                view.focus=selected;view.zoom=first?15.f:4.f;view.dirty=true;
            }
        }
        const bool right=ImGui::IsMouseDown(1);
        bool changed=false;
        if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(right?1:0,2)){
            if(rotating)changed=true;
            else if(view.grab&&first&&(tip_drag_||!pose_mode_)){
                const float gain=bone_fine_||io.KeyShift?.06f:.36f;
                flex(values,first,(selected-first)/3,io.MouseDelta.y*gain,io.MouseDelta.x*gain*(first==22?1.f:-1.f),false);
                changed=true;
            }else if(view.grab && view.linked && view.endpoint(selected)){
                const auto movement=right?view.front*io.MouseDelta.y:view.right*io.MouseDelta.x-view.up*io.MouseDelta.y;
                const auto step=movement*((bone_fine_||io.KeyShift?32.f:190.f)/(h*view.zoom));
                if(!pose_mode_&&selected<14){
                    using namespace wuwa_live_pose;
                    const auto& shoulder=view.world[view.indices[selected-2]];
                    const auto& clavicle=view.world[view.indices[selected-3]];
                    const auto elbow=view.world[view.indices[selected-1]].position;
                    float reach=length(shoulder.position-elbow)+length(view.world[view.indices[selected]].position-elbow);
                    auto target=view.goal+step-shoulder.position;
                    if(length(target)>reach){
                        auto arm=shoulder.position-clavicle.position;
                        auto swing=wuwa_live_soft::shortest_arc(unit(arm),unit(arm+unit(target)*std::min(2.f,(length(target)-reach)*.45f)));
                        auto& rotation=values[selected-3];
                        auto q=unit(euler(rotation)*inverse(clavicle.rotation)*swing*clavicle.rotation);
                        if(std::abs(q.w)>.966f){
                            rotation=angles(q);
                            view.prepare(local,values,width,height);
                        }
                    }
                }
                changed=view.reach(values,selected,step);
            }else if(view.grab)changed=pose_mode_?drag_joint(values[selected],right):puppet_drag(values,selected,right);
            else if(right){
                view.focus=-2;
                view.center=view.center+(view.up*io.MouseDelta.y-view.right*io.MouseDelta.x)*(190.f/(view.zoom*h));
            }else{
                view.yaw+=io.MouseDelta.x*.01f;
                view.pitch=std::clamp(view.pitch+io.MouseDelta.y*.01f,-1.55f,1.55f);
            }
            view.dirty=true;
        }
        if(view.markers)for(int j=first;j<last;++j){
            const auto p=positions[j];
            const int parent=j<22?pv::links[j]:(j-first)%3?j-1:first==22?9:13;
            if(parent>=0&&shown[j]&&shown[parent]&&(pose_mode_||first||j==hover||parent==hover))
                draw->AddLine(positions[parent],p,IM_COL32(78,211,240,158),2);
        }
        if(view.markers)for(int j=first;j<last;++j){
            if(!shown[j])continue;
            const auto p=positions[j];
            const float r=j==hover?7.f:first?4.f:5.f;
            draw->AddCircleFilled(p,r+1.5f,IM_COL32(6,20,30,220));
            draw->AddCircleFilled(p,r,pv::adjusted(values[j])?IM_COL32(255,172,75,255):IM_COL32(127,230,241,255));
            if(j==hover)draw->AddCircle(p,12,IM_COL32(255,206,99,255),24,2);
            else if(j==selected)draw->AddCircle(p,10,IM_COL32_WHITE,24,2);
        }
        draw->PopClipRect();
        if(hover>=0&&!ImGui::IsItemActive()){
            auto name=joint_label(hover,zh);
            if(!pose_mode_&&view.linked&&view.endpoint(hover))name+=zh?" · 左拖移动 / 右拖远近":" / drag to move / RMB depth";
            ImGui::SetTooltip("%s",name.c_str());
        }
        return changed;
    }
#endif
    void draw_actor_bones(const wuwa_live_duo::ActorStage::Actor& actor,int slot,float width,bool zh){
        namespace ui=wuwa_live_ui;
        auto& history=bone_history_[slot];
        if(history.session!=actor.session||history.action!=actor.action){
            history={};history.session=actor.session;history.action=actor.action;
        }
        if(!ImGui::IsMouseDown(0)&&!ImGui::IsMouseDown(1))history.dragging=false;
        auto values=actor.offsets;
        bool expanded=false;
#ifdef WUWA_EMBEDDED_PREVIEW
        expanded=viewport_.open;
        if(expanded){
            if(ui::choice(zh?"收起 3D":"Back to 2D",true,ImVec2(87,30))){toggle_preview(slot,actor.session);return;}
            auto hint=[&](const char* cn,const char* en){
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))ImGui::SetTooltip("%s",zh?cn:en);
            };
            hint("返回 2D 骨骼图，保留本次调整","Keep edits and return to 2D");
            ImGui::SameLine();
            if(ui::choice(zh?"全身":"Fit",false,ImVec2(58,30))){
                face_panel_=false;viewport_.home();viewport_.solo=0;bone_part_=0;detail_group_=-1;detail_pick_=-1;
            }
            hint("恢复正面全身视图，不重置姿势","Frame the whole body without changing the pose");
            ImGui::SameLine();
            if(ui::choice(zh?"聚焦":"Focus",false,ImVec2(62,30))){
                if(face_panel_){viewport_.home();viewport_.focus=5;viewport_.zoom=6.2f;}
                else if(detail_pick_>=0)select_detail(detail_pick_,true);
                else{viewport_.focus=detail_group_==0?5:bone_selected_[bone_part_];viewport_.zoom=detail_group_==0?9.f:bone_part_?15.f:4.f;viewport_.dirty=true;}
            }
            hint("放大并跟随选中的关节","Zoom in on the selected joint");
            ImGui::SameLine();
            if(ui::choice(zh?"关节":"Joints",viewport_.markers,ImVec2(62,30)))viewport_.markers=!viewport_.markers;
            hint("显示或隐藏控制点，摆人偶仍可拖动模型表面","Toggle markers. Pose mode still accepts surface drags.");
            auto tool=[&](const char* title,bool active,float size){
                ImGui::SameLine(0,4);
                return ui::choice(title,active,ImVec2(size,30));
            };
            if(tool(zh?"联动":"IK",viewport_.linked,53))viewport_.linked=!viewport_.linked;
            hint("开启后拖手腕或脚踝会带动整条手臂或腿","Move the whole limb when dragging a wrist or ankle");
            ImGui::SameLine(0,4);editor_size(zh);
            if(tool(zh?"透视":"X-ray",xray_,58))xray_=!xray_;
            hint("允许点选被遮挡的关节，关闭可减少背面误选","Pick hidden joints. Turn off to avoid selecting through the body.");
            if(pose_mode_&&tool(zh?"转环":"Ring",rings_,54)){
                rings_=!rings_;grabbed_axis_=-1;
                if(rings_)shift_detail_=false;
            }
            if(pose_mode_)hint("拖红绿蓝环分别绕局部 X、Y、Z 轴旋转","Drag the colored rings to rotate around local axes");
            if(detail_group_<0&&bone_part_){
                if(tool(zh?"仅手":"Solo",isolate_hand_,56)){
                    isolate_hand_=!isolate_hand_;viewport_.solo=isolate_hand_?bone_part_:0;viewport_.dirty=true;
                }
                hint("只在预览中隐藏手部以外的模型","Isolate the hand in the preview");
            }
            ImGui::SameLine(0,4);save_button(zh);
            hint("保存和读取当前演员的姿势、表情与面部效果","Manage pose and expression saves");
            file_tools(actor,slot,zh,ImGui::GetItemRectMax().x-ImGui::GetWindowPos().x+58>width-210);
            const char* modes[]{"摆人偶","精调","高级","Pose","Fine","Pro"};
            const char* tips[]{"点选快捷姿势或直接拖动身体","逐个调整关节，使用转环或角度滑块","搜索当前模型全部开放骨骼，查看原始骨名",
                "Use presets or drag body parts","Rotate one joint with rings or sliders","Search all available joints and inspect raw names"};
            for(int m=0;m<3;++m){
                ImGui::SameLine(m?0.f:ImGui::GetCursorStartPos().x+width-215,4);
                if(ui::choice(modes[m+(zh?0:3)],pose_mode_==m,ImVec2(m?65.f:77.f,30))){
                    pose_mode_=m;rings_=m==1;grabbed_axis_=-1;
                    shift_detail_=detail_group_==0||(!m&&detail_group_>0&&detail_group_<4);
                }
                if(m==pose_mode_){
                    auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddLine({lo.x+4,hi.y-1},{hi.x-4,hi.y-1},IM_COL32(105,225,232,255),2);
                }
                hint(tips[m],tips[m+3]);
            }
        }
#endif
        const float third=(width-12)/3;
        const char* parts[]={zh?"身体":"Body",zh?"左手":"Left hand",zh?"右手":"Right hand"};
        float tab=third;
        int picked=bone_part_;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded){tab=(width-48)/9;if(detail_group_>=0)picked=-1;}
#endif
        for(int p=0;p<3;++p){
            if(p)ImGui::SameLine(0,6);
            if(ui::choice(parts[p],picked==p,ImVec2(tab,28))){
                bone_part_=p;
#ifdef WUWA_EMBEDDED_PREVIEW
                face_panel_=false;
                if(expanded){
                    detail_group_=-1;detail_pick_=-1;
                    viewport_.solo=isolate_hand_?p:0;
                    if(!p)viewport_.home();
                    else viewport_.palm_view(p);
                }
#endif
            }
            if(expanded&&ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))ImGui::SetTooltip("%s",p?(zh?"对准手掌，调整单指或应用手势":"Focus palm and pose fingers"):(zh?"摆人偶简化点位，精调可从列表选全部 22 个身体关节":"Fine mode lists all 22 body joints"));
        }
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded){
            const char* titles[]{"面部","头发","裙摆","飘带饰品","指尖腕部","辅助骨","Face","Hair","Skirt","Ribbons","Tips","Aux"};
            for(int g=0;g<6;++g){
                ImGui::SameLine(0,6);
                if(ui::choice(titles[g+(zh?0:6)],detail_group_==g,ImVec2(tab,28))){detail_group(g);}
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)){
                    const char* tips[]{"调整表情和面部骨骼","移动或旋转发束","调整裙摆与衣料","调整飘带、尾饰等","调整额外指节和手腕扭转","上臂、前臂、大腿扭转及身体局部修形",
                        "Expressions and facial bones","Pose hair strands","Adjust skirt and fabric","Ribbons and accessories","Extra finger and wrist joints","Limb twists and local body corrections"};
                    ImGui::SetTooltip("%s",tips[g+(zh?0:6)]);
                }
            }
        }
#endif
        ImGui::BeginDisabled(!actor.visible||actor.length<=0);
        float sidebar=std::min(248.f,width*.47f);
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded&&(face_panel_||saves_open_))sidebar=std::clamp(width*.43f,390.f,510.f);
#endif
        const float map_width=expanded?width-sidebar-12:(std::min)(width*.46f,236.f);
        float controls=width-map_width-12;
        bool changed;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded)changed=preview_map(values,map_width,zh,actor.rig_failed);
        else
#endif
            changed=joint_map(values,map_width,zh);
        ImGui::SameLine(0,12);
        ImGui::BeginGroup();
#ifdef WUWA_EMBEDDED_PREVIEW
        const float panelHeight=ImGui::GetContentRegionAvail().y-86.f;
        const bool scrolling=expanded&&(saves_open_||face_panel_||panelHeight<(pose_mode_==2||(!pose_mode_&&!bone_part_&&detail_group_<0)?580.f:510.f));
        if(scrolling){
            ImGui::BeginChild("##small_controls",ImVec2(controls,std::max(285.f,panelHeight)));
            controls=ImGui::GetContentRegionAvail().x;
        }
        if(expanded&&saves_open_)draw_saves(actor,slot,zh);
        else{
        if(expanded&&detail_group_==0&&!detail_list_.empty()){
            if(ui::choice(face_panel_?(zh?"调整面部骨骼":"Facial bones"):(zh?"返回表情":"Expressions"),false,ImVec2(controls,26)))
                face_panel_=!face_panel_;
        }
        if(expanded&&face_panel_){
            auto& editor=wuwa_live_face::cast_editors[slot];
            changed|=editor.draw_cast(zh?0u:1u,actor.session,actor.model,wuwa_live_duo::roles[actor.model].id,values.face,true,&viewport_);
            changed|=tongue_controls(actor.model,values,changed,zh);
            face_material_controls(actor,slot,zh);
        }else{
        if(expanded&&pose_mode_==2)joint_search(zh,controls);
        if(expanded&&detail_group_<0&&!bone_part_&&pose_mode_){
            const auto& rig=wuwa_live_pose::detail_rigs[viewport_.request->model];
            ImGui::Text(zh?"身体 22  ·  模型可调 %d / %d":"Body 22  ·  Editable %d / %d",52+rig.end-rig.start,rig.count);
            ImGui::SetNextItemWidth(controls);
            if(ImGui::BeginCombo("##bodyJoint",joint_label(bone_selected_[0],zh).c_str())){
                for(int j=0;j<22;++j){
                    if(ImGui::Selectable(joint_label(j,zh).c_str(),bone_selected_[0]==j))bone_selected_[0]=j;
                }
                ImGui::EndCombo();
            }
            if(ui::choice(zh?"扭转与身体修形":"Twist and shape",false,ImVec2(controls,26)))detail_group(5);
        }
        if(expanded&&detail_group_>=0){
            changed|=detail_controls(values,controls,zh);
        }else
#endif
        {
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded&&bone_part_)changed|=hand_controls(values,controls,zh);
#endif
        const int selected=bone_selected_[bone_part_];
#ifdef WUWA_EMBEDDED_PREVIEW
        if(!expanded||bone_part_)
#endif
            ImGui::TextUnformatted(joint_label(selected,zh).c_str());
        auto& v=values[selected];
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded&&!pose_mode_){
            if(!bone_part_){
                ImGui::BeginDisabled(!viewport_.prepared||!viewport_.shown.scale);
                changed|=pose_tools(values,controls,zh);
                ImGui::EndDisabled();
            }else ui::muted(zh?"上下弯曲 · 左右分指":"Vertical curl / horizontal spread");
            ImGui::Spacing();
            if(bone_part_&&ui::choice(zh?"复位当前关节":"Reset joint",false,ImVec2(controls,26))){v={};if(!selected)values.pelvis={};changed=true;}
            const auto& role=wuwa_live_duo::roles[actor.model];
            ImGui::Text("%s   %s",zh?role.zh:role.en,!viewport_.shown.scale?"":viewport_.shown.error?"CPU":"GPU");
        }else{
#endif
        float* axes[]{&v.x,&v.y,&v.z};
        const ImU32 colors[]{IM_COL32(255,147,134,255),IM_COL32(122,226,168,255),IM_COL32(122,184,255,255)};
        for(int k=0;k<3;++k){
            ImGui::PushID(600+k);
            auto& degrees=*axes[k];
            ImGui::PushStyleColor(ImGuiCol_Text,colors[k]);
            ImGui::Text("%c   %+.1f°",'X'+k,degrees);
            ImGui::PopStyleColor();
            const float step=bone_fine_?.1f:1.f;
            if(ui::choice("-",false,ImVec2(26,24))){degrees=(std::max)(-180.f,degrees-step);changed=true;}
            ImGui::SameLine(0,4);
            if(ui::slider("##degrees",&degrees,-180,180,controls-60))changed=true;
            ImGui::SameLine(0,4);
            if(ui::choice("+",false,ImVec2(26,24))){degrees=(std::min)(180.f,degrees+step);changed=true;}
            ImGui::PopID();
        }
        if(ui::choice(zh?"精调 ±0.1°":"Fine ±0.1°",bone_fine_,ImVec2(controls,26)))bone_fine_=!bone_fine_;
        float reset_width=controls;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(!expanded)reset_width=(controls-6)*.5f;
#endif
        if(ui::choice(zh?"复位当前关节":"Reset joint",false,ImVec2(reset_width,26))){v={};if(!selected)values.pelvis={};changed=true;}
#ifdef WUWA_EMBEDDED_PREVIEW
        }
        if(!expanded){
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"3D 精细调控":"3D fine control",false,ImVec2((controls-6)*.5f,26)))
                toggle_preview(slot,actor.session);
        }
        if(expanded){
            if(pose_mode_&&!bone_part_&&viewport_.linked)ui::muted(zh?"腕踝左拖联动 · 右拖调深度":"Wrist / ankle: RMB depth");
            ui::muted(zh?"空白左拖环绕 · 右拖平移":"Drag to orbit / RMB pan");
            ui::muted(zh?"滚轮缩放 · 双击关节聚焦":"Wheel zoom / double click focus");
        }
#endif
        }
#ifdef WUWA_EMBEDDED_PREVIEW
        }
        }
        if(scrolling)ImGui::EndChild();
#endif
        ImGui::EndGroup();
        ImGui::BeginDisabled(history.undo.empty());
        const bool undo=ui::choice(zh?"撤销":"Undo",false,ImVec2(third,29));
        ImGui::EndDisabled();ImGui::SameLine(0,6);
        ImGui::BeginDisabled(history.redo.empty());
        const bool redo=ui::choice(zh?"重做":"Redo",false,ImVec2(third,29));
        ImGui::EndDisabled();ImGui::SameLine(0,6);
        if(ui::choice(zh?"全部复位":"Reset all",false,ImVec2(third,29))){
            values={};changed=true;
#ifdef WUWA_EMBEDDED_PREVIEW
    #endif
        }
        ImGui::EndDisabled();
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded&&face_panel_)ui::muted(zh?"左拖环绕 · 右拖平移 · 滚轮缩放":"Drag to orbit · Right drag to pan · Scroll to zoom");
        else if(expanded&&detail_group_>=0&&shift_detail_)ui::muted(zh?"左拖平移 · 右拖深度 · Shift 精调":"Drag to move · RMB depth · Shift fine");
        else if(expanded&&!pose_mode_)ui::muted(zh?"点击方块切换朝向 · 透视可选背面 · 精调可逐轴旋转":"Cube for view · X-ray for hidden joints · Fine for axes");
        else if(expanded&&rings_)ui::muted(zh?"拖红绿蓝环绕局部 X/Y/Z 旋转 · Shift 精调":"Drag local X/Y/Z rings · Shift fine");
        else
#endif
        ui::muted(zh?"点关节 · 左拖调 Y/Z · 右拖调 X · Shift 精调":"Select a joint. Drag Y/Z, right drag X, Shift fine.");
        if(expanded&&!capture_result_.empty())ui::muted(capture_result_.c_str());
        else if(actor.rig_failed)ImGui::TextWrapped("%s",zh?"当前骨架无法绑定，请更换演员或服装":"Rig unavailable. Try another outfit.");
#ifdef WUWA_EMBEDDED_PREVIEW
        else if(expanded&&preview_serial_&&wuwa_live_preview::applied.load()!=preview_serial_)
            ui::muted(zh?"等待骨架更新":"Waiting for rig");
#endif
        else if(actor.editing())ui::muted(actor.applied==actor.revision?(zh?"已应用 · 橙色为已调关节":"Applied / orange marks edits"):
            (zh?"等待骨架更新":"Waiting for rig"));
        else ui::muted(zh?"调整即定格 · 恢复播放时暂停骨骼调整":"Editing freezes the pose. Playback suspends edits.");
#ifdef WUWA_EMBEDDED_PREVIEW
        // Sidebar controls run after the viewport item. Submit the new camera and
        // edit together, including preset clicks that have no following mouse move.
        if(expanded&&viewport_.prepared&&(changed||(!face_panel_&&viewport_.dirty))){
            refresh_pose(values);
        }
#endif
        if(!changed&&!undo&&!redo)return;
        auto& desk=wuwa_live_duo::desk;
        std::scoped_lock lock(desk.mutex);
        auto& current=desk.stage.actors[slot];
        if(desk.enabled||current.revision!=actor.revision)return;
        if(undo||redo){
            auto& from=undo?history.undo:history.redo;
            auto& to=undo?history.redo:history.undo;
            to.push_back(actor.offsets);
            values=from.back();from.pop_back();
        }else if(!history.dragging){
            history.begin(actor.offsets);
            history.dragging=ImGui::IsMouseDown(0)||ImGui::IsMouseDown(1);
        }
        current.offsets=values;
        current.held=true;
#ifdef WUWA_EMBEDDED_PREVIEW
        if(expanded&&auto_save_)save_pending_=true;
        if((undo||redo)&&expanded&&viewport_.prepared)viewport_.prepare(viewport_.inputPose,values,viewport_.width,viewport_.height);
        const bool sameFace=values.face==actor.offsets.face&&values.tongue==actor.offsets.tongue;
        if(expanded&&!sameFace)preview_serial_=0;
        if(expanded&&sameFace){
            // No timeline or binding change. Publish before rendering the expensive mesh.
            wuwa_live_preview::latest.write({slot,current.session,current.revision,++preview_serial_,values});
            return;
        }
#endif
        desk.stage.publish(slot);
    }
