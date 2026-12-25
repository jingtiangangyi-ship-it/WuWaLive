    int pose_mode_=0;
    bool xray_=false,nav_drag_=false;
    char filter_[64]{};
    void stage_floor(ImDrawList* draw,ImVec2 start,float w,float h){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        const auto& frame=v.shown;
        if(v.solo||frame.scale*190>2.f*v.height)return;
        auto foot=[&](int j){return frame.world[v.indices[j]].position;};
        const float z=std::min({foot(16).z,foot(17).z,foot(20).z,foot(21).z})-4;
        auto screen=[&](V3 p){
            auto s=v.screen(p);
            return ImVec2(start.x+s.x*w/v.width,start.y+s.y*h/v.height);
        };
        if(std::abs(frame.front.z)>.04f)for(int i=-4;i<=4;++i){
            float d=i*25.f;
            auto color=IM_COL32(110,166,196,i?46:94);
            draw->AddLine(screen({d,-100,z}),screen({d,100,z}),color);
            draw->AddLine(screen({-100,d,z}),screen({100,d,z}),color);
        }
        for(int j:{16,20}){
            auto p=foot(j);
            auto c=screen({p.x,p.y,z});
            draw->AddEllipseFilled(c,ImVec2(14*frame.scale*w/v.width,2+9*std::abs(frame.front.z)*frame.scale*h/v.height),IM_COL32(4,9,16,152));
        }
    }
    bool compass(ImDrawList* draw,ImVec2 start,float w,bool zh,bool over){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        const auto& camera=v.shown;
        ImVec2 c(start.x+w-46,start.y+46);
        auto point=[&](V3 p){return ImVec2(c.x+18*dot(p,camera.right),c.y-18*dot(p,camera.up));};
        const char* faces[]{"左","右","前","后","上","下","L","R","F","B","U","D"};
        int face=-1;
        auto mouse=ImGui::GetIO().MousePos;
        for(int i=0;i<6;++i){
            int a=i/2;
            V3 n=axes[a]*(i%2?-1.f:1.f);
            float d=dot(n,camera.front);
            if(d<=0)continue;
            V3 u=axes[(a+1)%3],b=axes[(a+2)%3]*(i%2?-1.f:1.f);
            ImVec2 corners[]{point(n-u-b),point(n+u-b),point(n+u+b),point(n-u+b)};
            bool inside=over;
            for(int j=0;j<4;++j){
                auto p=corners[j],q=corners[(j+1)%4];
                if((q.x-p.x)*(mouse.y-p.y)<(q.y-p.y)*(mouse.x-p.x))inside=false;
            }
            if(inside)face=i;
            draw->AddConvexPolyFilled(corners,4,inside?IM_COL32(34,149,166,255):IM_COL32(32,60+int(34*d),82+int(36*d),247));
            draw->AddPolyline(corners,4,IM_COL32(130,197,218,220),ImDrawFlags_Closed,1);
            auto m=point(n);
            if(d>.54f)draw->AddText(ImVec2(m.x-(zh?8:5),m.y-8),IM_COL32_WHITE,faces[i+(zh?0:6)]);
        }
        const char* views[]{"左","右","正","背","顶","底","L","R","F","B","U","D"};
        float x=start.x+9;
        for(int i:{2,3,0,1,4,5}){
            ImVec2 p(x,start.y+9),q(x+27,start.y+35);
            bool hot=over&&mouse.x>=p.x&&mouse.x<q.x&&mouse.y>=p.y&&mouse.y<q.y;
            if(hot)face=i;
            bool active=dot(camera.front,axes[i/2])*(i%2?-1.f:1.f)>.999f;
            draw->AddRectFilled(p,q,hot||active?IM_COL32(32,96,116,245):IM_COL32(42,56,73,227),4);
            draw->AddText(ImVec2(x+(zh?6:9),p.y+5),IM_COL32_WHITE,views[i+(zh?0:6)]);
            x+=30;
        }
        if(!ImGui::IsMouseDown(0)&&!ImGui::IsMouseDown(1))nav_drag_=false;
        if(face>=0&&ImGui::IsItemClicked(0)){
            nav_drag_=true;v.grab=false;v.palmSide=0;v.palmBasis=axes;
            constexpr float yaws[]{90,-90,180,0,180,180};
            v.yaw=yaws[face]*radians;v.pitch=(face==4?90.f:face==5?-90.f:0.f)*radians;v.dirty=true;
        }
        return nav_drag_;
    }
    bool puppet_drag(JointOffsets& values,int j,bool right){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        const auto& io=ImGui::GetIO();
        auto m=io.MouseDelta;
        float speed=(bone_fine_||io.KeyShift?.08f:.44f);
        const auto& camera=v.shown;
        if(j==0&&v.linked){
            auto delta=right?camera.front*m.y:camera.right*m.x-camera.up*m.y;
            move_hips(values,delta*((io.KeyShift||bone_fine_?32.f:190.f)/(v.logicalHeight*v.zoom)));
            return true;
        }
        auto basis=v.world[v.indices[j]].rotation;
        auto swing=right?axis_angle(camera.front,m.x*speed):
            axis_angle(camera.up,-m.x*speed)*axis_angle(camera.right,-m.y*speed);
        if(!right&&j>=7&&j<21&&!v.endpoint(j)&&j!=10&&j!=17){
            auto limb=v.world[v.indices[j+1]].position-v.world[v.indices[j]].position;
            auto target=limb+(camera.right*m.x-camera.up*m.y)*(speed*2.f/camera.scale*v.height/v.logicalHeight);
            if(length(target)>.01f)swing=wuwa_live_soft::shortest_arc(unit(limb),unit(target));
        }
        auto q=unit(euler(values[j])*inverse(basis)*swing*basis);
        float limit=(j==5?80.f:j<=4?45.f:155.f);
        float angle=2.f*std::acos(std::min(1.f,std::abs(q.w)))/radians;
        if(angle>limit)q=slerp({0,0,0,1},q,limit/angle);
        values[j]=angles(q);
        return true;
    }
    void draw_full_rig(ImDrawList* draw,ImVec2 start,float width,float height,bool over,bool zh){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        const auto& rig=detail_rigs[v.request->model];
        auto point=[&](int index){
            auto p=v.joint(index);
            return ImVec2(start.x+p.x*width/v.width,start.y+p.y*height/v.height);
        };
        int hit=-1;
        float best=7.f;
        for(int i=0;i<rig.count;++i){
            auto p=point(i);
            const int parent=v.bones[i].parent;
            if(parent>=0)draw->AddLine(point(parent),p,IM_COL32(124,210,224,114),1.f);
            draw->AddCircleFilled(p,2.4f,i<2?IM_COL32(182,186,189,255):IM_COL32(103,220,235,230),6);
            if(over){
                float distance=std::hypot(ImGui::GetIO().MousePos.x-p.x,ImGui::GetIO().MousePos.y-p.y);
                if(distance<best){best=distance;hit=i;}
            }
        }
        if(hit<0)return;
        draw->AddCircle(point(hit),8,IM_COL32(255,214,85,255));
        auto main=std::find(rig.mapped.begin(),rig.mapped.end(),hit);
        int k=rig.start;
        while(k<rig.end&&details[k].index!=hit)++k;
        auto name=hit<2?(hit?"Bip001":"Root"):main!=rig.mapped.end()?names[main-rig.mapped.begin()].data():k<rig.end?details[k].name:(zh?"辅助骨骼":"Aux bone");
        ImGui::SetTooltip("#%d  %s  ·  %s %d",hit,name,zh?"父骨":"Parent",v.bones[hit].parent);
        if(hit<2||!ImGui::IsItemClicked(0))return;
        if(main!=rig.mapped.end()){
            int j=int(main-rig.mapped.begin());
            detail_group_=detail_pick_=-1;
            bone_part_=j<22?0:j<37?1:2;
            bone_selected_[bone_part_]=j;
        }else if(k<rig.end){
            detail_group_=details[k].group;
            detail_list_.clear();
            for(int n=rig.start;n<rig.end;++n)if(details[n].group==detail_group_)detail_list_.push_back(n);
            select_detail(k,false);
            shift_detail_=detail_group_==0;
        }
    }
    void joint_search(bool zh,float width){
        if(wuwa_live_ui::choice(zh?"全骨架":"Full rig",full_rig_,ImVec2(zh?76.f:82.f,26))){
            full_rig_=!full_rig_;
            if(full_rig_){viewport_.solo=0;viewport_.home();}
        }
        ImGui::SameLine(0,4);
        width=ImGui::GetContentRegionAvail().x;
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        ImGui::SetNextItemWidth(width);
        if(!ImGui::BeginCombo("##catalog",zh?"搜索骨骼":"Search rig"))return;
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##query",filter_,sizeof(filter_));
        ImGui::TextDisabled("%s",zh?"#0 Root · #1 Bip001（只读）":"#0 Root · #1 Bip001 (read only)");
        for(int j=0;j<52;++j){
            auto name=std::string(j<22?"":j<37?(zh?"左":"L "):(zh?"右":"R "))+joint_label(j,zh);
            name+="  "+std::string(names[j]);
            if((name.find(filter_)!=std::string::npos||names[j].find(filter_)!=std::string_view::npos)&&ImGui::Selectable(name.c_str())){
                detail_group_=detail_pick_=-1;bone_part_=j<22?0:j<37?1:2;bone_selected_[bone_part_]=j;
                v.solo=isolate_hand_?bone_part_:0;v.home();v.focus=j;v.zoom=j<22?4.f:15.f;
            }
        }
        const auto& rig=detail_rigs[v.request->model];
        for(int k=rig.start;k<rig.end;++k){
            auto label=detail_label(k,zh,true);
            if(zh&&details[k].group!=6)label+="  "+std::string(details[k].name);
            if(label.find(filter_)!=std::string::npos&&ImGui::Selectable(label.c_str())){
                detail_group(details[k].group);select_detail(k,true);
            }
        }
        ImGui::EndCombo();
    }
