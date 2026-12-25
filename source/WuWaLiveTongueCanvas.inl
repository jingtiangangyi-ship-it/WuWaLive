    int tongue_view_=0,tongue_handle_=-1;
    std::array<int,5> tongue_start_{};
#if __has_include("WuWaLiveTongueMesh.hpp")
    bool tongue_canvas(int model,std::array<int,5>& t,float gap,bool zh){
        using namespace wuwa_live_preview;
        const auto& m=oralModels[model];
        const float width=ImGui::GetContentRegionAvail().x;
        const float height=std::clamp(width*.55f,165.f,225.f);
        const ImVec2 origin=ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##tongue_model",{width,height});
        if(!ImGui::IsItemVisible())return false;
        const bool side=tongue_view_==1;
        const auto mouse=ImGui::GetIO().MousePos;
        const float scale=std::min((width-90.f)/4.8f,(height-34.f)/(side?2.4f:3.7f));
        struct Node {ImVec2 pos;float depth;};
        Node nodes[306];
        auto project=[&](){
            for(int j=0;j<m[1];++j){
                auto& a=oralNodes[m[0]+j];
                float p[3];
                for(int k=0;k<3;++k){
                    float v=a[k+6];
                    for(int h=1;h<5;++h)v+=t[h]*.01f*a[k+6+h*3];
                    p[k]=.001f*(a[k]+gap*a[k+3]+t[0]*.01f*v);
                }
                float x=p[0],y=p[1]+.43f,z=p[2]+.20f;
                nodes[j]={{origin.x+width*.5f+scale*(side?y:x),origin.y+height*.5f+scale*(side?-z:.8f*y-.6f*z)},
                    side?-x:.6f*y+.8f*z};
            }
        };
        project();
        int hover=-1;
        float closest=19.f*19.f;
        const int handles=side?2:4;
        if(ImGui::IsItemHovered())for(int j=0;j<handles;++j){
            const auto p=nodes[m[4+j]].pos;
            float dx=mouse.x-p.x,dy=mouse.y-p.y;
            if(dx*dx+dy*dy<closest){closest=dx*dx+dy*dy;hover=j;}
        }
        if(ImGui::IsItemActivated()){tongue_handle_=hover;tongue_start_=t;}
        int active=ImGui::IsItemActive()?tongue_handle_:-1;
        bool changed=false;
        if(active>=0&&ImGui::IsMouseDragging(0,1.f)){
            const auto delta=ImGui::GetMouseDragDelta(0,0.f);
            auto adjust=[&](int axis,float pixels,float span){
                int value=std::clamp(tongue_start_[axis]+int(std::round(pixels*100.f/span)),axis? -100:1,100);
                changed|=t[axis]!=value;t[axis]=value;
            };
            if(active==0){
                adjust(0,side?delta.x:delta.y,scale);
                adjust(side?1:2,side?-delta.y:delta.x,scale*.75f);
            }else adjust(active==1?3:4,-delta.y,scale*.72f);
            project();
        }
        if(active>=0||hover>=0)ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        auto* draw=ImGui::GetWindowDrawList();
        ImVec2 end{origin.x+width,origin.y+height};
        draw->PushClipRect(origin,end,true);
        draw->AddRectFilled(origin,end,IM_COL32(15,22,32,255),6);
        struct Face {int index;float depth;};
        Face faces[498];
        for(int i=0;i<m[3];++i){
            auto& q=oralTriangles[m[2]+i];
            faces[i]={i,nodes[q[0]].depth+nodes[q[1]].depth+nodes[q[2]].depth};
        }
        std::sort(faces,faces+m[3],[](const Face& a,const Face& b){return a.depth<b.depth;});
        const auto flags=draw->Flags;
        draw->Flags&=~ImDrawListFlags_AntiAliasedFill;
        for(int i=0;i<m[3];++i){
            auto& q=oralTriangles[m[2]+faces[i].index];
            auto a=nodes[q[0]],b=nodes[q[1]],c=nodes[q[2]];
            float dx=b.pos.x-a.pos.x,dy=b.pos.y-a.pos.y,ex=c.pos.x-a.pos.x,ey=c.pos.y-a.pos.y;
            float area=dx*ey-dy*ex;
            if(std::abs(area)<.01f)continue;
            float slope=scale*(dx*(c.depth-a.depth)-ex*(b.depth-a.depth))/area;
            int light=int(std::clamp(30.f+faces[i].depth*7.f-14.f*std::clamp(slope,-1.f,1.f),0.f,62.f));
            draw->AddTriangleFilled(a.pos,b.pos,c.pos,IM_COL32(161+light,62+light,85+light,255));
        }
        draw->Flags=flags;
        const int focus=active>=0?active:hover;
        for(int j=0;j<handles;++j){
            auto p=nodes[m[4+j]].pos;
            const ImU32 color=j==0?IM_COL32(88,230,236,255):j==1?IM_COL32(255,209,108,255):IM_COL32(246,187,224,255);
            const char* label=j==0?(zh?"舌尖":"Tip"):j==1?(zh?"舌面":"Arch"):(zh?"卷边":"Roll");
            const bool right=j==0||j==3;
            const auto sz=ImGui::CalcTextSize(label);
            float y=std::clamp(p.y,origin.y+13,end.y-13);
            if(!side&&j<2)y=j==0?end.y-17:origin.y+17;
            float x=right?end.x-10-sz.x:origin.x+10;
            draw->AddLine(p,{right?x-5:x+sz.x+5,y},color,1.2f);
            draw->AddText({x,y-sz.y*.5f},color,label);
            draw->AddCircleFilled(p,focus==j?9.f:7.f,IM_COL32(15,22,32,255));
            draw->AddCircleFilled(p,focus==j?7.f:5.f,color);
        }
        draw->PopClipRect();
        if(focus==0)ImGui::Text(zh?(side?"左右伸缩 %d  上下翘舌 %+d":"左右摆动 %+d  上下伸缩 %d"):(side?"Reach %d  Lift %+d":"Side %+d  Reach %d"),side?t[0]:t[2],side?t[1]:t[0]);
        else if(focus>0)ImGui::Text(zh?(focus==1?"上下拖动舌面  %+d":"上下拖动卷边  %+d"):(focus==1?"Drag up/down: arch %+d":"Drag up/down: roll %+d"),t[focus==1?3:4]);
        else wuwa_live_ui::muted(zh?(side?"拖舌尖伸缩、上翘 · 拖舌面调弧度":"拖舌尖摆动、伸缩 · 拖粉点卷舌"):(side?"Drag tip to reach or lift":"Drag tip to steer, pink to roll"));
        return changed;
    }
#else
    bool tongue_canvas(int,std::array<int,5>&,float,bool){return false;}
#endif
