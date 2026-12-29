    // Stage 1B/1C/2A workbench UI state (all non-destructive; edits publish immutable snapshots to player.timelineEdit).
    int tlPoseTab_{0}; // Body, left hand, right hand, root, contact, face, camera
    bool tlKeyModeContinuous_{},tlTongue_{},tlSyncStageCam_{},tlFreeFit_{};
    wuwa_live_preview::Observer tlFreeObserver_{};
    wuwa_live_timeline::StageCameraPose tlBaseCamera_{};
    wuwa_live_timeline::CameraMode tlCameraMode_{};
    uint64_t tlCamToken_{},tlParamToken_{};
    uint32_t tlCameraSpanId_{};
    int tlCameraDrag_{};
    float tlCameraFadeOut_{};
    int tlExtraGroup_{-1};
    float tlExtraTime_{};
    bool tlExtraDrag_{},tlExtraSpan_{};
    int tlExtraScope_{};
    float tlExtraLo_{},tlExtraHi_{};
    static float tl_next_fade(float current){
        for(float preset:{.2f,.5f,1.f,2.f,3.f})if(current<preset-.005f)return preset;
        return 0.f;
    }
    int tlJoint_{5};   // Visual joint 0..51 (mapped to canonical space when actor is mirrored)
    bool tlIkMode_{true};
    bool tlMirrorEdit_{false};
    int tlSelSpanActor_{-1},tlSelSpanGroup_{-1},tlSelSpanCh_{-1},tlSpanDrag_{};
    uint32_t tlSelSpanId_{};
    uint32_t tlSelContactId_{};
    int tlContactDrag_{};
    int tlSelContactKeyIdx_{-1};
    bool tlDraggingContactKey_{};
    wuwa_live_timeline::ContactLimb tlContactLimb_{wuwa_live_timeline::ContactLimb::RightHand};
    int tlContactTargetActor_{1};
    bool tlPickingContact_{};
    std::array<wuwa_live_face::Editor,wuwa_live_timeline::kMaxActors> tlFaceEditors_{};
    wuwa_live_timeline::FaceMode tlFaceMode_{wuwa_live_timeline::FaceMode::Additive};
    float tlFaceAlpha_{1.f};
    uint64_t tlFaceDragToken_{};
    int tlSelFaceSpanActor_{-1},tlSelFaceGroup_{-1},tlSelFaceCh_{-1},tlFaceSpanDrag_{};
    uint32_t tlSelFaceSpanId_{};
    int tlSelFaceKeyActor_{-1},tlSelFaceKeyCh_{-1},tlSelFaceKeyIdx_{-1};
    bool tlDraggingFaceKey_{};
    bool tlFaceFocusPending_{};
    float tlDragIn_{},tlDragOut_{},tlDragX_{},tlDragFade_{},tlDefaultFade_{.2f};
    float tlContactFadeIn_{.30f},tlContactFadeOut_{.30f};
    bool tlHelpOpen_{};
    int tlFirstRow_{},tlRootCh_{52},tlRevealGroup_{-1};
    static int tl_group(int ch){return ch<22?ch:ch<37?22:ch<52?37:52;}
    static int tl_group_end(int g){return g<22?g+1:g<52?g+15:56;}
    void tl_clear_selection(){
        tlExtraGroup_=-1;tlExtraDrag_=false;tlExtraScope_=0;tlExtraLo_=tlExtraHi_=0.f;tlCameraSpanId_=0;tlCameraDrag_=0;
        tlSelSpanId_=0;tlSelContactId_=0;tlSelKeyIdx_=-1;tlRevealGroup_=-1;
        tlSpanDrag_=0;tlContactDrag_=0;tlDraggingKey_=false;
        tlSelContactKeyIdx_=-1;tlDraggingContactKey_=false;
        tlSelFaceSpanId_=0;tlFaceSpanDrag_=0;tlSelFaceKeyIdx_=-1;tlDraggingFaceKey_=false;
    }
    void tl_select_span(int slot,int ch,uint32_t id){
        tlSelKeyIdx_=-1;tlSelContactId_=0;tlContactDrag_=0;
        tlSelContactKeyIdx_=-1;tlDraggingContactKey_=false;
        tlSelFaceSpanId_=0;tlFaceSpanDrag_=0;tlSelFaceKeyIdx_=-1;tlDraggingFaceKey_=false;
        tlSelSpanActor_=slot;tlSelSpanCh_=ch;tlSelSpanId_=id;tlSelSpanGroup_=tl_group(ch);tlRevealGroup_=tlSelSpanGroup_;
    }
    void tl_select_contact(uint32_t id,wuwa_live_timeline::ContactLimb limb,int keyIdx=-1){
        tlSelSpanId_=0;tlSelKeyIdx_=-1;tlSpanDrag_=0;tlDraggingKey_=false;
        tlSelFaceSpanId_=0;tlFaceSpanDrag_=0;tlSelFaceKeyIdx_=-1;tlDraggingFaceKey_=false;
        tlSelContactId_=id;tlSelContactKeyIdx_=keyIdx;tlDraggingContactKey_=false;tlRevealGroup_=100+int(limb);
    }
    void tl_select_face_span(int slot,int ch,uint32_t id){
        tlSelSpanId_=0;tlSelKeyIdx_=-1;tlSpanDrag_=0;tlDraggingKey_=false;
        tlSelContactId_=0;tlContactDrag_=0;tlSelContactKeyIdx_=-1;tlDraggingContactKey_=false;
        tlSelFaceKeyIdx_=-1;tlDraggingFaceKey_=false;
        tlSelFaceSpanActor_=slot;tlSelFaceCh_=ch;tlSelFaceSpanId_=id;
        tlSelFaceGroup_=wuwa_live_timeline::face_channel_group(ch);
        tlRevealGroup_=200+tlSelFaceGroup_;
    }
    static const char* tl_face_group_label(int fg,bool zh){
        switch(fg){
        case 0:  return zh?"表情·眉眼":"Face eyes";
        case 1:  return zh?"表情·嘴型":"Face mouth";
        case 2:  return zh?"表情·视线":"Face gaze";
        default: return zh?"表情·其他":"Face other";
        }
    }
    static const char* tl_limb_label(wuwa_live_timeline::ContactLimb limb,bool zh){
        using L=wuwa_live_timeline::ContactLimb;
        switch(limb){
        case L::LeftHand:  return zh?"左掌":"L palm";
        case L::RightHand: return zh?"右掌":"R palm";
        case L::LeftFoot:  return zh?"左脚":"L foot";
        case L::RightFoot: return zh?"右脚":"R foot";
        default:           return "?";
        }
    }
    static const char* tl_anchor_label(wuwa_live_timeline::ContactAnchor a,bool zh){
        using A=wuwa_live_timeline::ContactAnchor;
        switch(a){
        case A::LeftPalm:      return zh?"左掌":"L palm";
        case A::RightPalm:     return zh?"右掌":"R palm";
        case A::LeftShoulder:  return zh?"左肩":"L shldr";
        case A::RightShoulder: return zh?"右肩":"R shldr";
        case A::Waist:         return zh?"腰部":"Waist";
        case A::Head:          return zh?"头部":"Head";
        default:               return "?";
        }
    }
    static std::string tl_contact_reject_msg(wuwa_live_timeline::ContactReject rej,uint32_t conflictId,bool zh){
        using R=wuwa_live_timeline::ContactReject;
        switch(rej){
        case R::SelfContact:       return zh?"1C 不支持同一演员自接触":"Self-contact is not supported";
        case R::SameSourceOverlap: return zh?("同肢体区间与接触 #"+std::to_string(conflictId)+" 冲突"):("Overlaps contact #"+std::to_string(conflictId));
        case R::CycleDependency:   return zh?("与接触 #"+std::to_string(conflictId)+" 形成同期循环依赖"):("Cycle conflict with contact #"+std::to_string(conflictId));
        case R::NotSwappable:      return zh?"仅双掌接触支持交换跟随方向":"Only hand-to-hand contacts can swap direction";
        case R::LimitReached:      return zh?"接触锁定数量已达上限":"Contact limit reached";
        case R::ReadOnly:          return zh?"只读文件禁止编辑":"Read-only edit file";
        default:                   return zh?"接触参数无效":"Invalid contact settings";
        }
    }
    wuwa_live_timeline::Interp tlDefaultInterp_{wuwa_live_timeline::Interp::Smooth};
    int tlScope_{1},tlCurveChannel_{2},tlHandle_{},tlNav_{};
    float tlNavTime_{},tlNavLo_{},tlNavHi_{};
    float tlZoom_{1.f}, tlScroll_{0.f};
    uint64_t tlDragSeq_{0}, tlActiveDragToken_{0};
    uint64_t tlRebakeCheckGen_{0}, tlRebakeCheckEditVer_{0}, tlLastRebakeToastTicket_{0};
    int tlRebakeCheckMirrorMask_{-1};
    bool tlVpDragging_{false};
    wuwa_live_pose::V3 tlIkGoal_{}, tlIkPole_{};
    int tlSelActor_{-1}, tlSelCh_{-1}, tlSelKeyIdx_{-1};
    bool tlDraggingKey_{false};
    std::string tlNotice_;
    ULONGLONG tlNoticeUntil_{0};
    wuwa_live_timeline::TimelineEdit tlScratchEdit_{};
    wuwa_live_timeline::TimelineHistory tlScratchHistory_{};

    bool tlFine_{},tlDots_{true},tlRings_{true},tlMicro_{},tlGrab_{},tlTip_{},tlScrub_{};
    int tlAxis_{-1},tlFocusPending_{-1};
    ImVec2 tlTangent_{};
    static bool tl_core(int j){
        return j==0||j==3||j==5||(j>=7&&j<=9)||(j>=11&&j<=16)||(j>=18&&j<=20);
    }
    static int tl_parent(int j,int first,bool fine){
        if(first)return (j-first)%3?j-1:first==22?9:13;
        int p=wuwa_live_pose::links[j];
        while(!fine&&p>=0&&!tl_core(p))p=wuwa_live_pose::links[p];
        return p;
    }
    static void tl_time(char (&buf)[24],float seconds){
        const int ticks=int(std::lround(seconds*100.f));
        std::snprintf(buf,sizeof buf,"%02d:%02d.%02d",ticks/6000,ticks/100%60,ticks%100);
    }
    static void tl_hint(const char* hint){
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))ImGui::SetTooltip("%s",hint);
    }
    int tl_compass(ImDrawList* draw,ImVec2 start,float w,bool zh,bool over,const wuwa_live_preview::Observer& camera){
        using namespace wuwa_live_pose;
        ImVec2 c(start.x+w-46,start.y+46);
        auto point=[&](V3 p){return ImVec2(c.x+18*dot(p,camera.right()),c.y-18*dot(p,camera.up()));};
        const char* faces[]{"正","背","左","右","顶","底","F","B","L","R","U","D"};
        int face=-1;
        auto mouse=ImGui::GetIO().MousePos;
        for(int i=0;i<6;++i){
            int a=i/2;
            V3 n=axes[a]*(i%2?-1.f:1.f);
            float d=dot(n,camera.front());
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
        float x=start.x+9;
        for(int i:{0,1,2,3,4,5}){
            ImVec2 p(x,start.y+9),q(x+27,start.y+35);
            bool hot=over&&mouse.x>=p.x&&mouse.x<q.x&&mouse.y>=p.y&&mouse.y<q.y;
            if(hot)face=i;
            bool active=dot(camera.front(),axes[i/2])*(i%2?-1.f:1.f)>.999f;
            draw->AddRectFilled(p,q,hot||active?IM_COL32(32,96,116,245):IM_COL32(42,56,73,227),4);
            draw->AddText(ImVec2(x+(zh?6:9),p.y+5),IM_COL32_WHITE,faces[i+(zh?0:6)]);
            x+=30;
        }
        return face;
    }
    struct TlHit {
        int joint=-1,axis=-1;
        bool tip=false;
        ImVec2 tangent{};
    };
    template<class Project,class Edited>
    TlHit tl_skeleton(ImDrawList* draw,Project project,Edited edited,bool over,float width,bool zh){
        namespace pose=wuwa_live_pose;
        auto& view=*timeline_;
        const auto& v=view.actors[view.selected];
        const auto& sw=view.shown.world[view.selected];
        const auto& camera=view.shown.camera;
        const auto mouse=ImGui::GetIO().MousePos;
        const int first=tlPoseTab_==1?22:tlPoseTab_==2?37:0;
        const int last=first?first+15:22;
        TlHit hit;
        if(tlPoseTab_==3)return hit;
        if(tlFine_&&tlRings_){
            const auto& bone=sw[v.indices[tlJoint_]];
            const float depth=camera.distance-(camera.perspective?pose::dot(bone.position-camera.focus,camera.front()):0.f);
            const float radius=112.f*depth/(width*camera.focal);
            constexpr ImU32 colors[]{IM_COL32(255,124,117,230),IM_COL32(112,242,163,230),IM_COL32(100,181,255,230)};
            float best=64.f;
            for(int axis=0;axis<3;++axis){
                pose::Ring arc{bone.position,pose::rotate(bone.rotation,pose::axes[(axis+1)%3])*radius,
                    pose::rotate(bone.rotation,pose::axes[(axis+2)%3])*radius};
                ImVec2 a{};
                bool valid=project(arc.point(0),a);
                for(int edge=1;edge<=pose::ring_edges;++edge){
                    ImVec2 b{};
                    const bool next=project(arc.point(edge*(360.f/pose::ring_edges)),b);
                    if(valid&&next){
                        draw->AddLine(a,b,colors[axis],tlAxis_==axis?4.f:2.f);
                        const float dx=mouse.x-(a.x+b.x)*.5f,dy=mouse.y-(a.y+b.y)*.5f;
                        const float d=dx*dx+dy*dy;
                        if(over&&d<best){
                            const float len=std::hypot(b.x-a.x,b.y-a.y);
                            if(len>1){best=d;hit.axis=axis;hit.tangent={(b.x-a.x)/len,(b.y-a.y)/len};}
                        }
                    }
                    valid=next;a=b;
                }
            }
        }
        if(!tlDots_)return hit;
        ImVec2 points[52]{};
        bool shown[52]{};
        float nearest=14.f;
        auto test=[&](ImVec2 p,int j,bool tip){
            if(!over)return;
            const float d=std::hypot(mouse.x-p.x,mouse.y-p.y);
            if(d<nearest){nearest=d;hit.joint=j;hit.tip=tip;hit.axis=-1;}
        };
        if(first){
            const int wrist=first==22?9:13;
            shown[wrist]=project(sw[v.indices[wrist]].position,points[wrist]);
        }
        for(int j=first;j<last;++j){
            if(!first&&!tlFine_&&!tl_core(j))continue;
            if(!project(sw[v.indices[j]].position,points[j]))continue;
            shown[j]=true;
            const int parent=tl_parent(j,first,tlFine_);
            if(parent>=0&&shown[parent])draw->AddLine(points[parent],points[j],IM_COL32(78,211,240,185),2);
            test(points[j],j,false);
        }
        if(first)for(int j=first+2;j<last;j+=3){
            if(!shown[j]||!shown[j-1])continue;
            auto p=points[j],b=points[j-1];
            const int distal=v.distal[(j-22)/3];
            if(distal>=0){
                b=p;
                if(!project(sw[distal].position,p))continue;
                draw->AddLine(b,p,IM_COL32(78,211,240,185),2);
            }
            const float length=std::hypot(p.x-b.x,p.y-b.y);
            const float gain=(std::max)(.85f,19.f/(std::max)(1.f,length));
            ImVec2 tip{p.x+(p.x-b.x)*gain,p.y+(p.y-b.y)*gain};
            if(length<1)tip.y=p.y-19;
            draw->AddLine(p,tip,IM_COL32(255,193,100,175),2);
            draw->AddCircle(tip,8,IM_COL32(255,193,100,255),20,3);
            test(tip,j,true);
        }
        for(int j=first;j<last;++j)if(shown[j]){
            const auto p=points[j];
            const float r=j==hit.joint?7.f:first?4.f:5.f;
            draw->AddCircleFilled(p,r+1.5f,IM_COL32(6,20,30,220),16);
            draw->AddCircleFilled(p,r,edited(j)?IM_COL32(255,172,75,255):IM_COL32(127,230,241,255),16);
            if(j==tlJoint_)draw->AddCircle(p,10,IM_COL32_WHITE,20,2);
            if(j==hit.joint)draw->AddCircle(p,13,IM_COL32(255,206,99,255),20,2);
        }
        if(hit.joint>=0&&!ImGui::IsItemActive()){
            const bool linked=tlIkMode_&&wuwa_live_preview::Viewport::endpoint(hit.joint);
            const char* action=hit.tip?(zh?"上下弯整指 / 左右分指":"Vertical curl / horizontal spread"):
                linked?(zh?"左拖拉动手臂或腿":"Drag to move limb"):hit.joint==0?(zh?"左拖移动站位":"Drag to move actor"):
                (zh?"左拖旋转":"Drag to rotate");
            ImGui::SetTooltip("%s · %s / %s",joint_label(hit.joint,zh).c_str(),action,
                zh?"Shift 精细 / 双击聚焦":"Shift for precision / Double-click to focus");
        }
        return hit;
    }

    void tl_toast(std::string msg){
        tlNotice_=std::move(msg);
        tlNoticeUntil_=GetTickCount64()+3200ull;
    }
    int tl_active_project_index() const noexcept {
        if(playingProject_>=0&&playingProject_<int(projects_.size()))return playingProject_;
        if(project_>=0&&project_<int(projects_.size()))return project_;
        return -1;
    }
    wuwa_live_timeline::TimelineEdit& tl_edit_ref(){
        const int idx=tl_active_project_index();
        return idx>=0?projects_[idx].edit:tlScratchEdit_;
    }
    wuwa_live_timeline::TimelineHistory& tl_history_ref(){
        const int idx=tl_active_project_index();
        return idx>=0?projects_[idx].editHistory:tlScratchHistory_;
    }
    void tl_publish_live(){
        const int idx=tl_active_project_index();
        if(idx>=0){
            publish_timeline_edit(idx);
        }else{
            auto snap=tlScratchEdit_.empty()
                ? std::shared_ptr<const wuwa_live_timeline::TimelineEdit>{}
                : std::make_shared<const wuwa_live_timeline::TimelineEdit>(tlScratchEdit_);
            auto prev=wuwa_live_dance::player.publish_timeline_edit(std::move(snap));
            retiredTimelineEdits_[retiredTimelineIdx_]=std::move(prev);
            retiredTimelineIdx_=(retiredTimelineIdx_+1)%retiredTimelineEdits_.size();
        }
        wuwa_live_preview::first_frame.store(true,std::memory_order_release);
    }
    void close_timeline(){
        wuwa_live_mmd::rebakeService.cancel();
        studioPending_=0;
        tlVpDragging_=false;
        tlDraggingKey_=false;
        tlActiveDragToken_=0;
        tlRebakeCheckGen_=0;tlRebakeCheckEditVer_=0;tlRebakeCheckMirrorMask_=-1;
        wuwa_live_preview::stage_refresh_ms.store(0,std::memory_order_relaxed);
        timeline_.reset();
    }
    bool studio_transport(const std::shared_ptr<const wuwa_live_dance::Ensemble>& cast,
                          bool pause,float seek=-1,float speed=0){
        auto& desk=wuwa_live_duo::desk;
        std::scoped_lock lock(desk.mutex);
        auto& live=desk.stage;
        auto& player=wuwa_live_dance::player;
        if(live.kind!=wuwa_live_duo::Duet||(live.hand!=1&&live.hand!=2)||player.ensemble.load()!=cast)return false;
        const int hand=pause?2:1;
        player.paused=pause;
        if(seek>=0)player.seek=std::clamp(seek,0.f,cast->duration);
        if(speed>0)player.tempo=speed;
        if(live.hand!=hand||speed>0){live.hand=hand;live.publish(live.lead);}
        return true;
    }
    void enter_timeline(const std::shared_ptr<const wuwa_live_dance::Ensemble>& cast){
        if(!studio_transport(cast,true))return;
        timeline_=std::make_unique<wuwa_live_preview::StageViewport>(cast);
        tlSyncStageCam_=tlTongue_=tlKeyModeContinuous_=false;
        tlBaseCamera_={};tlCameraMode_={};tlCamToken_=tlParamToken_=0;
        tlFine_=tlMicro_=false;tlDots_=tlRings_=true;tlPoseTab_=0;tlJoint_=5;tlAxis_=tlFocusPending_=-1;
        tlGrab_=tlTip_=tlScrub_=false;
        tlZoom_=1.f;tlScroll_=0.f;tlScope_=1;tlNav_=0;
        tlVpDragging_=false;tlDraggingKey_=false;tlActiveDragToken_=0;
        tlRebakeCheckGen_=0;tlRebakeCheckEditVer_=0;tlRebakeCheckMirrorMask_=-1;
        tl_clear_selection();tlFirstRow_=0;tlHelpOpen_=false;tlRootCh_=52;
        tl_publish_live();
        wuwa_live_preview::first_frame=true;
    }
    bool finish_timeline_prepare(const std::shared_ptr<const wuwa_live_mmd::Result>& result){
        auto& player=wuwa_live_dance::player;
        const auto cast=result?result->studioCast.lock():nullptr;
        if(!studioPending_||!cast||result->studioTicket!=studioPending_||!result->started||
           !result->prepared||!result->error.empty()||cast!=player.ensemble.load()||
           player.time.load()!=0||!player.paused.load()){
            studioPending_=0;
            return false;
        }
        if(!player.tick.load())return false;
        studioPending_=0;
        enter_timeline(cast);
        return bool(timeline_);
    }

    static std::string tl_channel_label(int ch,bool zh){
        if(ch>=0&&ch<52)return joint_label(ch,zh);
        if(ch==wuwa_live_timeline::kChRootX)return zh?"站位前后":"Stage X";
        if(ch==wuwa_live_timeline::kChRootY)return zh?"站位左右":"Stage Y";
        if(ch==wuwa_live_timeline::kChRootZ)return zh?"站位上下":"Stage Z";
        if(ch==wuwa_live_timeline::kChRootYaw)return zh?"原地转身":"Root Yaw";
        return "?";
    }

    bool draw_timeline(bool zh){
        namespace ui=wuwa_live_ui;
        namespace pv=wuwa_live_preview;
        namespace tl=wuwa_live_timeline;
        namespace pose=wuwa_live_pose;
        auto& view=*timeline_;
        const auto& cast=view.ensemble;
        auto& player=wuwa_live_dance::player;
        {
            auto& desk=wuwa_live_duo::desk;
            std::scoped_lock lock(desk.mutex);
            if(cast!=player.ensemble.load()||desk.stage.kind!=wuwa_live_duo::Duet||
               (desk.stage.hand!=1&&desk.stage.hand!=2))return false;
        }
        auto& edit=tl_edit_ref();
        auto& hist=tl_history_ref();
        const int editProjIdx=tl_active_project_index();
        const bool readOnly=edit.readOnlyUnsupported;
        const bool paused=player.paused.load();
        const float duration=(std::max)(cast->duration,0.001f),seek=player.seek.load();
        const float t=std::clamp(seek>=0?seek:player.time.load(),0.f,duration);
        const float a=player.loop_from.load(),b=player.loop_to.load();
        const bool loop=player.loop.load();
        const float width=ImGui::GetContentRegionAvail().x;
        compact_content_height_=view.layout==940?560.f:view.layout==1180?758.f:940.f;

        if(view.selected<0||view.selected>=cast->count)view.selected=0;
        const int sel=view.selected;
        const bool selMirrored=player.mirror[size_t(sel)].load();
        const int selModel=cast->members[size_t(sel)].model;
        auto& selActorView=view.actors[size_t(sel)];
        auto& selActorTrack=edit.actors[size_t(sel)];

        auto stamp_authored=[&](int slot){
            if(slot<0||slot>=cast->count)return;
            auto& at=edit.actors[size_t(slot)];
            if(at.authoredModel<0)at.authoredModel=cast->members[size_t(slot)].model;
        };
        auto begin_edit=[&](uint64_t dragToken=0){
            hist.push_before(edit,dragToken);
            stamp_authored(sel);
        };
        auto interval=[&](float anchor,float minRadius=1.f){
            const bool range=b>a+.05f&&anchor>=a&&anchor<=b;
            const float radius=(std::max)(minRadius,tlDefaultFade_/.9f);
            const float lo=range?a:(std::max)(0.f,anchor-radius);
            const float hi=range?b:(std::min)(duration,anchor+radius);
            return std::array<float,3>{lo,hi,(std::min)(tlDefaultFade_,(hi-lo)*.5f)};
        };
        auto local_clip=[&](int slot,int ch,float anchor,pose::V3 target){
            const auto [lo,hi,fade]=interval(anchor);
            const auto id=edit.insert_span_range(slot,ch,lo,(std::min)(anchor,lo+fade),
                (std::max)(anchor,hi-fade),hi,duration,target,true,anchor);
            if(id)tl_select_span(slot,ch,id);
            return id;
        };
        auto key_index_range=[](const auto& keys,float time,int sc,float loVal,float hiVal){
            for(int i=0;i<int(keys.size());++i){
                if(keys[size_t(i)].scope==sc&&keys[size_t(i)].lo==loVal&&keys[size_t(i)].hi==hiVal&&
                   std::abs(keys[size_t(i)].time-time)<=tl::kKeyMergeEps)return i;
            }
            return -1;
        };
        auto key_index_scoped=[](const auto& keys,float time,int prefScope=-1){
            int activeIdx=-1,prefIdx=-1,fallbackIdx=-1;
            const auto activePair=tl::eval_key_pair(keys,time);
            for(int i=0;i<int(keys.size());++i){
                if(std::abs(keys[size_t(i)].time-time)>tl::kKeyMergeEps)continue;
                if(activePair.left==&keys[size_t(i)])activeIdx=i;
                if(prefScope>=0&&keys[size_t(i)].scope==prefScope&&keys[size_t(i)].covers(time))prefIdx=i;
                if(fallbackIdx<0||keys[size_t(i)].scope>keys[size_t(fallbackIdx)].scope)fallbackIdx=i;
            }
            if(activeIdx>=0)return activeIdx;
            if(prefIdx>=0)return prefIdx;
            return fallbackIdx;
        };
        auto key_index=[&](const auto& keys,float time){return key_index_scoped(keys,time,tlScope_);};
        auto resolve_key_scope=[&](float at,bool isCamera,int& outScope,float& outLo,float& outHi,
                                   int existingScope=-1,float existingLo=0.f,float existingHi=0.f)->bool{
            (void)isCamera;
            outScope=tlScope_;outLo=outHi=0.f;
            if(existingScope>=0&&existingScope==tlScope_){
                outScope=existingScope;outLo=existingLo;outHi=existingHi;
                if(outScope==0||(at>=outLo&&at<=outHi))return true;
            }
            if(tlScope_==0){outScope=0;outLo=outHi=0.f;return true;}
            if(tlScope_==1){
                const auto& sourceClip=cast->primaryClip?cast->primaryClip:cast->members[0].clip;
                if(sourceClip&&sourceClip->shot_bounds(at,outLo,outHi)){
                    outScope=1;return true;
                }
                if(!isCamera&&b>a+.05f&&at>=a&&at<=b){outScope=2;outLo=a;outHi=b;return true;}
                tl_toast(zh?"无分镜，请先点顶部「设 A」「设 B」框出区间，或改选「全曲编辑」":"No cuts. Set A/B or choose Whole.");
                return false;
            }
            if(b>a&&at>=a&&at<=b){outScope=2;outLo=a;outHi=b;return true;}
            tl_toast(zh?"请先点顶部「设 A」「设 B」并在 A-B 之间打点":"Set A/B and key inside");
            return false;
        };
        auto local_face_clip=[&](int slot,int ch,float anchor,tl::FaceMode mode,float target,float alpha){
            const auto [lo,hi,fade]=interval(anchor);
            const auto id=edit.insert_face_span_range(slot,ch,lo,(std::min)(anchor,lo+fade),
                (std::max)(anchor,hi-fade),hi,duration,mode,target,alpha,true,anchor);
            if(id)tl_select_face_span(slot,ch,id);
            return id;
        };
        auto write_face_channel_auto=[&](int slot,int ch,tl::FaceMode mode,float val,float alpha,uint64_t dragToken,bool forceKey=false){
            if(readOnly||!tl::is_valid_face_channel(ch))return;
            auto& keys=edit.actors[size_t(slot)].face[size_t(ch)].keys;
            const auto activePair=tl::eval_key_pair(keys,t);
            const bool activeScoped=activePair.left&&activePair.left->scope!=0;
            const int exactIdx=key_index(keys,t);
            const bool usePoint=forceKey||tlKeyModeContinuous_||activeScoped||(exactIdx>=0&&!edit.find_face_span_at(slot,ch,t));
            bool replaceNearby=false;
            tl::Interp nearbyInterp=tlDefaultInterp_;
            tl::KeyEase nearbyEase{};
            if(!usePoint){
                if(auto* sp=edit.find_face_span_at(slot,ch,t)){
                    begin_edit(dragToken);
                    if(edit.update_face_span_target(slot,ch,sp->id,mode,val,alpha,t))tl_select_face_span(slot,ch,sp->id);
                    return;
                }
                const bool nearby=keys.size()==1&&keys[0].scope==0&&
                    tlSelFaceKeyActor_==slot&&tlSelFaceKeyCh_==ch&&tlSelFaceKeyIdx_==0&&
                    std::abs(keys[0].time-t)<=.05f;
                if(nearby){
                    replaceNearby=true;nearbyInterp=keys[0].interp;nearbyEase=keys[0].ease;
                }else{
                    begin_edit(dragToken);
                    if(local_face_clip(slot,ch,t,mode,val,alpha))return;
                }
            }
            int sc=0;float slo=0.f,shi=0.f;
            const bool inheritActive=activeScoped&&!tlKeyModeContinuous_&&!forceKey;
            const bool hasExact=exactIdx>=0&&exactIdx<int(keys.size());
            if(replaceNearby){
                sc=0;slo=0.f;shi=0.f;
            }else if(inheritActive){
                sc=activePair.left->scope;slo=activePair.left->lo;shi=activePair.left->hi;
            }else if(!resolve_key_scope(t,false,sc,slo,shi,
                hasExact?keys[size_t(exactIdx)].scope:-1,
                hasExact?keys[size_t(exactIdx)].lo:0.f,
                hasExact?keys[size_t(exactIdx)].hi:0.f))return;
            const int sameRangeIdx=replaceNearby?-1:key_index_range(keys,t,sc,slo,shi);
            const float kt=sameRangeIdx>=0?keys[size_t(sameRangeIdx)].time:t;
            const auto interp=replaceNearby?nearbyInterp:(sameRangeIdx>=0
                ? keys[size_t(sameRangeIdx)].interp
                : (tlKeyModeContinuous_?tl::Interp::Smooth:tlDefaultInterp_));
            begin_edit(dragToken);
            if(replaceNearby)edit.remove_face_key_at(slot,ch,0);
            if(sc==0)if(const auto* sp=edit.find_face_span_at(slot,ch,kt)){
                if(tlSelFaceSpanId_==sp->id&&tlSelFaceSpanActor_==slot&&tlSelFaceCh_==ch)tlSelFaceSpanId_=0;
                edit.remove_face_span(slot,ch,sp->id);
            }
            if(edit.set_face_key(slot,ch,kt,mode,val,alpha,interp,sc,slo,shi,replaceNearby?&nearbyEase:nullptr)){
                tlSelFaceSpanId_=0;tlSelFaceKeyActor_=slot;tlSelFaceKeyCh_=ch;
                tlSelFaceKeyIdx_=key_index_range(keys,kt,sc,slo,shi);
                tlRevealGroup_=200+tl::face_channel_group(ch);
            }
        };
        auto clear_face_channel_at=[&](int slot,int ch,uint64_t dragToken){
            if(readOnly||!tl::is_valid_face_channel(ch))return;
            const auto* sp=edit.find_face_span_at(slot,ch,t);
            const auto& keys=edit.actors[size_t(slot)].face[size_t(ch)].keys;
            const int ki=key_index(keys,t);
            const bool singleGlobal=keys.size()==1&&keys[0].scope==0;
            if(!sp&&ki<0&&!singleGlobal)return;
            begin_edit(dragToken);
            if(sp){
                if(tlSelFaceSpanId_==sp->id&&tlSelFaceSpanActor_==slot&&tlSelFaceCh_==ch)tlSelFaceSpanId_=0;
                edit.remove_face_span(slot,ch,sp->id);
            }
            if(ki>=0){
                edit.remove_face_key_at(slot,ch,size_t(ki));
                if(tlSelFaceKeyActor_==slot&&tlSelFaceKeyCh_==ch){
                    if(tlSelFaceKeyIdx_==ki)tlSelFaceKeyIdx_=-1;
                    else if(tlSelFaceKeyIdx_>ki)--tlSelFaceKeyIdx_;
                }
            }else if(singleGlobal){
                edit.remove_face_key_at(slot,ch,0);
                if(tlSelFaceKeyActor_==slot&&tlSelFaceKeyCh_==ch)tlSelFaceKeyIdx_=-1;
            }
        };
        auto write_channel_auto=[&](int slot,int ch,pose::V3 canonicalVal,uint64_t dragToken,bool forceKey=false){
            if(readOnly)return;
            auto& keys=edit.actors[slot].pose[ch].keys;
            const auto activePair=tl::eval_key_pair(keys,t);
            const bool activeScoped=activePair.left&&activePair.left->scope!=0;
            const int exactIdx=key_index(keys,t);
            const bool usePoint=forceKey||tlKeyModeContinuous_||activeScoped||(exactIdx>=0&&!edit.find_span_at(slot,ch,t));
            bool replaceNearby=false;
            tl::Interp nearbyInterp=tlDefaultInterp_;
            tl::KeyEase nearbyEase{};
            if(!usePoint){
                if(auto* sp=edit.find_span_at(slot,ch,t)){
                    begin_edit(dragToken);
                    if(edit.update_span_target(slot,ch,sp->id,canonicalVal,t))tl_select_span(slot,ch,sp->id);
                    return;
                }
                const bool nearby=keys.size()==1&&keys[0].scope==0&&
                    tlSelActor_==slot&&tlSelCh_==ch&&tlSelKeyIdx_==0&&
                    std::abs(keys[0].time-t)<=.05f;
                if(nearby){
                    replaceNearby=true;nearbyInterp=keys[0].interp;nearbyEase=keys[0].ease;
                }else{
                    begin_edit(dragToken);
                    if(local_clip(slot,ch,t,canonicalVal))return;
                }
            }
            int sc=0;float slo=0.f,shi=0.f;
            const bool inheritActive=activeScoped&&!tlKeyModeContinuous_&&!forceKey;
            const bool hasExact=exactIdx>=0&&exactIdx<int(keys.size());
            if(replaceNearby){
                sc=0;slo=0.f;shi=0.f;
            }else if(inheritActive){
                sc=activePair.left->scope;slo=activePair.left->lo;shi=activePair.left->hi;
            }else if(!resolve_key_scope(t,false,sc,slo,shi,
                hasExact?keys[size_t(exactIdx)].scope:-1,
                hasExact?keys[size_t(exactIdx)].lo:0.f,
                hasExact?keys[size_t(exactIdx)].hi:0.f))return;
            const int sameRangeIdx=replaceNearby?-1:key_index_range(keys,t,sc,slo,shi);
            const float kt=sameRangeIdx>=0?keys[size_t(sameRangeIdx)].time:t;
            const auto interp=replaceNearby?nearbyInterp:(sameRangeIdx>=0
                ? keys[size_t(sameRangeIdx)].interp
                : (tlKeyModeContinuous_?tl::Interp::Smooth:tlDefaultInterp_));
            begin_edit(dragToken);
            if(replaceNearby)edit.remove_key_at(slot,ch,0);
            if(sc==0)if(const auto* sp=edit.find_span_at(slot,ch,kt)){
                if(tlSelSpanId_==sp->id&&tlSelSpanActor_==slot&&tlSelSpanCh_==ch)tlSelSpanId_=0;
                edit.remove_span(slot,ch,sp->id);
            }
            if(edit.set_key(slot,ch,kt,canonicalVal,interp,sc,slo,shi,replaceNearby?&nearbyEase:nullptr)){
                tlSelSpanId_=0;tlSelActor_=slot;tlSelCh_=ch;tlSelKeyIdx_=key_index_range(keys,kt,sc,slo,shi);tlRevealGroup_=tl_group(ch);
            }
        };
        auto read_visual_joint_deg=[&](int visJoint)->pose::V3{
            const int canonJ=selMirrored?tl::mirror_joint_index(visJoint):visJoint;
            const pose::Q qCanon=tl::eval_joint_channel(selActorTrack.pose[size_t(canonJ)],t);
            const pose::Q qVis=(selMirrored&&selActorView.bones)
                ? tl::mirror_joint_delta(qCanon,canonJ,selActorView.bind,selActorView.indices)
                : qCanon;
            return pose::angles(qVis);
        };
        auto write_visual_joint_deg=[&](int visJoint,pose::V3 visDeg,uint64_t dragToken,bool allowMirrorPair,bool publish=true,bool forceKey=false){
            if(readOnly)return;
            const auto writeOne=[&](int vj,pose::V3 vdeg){
                const int cj=selMirrored?tl::mirror_joint_index(vj):vj;
                const pose::Q qv=pose::euler(vdeg);
                const pose::Q qc=(selMirrored&&selActorView.bones)
                    ? tl::mirror_joint_delta(qv,vj,selActorView.bind,selActorView.indices)
                    : qv;
                write_channel_auto(sel,cj,pose::angles(qc),dragToken,forceKey);
            };
            if(allowMirrorPair&&tlMirrorEdit_&&selActorView.bones){
                const int pairVis=tl::mirror_joint_index(visJoint);
                if(pairVis!=visJoint){
                    const pose::Q qMirrorVis=tl::mirror_joint_delta(pose::euler(visDeg),visJoint,selActorView.bind,selActorView.indices);
                    writeOne(pairVis,pose::angles(qMirrorVis));
                }
            }
            writeOne(visJoint,visDeg);
            if(publish)tl_publish_live();
        };
        auto read_visual_root=[&](pose::V3& visPos,float& visYaw){
            const pose::V3 cPos{
                tl::eval_scalar_channel(selActorTrack.pose[tl::kChRootX],t),
                tl::eval_scalar_channel(selActorTrack.pose[tl::kChRootY],t),
                tl::eval_scalar_channel(selActorTrack.pose[tl::kChRootZ],t)};
            const float cYaw=tl::eval_scalar_channel(selActorTrack.pose[tl::kChRootYaw],t);
            visPos=selMirrored?tl::mirror_root_pos(cPos):cPos;
            visYaw=selMirrored?tl::mirror_root_yaw(cYaw):cYaw;
        };
        auto write_visual_root_channel=[&](int ch,float visVal,uint64_t dragToken,bool forceKey=false){
            if(readOnly)return;
            tlRootCh_=ch;
            float cVal=visVal;
            if(selMirrored&&(ch==tl::kChRootY||ch==tl::kChRootYaw))cVal=-cVal;
            write_channel_auto(sel,ch,{cVal,0.f,0.f},dragToken,forceKey);
            tl_publish_live();
        };
        auto do_undo=[&](){
            if(hist.undo(edit)){
                tl_clear_selection();
                tl_publish_live();
                tl_toast(zh?"已撤销":"Undone");
            }
        };
        auto do_redo=[&](){
            if(hist.redo(edit)){
                tl_clear_selection();
                tl_publish_live();
                tl_toast(zh?"已重做":"Redone");
            }
        };
        auto do_save=[&](){
            if(readOnly){
                tl_toast(zh?"精修文件含不支持记录，禁止覆盖":"Read-only unsupported file");
                return;
            }
            if(editProjIdx>=0){
                if(save_project_index(editProjIdx,zh,true))tl_toast(zh?"已保存项目与精修轨道":"Saved project & edits");
                else tl_toast(zh?"保存失败，已保留内存编辑":"Save failed");
            }else{
                tl_toast(zh?"无关联项目可保存":"No project attached");
            }
        };

        auto& io=ImGui::GetIO();
        if(!readOnly&&!io.WantTextInput&&!ImGui::IsMouseDown(0)&&!ImGui::IsMouseDown(1)){
            if(io.KeyCtrl&&ImGui::IsKeyPressed(ImGuiKey_Z,false)){
                if(io.KeyShift)do_redo(); else do_undo();
            }else if(io.KeyCtrl&&ImGui::IsKeyPressed(ImGuiKey_Y,false)){
                do_redo();
            }else if(io.KeyCtrl&&ImGui::IsKeyPressed(ImGuiKey_S,false)){
                do_save();
            }else if(tlPickingContact_&&ImGui::IsKeyPressed(ImGuiKey_Escape,false)){
                tlPickingContact_=false;
            }
        }
        if(tlContactTargetActor_==sel||tlContactTargetActor_<0||tlContactTargetActor_>=cast->count){
            tlContactTargetActor_=-1;
            for(int k=0;k<cast->count;++k)if(k!=sel){tlContactTargetActor_=k;break;}
        }
        auto find_contact_diag=[&](uint32_t cid)->const tl::ContactDiag*{
            for(const auto& d:view.contactDiags)if(d.id==cid)return &d;
            return nullptr;
        };
        auto place_contact_window=[&](tl::ContactLock& c){
            float gapLo=0.f,gapHi=duration;
            for(const auto& ex:edit.contacts){
                if(!ex.enabled||ex.sourceActor!=c.sourceActor||ex.sourceLimb!=c.sourceLimb)continue;
                if(ex.end<=t+1e-4f)gapLo=(std::max)(gapLo,ex.end);
                if(ex.start>=t-1e-4f)gapHi=(std::min)(gapHi,ex.start);
            }
            const bool useAb=b>a+.05f&&t>=a&&t<=b;
            float slo=0.f,shi=0.f;
            const auto& sourceClip=cast->primaryClip?cast->primaryClip:cast->members[0].clip;
            const bool hasShot=tlScope_==1&&sourceClip&&sourceClip->shot_bounds(t,slo,shi)&&shi>slo+.05f;
            if(tlScope_==2&&useAb){
                c.start=(std::max)(gapLo,a);c.end=(std::min)(gapHi,b);
            }else if(hasShot&&tlKeyModeContinuous_){
                c.start=(std::max)(gapLo,slo);c.end=(std::min)(gapHi,shi);
            }else if(tlScope_==0&&tlKeyModeContinuous_){
                c.start=gapLo;c.end=gapHi;
            }else if(useAb){
                c.start=(std::max)(gapLo,a);c.end=(std::min)(gapHi,b);
            }else{
                c.start=(std::max)(gapLo,t-.50f);
                c.end=(std::min)(gapHi,t+2.50f);
            }
            if(c.end<=c.start+.05f){
                c.start=(std::max)(0.f,duration-.5f);
                c.end=duration;
            }
            c.fadeIn=(std::min)(.30f,(std::max)(0.f,t-c.start));
            c.fadeOut=(std::min)(.30f,(std::max)(0.f,c.end-t-.02f));
            c.strength=1.f;
        };
        auto create_contact_actor=[&](tl::ContactLimb visLimb,int targetSlot,tl::ContactAnchor visAnchor){
            if(readOnly||targetSlot<0||targetSlot>=cast->count||targetSlot==sel)return;
            tl::ContactLock c{};
            c.enabled=true;
            c.sourceActor=sel;
            c.sourceLimb=selMirrored?tl::mirror_contact_limb(visLimb):visLimb;
            c.targetType=tl::ContactTargetType::ActorAnchor;
            c.targetActor=targetSlot;
            const bool tgtMir=player.mirror[size_t(targetSlot)].load();
            c.targetAnchor=tgtMir?tl::mirror_contact_anchor(visAnchor):visAnchor;
            place_contact_window(c);
            tl::ContactReject rej=tl::ContactReject::Ok;
            uint32_t conflict=0;
            const auto before=edit;
            const uint32_t id=edit.add_contact(c,&rej,&conflict);
            if(!id){
                tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                return;
            }
            hist.push_before(before,0);stamp_authored(sel);
            tl_select_contact(id,c.sourceLimb);
            tlPickingContact_=false;
            tl_publish_live();
            const bool tgtNative=(view.sources[size_t(targetSlot)]==pv::Source::Native)||((cast->nativeMask&(1<<targetSlot))!=0);
            if(tgtNative)tl_toast(zh?"目标演员为原生布料，请切至 XPBD 以启用同帧持续接触":"Target uses Native cloth; switch to XPBD for same-frame contact");
            else tl_toast(zh?"已建立持续接触锁定":"Contact lock created");
        };
        auto create_contact_foot=[&](tl::ContactLimb visLimb){
            if(readOnly)return;
            const auto canonLimb=selMirrored?tl::mirror_contact_limb(visLimb):visLimb;
            pose::V3 solePos{};
            if(!view.sole_stage_pos(sel,canonLimb,selMirrored,solePos)){
                tl_toast(zh?"等待 3D 骨架加载后再取落点":"Waiting for 3D rig to capture foot plant");
                return;
            }
            tl::ContactLock c{};
            c.enabled=true;
            c.sourceActor=sel;
            c.sourceLimb=canonLimb;
            c.targetType=tl::ContactTargetType::StagePoint;
            c.targetActor=-1;
            c.targetOffset=solePos;
            place_contact_window(c);
            tl::ContactReject rej=tl::ContactReject::Ok;
            uint32_t conflict=0;
            const auto before=edit;
            const uint32_t id=edit.add_contact(c,&rej,&conflict);
            if(!id){
                tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                return;
            }
            hist.push_before(before,0);stamp_authored(sel);
            tl_select_contact(id,c.sourceLimb);
            tl_publish_live();
            tl_toast(zh?"已取当前鞋底落点并定脚":"Foot locked to current stage point");
        };

        auto edited=[&](int j){
            const int ch=selMirrored?tl::mirror_joint_index(j):j;
            const auto& track=selActorTrack.pose[ch];
            if(track.empty())return false;
            const auto it=std::lower_bound(track.keys.begin(),track.keys.end(),t-tl::kKeyMergeEps,
                [](const auto& key,float time){return key.time<time;});
            return (it!=track.keys.end()&&it->time<=t+tl::kKeyMergeEps)||pose::rotated(tl::eval_joint_channel(track,t));
        };
        // WLE1 stores three mapped segments per digit. Extra distal bones only extend the pull handle.
        auto flex_digit=[&](int first,int digit,float amount,float spread,bool set,uint64_t token){
            const auto& v=selActorView;
            auto point=[&](int j){return v.bind[v.indices[j]].position;};
            const int root=first+3*digit;
            const auto palm=pose::unit(point(first+6)-point(first==22?9:13));
            const auto across=pose::unit(point(first+12)-point(first+3));
            auto toward=pose::unit(pose::cross(palm,across))*(first==22?1.f:-1.f);
            if(!digit)toward=pose::unit(toward+across*1.25f);
            const auto direction=pose::unit(point(root+1)-point(root));
            const auto hinge=pose::unit(pose::cross(direction,toward));
            auto bend=[&](pose::V3 from,pose::V3 to){
                return std::atan2(pose::dot(hinge,pose::cross(from,to)),pose::dot(from,to))/pose::radians;
            };
            const float natural[]{bend(palm,direction),bend(direction,pose::unit(point(root+2)-point(root+1))),0.f};
            constexpr float weights[]{.92f,1.12f,.76f};
            for(int n=0;n<3;++n){
                const int j=root+n,idx=v.indices[j];
                const auto inv=pose::inverse(v.bind[idx].rotation);
                const float angle=amount*weights[n]*(digit?1.f:.45f)-(set&&digit?natural[n]:0.f);
                auto delta=pose::axis_angle(pose::rotate(inv,hinge),angle);
                if(!n)delta=pose::axis_angle(pose::rotate(inv,toward),spread)*delta;
                auto base=pose::euler(read_visual_joint_deg(j));
                if(set){
                    // Recover the underlying local animation from the displayed, already edited pose.
                    const auto& sw=view.shown.world[sel];
                    const int parent=v.bones[idx].parent;
                    if(view.shown.drawn[sel]&&parent>=0){
                        const auto local=pose::inverse(sw[parent].rotation)*sw[idx].rotation;
                        base=pose::unit(base*pose::inverse(local)*v.bones[idx].rotation);
                    }else base={0,0,0,1};
                }
                write_visual_joint_deg(j,pose::angles(pose::unit(base*delta)),token,true,false);
            }
        };
        ui::FontScope font(14);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{4,4});
        auto& cam=view.camera;
        auto sync_camera=[&](bool enabled){
            if(enabled==tlSyncStageCam_)return;
            if(enabled){
                tlFreeObserver_=cam;tlFreeFit_=view.fitOnLoad;
                view.fitOnLoad=false;
            }else{
                cam=tlFreeObserver_;cam.roll=cam.hfov=0;view.fitOnLoad=tlFreeFit_;
            }
            tlSyncStageCam_=enabled;
            tlFocusPending_=-1;tlFaceFocusPending_=false;pv::first_frame=true;
        };
        auto selected_camera_span=[&](){
            return tlExtraGroup_==300&&tlExtraSpan_?edit.find_camera_span_by_id(tlCameraSpanId_):nullptr;
        };
        auto select_camera=[&](uint32_t id,float at,int sc=0,float loVal=0.f,float hiVal=0.f){
            tl_clear_selection();tlRevealGroup_=tlExtraGroup_=300;
            tlCameraSpanId_=id;tlExtraSpan_=id!=0;tlExtraTime_=at;
            tlExtraScope_=sc;tlExtraLo_=loVal;tlExtraHi_=hiVal;
        };
        const auto activeCamPair=tl::camera_pair(edit.cameraKeys,t);
        const bool activeScopedCam=activeCamPair.left&&activeCamPair.left->scope!=0;
        const int cameraIndex=key_index(edit.cameraKeys,t);
        const bool selectedPoint=tlExtraGroup_==300&&!tlExtraSpan_&&std::abs(tlExtraTime_-t)<=tl::kKeyMergeEps;
        const bool usePoint=tlKeyModeContinuous_||activeScopedCam||(cameraIndex>=0&&(selectedPoint||
            (edit.cameraKeys.size()>=2&&!edit.find_camera_span_at(t))));
        if(usePoint&&cameraIndex>=0)tlCameraMode_=edit.cameraKeys[size_t(cameraIndex)].mode;
        else if(!usePoint)if(const auto* sp=edit.find_camera_span_at(t))tlCameraMode_=sp->mode;
        auto camera_name=[&](tl::CameraMode mode){
            return mode==tl::CameraMode::Offset?(zh?"跟着原镜微调":"Follow song"):(zh?"换成新机位":"New angle");
        };
        auto write_camera_at=[&](tl::CameraKey k,bool point,uint64_t token=0,bool convert=false,int convertIdx=-1){
            if(readOnly)return false;
            uint32_t id=0;
            int outSc=0;float outLo=0.f,outHi=0.f;
            if(point){
                const bool inheritActive=activeScopedCam&&!tlKeyModeContinuous_;
                const bool hasExisting=cameraIndex>=0&&cameraIndex<int(edit.cameraKeys.size());
                if(inheritActive){
                    outSc=activeCamPair.left->scope;outLo=activeCamPair.left->lo;outHi=activeCamPair.left->hi;
                }else if(!resolve_key_scope(k.time,true,outSc,outLo,outHi,
                    hasExisting?edit.cameraKeys[size_t(cameraIndex)].scope:-1,
                    hasExisting?edit.cameraKeys[size_t(cameraIndex)].lo:0.f,
                    hasExisting?edit.cameraKeys[size_t(cameraIndex)].hi:0.f))return false;
                k.scope=outSc;k.lo=outLo;k.hi=outHi;
                const int sameIdx=key_index_range(edit.cameraKeys,k.time,outSc,outLo,outHi);
                if(sameIdx>=0)k.time=edit.cameraKeys[size_t(sameIdx)].time;
                hist.push_before(edit,token);
                if(outSc==0)if(const auto* sp=edit.find_camera_span_at(k.time))edit.remove_camera_span(sp->id);
                if(!edit.set_camera_key(k))return false;
            }else if(const auto* sp=edit.find_camera_span_at(k.time)){
                if(convert){tl_toast(zh?"此处已有镜头区间":"Camera clip already here");return false;}
                id=sp->id;
                hist.push_before(edit,token);
                for(size_t ci=edit.cameraKeys.size();ci>0;--ci)
                    if(edit.cameraKeys[ci-1].scope!=0&&edit.cameraKeys[ci-1].covers(k.time))edit.remove_camera_key_at(ci-1);
                if(!edit.update_camera_span(id,tl::camera_span_from_key(k,sp->hardCut)))return false;
            }else{
                const auto [lo,hi,fade]=interval(k.time,1.2f);
                tl::TimelineEdit next;
                next.cameraSpans=edit.cameraSpans;next.nextCameraSpanId=edit.nextCameraSpanId;
                id=next.insert_camera_span_range(lo,(std::min)(k.time,lo+fade),(std::max)(k.time,hi-fade),
                    hi,duration,tl::camera_span_from_key(k),true,k.time);
                if(!id){tl_toast(zh?"空隙太短，无法放入镜头区间":"Gap too short for a camera clip");return false;}
                hist.push_before(edit,token);
                edit.cameraSpans=std::move(next.cameraSpans);edit.nextCameraSpanId=next.nextCameraSpanId;
                if(convert&&convertIdx>=0&&convertIdx<int(edit.cameraKeys.size())&&edit.cameraKeys[size_t(convertIdx)].scope==0)
                    edit.remove_camera_key_at(size_t(convertIdx));
                else if(convert&&convertIdx<0)edit.remove_camera_key(k.time);
                for(size_t ci=edit.cameraKeys.size();ci>0;--ci)
                    if(edit.cameraKeys[ci-1].scope!=0&&edit.cameraKeys[ci-1].covers(k.time))edit.remove_camera_key_at(ci-1);
            }
            edit.cameraEnabled=true;tlCameraMode_=k.mode;
            select_camera(id,k.time,point?outSc:0,point?outLo:0.f,point?outHi:0.f);tl_publish_live();
            return true;
        };
        auto capture_camera=[&](uint64_t token,bool grab){
            auto sc=cam.to_stage_camera();
            tl::clamp_stage_camera_floor(sc,true);
            int tgtIdx=-1;
            if(usePoint){
                if(activeScopedCam&&!tlKeyModeContinuous_){
                    tgtIdx=key_index_range(edit.cameraKeys,t,activeCamPair.left->scope,activeCamPair.left->lo,activeCamPair.left->hi);
                }else if(tlScope_==0){
                    tgtIdx=key_index_range(edit.cameraKeys,t,0,0.f,0.f);
                }else if(tlScope_==2&&b>a&&t>=a&&t<=b){
                    tgtIdx=key_index_range(edit.cameraKeys,t,2,a,b);
                }else if(tlScope_==1){
                    const auto& sourceClip=cast->primaryClip?cast->primaryClip:cast->members[0].clip;
                    float slo=0.f,shi=0.f;
                    if(sourceClip&&sourceClip->shot_bounds(t,slo,shi))
                        tgtIdx=key_index_range(edit.cameraKeys,t,1,slo,shi);
                }
            }
            const bool sameScopeCam=usePoint&&tgtIdx>=0&&tgtIdx<int(edit.cameraKeys.size());
            const auto interp=sameScopeCam?edit.cameraKeys[size_t(tgtIdx)].interp:tl::Interp::Smooth;
            auto k=grab||tlCameraMode_==tl::CameraMode::Absolute?tl::make_absolute_camera_key(t,sc,1.f,interp):
                tl::make_offset_camera_key(t,tlBaseCamera_,sc,1.f,interp);
            if(sameScopeCam)k.ease=edit.cameraKeys[size_t(tgtIdx)].ease;
            if(!write_camera_at(k,usePoint,token))return;
            if(tlSyncStageCam_)cam=pv::Observer::from_stage_camera(sc);
            if(grab)tl_toast(usePoint?(zh?"已抓取新机位关键帧":"Camera key captured"):
                (zh?"已抓取新机位（仅在当前镜头区间生效，前后自动回原曲）":"New angle captured in a local clip"));
        };
        auto reshape_camera=[&](uint32_t id,float lo,float hi,float fadeIn,float fadeOut,uint64_t token=0){
            lo=(std::max)(0.f,lo);hi=(std::min)(duration,hi);
            if(hi-lo<.001f){tl_toast(zh?"终点须晚于起点":"End must follow start");return;}
            const float factor=(std::min)(1.f,.9f*(hi-lo)/(std::max)(.001f,fadeIn+fadeOut));
            uint32_t conflict=0;
            tl::TimelineEdit next;
            next.cameraSpans=edit.cameraSpans;
            if(!next.reshape_camera_span(id,lo,lo+fadeIn*factor,hi-fadeOut*factor,hi,duration,&conflict)){
                tl_toast((zh?"与镜头区间冲突 #":"Camera clip conflict #")+std::to_string(conflict));return;
            }
            hist.push_before(edit,token);edit.cameraSpans=std::move(next.cameraSpans);tl_publish_live();
        };
        auto toggle_cut=[&](tl::CameraSpan sp){
            hist.push_before(edit);
            sp.hardCut=!sp.hardCut;
            if(sp.hardCut)edit.reshape_camera_span(sp.id,sp.tIn,sp.tIn,sp.tOut,sp.tOut,duration);
            else if(sp.tIn==sp.tStart&&sp.tOut==sp.tEnd){
                const float fade=(std::min)(tlDefaultFade_,(sp.tOut-sp.tIn)*.45f);
                edit.reshape_camera_span(sp.id,sp.tIn,sp.tIn+fade,sp.tOut-fade,sp.tOut,duration);
            }
            edit.update_camera_span(sp.id,sp);tl_publish_live();
        };
        auto camera_fade=[&](tl::CameraSpan sp){
            if(sp.hardCut){ui::muted(zh?"全区间生效":"Full range");return;}
            float fi=sp.tStart-sp.tIn,fo=sp.tOut-sp.tEnd;
            for(int side=0;side<2;++side){
                if(side)ImGui::SameLine(0,3);
                float& value=side?fo:fi;
                char label[48];std::snprintf(label,sizeof label,"%s %.2f",side?(zh?"出":"Out"):(zh?"入":"In"),value);
                if(ui::choice(label,false,{64,24})){
                    const float limit=(std::max)(0.f,.9f*(sp.tOut-sp.tIn)-(side?fi:fo));
                    value=value>=limit-.001f?0.f:(std::min)(limit,tl_next_fade(value));
                    reshape_camera(sp.id,sp.tIn,sp.tOut,fi,fo);
                }
            }
        };
        const float left=ImGui::GetCursorPosX();
        auto button=[](const char* label,bool on,float bw,float gap=4.f){
            ImGui::SameLine(0,gap);
            return wuwa_live_ui::choice(label,on,{bw,27});
        };
        auto toggle=[&](const char* label,bool& flag,float bw,const char* hint,float gap=4.f){
            if(button(label,flag,bw,gap))flag=!flag;
            tl_hint(hint);
        };
        if(ui::choice(paused?(zh?"播放":"Play"):(zh?"暂停":"Pause"),true,{60,27}))
            studio_transport(cast,!paused,paused&&t>=duration?(loop?a:0.f):-1.f);
        tl_hint(zh?"播放或暂停舞蹈":"Play or pause the dance");
        if(button(zh?"上一帧":"Prev",false,55))studio_transport(cast,true,(std::max)(0.f,t-1.f/60));
        if(button(zh?"下一帧":"Next",false,55))studio_transport(cast,true,t+1.f/60);
        for(float speed:{.25f,.5f,1.f}){
            if(button(speed==1?"1x":speed==.5f?"0.5x":"0.25x",player.tempo.load()==speed,48,speed==.25f?14.f:3.f))
                studio_transport(cast,paused,-1,speed);
            tl_hint(zh?"调整预览速度":"Change playback speed");
        }
        char now[24],total[24];
        tl_time(now,t);tl_time(total,duration);
        ImGui::SameLine(0,14);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s / %s",now,total);
        ImGui::SameLine(left+(width<1000?496.f:536.f));
        if(ui::choice(zh?"设A":"Set A",false,{50,27})&&t<duration){
            player.loop_from=t;
            if(b<=t)player.loop_to=-1;
        }
        tl_hint(zh?"从这里开始循环":"Start loop here");
        if(button(zh?"设B":"Set B",false,50)&&t>a)player.loop_to=t;
        tl_hint(zh?"在这里结束循环":"End loop here");
        if(button(zh?"循环":"Loop",loop,50))player.loop=!loop;
        tl_hint(zh?"重复播放 A 到 B":"Repeat between A and B");
        if(button(zh?"全曲":"Full",false,48)){player.loop_from=0;player.loop_to=-1;}
        tl_hint(zh?"恢复完整播放范围":"Reset the loop range");
        ImGui::SameLine(left+width-168);
        const bool dirty=editProjIdx>=0&&is_project_dirty(editProjIdx);
        ImGui::BeginDisabled(readOnly||editProjIdx<0);
        if(ui::choice(dirty?(zh?"保存*":"Save*"):(zh?"保存":"Save"),dirty,{62,27}))do_save();
        ImGui::EndDisabled();
        tl_hint(zh?"保存项目和姿势轨道 · Ctrl+S":"Save project and tracks · Ctrl+S");
        if(button(zh?"退出工作台":"Exit studio",false,100,6)){
            ImGui::PopStyleVar();
            pv::first_frame=true;
            return false;
        }
        ImGui::Separator();
        for(int mode=0;mode<2;++mode){
            if(mode)ImGui::SameLine(0,2);
            if(ui::choice(mode?(zh?"精调":"Fine"):(zh?"摆人偶":"Pose"),tlFine_==bool(mode),{view.layout==940?56.f:72.f,27})){
                tlFine_=mode!=0;
                if(!tlFine_&&!tlPoseTab_&&!tl_core(tlJoint_))tlJoint_=5;
            }
            if(tlFine_==bool(mode)){
                auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine({lo.x+5,hi.y-1},{hi.x-5,hi.y-1},ui::accent_col(),2);
            }
            tl_hint(mode?(zh?"显示全部关节，逐轴调整角度":"All joints and precise rotation"):
                         (zh?"拖动身体和手脚摆姿势":"Drag the body, wrists and ankles to pose"));
        }
        toggle(zh?"关节":"Joints",tlDots_,56,zh?"显示可穿透衣服选取的关节点":"Pick joints through clothing",14);
        toggle(zh?"联动IK":"Link IK",tlIkMode_,64,zh?"拉手腕或脚踝，整条手臂或腿跟随":"Move the whole limb from its wrist or ankle");
        if(tlFine_)toggle(zh?"转环":"Rings",tlRings_,55,zh?"拖彩色圆环绕单轴旋转":"Drag a colored ring to rotate one axis");
        if(!tlSyncStageCam_)toggle(zh?"透视":view.layout==940?"Persp":"Perspective",cam.perspective,zh||view.layout==940?48.f:88.f,zh?"切换透视和正交视图":"Switch perspective and orthographic views");
        toggle(zh?"舞伴降暗":"Dim others",view.dim,view.layout==940?68.f:84.f,zh?"让当前演员更醒目":"Darken the other actors");
        if(!tlSyncStageCam_){
            if(button(zh?"回正":"Reset",false,56)){cam={};view.fitOnLoad=true;tlFocusPending_=-1;}
            tl_hint(zh?"恢复正面全景":"Fit the whole cast");
        }
        ImGui::BeginDisabled(!hist.can_undo()||readOnly);
        if(button(zh?"撤销":"Undo",false,53,14))do_undo();
        ImGui::EndDisabled();
        tl_hint("Ctrl+Z");
        ImGui::BeginDisabled(!hist.can_redo()||readOnly);
        if(button(zh?"重做":"Redo",false,53))do_redo();
        ImGui::EndDisabled();
        tl_hint("Ctrl+Y");
        if(button(zh?"自由观察":"Free view",!tlSyncStageCam_,74))sync_camera(false);
        if(button(zh?"同步舞台镜":"Stage view",tlSyncStageCam_,86))sync_camera(true);
        tl_hint(zh?"右键旋转、中键平移、滚轮推拉，按当前模式写入镜头区间或关键帧":"Orbit, pan or zoom to key the stage camera");

        ImGui::SameLine(left+width-160);
        if(ui::choice(zh?"小":"S",view.layout==940,{38,27}))view.layout=940;
        tl_hint(zh?"小窗口":"Small window");
        if(button(zh?"中":"M",view.layout==1180,38))view.layout=1180;
        tl_hint(zh?"中窗口":"Medium window");
        if(button(zh?"全屏":"Full size",view.layout==1440,76))view.layout=1440;
        tl_hint(zh?"展开工作台":"Expand the workbench");

        const char* categories[]{"身体","左手","右手","站位","接触锁","表情","镜头","Body","L hand","R hand","Root","Contact","Face","Camera"};
        const char* hints[]{"直接在 3D 模型上点选或拖动身体关节","自动聚焦 3D 左手掌，显示左手骨架与指尖金环",
            "自动聚焦 3D 右手掌，显示右手骨架与指尖金环","移动或旋转整名演员的舞台位置",
            "持续接触锁定：牵手、搭肩、扶腰、摸头与定脚","180 通道表情、视线、叠加/覆盖与表情时间轴","局部镜头区间、连续运镜与同步取景",
            "Pick or drag body joints directly in 3D","Frame 3D left hand and show finger rig",
            "Frame 3D right hand and show finger rig","Move or turn the actor on stage",
            "Contact locks: hold hands, shoulder/waist/head, and foot plant","180-channel face expressions, gaze, Additive/Override timeline","Stage camera and framing"};
        const float categoryWidth=(width-24.f)/7.f;
        for(int tab=0;tab<7;++tab){
            if(tab)ImGui::SameLine(0,4);
            if(ui::choice(categories[tab+(zh?0:7)],tlPoseTab_==tab,{categoryWidth,28})){
                const bool wasClose=tlPoseTab_==1||tlPoseTab_==2||tlPoseTab_==5;
                if(tab!=tlPoseTab_||wasClose){
                    tlPoseTab_=tab;
                    if(tab!=4)tlPickingContact_=false;
                    tlGrab_=false;tlVpDragging_=false;tlAxis_=-1;
                    if(tab==6)tlFirstRow_=0;
                    if(tab!=6&&tlExtraGroup_==300)tl_clear_selection();
                    if(tab==5){
                        tl_clear_selection();
                        tlFaceFocusPending_=true;tlFocusPending_=-1;
                    }else{
                        if(tab!=4){
                            tl_clear_selection();
                            tlJoint_=tab==1?25:tab==2?40:5;
                        }else{
                            tlJoint_=tl::contact_limb_joint(tlContactLimb_);
                        }
                        if(tab==1||tab==2||tab==4)tlDots_=true;
                        tlFaceFocusPending_=false;
                        tlFocusPending_=tab==1?9:tab==2?13:wasClose&&tab!=6?0:-1;
                        if(!tlSyncStageCam_&&wasClose&&(tab==0||tab==3||tab==4)){cam.yaw=0;cam.pitch=.18f;}
                    }
                }
            }
            if(tlPoseTab_==tab){
                const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
                const ImU32 uCol=tab==6?IM_COL32(112,205,255,255):tab==5?IM_COL32(242,138,152,255):tab==4?IM_COL32(206,126,232,255):ui::accent_col();
                ImGui::GetWindowDrawList()->AddLine({lo.x+5,hi.y-1},{hi.x-5,hi.y-1},uCol,2);
            }
            tl_hint(hints[tab+(zh?0:7)]);
        }

        const float bottomH=view.layout<=940?182.f:206.f;
        const float rightW=tlPoseTab_>=5?(view.layout<=940?304.f:342.f):(view.layout<=940?256.f:276.f);
        const float h=(std::max)(170.f,ImGui::GetContentRegionAvail().y-bottomH);
        const float w=(std::max)(100.f,width-rightW-9.f);
        const auto pos=ImGui::GetCursorScreenPos();
        wuwa_live_dance::LiveStageCamera live{};
        const bool liveValid=player.read_live_stage_camera(live)&&live.valid&&live.generation==player.generation.load();
        tl::StageCameraPose livePose{};
        if(liveValid){
            livePose={{live.eye[0],live.eye[1],live.eye[2]},{live.dir[0],live.dir[1],live.dir[2]},
                live.pitch,live.yaw,live.roll,live.hfov,live.focusDist};
            // Source 4 is already composited. Feeding it back would accumulate offsets.
            if(live.hasBase)tlBaseCamera_=live.base;
            else if(live.source<4)tlBaseCamera_=livePose;
        }
        tl::CameraEvalResult cameraResult{};
        const bool onTrack=tl::eval_timeline_camera(&edit,t,tlBaseCamera_,cameraResult);
        const bool pov=liveValid&&live.source==5;
        // Older snapshots may only have a composite.
        // When available, use that composite for offsets and partial blends.
        const bool composited=liveValid&&live.source==4&&!live.hasBase&&!cameraResult.fullAbsolute;
        const auto stagePose=onTrack&&!pov&&!composited?cameraResult.pose:livePose;
        if(tlSyncStageCam_){
            view.fitOnLoad=false;
            cam=pv::Observer::from_stage_camera(stagePose);
        }
        const float frameW=tlSyncStageCam_?(std::min)(w,h*16.f/9.f):w;
        const float frameH=tlSyncStageCam_?frameW*9.f/16.f:h;
        const ImVec2 framePos{pos.x+(w-frameW)*.5f,pos.y+(h-frameH)*.5f};
        const ImVec2 frameEnd{framePos.x+frameW,framePos.y+frameH};
        const auto beforeNav=cam;
        ImGui::InvisibleButton("##observer",{w,h},ImGuiButtonFlags_MouseButtonLeft|
            ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        if(ImGui::IsItemActive()||(ImGui::IsItemHovered()&&io.MouseWheel))view.fitOnLoad=false;
        if(ImGui::IsItemHovered()&&io.MouseWheel)
            cam.distance=std::clamp(cam.distance*std::pow(tlSyncStageCam_?(io.KeyCtrl?.992f:.965f):.86f,io.MouseWheel),8.f,8000.f);
        if(ImGui::IsItemActive()){
            const float panRate=(tlSyncStageCam_&&io.KeyCtrl?.25f:1.f)*2*cam.distance/(frameW*cam.effective_focal());
            if(ImGui::IsMouseDragging(1,1.f)){
                if(io.KeyShift)
                    cam.focus=cam.focus+(cam.rolled_up()*io.MouseDelta.y-cam.rolled_right()*io.MouseDelta.x)*panRate;
                else{
                    const float rate=tlSyncStageCam_?(io.KeyCtrl?.25f:1.f)*2.f/(frameW*cam.effective_focal()):.009f;
                    cam.yaw+=io.MouseDelta.x*rate;
                    cam.pitch=std::clamp(cam.pitch+io.MouseDelta.y*rate,-1.55f,1.55f);
                }
            }
            if(ImGui::IsMouseDragging(2,1.f))
                cam.focus=cam.focus+(cam.rolled_up()*io.MouseDelta.y-cam.rolled_right()*io.MouseDelta.x)*panRate;
        }
        if(!ImGui::IsMouseDown(1)&&!ImGui::IsMouseDown(2))tlCamToken_=0;
        if(tlSyncStageCam_&&readOnly)cam=beforeNav;
        if(tlSyncStageCam_&&cam!=beforeNav&&!readOnly){
            if(!tlCamToken_)tlCamToken_=++tlDragSeq_;
            if(!paused)studio_transport(cast,true,t);
            capture_camera(tlCamToken_,false);
        }
        // Resolve normal stage inputs first so audition only affects the preview.
        if(view.portraitView.audition&&tlPoseTab_==5&&!tlTongue_&&ImGui::IsMouseDown(0)){
            int rw{},rh{};
            pv::cap_stage_size(int(frameW),int(frameH),io.DisplayFramebufferScale.y,rw,rh);
            view.evaluate_actors(rw,rh,t);
            const auto& member=cast->members[size_t(sel)];
            tl::eval_actor_face_180(member.clip.get(),member.clipSide,sel,
                member.clip?(std::min)(t,member.clip->duration()):t,nullptr,player.assistGaze.load(),selActorView.expression);
            ++view.poseRev[size_t(sel)];
        }
        const bool hasImage=view.present(int(frameW),int(frameH),io.DisplayFramebufferScale.y,t);
        if(view.portraitView.audition)view.lastFaceTime=-1.f;
        view.portraitView.audition=false;
        auto* draw=ImGui::GetWindowDrawList();
        const ImVec2 end{pos.x+w,pos.y+h};
        if(!hasImage)draw->AddRectFilled(pos,end,IM_COL32(17,23,31,255));
        auto project_stage=[&](pose::V3 p,ImVec2& outPt)->bool{
            if(view.shown.width<=0)return false;
            const auto& matrix=view.shown.matrix;
            auto coord=[&](int i){
                const auto& row=matrix[i];
                return p.x*row[0]+p.y*row[1]+p.z*row[2]+row[3];
            };
            const float depth=coord(2),divisor=coord(3);
            if(depth<0||depth>divisor||divisor<=0)return false;
            outPt={framePos.x+frameW*.5f*(1.f+coord(0)/divisor),framePos.y+frameH*.5f*(1.f-coord(1)/divisor)};
            return true;
        };
        TlHit hit;
        const bool navArea=io.MousePos.y<pos.y+80&&io.MousePos.x>pos.x+w-80;
        const bool viewsArea=io.MousePos.y<pos.y+36&&io.MousePos.x<pos.x+189;
        const bool ready=view.visible[sel]&&view.shown.drawn[sel]&&selActorView.bones;
        if(view.error)draw->AddText({pos.x+12,pos.y+48},IM_COL32(255,143,134,255),"D3D11 unavailable");
        else if(hasImage){
            if(tlSyncStageCam_)draw->AddRectFilled(pos,end,IM_COL32(6,10,16,255));
            draw->AddImage(view.image.texture,framePos,frameEnd);
            draw->PushClipRect(framePos,frameEnd,true);
            if(ready){
                if(tlPoseTab_<5)hit=tl_skeleton(draw,project_stage,edited,ImGui::IsItemHovered()&&!navArea&&!viewsArea,w,zh);
                // Stage 1C: draw active/selected Contact Lock anchors, lines, and residual / unreachable HUD.
                for(const auto& d:view.contactDiags){
                    const auto* c=edit.find_contact(d.id);
                    if(!c)continue;
                    const bool isSelC=(d.id==tlSelContactId_);
                    if(!isSelC&&(!c->enabled||d.weight<=1e-4f))continue;
                    if(d.status==tl::ContactStatus::MissingActor||d.status==tl::ContactStatus::MissingBone||
                       d.status==tl::ContactStatus::NativeTargetUnsupported)continue;
                    ImVec2 pSrc{},pTgt{};
                    const bool okS=project_stage(d.sourceStagePos,pSrc);
                    const bool okT=project_stage(d.targetStagePos,pTgt);
                    const ImU32 cCol=d.unreachable?IM_COL32(255,118,98,245):
                                     !c->enabled?IM_COL32(150,164,178,160):
                                     isSelC?IM_COL32(236,158,255,255):IM_COL32(206,126,232,225);
                    if(okS&&okT)draw->AddLine(pSrc,pTgt,cCol,isSelC||d.unreachable?2.6f:1.8f);
                    if(okS)draw->AddCircleFilled(pSrc,5.f,IM_COL32(101,205,220,255),16);
                    if(okT){
                        draw->AddQuadFilled({pTgt.x,pTgt.y-6.f},{pTgt.x+6.f,pTgt.y},{pTgt.x,pTgt.y+6.f},{pTgt.x-6.f,pTgt.y},cCol);
                        draw->AddQuad({pTgt.x,pTgt.y-6.f},{pTgt.x+6.f,pTgt.y},{pTgt.x,pTgt.y+6.f},{pTgt.x-6.f,pTgt.y},IM_COL32_WHITE,1.2f);
                    }
                    if((d.unreachable||isSelC)&&(okS||okT)){
                        const ImVec2 mid=okS&&okT?ImVec2{(pSrc.x+pTgt.x)*.5f+6.f,(pSrc.y+pTgt.y)*.5f-18.f}:(okT?pTgt:pSrc);
                        char cBuf[96]{};
                        if(d.unreachable){
                            const bool isHand=tl::is_hand_limb(c->sourceLimb);
                            std::snprintf(cBuf,sizeof cBuf,
                                zh?"%s · 残差 %.1f cm":"%s · %.1f cm",
                                isHand?(zh?"超出臂展":"Out of arm reach"):(zh?"超出腿长":"Out of leg reach"),
                                d.residualCm);
                        }else{
                            std::snprintf(cBuf,sizeof cBuf,zh?"接触误差 %.1f cm":"Residual %.1f cm",d.residualCm);
                        }
                        const auto tsz=ImGui::CalcTextSize(cBuf);
                        draw->AddRectFilled({mid.x-4.f,mid.y-2.f},{mid.x+tsz.x+4.f,mid.y+tsz.y+2.f},IM_COL32(12,18,26,225),4.f);
                        draw->AddText(mid,cCol,cBuf);
                    }
                }
                if(tlPickingContact_){
                    const char* pickMsg=zh?"点选另一名演员的掌/肩/腰/头建立接触锁定 · Esc 取消":"Click partner palm/shoulder/waist/head to lock · Esc to cancel";
                    const auto tsz=ImGui::CalcTextSize(pickMsg);
                    const float bx=pos.x+(w-tsz.x)*.5f;
                    draw->AddRectFilled({bx-10.f,pos.y+42.f},{bx+tsz.x+10.f,pos.y+66.f},IM_COL32(34,65,83,238),6.f);
                    draw->AddRect({bx-10.f,pos.y+42.f},{bx+tsz.x+10.f,pos.y+66.f},ui::accent_col(),6.f);
                    draw->AddText({bx,pos.y+46.f},IM_COL32_WHITE,pickMsg);
                }
                // 35 cm partner proximity HUD while dragging wrists/ankles!
                if(tlVpDragging_&&pv::Viewport::endpoint(tlJoint_)){
                    const auto prox=view.closest_partner_joint(sel,tlJoint_);
                    if(prox.valid&&prox.distanceCm<35.f){
                        ImVec2 pSelf{},pOther{};
                        if(project_stage(prox.selfPos,pSelf)&&project_stage(prox.partnerPos,pOther)){
                            const ImU32 col=prox.distanceCm<8.f?IM_COL32(255,130,118,255):IM_COL32(102,232,218,255);
                            draw->AddLine(pSelf,pOther,col,2.f);
                            draw->AddCircleFilled(pOther,4.f,col,12);
                            char distBuf[96]{};
                            std::snprintf(distBuf,sizeof(distBuf),
                                zh?"距 演员%d %s: %.1f cm":"To #%d %s: %.1f cm",
                                cast->members[size_t(prox.partnerSlot)].displayNumber,
                                joint_label(prox.partnerJoint,zh).c_str(),prox.distanceCm);
                            const ImVec2 mid{(pSelf.x+pOther.x)*.5f+6.f,(pSelf.y+pOther.y)*.5f-18.f};
                            const auto tsz=ImGui::CalcTextSize(distBuf);
                            draw->AddRectFilled({mid.x-4.f,mid.y-2.f},{mid.x+tsz.x+4.f,mid.y+tsz.y+2.f},IM_COL32(12,18,26,225),4.f);
                            draw->AddText(mid,col,distBuf);
                        }
                    }
                }
            }
            draw->PopClipRect();
        }else{
            draw->AddText({pos.x+14,pos.y+34},IM_COL32(176,196,214,255),zh?"正在后台渲染 3D 视口…":"Rendering 3D viewport...");
        }
        if(tlSyncStageCam_){
            draw->AddRect(framePos,frameEnd,IM_COL32(136,216,255,220));
            for(int div=1;div<=2;++div){
                const float xx=framePos.x+frameW*div/3,yy=framePos.y+frameH*div/3;
                for(float x=framePos.x;x+5<frameEnd.x;x+=11)
                    draw->AddLine({x,yy},{x+5,yy},IM_COL32(255,255,255,105));
                for(float y=framePos.y;y+5<frameEnd.y;y+=11)
                    draw->AddLine({xx,y},{xx,y+5},IM_COL32(255,255,255,105));
            }
            const char* sources[]{"默认机位","自由镜头","原曲镜头","智能导播","时间轴镜头","第一人称",
                "Default","Free","Song","Director","Timeline","POV"};
            const int src=onTrack&&!pov?4:liveValid&&live.source<=5?int(live.source):0;
            const auto label=std::string(zh?"同步舞台镜 · ":"Stage · ")+sources[src+(zh?0:6)];
            const float sx=frameEnd.x-ImGui::CalcTextSize(label.c_str()).x-12;
            draw->AddRectFilled({sx-5,framePos.y+4},{frameEnd.x-4,framePos.y+26},IM_COL32(12,22,32,210),4);
            draw->AddText({sx,framePos.y+7},IM_COL32(162,224,255,255),label.c_str());
        }
        const auto submittedCamera=cam;
        const bool submittedVisible=view.visible[sel];
        auto focus=[&](int j){
            if(tlSyncStageCam_){tlFocusPending_=-1;return;}
            if(!ready){tlFocusPending_=j;return;}
            const auto& sw=view.shown.world[sel];
            auto point=[&](int joint){return sw[selActorView.indices[joint]].position;};
            const float aspect=w/h;
            cam.focus=point(j);
            cam.distance=(j>=22?17.f:68.f)*aspect;
            if(j==9||j==13){
                const int first=j==9?22:37;
                const auto wrist=point(j),middle=point(first+6)-wrist;
                auto normal=pose::cross(point(first+3)-wrist,point(first+12)-wrist)*(j==9?1.f:-1.f);
                if(pose::length(normal)<.001f){
                    const auto along=pose::unit(middle);
                    normal=cam.front()-along*pose::dot(cam.front(),along);
                    if(pose::length(normal)<.001f)
                        normal=pose::cross(along,pose::axes[std::abs(along.z)<.9f?2:1]);
                }
                cam.yaw=std::atan2(normal.y,normal.x);
                cam.pitch=std::atan2(normal.z,std::hypot(normal.x,normal.y));
                cam.focus=(wrist+point(first+8))*.5f;
                cam.distance=34.f*(std::max)(1.f,aspect);
            }else if(j==0)cam.distance=220.f*aspect;
            view.fitOnLoad=false;
            tlFocusPending_=-1;
        };
        auto focus_face=[&](){
            if(tlSyncStageCam_){tlFaceFocusPending_=false;return;}
            if(!ready){tlFaceFocusPending_=true;return;}
            const auto& sw=view.shown.world[size_t(sel)];
            const int hb=selActorView.indices[5],ls=selActorView.indices[7],rs=selActorView.indices[11];
            if(hb<0||hb>=selActorView.bone_count){tlFaceFocusPending_=false;return;}
            const auto& curHead=sw[size_t(hb)];
            const auto& bindHead=selActorView.bind[size_t(hb)];
            pose::V3 bindFwd{1.f,0.f,0.f};
            if(ls>=0&&rs>=0&&ls<selActorView.bone_count&&rs<selActorView.bone_count){
                const auto br=selActorView.bind[size_t(rs)].position-selActorView.bind[size_t(ls)].position;
                const auto f=pose::cross(br,pose::axes[2]);
                if(pose::length(f)>1e-3f)bindFwd=pose::unit(f);
            }
            const auto headTurn=pose::unit(curHead.rotation*pose::inverse(bindHead.rotation));
            auto fwd=pose::rotate(headTurn,bindFwd);
            fwd=pose::length(fwd)>1e-3f?pose::unit(fwd):pose::V3{1.f,0.f,0.f};
            cam.focus=curHead.position+pose::rotate(headTurn,pose::V3{0.f,0.f,6.f});
            cam.yaw=std::atan2(fwd.y,fwd.x);
            cam.pitch=std::clamp(std::atan2(fwd.z,std::hypot(fwd.x,fwd.y)),-.55f,.55f);
            cam.distance=36.f*(std::max)(1.f,w/h);
            view.fitOnLoad=false;
            tlFaceFocusPending_=false;
        };
        if(tlFaceFocusPending_&&ready)focus_face();
        else if(tlFocusPending_>=0&&ready)focus(tlFocusPending_);
        const int face=tlSyncStageCam_?-1:tl_compass(draw,pos,w,zh,ImGui::IsItemHovered(),cam);
        if(face>=0)ImGui::SetTooltip("%s",zh?"点击切换观察方向":"Snap view around focus");
        if(ImGui::IsItemClicked(0)){
            tlGrab_=tlTip_=false;
            tlAxis_=-1;
            if(tlPickingContact_&&!navArea&&!viewsArea&&face<0){
                const int prevSel=view.selected;
                view.bone=-1;
                view.pick_logical(io.MousePos.x-framePos.x,io.MousePos.y-framePos.y,frameW,frameH);
                const int pickedActor=view.selected;
                view.selected=prevSel;
                if(pickedActor!=sel&&pickedActor>=0&&pickedActor<cast->count&&view.shown.drawn[size_t(pickedActor)]&&view.actors[size_t(pickedActor)].bones){
                    // Pick nearest semantic anchor on clicked partner in screen space!
                    const auto& pvA=view.actors[size_t(pickedActor)];
                    const auto& psw=view.shown.world[size_t(pickedActor)];
                    constexpr tl::ContactAnchor cands[]{
                        tl::ContactAnchor::LeftPalm,tl::ContactAnchor::RightPalm,
                        tl::ContactAnchor::LeftShoulder,tl::ContactAnchor::RightShoulder,
                        tl::ContactAnchor::Waist,tl::ContactAnchor::Head};
                    tl::ContactAnchor bestA=tl::ContactAnchor::LeftPalm;
                    float bestD=1e9f;
                    for(const auto ca:cands){
                        const int j=tl::contact_anchor_joint(ca);
                        const int bIdx=pvA.indices[size_t(j)];
                        if(bIdx<0||bIdx>=pvA.bone_count)continue;
                        ImVec2 sp{};
                        if(!project_stage(psw[size_t(bIdx)].position,sp))continue;
                        const float d=std::hypot(io.MousePos.x-sp.x,io.MousePos.y-sp.y);
                        if(d<bestD){bestD=d;bestA=ca;}
                    }
                    tlContactTargetActor_=pickedActor;
                    create_contact_actor(tlContactLimb_,pickedActor,bestA);
                }else{
                    tl_toast(zh?"请点击另一名演员的身体部位":"Click another actor to set target");
                }
            }else if(face>=0){
                constexpr float yaws[]{0,180,90,-90,0,0};
                cam.yaw=yaws[face]*pose::radians;
                cam.pitch=(face==4?90.f:face==5?-90.f:0.f)*pose::radians;
            }else if(hit.axis>=0){
                tlAxis_=hit.axis;tlTangent_=hit.tangent;tlGrab_=true;
            }else if(hit.joint>=0){
                tlJoint_=hit.joint;tlTip_=hit.tip;tlGrab_=true;
                if(ImGui::IsMouseDoubleClicked(0))focus(tlJoint_);
            }else if(!navArea&&!viewsArea){
                view.bone=-1;
                view.pick_logical(io.MousePos.x-framePos.x,io.MousePos.y-framePos.y,frameW,frameH);
                if(view.selected==sel&&view.bone>=0&&ready){
                    if(tlPoseTab_==5&&!tlTongue_){
                        if(auto* portrait=view.active_portrait_viewport(sel)){
                            ImVec2 headPt{};
                            const int headBone=selActorView.indices[5];
                            if(headBone>=0&&headBone<selActorView.bone_count){
                                const auto headPos=view.shown.world[size_t(sel)][size_t(headBone)].position;
                                ImVec2 upPt{};
                                if(project_stage(headPos,headPt)&&project_stage(headPos+view.shown.camera.rolled_up(),upPt)){
                                    const float scale=headPt.y-upPt.y;
                                    const float dx=io.MousePos.x-headPt.x,dy=io.MousePos.y-headPt.y;
                                    if(std::abs(dx)<6.5f*scale&&dy>-6.f*scale&&dy<3.f*scale)
                                        portrait->faceTab=dy>-.65f*scale?2:1;
                                }
                            }
                        }
                    }
                    int j=selActorView.body_slot(view.bone);
                    if(tlPoseTab_==3)tlGrab_=true;
                    else if(j>=0&&j<52){
                        if((tlPoseTab_==0||tlPoseTab_==4)&&j>=22)j=j<37?9:13;
                        if(!tlFine_&&j<22&&!tl_core(j)){
                            if(j==1||j==2)j=3;
                            else if(j==17||j==21)--j;
                            else ++j;
                        }
                        const int jTab=j<22?0:j<37?1:2;
                        if(tlPoseTab_==jTab||(tlPoseTab_==4&&jTab==0)){tlJoint_=j;tlGrab_=true;}
                    }
                }
            }
            if(tlGrab_){
                if(tlSelKeyIdx_<0||tlSelCh_!=(selMirrored?tl::mirror_joint_index(tlJoint_):tlJoint_))tl_clear_selection();
                if(!paused&&!readOnly)studio_transport(cast,true,t);
            }
            tlVpDragging_=false;
        }
        if(!ImGui::IsMouseDown(0)){tlGrab_=tlTip_=false;tlAxis_=-1;}
        // Direct 3D LMB manipulation on the selected actor's active joint (FK / 2-Bone IK / Stage Root)
        const bool lmbDraggingVp=tlGrab_&&ready&&ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,2.5f)&&!readOnly&&
            view.shown.width>0&&view.shown.drawn[size_t(sel)]&&selActorView.bones;
        if(lmbDraggingVp&&(io.MouseDelta.x!=0||io.MouseDelta.y!=0)){
            if(!tlVpDragging_){
                tlVpDragging_=true;
                tlActiveDragToken_=++tlDragSeq_;
                const auto& sw=view.shown.world[size_t(sel)];
                const auto& ind=selActorView.indices;
                if(tlJoint_>=0&&tlJoint_<52){
                    tlIkGoal_=sw[size_t(ind[size_t(tlJoint_)])].position;
                    if(tlJoint_>=2&&pv::Viewport::endpoint(tlJoint_))
                        tlIkPole_=sw[size_t(ind[size_t(tlJoint_-1)])].position;
                }
            }
            const auto m=io.MouseDelta;
            const float fine=io.KeyShift?0.22f:1.f;
            if(tlAxis_>=0){
                const float degrees=(tlTangent_.x*m.x+tlTangent_.y*m.y)*(io.KeyShift||tlMicro_?.1f:1.f);
                const auto q=pose::euler(read_visual_joint_deg(tlJoint_))*pose::axis_angle(pose::axes[tlAxis_],degrees);
                write_visual_joint_deg(tlJoint_,pose::angles(pose::unit(q)),tlActiveDragToken_,true);
            }else if(tlTip_){
                const int first=tlPoseTab_==1?22:37;
                const float gain=io.KeyShift||tlMicro_?.06f:.36f;
                flex_digit(first,(tlJoint_-first)/3,m.y*gain,m.x*gain*(first==22?1.f:-1.f),false,tlActiveDragToken_);
                tl_publish_live();
            }else if(tlPoseTab_==3||tlJoint_==0){
                // Drag pelvis / stage root in stage space
                const float scaleCm=(2.f*cam.distance/(w*pv::Observer::focal))*fine;
                const pose::V3 delta=io.KeyAlt
                    ? cam.front()*(m.y*scaleCm)
                    : (cam.right()*m.x-cam.up()*m.y)*scaleCm;
                pose::V3 curPos{};float curYaw=0.f;
                read_visual_root(curPos,curYaw);
                curPos=curPos+delta;
                const float len=pose::length(curPos);
                if(len>tl::kMaxRootPosCm)curPos=curPos*(tl::kMaxRootPosCm/len);
                const pose::V3 cPos=selMirrored?tl::mirror_root_pos(curPos):curPos;
                write_channel_auto(sel,tl::kChRootX,{cPos.x,0,0},tlActiveDragToken_);
                write_channel_auto(sel,tl::kChRootY,{cPos.y,0,0},tlActiveDragToken_);
                write_channel_auto(sel,tl::kChRootZ,{cPos.z,0,0},tlActiveDragToken_);
                tl_publish_live();
            }else if(tlIkMode_&&pv::Viewport::endpoint(tlJoint_)){
                // Stage 1C rule: dragging a locked hand/foot edits its contact offset instead of fighting the lock!
                const tl::ContactLimb dragVisLimb=tlJoint_==9?tl::ContactLimb::LeftHand:
                    tlJoint_==13?tl::ContactLimb::RightHand:tlJoint_==16?tl::ContactLimb::LeftFoot:tl::ContactLimb::RightFoot;
                const tl::ContactLimb dragCanonLimb=selMirrored?tl::mirror_contact_limb(dragVisLimb):dragVisLimb;
                const auto* lockedC=edit.find_contact_at(sel,dragCanonLimb,t,true);
                const auto* lockedDiag=lockedC?find_contact_diag(lockedC->id):nullptr;
                const bool lockEditable=lockedC&&tl::eval_contact_weight(*lockedC,t)>0.05f&&
                    (!lockedDiag||lockedDiag->status!=tl::ContactStatus::NativeTargetUnsupported);
                const float scaleCm=(2.f*cam.distance/(w*pv::Observer::focal))*fine;
                const pose::V3 move=io.KeyAlt
                    ? cam.front()*(m.y*scaleCm)
                    : (cam.right()*m.x-cam.up()*m.y)*scaleCm;
                if(lockEditable){
                    begin_edit(tlActiveDragToken_);
                    auto* mc=edit.find_contact(lockedC->id);
                    if(mc){
                        pose::V3 deltaOff{};
                        bool validDelta=false;
                        if(mc->targetType==tl::ContactTargetType::StagePoint){
                            deltaOff=move;validDelta=true;
                        }else if(mc->targetActor>=0&&mc->targetActor<cast->count&&view.shown.drawn[size_t(mc->targetActor)]&&view.actors[size_t(mc->targetActor)].bones){
                            const int ts=mc->targetActor;
                            const bool tMir=player.mirror[size_t(ts)].load();
                            const auto effA=tMir?tl::mirror_contact_anchor(mc->targetAnchor):mc->targetAnchor;
                            const int aj=tl::contact_anchor_joint(effA);
                            const auto& tv=view.actors[size_t(ts)];
                            int ab=tv.indices[size_t(aj)];
                            if(ab<0&&effA==tl::ContactAnchor::Waist)ab=tv.indices[0];
                            if(ab>=0&&ab<tv.bone_count){
                                const pose::V3 visDelta=pose::rotate(pose::inverse(view.shown.world[size_t(ts)][size_t(ab)].rotation),move);
                                deltaOff=tMir
                                    ? tl::mirror_local_offset(visDelta,aj,tv.bind.data(),tv.bone_count,tv.indices.data())
                                    : visDelta;
                                validDelta=true;
                            }
                        }
                        int existingCk=-1;
                        for(int ki=0;ki<int(mc->keys.size());++ki)
                            if(std::abs(mc->keys[size_t(ki)].time-t)<=tl::kKeyMergeEps){existingCk=ki;break;}
                        if(validDelta&&(tlKeyModeContinuous_||!mc->keys.empty())){
                            float effStr=mc->strength;pose::V3 effSrc=mc->sourceLocalOffset,effTgt=mc->targetOffset;
                            tl::eval_contact_params(*mc,t,effStr,effSrc,effTgt);
                            tl::ContactKey ck{};
                            ck.time=existingCk>=0?mc->keys[size_t(existingCk)].time:t;
                            ck.interp=existingCk>=0?mc->keys[size_t(existingCk)].interp:tl::Interp::Smooth;
                            ck.strength=effStr;ck.sourceLocalOffset=effSrc;ck.targetOffset=effTgt+deltaOff;
                            if(existingCk>=0)ck.ease=mc->keys[size_t(existingCk)].ease;
                            edit.set_contact_key(mc->id,ck,true);
                            int selKi=-1;
                            if(const auto* upd=edit.find_contact(mc->id))
                                for(int ki=0;ki<int(upd->keys.size());++ki)
                                    if(std::abs(upd->keys[size_t(ki)].time-ck.time)<=tl::kKeyMergeEps){selKi=ki;break;}
                            tl_select_contact(mc->id,mc->sourceLimb,selKi);
                        }else if(validDelta){
                            mc->targetOffset=mc->targetOffset+deltaOff;
                            tl::sanitize_contact(*mc);
                            tl_select_contact(mc->id,mc->sourceLimb);
                        }
                        tl_publish_live();
                    }
                }else{
                // 2-Bone IK drag for wrists (9,13) and ankles (16,20) reusing Viewport::reach math in stage space
                const auto& sw=view.shown.world[size_t(sel)];
                const auto& ind=selActorView.indices;
                const auto& aB=sw[size_t(ind[size_t(tlJoint_-2)])];
                const auto& bB=sw[size_t(ind[size_t(tlJoint_-1)])];
                const auto& cB=sw[size_t(ind[size_t(tlJoint_)])];
                const pose::V3 upper=bB.position-aB.position,lower=cB.position-bB.position;
                const float l=pose::length(upper),r=pose::length(lower);
                tlIkGoal_=tlIkGoal_+move;
                const pose::V3 target=tlIkGoal_-aB.position;
                if(l>.01f&&r>.01f&&pose::length(target)>.01f){
                    const pose::V3 dir=pose::unit(target);
                    const float minR=std::sqrt(l*l+r*r+2.f*l*r*std::cos((tlJoint_<14?155.f:150.f)*pose::radians));
                    const float d=std::clamp(pose::length(target),minR,l+r-.001f);
                    tlIkGoal_=aB.position+dir*d;
                    const float along=(l*l-r*r+d*d)/(2.f*d);
                    auto bend=tlIkPole_-aB.position;
                    bend=bend-dir*pose::dot(bend,dir);
                    if(pose::length(bend)<.001f)bend=pose::cross(dir,std::abs(dir.z)<.9f?pose::axes[2]:pose::axes[0]);
                    const auto elbow=dir*along+pose::unit(bend)*std::sqrt((std::max)(0.f,l*l-along*along));
                    const auto qSh=wuwa_live_soft::shortest_arc(pose::unit(upper),pose::unit(elbow));
                    const auto qFo=wuwa_live_soft::shortest_arc(pose::unit(pose::rotate(qSh,lower)),pose::unit(dir*d-elbow));
                    const auto curU=pose::euler(read_visual_joint_deg(tlJoint_-2));
                    const auto curF=pose::euler(read_visual_joint_deg(tlJoint_-1));
                    const auto nextU=pose::unit(curU*pose::inverse(aB.rotation)*qSh*aB.rotation);
                    const auto nextF=pose::unit(curF*pose::inverse(qSh*bB.rotation)*qFo*(qSh*bB.rotation));
                    write_visual_joint_deg(tlJoint_-2,pose::angles(nextU),tlActiveDragToken_,true,false);
                    write_visual_joint_deg(tlJoint_-1,pose::angles(nextF),tlActiveDragToken_,true);
                }
                }
            }else if(tlJoint_>=0&&tlJoint_<52){
                // Direct FK rotation in screen/stage coordinates
                const float spd=(io.KeyShift?0.10f:0.42f);
                const auto& jb=view.shown.world[size_t(sel)][size_t(selActorView.indices[size_t(tlJoint_)])];
                const auto swing=io.KeyAlt
                    ? pose::axis_angle(cam.front(),m.x*spd)
                    : pose::axis_angle(cam.up(),-m.x*spd)*pose::axis_angle(cam.right(),-m.y*spd);
                auto q=pose::unit(pose::euler(read_visual_joint_deg(tlJoint_))*pose::inverse(jb.rotation)*swing*jb.rotation);
                const float limit=(tlJoint_==5?80.f:tlJoint_<=4?60.f:165.f);
                const float ang=2.f*std::acos((std::min)(1.f,std::abs(q.w)))/pose::radians;
                if(ang>limit)q=pose::slerp({0,0,0,1},q,limit/ang);
                write_visual_joint_deg(tlJoint_,pose::angles(q),tlActiveDragToken_,true);
            }
        }else if(tlVpDragging_&&!ImGui::IsMouseDown(0)){
            tlVpDragging_=false;
            hist.end_drag();
        }

        const bool notice=GetTickCount64()<tlNoticeUntil_&&!tlNotice_.empty();
        const char* guide=zh?"左拖关节摆姿势 · 右拖旋转 · 中拖平移 · 滚轮缩放 · 双击关节聚焦":"Drag joints to pose · RMB orbit · MMB pan · Wheel zoom · Double-click joint to focus";
        draw->AddText({pos.x+10,end.y-23},notice?IM_COL32(255,194,101,255):IM_COL32(161,190,207,255),
                      notice?tlNotice_.c_str():guide);

        auto reset_part=[&](int first,int count){
            const auto token=++tlDragSeq_;
            bool changed=false;
            auto reset_channel=[&](int ch){
                const auto* sp=edit.find_span_at(sel,ch,t);
                const auto& track=selActorTrack.pose[ch];
                const int ki=key_index(track.keys,t);
                if(sp||ki>=0){
                    begin_edit(token);
                    if(sp)edit.remove_span(sel,ch,sp->id);
                    if(ki>=0)edit.remove_key_at(sel,ch,size_t(ki));
                }else{
                    if(track.keys.empty())return;
                    if(ch<52?!pose::rotated(tl::eval_joint_channel(track,t)):std::abs(tl::eval_scalar_channel(track,t))<1e-5f)return;
                    write_channel_auto(sel,ch,{},token);
                }
                changed=true;
            };
            for(int j=first;j<first+count;++j){
                const int ch=j<52&&selMirrored?tl::mirror_joint_index(j):j;
                reset_channel(ch);
                if(j<52&&tlMirrorEdit_&&tl::mirror_joint_index(ch)!=ch)reset_channel(tl::mirror_joint_index(ch));
            }
            if(changed){tl_clear_selection();hist.end_drag();tl_publish_live();}
        };
        ImGui::SameLine(0,9);
        ImGui::BeginChild("##cast_sources",{rightW,h},ImGuiChildFlags_None,ImGuiWindowFlags_NoBackground);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{4,5});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{9,8});
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,8.f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg,ui::card_bg_col());
        ImGui::PushStyleColor(ImGuiCol_Border,IM_COL32(47,59,76,180));
        auto card=[](const char* id){
            ImGui::BeginChild(id,{0,0},ImGuiChildFlags_Borders|ImGuiChildFlags_AutoResizeY|
                ImGuiChildFlags_AlwaysAutoResize|ImGuiChildFlags_AlwaysUseWindowPadding,
                ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
        };
        card("##cast");
        const float strip=ImGui::GetContentRegionAvail().x;
        const bool separateActions=cast->count>2;
        const float actorW=(strip-(separateActions?0.f:107.f)-4*(cast->count-1))/cast->count;
        const bool compactCast=actorW<ImGui::CalcTextSize(zh?"演员 6":"Actor 6").x+8;
        for(int k=0;k<cast->count;++k){
            if(k)ImGui::SameLine();
            char tag[32];
            std::snprintf(tag,sizeof tag,compactCast?"%d":zh?"演员 %d":"Actor %d",cast->members[k].displayNumber);
            if(ui::choice(tag,k==sel,{actorW,25})){view.selected=k;view.bone=-1;}
            if(ImGui::IsItemHovered()){
                const auto src=view.sources[k];
                const char* status=src==pv::Source::Legacy?"Legacy":src==pv::Source::Native?"Native":
                    src==pv::Source::Missing?"Missing":src==pv::Source::NoNative?"Native (hidden)":
                    src==pv::Source::Base?"Base":src==pv::Source::Loading?(zh?"载入中":"Loading"):
                    src==pv::Source::Failed?(zh?"失败":"Failed"):(zh?"等待":"Waiting");
                ImGui::SetTooltip("%s %d · %s%s",zh?"演员":"Actor",cast->members[k].displayNumber,status,
                                  player.mirror[k].load()?(zh?" · 镜像":" · Mirrored"):"");
            }
        }
        if(!separateActions)ImGui::SameLine();
        if(ui::choice(view.visible[sel]?(zh?"显":"On"):(zh?"隐":"Off"),view.visible[sel],{separateActions?(strip-4)/2:40.f,25}))view.visible[sel]=!view.visible[sel];
        tl_hint(zh?"显示或隐藏当前演员":"Show or hide this actor");
        ImGui::SameLine();
        if(ui::choice(zh?"聚焦":"Focus",false,{separateActions?(strip-4)/2:57.f,25})){
            if(tlPoseTab_==5)focus_face();
            else focus(tlPoseTab_==3?0:tlJoint_);
        }
        tl_hint(tlPoseTab_==5?(zh?"一键聚焦当前演员面部":"Frame the actor's face"):(zh?"聚焦当前关节或站位":"Frame the selected joint or root"));
        // Stage 3B: XPBD Cloth & Hair Rebake Status Strip (non-blocking, poseHash-keyed, cancel-safe).
        {
            wuwa_live_mmd::rebakeService.poll();
            const auto rSnap=wuwa_live_mmd::rebakeService.snapshot();
            if(rSnap.lastCompletedTicket&&rSnap.lastCompletedTicket!=tlLastRebakeToastTicket_){
                tlLastRebakeToastTicket_=rSnap.lastCompletedTicket;
                if(rSnap.lastApplied)
                    tl_toast(rSnap.lastStale?(zh?"部分组重烘已同步，已改动作组请重新重烘":"Partial rebake synced; rebake edited groups again")
                                            :(zh?"衣发物理重烘完成，已无缝同步":"XPBD cloth rebake synced"));
                else if(rSnap.lastError=="cancel")
                    tl_toast(zh?"已取消重烘，保留原衣发缓存":"Rebake cancelled; kept previous cloth");
                else if(rSnap.lastStale)
                    tl_toast(zh?"动作在重烘期间已变动，已保留旧缓存":"Pose changed during rebake; kept previous cloth");
                else if(!rSnap.lastError.empty())
                    tl_toast(zh?"重烘未完成，已保留原衣发缓存":"Rebake failed; kept previous cloth");
            }
            bool curMirrors[wuwa_live_dance::max_cast]{};
            int mirrorMask=0;
            for(int k=0;k<cast->count&&k<wuwa_live_dance::max_cast;++k){
                curMirrors[k]=player.mirror[size_t(k)].load();
                if(curMirrors[k])mirrorMask|=(1<<k);
            }
            const uint64_t liveGen=player.generation.load();
            const uint64_t editVer=player.timelineEditVer.load(std::memory_order_acquire);
            wuwa_live_native_bones::DuoPose::CastWorlds curWorlds{};
            const bool hasCurWorlds=wuwa_live_native_bones::duo_pose.ensembleWorlds.read(curWorlds)&&curWorlds.generation==liveGen;
            if(tlRebakeCheckGen_!=liveGen||tlRebakeCheckEditVer_!=editVer||tlRebakeCheckMirrorMask_!=mirrorMask){
                tlRebakeCheckGen_=liveGen;
                tlRebakeCheckEditVer_=editVer;
                tlRebakeCheckMirrorMask_=mirrorMask;
                if(!rSnap.running)
                    wuwa_live_mmd::rebakeService.mount_matching_disk_caches(
                        *cast,liveGen,&edit,curMirrors,hasCurWorlds?&curWorlds:nullptr);
            }
            const auto mounted=player.rebakeCache.load(std::memory_order_acquire);
            int grpIds[wuwa_live_dance::max_cast]{};
            int grpN=0;
            for(int k=0;k<cast->count&&k<wuwa_live_dance::max_cast;++k){
                const int g=cast->members[size_t(k)].groupIndex;
                bool dup=false;
                for(int i=0;i<grpN;++i)if(grpIds[i]==g){dup=true;break;}
                if(!dup)grpIds[grpN++]=g;
            }
            bool allNative=grpN>0,anySupported=false,anyUnsupported=false,anyNeedsRebake=false,anyMounted=false;
            std::string firstUnsupportedReason;
            for(int i=0;i<grpN;++i){
                const auto gh=wuwa_live_rebake::compute_group_pose_hash(
                    *cast,grpIds[i],&edit,curMirrors,hasCurWorlds?&curWorlds:nullptr);
                if(!gh.allNative)allNative=false;
                if(gh.supported){
                    anySupported=true;
                    if(gh.hasBodyDelta){
                        bool matched=mounted&&(mounted->generation==0||mounted->generation==liveGen);
                        for(int s=0;s<gh.sideCount&&matched;++s){
                            const int slot=gh.slots[s];
                            matched=mounted->valid[size_t(slot)]&&mounted->poseHash[size_t(slot)]==gh.hash&&
                                    mounted->mirrored[size_t(slot)]==curMirrors[slot];
                        }
                        if(matched)anyMounted=true;
                        else anyNeedsRebake=true;
                    }
                }else if(!gh.allNative){
                    anyUnsupported=true;
                    if(firstUnsupportedReason.empty())firstUnsupportedReason=gh.unsupportedReason;
                }
            }
            const bool solverOk=anySupported&&wuwa_live_mmd::rebakeService.solver_supports_wxr1();
            if(anySupported&&!solverOk){
                anySupported=false;
                anyUnsupported=true;
                if(firstUnsupportedReason.empty())firstUnsupportedReason="old_solver";
            }
            ImGui::Separator();
            const float rowW=ImGui::GetContentRegionAvail().x;
            if(rSnap.running){
                char progBuf[48];
                if(rSnap.groupTotal>1)
                    std::snprintf(progBuf,sizeof progBuf,zh?"重烘中 %d/%d (%d%%)":"Rebaking %d/%d (%d%%)",
                        (std::min)(rSnap.groupDone+1,rSnap.groupTotal),rSnap.groupTotal,(std::max)(0,rSnap.progress));
                else
                    std::snprintf(progBuf,sizeof progBuf,zh?"重烘中 %d%%":"Rebaking %d%%",(std::max)(0,rSnap.progress));
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored({1.f,.78f,.35f,1.f},"%s",progBuf);
                ImGui::SameLine(ImGui::GetCursorStartPos().x+rowW-56.f);
                if(ui::choice(zh?"取消":"Cancel",false,{56,22})){
                    wuwa_live_mmd::rebakeService.cancel();
                }
                tl_hint(zh?"中止后台 XPBD 衣发重烘，保留原衣发":"Cancel background XPBD rebake and keep existing cloth");
            }else if(allNative){
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored({.55f,.86f,.96f,1.f},"%s",zh?"Native39 实时物理":"Native39 realtime");
                tl_hint(zh?"全员使用实时原生布料，无需离线重烘":"All actors use Native39 realtime cloth");
            }else if(anyNeedsRebake&&anySupported){
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored({1.f,.76f,.34f,1.f},"%s",zh?"动作已改·可重烘":"Pose edited");
                ImGui::SameLine(ImGui::GetCursorStartPos().x+rowW-118.f);
                ImGui::BeginDisabled(readOnly);
                if(ui::choice(zh?"重烘衣发":"Rebake",true,{68,22})){
                    wuwa_live_mmd::RebakeRequest rreq{};
                    rreq.ensemble=cast;
                    rreq.generation=liveGen;
                    rreq.edit=std::make_shared<tl::TimelineEdit>(edit);
                    for(int k=0;k<wuwa_live_dance::max_cast;++k)rreq.mirrors[size_t(k)]=curMirrors[k];
                    rreq.worlds=curWorlds;
                    rreq.hasWorlds=hasCurWorlds;
                    if(wuwa_live_mmd::rebakeService.start(std::move(rreq))==0)
                        tl_toast(zh?"重烘任务启动失败":"Failed to start cloth rebake");
                }
                ImGui::EndDisabled();
                tl_hint(zh?"按当前身体姿势与接触锁后台重烘 XPBD 衣发（仅影响本组，不改原舞）":"Rebake XPBD cloth & hair for edited poses and contacts");
                ImGui::SameLine(0,4);
                if(ui::choice(zh?"清缓存":"Clean",false,{46,22})){
                    size_t removed=0;
                    for(int i=0;i<grpN;++i){
                        for(int k=0;k<cast->count;++k){
                            if(cast->members[size_t(k)].groupIndex==grpIds[i]&&cast->members[size_t(k)].clip&&
                               !cast->members[size_t(k)].clip->fabric_path.empty()){
                                removed+=wuwa_live_rebake::clear_album_rebake_caches(
                                    cast->members[size_t(k)].clip->fabric_path.parent_path());
                                break;
                            }
                        }
                    }
                    player.publish_rebake_cache(nullptr);
                    tl_toast(zh?("已清理 "+std::to_string(removed)+" 个重烘缓存（保留项目与关键帧）")
                               :("Cleared "+std::to_string(removed)+" rebake cache file(s)"));
                }
                tl_hint(zh?"仅清理可重算的 edit_*.wfc 重烘缓存，保留原舞缓存、项目与关键帧":"Clear recalculable edit_*.wfc caches only");
            }else if(anySupported){
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored({.42f,.88f,.66f,1.f},"%s",zh?"衣发已同步":"Cloth synced");
                tl_hint(anyMounted?(zh?"正在使用本姿势的专属 XPBD 重烘缓存；只改表情/吐舌/镜头不会失效":"Using pose-specific XPBD rebake cache; face/camera edits reuse it")
                                  :(zh?"未改动身体姿势，直接沿用原舞曲 XPBD 缓存；只改表情/吐舌/镜头不会失效":"No body edits; reusing base XPBD cloth cache"));
                ImGui::SameLine(ImGui::GetCursorStartPos().x+rowW-48.f);
                if(ui::choice(zh?"清缓存":"Clean",false,{48,22})){
                    size_t removed=0;
                    for(int i=0;i<grpN;++i){
                        for(int k=0;k<cast->count;++k){
                            if(cast->members[size_t(k)].groupIndex==grpIds[i]&&cast->members[size_t(k)].clip&&
                               !cast->members[size_t(k)].clip->fabric_path.empty()){
                                removed+=wuwa_live_rebake::clear_album_rebake_caches(
                                    cast->members[size_t(k)].clip->fabric_path.parent_path());
                                break;
                            }
                        }
                    }
                    player.publish_rebake_cache(nullptr);
                    tl_toast(zh?("已清理 "+std::to_string(removed)+" 个重烘缓存（保留项目与关键帧）")
                               :("Cleared "+std::to_string(removed)+" rebake cache file(s)"));
                }
                tl_hint(zh?"仅清理可重算的 edit_*.wfc 重烘缓存，保留原舞缓存、项目与关键帧":"Clear recalculable edit_*.wfc caches only");
            }else if(anyUnsupported){
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored({.72f,.76f,.82f,1.f},"%s",zh?"当前组合暂不支持重烘":"Rebake unavailable");
                tl_hint(firstUnsupportedReason=="old_solver"
                    ?(zh?"当前 xpbd_solver.exe 版本较旧，暂不支持 WXR1 重烘；已保留原衣发":"Installed xpbd_solver.exe does not support WXR1 rebake")
                    :firstUnsupportedReason=="cloth_baked"
                    ?(zh?"此舞曲使用内嵌烘焙衣发，无需/不支持离线重烘":"This dance uses embedded baked cloth")
                    :(zh?"当前角色/舞曲缺少 XPBD 资产或处于只读模式，保留原衣发":"Missing XPBD assets or read-only edit; keeping original cloth"));
            }
        }
        ImGui::EndChild();
        const bool mismatch=selActorTrack.authoredModel>=0&&selActorTrack.authoredModel!=selModel&&selActorTrack.has_pose_keys_or_spans();
        const bool nativeCloth=view.sources[sel]==pv::Source::Native||(cast->nativeMask&(1<<sel));
        if(readOnly||mismatch||nativeCloth){
            card("##notice");
            if(readOnly)ImGui::TextColored({1,.48f,.45f,1},"%s",zh?"只读 · 含不支持的记录":"Read only · Unsupported records");
            ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(255,205,120,255));
            if(mismatch){
                ImGui::TextWrapped("%s",zh?"演员已换模，原姿势仍保留":"Model changed. Keep existing edits?");
                ImGui::BeginDisabled(readOnly);
                if(ui::choice(zh?"保留":"Keep",false,{76,23})){
                    begin_edit();selActorTrack.authoredModel=selModel;tl_publish_live();
                }
                ImGui::SameLine();
                if(ui::choice(zh?"清空":"Clear",false,{76,23})){
                    begin_edit();edit.clear_actor_pose(sel);selActorTrack.authoredModel=selModel;tl_publish_live();
                }
                ImGui::EndDisabled();
            }
            if(nativeCloth)ImGui::TextWrapped("%s",zh?"原生布料 · 大幅改姿后可切 XPBD 重烘衣发":"Native cloth · Use XPBD to rebake after large changes");
            ImGui::PopStyleColor();
            ImGui::EndChild();
        }
        {
            const float sw=ImGui::GetContentRegionAvail().x;
            const char* ranges[]={"全曲编辑","当前分镜","A-B 区间","Whole song","This shot","A-B range"};
            ImGui::BeginDisabled(readOnly);
            for(int scope:{1,2,0}){
                if(scope!=1)ImGui::SameLine(0,4);
                if(ui::choice(ranges[scope+(zh?0:3)],tlScope_==scope,{(sw-8)/3,22}))tlScope_=scope;
            }
            ImGui::EndDisabled();
            tl_hint(zh?"关键帧生效范围（全轨道通用）· 当前分镜/A-B 区间外自动回原曲":
                "Keyframe scope for all tracks · Auto-returns to song outside shot or A-B");
        }
        auto draw_single_key_curve=[&](const char* uid,tl::Interp interp,tl::KeyEase ease,float cw,bool stepAsCut,auto&& onApply,bool compactHeader=false){
            ImGui::PushID(uid);
            auto draw_modes=[&](){
                const char* curves[]{zh?"平滑":"Smooth",zh?"线性":"Linear",
                    stepAsCut?(zh?"硬切":"Step"):(zh?"阶跃":"Step")};
                for(int i=0;i<3;++i){
                    if(i)ImGui::SameLine(0,4);
                    if(ui::choice(curves[i],interp==tl::Interp(i),{(cw-8)/3,22})){
                        interp=tl::Interp(i);
                        onApply(interp,ease,uint64_t(0));
                    }
                }
            };
            if(!compactHeader)draw_modes();
            if(ImGui::CollapsingHeader(zh?"到下一点的曲线":"Curve to next key")){
                if(compactHeader)draw_modes();
                const float spanW=(std::max)(24.f,cw-16.f);
                const auto origin=ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##bezier",{cw,104});
                auto* graph=ImGui::GetWindowDrawList();
                auto xy=[&](float x,float y){return ImVec2(origin.x+8+spanW*x,origin.y+96-88*y);};
                graph->AddRectFilled(origin,{origin.x+cw,origin.y+104},IM_COL32(19,31,43,255),5);
                for(int j=1;j<4;++j){
                    graph->AddLine(xy(j*.25f,0),xy(j*.25f,1),IM_COL32(46,63,80,255));
                    graph->AddLine(xy(0,j*.25f),xy(1,j*.25f),IM_COL32(46,63,80,255));
                }
                const float gx=std::clamp((io.MousePos.x-origin.x-8)/spanW,0.f,1.f);
                const float gy=std::clamp((origin.y+96-io.MousePos.y)/88,0.f,1.f);
                if(!readOnly&&ImGui::IsItemClicked()){
                    auto d=[&](float x,float y){return std::hypot((gx-x)*spanW,(gy-y)*88);};
                    tlHandle_=d(ease.x1,ease.y1)<d(ease.x2,ease.y2)?1:2;
                    tlParamToken_=++tlDragSeq_;
                }
                if(!readOnly&&ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,1)){
                    if(tlHandle_==1){ease.x1=(std::min)(gx,ease.x2);ease.y1=gy;}
                    else{ease.x2=(std::max)(gx,ease.x1);ease.y2=gy;}
                    interp=tl::Interp::Smooth;ease.enabled=true;
                    onApply(interp,ease,tlParamToken_);
                }
                for(int j=1;j<=48;++j){
                    const float x=j/48.f,prev=(j-1)/48.f;
                    graph->AddLine(xy(prev,tl::eval_key_factor(interp,ease,prev,prev>=1.f)),
                        xy(x,tl::eval_key_factor(interp,ease,x,x>=1.f)),IM_COL32(74,221,235,255),2);
                }
                const auto gold=IM_COL32(255,195,77,255);
                graph->AddLine(xy(0,0),xy(ease.x1,ease.y1),gold);
                graph->AddLine(xy(1,1),xy(ease.x2,ease.y2),gold);
                graph->AddCircleFilled(xy(ease.x1,ease.y1),5,gold);
                graph->AddCircleFilled(xy(ease.x2,ease.y2),5,gold);
                if(ui::choice(zh?"重置这条曲线":"Reset curve",false,{cw,22})){
                    ease={};
                    onApply(interp,ease,++tlDragSeq_);
                }
            }
            if(!ImGui::IsMouseDown(0))tlParamToken_=0;
            ImGui::PopID();
        };
        const bool hand=tlPoseTab_==1||tlPoseTab_==2;
        if(tlPoseTab_<4){
        card("##pose");
        const float inner=ImGui::GetContentRegionAvail().x;
        const int handStart=tlPoseTab_==1?22:37;
        auto hasTrack=[&](int joint){
            return !selActorTrack.pose[selMirrored?tl::mirror_joint_index(joint):joint].empty();
        };
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored({.49f,.9f,.95f,1},"%s",tlPoseTab_==3?(zh?"舞台站位":"Stage root"):joint_label(tlJoint_,zh).c_str());
        if(tlPoseTab_!=3){
            ImGui::SameLine(ImGui::GetCursorStartPos().x+inner-(tlFine_?130.f:70.f));
            if(ui::choice(zh?"左右镜像":"Mirror",tlMirrorEdit_,{70,23}))tlMirrorEdit_=!tlMirrorEdit_;
            tl_hint(zh?"同时编辑另一侧的对应关节":"Apply edits to the opposite joint too");
            if(tlFine_){
                ImGui::SameLine();
                if(ui::choice("±0.1°",tlMicro_,{56,23}))tlMicro_=!tlMicro_;
                tl_hint(zh?"将加减步长改为 0.1 度":"Step by one tenth of a degree");
            }
        }
        if(!tlPoseTab_&&!tlFine_){
            ui::muted(zh?"直接在左侧 3D 人物上拖动圆点或躯干摆姿势":"Drag dots or the torso on the 3D model.");
            ui::muted(zh?"双击关节拉近 · 切到「精调」可逐轴旋转":"Double-click to focus · Fine for axes");
        }
        if(hand){
            const int first=handStart;
            ImGui::BeginDisabled(readOnly||!selActorView.bones);
            const char* poses[]{"张开","放松","握拳","指向","比耶","Open","Rest","Fist","Point","V"};
            for(int i=0;i<5;++i){
                if(i)ImGui::SameLine();
                if(ui::choice(poses[i+(zh?0:5)],false,{(inner-16)/5,24})){
                    const auto token=++tlDragSeq_;
                    for(int d=0;d<5;++d){
                        const bool straight=i==0||((i==3||i==4)&&d==1)||(i==4&&d==2);
                        const float amount=straight?0.f:i==1?15.f+3*d:73.f;
                        const float spread=i==4&&d==1?-10.f:i==4&&d==2?10.f:0.f;
                        flex_digit(first,d,amount,spread*(first==22?1.f:-1.f),true,token);
                    }
                    hist.end_drag();tl_publish_live();
                }
            }
            for(int k=0;k<2;++k){
                if(k)ImGui::SameLine();
                ui::choice(k?(zh?"左右拖·张开":"Drag · spread"):(zh?"左右拖·握合":"Drag · curl"),false,{(inner-4)/2,24});
                if(ImGui::IsItemActivated())tlActiveDragToken_=++tlDragSeq_;
                if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,2)&&io.MouseDelta.x!=0){
                    const float delta=io.MouseDelta.x*(io.KeyShift||tlMicro_?.05f:.3f);
                    for(int d=0;d<5;++d)
                        flex_digit(first,d,k?0.f:delta,k?(2-d)*delta*.35f*(first==22?1.f:-1.f):0.f,false,tlActiveDragToken_);
                    tl_publish_live();
                }
            }
            ImGui::EndDisabled();
            ui::muted(zh?"金环上下弯整指 · 左右分指":"Gold rings: vertical curl · horizontal spread");
            const char* digits[]{"拇指","食指","中指","无名","小指","Thumb","Index","Middle","Ring","Little"};
            for(int digit=0;digit<5;++digit){
                if(digit)ImGui::SameLine();
                const int base=first+digit*3;
                const bool active=tlJoint_>=base&&tlJoint_<base+3;
                const bool keyed=hasTrack(base)||hasTrack(base+1)||hasTrack(base+2);
                if(keyed)ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(76,56,42,255));
                ui::FontScope fingerFont(12);
                if(ui::choice(digits[digit+(zh?0:5)],active,{(inner-16)/5,24})){
                    tlJoint_=base;tl_clear_selection();
                }
                if(keyed)ImGui::PopStyleColor();
            }
            if(tlFine_){
                const int base=first+std::clamp((tlJoint_-first)/3,0,4)*3;
                const char* segments[]{"1","2","3"};
                for(int segment=0;segment<3;++segment){
                    if(segment)ImGui::SameLine();
                    if(ui::choice(segments[segment],tlJoint_==base+segment,{(inner-8)/3,22})){
                        tlJoint_=base+segment;tl_clear_selection();
                    }
                }
            }
        }
        ImGui::BeginDisabled(readOnly);
        if(tlPoseTab_==3||tlFine_){
            const bool root=tlPoseTab_==3;
            pose::V3 value{};float yaw=0;
            if(root)read_visual_root(value,yaw);
            else value=read_visual_joint_deg(tlJoint_);
            float bars[]{root?-value.y:value.x,root?value.x:value.y,value.z,yaw};
            const int channels[]{tl::kChRootY,tl::kChRootX,tl::kChRootZ,tl::kChRootYaw};
            const char* labels[]{"X 俯仰","Y 侧倾","Z 旋转","X Pitch","Y Roll","Z Turn"};
            const char* roots[]{"左右 (右+)","前后 (前+)","上下 (上+)","原地转身","Right (+)","Forward (+)","Up (+)","Turn"};
            const ImU32 colors[]{IM_COL32(255,147,134,255),IM_COL32(122,226,168,255),IM_COL32(122,184,255,255)};
            for(int i=0;i<(root?4:3);++i){
                ImGui::PushID(600+i);
                const bool cm=root&&i<3;
                auto& val=bars[i];
                const float limit=cm?tl::kMaxRootPosCm:180.f;
                const float step=!root&&tlMicro_?.1f:1.f;
                ImGui::PushStyleColor(ImGuiCol_Text,root?ui::accent_col():colors[i]);
                ImGui::Text("%s   %+.1f%s",root?roots[i+(zh?0:4)]:labels[i+(zh?0:3)],val,cm?" cm":"°");
                ImGui::PopStyleColor();
                if(!root)ImGui::SameLine(ImGui::GetCursorStartPos().x+108);
                const bool minus=ui::choice("-",false,{25,22});
                ImGui::SameLine();
                const bool sliding=ui::slider("##axis",&val,-limit,limit,inner-(root?58.f:166.f));
                if(ImGui::IsItemActivated())tlActiveDragToken_=++tlDragSeq_;
                ImGui::SameLine();
                const bool plus=ui::choice("+",false,{25,22});
                if(minus||plus||sliding){
                    if(minus||plus)val=std::clamp(val+(plus?step:-step),-limit,limit);
                    const auto token=sliding?tlActiveDragToken_:0;
                    if(root)write_visual_root_channel(channels[i],i?val:-val,token);
                    else write_visual_joint_deg(tlJoint_,{bars[0],bars[1],bars[2]},token,true);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndDisabled();
        if(tlPoseTab_==0){
            ui::muted(zh?"已调部位":"Edited joints");
            int count=0;
            float used=0;
            for(int joint=0;joint<22&&count<8;++joint){
                if(!hasTrack(joint))continue;
                const auto label=joint_label(joint,zh);
                const float chipWidth=ImGui::CalcTextSize(label.c_str()).x+16;
                if(used>0&&used+chipWidth<=inner)ImGui::SameLine();
                else used=0;
                ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(255,172,75,255));
                ImGui::PushStyleColor(ImGuiCol_Button,tlJoint_==joint?ui::selected_bg_col():IM_COL32(67,51,40,255));
                const bool pressed=ui::choice(label.c_str(),false,{chipWidth,23});
                const bool zoom=ImGui::IsItemHovered()&&ImGui::IsMouseDoubleClicked(0);
                if(pressed||zoom){
                    tlJoint_=joint;tl_clear_selection();tlDots_=true;
                    if(!tl_core(joint))tlFine_=true;
                    if(zoom)focus(joint);
                }
                ImGui::PopStyleColor(2);
                used+=chipWidth+4;
                ++count;
            }
            if(!count)ui::muted(zh?"尚未调整身体关节":"No body joints edited yet");
        }
        ImGui::BeginDisabled(readOnly);
        if(tlPoseTab_==3){
            if(ui::choice(zh?"归零站位":"Reset root",false,{inner,25}))reset_part(52,4);
        }else if(hand){
            if(ui::choice(zh?"归零此指":"Reset finger",false,{(inner-4)/2,25}))reset_part(handStart+(tlJoint_-handStart)/3*3,3);
            ImGui::SameLine();
            if(ui::choice(zh?"归零整手":"Reset hand",false,{(inner-4)/2,25}))reset_part(handStart,15);
        }else if(ui::choice(zh?"归零此部位":"Reset joint",false,{inner,25}))reset_part(tlJoint_,1);
        const int poseActiveCh=tlPoseTab_==3?tlRootCh_:(selMirrored?tl::mirror_joint_index(tlJoint_):tlJoint_);
        const int poseKeyCh=(tlSelActor_==sel&&tlSelKeyIdx_>=0&&tlSelCh_>=0&&tlSelCh_<tl::kNumPoseChannels&&
            tlSelKeyIdx_<int(selActorTrack.pose[size_t(tlSelCh_)].keys.size()))?tlSelCh_:poseActiveCh;
        const int poseKeyIdx=(tlSelActor_==sel&&tlSelKeyIdx_>=0&&tlSelCh_==poseKeyCh&&
            tlSelKeyIdx_<int(selActorTrack.pose[size_t(poseKeyCh)].keys.size()))
            ? tlSelKeyIdx_
            : key_index(selActorTrack.pose[size_t(poseKeyCh)].keys,t);
        const bool anyPoseKeyInGroup=[&](){
            const int g0=tlPoseTab_==3?52:hand?handStart:poseActiveCh;
            const int g1=tlPoseTab_==3?56:hand?(handStart+15):(poseActiveCh+1);
            for(int ch=g0;ch<g1;++ch){
                const int cc=(ch<52&&selMirrored&&hand)?tl::mirror_joint_index(ch):ch;
                if(!selActorTrack.pose[size_t(cc)].keys.empty())return true;
            }
            return false;
        }();
        if(tlKeyModeContinuous_||anyPoseKeyInGroup){
            if(ui::choice(zh?"交还原舞（打归零帧）":"Return to dance (zero key)",false,{inner,23})){
                const auto token=++tlDragSeq_;
                if(tlPoseTab_==3){
                    for(int ch=52;ch<56;++ch)write_channel_auto(sel,ch,{},token,true);
                }else if(hand){
                    for(int j=handStart;j<handStart+15;++j)write_visual_joint_deg(j,{},token,true,false,true);
                }else{
                    write_visual_joint_deg(tlJoint_,{},token,true,false,true);
                }
                hist.end_drag();tl_publish_live();
                tl_toast(zh?"已在红线处打归零关键帧，平滑交还原舞":"Stamped neutral key to return to original dance");
            }
        }
        if(poseKeyIdx>=0&&poseKeyIdx<int(selActorTrack.pose[size_t(poseKeyCh)].keys.size())){
            const auto pk=selActorTrack.pose[size_t(poseKeyCh)].keys[size_t(poseKeyIdx)];
            draw_single_key_curve("pose_curve",pk.interp,pk.ease,inner,false,[&](tl::Interp ni,tl::KeyEase ne,uint64_t tok){
                begin_edit(tok);
                const int grpStart=tl_group(poseKeyCh),grpEnd=tl_group_end(grpStart);
                for(int ch=grpStart;ch<grpEnd;++ch){
                    auto& ks=selActorTrack.pose[size_t(ch)].keys;
                    for(size_t ki=0;ki<ks.size();++ki){
                        if(ks[ki].same_range(pk)&&std::abs(ks[ki].time-pk.time)<=tl::kKeyMergeEps){
                            edit.set_key_interp(sel,ch,ki,ni);
                            edit.set_key_ease(sel,ch,ki,ne);
                        }
                    }
                }
                tl_publish_live();
            });
        }
        const auto epLive=tl::eval_actor_pose(&edit,sel,t);
        if(tlPoseTab_!=3)for(int side=0;side<2;++side){
            if(side)ImGui::SameLine();
            auto& magnet=selActorTrack.magnetEnabled[side];
            if(ui::choice(side?(zh?"右手磁吸":"R magnet"):(zh?"左手磁吸":"L magnet"),magnet,{(inner-4)/2,24})){
                begin_edit();magnet=!magnet;tl_publish_live();
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip(zh?"自动贴合舞伴的手 · 手动接管 %d%%":"Follow partner hand · Manual override %d%%",
                int(std::lround(epLive.handManualWeight[side]*100.f)));
        }
        ImGui::EndDisabled();
        ImGui::EndChild();
        }else if(tlPoseTab_==4){
        // Stage 1C: Dedicated Contact Lock card (top-aligned, zero scrolling!)
        if(tlJoint_==9)tlContactLimb_=tl::ContactLimb::LeftHand;
        else if(tlJoint_==13)tlContactLimb_=tl::ContactLimb::RightHand;
        else if(tlJoint_==16)tlContactLimb_=tl::ContactLimb::LeftFoot;
        else if(tlJoint_==20)tlContactLimb_=tl::ContactLimb::RightFoot;
        card("##contact");
        {
            const float cInner=ImGui::GetContentRegionAvail().x;
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored({.81f,.49f,.91f,1},"%s",zh?"接触锁定":"Contact lock");
            ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(150,174,194,255));
            ImGui::TextWrapped("%s",zh?"让手/脚在时间段内持续吸住对方或地面，跳舞移动也不松开":"Keep a hand/foot locked onto a partner or floor while dancing");
            ImGui::PopStyleColor();
            const tl::ContactLimb limbs[]{tl::ContactLimb::LeftHand,tl::ContactLimb::RightHand,tl::ContactLimb::LeftFoot,tl::ContactLimb::RightFoot};
            for(int li=0;li<4;++li){
                if(li)ImGui::SameLine();
                if(ui::choice(tl_limb_label(limbs[li],zh),tlContactLimb_==limbs[li],{(cInner-12)/4,23})){
                    tlContactLimb_=limbs[li];
                    tlJoint_=tl::contact_limb_joint(limbs[li]);
                }
            }
            ImGui::BeginDisabled(readOnly);
            if(tl::is_hand_limb(tlContactLimb_)){
                if(cast->count>=2&&tlContactTargetActor_>=0){
                    if(ui::choice(tlPickingContact_?(zh?"点选目标中…":"Picking..."):(zh?"3D 点选目标":"Pick in 3D"),tlPickingContact_,{(cInner-4)*.54f,24}))
                        tlPickingContact_=!tlPickingContact_;
                    tl_hint(zh?"点击左侧 3D 画面中另一名演员的身体部位":"Click a partner bone in the 3D viewport");
                    ImGui::SameLine();
                    char tgtBtn[32]{};
                    std::snprintf(tgtBtn,sizeof tgtBtn,zh?"→演员%d":"→#%d",cast->members[size_t(tlContactTargetActor_)].displayNumber);
                    if(ui::choice(tgtBtn,false,{(cInner-4)*.46f,24})){
                        for(int step=1;step<cast->count;++step){
                            const int cand=(tlContactTargetActor_+step)%cast->count;
                            if(cand!=sel){tlContactTargetActor_=cand;break;}
                        }
                    }
                    tl_hint(zh?"切换目标演员":"Cycle target actor");
                    const tl::ContactAnchor anchors[]{
                        tl::ContactAnchor::LeftPalm,tl::ContactAnchor::RightPalm,
                        tl::ContactAnchor::LeftShoulder,tl::ContactAnchor::RightShoulder,
                        tl::ContactAnchor::Waist,tl::ContactAnchor::Head};
                    for(int ai=0;ai<6;++ai){
                        if(ai%3)ImGui::SameLine();
                        if(ui::choice(tl_anchor_label(anchors[ai],zh),false,{(cInner-8)/3,22}))
                            create_contact_actor(tlContactLimb_,tlContactTargetActor_,anchors[ai]);
                    }
                }else{
                    ui::muted(zh?"双人及以上演出可锁定手部接触":"Add a partner for hand contact locks");
                }
            }else{
                if(ui::choice(zh?"取当前落点并定脚":"Lock foot to current plant",true,{cInner,25}))
                    create_contact_foot(tlContactLimb_);
                tl_hint(zh?"固定鞋底在公共舞台地面落点，跳转不漂移":"Pin shoe sole to fixed public stage point");
            }

            // Inspect selected contact (or active contact on current limb)
            const auto canonLimb=selMirrored?tl::mirror_contact_limb(tlContactLimb_):tlContactLimb_;
            tl::ContactLock* activeC=tlSelContactId_?edit.find_contact(tlSelContactId_):nullptr;
            if(!activeC||activeC->sourceActor!=sel){
                if(const auto* atC=edit.find_contact_at(sel,canonLimb,t,false))
                    activeC=edit.find_contact(atC->id);
                else activeC=nullptr;
            }
            if(activeC){
                ImGui::Separator();
                const auto srcVisLimb=selMirrored?tl::mirror_contact_limb(activeC->sourceLimb):activeC->sourceLimb;
                char hdr[96]{};
                if(activeC->targetType==tl::ContactTargetType::StagePoint){
                    std::snprintf(hdr,sizeof hdr,zh?"%s → 舞台落点":"%s → Stage plant",tl_limb_label(srcVisLimb,zh));
                }else{
                    const bool tMir=activeC->targetActor>=0&&activeC->targetActor<cast->count&&player.mirror[size_t(activeC->targetActor)].load();
                    const auto tgtVisA=tMir?tl::mirror_contact_anchor(activeC->targetAnchor):activeC->targetAnchor;
                    const int dispNum=(activeC->targetActor>=0&&activeC->targetActor<cast->count)?cast->members[size_t(activeC->targetActor)].displayNumber:activeC->targetActor+1;
                    std::snprintf(hdr,sizeof hdr,zh?"%s → 演员%d %s":"%s → #%d %s",
                        tl_limb_label(srcVisLimb,zh),dispNum,tl_anchor_label(tgtVisA,zh));
                }
                ImGui::TextColored({.88f,.66f,.96f,1},"%s",hdr);
                const auto* diag=find_contact_diag(activeC->id);
                if(diag&&diag->status==tl::ContactStatus::NativeTargetUnsupported){
                    ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(255,176,104,255));
                    ImGui::TextWrapped("%s",zh?"目标演员为原生布料，请切至 XPBD 以启用同帧持续接触":"Target uses Native cloth. Switch target to XPBD for same-frame contact.");
                    ImGui::PopStyleColor();
                }else if(diag&&diag->status==tl::ContactStatus::Unreachable){
                    ImGui::TextColored({1.f,.48f,.42f,1},zh?"%s · 差 %.1f cm":"%s · %.1f cm",
                        tl::is_hand_limb(activeC->sourceLimb)?(zh?"够不到目标（超出臂展）":"Out of arm reach"):(zh?"够不到落点（超出腿长）":"Out of leg reach"),
                        diag->residualCm);
                }else if(!activeC->enabled){
                    ui::muted(zh?"已静音（不生效）":"Muted");
                }else if(diag&&diag->status==tl::ContactStatus::Active){
                    ImGui::TextColored({.49f,.9f,.95f,1},zh?"已吸合 · 误差 %.1f cm":"Locked · %.1f cm",diag->residualCm);
                }else{
                    ui::muted(zh?"当前不在生效区间内":"Outside active range");
                }
                const uint32_t cid=activeC->id;
                const bool inContactSpan=t>=activeC->start-1e-4f&&t<=activeC->end+1e-4f;
                const bool hasSelCKey=!inContactSpan&&tlSelContactId_==cid&&tlSelContactKeyIdx_>=0&&
                    tlSelContactKeyIdx_<int(activeC->keys.size());
                const float contactEvalT=hasSelCKey?activeC->keys[size_t(tlSelContactKeyIdx_)].time
                    :std::clamp(t,activeC->start,activeC->end);
                float effStr=activeC->strength;
                pose::V3 effSrcOff=activeC->sourceLocalOffset,effTgtOff=activeC->targetOffset;
                tl::eval_contact_params(*activeC,contactEvalT,effStr,effSrcOff,effTgtOff);
                const bool contactKeyMode=(inContactSpan&&tlKeyModeContinuous_)||!activeC->keys.empty();
                auto write_contact_key=[&](float strVal,pose::V3 srcO,pose::V3 tgtO,uint64_t tok){
                    auto* liveC=edit.find_contact(cid);
                    if(!liveC)return;
                    const bool useSelKey=!(t>=liveC->start-1e-4f&&t<=liveC->end+1e-4f)&&tlSelContactId_==cid&&
                        tlSelContactKeyIdx_>=0&&tlSelContactKeyIdx_<int(liveC->keys.size());
                    const float targetT=useSelKey?liveC->keys[size_t(tlSelContactKeyIdx_)].time
                        :std::clamp(t,liveC->start,liveC->end);
                    int exactAtT=useSelKey?tlSelContactKeyIdx_:-1;
                    if(exactAtT<0)for(int ki=0;ki<int(liveC->keys.size());++ki)
                        if(std::abs(liveC->keys[size_t(ki)].time-targetT)<=tl::kKeyMergeEps){exactAtT=ki;break;}
                    tl::ContactKey ck{};
                    ck.time=exactAtT>=0?liveC->keys[size_t(exactAtT)].time:targetT;
                    ck.interp=exactAtT>=0?liveC->keys[size_t(exactAtT)].interp:tlDefaultInterp_;
                    ck.strength=std::clamp(strVal,0.f,1.f);
                    ck.sourceLocalOffset=srcO;ck.targetOffset=tgtO;
                    if(exactAtT>=0)ck.ease=liveC->keys[size_t(exactAtT)].ease;
                    begin_edit(tok);
                    if(edit.set_contact_key(cid,ck,true)){
                        if(const auto* upd=edit.find_contact(cid)){
                            int selKi=-1;
                            for(int ki=0;ki<int(upd->keys.size());++ki)
                                if(std::abs(upd->keys[size_t(ki)].time-ck.time)<=tl::kKeyMergeEps){selKi=ki;break;}
                            tl_select_contact(cid,upd->sourceLimb,selKi);
                        }
                        tl_publish_live();
                    }
                };
                float strPct=effStr*100.f;
                ImGui::Text(zh?"强度 %.0f%%":"Str %.0f%%",strPct);
                ImGui::SameLine(ImGui::GetCursorStartPos().x+74);
                if(ui::slider("##c_str",&strPct,0.f,100.f,cInner-74.f)){
                    if(ImGui::IsItemActivated())tlActiveDragToken_=++tlDragSeq_;
                    if(contactKeyMode)write_contact_key(strPct*.01f,effSrcOff,effTgtOff,tlActiveDragToken_);
                    else{begin_edit(tlActiveDragToken_);edit.set_contact_strength(cid,strPct*.01f);tl_publish_live();}
                }
                const bool swappable=activeC->targetType==tl::ContactTargetType::ActorAnchor&&
                    tl::is_hand_limb(activeC->sourceLimb)&&tl::is_palm_anchor(activeC->targetAnchor);
                const int btnN=swappable?3:2;
                const float bw=(cInner-4*(btnN-1))/float(btnN);
                if(swappable){
                    if(ui::choice(zh?"交换方向":"Swap",false,{bw,23})){
                        const auto before=edit;
                        uint32_t conflict=0;
                        const auto rej=edit.swap_contact_direction(cid,&conflict);
                        if(rej==tl::ContactReject::Ok){
                            hist.push_before(before,0);
                            if(const auto* swC=edit.find_contact(cid)){
                                view.selected=swC->sourceActor;
                                tl_select_contact(cid,swC->sourceLimb);
                            }
                            tl_publish_live();
                            tl_toast(zh?"已交换跟随方向":"Swapped contact direction");
                        }else tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                    }
                    ImGui::SameLine();
                }
                const auto* curBtnC=edit.find_contact(cid);
                const bool curEnabled=curBtnC?curBtnC->enabled:false;
                if(ui::choice(curEnabled?(zh?"静音":"Mute"):(zh?"启用":"Enable"),!curEnabled,{bw,23})&&curBtnC){
                    const auto before=edit;
                    uint32_t conflict=0;
                    const auto rej=edit.set_contact_enabled(cid,!curEnabled,&conflict);
                    if(rej==tl::ContactReject::Ok){hist.push_before(before,0);tl_publish_live();}
                    else tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                }
                ImGui::SameLine();
                if(ui::choice(zh?"删除":"Delete",false,{bw,23})){
                    begin_edit();
                    if(edit.remove_contact(cid)){tl_clear_selection();tl_publish_live();}
                }
                if(inContactSpan&&edit.find_contact(cid)&&ui::choice(zh?"+ 接触关键帧":"+ Contact key",false,{cInner,23})){
                    write_contact_key(effStr,effSrcOff,effTgtOff,0);
                    tl_toast(zh?"已打接触锁关键帧":"Contact keyframe added");
                }
                // Compact offset controls (for ActorAnchor: local offset cm; for StagePoint: re-capture or reset)
                if(auto* curC=edit.find_contact(cid)){
                    const float curEvalT=(!inContactSpan&&tlSelContactId_==cid&&tlSelContactKeyIdx_>=0&&
                        tlSelContactKeyIdx_<int(curC->keys.size()))
                        ? curC->keys[size_t(tlSelContactKeyIdx_)].time
                        : std::clamp(t,curC->start,curC->end);
                    float curStr=curC->strength;pose::V3 curSrc=curC->sourceLocalOffset,curTgt=curC->targetOffset;
                    tl::eval_contact_params(*curC,curEvalT,curStr,curSrc,curTgt);
                    if(curC->targetType==tl::ContactTargetType::ActorAnchor){
                        float off[3]{curTgt.x,curTgt.y,curTgt.z};
                        const char* axLbl[]{"偏移 X","偏移 Y","偏移 Z","Off X","Off Y","Off Z"};
                        for(int ax=0;ax<3;++ax){
                            ImGui::PushID(740+ax);
                            ImGui::Text("%s %+.1f",axLbl[ax+(zh?0:3)],off[ax]);
                            ImGui::SameLine(ImGui::GetCursorStartPos().x+84);
                            if(ui::slider("##coff",&off[ax],-25.f,25.f,cInner-84.f)){
                                if(ImGui::IsItemActivated())tlActiveDragToken_=++tlDragSeq_;
                                if(contactKeyMode)write_contact_key(curStr,curSrc,{off[0],off[1],off[2]},tlActiveDragToken_);
                                else{begin_edit(tlActiveDragToken_);edit.set_contact_offsets(cid,curC->sourceLocalOffset,{off[0],off[1],off[2]});tl_publish_live();}
                            }
                            ImGui::PopID();
                        }
                        if(ui::choice(zh?"归零偏移":"Zero offset",false,{cInner,22})){
                            if(contactKeyMode)write_contact_key(curStr,{},{},0);
                            else{begin_edit();edit.set_contact_offsets(cid,{},{});tl_publish_live();}
                        }
                    }else{
                        if(ui::choice(zh?"重新取当前落点":"Re-capture plant",false,{cInner,22})){
                            pose::V3 sp{};
                            if(view.sole_stage_pos(sel,curC->sourceLimb,selMirrored,sp)){
                                if(contactKeyMode)write_contact_key(curStr,curSrc,sp,0);
                                else{begin_edit();edit.set_contact_offsets(cid,curC->sourceLocalOffset,sp);tl_publish_live();}
                            }
                        }
                    }
                    if(auto* liveC=edit.find_contact(cid)){
                        int curveKi=-1;
                        if(tlSelContactId_==cid&&tlSelContactKeyIdx_>=0&&tlSelContactKeyIdx_<int(liveC->keys.size()))
                            curveKi=tlSelContactKeyIdx_;
                        else for(int ki=0;ki<int(liveC->keys.size());++ki)
                            if(std::abs(liveC->keys[size_t(ki)].time-t)<=tl::kKeyMergeEps){curveKi=ki;break;}
                        if(curveKi>=0){
                            const auto ckey=liveC->keys[size_t(curveKi)];
                            draw_single_key_curve("contact_curve",ckey.interp,ckey.ease,cInner,false,[&](tl::Interp ni,tl::KeyEase ne,uint64_t tok){
                                begin_edit(tok);
                                edit.set_contact_key_interp(cid,size_t(curveKi),ni);
                                edit.set_contact_key_ease(cid,size_t(curveKi),ne);
                                tl_publish_live();
                            });
                        }
                    }
                }
            }
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
        }else if(tlPoseTab_==6){
            card("##stage_camera");
            const float cw=ImGui::GetContentRegionAvail().x;
            ImGui::TextWrapped("%s",zh?"中键平移 · 右键旋转 · 滚轮推拉 · Ctrl 精调":
                "Scrub, enable Stage view and drag the scene or sliders. Clips return to the song camera.");
            ImGui::BeginDisabled(readOnly);
            if(ui::choice(edit.cameraEnabled?(zh?"镜头轨开":"Track on"):(zh?"镜头轨关":"Track off"),edit.cameraEnabled,{(cw-4)/2,24})){
                hist.push_before(edit);edit.cameraEnabled=!edit.cameraEnabled;tl_publish_live();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::PushID("camera_shortcut");
            if(ui::choice(zh?"同步舞台镜":"Stage view",tlSyncStageCam_,{(cw-4)/2,24}))sync_camera(!tlSyncStageCam_);
            ImGui::PopID();
            ImGui::BeginDisabled(readOnly);
            if(ui::choice(zh?"微调当前分镜":"Adjust current shot",false,{cw,25})){
                const auto& primary=cast->primaryClip?cast->primaryClip:cast->members[0].clip;
                float lo{},hi{};
                if(!primary||!primary->shot_bounds(t,lo,hi)){
                    tl_toast(zh?"未识别到切镜，请用镜头区间":"No cuts found. Use a camera clip.");
                }else{
                    const auto* old=edit.find_camera_span_at(t);
                    tl::TimelineEdit next;
                    next.cameraSpans=edit.cameraSpans;next.nextCameraSpanId=edit.nextCameraSpanId;
                    uint32_t id=0;
                    if(old){
                        if(next.reshape_camera_span(old->id,lo,lo,hi,hi,duration)){
                            id=old->id;next.find_camera_span_by_id(id)->hardCut=true;
                        }
                    }else{
                        tl::CameraKey neutral{};neutral.mode=tl::CameraMode::Offset;neutral.blendWeight=1.f;
                        id=next.insert_camera_span_range(lo,lo,hi,hi,duration,tl::camera_span_from_key(neutral,true));
                    }
                    if(id){
                        hist.push_before(edit);
                        edit.cameraSpans=std::move(next.cameraSpans);edit.nextCameraSpanId=next.nextCameraSpanId;
                        for(size_t ci=edit.cameraKeys.size();ci>0;--ci)
                            if(edit.cameraKeys[ci-1].scope!=0&&edit.cameraKeys[ci-1].lo<hi-1e-4f&&edit.cameraKeys[ci-1].hi>lo+1e-4f)
                                edit.remove_camera_key_at(ci-1);
                        edit.cameraEnabled=true;
                        tlKeyModeContinuous_=false;select_camera(id,t);sync_camera(true);tl_publish_live();
                        tl_toast(zh?"已对齐原片切镜，拖动画面调整":"Shot selected. Drag to adjust.");
                    }else tl_toast(zh?"与已有镜头区间重叠，请先调整区间":"Adjust overlapping clips first.");
                }
            }
            const auto* currentClip=usePoint?nullptr:edit.find_camera_span_at(t);
            const bool exact=usePoint&&cameraIndex>=0;
            auto camera_at=[&](){
                if(exact)return edit.cameraKeys[size_t(cameraIndex)];
                if(currentClip){
                    auto k=tl::camera_key_from_span(*currentClip);k.time=t;return k;
                }
                tl::CameraKey k{};
                k.time=t;
                if(tlCameraMode_==tl::CameraMode::Absolute)
                    k=tl::make_absolute_camera_key(t,stagePose,1.f,tl::Interp::Smooth);
                const auto& keys=edit.cameraKeys;
                if(!usePoint||keys.empty())return k;
                auto endpoints=tl::camera_pair(keys,t);
                if(!endpoints.left)return k;
                const auto& l=*endpoints.left;
                const auto& r=*endpoints.right;
                if(l.mode!=k.mode||r.mode!=k.mode)return k;
                const float u=r.time>l.time?(t-l.time)/(r.time-l.time):0.f;
                auto mix=[&](float x,float y,int axis){return std::lerp(x,y,tl::camera_factor(l,axis,u));};
                k.interp=l.interp;k.pos={mix(l.pos.x,r.pos.x,0),mix(l.pos.y,r.pos.y,1),mix(l.pos.z,r.pos.z,2)};
                k.distance=mix(l.distance,r.distance,3);k.pitch=mix(l.pitch,r.pitch,4);
                k.yaw=l.yaw+std::remainder(r.yaw-l.yaw,360.f)*tl::camera_factor(l,5,u);
                k.roll=mix(l.roll,r.roll,6);k.fov=mix(l.fov,r.fov,7);
                k.blendWeight=std::lerp(l.blendWeight,r.blendWeight,tl::eval_interp_factor(l.interp,u,false));
                return k;
            };
            auto ck=camera_at();
            auto write_camera=[&](uint64_t token=0){write_camera_at(ck,usePoint,token);};
            for(int i=0;i<2;++i){
                if(i)ImGui::SameLine();
                const auto mode=tl::CameraMode(i);
                if(ui::choice(camera_name(mode),ck.mode==mode,{(cw-4)/2,24})&&mode!=ck.mode){
                    tlCameraMode_=mode;
                    ck=mode==tl::CameraMode::Absolute?tl::make_absolute_camera_key(t,stagePose,1.f,ck.interp):
                        tl::make_offset_camera_key(t,tlBaseCamera_,stagePose,1.f,ck.interp);
                    if(exact)ck.ease=edit.cameraKeys[size_t(cameraIndex)].ease;
                    if(exact||currentClip)write_camera();
                }
            }
            ImGui::TextWrapped("%s",ck.mode==tl::CameraMode::Offset?
                (zh?"原曲镜头继续动，在此基础上拉远/移位/调视角":"Keep song motion and adjust framing"):
                (zh?"这段切到你摆的新机位，区间外自动回原曲":"Use your angle for this clip, then return to the song"));
            if(ui::choice(zh?"抓取当前 3D 视角":"Capture 3D view",true,{cw,30}))capture_camera(0,true);
            if(ui::choice(zh?"+ 镜头区间":"+ Clip",false,{cw*.33f,24})){
                if(write_camera_at(ck,false))tlKeyModeContinuous_=false;
            }
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"交还原曲镜头":"Return to song",false,{cw*.39f,24})){
                ck.blendWeight=0;write_camera_at(ck,true);
            }
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"清空镜头":"Clear",false,{cw*.28f-8,24})&&(!edit.cameraKeys.empty()||!edit.cameraSpans.empty())){
                hist.push_before(edit);edit.clear_camera_keys();tl_clear_selection();tl_publish_live();
            }
            if(ui::choice(zh?"+ 镜头关键帧":"+ Camera key",false,{cw,23}))write_camera_at(ck,true);
            if(edit.cameraKeys.size()==1&&!edit.cameraKeys.front().scope&&edit.cameraSpans.empty()&&edit.cameraKeys.front().mode==tl::CameraMode::Absolute&&
                edit.cameraKeys.front().blendWeight>.01f){
                ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(255,202,96,255));
                ImGui::TextWrapped("%s",zh?"当前只有 1 个固定机位点，整曲会停在这个视角；挪红线再抓第 2 个视角即可运镜，或点「交还原曲镜头」/ 改用「区间保持」":
                    "One fixed key holds the whole song. Capture a second angle, return to song or convert to a clip.");
                ImGui::PopStyleColor();
            }
            ImGui::EndDisabled();ImGui::EndChild();
            card("##camera_params");
            ImGui::BeginDisabled(readOnly);
            if(const auto* sp=usePoint?nullptr:edit.find_camera_span_at(t)){
                if(ui::choice(zh?"硬切进出":"Hard cut",sp->hardCut,{106,24}))toggle_cut(*sp);
                camera_fade(*sp);
            }else if(usePoint){
                const char* curves[]{"平滑","线性","硬切","Smooth","Linear","Step"};
                for(int i=0;i<3;++i){
                    if(i)ImGui::SameLine();
                    if(ui::choice(curves[i+(zh?0:3)],ck.interp==tl::Interp(i),{(cw-8)/3,23})){
                        ck.interp=tl::Interp(i);write_camera();
                    }
                }
            }
            if(usePoint&&exact&&ImGui::CollapsingHeader(zh?"到下一点的曲线":"Curve to next key")){
                const char* axes[]={"左右","前后","高度","距离","俯仰","朝向","倾斜","FOV","X","Y","Z","Distance","Pitch","Yaw","Roll","FOV"};
                ImGui::SetNextItemWidth(cw);
                ImGui::Combo("##axis",&tlCurveChannel_,axes+(zh?0:8),8);
                auto& ease=ck.ease[size_t(tlCurveChannel_)];
                const auto origin=ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##bezier",{cw,104});
                auto* graph=ImGui::GetWindowDrawList();
                auto xy=[&](float x,float y){return ImVec2(origin.x+8+(cw-16)*x,origin.y+96-88*y);};
                graph->AddRectFilled(origin,{origin.x+cw,origin.y+104},IM_COL32(19,31,43,255),5);
                for(int j=1;j<4;++j){
                    graph->AddLine(xy(j*.25f,0),xy(j*.25f,1),IM_COL32(46,63,80,255));
                    graph->AddLine(xy(0,j*.25f),xy(1,j*.25f),IM_COL32(46,63,80,255));
                }
                const float gx=std::clamp((io.MousePos.x-origin.x-8)/(cw-16),0.f,1.f);
                const float gy=std::clamp((origin.y+96-io.MousePos.y)/88,0.f,1.f);
                if(!readOnly&&ImGui::IsItemClicked()){
                    auto d=[&](float x,float y){return std::hypot((gx-x)*(cw-16),(gy-y)*88);};
                    tlHandle_=d(ease.x1,ease.y1)<d(ease.x2,ease.y2)?1:2;
                    tlParamToken_=++tlDragSeq_;
                }
                if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,1)){
                    if(tlHandle_==1){ease.x1=(std::min)(gx,ease.x2);ease.y1=gy;}
                    else{ease.x2=(std::max)(gx,ease.x1);ease.y2=gy;}
                    ck.interp=tl::Interp::Smooth;ease.enabled=true;write_camera(tlParamToken_);
                }
                for(int j=1;j<=48;++j){
                    const float x=j/48.f,prev=(j-1)/48.f;
                    graph->AddLine(xy(prev,tl::camera_factor(ck,tlCurveChannel_,prev)),xy(x,tl::camera_factor(ck,tlCurveChannel_,x)),IM_COL32(74,221,235,255),2);
                }
                const auto gold=IM_COL32(255,195,77,255);
                graph->AddLine(xy(0,0),xy(ease.x1,ease.y1),gold);graph->AddLine(xy(1,1),xy(ease.x2,ease.y2),gold);
                graph->AddCircleFilled(xy(ease.x1,ease.y1),5,gold);graph->AddCircleFilled(xy(ease.x2,ease.y2),5,gold);
                if(ui::choice(zh?"重置这条曲线":"Reset curve",false,{cw,22})){
                    ease={};write_camera(++tlDragSeq_);
                }
            }
            if(!ImGui::IsMouseDown(0))tlParamToken_=0;
            auto param=[&](const char* label,float& value,float lo,float hi,float scale=1.f){
                ImGui::PushID(label);
                float val=value*scale;
                ImGui::Text("%s %.1f",label,val);ImGui::SameLine((std::max)(128.f,ImGui::GetCursorPosX()+ImGui::GetItemRectSize().x+6.f));
                if(ui::slider("##param",&val,lo,hi,ImGui::GetContentRegionAvail().x)){
                    if(!tlParamToken_)tlParamToken_=++tlDragSeq_;
                    value=val/scale;write_camera(tlParamToken_);
                }
                ImGui::PopID();
            };
            const bool absolute=ck.mode==tl::CameraMode::Absolute;
            param(absolute?(zh?"拉近 / 拉远":"Distance"):(zh?"推拉远近 (+拉远)":"Dolly (+out)"),ck.distance,
                absolute?tl::kMinCameraAbsDistance:-2000.f,absolute?8000.f:2000.f);
            if(!absolute){
                param(zh?"左右微移":"Right",ck.pos.x,-2000,2000);
                param(zh?"上下高度":"Up",ck.pos.z,-1000,1000);
                param(zh?"前后微移":"Forward",ck.pos.y,-2000,2000);
            }
            param(zh?"广角 / 特写":"HFOV",ck.fov,absolute?16.f:-40.f,absolute?120.f:40.f);
            param(zh?"画面倾斜":"Roll",ck.roll,-45,45);
            if(ui::choice(zh?"倾角归零":"Zero roll",false,{cw,21})){ck.roll=0;write_camera();}
            param(zh?"仰拍 / 俯拍":"Pitch",ck.pitch,-89,89);
            param(absolute?(zh?"环绕角度":"Orbit"):(zh?"左右转角":"Yaw"),ck.yaw,-180,180);
            param(zh?"生效强度 %":"Weight %",ck.blendWeight,0,100,100);
            if(absolute&&ImGui::CollapsingHeader(zh?"高级目标坐标":"Advanced target coordinates")){
                param(zh?"目标点 X":"Target X",ck.pos.x,-2000,2000);
                param(zh?"目标点 Y":"Target Y",ck.pos.y,-2000,2000);
                param(zh?"目标点 Z":"Target Z",ck.pos.z,-1000,1000);
            }
            ImGui::EndDisabled();ImGui::EndChild();
        }else{
        const bool supportsTongue=pv::stage_model_supports_tongue(selModel);
        if(!supportsTongue)tlTongue_=false;
        if(ui::choice(zh?"表情·视线":"Face & gaze",!tlTongue_,{(rightW-22)/2,24})&&tlTongue_){
            tl_clear_selection();tlTongue_=false;
        }
        ImGui::SameLine();ImGui::BeginDisabled(!supportsTongue);
        if(ui::choice(zh?"吐舌":"Tongue",tlTongue_,{(rightW-22)/2,24})&&!tlTongue_){
            tl_clear_selection();tlTongue_=true;tlRevealGroup_=204;
        }
        if(!supportsTongue&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",zh?"当前角色模型暂不支持吐舌":"Tongue unavailable for this model");
        ImGui::EndDisabled();
        if(tlTongue_){
            card("##tongue_controls");
            ImGui::BeginDisabled(readOnly);
            const float tw=ImGui::GetContentRegionAvail().x;
            if(!selActorTrack.faceEnabled&&ui::choice(zh?"启用表情与吐舌":"Enable face & tongue",false,{tw,24})){
                begin_edit();selActorTrack.faceEnabled=true;tl_publish_live();
            }
            std::array<int,5> values{};
            tl::eval_actor_tongue(&edit,sel,t,values);
            const char* views[]{"正面","侧面","滑条","Front","Side","Sliders"};
            for(int i=0;i<3;++i){
                if(i)ImGui::SameLine();
                if(ui::choice(views[i+(zh?0:3)],tongue_view_==i,{(tw-8)/3,23}))tongue_view_=i;
            }
            bool changed=ui::choice(zh?"一键收回 (0)":"Retract (0)",false,{tw*.33f,24});
            if(changed)values={};
            ImGui::SameLine();
            const bool stamp=ui::choice(zh?"+ 吐舌关键帧":"+ Tongue key",false,{tw*.4f,24});
            ImGui::SameLine();
            if(ui::choice(zh?"清吐舌":"Clear",false,{tw*.27f-8,24})&&selActorTrack.has_tongue_keys_or_spans()){
                begin_edit();edit.clear_actor_tongue(sel);tl_clear_selection();tl_publish_live();
            }
            if(tongue_view_!=2)changed|=tongue_canvas(selModel,values,4.f,zh);
            const char* axes[]{"伸出","卷曲","偏斜","拱起","翻卷","Reach","Curl","Side","Arch","Roll"};
            for(int ch=0;ch<5;++ch){
                ImGui::PushID(ch);
                auto& axis=values[size_t(ch)];
                float v=float(axis);
                ImGui::Text("%s %d",axes[ch+(zh?0:5)],axis);ImGui::SameLine(90);
                if(ui::slider("##tongue_axis",&v,ch?-100.f:0.f,100.f,ImGui::GetContentRegionAvail().x)){
                    axis=int(std::lround(v));changed=true;
                }
                ImGui::PopID();
            }
            if(!ImGui::IsMouseDown(0))tlFaceDragToken_=0;
            if((changed||stamp)&&!readOnly){
                if(!tlFaceDragToken_)tlFaceDragToken_=++tlDragSeq_;
                bool anyKeyAtT=false,anySpanAtT=false,activeScopedTongue=false;
                int activeSc=0;float activeLo=0.f,activeHi=0.f;
                for(int ch=0;ch<5;++ch){
                    const auto tp=tl::eval_key_pair(selActorTrack.tongue[size_t(ch)].keys,t);
                    if(tp.left&&tp.left->scope!=0&&!activeScopedTongue){
                        activeScopedTongue=true;activeSc=tp.left->scope;activeLo=tp.left->lo;activeHi=tp.left->hi;
                    }
                    if(key_index(selActorTrack.tongue[size_t(ch)].keys,t)>=0)anyKeyAtT=true;
                    if(edit.find_tongue_span_at(sel,ch,t))anySpanAtT=true;
                }
                const bool key=stamp||tlKeyModeContinuous_||activeScopedTongue||(anyKeyAtT&&!anySpanAtT);
                int sc=0;float slo=0.f,shi=0.f;
                bool scopeOk=true;
                float kt=t;
                if(key){
                    if(activeScopedTongue&&!tlKeyModeContinuous_&&!stamp){
                        sc=activeSc;slo=activeLo;shi=activeHi;
                    }else{
                        int exCh=-1,exIdx=-1;
                        for(int ch=0;ch<5;++ch){
                            const int idx=key_index(selActorTrack.tongue[size_t(ch)].keys,t);
                            if(idx>=0){exCh=ch;exIdx=idx;break;}
                        }
                        const bool hasEx=exCh>=0;
                        scopeOk=resolve_key_scope(t,false,sc,slo,shi,
                            hasEx?selActorTrack.tongue[size_t(exCh)].keys[size_t(exIdx)].scope:-1,
                            hasEx?selActorTrack.tongue[size_t(exCh)].keys[size_t(exIdx)].lo:0.f,
                            hasEx?selActorTrack.tongue[size_t(exCh)].keys[size_t(exIdx)].hi:0.f);
                    }
                    if(scopeOk){
                        for(int ch=0;ch<5;++ch){
                            const int sri=key_index_range(selActorTrack.tongue[size_t(ch)].keys,t,sc,slo,shi);
                            if(sri>=0){kt=selActorTrack.tongue[size_t(ch)].keys[size_t(sri)].time;break;}
                        }
                    }
                }
                if(scopeOk){
                    begin_edit(tlFaceDragToken_);
                    const auto [lo,hi,fade]=interval(t);
                    for(int ch=0;ch<5;++ch){
                        const float val=float(values[size_t(ch)]);
                        if(key){
                            if(sc==0)if(const auto* sp=edit.find_tongue_span_at(sel,ch,kt))edit.remove_tongue_span(sel,ch,sp->id);
                            const int eki=key_index_range(selActorTrack.tongue[size_t(ch)].keys,kt,sc,slo,shi);
                            const auto interp=eki>=0?selActorTrack.tongue[size_t(ch)].keys[size_t(eki)].interp:tl::Interp::Smooth;
                            edit.set_tongue_key(sel,ch,kt,val,interp,sc,slo,shi);
                        }else if(auto* sp=edit.find_tongue_span_at(sel,ch,t)){
                            edit.update_tongue_span_target(sel,ch,sp->id,val);
                            sp->tStart=(std::min)(sp->tStart,t);sp->tEnd=(std::max)(sp->tEnd,t);
                        }else edit.insert_tongue_span_range(sel,ch,lo,(std::min)(t,lo+fade),(std::max)(t,hi-fade),hi,duration,val,true,t);
                    }
                    tl_clear_selection();tlRevealGroup_=204;tlExtraGroup_=204;tlExtraSpan_=!key;
                    const auto* sp=edit.find_tongue_span_at(sel,0,t);
                    tlExtraTime_=!key&&sp?sp->tIn:kt;
                    if(key){tlExtraScope_=sc;tlExtraLo_=slo;tlExtraHi_=shi;}
                    tl_publish_live();
                }
            }
            {
                const bool selTongueKey=tlExtraGroup_==204&&!tlExtraSpan_;
                const float qTime=selTongueKey?tlExtraTime_:t;
                int tCh=-1,tki=-1;
                for(int ch=0;ch<5;++ch){
                    const int idx=selTongueKey
                        ? key_index_range(selActorTrack.tongue[size_t(ch)].keys,qTime,tlExtraScope_,tlExtraLo_,tlExtraHi_)
                        : key_index(selActorTrack.tongue[size_t(ch)].keys,qTime);
                    if(idx>=0){tCh=ch;tki=idx;break;}
                }
                if(tCh>=0&&tki>=0&&tki<int(selActorTrack.tongue[size_t(tCh)].keys.size())){
                    const auto tk=selActorTrack.tongue[size_t(tCh)].keys[size_t(tki)];
                    draw_single_key_curve("tongue_curve",tk.interp,tk.ease,tw,false,[&](tl::Interp ni,tl::KeyEase ne,uint64_t tok){
                        begin_edit(tok);
                        for(int ch=0;ch<5;++ch){
                            auto& ks=selActorTrack.tongue[size_t(ch)].keys;
                            for(size_t ki=0;ki<ks.size();++ki){
                                if(ks[ki].same_range(tk)&&std::abs(ks[ki].time-tk.time)<=tl::kKeyMergeEps){
                                    edit.set_tongue_key_interp(sel,ch,ki,ni);
                                    edit.set_tongue_key_ease(sel,ch,ki,ne);
                                }
                            }
                        }
                        tl_publish_live();
                    });
                }
            }
            ImGui::EndDisabled();ImGui::EndChild();
        }else{
        // Stage 2A: 180-Channel Facial Expression & Gaze Studio (reuses wuwa_live_face::Editor::draw_cast!)
        card("##face_ctrl");
        {
            const float fInner=ImGui::GetContentRegionAvail().x;
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored({.95f,.54f,.60f,1},"%s",zh?"面部表情 · 视线":"Face & Gaze");
            ImGui::SameLine(ImGui::GetCursorStartPos().x+fInner-126.f);
            if(ui::choice(zh?"聚焦面部":"Face cam",false,{68,23}))focus_face();
            ImGui::SameLine(0,4);
            ImGui::BeginDisabled(readOnly);
            if(ui::choice(selActorTrack.faceEnabled?(zh?"开启":"On"):(zh?"关闭":"Off"),selActorTrack.faceEnabled,{54,23})){
                begin_edit();selActorTrack.faceEnabled=!selActorTrack.faceEnabled;tl_publish_live();
            }
            tl_hint(zh?"总开关：临时对比原曲表情与自定义表情":"Toggle custom face edits on/off for this actor");
            const bool anyFaceKey=std::any_of(selActorTrack.face.begin(),selActorTrack.face.end(),
                [](const auto& tr){return !tr.keys.empty();});
            const bool showFaceReturn=tlKeyModeContinuous_||anyFaceKey;
            const bool isOvr=tlFaceMode_==tl::FaceMode::Override;
            const float mw=showFaceReturn?(fInner-8)/3.f:(fInner-4)*.5f;
            if(ui::choice(zh?"叠加原曲":"Additive",!isOvr,{mw,23}))tlFaceMode_=tl::FaceMode::Additive;
            tl_hint(zh?"在原舞曲表情基础上叠加调整（默认，保留原曲眨眼口型）":"Add on top of song face (keeps song blinks & lip-sync)");
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"覆盖原曲":"Override",isOvr,{mw,23}))tlFaceMode_=tl::FaceMode::Override;
            tl_hint(zh?"按覆盖强度替换原曲对应通道；设为 0 可消除原曲微笑等表情":"Replace song channels by alpha; set 0 to silence song expressions");
            if(showFaceReturn){
                ImGui::SameLine(0,4);
                if(ui::choice(zh?"交还原曲":"Return song",false,{mw,23})){
                    const auto token=++tlDragSeq_;
                    int stamped=0;
                    for(int ch=0;ch<tl::kFaceChannels;++ch){
                        if(!selActorTrack.face[size_t(ch)].empty()){
                            write_face_channel_auto(sel,ch,tl::FaceMode::Additive,0.f,1.f,token,true);
                            ++stamped;
                        }
                    }
                    if(stamped>0){hist.end_drag();tl_publish_live();tl_toast(zh?"已在红线处交还原曲表情":"Stamped neutral face keys");}
                    else tl_toast(zh?"当前没有已调表情通道":"No edited face channels yet");
                }
                tl_hint(zh?"在红线处为已调表情打归零关键帧，平滑交还原曲表情":"Stamp neutral zero face keys to smoothly return to song");
            }
            if(isOvr){
                float alphaPct=tlFaceAlpha_*100.f;
                ImGui::Text(zh?"覆盖 %.0f%%":"Alpha %.0f%%",alphaPct);
                ImGui::SameLine(ImGui::GetCursorStartPos().x+74);
                if(ui::slider("##f_alpha",&alphaPct,0.f,100.f,fInner-74.f))tlFaceAlpha_=alphaPct*.01f;
            }
            const float qbw=(fInner-8)/3.f;
            if(ui::choice(zh?"消除原曲":"Zero base",false,{qbw,23})){
                const auto& m=cast->members[size_t(sel)];
                std::array<float,tl::kFaceChannels> baseW{};
                tl::eval_clip_base_face_180(m.clip.get(),m.clipSide,(std::min)(t,m.clip?m.clip->duration():t),player.assistGaze.load(),baseW);
                const auto token=++tlDragSeq_;
                int zeroed=0;
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    if(baseW[size_t(ch)]>0.01f){
                        write_face_channel_auto(sel,ch,tl::FaceMode::Override,0.f,1.f,token,false);
                        ++zeroed;
                    }
                }
                if(zeroed>0){hist.end_drag();tl_publish_live();tl_toast(zh?"已将当前帧原曲活跃表情覆盖归零":"Zeroed active song expression channels");}
                else tl_toast(zh?"当前帧原曲无活跃表情通道":"No active song expression at this frame");
            }
            tl_hint(zh?"一键把当前帧原曲自带的微笑/眨眼等通道覆盖为 0":"Override currently active song face channels to 0");
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"+ 表情关键帧":"+ Face key",false,{qbw,23})){
                const auto token=++tlDragSeq_;
                int keyed=0;
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    const float sv=tl::eval_face_channel_editor_sentinel(selActorTrack.face[size_t(ch)],t);
                    if(sv!=0.f){
                        bool clr=false;tl::FaceMode md{};float val=0.f,al=1.f;
                        tl::convert_editor_face_weight(sv,tlFaceMode_,tlFaceAlpha_,clr,md,val,al);
                        if(!clr){write_face_channel_auto(sel,ch,md,val,al,token,true);++keyed;}
                    }
                }
                if(keyed>0){hist.end_drag();tl_publish_live();tl_toast(zh?"已打表情关键帧":"Face keyframe added");}
                else tl_toast(zh?"请先在下方选一个表情或视线":"Pick an expression or gaze below first");
            }
            tl_hint(zh?"为当前已调通道在红线处打单点关键帧，便于多点渐变":"Stamp current face edits as keyframes at playhead");
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"清当前位置":"Clear at t",false,{qbw,23})){
                const auto token=++tlDragSeq_;
                bool any=false;
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    const auto& fkList=selActorTrack.face[size_t(ch)].keys;
                    if(edit.find_face_span_at(sel,ch,t)||key_index(fkList,t)>=0||(fkList.size()==1&&fkList[0].scope==0)){
                        clear_face_channel_at(sel,ch,token);any=true;
                    }
                }
                if(any){tl_clear_selection();hist.end_drag();tl_publish_live();tl_toast(zh?"已清除当前位置表情编辑，恢复原曲":"Cleared face edits at playhead");}
            }
            tl_hint(zh?"清除当前位置自定义表情，恢复原舞曲表情":"Remove custom face edits at playhead");
            if(showFaceReturn){
                int fCurveCh=-1,fCurveIdx=-1;
                if(tlSelFaceKeyActor_==sel&&tlSelFaceKeyCh_>=0&&tlSelFaceKeyCh_<tl::kFaceChannels&&
                   tlSelFaceKeyIdx_>=0&&tlSelFaceKeyIdx_<int(selActorTrack.face[size_t(tlSelFaceKeyCh_)].keys.size())){
                    fCurveCh=tlSelFaceKeyCh_;fCurveIdx=tlSelFaceKeyIdx_;
                }else{
                    for(int ch=0;ch<tl::kFaceChannels;++ch){
                        const int ki=key_index(selActorTrack.face[size_t(ch)].keys,t);
                        if(ki>=0){fCurveCh=ch;fCurveIdx=ki;break;}
                    }
                }
                if(fCurveCh>=0&&fCurveIdx>=0){
                    const auto fk=selActorTrack.face[size_t(fCurveCh)].keys[size_t(fCurveIdx)];
                    const int fGrp=tl::face_channel_group(fCurveCh);
                    draw_single_key_curve("face_curve",fk.interp,fk.ease,fInner,false,[&](tl::Interp ni,tl::KeyEase ne,uint64_t tok){
                        begin_edit(tok);
                        for(int ch=0;ch<tl::kFaceChannels;++ch){
                            if(tl::face_channel_group(ch)!=fGrp)continue;
                            auto& ks=selActorTrack.face[size_t(ch)].keys;
                            for(size_t ki=0;ki<ks.size();++ki){
                                if(ks[ki].same_range(fk)&&std::abs(ks[ki].time-fk.time)<=tl::kKeyMergeEps){
                                    edit.set_face_key_interp(sel,ch,ki,ni);
                                    edit.set_face_key_ease(sel,ch,ki,ne);
                                }
                            }
                        }
                        tl_publish_live();
                    },true);
                }
            }
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
        ImGui::BeginChild("##face_editor_wrap",{0,0},ImGuiChildFlags_Borders|ImGuiChildFlags_AlwaysUseWindowPadding);
        {
            ImGui::BeginDisabled(readOnly);
            pose::FaceWeights editorW{};
            for(int ch=0;ch<tl::kFaceChannels;++ch)
                editorW[size_t(ch)]=tl::eval_face_channel_editor_sentinel(selActorTrack.face[size_t(ch)],t);
            const pose::FaceWeights prevW=editorW;
            if(!ImGui::IsMouseDown(0))tlFaceDragToken_=0;
            const bool editedFace=tlFaceEditors_[size_t(sel)].draw_cast(zh?0u:1u,sel+1,selModel,0,editorW,true,view.active_portrait_viewport(sel),sel);
            if(view.portraitView.audition)pv::first_frame=true;
            if(editedFace&&!readOnly){
                if(!tlFaceDragToken_)tlFaceDragToken_=++tlDragSeq_;
                auto gaze_group=[&](int first,int last){
                    bool touched=false,animate=tlKeyModeContinuous_;
                    bool groupInherit=false;int gSc=0;float gLo=0.f,gHi=0.f;
                    for(int ch=first;ch<=last;++ch){
                        touched|=editorW[size_t(ch)]!=prevW[size_t(ch)];
                        const auto& fks=selActorTrack.face[size_t(ch)].keys;
                        const auto fp=tl::eval_key_pair(fks,t);
                        if(fp.left&&fp.left->scope!=0){
                            animate=true;
                            if(!tlKeyModeContinuous_&&!groupInherit){
                                groupInherit=true;gSc=fp.left->scope;gLo=fp.left->lo;gHi=fp.left->hi;
                            }
                        }else if(!animate&&key_index(fks,t)>=0&&!edit.find_face_span_at(sel,ch,t)){
                            animate=true;
                        }
                    }
                    if(!touched||!animate)return false;
                    for(int ch=first;ch<=last;++ch){
                        const float value=(std::max)(0.f,editorW[size_t(ch)]);
                        const auto md=value>0?tlFaceMode_:tl::FaceMode::Override;
                        const float al=value>0?tlFaceAlpha_:1.f;
                        if(groupInherit){
                            auto& fks=edit.actors[size_t(sel)].face[size_t(ch)].keys;
                            const int sri=key_index_range(fks,t,gSc,gLo,gHi);
                            const float kt=sri>=0?fks[size_t(sri)].time:t;
                            const auto interp=sri>=0?fks[size_t(sri)].interp:tlDefaultInterp_;
                            begin_edit(tlFaceDragToken_);
                            if(edit.set_face_key(sel,ch,kt,md,value,al,interp,gSc,gLo,gHi)){
                                tlSelFaceSpanId_=0;tlSelFaceKeyActor_=sel;tlSelFaceKeyCh_=ch;
                                tlSelFaceKeyIdx_=key_index_range(fks,kt,gSc,gLo,gHi);
                                tlRevealGroup_=200+tl::face_channel_group(ch);
                            }
                        }else{
                            write_face_channel_auto(sel,ch,md,value,al,tlFaceDragToken_,true);
                        }
                    }
                    return true;
                };
                const bool common=gaze_group(18,21),split=gaze_group(116,123);
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    if((common&&ch>=18&&ch<=21)||(split&&ch>=116&&ch<=123))continue;
                    if(editorW[size_t(ch)]==prevW[size_t(ch)])continue;
                    bool clr=false;tl::FaceMode md{};float val=0.f,al=1.f;
                    tl::convert_editor_face_weight(editorW[size_t(ch)],tlFaceMode_,tlFaceAlpha_,clr,md,val,al);
                    const auto& fks=selActorTrack.face[size_t(ch)].keys;
                    const auto fp=tl::eval_key_pair(fks,t);
                    const bool activeScopedCh=fp.left&&fp.left->scope!=0;
                    const bool keyModeCh=tlKeyModeContinuous_||activeScopedCh||(key_index(fks,t)>=0&&!edit.find_face_span_at(sel,ch,t));
                    if(clr&&!keyModeCh)
                        clear_face_channel_at(sel,ch,tlFaceDragToken_);
                    else write_face_channel_auto(sel,ch,clr?tl::FaceMode::Additive:md,clr?0.f:val,clr?1.f:al,tlFaceDragToken_);
                }
                tl_publish_live();
            }
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
        }
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        ImGui::EndChild();
        if(cam!=submittedCamera||view.visible[sel]!=submittedVisible)pv::first_frame=true;
        if(!ImGui::IsMouseDown(0)&&!ImGui::IsMouseDown(1)&&!ImGui::IsMouseDown(2))hist.end_drag();

        // A grouped clip owns one matching interval per channel. Resolve IDs before mutating tracks.
        const int activeCh=tlPoseTab_==3?tlRootCh_:(selMirrored?tl::mirror_joint_index(tlJoint_):tlJoint_);
        auto matching=[&](int ch,const tl::PoseSpan& ref)->const tl::PoseSpan*{
            if(ch==ref.channel)return &ref;
            const auto& spans=selActorTrack.pose[ch].spans;
            auto it=std::lower_bound(spans.begin(),spans.end(),ref.tIn-.02f,
                [](const auto& s,float time){return s.tIn<time;});
            for(;it!=spans.end()&&it->tIn<=ref.tIn+.02f;++it)
                if(std::abs(it->tOut-ref.tOut)<=.02f)return &*it;
            return nullptr;
        };
        auto selected_span=[&](){
            return tlSelSpanId_&&tlSelSpanActor_==sel?edit.find_span_by_id(sel,tlSelSpanCh_,tlSelSpanId_):nullptr;
        };
        auto selected_key=[&]()->tl::PoseKey*{
            if(tlSelActor_!=sel||tlSelKeyIdx_<0||tlSelCh_<0)return nullptr;
            auto& keys=selActorTrack.pose[tlSelCh_].keys;
            return tlSelKeyIdx_<int(keys.size())?&keys[tlSelKeyIdx_]:nullptr;
        };
        auto fade_in_of=[](const tl::PoseSpan& sp){return (std::max)(0.f,sp.tStart-sp.tIn);};
        auto fade_out_of=[](const tl::PoseSpan& sp){return (std::max)(0.f,sp.tOut-sp.tEnd);};
        enum class ClipOp {Start,End,Slide,Fade,FadeIn,FadeOut,Cut,Delete};
        auto change_clip_io=[&](ClipOp op,float at,float fadeIn,float fadeOut,uint64_t token=0){
            const auto* ref=selected_span();
            if(!ref||readOnly)return;
            uint32_t ids[tl::kNumPoseChannels]{};
            float lo=0,hi=duration,delta=at-ref->tIn;
            const int first=tlSelSpanGroup_,groupEnd=tl_group_end(first);
            for(int ch=first;ch<groupEnd;++ch){
                if(const auto* sp=matching(ch,*ref)){
                    ids[ch]=sp->id;
                    float l=0,r=duration;
                    edit.span_bounds(sel,*sp,l,r);
                    if(op==ClipOp::Slide){
                        if(l>sp->tIn||r<sp->tOut)return;
                        delta=std::clamp(delta,l-sp->tIn,r-sp->tOut);
                    }
                    lo=(std::max)(lo,l);hi=(std::min)(hi,r);
                }
            }
            float from=ref->tIn,to=ref->tOut;
            if(hi<=lo&&op!=ClipOp::Delete)return;
            const float minimum=(std::min)(.05f,hi-lo);
            if(op==ClipOp::Fade&&fadeIn+fadeOut>(to-from)*.9f){
                const float need=(fadeIn+fadeOut)/.9f,center=(from+to)*.5f;
                from=(std::max)(lo,center-need*.5f);to=(std::min)(hi,center+need*.5f);
            }
            if(op==ClipOp::Start||op==ClipOp::End||op==ClipOp::Fade||op==ClipOp::FadeIn||op==ClipOp::FadeOut||op==ClipOp::Cut){
                from=(std::max)(from,lo);
                to=(std::min)(to,hi);
            }
            if(op==ClipOp::Start)from=std::clamp(at,lo,(std::max)(lo,to-minimum));
            if(op==ClipOp::End)to=std::clamp(at,(std::min)(hi,from+minimum),hi);
            if((op==ClipOp::Slide&&delta==0)||(op==ClipOp::Start&&from==ref->tIn)||(op==ClipOp::End&&to==ref->tOut))return;
            begin_edit(token);
            for(int ch=first;ch<groupEnd;++ch)if(ids[ch]){
                if(op==ClipOp::Delete)edit.remove_span(sel,ch,ids[ch]);
                else if(op==ClipOp::Slide)edit.move_span(sel,ch,ids[ch],delta,duration);
                else edit.reshape_span_io(sel,ch,ids[ch],from,to,fadeIn,fadeOut,duration);
            }
            if(op==ClipOp::Delete)tl_clear_selection();
            tl_publish_live();
        };
        auto change_clip=[&](ClipOp op,float at,float fade,uint64_t token=0){
            change_clip_io(op,at,fade,fade,token);
        };
        auto selected_contact=[&]()->tl::ContactLock*{
            auto* c=tlSelContactId_?edit.find_contact(tlSelContactId_):nullptr;
            return (c&&c->sourceActor==sel)?c:nullptr;
        };
        auto matching_face=[&](int ch,const tl::FaceSpan& ref)->const tl::FaceSpan*{
            if(ch==ref.channel)return &ref;
            const auto& spans=selActorTrack.face[size_t(ch)].spans;
            auto it=std::lower_bound(spans.begin(),spans.end(),ref.tIn-.02f,
                [](const auto& s,float time){return s.tIn<time;});
            for(;it!=spans.end()&&it->tIn<=ref.tIn+.02f;++it)
                if(std::abs(it->tOut-ref.tOut)<=.02f)return &*it;
            return nullptr;
        };
        auto selected_face_span=[&](){
            return tlSelFaceSpanId_&&tlSelFaceSpanActor_==sel?edit.find_face_span_by_id(sel,tlSelFaceCh_,tlSelFaceSpanId_):nullptr;
        };
        auto selected_face_key=[&]()->tl::FaceKey*{
            if(tlSelFaceKeyActor_!=sel||tlSelFaceKeyIdx_<0||tlSelFaceKeyCh_<0)return nullptr;
            auto& keys=selActorTrack.face[size_t(tlSelFaceKeyCh_)].keys;
            return tlSelFaceKeyIdx_<int(keys.size())?&keys[size_t(tlSelFaceKeyIdx_)]:nullptr;
        };
        auto face_fade_in_of=[](const tl::FaceSpan& sp){return (std::max)(0.f,sp.tStart-sp.tIn);};
        auto face_fade_out_of=[](const tl::FaceSpan& sp){return (std::max)(0.f,sp.tOut-sp.tEnd);};
        auto change_face_clip_io=[&](ClipOp op,float at,float fadeIn,float fadeOut,uint64_t token=0){
            const auto* ref=selected_face_span();
            if(!ref||readOnly)return;
            uint32_t ids[tl::kFaceChannels]{};
            float lo=0,hi=duration,delta=at-ref->tIn;
            const int fg=tlSelFaceGroup_;
            for(int ch=0;ch<tl::kFaceChannels;++ch){
                if(tl::face_channel_group(ch)!=fg)continue;
                if(const auto* sp=matching_face(ch,*ref)){
                    ids[ch]=sp->id;
                    float l=0,r=duration;
                    edit.face_span_bounds(sel,*sp,l,r);
                    if(op==ClipOp::Slide){
                        if(l>sp->tIn||r<sp->tOut)return;
                        delta=std::clamp(delta,l-sp->tIn,r-sp->tOut);
                    }
                    lo=(std::max)(lo,l);hi=(std::min)(hi,r);
                }
            }
            float from=ref->tIn,to=ref->tOut;
            if(hi<=lo&&op!=ClipOp::Delete)return;
            const float minimum=(std::min)(.05f,hi-lo);
            if(op==ClipOp::Fade&&fadeIn+fadeOut>(to-from)*.9f){
                const float need=(fadeIn+fadeOut)/.9f,center=(from+to)*.5f;
                from=(std::max)(lo,center-need*.5f);to=(std::min)(hi,center+need*.5f);
            }
            if(op==ClipOp::Start||op==ClipOp::End||op==ClipOp::Fade||op==ClipOp::FadeIn||op==ClipOp::FadeOut||op==ClipOp::Cut){
                from=(std::max)(from,lo);to=(std::min)(to,hi);
            }
            if(op==ClipOp::Start)from=std::clamp(at,lo,(std::max)(lo,to-minimum));
            if(op==ClipOp::End)to=std::clamp(at,(std::min)(hi,from+minimum),hi);
            if((op==ClipOp::Slide&&delta==0)||(op==ClipOp::Start&&from==ref->tIn)||(op==ClipOp::End&&to==ref->tOut))return;
            begin_edit(token);
            for(int ch=0;ch<tl::kFaceChannels;++ch)if(ids[ch]){
                if(op==ClipOp::Delete)edit.remove_face_span(sel,ch,ids[ch]);
                else if(op==ClipOp::Slide)edit.move_face_span(sel,ch,ids[ch],delta,duration);
                else edit.reshape_face_span_io(sel,ch,ids[ch],from,to,fadeIn,fadeOut,duration);
            }
            if(op==ClipOp::Delete)tl_clear_selection();
            tl_publish_live();
        };
        auto change_face_clip=[&](ClipOp op,float at,float fade,uint64_t token=0){
            change_face_clip_io(op,at,fade,fade,token);
        };
        auto toggle_face_clip_mode=[&](){
            const auto* ref=selected_face_span();
            if(!ref||readOnly)return;
            const auto nextMode=ref->mode==tl::FaceMode::Override?tl::FaceMode::Additive:tl::FaceMode::Override;
            const int fg=tlSelFaceGroup_;
            uint32_t ids[tl::kFaceChannels]{};
            for(int ch=0;ch<tl::kFaceChannels;++ch){
                if(tl::face_channel_group(ch)!=fg)continue;
                if(const auto* sp=matching_face(ch,*ref))ids[ch]=sp->id;
            }
            begin_edit();
            for(int ch=0;ch<tl::kFaceChannels;++ch)if(ids[ch]){
                if(auto* sp=edit.find_face_span_by_id(sel,ch,ids[ch]))
                    edit.update_face_span_target(sel,ch,sp->id,nextMode,sp->target,nextMode==tl::FaceMode::Override?tlFaceAlpha_:1.f);
            }
            tl_publish_live();
        };
        auto delete_selection=[&](){
            if(auto* c=selected_contact()){
                begin_edit();
                if(tlSelContactKeyIdx_>=0&&tlSelContactKeyIdx_<int(c->keys.size())){
                    edit.remove_contact_key_at(c->id,size_t(tlSelContactKeyIdx_));
                    tlSelContactKeyIdx_=-1;
                }else{
                    edit.remove_contact(c->id);
                    tl_clear_selection();
                }
                tl_publish_live();return;
            }
            if(selected_face_span()){change_face_clip(ClipOp::Delete,0,0);return;}
            if(selected_face_key()){
                begin_edit();edit.remove_face_key_at(sel,tlSelFaceKeyCh_,size_t(tlSelFaceKeyIdx_));tl_clear_selection();tl_publish_live();return;
            }
            if(!selected_span()&&!selected_key()){
                if(const auto* sp=edit.find_span_at(sel,activeCh,t))tl_select_span(sel,activeCh,sp->id);
                else{
                    tlSelActor_=sel;tlSelCh_=activeCh;
                    tlSelKeyIdx_=key_index(selActorTrack.pose[activeCh].keys,t);
                }
            }
            if(selected_span())change_clip(ClipOp::Delete,0,0);
            else if(selected_key()){
                begin_edit();edit.remove_key_at(sel,tlSelCh_,size_t(tlSelKeyIdx_));tl_clear_selection();tl_publish_live();
            }
        };
        auto add_clip=[&](int ch,float at,pose::V3 value,bool convert,int convertIdx=-1){
            bool hadCoveringScoped=false;
            for(const auto& ky:selActorTrack.pose[size_t(ch)].keys)
                if(ky.scope!=0&&ky.covers(at)){hadCoveringScoped=true;break;}
            if(const auto* sp=edit.find_span_at(sel,ch,at)){
                tl_select_span(sel,ch,sp->id);
                if(convert){
                    begin_edit();edit.update_span_target(sel,ch,sp->id,value,at);
                }else if(hadCoveringScoped){
                    begin_edit();
                }else return;
            }else{
                // Insertion can fail in a sub-20ms gap. Preserve both history and the original key.
                const auto before=edit;
                if(!local_clip(sel,ch,at,value)){
                    tl_toast(zh?"空隙太短，无法放入关键帧区间":"Gap too short for a clip");
                    return;
                }
                hist.push_before(before);stamp_authored(sel);
            }
            if(convert){
                const auto& ks=selActorTrack.pose[size_t(ch)].keys;
                if(convertIdx>=0&&convertIdx<int(ks.size())&&ks.size()==1&&ks[size_t(convertIdx)].scope==0)
                    edit.remove_key_at(sel,ch,size_t(convertIdx));
                else if(convertIdx<0&&ks.size()==1&&ks[0].scope==0)edit.remove_key_at(sel,ch,0);
                tlKeyModeContinuous_=false;
            }
            for(size_t ki=selActorTrack.pose[size_t(ch)].keys.size();ki>0;--ki)
                if(selActorTrack.pose[size_t(ch)].keys[ki-1].scope!=0&&selActorTrack.pose[size_t(ch)].keys[ki-1].covers(at))
                    edit.remove_key_at(sel,ch,ki-1);
            tl_publish_live();
        };
        enum class TrackAction { Move, Curve, Toggle, Delete, Fade, Start, End, FadeIn, FadeOut, Cut };
        auto extra_action=[&](TrackAction op,float at=0.f,tl::Interp curve=tl::Interp::Smooth,float fiArg=-1.f,float foArg=-1.f){
            if(readOnly||tlExtraGroup_<0)return;
            const bool moving=op==TrackAction::Move;
            const uint64_t token=(moving||tlExtraDrag_)?tlActiveDragToken_:0;
            if(tlExtraGroup_==300){
                if(tlExtraSpan_){
                    const auto* sp=selected_camera_span();
                    if(!sp)return;
                    if(op==TrackAction::Delete){
                        hist.push_before(edit);edit.remove_camera_span(sp->id);tl_clear_selection();tl_publish_live();
                    }
                    return;
                }
                int idx=key_index_range(edit.cameraKeys,tlExtraTime_,tlExtraScope_,tlExtraLo_,tlExtraHi_);
                if(idx<0)idx=key_index(edit.cameraKeys,tlExtraTime_);
                if(idx<0)return;
                hist.push_before(edit,token);
                const auto i=size_t(idx);
                if(moving){
                    const auto& ckRef=edit.cameraKeys[i];
                    if(ckRef.scope)at=std::clamp(at,ckRef.lo,ckRef.hi);
                    if(!edit.move_camera_key(i,at))return;
                }
                else if(op==TrackAction::Delete)edit.remove_camera_key_at(i);
                else if(op==TrackAction::Curve)edit.set_camera_key_interp(i,curve);
                else if(op==TrackAction::Toggle){
                    const auto& k=edit.cameraKeys[i];
                    const auto target=tl::resolve_camera_key(k,tlBaseCamera_);
                    auto switched=k.mode==tl::CameraMode::Offset?
                        tl::make_absolute_camera_key(k.time,target,k.blendWeight,k.interp):
                        tl::make_offset_camera_key(k.time,tlBaseCamera_,target,k.blendWeight,k.interp);
                    switched.scope=k.scope;switched.lo=k.lo;switched.hi=k.hi;switched.ease=k.ease;
                    edit.set_camera_key(switched);
                }
            }else if(!tlExtraSpan_){
                if(moving&&tlExtraScope_)at=std::clamp(at,tlExtraLo_,tlExtraHi_);
                begin_edit(token);
                for(int ch=0;ch<5;++ch){
                    const int idx=key_index_range(selActorTrack.tongue[size_t(ch)].keys,tlExtraTime_,tlExtraScope_,tlExtraLo_,tlExtraHi_);
                    if(idx<0)continue;
                    if(moving)edit.move_tongue_key(sel,ch,size_t(idx),at);
                    else if(op==TrackAction::Delete)edit.remove_tongue_key_at(sel,ch,size_t(idx));
                    else edit.set_tongue_key_interp(sel,ch,size_t(idx),curve);
                }
            }else{
                float left=0,right=duration,spanLength=0,curIn=0,curOut=0,curFi=0,curFo=0;
                std::array<tl::TongueSpan*,5> spans{};
                for(int ch=0;ch<5;++ch){
                    for(auto& sp:selActorTrack.tongue[size_t(ch)].spans){
                        if(std::abs(sp.tIn-tlExtraTime_)<.0001f){
                            spans[size_t(ch)]=&sp;
                            if(spanLength<=0){
                                spanLength=sp.tOut-sp.tIn;curIn=sp.tIn;curOut=sp.tOut;
                                curFi=(std::max)(0.f,sp.tStart-sp.tIn);curFo=(std::max)(0.f,sp.tOut-sp.tEnd);
                            }
                        }else if(sp.tIn<tlExtraTime_)left=(std::max)(left,sp.tOut);
                        else right=(std::min)(right,sp.tIn);
                    }
                }
                if(spanLength<=0||right-left<.05f)return;
                begin_edit(token);
                const float minLen=(std::min)(.05f,right-left);
                float newIn=curIn,newOut=curOut,newFi=fiArg>=0.f?fiArg:curFi,newFo=foArg>=0.f?foArg:curFo;
                if(moving){
                    const float clamped=std::clamp(at,left,(std::max)(left,right-spanLength));
                    const float delta=clamped-curIn;
                    newIn=curIn+delta;newOut=curOut+delta;
                }else if(op==TrackAction::Start){
                    newIn=std::clamp(at,left,(std::max)(left,curOut-minLen));
                }else if(op==TrackAction::End){
                    newOut=std::clamp(at,(std::min)(right,curIn+minLen),right);
                }else if(op==TrackAction::Fade){
                    newFi=newFo=tlDefaultFade_;
                }else if(op==TrackAction::Cut){
                    const bool isHard=curFi<=1e-3f&&curFo<=1e-3f;
                    newFi=newFo=isHard?(std::max)(.2f,tlDefaultFade_):0.f;
                }
                if(op==TrackAction::Fade&&newFi+newFo>(newOut-newIn)*.9f){
                    const float need=(newFi+newFo)/.9f,center=(newIn+newOut)*.5f;
                    newIn=(std::max)(left,center-need*.5f);newOut=(std::min)(right,center+need*.5f);
                }
                const float maxTot=(newOut-newIn)*.9f;
                if(newFi+newFo>maxTot&&newFi+newFo>1e-6f){
                    const float sc=maxTot/(newFi+newFo);newFi*=sc;newFo*=sc;
                }
                for(auto* sp:spans)if(sp){
                    if(op==TrackAction::Delete)edit.remove_tongue_span(sel,sp->channel,sp->id);
                    else{sp->tIn=newIn;sp->tStart=newIn+newFi;sp->tEnd=newOut-newFo;sp->tOut=newOut;}
                }
                tlExtraTime_=newIn;
            }
            if(moving){tlExtraTime_=at;studio_transport(cast,true,at);}
            if(op==TrackAction::Delete)tl_clear_selection();
            tl_publish_live();
        };
        auto convert_camera=[&](){
            int idx=key_index_range(edit.cameraKeys,tlExtraTime_,tlExtraScope_,tlExtraLo_,tlExtraHi_);
            if(idx<0)idx=key_index(edit.cameraKeys,tlExtraTime_);
            if(idx>=0&&write_camera_at(edit.cameraKeys[size_t(idx)],false,0,true,idx))tlKeyModeContinuous_=false;
        };
        auto convert_tongue=[&](){
            bool foundAny=false;
            for(int ch=0;ch<5;++ch)
                if(key_index_range(selActorTrack.tongue[size_t(ch)].keys,tlExtraTime_,tlExtraScope_,tlExtraLo_,tlExtraHi_)>=0){foundAny=true;break;}
            if(!foundAny)return;
            const auto before=edit;
            const auto [lo,hi,fade]=interval(tlExtraTime_);
            bool ok=true;
            for(int ch=0;ch<5;++ch){
                const int idx=key_index_range(selActorTrack.tongue[size_t(ch)].keys,tlExtraTime_,tlExtraScope_,tlExtraLo_,tlExtraHi_);
                const float val=idx>=0?selActorTrack.tongue[size_t(ch)].keys[size_t(idx)].value
                                      :tl::eval_tongue_channel(selActorTrack.tongue[size_t(ch)],ch,tlExtraTime_);
                if(auto* sp=edit.find_tongue_span_at(sel,ch,tlExtraTime_))
                    edit.update_tongue_span_target(sel,ch,sp->id,val);
                else if(!edit.insert_tongue_span_range(sel,ch,lo,(std::min)(tlExtraTime_,lo+fade),
                        (std::max)(tlExtraTime_,hi-fade),hi,duration,val,true,tlExtraTime_))
                    ok=false;
                const auto& ks=selActorTrack.tongue[size_t(ch)].keys;
                if(idx>=0&&ks.size()==1&&ks[size_t(idx)].scope==0)
                    edit.remove_tongue_key_at(sel,ch,size_t(idx));
                for(size_t ki=selActorTrack.tongue[size_t(ch)].keys.size();ki>0;--ki)
                    if(selActorTrack.tongue[size_t(ch)].keys[ki-1].scope!=0&&selActorTrack.tongue[size_t(ch)].keys[ki-1].covers(tlExtraTime_))
                        edit.remove_tongue_key_at(sel,ch,ki-1);
            }
            if(!ok){edit=before;tl_toast(zh?"空隙太短，无法放入吐舌区间":"Gap too short for a tongue clip");return;}
            hist.push_before(before);stamp_authored(sel);
            tlKeyModeContinuous_=false;
            tlExtraGroup_=204;tlExtraSpan_=true;tlExtraScope_=0;tlExtraLo_=tlExtraHi_=0.f;
            if(const auto* sp=edit.find_tongue_span_at(sel,0,tlExtraTime_))tlExtraTime_=sp->tIn;
            tl_publish_live();
        };
        if(ui::choice(zh?"区间保持":"Span hold",!tlKeyModeContinuous_,{82,24})){
            tlKeyModeContinuous_=false;
            if(tlExtraGroup_==300&&!tlExtraSpan_)tl_clear_selection();
        }
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"连续关键帧":"Auto key",tlKeyModeContinuous_,{92,24}))tlKeyModeContinuous_=true;
        ImGui::SameLine(0,10);
        if(tlKeyModeContinuous_){
            const auto& scopeClip=cast->primaryClip?cast->primaryClip:cast->members[0].clip;
            float sLo=0.f,sHi=0.f;
            const bool hasCut=scopeClip&&scopeClip->shot_bounds(t,sLo,sHi);
            const bool hasAb=b>a+.05f;
            if(tlScope_==1&&hasCut){
                char buf[96]{};std::snprintf(buf,sizeof buf,zh?"当前分镜 %.1f–%.1fs 内打点（范围外还原）":"Keys confined to shot %.1f-%.1fs",sLo,sHi);
                ImGui::TextColored({.49f,.9f,.95f,1},"%s",buf);
            }else if(tlScope_==2&&hasAb){
                char buf[96]{};std::snprintf(buf,sizeof buf,zh?"A-B %.1f–%.1fs 内打点（范围外还原）":"Keys confined to A-B %.1f-%.1fs",a,b);
                ImGui::TextColored({.49f,.9f,.95f,1},"%s",buf);
            }else if(tlScope_==0){
                ImGui::TextColored({1.f,.82f,.42f,1},"%s",zh?"全曲模式：单点会影响整曲，多点或「交还原舞/原曲」可渐变":"Whole song: 1 key holds full song; add 2nd/return key to blend");
            }else{
                ImGui::TextColored({1.f,.64f,.36f,1},"%s",tlScope_==1
                    ?(zh?"本舞无分镜：请先点顶部「设 A」「设 B」框出区间，或选「全曲编辑」":"No cuts: set A/B on top bar or pick Whole")
                    :(zh?"请先点顶部「设 A」「设 B」框出生效区间（范围外还原）":"Set A/B on top bar to isolate keys"));
            }
        }else{
            ui::muted(zh?"拖动生成局部区间，点「入/出」或拖条带上方金点可单独调单端渐变":"Edit to hold a local range; adjust In/Out or drag top gold dots for single-end fades");
        }
        ImGui::BeginDisabled(readOnly);
        if(const auto* cameraClip=selected_camera_span()){
            const auto clip=*cameraClip;
            char from[24],to[24];tl_time(from,clip.tIn);tl_time(to,clip.tOut);
            ImGui::Text(zh?"起 %s → 终 %s":"From %s to %s",from,to);
            const float fi=clip.tStart-clip.tIn,fo=clip.tOut-clip.tEnd;
            if(button(zh?"设起点":"Start",false,62))reshape_camera(clip.id,t,clip.tOut,fi,fo);
            if(button(zh?"设终点":"End",false,62))reshape_camera(clip.id,clip.tIn,t,fi,fo);
            ImGui::SameLine(0,4);camera_fade(clip);
            if(button(zh?"硬切进出":"Hard cut",clip.hardCut,78))toggle_cut(clip);
            if(button(zh?"删除":"Delete",false,54))extra_action(TrackAction::Delete);
        }else if(tlPoseTab_>=5){
            ImGui::BeginDisabled(tlExtraGroup_<0&&!selected_face_span()&&!selected_face_key());
            if(ui::choice(zh?"删除选中":"Delete selected",false,{116,27})){
                if(tlExtraGroup_>=0)extra_action(TrackAction::Delete);
                else if(selected_face_span()||selected_face_key())delete_selection();
            }
            ImGui::EndDisabled();
            if(tlExtraGroup_==300&&!tlExtraSpan_&&button(zh?"转为局部区间":"Convert to clip",false,120))convert_camera();
            if(tlExtraGroup_==204&&!tlExtraSpan_&&button(zh?"转为局部区间":"Convert to clip",false,120))convert_tongue();
        }else if(tlPoseTab_==4){
            if(ui::choice(zh?"+ 接触关键帧":"+ Contact key",true,{116,27})){
                const auto canonLimb=selMirrored?tl::mirror_contact_limb(tlContactLimb_):tlContactLimb_;
                tl::ContactLock* tc=selected_contact();
                if(!tc)if(const auto* atC=edit.find_contact_at(sel,canonLimb,t,false))tc=edit.find_contact(atC->id);
                if(tc&&t>=tc->start-1e-4f&&t<=tc->end+1e-4f){
                    const uint32_t cidNow=tc->id;
                    float es=tc->strength;pose::V3 eo=tc->sourceLocalOffset,et=tc->targetOffset;
                    tl::eval_contact_params(*tc,t,es,eo,et);
                    int exKi=-1;
                    for(int ki=0;ki<int(tc->keys.size());++ki)
                        if(std::abs(tc->keys[size_t(ki)].time-t)<=tl::kKeyMergeEps){exKi=ki;break;}
                    const auto interpUse=exKi>=0?tc->keys[size_t(exKi)].interp:tlDefaultInterp_;
                    const float kt=exKi>=0?tc->keys[size_t(exKi)].time:std::clamp(t,tc->start,tc->end);
                    begin_edit();
                    if(edit.set_contact_key(cidNow,{kt,interpUse,es,eo,et,{}},true)){
                        if(const auto* upd=edit.find_contact(cidNow)){
                            int ski=-1;
                            for(int ki=0;ki<int(upd->keys.size());++ki)
                                if(std::abs(upd->keys[size_t(ki)].time-kt)<=tl::kKeyMergeEps){ski=ki;break;}
                            tl_select_contact(cidNow,upd->sourceLimb,ski);
                        }
                        tl_publish_live();tl_toast(zh?"已打接触锁关键帧":"Contact keyframe added");
                    }
                }else tl_toast(zh?"请先在当前时间段建立或选中接触锁":"Select or create a contact lock at playhead first");
            }
            if(button(zh?"删除":"Delete",false,58))delete_selection();
        }else{
        if(ui::choice(zh?"+ 关键帧区间":"+ Key range",true,{108,27})){
            const auto& tr=selActorTrack.pose[activeCh];
            add_clip(activeCh,t,activeCh<52?pose::angles(tl::eval_joint_channel(tr,t)):
                pose::V3{tl::eval_scalar_channel(tr,t),0,0},false);
        }
        if(button(zh?"+ 关键帧":"+ Key",false,82)){
            const auto token=++tlDragSeq_;
            if(tlPoseTab_==3){
                const int prevRootCh=tlRootCh_;
                pose::V3 posRoot{};float yaw=0;read_visual_root(posRoot,yaw);
                const float vals[]{posRoot.x,posRoot.y,posRoot.z,yaw};
                for(int rch=52;rch<56;++rch)write_visual_root_channel(rch,vals[rch-52],token,true);
                tlRootCh_=prevRootCh;
            }else if(hand){
                const int h0=tlPoseTab_==1?22:37;
                for(int j=h0;j<h0+15;++j)write_visual_joint_deg(j,read_visual_joint_deg(j),token,true,false,true);
                tl_publish_live();
            }else write_visual_joint_deg(tlJoint_,read_visual_joint_deg(tlJoint_),token,true,true,true);
            hist.end_drag();
        }
        if(button(zh?"删除":"Delete",false,58))delete_selection();
        }
        const bool compact=width<1000;
        auto draw_io_fade=[&](float spanLen,float fi,float fo,bool,auto&& onApply){
            const float bw=compact?54.f:62.f;
            const bool isHard=fi<=1e-3f&&fo<=1e-3f;
            for(int side=0;side<2;++side){
                float nfi=fi,nfo=fo;
                float& val=side?nfo:nfi;
                char lbl[32]{};std::snprintf(lbl,sizeof lbl,"%s %.2f",side?(zh?"出":"Out"):(zh?"入":"In"),val);
                if(button(lbl,false,bw,side?3.f:4.f)){
                    const float limit=(std::max)(0.f,.9f*spanLen-(side?nfi:nfo));
                    const float nextPreset=tl_next_fade(val);
                    val=val>=limit-.005f?0.f:(std::min)(limit,nextPreset);
                    if(nextPreset>0.f&&nextPreset<=limit+.001f)tlDefaultFade_=nextPreset;
                    onApply(side?ClipOp::FadeOut:ClipOp::FadeIn,nfi,nfo);
                }
                tl_hint(side?(zh?"单独调整后端渐出时长（0=硬切结束，不改起止）":"Adjust exit fade independently (0 = hard cut)")
                            :(zh?"单独调整前端渐入时长（0=硬切进入，不改起止）":"Adjust entry fade independently (0 = hard cut)"));
            }
            if(button(zh?"硬切":"Cut",isHard,compact?40.f:48.f,3.f)){
                const float nf=isHard?(std::max)(.2f,tlDefaultFade_):0.f;
                onApply(ClipOp::Cut,nf,nf);
            }
            tl_hint(zh?"一键切换两端硬切（0.00s）或恢复默认渐变":"Toggle hard cut (0.00s) vs smooth fade");
        };
        if(const auto* sc=selected_contact()){
            if(tlSelContactKeyIdx_>=0&&tlSelContactKeyIdx_<int(sc->keys.size())){
                const auto cinterp=sc->keys[size_t(tlSelContactKeyIdx_)].interp;
                if(button(cinterp==tl::Interp::Smooth?(zh?"平滑":"Smooth"):
                          cinterp==tl::Interp::Linear?(zh?"线性":"Linear"):(zh?"阶跃":"Step"),false,compact?52.f:68.f)){
                    tlDefaultInterp_=cinterp==tl::Interp::Smooth?tl::Interp::Linear:
                        cinterp==tl::Interp::Linear?tl::Interp::Step:tl::Interp::Smooth;
                    begin_edit();edit.set_contact_key_interp(sc->id,size_t(tlSelContactKeyIdx_),tlDefaultInterp_);tl_publish_live();
                }
            }
            char from[24],to[24];
            tl_time(from,sc->start);tl_time(to,sc->end);
            const uint32_t cid=sc->id;
            ImGui::SameLine(0,8);
            ImGui::Text(zh?"起 %s → 终 %s":"%s → %s",from,to);
            if(button(zh?"设起点":"Set start",false,compact?54.f:(zh?62.f:76.f))){
                const auto before=edit;uint32_t conflict=0;
                const auto rej=edit.reshape_contact(cid,t,sc->end,sc->fadeIn,sc->fadeOut,duration,&conflict);
                if(rej==tl::ContactReject::Ok){hist.push_before(before,0);tl_publish_live();}
                else tl_toast(tl_contact_reject_msg(rej,conflict,zh));
            }
            if(button(zh?"设终点":"Set end",false,compact?54.f:(zh?62.f:72.f))){
                const auto before=edit;uint32_t conflict=0;
                const auto rej=edit.reshape_contact(cid,sc->start,t,sc->fadeIn,sc->fadeOut,duration,&conflict);
                if(rej==tl::ContactReject::Ok){hist.push_before(before,0);tl_publish_live();}
                else tl_toast(tl_contact_reject_msg(rej,conflict,zh));
            }
            draw_io_fade(sc->end-sc->start,sc->fadeIn,sc->fadeOut,false,[&](ClipOp,float nfi,float nfo){
                const auto before=edit;uint32_t conflict=0;
                if(edit.reshape_contact(cid,sc->start,sc->end,nfi,nfo,duration,&conflict)==tl::ContactReject::Ok){
                    hist.push_before(before,0);tl_publish_live();
                }
            });
        }else if(const auto* fsp=selected_face_span()){
            char from[24],to[24];
            tl_time(from,fsp->tIn);tl_time(to,fsp->tOut);
            const float fi=face_fade_in_of(*fsp),fo=face_fade_out_of(*fsp);
            ImGui::SameLine(0,8);
            ImGui::Text(zh?"起 %s → 终 %s":"%s → %s",from,to);
            if(button(zh?"设起点":"Set start",false,compact?54.f:(zh?62.f:76.f)))change_face_clip_io(ClipOp::Start,t,fi,fo);
            if(button(zh?"设终点":"Set end",false,compact?54.f:(zh?62.f:72.f)))change_face_clip_io(ClipOp::End,t,fi,fo);
            draw_io_fade(fsp->tOut-fsp->tIn,fi,fo,true,[&](ClipOp op,float nfi,float nfo){
                change_face_clip_io(op,0,nfi,nfo);
            });
            if(button(fsp->mode==tl::FaceMode::Override?(zh?"覆盖":"Override"):(zh?"叠加":"Additive"),false,compact?48.f:60.f,3.f))
                toggle_face_clip_mode();
        }else if(const auto* fkey=selected_face_key()){
            const auto interp=fkey->interp;
            if(button(interp==tl::Interp::Smooth?(zh?"平滑":"Smooth"):
                      interp==tl::Interp::Linear?(zh?"线性":"Linear"):(zh?"阶跃":"Step"),false,68)){
                tlDefaultInterp_=interp==tl::Interp::Smooth?tl::Interp::Linear:
                    interp==tl::Interp::Linear?tl::Interp::Step:tl::Interp::Smooth;
                begin_edit();edit.set_face_key_interp(sel,tlSelFaceKeyCh_,size_t(tlSelFaceKeyIdx_),tlDefaultInterp_);tl_publish_live();
            }
            if(button(fkey->mode==tl::FaceMode::Override?(zh?"覆盖":"Override"):(zh?"叠加":"Additive"),false,62)){
                const auto nm=fkey->mode==tl::FaceMode::Override?tl::FaceMode::Additive:tl::FaceMode::Override;
                begin_edit();edit.set_face_key_mode(sel,tlSelFaceKeyCh_,size_t(tlSelFaceKeyIdx_),nm,tlFaceAlpha_);tl_publish_live();
            }
            if(button(zh?"转为关键帧区间":"To clip",false,126)){
                const auto before=edit;
                const auto fkeyCopy=*fkey;
                const int fkIdx=tlSelFaceKeyIdx_;
                const int fkCh=tlSelFaceKeyCh_;
                const bool removeGlobal=fkIdx>=0&&fkIdx<int(selActorTrack.face[size_t(fkCh)].keys.size())&&
                    selActorTrack.face[size_t(fkCh)].keys.size()==1&&fkeyCopy.scope==0;
                if(local_face_clip(sel,fkCh,fkeyCopy.time,fkeyCopy.mode,fkeyCopy.value,fkeyCopy.overrideAlpha)){
                    if(removeGlobal)edit.remove_face_key_at(sel,fkCh,size_t(fkIdx));
                    for(size_t ki=selActorTrack.face[size_t(fkCh)].keys.size();ki>0;--ki)
                        if(selActorTrack.face[size_t(fkCh)].keys[ki-1].scope!=0&&selActorTrack.face[size_t(fkCh)].keys[ki-1].covers(fkeyCopy.time))
                            edit.remove_face_key_at(sel,fkCh,ki-1);
                    tlKeyModeContinuous_=false;
                    hist.push_before(before);stamp_authored(sel);tl_publish_live();
                }else tl_toast(zh?"空隙太短，无法放入关键帧区间":"Gap too short for a face clip");
            }
        }else if(const auto* sp=selected_span()){
            char from[24],to[24];
            tl_time(from,sp->tIn);tl_time(to,sp->tOut);
            const float fi=fade_in_of(*sp),fo=fade_out_of(*sp);
            ImGui::SameLine(0,8);
            ImGui::Text(zh?"起 %s → 终 %s":"%s → %s",from,to);
            if(button(zh?"设起点":"Set start",false,compact?54.f:(zh?62.f:76.f)))change_clip_io(ClipOp::Start,t,fi,fo);
            if(button(zh?"设终点":"Set end",false,compact?54.f:(zh?62.f:72.f)))change_clip_io(ClipOp::End,t,fi,fo);
            draw_io_fade(sp->tOut-sp->tIn,fi,fo,true,[&](ClipOp op,float nfi,float nfo){
                change_clip_io(op,0,nfi,nfo);
            });
        }else if(const auto* key=selected_key()){
            const auto interp=key->interp;
            if(button(interp==tl::Interp::Smooth?(zh?"平滑":"Smooth"):
                      interp==tl::Interp::Linear?(zh?"线性":"Linear"):(zh?"阶跃":"Step"),false,72)){
                tlDefaultInterp_=interp==tl::Interp::Smooth?tl::Interp::Linear:
                    interp==tl::Interp::Linear?tl::Interp::Step:tl::Interp::Smooth;
                begin_edit();edit.set_key_interp(sel,tlSelCh_,tlSelKeyIdx_,tlDefaultInterp_);tl_publish_live();
            }
            if(button(zh?"转为关键帧区间":"Convert to clip",false,130))add_clip(tlSelCh_,key->time,key->value,true,tlSelKeyIdx_);
        }else if(tlExtraGroup_==204&&tlExtraSpan_){
            const tl::TongueSpan* tsp=nullptr;
            for(const auto& ttr:selActorTrack.tongue){
                for(const auto& ts:ttr.spans)if(std::abs(ts.tIn-tlExtraTime_)<.0001f){tsp=&ts;break;}
                if(tsp)break;
            }
            if(tsp){
                char from[24],to[24];tl_time(from,tsp->tIn);tl_time(to,tsp->tOut);
                const float fi=(std::max)(0.f,tsp->tStart-tsp->tIn),fo=(std::max)(0.f,tsp->tOut-tsp->tEnd);
                ImGui::SameLine(0,8);
                ImGui::Text(zh?"起 %s → 终 %s":"%s → %s",from,to);
                if(button(zh?"设起点":"Set start",false,compact?54.f:(zh?62.f:76.f)))extra_action(TrackAction::Start,t);
                if(button(zh?"设终点":"Set end",false,compact?54.f:(zh?62.f:72.f)))extra_action(TrackAction::End,t);
                draw_io_fade(tsp->tOut-tsp->tIn,fi,fo,true,[&](ClipOp op,float nfi,float nfo){
                    extra_action(op==ClipOp::Cut?TrackAction::Cut:op==ClipOp::FadeOut?TrackAction::FadeOut:TrackAction::FadeIn,0.f,tl::Interp::Smooth,nfi,nfo);
                });
            }
        }else if(!tlKeyModeContinuous_&&tlPoseTab_!=6){
            char fadeText[40];
            std::snprintf(fadeText,sizeof fadeText,zh?"默认过渡 %.2fs":"Default fade %.2fs",tlDefaultFade_);
            if(button(fadeText,false,150))tlDefaultFade_=tl_next_fade(tlDefaultFade_);
        }
        ImGui::EndDisabled();
        const float zoomW=compact?52.f:106.f;
        auto set_window=[&](float begin,float seconds){
            seconds=std::clamp(seconds,duration/64.f,duration);
            tlZoom_=duration/seconds;
            tlScroll_=duration>seconds?std::clamp(begin/(duration-seconds),0.f,1.f):0.f;
        };
        ImGui::SameLine(left+width-zoomW-166.f);
        ImGui::Text(zh?"缩放 %.1fx":"Zoom %.1fx",tlZoom_);
        if(ImGui::IsItemHovered()&&ImGui::IsMouseDoubleClicked(0))set_window(0,duration);
        ImGui::SameLine(left+width-zoomW-80.f);
        float zoomLog=std::log2(tlZoom_);
        if(ui::slider("##tl_zoom",&zoomLog,0,6,zoomW)){
            const float oldLen=duration/tlZoom_,oldLeft=(duration-oldLen)*tlScroll_;
            const float nextLen=duration/std::exp2(zoomLog);
            const float anchor=t>=oldLeft&&t<=oldLeft+oldLen?(t-oldLeft)/oldLen:.5f;
            set_window(oldLeft+anchor*(oldLen-nextLen),nextLen);
        }
        tl_hint(zh?"滚轮缩放 · 中键平移 · Alt 拖框放大 · 双击倍率复位":"Wheel zoom / MMB pan / Alt drag zoom / double-click ratio reset");
        if(button(zh?"? 教程":"? Help",false,64))ImGui::OpenPopup("##tl_help");
        ImGui::SetNextWindowSizeConstraints({360,0},{zh?540.f:480.f,400});
        tlHelpOpen_=ImGui::BeginPopup("##tl_help");
        if(tlHelpOpen_){
            ImGui::PushTextWrapPos(zh?510.f:450.f);
            ImGui::TextUnformatted(zh?"1. 移红线：拖到穿模或想调整的画面，也可先点「设A」「设B」框出区段。":
                "1. Scrub the red line to the frame you want to fix. Use Set A and Set B to mark a range.");
            ImGui::TextUnformatted(zh?"2. 区间保持：调整姿势、表情或吐舌生成关键帧区间，中间固定保持，两端可调过渡，最长 3 秒。":
                "2. Drag a 3D joint or adjust a hand or stage position. A colored clip appears below.");
            ImGui::TextUnformatted(zh?"3. 定起止并保存：拖左边缘改起点，拖右边缘改终点。两端自动平滑接回原舞蹈，最后点右上角「保存」。":
                "3. Drag the left and right edges to set start and end. The clip fades into the dance. Click Save at top right.");
            ImGui::Separator();
            ImGui::TextUnformatted(zh?"4. 连续关键帧（全轨道通用）：顶部可选「当前分镜 / A-B 区间 / 全曲编辑」；姿势、手势、站位、接触锁、表情、视线、吐舌与镜头均可自由打点并调节贝塞尔曲线，分镜或 A-B 区间外自动回原曲。":
                "4. Auto key (all tracks): choose This shot, A-B range or Whole song at top right; pose, hands, root, contacts, face, tongue and camera all support free keyframes and Bezier curves.");
            ImGui::TextUnformatted(zh?"5. 镜头：开「同步舞台镜」拖画面可跟着原镜微调，抓取会换成新机位。区间外回原曲，连续运镜请抓两个以上机位。":
                "5. Drag in Stage view to follow the song, or capture a fixed angle. Use two or more keys for a camera move.");
            ImGui::PopTextWrapPos();ImGui::EndPopup();
        }
        const float visDur=duration/tlZoom_;
        const float viewStart=(duration-visDur)*tlScroll_,viewEnd=viewStart+visDur;
        const auto start=ImGui::GetCursorScreenPos();
        const float trackX=start.x+104.f,trackW=width-104.f;
        const float timelineH=bottomH-76.f;
        const float rulerH=26.f;
        const float tracksTop=start.y+rulerH;
        const float tracksH=timelineH-rulerH;
        ImGui::InvisibleButton("##stage_ruler",{width,timelineH},
            ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
        const bool tlHovered=ImGui::IsItemHovered()&&io.MousePos.x>=trackX;
        if(tlHovered){
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
            const float wheel=io.MouseWheelH!=0?io.MouseWheelH:io.MouseWheel;
            if(io.KeyShift&&wheel)set_window(viewStart-wheel*visDur*.06f,visDur);
            else if(io.MouseWheel){
                const float anchor=std::clamp((io.MousePos.x-trackX)/trackW,0.f,1.f);
                const float nextLen=std::clamp(visDur*std::pow(1.14f,-io.MouseWheel),duration/64.f,duration);
                set_window(viewStart+anchor*(visDur-nextLen),nextLen);
            }
            if(ImGui::IsMouseClicked(2))tlNav_=4;
            if(io.KeyAlt&&ImGui::IsItemClicked(0)){
                tlNav_=5;tlNavTime_=std::clamp(io.MousePos.x,trackX,trackX+trackW);
            }
        }
        if(tlNav_==4){
            if(ImGui::IsMouseDown(2))set_window(viewStart-io.MouseDelta.x*visDur/trackW,visDur);
            else tlNav_=0;
        }
        auto time_to_x=[&](float sec){return trackX+(sec-viewStart)/visDur*trackW;};
        auto x_to_time=[&](float px){return std::clamp(viewStart+(px-trackX)/trackW*visDur,0.f,duration);};

        // Background + Ruler + A-B loop band
        draw->AddRectFilled(start,{start.x+width,start.y+timelineH},IM_COL32(26,33,44,255));
        draw->AddRectFilled(start,{start.x+width,tracksTop},IM_COL32(34,43,55,255));
        const float loopL=std::clamp(time_to_x(a),trackX,start.x+width);
        const float loopR=std::clamp(time_to_x(b>a?b:duration),trackX,start.x+width);
        if(loopR>loopL)draw->AddRectFilled({loopL,start.y},{loopR,start.y+timelineH},IM_COL32(56,173,165,loop?64:20));
        for(int i=0;i<=10;++i){
            const float tickT=viewStart+visDur*float(i)/10.f;
            const float tx=trackX+trackW*float(i)/10.f;
            draw->AddLine({tx,start.y},{tx,start.y+8},IM_COL32(150,170,198,255));
            char tick[24];tl_time(tick,tickT);
            if(i<10)draw->AddText({tx+2,start.y+9},IM_COL32(190,206,220,255),tick);
        }
        if(a>=viewStart&&a<viewEnd)draw->AddText({loopL==trackX?trackX-12:loopL+2,start.y+1},IM_COL32(120,231,211,255),"A");
        if(loopR>loopL&&(b>a?b:duration)<=viewEnd)draw->AddText({loopR-11.f,start.y-2},IM_COL32(120,231,211,255),"B");

        struct Row {int actor,group,count;};
        Row rows[tl::kMaxActors+40]{};
        int rowCount=0;
        if(tlPoseTab_==6||!edit.cameraKeys.empty()||!edit.cameraSpans.empty())rows[rowCount++]={-1,300,0};
        for(int k=0;k<cast->count;++k){
            auto& header=rows[rowCount++];
            header={k,-1,0};
            for(int g=0;g<56;g=tl_group_end(g)){
                for(int ch=g;ch<tl_group_end(g);++ch)if(!edit.actors[k].pose[ch].empty()){
                    ++header.count;
                    if(k==sel)rows[rowCount++]={k,g,0};
                    break;
                }
            }
            bool limbHas[4]{};
            for(const auto& c:edit.contacts)if(c.sourceActor==k)limbHas[int(c.sourceLimb)]=true;
            for(int li=0;li<4;++li)if(limbHas[li]){
                ++header.count;
                if(k==sel)rows[rowCount++]={k,100+li,0};
            }
            bool faceGrpHas[4]{};
            for(int ch=0;ch<tl::kFaceChannels;++ch)
                if(!edit.actors[size_t(k)].face[size_t(ch)].empty())
                    faceGrpHas[tl::face_channel_group(ch)]=true;
            for(int fg=0;fg<4;++fg)if(faceGrpHas[fg]){
                ++header.count;
                if(k==sel)rows[rowCount++]={k,200+fg,0};
            }
            if(edit.actors[size_t(k)].has_tongue_keys_or_spans()){
                ++header.count;
                if(k==sel)rows[rowCount++]={k,204,0};
            }
            if(k==sel&&!header.count)rows[rowCount++]={k,-2,0};
        }
        constexpr float rowH=26.f;
        const int visibleRows=int(tracksH/rowH);
        const int maxRow=(std::max)(0,rowCount-visibleRows);
        if(tlRevealGroup_>=0){
            for(int i=0;i<rowCount;++i)if(rows[i].group==tlRevealGroup_)
                tlFirstRow_=std::clamp(tlFirstRow_,i-visibleRows+1,i);
            tlRevealGroup_=-1;
        }
        const bool hovered=ImGui::IsItemHovered();
        const float mx=io.MousePos.x,my=io.MousePos.y;
        const bool pressed=tlNav_==0&&ImGui::IsItemClicked(0),context=ImGui::IsItemClicked(1);
        if(hovered&&mx<trackX&&maxRow&&!io.KeyCtrl){
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
            if(io.MouseWheel)tlFirstRow_+=io.MouseWheel<0?1:-1;
        }
        tlFirstRow_=std::clamp(tlFirstRow_,0,maxRow);
        constexpr ImU32 bright=IM_COL32(255,237,155,255),ink=IM_COL32(224,237,245,255);
        draw->AddText({start.x+10,start.y+5},ui::accent_col(),now);
        int hitActor=-1,hitCh=-1,hitKey=-1,hitMode=0,hitContactMode=0,hitContactKey=-1,hitFaceCh=-1,hitFaceKey=-1,hitFaceMode=0;
        float bestKey=8.f,bestEdge=6.01f;
        const tl::PoseSpan* hitSpan=nullptr;
        const tl::ContactLock* hitContact=nullptr;
        const tl::FaceSpan* hitFaceSpan=nullptr;
        const auto* highlighted=selected_span();
        const auto* highlightedKey=selected_key();
        const auto* highlightedFaceSpan=selected_face_span();
        const auto* highlightedFaceKey=selected_face_key();
        const float rightX=start.x+width;
        int extraHit=-1,extraScope=0,bestExtraScope=-1,bestFaceScope=-1,bestPoseScope=-1;
        bool spanHit=false;
        const tl::CameraSpan* cameraHit=nullptr;
        int cameraEdge=0;
        float extraAt=-1.f,extraLo=0.f,extraHi=0.f;
        struct ScopeBand{int sc;float lo,hi;};
        auto draw_scope_bands=[&](const auto& keys,float rowYPos,ImU32 bandCol,ScopeBand* seen,int& n){
            for(const auto& ky:keys){
                if(!ky.scope||ky.hi<=ky.lo)continue;
                bool dup=false;
                for(int bi=0;bi<n;++bi)if(seen[bi].sc==ky.scope&&std::abs(seen[bi].lo-ky.lo)<1e-4f&&std::abs(seen[bi].hi-ky.hi)<1e-4f){dup=true;break;}
                if(dup||n>=16)continue;
                seen[n++]={ky.scope,ky.lo,ky.hi};
                const float x0=time_to_x(ky.lo),x1=time_to_x(ky.hi);
                if(x1<trackX||x0>rightX)continue;
                draw->AddRectFilled({x0,rowYPos+9},{x1,rowYPos+17},(bandCol&0x00ffffffu)|0x34000000u,2);
                draw->AddLine({x0,rowYPos+5},{x0,rowYPos+21},(bandCol&0x00ffffffu)|0xaa000000u,1.5f);
                draw->AddLine({x1,rowYPos+5},{x1,rowYPos+21},(bandCol&0x00ffffffu)|0xaa000000u,1.5f);
            }
        };
        for(int i=0;i<visibleRows&&i+tlFirstRow_<rowCount;++i){
            const auto [k,g,count]=rows[i+tlFirstRow_];
            const float y=tracksTop+i*rowH,mid=y+13;
            const bool over=hovered&&my>=y&&my<y+rowH;
            draw->AddLine({start.x,y},{rightX,y},IM_COL32(71,88,104,120));
            if(g==-2){
                draw->AddText({start.x+14,y+5},IM_COL32(174,192,208,255),zh?
                    "还没有关键帧：拖红线到想修改的画面，调整姿势、表情或同步舞台镜，即可自动生成关键帧":
                    "No edits yet: scrub to a frame and drag joints in 3D to auto-create a local clip.");
                continue;
            }
            if(g==-1){
                draw->AddRectFilled({start.x,y},{rightX,y+25},IM_COL32(48,61,77,210));
                if(k==sel)draw->AddRectFilled({start.x,y+3},{start.x+3,y+23},ui::accent_col());
                char actorText[40];
                std::snprintf(actorText,sizeof actorText,zh?"演员 %d":"Actor %d",cast->members[k].displayNumber);
                draw->AddText({start.x+10,y+5},ink,actorText);
                if(k!=sel&&count){
                    std::snprintf(actorText,sizeof actorText,zh?"%d 项":"%d edits",count);
                    draw->AddText({trackX+6,y+5},ui::accent_col(),actorText);
                }
                if(over&&mx<trackX)hitActor=k;
                continue;
            }
            if(g==300||g==204){
                const bool cameraRow=g==300;
                const ImU32 tint=cameraRow?IM_COL32(107,202,255,255):IM_COL32(255,170,170,255);
                if(over||tlExtraGroup_==g)draw->AddRectFilled({start.x,y},{rightX,y+25},IM_COL32(70,101,124,80));
                draw->AddText({start.x+8,y+5},tint,cameraRow?(zh?"舞台镜头":"Camera"):(zh?"表情·吐舌":"Tongue"));
                if(over)extraHit=g;
                draw->PushClipRect({trackX,y},{rightX,y+25},true);
                if(cameraRow)for(const auto& sp:edit.cameraSpans){
                    const float x0=time_to_x(sp.tIn),x1=time_to_x(sp.tOut);
                    const float xs=time_to_x(sp.tStart),xe=time_to_x(sp.tEnd);
                    const ImU32 color=sp.mode==tl::CameraMode::Offset?tint:IM_COL32(255,185,75,255);
                    draw->AddRectFilled({x0,y+5},{x1,y+21},(color&0x00ffffffu)|0x55000000u,3);
                    draw->AddRectFilled({xs,y+5},{xe,y+21},color,2);
                    if(sp.hardCut){
                        for(float x:{xs,xe})draw->AddLine({x,y+3},{x,y+23},IM_COL32_WHITE,2);
                        if(xe-xs>36)draw->AddText({xs+4,y+5},IM_COL32(39,40,46,255),zh?"硬切":"Cut");
                    }else{
                        draw->AddTriangleFilled({x0,y+21},{xs,y+5},{xs,y+21},color);
                        draw->AddTriangleFilled({xe,y+21},{xe,y+5},{x1,y+21},color);
                        for(float x:{xs,xe})draw->AddCircleFilled({x,y+5},4,IM_COL32(255,200,90,255));
                    }
                    if(tlCameraSpanId_==sp.id)draw->AddRect({x0,y+4},{x1,y+22},bright,3,0,2);
                    if(over&&mx>=trackX&&mx>=x0-4&&mx<=x1+4){
                        const float dl=std::abs(mx-x0),dr=std::abs(mx-x1);
                        cameraEdge=(std::min)(dl,dr)<=6?(dl<dr?1:2):3;
                        if(!sp.hardCut&&my<y+11){
                            if(std::abs(mx-xs)<6)cameraEdge=4;
                            else if(std::abs(mx-xe)<6)cameraEdge=5;
                        }
                        cameraHit=&sp;extraAt=sp.tIn;spanHit=true;
                    }
                }
                if(!cameraRow)for(const auto& sp:selActorTrack.tongue[0].spans){
                    const float x0=time_to_x(sp.tIn),x1=time_to_x(sp.tOut);
                    const float xs=time_to_x(sp.tStart),xe=time_to_x(sp.tEnd);
                    draw->AddRectFilled({x0,y+5},{x1,y+21},IM_COL32(159,85,98,255),4);
                    draw->AddRectFilled({xs,y+5},{xe,y+21},tint,3);
                    draw->AddTriangleFilled({x0,y+21},{xs,y+5},{xs,y+21},tint);
                    draw->AddTriangleFilled({xe,y+21},{xe,y+5},{x1,y+21},tint);
                    for(float x:{xs,xe})draw->AddCircleFilled({x,y+5},3.5f,IM_COL32(255,200,90,255));
                    if(tlExtraGroup_==204&&tlExtraSpan_&&std::abs(tlExtraTime_-sp.tIn)<.0001f)
                        draw->AddRect({x0,y+4},{x1,y+22},bright,4);
                    if(over&&mx>=trackX&&mx>=x0-4&&mx<=x1+4){
                        const float dl=std::abs(mx-x0),dr=std::abs(mx-x1);
                        cameraEdge=(std::min)(dl,dr)<=6?(dl<dr?1:2):3;
                        if(my<y+11){
                            if(std::abs(mx-xs)<6)cameraEdge=4;
                            else if(std::abs(mx-xe)<6)cameraEdge=5;
                        }
                        extraAt=sp.tIn;spanHit=true;
                        ImGui::SetMouseCursor(cameraEdge==3?ImGuiMouseCursor_ResizeAll:ImGuiMouseCursor_ResizeEW);
                        ImGui::SetTooltip(zh?"吐舌 · %.2fs → %.2fs · 入 %.2fs / 出 %.2fs":"Tongue · %.2fs to %.2fs · In %.2fs / Out %.2fs",
                            sp.tIn,sp.tOut,sp.tStart-sp.tIn,sp.tOut-sp.tEnd);
                    }
                }
                {
                    ScopeBand rowBands[16]{};int rowBandN=0;
                    if(cameraRow)draw_scope_bands(edit.cameraKeys,y,tint,rowBands,rowBandN);
                    else for(const auto& tr:selActorTrack.tongue)if(!tr.keys.empty())draw_scope_bands(tr.keys,y,tint,rowBands,rowBandN);
                }
                auto diamond=[&](float sec,tl::Interp curve,bool hasEase,int scopeVal,float slo,float shi,const tl::CameraKey* ck){
                    const float x=time_to_x(sec);
                    const bool absolute=ck&&ck->mode==tl::CameraMode::Absolute;
                    const ImU32 color=absolute?IM_COL32(255,185,75,255):tint;
                    const ImVec2 pts[]{{x,mid-7},{x+7,mid},{x,mid+7},{x-7,mid}};
                    if(!ck||absolute)draw->AddConvexPolyFilled(pts,4,color);
                    const bool isSelExtra=tlExtraGroup_==g&&!tlExtraSpan_&&std::abs(sec-tlExtraTime_)<=tl::kKeyMergeEps&&
                        tlExtraScope_==scopeVal&&tlExtraLo_==slo&&tlExtraHi_==shi;
                    draw->AddQuad(pts[0],pts[1],pts[2],pts[3],isSelExtra?bright:color,2);
                    if(hasEase)draw->AddCircleFilled({x,mid},2.2f,IM_COL32(255,237,155,255));
                    if(curve==tl::Interp::Step)draw->AddLine({x+9,mid-8},{x+9,mid+8},color,2);
                    const float dist=std::abs(mx-x);
                    if(over&&mx>=trackX&&dist<=8.f&&(dist<bestKey-0.5f||(dist<=bestKey+0.5f&&(scopeVal>bestExtraScope||(scopeVal==bestExtraScope&&dist<bestKey))))){
                        bestKey=dist;bestExtraScope=scopeVal;extraAt=sec;extraScope=scopeVal;extraLo=slo;extraHi=shi;spanHit=false;
                        const char* scTag=scopeVal==1?(zh?"分镜":"Shot"):scopeVal==2?"A-B":(zh?"全曲":"Whole");
                        if(ck){
                            if(scopeVal)ImGui::SetTooltip("%.3fs · %s · %s [%.2f–%.2fs] · FOV %.1f° · %.0f%%",sec,
                                camera_name(ck->mode),scTag,slo,shi,ck->fov,100*ck->blendWeight);
                            else ImGui::SetTooltip("%.3fs · %s · FOV %.1f° · %.0f%%",sec,
                                camera_name(ck->mode),ck->fov,100*ck->blendWeight);
                        }else{
                            if(scopeVal)ImGui::SetTooltip("%.3fs · %s · %s [%.2f–%.2fs]",sec,zh?"吐舌关键帧":"Tongue key",scTag,slo,shi);
                            else ImGui::SetTooltip("%.3fs · %s",sec,zh?"吐舌关键帧":"Tongue key");
                        }
                    }
                };
                if(cameraRow)for(const auto& ck:edit.cameraKeys){
                    const bool anyE=std::any_of(ck.ease.begin(),ck.ease.end(),[](const auto& e){return e.enabled;});
                    diamond(ck.time,ck.interp,anyE,ck.scope,ck.lo,ck.hi,&ck);
                }else for(const auto& tr:selActorTrack.tongue)for(const auto& key:tr.keys)
                    diamond(key.time,key.interp,key.ease.enabled,key.scope,key.lo,key.hi,nullptr);
                if(cameraRow&&cameraHit&&spanHit){
                    const auto& sp=*cameraHit;
                    ImGui::SetMouseCursor(cameraEdge==3?ImGuiMouseCursor_ResizeAll:ImGuiMouseCursor_ResizeEW);
                    ImGui::SetTooltip(zh?"%s · %.2fs → %.2fs · 过渡 %.2fs / %.2fs":"%s · %.2fs to %.2fs · Fade %.2fs / %.2fs",
                        camera_name(sp.mode),sp.hardCut?sp.tStart:sp.tIn,sp.hardCut?sp.tEnd:sp.tOut,
                        sp.hardCut?0.f:sp.tStart-sp.tIn,sp.hardCut?0.f:sp.tOut-sp.tEnd);
                }
                draw->PopClipRect();continue;
            }
            if(g>=200){
                const int fg=g-200;
                const ImU32 color=selActorTrack.faceEnabled?IM_COL32(242,138,152,255):IM_COL32(138,144,154,175);
                if(over||(tlPoseTab_==5&&tlSelFaceGroup_==fg&&(tlSelFaceSpanId_||tlSelFaceKeyIdx_>=0)))
                    draw->AddRectFilled({start.x,y},{trackX,y+25},IM_COL32(84,54,62,180));
                draw->AddText({start.x+12,y+5},color,tl_face_group_label(fg,zh));
                int firstFCh=-1,fKeyCount=0,fGlobalCount=0;
                float fFirstTime=duration,fLastTime=0;
                bool fHasSpans=false;
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    if(tl::face_channel_group(ch)!=fg)continue;
                    const auto& tr=selActorTrack.face[size_t(ch)];
                    if(!tr.empty()&&firstFCh<0)firstFCh=ch;
                    fHasSpans|=!tr.spans.empty();
                    if(tr.keys.empty())continue;
                    fKeyCount+=int(tr.keys.size());
                    for(const auto& fk:tr.keys)if(!fk.scope){
                        ++fGlobalCount;
                        fFirstTime=(std::min)(fFirstTime,fk.time);
                        fLastTime=(std::max)(fLastTime,fk.time);
                    }
                }
                if(over&&mx<trackX)hitFaceCh=firstFCh;
                draw->PushClipRect({trackX,y},{rightX,y+rowH},true);
                {
                    ScopeBand rowBands[16]{};int rowBandN=0;
                    for(int ch=0;ch<tl::kFaceChannels;++ch)
                        if(tl::face_channel_group(ch)==fg&&!selActorTrack.face[size_t(ch)].keys.empty())
                            draw_scope_bands(selActorTrack.face[size_t(ch)].keys,y,color,rowBands,rowBandN);
                }
                const bool fIso=fKeyCount==1&&fGlobalCount==1&&!fHasSpans;
                if(fIso){
                    for(float x=trackX;x<rightX;x+=18)
                        draw->AddLine({x,mid},{x+10,mid},color&IM_COL32(255,255,255,100));
                }else if(fGlobalCount>1)
                    draw->AddLine({time_to_x(fFirstTime),mid},{time_to_x(fLastTime),mid},color,2);
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    if(tl::face_channel_group(ch)!=fg)continue;
                    const auto& spans=selActorTrack.face[size_t(ch)].spans;
                    auto it=std::lower_bound(spans.begin(),spans.end(),viewStart,
                        [](const auto& sp,float at){return sp.tOut<at;});
                    for(;it!=spans.end()&&it->tIn<=viewEnd;++it){
                        const auto& sp=*it;
                        bool dup=false;
                        for(int prev=0;prev<ch;++prev)
                            if(tl::face_channel_group(prev)==fg&&matching_face(prev,sp)){dup=true;break;}
                        if(dup)continue;
                        const float x0=time_to_x(sp.tIn),x1=time_to_x(sp.tOut);
                        const float xs=time_to_x(sp.tStart),xe=time_to_x(sp.tEnd);
                        const float dl=std::abs(mx-x0),dr=std::abs(mx-x1),distance=(std::min)(dl,dr);
                        const bool hot=over&&tlHovered&&mx>=x0-6&&mx<=x1+6;
                        if(hot&&(distance<bestEdge||!hitFaceSpan)){
                            hitFaceSpan=&sp;hitFaceMode=distance<=6?(dl<=dr?1:2):3;
                            if(my<y+11){
                                if(std::abs(mx-xs)<6)hitFaceMode=4;
                                else if(std::abs(mx-xe)<6)hitFaceMode=5;
                            }
                            bestEdge=(std::min)(bestEdge,distance);
                        }
                        const bool selected=highlightedFaceSpan&&tlSelFaceGroup_==fg&&matching_face(ch,*highlightedFaceSpan)==&sp;
                        const ImU32 grip=hot||selected?bright:ink;
                        draw->AddRectFilled({x0,y+3},{x1,y+23},color&IM_COL32(255,255,255,76));
                        draw->AddRectFilled({xs,y+3},{xe,y+23},color);
                        draw->AddTriangleFilled({x0,y+22},{xs,y+4},{xs,y+22},color);
                        draw->AddTriangleFilled({xe,y+22},{xe,y+4},{x1,y+22},color);
                        for(float x:{x0,x1})draw->AddRectFilled({x-1.5f,y+3},{x+1.5f,y+23},grip);
                        for(float x:{xs,xe})draw->AddCircleFilled({x,y+5},3.5f,IM_COL32(255,200,90,255));
                        if(selected)draw->AddRect({x0,y+2},{x1,y+24},bright);
                        const float l=(std::max)(trackX,x0),r=(std::min)(rightX,x1);
                        if(r-l>=36){
                            char title[64]{};
                            const char* mTag=sp.mode==tl::FaceMode::Override?(zh?"覆盖":"OVR"):(zh?"叠加":"ADD");
                            std::snprintf(title,sizeof title,"%s · %.1fs",mTag,sp.tOut-sp.tIn);
                            if(r-l<68||ImGui::CalcTextSize(title).x>r-l-6)
                                std::snprintf(title,sizeof title,"%.1fs",sp.tOut-sp.tIn);
                            const float tw=ImGui::CalcTextSize(title).x;
                            if(tw<=r-l-4)draw->AddText({(l+r-tw)*.5f,y+5},IM_COL32(34,16,20,255),title);
                        }
                    }
                }
                for(int ch=0;ch<tl::kFaceChannels;++ch){
                    if(tl::face_channel_group(ch)!=fg)continue;
                    const auto& keys=selActorTrack.face[size_t(ch)].keys;
                    auto it=std::lower_bound(keys.begin(),keys.end(),viewStart,[](const auto& key,float at){return key.time<at;});
                    for(;it!=keys.end()&&it->time<=viewEnd;++it){
                        const float x=time_to_x(it->time),dist=std::abs(mx-x);
                        const bool chosen=highlightedFaceKey==&*it;
                        constexpr float rad=5.5f;
                        draw->AddQuadFilled({x,mid-rad},{x+rad,mid},{x,mid+rad},{x-rad,mid},chosen?bright:color);
                        draw->AddQuad({x,mid-rad},{x+rad,mid},{x,mid+rad},{x-rad,mid},IM_COL32(34,16,20,255));
                        if(it->ease.enabled)draw->AddCircleFilled({x,mid},2.f,IM_COL32(255,237,155,255));
                        if(it->interp==tl::Interp::Step)draw->AddLine({x+8,mid-7},{x+8,mid+7},color,1.8f);
                        if(over&&tlHovered&&std::abs(my-mid)<=8&&dist<=8.f&&(dist<bestKey-0.5f||(dist<=bestKey+0.5f&&(it->scope>bestFaceScope||(it->scope==bestFaceScope&&dist<bestKey))))){
                            bestKey=dist;bestFaceScope=it->scope;hitFaceCh=ch;hitFaceKey=int(it-keys.begin());
                            if(it->scope)ImGui::SetTooltip("%s · %s · %s %.0f%% · %s [%.2f–%.2fs]",
                                pose::expressions[size_t(ch)],mmd_time(it->time).c_str(),
                                it->mode==tl::FaceMode::Override?(zh?"覆盖":"OVR"):(zh?"叠加":"ADD"),
                                it->value*100.f,it->scope==1?(zh?"分镜":"Shot"):"A-B",it->lo,it->hi);
                            else ImGui::SetTooltip("%s · %s · %s %.0f%%",
                                pose::expressions[size_t(ch)],mmd_time(it->time).c_str(),
                                it->mode==tl::FaceMode::Override?(zh?"覆盖":"OVR"):(zh?"叠加":"ADD"),
                                it->value*100.f);
                        }
                    }
                }
                draw->PopClipRect();
                continue;
            }
            if(g>=100){
                const auto canonLimb=static_cast<tl::ContactLimb>(g-100);
                const auto visLimb=selMirrored?tl::mirror_contact_limb(canonLimb):canonLimb;
                const ImU32 color=IM_COL32(206,126,232,255);
                char rowLbl[48]{};
                std::snprintf(rowLbl,sizeof rowLbl,zh?"锁·%s":"Lock %s",tl_limb_label(visLimb,zh));
                if(over||(tlSelContactId_&&edit.find_contact(tlSelContactId_)&&edit.find_contact(tlSelContactId_)->sourceActor==sel&&int(edit.find_contact(tlSelContactId_)->sourceLimb)==g-100))
                    draw->AddRectFilled({start.x,y},{trackX,y+25},IM_COL32(72,54,84,180));
                draw->AddText({start.x+12,y+5},color,rowLbl);
                draw->PushClipRect({trackX,y},{rightX,y+rowH},true);
                for(const auto& c:edit.contacts){
                    if(c.sourceActor!=sel||c.sourceLimb!=canonLimb)continue;
                    if(c.end<viewStart||c.start>viewEnd)continue;
                    const float spanLen=c.end-c.start;
                    float fi=c.fadeIn,fo=c.fadeOut;
                    if(fi+fo>spanLen&&fi+fo>1e-5f){const float sc=spanLen/(fi+fo);fi*=sc;fo*=sc;}
                    const float x0=time_to_x(c.start),x1=time_to_x(c.end);
                    const float xs=time_to_x(c.start+fi),xe=time_to_x(c.end-fo);
                    const float dl=std::abs(mx-x0),dr=std::abs(mx-x1),distance=(std::min)(dl,dr);
                    const bool hot=over&&tlHovered&&mx>=x0-6&&mx<=x1+6;
                    if(hot&&(distance<bestEdge||!hitContact)){
                        hitContact=&c;hitContactMode=distance<=6?(dl<=dr?1:2):3;
                        if(my<y+11){
                            if(std::abs(mx-xs)<6)hitContactMode=4;
                            else if(std::abs(mx-xe)<6)hitContactMode=5;
                        }
                        bestEdge=(std::min)(bestEdge,distance);
                        ImGui::SetMouseCursor(hitContactMode==3?ImGuiMouseCursor_ResizeAll:ImGuiMouseCursor_ResizeEW);
                    }
                    const auto* d=find_contact_diag(c.id);
                    const bool badNative=d&&d->status==tl::ContactStatus::NativeTargetUnsupported;
                    const bool unreach=d&&d->status==tl::ContactStatus::Unreachable;
                    const ImU32 barCol=badNative?IM_COL32(228,136,78,220):
                                       unreach?IM_COL32(236,104,92,235):
                                       !c.enabled?IM_COL32(120,132,146,160):color;
                    const bool isSelC=(c.id==tlSelContactId_);
                    const ImU32 grip=hot||isSelC?bright:ink;
                    draw->AddRectFilled({x0,y+3},{x1,y+23},barCol&IM_COL32(255,255,255,76));
                    draw->AddRectFilled({xs,y+3},{xe,y+23},barCol);
                    draw->AddTriangleFilled({x0,y+22},{xs,y+4},{xs,y+22},barCol);
                    draw->AddTriangleFilled({xe,y+22},{xe,y+4},{x1,y+22},barCol);
                    for(float x:{x0,x1})draw->AddRectFilled({x-1.5f,y+3},{x+1.5f,y+23},grip);
                    for(float x:{xs,xe})draw->AddCircleFilled({x,y+5},3.5f,IM_COL32(255,200,90,255));
                    if(isSelC)draw->AddRect({x0,y+2},{x1,y+24},bright);
                    const float l=(std::max)(trackX,x0),r=(std::min)(rightX,x1);
                    if(r-l>=36){
                        char title[96]{};
                        if(badNative)std::snprintf(title,sizeof title,zh?"需切XPBD":"XPBD req");
                        else if(!c.enabled)std::snprintf(title,sizeof title,zh?"已静音 · %.1fs":"Muted %.1fs",spanLen);
                        else if(c.targetType==tl::ContactTargetType::StagePoint)
                            std::snprintf(title,sizeof title,zh?"定脚 · %.1fs":"Plant %.1fs",spanLen);
                        else{
                            const bool tMir=c.targetActor>=0&&c.targetActor<cast->count&&player.mirror[size_t(c.targetActor)].load();
                            const auto va=tMir?tl::mirror_contact_anchor(c.targetAnchor):c.targetAnchor;
                            const int dn=(c.targetActor>=0&&c.targetActor<cast->count)?cast->members[size_t(c.targetActor)].displayNumber:c.targetActor+1;
                            std::snprintf(title,sizeof title,zh?"→#%d%s · %.1fs":"→#%d %s %.1fs",dn,tl_anchor_label(va,zh),spanLen);
                        }
                        if(r-l<68||ImGui::CalcTextSize(title).x>r-l-6)
                            std::snprintf(title,sizeof title,"%.1fs",spanLen);
                        const float tw=ImGui::CalcTextSize(title).x;
                        if(tw<=r-l-4)draw->AddText({(l+r-tw)*.5f,y+5},IM_COL32(22,16,32,255),title);
                    }
                    for(int ki=0;ki<int(c.keys.size());++ki){
                        const auto& cky=c.keys[size_t(ki)];
                        if(cky.time<viewStart||cky.time>viewEnd)continue;
                        const float kx=time_to_x(cky.time),kdist=std::abs(mx-kx);
                        const bool kSel=isSelC&&tlSelContactKeyIdx_==ki;
                        constexpr float kr=5.5f;
                        draw->AddQuadFilled({kx,mid-kr},{kx+kr,mid},{kx,mid+kr},{kx-kr,mid},kSel?bright:IM_COL32(255,214,122,255));
                        draw->AddQuad({kx,mid-kr},{kx+kr,mid},{kx,mid+kr},{kx-kr,mid},IM_COL32(42,20,56,255));
                        if(cky.ease.enabled)draw->AddCircleFilled({kx,mid},2.f,IM_COL32(74,221,235,255));
                        if(cky.interp==tl::Interp::Step)draw->AddLine({kx+8,mid-7},{kx+8,mid+7},IM_COL32(255,214,122,255),1.8f);
                        if(over&&tlHovered&&std::abs(my-mid)<=8&&kdist<bestKey){
                            bestKey=kdist;hitContact=&c;hitContactKey=ki;hitContactMode=0;
                            ImGui::SetTooltip(zh?"接触 #%u 关键帧 · %s · 强度 %.0f%%":"Contact #%u key · %s · Str %.0f%%",
                                c.id,mmd_time(cky.time).c_str(),cky.strength*100.f);
                        }
                    }
                }
                draw->PopClipRect();
                continue;
            }
            const int groupEnd=tl_group_end(g);
            const int visual=selMirrored&&g<52?tl::mirror_joint_index(g):g;
            const auto label=visual<22?joint_label(visual,zh):visual<37?(zh?"左手手势":"L hand"):
                visual<52?(zh?"右手手势":"R hand"):(zh?"舞台站位":"Stage root");
            const ImU32 color=g<22?IM_COL32(66,196,184,255):g<52?IM_COL32(236,174,78,255):IM_COL32(94,208,144,255);
            if(g==tl_group(activeCh)||over)draw->AddRectFilled({start.x,y},{trackX,y+25},IM_COL32(63,84,96,180));
            draw->AddText({start.x+12,y+5},color,label.c_str());
            int firstCh=-1,keyCount=0,globalKeyCount=0;
            float firstTime=duration,lastTime=0;
            bool hasSpans=false;
            for(int ch=g;ch<groupEnd;++ch){
                const auto& tr=selActorTrack.pose[ch];
                if(!tr.empty()&&firstCh<0)firstCh=ch;
                hasSpans|=!tr.spans.empty();
                if(tr.keys.empty())continue;
                keyCount+=int(tr.keys.size());
                for(const auto& pk:tr.keys)if(!pk.scope){
                    ++globalKeyCount;
                    firstTime=(std::min)(firstTime,pk.time);
                    lastTime=(std::max)(lastTime,pk.time);
                }
            }
            if(over&&mx<trackX)hitCh=firstCh;
            draw->PushClipRect({trackX,y},{rightX,y+rowH},true);
            {
                ScopeBand rowBands[16]{};int rowBandN=0;
                for(int ch=g;ch<groupEnd;++ch)
                    if(!selActorTrack.pose[ch].keys.empty())draw_scope_bands(selActorTrack.pose[ch].keys,y,color,rowBands,rowBandN);
            }
            const bool isolated=keyCount==1&&globalKeyCount==1&&!hasSpans;
            if(isolated){
                for(float x=trackX;x<rightX;x+=18)
                    draw->AddLine({x,mid},{x+10,mid},color&IM_COL32(255,255,255,100));
            }else if(globalKeyCount>1)
                draw->AddLine({time_to_x(firstTime),mid},{time_to_x(lastTime),mid},color,2);
            for(int ch=g;ch<groupEnd;++ch){
                const auto& spans=selActorTrack.pose[ch].spans;
                auto it=std::lower_bound(spans.begin(),spans.end(),viewStart,
                    [](const auto& sp,float at){return sp.tOut<at;});
                for(;it!=spans.end()&&it->tIn<=viewEnd;++it){
                    const auto& sp=*it;
                    bool duplicate=false;
                    for(int prev=g;prev<ch;++prev)if(matching(prev,sp)){duplicate=true;break;}
                    if(duplicate)continue;
                    const float x0=time_to_x(sp.tIn),x1=time_to_x(sp.tOut);
                    const float xs=time_to_x(sp.tStart),xe=time_to_x(sp.tEnd);
                    const float dl=std::abs(mx-x0),dr=std::abs(mx-x1),distance=(std::min)(dl,dr);
                    const bool hot=over&&tlHovered&&mx>=x0-6&&mx<=x1+6;
                    if(hot&&(distance<bestEdge||!hitSpan)){
                        hitSpan=&sp;hitMode=distance<=6?(dl<=dr?1:2):3;
                        if(my<y+11){
                            if(std::abs(mx-xs)<6)hitMode=4;
                            else if(std::abs(mx-xe)<6)hitMode=5;
                        }
                        bestEdge=(std::min)(bestEdge,distance);
                    }
                    const bool selected=highlighted&&tlSelSpanGroup_==g&&matching(ch,*highlighted)==&sp;
                    const ImU32 grip=hot||selected?bright:ink;
                    draw->AddRectFilled({x0,y+3},{x1,y+23},color&IM_COL32(255,255,255,76));
                    draw->AddRectFilled({xs,y+3},{xe,y+23},color);
                    draw->AddTriangleFilled({x0,y+22},{xs,y+4},{xs,y+22},color);
                    draw->AddTriangleFilled({xe,y+22},{xe,y+4},{x1,y+22},color);
                    for(float x:{x0,x1})draw->AddRectFilled({x-1.5f,y+3},{x+1.5f,y+23},grip);
                    for(float x:{xs,xe})draw->AddCircleFilled({x,y+5},3.5f,IM_COL32(255,200,90,255));
                    if(selected)draw->AddRect({x0,y+2},{x1,y+24},bright);
                    const float l=(std::max)(trackX,x0),r=(std::min)(rightX,x1);
                    if(r-l>=36){
                        char title[96];
                        std::snprintf(title,sizeof title,"%s · %.1fs",label.c_str(),sp.tOut-sp.tIn);
                        if(r-l<68||ImGui::CalcTextSize(title).x>r-l-6)
                            std::snprintf(title,sizeof title,"%.1fs",sp.tOut-sp.tIn);
                        const float tw=ImGui::CalcTextSize(title).x;
                        if(tw<=r-l-4)draw->AddText({(l+r-tw)*.5f,y+5},IM_COL32(17,36,46,255),title);
                        if(selected&&r-l>tw+(zh?54:94)){
                            draw->AddText({l+5,y+4},bright,zh?"起":"In");
                            draw->AddText({r-(zh?21:32),y+4},bright,zh?"终":"Out");
                        }
                    }
                }
            }
            for(int ch=g;ch<groupEnd;++ch){
                const auto& keys=selActorTrack.pose[ch].keys;
                auto it=std::lower_bound(keys.begin(),keys.end(),viewStart,[](const auto& key,float at){return key.time<at;});
                for(;it!=keys.end()&&it->time<=viewEnd;++it){
                    const float x=time_to_x(it->time),dist=std::abs(mx-x);
                    const bool chosen=highlightedKey==&*it;
                    constexpr float rad=5.5f;
                    draw->AddQuadFilled({x,mid-rad},{x+rad,mid},{x,mid+rad},{x-rad,mid},chosen?bright:ink);
                    draw->AddQuad({x,mid-rad},{x+rad,mid},{x,mid+rad},{x-rad,mid},IM_COL32(16,42,55,255));
                    if(it->ease.enabled)draw->AddCircleFilled({x,mid},2.f,IM_COL32(74,221,235,255));
                    if(it->interp==tl::Interp::Step)draw->AddLine({x+8,mid-7},{x+8,mid+7},color,1.8f);
                    if(isolated||(globalKeyCount>1&&!it->scope&&(it->time==firstTime||it->time==lastTime))){
                        const char* tag=isolated?(zh?"全曲生效":"Full song"):it->time==firstTime?(zh?"起":"In"):(zh?"终":"Out");
                        const float tw=ImGui::CalcTextSize(tag).x;
                        const float tx=x+tw+10>rightX?x-tw-9:x+9;
                        draw->AddText({tx,y+5},isolated?bright:ink,tag);
                    }
                    const bool betterPose=dist<=8.f&&(dist<bestKey-0.5f||(dist<=bestKey+0.5f&&(it->scope>bestPoseScope||(it->scope==bestPoseScope&&(dist<bestKey||(dist==bestKey&&ch==activeCh))))));
                    if(over&&tlHovered&&std::abs(my-mid)<=8&&betterPose){
                        bestKey=dist;bestPoseScope=it->scope;hitCh=ch;hitKey=int(it-keys.begin());
                        if(isolated)ImGui::SetTooltip("%s",zh?"当前仅 1 个单点关键帧（全曲保持）· 可点「转为关键帧区间」限定起止时间":
                            "One key holds for the full song. Use Convert to clip to limit its range.");
                        else if(it->scope)ImGui::SetTooltip("%s · %s · %s [%.2f–%.2fs]",
                            tl_channel_label(selMirrored&&ch<52?tl::mirror_joint_index(ch):ch,zh).c_str(),
                            mmd_time(it->time).c_str(),it->scope==1?(zh?"分镜":"Shot"):"A-B",it->lo,it->hi);
                        else ImGui::SetTooltip("%s · %s",tl_channel_label(selMirrored&&ch<52?tl::mirror_joint_index(ch):ch,zh).c_str(),mmd_time(it->time).c_str());
                    }
                }
            }
            draw->PopClipRect();
        }
        if(maxRow){
            const float unit=tracksH/rowCount;
            draw->AddRectFilled({start.x+3,tracksTop+tlFirstRow_*unit},{start.x+7,tracksTop+(tlFirstRow_+visibleRows)*unit},ink);
        }
        if(t>=viewStart&&t<=viewEnd){
            const float x=time_to_x(t);
            const ImU32 red=IM_COL32(255,100,106,255);
            draw->AddLine({x,start.y},{x,tracksTop+tracksH},red,2);
            draw->AddTriangleFilled({x-6,start.y},{x+6,start.y},{x,start.y+8},red);
        }
        if(hitKey>=0||hitFaceKey>=0||hitContactKey>=0)ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        else if(hitFaceSpan){
            hitFaceCh=hitFaceSpan->channel;
            char from[24],to[24];tl_time(from,hitFaceSpan->tIn);tl_time(to,hitFaceSpan->tOut);
            ImGui::SetMouseCursor(hitFaceMode==3?ImGuiMouseCursor_Hand:ImGuiMouseCursor_ResizeEW);
            if(hitFaceMode==1)ImGui::SetTooltip(zh?"表情起点 %s · 左右拖动调整开始时间":"Face start %s · Drag to trim",from);
            else if(hitFaceMode==2)ImGui::SetTooltip(zh?"表情终点 %s · 左右拖动调整结束时间":"Face end %s · Drag to trim",to);
            else if(hitFaceMode==4)ImGui::SetTooltip(zh?"前端渐入 %.2fs · 左右拖动单端渐变":"Entry fade %.2fs · Drag single-end slope",face_fade_in_of(*hitFaceSpan));
            else if(hitFaceMode==5)ImGui::SetTooltip(zh?"后端渐出 %.2fs · 左右拖动单端渐变":"Exit fade %.2fs · Drag single-end slope",face_fade_out_of(*hitFaceSpan));
            else ImGui::SetTooltip(zh?"关键帧区间 (%s) · %s → %s (入 %.2fs / 出 %.2fs) · 拖动平移 / 右键菜单":"Face clip (%s) · %s → %s (In %.2fs / Out %.2fs) · Drag / right-click",
                hitFaceSpan->mode==tl::FaceMode::Override?(zh?"覆盖原曲":"Override"):(zh?"叠加原曲":"Additive"),from,to,face_fade_in_of(*hitFaceSpan),face_fade_out_of(*hitFaceSpan));
        }else if(hitContact){
            char from[24],to[24];tl_time(from,hitContact->start);tl_time(to,hitContact->end);
            ImGui::SetMouseCursor(hitContactMode==3?ImGuiMouseCursor_Hand:ImGuiMouseCursor_ResizeEW);
            const auto* d=find_contact_diag(hitContact->id);
            if(hitContactMode==1)ImGui::SetTooltip(zh?"接触起点 %s · 左右拖动调整开始时间":"Contact start %s · Drag to trim",from);
            else if(hitContactMode==2)ImGui::SetTooltip(zh?"接触终点 %s · 左右拖动调整结束时间":"Contact end %s · Drag to trim",to);
            else if(hitContactMode==4)ImGui::SetTooltip(zh?"接触前端渐入 %.2fs · 左右拖动单端渐变":"Contact fade-in %.2fs · Drag single-end slope",hitContact->fadeIn);
            else if(hitContactMode==5)ImGui::SetTooltip(zh?"接触后端渐出 %.2fs · 左右拖动单端渐变":"Contact fade-out %.2fs · Drag single-end slope",hitContact->fadeOut);
            else if(d&&d->status==tl::ContactStatus::NativeTargetUnsupported)
                ImGui::SetTooltip("%s",zh?"目标演员为原生布料，请切至 XPBD 以启用同帧持续接触":"Target uses Native cloth; switch to XPBD");
            else ImGui::SetTooltip(zh?"接触 #%u · %s → %s (入 %.2fs / 出 %.2fs) · 误差 %.1f cm\n拖动平移 / 右键菜单":"Contact #%u · %s → %s (In %.2fs / Out %.2fs) · %.1f cm\nDrag to move / right-click",
                hitContact->id,from,to,hitContact->fadeIn,hitContact->fadeOut,d?d->residualCm:0.f);
        }else if(hitSpan){
            hitCh=hitSpan->channel;
            char from[24],to[24];tl_time(from,hitSpan->tIn);tl_time(to,hitSpan->tOut);
            ImGui::SetMouseCursor(hitMode==3?ImGuiMouseCursor_Hand:ImGuiMouseCursor_ResizeEW);
            if(hitMode==1)ImGui::SetTooltip(zh?"起点 %s · 左右拖动调整开始时间":"Start %s · Drag to trim start",from);
            else if(hitMode==2)ImGui::SetTooltip(zh?"终点 %s · 左右拖动调整结束时间":"End %s · Drag to trim end",to);
            else if(hitMode==4)ImGui::SetTooltip(zh?"前端渐入 %.2fs · 左右拖动单端渐变":"Entry fade %.2fs · Drag single-end slope",fade_in_of(*hitSpan));
            else if(hitMode==5)ImGui::SetTooltip(zh?"后端渐出 %.2fs · 左右拖动单端渐变":"Exit fade %.2fs · Drag single-end slope",fade_out_of(*hitSpan));
            else ImGui::SetTooltip(zh?"起点 %s → 终点 %s (入 %.2fs / 出 %.2fs) · 拖动平移 / 右键菜单":
                "Start %s → End %s (In %.2fs / Out %.2fs) · Drag to move / right-click for menu",from,to,fade_in_of(*hitSpan),fade_out_of(*hitSpan));
        }else if(hitCh>=0||hitFaceCh>=0||hitActor>=0)ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if(pressed||context){
            tlScrub_=false;
            if(extraHit>=0&&(extraAt>=0||mx<trackX)){
                tl_clear_selection();tlPickingContact_=tlGrab_=false;
                tlPoseTab_=extraHit==300?6:5;tlTongue_=extraHit==204;
                if(extraAt>=0){
                    tlExtraGroup_=extraHit;tlExtraTime_=extraAt;tlExtraSpan_=spanHit;
                    tlExtraScope_=spanHit?0:extraScope;tlExtraLo_=spanHit?0.f:extraLo;tlExtraHi_=spanHit?0.f:extraHi;
                    tlExtraDrag_=pressed;tlDragX_=mx;tlDragIn_=extraAt;tlActiveDragToken_=++tlDragSeq_;
                    if(!spanHit)tlScope_=extraScope;
                    if(cameraHit&&spanHit){
                        tlCameraSpanId_=cameraHit->id;tlCameraDrag_=cameraEdge;
                        tlDragOut_=cameraHit->tOut;tlDragFade_=cameraHit->tStart-cameraHit->tIn;
                        tlCameraFadeOut_=cameraHit->tOut-cameraHit->tEnd;
                        tlCameraMode_=cameraHit->mode;
                    }else if(extraHit==204&&spanHit){
                        tlCameraDrag_=cameraEdge;
                        for(const auto& sp:selActorTrack.tongue[0].spans)if(std::abs(sp.tIn-extraAt)<.0001f){
                            tlDragOut_=sp.tOut;tlDragFade_=(std::max)(0.f,sp.tStart-sp.tIn);
                            tlCameraFadeOut_=(std::max)(0.f,sp.tOut-sp.tEnd);break;
                        }
                    }
                    studio_transport(cast,true,spanHit?x_to_time(mx):extraAt);
                    if(context)ImGui::OpenPopup("##extra_ctx");
                }
            }else if(hitActor>=0){
                tl_clear_selection();view.selected=hitActor;view.bone=-1;
            }else if(hitFaceSpan||hitFaceKey>=0||hitFaceCh>=0){
                tl_clear_selection();
                tlPoseTab_=5;tlTongue_=false;tlPickingContact_=false;
                tlActiveDragToken_=++tlDragSeq_;
                tlDragX_=mx;
                if(hitFaceKey>=0&&hitFaceCh>=0){
                    tlSelFaceKeyActor_=sel;tlSelFaceKeyCh_=hitFaceCh;tlSelFaceKeyIdx_=hitFaceKey;
                    tlSelFaceGroup_=tl::face_channel_group(hitFaceCh);
                    tlDraggingFaceKey_=pressed&&!readOnly;
                    tlScope_=selected_face_key()->scope;
                    tlDragIn_=selected_face_key()->time;
                    studio_transport(cast,true,tlDragIn_);
                }else if(hitFaceSpan){
                    tl_select_face_span(sel,hitFaceSpan->channel,hitFaceSpan->id);
                    tlFaceSpanDrag_=pressed&&!readOnly?hitFaceMode:0;
                    tlDragIn_=hitFaceSpan->tIn;tlDragOut_=hitFaceSpan->tOut;
                    tlDragFade_=face_fade_in_of(*hitFaceSpan);tlCameraFadeOut_=face_fade_out_of(*hitFaceSpan);
                    if(hitFaceMode==3)studio_transport(cast,true,x_to_time(mx));
                }
                if(context&&(hitFaceKey>=0||hitFaceSpan))ImGui::OpenPopup("##tl_ctx");
            }else if(hitContact){
                tl_select_contact(hitContact->id,hitContact->sourceLimb,hitContactKey);
                tlContactLimb_=selMirrored?tl::mirror_contact_limb(hitContact->sourceLimb):hitContact->sourceLimb;
                tlJoint_=tl::contact_limb_joint(tlContactLimb_);
                tlPoseTab_=4;tlDots_=true;
                tlActiveDragToken_=++tlDragSeq_;
                tlDragX_=mx;
                if(hitContactKey>=0&&hitContactKey<int(hitContact->keys.size())){
                    tlDraggingContactKey_=pressed&&!readOnly;
                    tlDragIn_=hitContact->keys[size_t(hitContactKey)].time;
                    studio_transport(cast,true,tlDragIn_);
                }else{
                    tlContactDrag_=pressed&&!readOnly?hitContactMode:0;
                    tlDragIn_=hitContact->start;tlDragOut_=hitContact->end;
                    tlContactFadeIn_=hitContact->fadeIn;tlContactFadeOut_=hitContact->fadeOut;
                    if(hitContactMode==3)studio_transport(cast,true,x_to_time(mx));
                }
                if(context)ImGui::OpenPopup("##tl_ctx");
            }else if(hitCh>=0){
                tl_clear_selection();
                const int visual=selMirrored&&hitCh<52?tl::mirror_joint_index(hitCh):hitCh;
                const int tab=visual<22?0:visual<37?1:visual<52?2:3;
                if(tab!=tlPoseTab_)tlFocusPending_=tab==1?9:tab==2?13:hand?0:-1;
                tlPoseTab_=tab;tlJoint_=visual<52?visual:0;
                if(tab==3)tlRootCh_=hitCh;
                else tlDots_=true;
                tlActiveDragToken_=++tlDragSeq_;
                tlDragX_=mx;
                if(hitKey>=0){
                    tlSelActor_=sel;tlSelCh_=hitCh;tlSelKeyIdx_=hitKey;
                    tlDraggingKey_=pressed&&!readOnly;
                    tlScope_=selected_key()->scope;
                    tlDragIn_=selected_key()->time;
                    studio_transport(cast,true,tlDragIn_);
                }else if(hitSpan){
                    tl_select_span(sel,hitCh,hitSpan->id);
                    tlSpanDrag_=pressed&&!readOnly?hitMode:0;
                    tlDragIn_=hitSpan->tIn;tlDragOut_=hitSpan->tOut;
                    tlDragFade_=fade_in_of(*hitSpan);tlCameraFadeOut_=fade_out_of(*hitSpan);
                    if(hitMode==3)studio_transport(cast,true,x_to_time(mx));
                }
                if(context&&(hitKey>=0||hitSpan))ImGui::OpenPopup("##tl_ctx");
            }else if(tlHovered&&pressed){
                // Keep the selection while scrubbing so Set start/end can use the red line.
                tlScrub_=true;studio_transport(cast,true,x_to_time(mx));
            }
        }
        if(!ImGui::IsMouseDown(0)){
            tlExtraDrag_=false;
            tlScrub_=tlDraggingKey_=tlDraggingFaceKey_=tlDraggingContactKey_=false;tlSpanDrag_=0;tlContactDrag_=0;tlFaceSpanDrag_=0;
        }else if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,1.f)){
            const float dt=(mx-tlDragX_)*visDur/trackW;
            if(tlScrub_)studio_transport(cast,true,x_to_time(mx));
            else if(tlExtraDrag_&&!readOnly&&selected_camera_span()){
                const float shift=std::clamp(dt,-tlDragIn_,(std::max)(-tlDragIn_,duration-tlDragOut_));
                float lo=tlDragIn_+(tlCameraDrag_==1?dt:tlCameraDrag_==3?shift:0.f);
                float hi=tlDragOut_+(tlCameraDrag_==2?dt:tlCameraDrag_==3?shift:0.f);
                if(tlCameraDrag_<=3&&!io.KeyAlt){
                    const float snapSeconds=(std::min)(.15f,5*visDur/trackW);
                    for(const auto& other:edit.cameraSpans){
                        if(other.id==tlCameraSpanId_)continue;
                        if(tlCameraDrag_!=2&&std::abs(other.tOut-lo)<snapSeconds){
                            if(tlCameraDrag_==3)hi+=other.tOut-lo;
                            lo=other.tOut;break;
                        }
                        if(tlCameraDrag_!=1&&std::abs(other.tIn-hi)<snapSeconds){
                            if(tlCameraDrag_==3)lo+=other.tIn-hi;
                            hi=other.tIn;break;
                        }
                    }
                }
                const float fi=tlCameraDrag_==4?std::clamp(tlDragFade_+dt,0.f,(std::max)(0.f,.9f*(hi-lo)-tlCameraFadeOut_)):tlDragFade_;
                const float fo=tlCameraDrag_==5?std::clamp(tlCameraFadeOut_-dt,0.f,(std::max)(0.f,.9f*(hi-lo)-tlDragFade_)):tlCameraFadeOut_;
                reshape_camera(tlCameraSpanId_,lo,hi,fi,fo,tlActiveDragToken_);
            }
            else if(tlExtraDrag_&&!readOnly&&tlExtraGroup_==204&&tlExtraSpan_){
                if(tlCameraDrag_==1)extra_action(TrackAction::Start,std::clamp(tlDragIn_+dt,0.f,duration));
                else if(tlCameraDrag_==2)extra_action(TrackAction::End,std::clamp(tlDragOut_+dt,0.f,duration));
                else if(tlCameraDrag_==4){
                    const float nfi=std::clamp(tlDragFade_+dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlCameraFadeOut_));
                    extra_action(TrackAction::FadeIn,0.f,tl::Interp::Smooth,nfi,tlCameraFadeOut_);
                }else if(tlCameraDrag_==5){
                    const float nfo=std::clamp(tlCameraFadeOut_-dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlDragFade_));
                    extra_action(TrackAction::FadeOut,0.f,tl::Interp::Smooth,tlDragFade_,nfo);
                }else extra_action(TrackAction::Move,std::clamp(tlDragIn_+dt,0.f,duration));
            }
            else if(tlExtraDrag_&&!readOnly)extra_action(TrackAction::Move,std::clamp(tlDragIn_+dt,0.f,duration));
            else if(tlFaceSpanDrag_&&!readOnly){
                if(tlFaceSpanDrag_==1)change_face_clip_io(ClipOp::Start,tlDragIn_+dt,tlDragFade_,tlCameraFadeOut_,tlActiveDragToken_);
                if(tlFaceSpanDrag_==2)change_face_clip_io(ClipOp::End,tlDragOut_+dt,tlDragFade_,tlCameraFadeOut_,tlActiveDragToken_);
                if(tlFaceSpanDrag_==3)change_face_clip_io(ClipOp::Slide,tlDragIn_+dt,tlDragFade_,tlCameraFadeOut_,tlActiveDragToken_);
                if(tlFaceSpanDrag_==4){
                    const float nfi=std::clamp(tlDragFade_+dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlCameraFadeOut_));
                    change_face_clip_io(ClipOp::FadeIn,0.f,nfi,tlCameraFadeOut_,tlActiveDragToken_);
                }
                if(tlFaceSpanDrag_==5){
                    const float nfo=std::clamp(tlCameraFadeOut_-dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlDragFade_));
                    change_face_clip_io(ClipOp::FadeOut,0.f,tlDragFade_,nfo,tlActiveDragToken_);
                }
            }else if(tlDraggingFaceKey_&&!readOnly&&selected_face_key()){
                const auto fkSnap=*selected_face_key();
                float nt=std::clamp(tlDragIn_+dt,0.f,duration);
                if(fkSnap.scope)nt=std::clamp(nt,fkSnap.lo,fkSnap.hi);
                if(nt!=fkSnap.time){
                    begin_edit(tlActiveDragToken_);
                    if(edit.move_face_key(sel,tlSelFaceKeyCh_,size_t(tlSelFaceKeyIdx_),nt)){
                        tlSelFaceKeyIdx_=key_index_range(selActorTrack.face[size_t(tlSelFaceKeyCh_)].keys,nt,fkSnap.scope,fkSnap.lo,fkSnap.hi);
                        tl_publish_live();studio_transport(cast,true,nt);
                    }
                }
            }else if(tlDraggingContactKey_&&!readOnly&&selected_contact()&&
                     tlSelContactKeyIdx_>=0&&tlSelContactKeyIdx_<int(selected_contact()->keys.size())){
                const auto* sc=selected_contact();
                const uint32_t cid=sc->id;
                const float nt=std::clamp(tlDragIn_+dt,sc->start,sc->end);
                if(nt!=sc->keys[size_t(tlSelContactKeyIdx_)].time){
                    begin_edit(tlActiveDragToken_);
                    if(edit.move_contact_key(cid,size_t(tlSelContactKeyIdx_),nt)){
                        if(const auto* upd=edit.find_contact(cid)){
                            for(int ki=0;ki<int(upd->keys.size());++ki)
                                if(std::abs(upd->keys[size_t(ki)].time-nt)<=tl::kKeyMergeEps){tlSelContactKeyIdx_=ki;break;}
                        }
                        tl_publish_live();studio_transport(cast,true,nt);
                    }
                }
            }else if(tlContactDrag_&&!readOnly&&selected_contact()){
                const uint32_t cid=selected_contact()->id;
                const auto before=edit;
                uint32_t conflict=0;
                tl::ContactReject rej=tl::ContactReject::Ok;
                if(tlContactDrag_==1)rej=edit.reshape_contact(cid,tlDragIn_+dt,tlDragOut_,tlContactFadeIn_,tlContactFadeOut_,duration,&conflict);
                else if(tlContactDrag_==2)rej=edit.reshape_contact(cid,tlDragIn_,tlDragOut_+dt,tlContactFadeIn_,tlContactFadeOut_,duration,&conflict);
                else if(tlContactDrag_==4){
                    const float nfi=std::clamp(tlContactFadeIn_+dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlContactFadeOut_));
                    rej=edit.reshape_contact(cid,tlDragIn_,tlDragOut_,nfi,tlContactFadeOut_,duration,&conflict);
                }else if(tlContactDrag_==5){
                    const float nfo=std::clamp(tlContactFadeOut_-dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlContactFadeIn_));
                    rej=edit.reshape_contact(cid,tlDragIn_,tlDragOut_,tlContactFadeIn_,nfo,duration,&conflict);
                }else if(tlContactDrag_==3){
                    const float wantStart=std::clamp(tlDragIn_+dt,0.f,(std::max)(0.f,duration-(tlDragOut_-tlDragIn_)));
                    const float curStart=selected_contact()->start;
                    rej=edit.move_contact(cid,wantStart-curStart,duration,&conflict);
                }
                if(rej==tl::ContactReject::Ok){
                    hist.push_before(before,tlActiveDragToken_);
                    tl_publish_live();
                }else if(rej==tl::ContactReject::SameSourceOverlap||rej==tl::ContactReject::CycleDependency){
                    tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                }
            }else if(tlSpanDrag_&&!readOnly){
                if(tlSpanDrag_==1)change_clip_io(ClipOp::Start,tlDragIn_+dt,tlDragFade_,tlCameraFadeOut_,tlActiveDragToken_);
                if(tlSpanDrag_==2)change_clip_io(ClipOp::End,tlDragOut_+dt,tlDragFade_,tlCameraFadeOut_,tlActiveDragToken_);
                if(tlSpanDrag_==3)change_clip_io(ClipOp::Slide,tlDragIn_+dt,tlDragFade_,tlCameraFadeOut_,tlActiveDragToken_);
                if(tlSpanDrag_==4){
                    const float nfi=std::clamp(tlDragFade_+dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlCameraFadeOut_));
                    change_clip_io(ClipOp::FadeIn,0.f,nfi,tlCameraFadeOut_,tlActiveDragToken_);
                }
                if(tlSpanDrag_==5){
                    const float nfo=std::clamp(tlCameraFadeOut_-dt,0.f,(std::max)(0.f,.9f*(tlDragOut_-tlDragIn_)-tlDragFade_));
                    change_clip_io(ClipOp::FadeOut,0.f,tlDragFade_,nfo,tlActiveDragToken_);
                }
            }else if(tlDraggingKey_&&!readOnly&&selected_key()){
                const auto pkSnap=*selected_key();
                float nt=std::clamp(tlDragIn_+dt,0.f,duration);
                if(pkSnap.scope)nt=std::clamp(nt,pkSnap.lo,pkSnap.hi);
                if(nt!=pkSnap.time){
                    begin_edit(tlActiveDragToken_);
                    if(edit.move_key(sel,tlSelCh_,tlSelKeyIdx_,nt)){
                        tlSelKeyIdx_=key_index_range(selActorTrack.pose[tlSelCh_].keys,nt,pkSnap.scope,pkSnap.lo,pkSnap.hi);
                        tl_publish_live();studio_transport(cast,true,nt);
                    }
                }
            }
        }
        if(ImGui::BeginPopup("##extra_ctx")){
            ImGui::BeginDisabled(readOnly);
            if(const auto* sp=selected_camera_span()){
                if(ImGui::Selectable(zh?"切换 跟着原镜微调 / 换成新机位":"Toggle follow song / new angle")){
                    const auto k=tl::camera_key_from_span(*sp);
                    const auto target=tl::resolve_camera_key(k,tlBaseCamera_);
                    const auto changed=k.mode==tl::CameraMode::Offset?tl::make_absolute_camera_key(t,target,k.blendWeight):
                        tl::make_offset_camera_key(t,tlBaseCamera_,target,k.blendWeight);
                    hist.push_before(edit);edit.update_camera_span(sp->id,tl::camera_span_from_key(changed,sp->hardCut));tl_publish_live();
                }
                if(ImGui::Selectable(sp->hardCut?(zh?"关闭硬切进出":"Disable hard cut"):(zh?"开启硬切进出":"Enable hard cut")))
                    toggle_cut(*sp);
            }else if(!tlExtraSpan_){
                if(ImGui::Selectable(zh?"平滑":"Smooth"))extra_action(TrackAction::Curve,0,tl::Interp::Smooth);
                if(ImGui::Selectable(zh?"线性":"Linear"))extra_action(TrackAction::Curve,0,tl::Interp::Linear);
                if(ImGui::Selectable(zh?(tlExtraGroup_==300?"硬切":"阶跃"):"Step"))extra_action(TrackAction::Curve,0,tl::Interp::Step);
                if(tlExtraGroup_==300&&ImGui::Selectable(zh?"切换 跟着原镜微调 / 换成新机位":"Toggle offset/absolute"))
                    extra_action(TrackAction::Toggle);
                if(tlExtraGroup_==300&&ImGui::Selectable(zh?"转为局部区间":"Convert to clip"))convert_camera();
                if(tlExtraGroup_==204&&ImGui::Selectable(zh?"转为局部区间":"Convert to clip"))convert_tongue();
            }
            if(ImGui::Selectable(zh?"删除":"Delete"))extra_action(TrackAction::Delete);
            ImGui::EndDisabled();ImGui::EndPopup();
        }
        if(ImGui::BeginPopup("##tl_ctx")){
            ImGui::BeginDisabled(readOnly);
            if(selected_face_span()){
                if(ImGui::Selectable(selected_face_span()->mode==tl::FaceMode::Override?(zh?"切换为叠加原曲":"Switch to Additive"):(zh?"切换为覆盖原曲":"Switch to Override")))
                    toggle_face_clip_mode();
            }else if(auto* fk=selected_face_key()){
                if(ImGui::Selectable(fk->mode==tl::FaceMode::Override?(zh?"切换为叠加原曲":"Switch to Additive"):(zh?"切换为覆盖原曲":"Switch to Override"))){
                    const auto nm=fk->mode==tl::FaceMode::Override?tl::FaceMode::Additive:tl::FaceMode::Override;
                    begin_edit();edit.set_face_key_mode(sel,tlSelFaceKeyCh_,size_t(tlSelFaceKeyIdx_),nm,tlFaceAlpha_);tl_publish_live();
                }
                for(auto mode:{tl::Interp::Smooth,tl::Interp::Linear,tl::Interp::Step}){
                    if(ImGui::Selectable(mode==tl::Interp::Smooth?(zh?"平滑":"Smooth"):
                        mode==tl::Interp::Linear?(zh?"线性":"Linear"):(zh?"阶跃":"Step"))){
                        begin_edit();edit.set_face_key_interp(sel,tlSelFaceKeyCh_,size_t(tlSelFaceKeyIdx_),mode);tl_publish_live();
                    }
                }
            }else if(auto* sc=selected_contact()){
                const uint32_t cid=sc->id;
                if(tlSelContactKeyIdx_>=0&&tlSelContactKeyIdx_<int(sc->keys.size())){
                    for(auto mode:{tl::Interp::Smooth,tl::Interp::Linear,tl::Interp::Step}){
                        if(ImGui::Selectable(mode==tl::Interp::Smooth?(zh?"平滑":"Smooth"):
                            mode==tl::Interp::Linear?(zh?"线性":"Linear"):(zh?"阶跃":"Step"))){
                            begin_edit();edit.set_contact_key_interp(cid,size_t(tlSelContactKeyIdx_),mode);tl_publish_live();
                        }
                    }
                }else{
                if(ImGui::Selectable(sc->enabled?(zh?"静音此接触":"Mute contact"):(zh?"启用此接触":"Enable contact"))){
                    const auto before=edit;uint32_t conflict=0;
                    const auto rej=edit.set_contact_enabled(cid,!sc->enabled,&conflict);
                    if(rej==tl::ContactReject::Ok){hist.push_before(before,0);tl_publish_live();}
                    else tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                }
                if(sc->targetType==tl::ContactTargetType::ActorAnchor&&tl::is_hand_limb(sc->sourceLimb)&&tl::is_palm_anchor(sc->targetAnchor)){
                    if(ImGui::Selectable(zh?"交换跟随方向":"Swap direction")){
                        const auto before=edit;uint32_t conflict=0;
                        const auto rej=edit.swap_contact_direction(cid,&conflict);
                        if(rej==tl::ContactReject::Ok){
                            hist.push_before(before,0);
                            if(const auto* sw=edit.find_contact(cid)){view.selected=sw->sourceActor;tl_select_contact(cid,sw->sourceLimb);}
                            tl_publish_live();
                        }else tl_toast(tl_contact_reject_msg(rej,conflict,zh));
                    }
                }
                }
            }else if(selected_key()){
                for(auto mode:{tl::Interp::Smooth,tl::Interp::Linear,tl::Interp::Step}){
                    if(ImGui::Selectable(mode==tl::Interp::Smooth?(zh?"平滑":"Smooth"):
                        mode==tl::Interp::Linear?(zh?"线性":"Linear"):(zh?"阶跃":"Step"))){
                        begin_edit();edit.set_key_interp(sel,tlSelCh_,tlSelKeyIdx_,mode);tl_publish_live();
                    }
                }
            }
            if(ImGui::Selectable(zh?"删除":"Delete"))delete_selection();
            ImGui::EndDisabled();ImGui::EndPopup();
        }
        if(tlNav_==5){
            const float x=std::clamp(mx,trackX,trackX+trackW);
            const float l=(std::min)(x,tlNavTime_),r=(std::max)(x,tlNavTime_);
            draw->AddRectFilled({l,start.y},{r,start.y+timelineH},IM_COL32(90,206,245,78));
            if(!ImGui::IsMouseDown(0)){
                if(r-l>6)set_window(x_to_time(l),x_to_time(r)-x_to_time(l));
                tlNav_=0;
            }
        }
        const float navY=start.y+timelineH+1;
        ImGui::SetCursorScreenPos({trackX,navY});
        ImGui::InvisibleButton("##song_overview",{trackW,9});
        auto fullX=[&](float sec){return trackX+trackW*sec/duration;};
        const float winL=fullX(viewStart),winR=fullX(viewEnd);
        draw->AddRectFilled({trackX,navY},{trackX+trackW,navY+8},IM_COL32(23,32,44,255),3);
        for(int k=0;k<cast->count;++k){
            const auto& at=edit.actors[size_t(k)];
            for(const auto& tr:at.pose){
                for(const auto& sp:tr.spans)draw->AddRectFilled({fullX(sp.tIn),navY+4},{fullX(sp.tOut),navY+7},IM_COL32(66,196,184,150));
                for(const auto& ky:tr.keys)draw->AddLine({fullX(ky.time),navY+4},{fullX(ky.time),navY+7},IM_COL32(122,226,168,210));
            }
            for(const auto& tr:at.face){
                for(const auto& sp:tr.spans)draw->AddRectFilled({fullX(sp.tIn),navY+4},{fullX(sp.tOut),navY+7},IM_COL32(242,138,152,150));
                for(const auto& ky:tr.keys)draw->AddLine({fullX(ky.time),navY+4},{fullX(ky.time),navY+7},IM_COL32(255,170,170,210));
            }
            for(const auto& tr:at.tongue){
                for(const auto& sp:tr.spans)draw->AddRectFilled({fullX(sp.tIn),navY+4},{fullX(sp.tOut),navY+7},IM_COL32(255,170,170,150));
                for(const auto& ky:tr.keys)draw->AddLine({fullX(ky.time),navY+4},{fullX(ky.time),navY+7},IM_COL32(255,190,190,220));
            }
        }
        for(const auto& c:edit.contacts){
            draw->AddRectFilled({fullX(c.start),navY+3},{fullX(c.end),navY+6},IM_COL32(206,126,232,165));
            for(const auto& ky:c.keys)draw->AddLine({fullX(ky.time),navY+2},{fullX(ky.time),navY+7},IM_COL32(255,214,122,220));
        }
        for(const auto& span:edit.cameraSpans)
            draw->AddRectFilled({fullX(span.tIn),navY+1},{fullX(span.tOut),navY+4},IM_COL32(80,148,178,255));
        for(const auto& key:edit.cameraKeys)
            draw->AddLine({fullX(key.time),navY+1},{fullX(key.time),navY+6},IM_COL32(249,192,80,255));
        draw->AddRectFilled({winL,navY},{winR,navY+8},IM_COL32(78,200,223,80),3);
        for(float x:{winL,winR})draw->AddLine({x,navY},{x,navY+8},IM_COL32(113,225,238,255),3);
        draw->AddLine({fullX(t),navY},{fullX(t),navY+8},IM_COL32(249,95,89,255),2);
        if(ImGui::IsItemClicked()){
            const float grip=(std::min)(6.f,(winR-winL)*.25f);
            tlNav_=std::abs(mx-winL)<=grip?1:std::abs(mx-winR)<=grip?2:3;
            tlNavTime_=mx;tlNavLo_=viewStart;tlNavHi_=viewEnd;
            if(mx<winL-grip||mx>winR+grip)tlNavLo_=(mx-trackX)*duration/trackW-visDur*.5f;
        }
        if(tlNav_>=1&&tlNav_<=3){
            const float shift=(mx-tlNavTime_)*duration/trackW;
            if(!ImGui::IsMouseDown(0))tlNav_=0;
            else if(tlNav_==1){
                const float l=std::clamp(tlNavLo_+shift,0.f,(std::max)(0.f,tlNavHi_-duration/64));
                set_window(l,tlNavHi_-l);
            }else if(tlNav_==2)set_window(tlNavLo_,(std::min)(duration,tlNavHi_+shift)-tlNavLo_);
            else set_window(tlNavLo_+shift,visDur);
        }
        if(sel!=view.selected){
            tl_clear_selection();tlRevealGroup_=tl_group(activeCh);
            tlFirstRow_=view.selected;
            if(tlPoseTab_==5)tlFaceFocusPending_=true;
            else if(hand)tlFocusPending_=tlPoseTab_==1?9:13;
            pv::first_frame=true;
        }
        // A live stage camera can still move while the dance is paused; also tick progress while rebaking.
        const bool rebakeRunning=wuwa_live_mmd::rebakeService.running();
        const uint32_t refreshMs=(!paused||seek>=0||!hasImage||view.any_loading()||(tlSyncStageCam_&&liveValid))?(view.layout>=1440?33u:16u):(rebakeRunning?100u:0u);
        ImGui::PopStyleVar();
        pv::stage_refresh_ms.store(refreshMs,std::memory_order_relaxed);
        return true;
    }
