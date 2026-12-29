    struct MmdProject {
        std::string name;
        int count{1};
        std::array<MmdPanel,3> groups{};
        std::string editId;
        uint64_t editSaveGen{0};
        wuwa_live_timeline::TimelineEdit edit{};
        wuwa_live_timeline::TimelineEdit savedEdit{};
        wuwa_live_timeline::TimelineHistory editHistory{};
    };
    enum class ProjectSidePane { None, Roles, Stage, Camera, Library, Settings };

    std::vector<MmdProject> projects_;
    std::vector<MmdProject> savedProjects_;
    int project_{},group_{},playingProject_{-1};
    std::array<std::shared_ptr<const wuwa_live_timeline::TimelineEdit>,2> retiredTimelineEdits_{};
    size_t retiredTimelineIdx_{};
    bool projectReadError_{},projectWriteError_{};
    ProjectSidePane projectSidePane_{ProjectSidePane::None};
    wuwa_live_mmd::CacheStats cacheStats_{};
    bool cacheStatsLoaded_{};
    ULONGLONG cacheConfirmUntil_{};
    bool cameraOffsetOpen_{};
    int projectRenaming_{-1};
    bool projectRenameFocus_{};
    std::string projectNotice_;
    ULONGLONG projectNoticeUntil_{};
    char projectName_[128]{};
    char projectLibFilter_[96]{};
    bool projectMapSnap_{true};
    int projectMapDragSlot_{-1};
    ImVec2 projectMapDragMouse_{};
    float projectMapDragSide_{},projectMapDragFwd_{};

    bool project_side_open() const { return projectSidePane_ != ProjectSidePane::None; }
    void close_project_side_pane() {
        projectSidePane_ = ProjectSidePane::None;
        projectMapDragSlot_ = -1;
    }

    static auto projects_file(){return MmdPanel::physicsFile().parent_path()/L"projects-v1.txt";}

    void project_toast(std::string text){
        projectNotice_=std::move(text);
        projectNoticeUntil_=GetTickCount64()+2600ull;
    }
    static float project_wrap_deg(float d){
        while(d>180.f)d-=360.f;
        while(d<-180.f)d+=360.f;
        return d;
    }
    static std::string project_lower_ascii(std::string s){
        for(char& c:s)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        return s;
    }
    static std::string project_truncate_utf8(std::string text,float maxWidth){
        if(maxWidth<=12.f||ImGui::CalcTextSize(text.c_str()).x<=maxWidth)return text;
        while(!text.empty()){
            size_t cut=text.size()-1;
            while(cut&&(static_cast<unsigned char>(text[cut])&0xc0)==0x80)--cut;
            text.resize(cut);
            if(ImGui::CalcTextSize((text+"…").c_str()).x<=maxWidth)break;
        }
        return text+"…";
    }

    void publish_timeline_edit(int idx){
        if(idx<0||idx>=int(projects_.size()))return;
        auto snap=projects_[idx].edit.empty()
            ? std::shared_ptr<const wuwa_live_timeline::TimelineEdit>{}
            : std::make_shared<const wuwa_live_timeline::TimelineEdit>(projects_[idx].edit);
        auto prev=wuwa_live_dance::player.publish_timeline_edit(std::move(snap));
        // Keep previous snapshot briefly on UI thread so old versions deallocate off the animation thread.
        retiredTimelineEdits_[retiredTimelineIdx_]=std::move(prev);
        retiredTimelineIdx_=(retiredTimelineIdx_+1)%retiredTimelineEdits_.size();
    }

    static std::string serialize_one_project(const MmdProject& p){
        std::ostringstream out;
        out<<std::quoted(p.name)<<' '<<p.count<<' '<<std::quoted(p.editId)<<' '<<p.editSaveGen<<'\n';
        for(int k=0;k<(p.count+1)/2;++k){
            const auto& m=p.groups[k];
            const auto& f=m.source;
            out<<std::quoted(wuwa_live_mmd::utf8(m.album))<<' '<<m.lens<<' '<<m.cameraSide<<' '<<m.audioSide<<' '
               <<std::quoted(f.path)<<' '<<std::quoted(f.title)<<' '
               <<(m.mirror[0]?1:0)<<' '<<(m.mirror[1]?1:0)<<' '<<m.placementMode<<'\n';
            for(const auto& c:m.changes)out<<std::quoted(c)<<' ';
            out<<'\n';
            auto write=[&](const auto& list,int a,const int* b){
                out<<list.size()<<' '<<(list.empty()?-1:a);
                if(b)out<<' '<<(list.empty()?-1:*b);
                for(const auto& item:list)out<<' '<<std::quoted(item);
                out<<'\n';
            };
            write(f.bodies,m.body[0],m.body+1);write(f.faces,m.face[0],m.face+1);
            write(f.lips,m.lip[0],m.lip+1);write(f.gazes,m.gaze[0],m.gaze+1);
            write(f.cameras,m.camera,nullptr);write(f.sounds,m.audio,nullptr);
        }
        return out.str();
    }

    void remember_group(){
        if(projects_.empty())return;
        auto& p=projects_[project_];
        p.count=std::clamp(std::max(p.count,group_*2+mmd_.dancers),1,6);
        auto& g=p.groups[group_];
        g=mmd_;
        g.last.reset();g.library.reset();g.physics.clear();g.loadedPhysics=false;
    }

    bool is_project_dirty(int idx) const {
        if(idx<0||idx>=int(projects_.size())||idx>=int(savedProjects_.size()))return false;
        if(projects_[idx].edit!=projects_[idx].savedEdit)return true;
        if(idx==project_){
            MmdProject live=projects_[idx];
            live.count=std::clamp(std::max(live.count,group_*2+mmd_.dancers),1,6);
            live.groups[group_]=mmd_;
            return serialize_one_project(live)!=serialize_one_project(savedProjects_[idx]);
        }
        return serialize_one_project(projects_[idx])!=serialize_one_project(savedProjects_[idx]);
    }

    bool write_saved_projects_disk(){
        if(projectReadError_||savedProjects_.empty())return false;
        std::ostringstream out;
        out<<"WLP3 "<<savedProjects_.size()<<' '<<std::clamp(project_,0,int(savedProjects_.size())-1)<<'\n';
        for(const auto& p:savedProjects_)out<<serialize_one_project(p);
        const auto text=out.str();
        auto dest=projects_file();
        std::error_code ec;
        std::filesystem::create_directories(dest.parent_path(),ec);
        auto bak=dest;bak+=L".bak";
        if(std::filesystem::is_regular_file(dest,ec))
            std::filesystem::copy_file(dest,bak,std::filesystem::copy_options::overwrite_existing,ec);
        auto tmp=dest;tmp+=L".tmp";
        std::ofstream file(tmp,std::ios::binary|std::ios::trunc);
        file<<text;
        file.close();
        projectWriteError_=!file||!MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING);
        return !projectWriteError_;
    }

    bool save_project_index(int idx,bool zh,bool silent=false){
        if(idx<0||idx>=int(projects_.size()))return false;
        remember_group();
        auto& proj=projects_[idx];
        if(proj.edit.readOnlyUnsupported){
            if(!silent)project_toast(zh?"精修文件含不支持记录，禁止覆盖保存":"Unsupported edit records; overwrite blocked");
            return false;
        }
        const bool needWle=(!proj.edit.empty())||(!proj.editId.empty()&&(proj.edit!=proj.savedEdit||proj.editSaveGen==0));
        std::string targetEditId=proj.editId;
        uint64_t targetGen=proj.editSaveGen;
        bool wroteWle=false,hadPrevWle=false;
        if(needWle){
            if(targetEditId.empty())targetEditId=wuwa_live_timeline::generate_edit_id();
            targetGen=(std::max)(proj.editSaveGen,proj.edit.saveGen)+1ull;
            const auto wst=wuwa_live_timeline::write_wle_atomic(
                wuwa_live_dance::directory,targetEditId,proj.edit,targetGen,hadPrevWle);
            if(wst!=wuwa_live_timeline::WleStatus::Ok){
                projectWriteError_=true;
                if(!silent)project_toast(zh?"精修文件保存失败，已保留内存编辑":"Failed to save .wle edit file");
                return false;
            }
            wroteWle=true;
        }
        if(savedProjects_.size()!=projects_.size())savedProjects_=projects_;
        const MmdProject prevSaved=savedProjects_[idx];
        const std::string prevEditId=proj.editId;
        const uint64_t prevGen=proj.editSaveGen;
        proj.editId=targetEditId;
        proj.editSaveGen=targetGen;
        proj.edit.saveGen=targetGen;
        savedProjects_[idx]=proj;
        savedProjects_[idx].savedEdit=proj.edit;
        savedProjects_[idx].editHistory.clear();
        savedProjects_[idx].groups[0].last.reset();
        const bool ok=write_saved_projects_disk();
        if(!ok){
            if(wroteWle)wuwa_live_timeline::rollback_wle_after_index_fail(wuwa_live_dance::directory,targetEditId,hadPrevWle);
            proj.editId=prevEditId;
            proj.editSaveGen=prevGen;
            proj.edit.saveGen=prevGen;
            savedProjects_[idx]=prevSaved;
            if(!silent)project_toast(zh?"保存失败，请检查文件权限":"Save failed");
            return false;
        }
        proj.savedEdit=proj.edit;
        if(!silent)project_toast(zh?("已保存「"+proj.name+"」"):("Saved "+proj.name));
        return true;
    }

    void revert_project_index(int idx,bool zh){
        if(idx<0||idx>=int(projects_.size())||idx>=int(savedProjects_.size()))return;
        // Preserve live stage slot assignments while restoring saved project metadata, tracks, and .wle edit.
        std::array<std::array<int,2>,3> liveSlots{};
        for(int g=0;g<3;++g)for(int s=0;s<2;++s)liveSlots[g][s]=projects_[idx].groups[g].slots[s];
        projects_[idx]=savedProjects_[idx];
        for(int g=0;g<3;++g)for(int s=0;s<2;++s)projects_[idx].groups[g].slots[s]=liveSlots[g][s];
        projects_[idx].editHistory.clear();
        if(!projects_[idx].editId.empty()){
            wuwa_live_timeline::TimelineEdit diskEdit{};
            const auto st=wuwa_live_timeline::load_wle_for_project(
                wuwa_live_dance::directory,projects_[idx].editId,projects_[idx].editSaveGen,diskEdit);
            if(st==wuwa_live_timeline::WleStatus::Ok||st==wuwa_live_timeline::WleStatus::RecoveredFromBackup||
               st==wuwa_live_timeline::WleStatus::ReadOnlyUnsupported){
                projects_[idx].edit=diskEdit;
                projects_[idx].savedEdit=diskEdit;
            }
        }else{
            projects_[idx].edit={};
            projects_[idx].savedEdit={};
        }
        if(idx==project_){
            const int maxG=(projects_[idx].count-1)/2;
            activate_project(idx,std::min(group_,maxG));
        }
        if(idx==playingProject_)publish_timeline_edit(idx);
        project_toast(zh?"已还原到上次保存":"Reverted to saved version");
    }

    void activate_project(int n,int group){
        auto& m=mmd_;
        auto last=m.last,library=m.library;
        auto playing=m.playing;
        auto preview=m.preview;
        auto phys=m.physics;
        const bool physLoaded=m.loadedPhysics;
        project_=n;group_=group;
        auto& p=projects_[n];
        m=p.groups[group];
        m.last=last;m.library=library;m.playing=playing;m.preview=preview;
        m.physics=std::move(phys);m.loadedPhysics=physLoaded;
        m.picker=-1;m.pendingTrack=-1;m.error.clear();
        m.dancers=std::clamp(p.count-group*2,1,2);
        m.editSide=std::clamp(m.editSide,0,m.dancers-1);
        if(m.dancers==1)m.audioSide=m.cameraSide=0;
        std::snprintf(projectName_,sizeof(projectName_),"%s",p.name.c_str());
        projectMapDragSlot_=-1;
        projectRenaming_=-1;
    }

    bool read_projects(std::istream& input){
        int count=0;std::string version;
        if(!(input>>version>>count>>project_)||(version!="WLP1"&&version!="WLP2"&&version!="WLP3")||count<1||project_<0||project_>=count)return false;
        const bool v2=(version=="WLP2"||version=="WLP3");
        const bool v3=(version=="WLP3");
        for(int i=0;i<count;++i){
            MmdProject p;
            if(!(input>>std::quoted(p.name)>>p.count)||p.count<1||p.count>6||p.name.size()>=128)return false;
            if(v3){
                if(!(input>>std::quoted(p.editId)>>p.editSaveGen))return false;
                if(!p.editId.empty()&&!wuwa_live_timeline::valid_edit_id(p.editId))return false;
            }
            for(int k=0;k<(p.count+1)/2;++k){
                auto& m=p.groups[k];
                m.dancers=std::min(2,p.count-2*k);
                std::string album;
                auto& f=m.source;
                if(!(input>>std::quoted(album)>>m.lens>>m.cameraSide>>m.audioSide>>std::quoted(f.path)>>std::quoted(f.title)))return false;
                if(m.lens<0||m.lens>wuwa_live_dance::max_cast+1||m.cameraSide<0||m.cameraSide>=m.dancers||m.audioSide<0||m.audioSide>=m.dancers)return false;
                if(v2){
                    int m0=0,m1=0,pm=0;
                    if(!(input>>m0>>m1>>pm)||pm<0||pm>2)return false;
                    m.mirror[0]=m0!=0;m.mirror[1]=m1!=0;m.placementMode=pm;
                }
                m.album=std::filesystem::path(std::u8string(album.begin(),album.end()));
                for(auto& c:m.changes)if(!(input>>std::quoted(c)))return false;
                auto read=[&](auto& list,int& a,int* b){
                    int size=0;
                    if(!(input>>size>>a)||size<0||a<-1||a>=size)return false;
                    if(b&&(!(input>>*b)||*b<-1||*b>=size))return false;
                    for(int j=0;j<size;++j){
                        std::string item;
                        if(!(input>>std::quoted(item)))return false;
                        list.push_back(std::move(item));
                    }
                    return true;
                };
                if(!read(f.bodies,m.body[0],m.body+1)||!read(f.faces,m.face[0],m.face+1)||
                   !read(f.lips,m.lip[0],m.lip+1)||!read(f.gazes,m.gaze[0],m.gaze+1)||
                   !read(f.cameras,m.camera,nullptr)||!read(f.sounds,m.audio,nullptr))return false;
            }
            projects_.push_back(std::move(p));
        }
        return true;
    }

    void projects_open(){
        if(!projects_.empty())return;
        bool loaded=false;
        std::ifstream input(projects_file());
        if(input){
            if(read_projects(input))loaded=true;
            else{projectReadError_=true;projects_.clear();}
        }
        if(projects_.empty()){
            for(int i=1;i<=4;++i)projects_.push_back({"项目 "+std::to_string(i)});
            project_=0;
        }
        bool recoveredAny=false,missingAny=false;
        for(auto& p:projects_){
            if(p.editId.empty())continue;
            const auto st=wuwa_live_timeline::load_wle_for_project(
                wuwa_live_dance::directory,p.editId,p.editSaveGen,p.edit);
            if(st==wuwa_live_timeline::WleStatus::RecoveredFromBackup)recoveredAny=true;
            else if(st==wuwa_live_timeline::WleStatus::MissingFile)missingAny=true;
            p.savedEdit=p.edit;
        }
        if(recoveredAny)project_toast("已按上次保存代次恢复精修文件");
        else if(missingAny)project_toast("部分项目精修文件丢失，已按原动作打开");
        savedProjects_=projects_;
        activate_project(project_,0);
        if(!loaded&&!projectReadError_)write_saved_projects_disk();
    }

    int peek_project_physics(const wuwa_live_duo::ActorStage& stage,const MmdPanel& g,int side){
        mmd_.ensure_physics_loaded();
        const int slot=g.slots[side];
        if(slot<0||stage.actors[slot].model<0)return wuwa_live_dance::Automatic;
        const auto key=g.physics_key(stage,side);
        if(const auto it=mmd_.physics.find(key);it!=mmd_.physics.end())return it->second;
        return wuwa_live_dance::Automatic;
    }

    void swap_project_roles(int idxA,int idxB,bool zh){
        auto& p=projects_[project_];
        if(idxA==idxB||idxA<0||idxB<0||idxA>=p.count||idxB>=p.count)return;
        remember_group();
        const int gA=idxA/2,sA=idxA%2,gB=idxB/2,sB=idxB%2;
        int& slotA=p.groups[gA].slots[sA];
        int& slotB=p.groups[gB].slots[sB];
        if(gA==gB){
            std::swap(slotA,slotB);
        }else{
            const int oldA=slotA,oldB=slotB;
            if(oldB>=0&&p.groups[gA].slots[1-sA]==oldB)p.groups[gA].slots[1-sA]=oldA;
            if(oldA>=0&&p.groups[gB].slots[1-sB]==oldA)p.groups[gB].slots[1-sB]=oldB;
            slotA=oldB;
            slotB=oldA;
        }
        activate_project(project_,group_);
        mmd_.error.clear();
        project_toast(zh?("已互换 "+std::to_string(idxA+1)+" 号与 "+std::to_string(idxB+1)+" 号角色")
                        :("Swapped #"+std::to_string(idxA+1)+" and #"+std::to_string(idxB+1)));
    }

    void duplicate_actor_to_new(int srcIdx,bool zh){
        auto& p=projects_[project_];
        if(p.count>=6||srcIdx<0||srcIdx>=p.count)return;
        remember_group();
        const int sg=srcIdx/2,ss=srcIdx%2;
        const MmdPanel src=p.groups[sg];
        const int dstIdx=p.count;
        ++p.count;
        const int dg=dstIdx/2,ds=dstIdx%2;
        auto& dgRef=p.groups[dg];
        if(ds==0){
            dgRef=src;
            dgRef.dancers=1;
            dgRef.slots[0]=-1;dgRef.slots[1]=-1;
            dgRef.mirror[0]=src.mirror[ss];dgRef.mirror[1]=false;
            if(ss==1){
                dgRef.body[0]=src.body[1];dgRef.face[0]=src.face[1];
                dgRef.lip[0]=src.lip[1];dgRef.gaze[0]=src.gaze[1];
                dgRef.changes[0]=src.changes[1];dgRef.changes[4]=src.changes[5];
                dgRef.changes[6]=src.changes[7];dgRef.changes[8]=src.changes[9];
                if(!src.changes[10].empty())dgRef.changes[2]=src.changes[10];
                if(!src.changes[11].empty())dgRef.changes[3]=src.changes[11];
            }
            for(int k:{1,5,7,9,10,11})dgRef.changes[k].clear();
            dgRef.cameraSide=dgRef.audioSide=dgRef.editSide=0;
        }else{
            dgRef.dancers=2;
            dgRef.slots[1]=-1;
            dgRef.mirror[1]=src.mirror[ss];
            if(dg==sg){
                dgRef.body[1]=src.body[ss];dgRef.face[1]=src.face[ss];
                dgRef.lip[1]=src.lip[ss];dgRef.gaze[1]=src.gaze[ss];
                dgRef.changes[1]=src.changes[ss];
                dgRef.changes[5]=src.changes[4+ss];
                dgRef.changes[7]=src.changes[6+ss];
                dgRef.changes[9]=src.changes[8+ss];
                dgRef.changes[10].clear();dgRef.changes[11].clear();
                dgRef.placementMode=1; // Same motion duplicated -> own stage positions!
            }else{
                const auto srcTracks=src.tracks();
                auto eff=[&](int k){return src.changes[k].empty()?srcTracks[k]:src.changes[k]=="-"?"":src.changes[k];};
                if(!eff(ss).empty())dgRef.changes[1]=eff(ss);
                if(!eff(4+ss).empty())dgRef.changes[5]=eff(4+ss);
                if(!eff(6+ss).empty())dgRef.changes[7]=eff(6+ss);
                if(!eff(8+ss).empty())dgRef.changes[9]=eff(8+ss);
                dgRef.changes[10].clear();dgRef.changes[11].clear();
            }
        }
        p.edit.duplicate_actor(srcIdx,dstIdx);
        if(project_==playingProject_)publish_timeline_edit(project_);
        activate_project(project_,dg);
        mmd_.editSide=ds;
        projectSidePane_=ProjectSidePane::Roles;
        partner_filter_.fill(0);partner_picker_page_=0;
        project_toast(zh?"已复制配轨到新演员，请选择角色":"Copied tracks to new actor");
    }

    bool remove_project_actor(int idx,bool zh){
        auto& p=projects_[project_];
        if(p.count<=1||idx<0||idx>=p.count)return false;
        remember_group();
        const int gIdx=idx/2,sIdx=idx%2;
        const int lastGroup=(p.count-1)/2;
        if(gIdx==lastGroup){
            auto& g=p.groups[lastGroup];
            if(p.count%2==0){
                if(sIdx==0){
                    g.slots[0]=g.slots[1];g.slots[1]=-1;
                    g.mirror[0]=g.mirror[1];g.mirror[1]=false;
                    g.body[0]=g.body[1];g.body[1]=-1;
                    g.face[0]=g.face[1];g.face[1]=-1;
                    g.lip[0]=g.lip[1];g.lip[1]=-1;
                    g.gaze[0]=g.gaze[1];g.gaze[1]=-1;
                    g.changes[0]=g.changes[1];
                    g.changes[4]=g.changes[5];
                    g.changes[6]=g.changes[7];
                    g.changes[8]=g.changes[9];
                    if(g.cameraSide==1&&!g.changes[10].empty())g.changes[2]=g.changes[10];
                    if(g.audioSide==1&&!g.changes[11].empty())g.changes[3]=g.changes[11];
                }
                g.dancers=1;g.slots[1]=-1;g.mirror[1]=false;g.audioSide=g.cameraSide=g.editSide=0;
                for(int k:{1,5,7,9,10,11})g.changes[k].clear();
                if(g.selected()||!g.album.empty())g.changes[1]="-";
                --p.count;
            }else{
                g=MmdPanel{};
                --p.count;
            }
        }else{
            p.groups[gIdx].slots[sIdx]=-1;
            p.groups[gIdx].mirror[sIdx]=false;
            for(int k=idx;k<p.count-1;++k){
                p.groups[k/2].slots[k%2]=p.groups[(k+1)/2].slots[(k+1)%2];
                p.groups[k/2].mirror[k%2]=p.groups[(k+1)/2].mirror[(k+1)%2];
            }
            const int lg=(p.count-1)/2,ls=(p.count-1)%2;
            p.groups[lg].slots[ls]=-1;
            p.groups[lg].mirror[ls]=false;
            if(ls==0)p.groups[lg]=MmdPanel{};
            else{
                p.groups[lg].dancers=1;
                for(int k:{1,5,7,9,10,11})p.groups[lg].changes[k].clear();
                p.groups[lg].audioSide=p.groups[lg].cameraSide=p.groups[lg].editSide=0;
            }
            --p.count;
        }
        p.edit.remove_actor(idx);
        if(project_==playingProject_)publish_timeline_edit(project_);
        const int nextGroup=std::min(group_,(p.count-1)/2);
        activate_project(project_,nextGroup);
        mmd_.editSide=std::clamp(mmd_.editSide,0,mmd_.dancers-1);
        project_toast(zh?"已移除演员":"Removed actor");
        return true;
    }

    bool project_slot_used_elsewhere(int slot,int skipGroup,int skipSide) const {
        if(slot<0||projects_.empty())return false;
        const auto& p=projects_[project_];
        const int gCount=(p.count+1)/2;
        for(int g=0;g<gCount;++g){
            const auto& gr=(g==group_)?mmd_:p.groups[g];
            const int dn=std::clamp(p.count-g*2,1,2);
            for(int s=0;s<dn;++s){
                if(g==skipGroup&&s==skipSide)continue;
                if(gr.slots[s]==slot)return true;
            }
        }
        return false;
    }

    static void copy_lead_to_group_side(const MmdPanel& src,MmdPanel& dst,int dstSide){
        dst.body[dstSide]=src.body[0];
        dst.face[dstSide]=src.face[0];
        dst.lip[dstSide]=src.lip[0];
        dst.gaze[dstSide]=src.gaze[0];
        auto resolve_saved=[&](int srcIdx,const wchar_t* fileName)->std::string{
            if(!src.changes[srcIdx].empty())return src.changes[srcIdx];
            if(src.source.empty()&&!src.album.empty()){
                std::error_code ec;
                const auto p=src.album/L"source"/fileName;
                if(std::filesystem::is_regular_file(p,ec))return wuwa_live_mmd::utf8(p);
            }
            return {};
        };
        if(dstSide==0){
            dst.changes[0]=src.changes[0];
            dst.changes[4]=src.changes[4];
            dst.changes[6]=src.changes[6];
            dst.changes[8]=src.changes[8];
        }else{
            dst.changes[1]=resolve_saved(0,L"lead.vmd");
            dst.changes[5]=resolve_saved(4,L"face-a.vmd");
            dst.changes[7]=resolve_saved(6,L"lip-a.vmd");
            dst.changes[9]=resolve_saved(8,L"gaze-a.vmd");
        }
    }

    void sync_lead_motion_to_all(bool zh){
        auto& p=projects_[project_];
        if(p.count<=1)return;
        remember_group();
        const MmdPanel src=p.groups[0];
        const bool hasAlbum=!src.album.empty()&&src.source.empty();
        const bool hasSrc=!src.source.empty();
        const bool hasChg=!src.changes[0].empty()&&src.changes[0]!="-";
        if(!hasAlbum&&!hasSrc&&!hasChg){
            project_toast(zh?"请先为 1 号演员选择动作或舞库":"Pick motion for actor #1 first");
            return;
        }
        const int gCount=(p.count+1)/2;
        if(p.count>=2){
            auto& g0=p.groups[0];
            g0.dancers=2;
            g0.placementMode=1;
            copy_lead_to_group_side(src,g0,1);
            g0.changes[10].clear();g0.changes[11].clear();
            g0.cameraSide=0;g0.audioSide=0;
        }
        for(int gi=1;gi<gCount;++gi){
            auto& g=p.groups[gi];
            const int savedSlots[2]{g.slots[0],g.slots[1]};
            const bool savedMir[2]{g.mirror[0],g.mirror[1]};
            const int dn=std::clamp(p.count-gi*2,1,2);
            g=src;
            g.dancers=dn;
            g.slots[0]=savedSlots[0];g.slots[1]=savedSlots[1];
            g.mirror[0]=savedMir[0];g.mirror[1]=savedMir[1];
            g.placementMode=1;
            g.cameraSide=0;g.audioSide=0;
            g.changes[10].clear();g.changes[11].clear();
            if(dn==2){
                copy_lead_to_group_side(src,g,1);
            }else{
                g.body[1]=g.face[1]=g.lip[1]=g.gaze[1]=-1;
                for(int k:{1,5,7,9})g.changes[k].clear();
            }
            g.last.reset();g.library.reset();g.physics.clear();g.loadedPhysics=false;
        }
        activate_project(project_,group_);
        project_toast(zh?("已同步 1 号舞曲到全部 "+std::to_string(p.count)+" 名演员（各自站位）"):("Synced #1 motion to all "+std::to_string(p.count)+" actors"));
    }

    void add_project_actor(bool zh){
        auto& p=projects_[project_];
        if(p.count>=6)return;
        remember_group();
        const int nextIdx=p.count;
        ++p.count;
        const int ng=nextIdx/2,ns=nextIdx%2;
        if(ns==0&&ng>0){
            p.groups[ng]=MmdPanel{};
        }else if(ns==1){
            auto& g=p.groups[ng];
            g.dancers=2;
            if(g.changes[1]=="-")g.changes[1].clear();
            if(!g.source.empty()&&g.source.bodies.size()>1&&g.body[1]<0&&g.changes[1].empty())
                g.body[1]=1;
            g.changes[10].clear();
            g.changes[11].clear();
        }
        activate_project(project_,ng);
        mmd_.editSide=ns;
        projectSidePane_=ProjectSidePane::Roles;
        partner_filter_.fill(0);partner_picker_page_=0;
        project_toast(zh?("已添加 "+std::to_string(nextIdx+1)+" 号演员，请选择角色"):("Added actor #"+std::to_string(nextIdx+1)));
    }

    void apply_album_to_current_group(const wuwa_live_dance::Entry& entry,const std::pair<int,int>* castPair,bool zh){
        auto& p=projects_[project_];
        auto& m=mmd_;
        m.choose(entry);
        const int minCount=group_*2+entry.dancers;
        if(p.count<minCount&&minCount<=6)p.count=minCount;
        m.dancers=std::clamp(p.count-group_*2,1,2);
        if(entry.dancers==2){
            m.placementMode=2; // Paired choreography -> shared origin by default
        }else if(m.dancers==2){
            m.placementMode=1; // Solo dance on 2 actors -> own stage positions
        }
        if(castPair){
            auto& desk=wuwa_live_duo::desk;
            std::scoped_lock lock(desk.mutex);
            if(!desk.enabled&&!desk.stage.hand){
                const int models[2]{castPair->first,castPair->second};
                for(int s=0;s<entry.dancers;++s){
                    if(!wuwa_live_duo::owns_model(models[s]))return;
                    int slot=m.slots[s];
                    if(slot<0||project_slot_used_elsewhere(slot,group_,s)){
                        constexpr int N=wuwa_live_duo::ActorStage::max_actors;
                        slot=-1;
                        for(int k=0;k<N;++k)if(!project_slot_used_elsewhere(k,group_,s)&&desk.stage.actors[k].model==models[s]){slot=k;break;}
                        if(slot<0)for(int k=0;k<N;++k)if(!project_slot_used_elsewhere(k,group_,s)&&desk.stage.actors[k].model<0){slot=k;break;}
                        if(slot<0)slot=(group_*2+s)%N;
                    }
                    if(desk.stage.actors[slot].model!=models[s]){
                        desk.stage.assign(slot,models[s]);
                        m.created[slot]=desk.stage.actors[slot].session;
                    }
                    m.slots[s]=slot;
                }
                if(m.slots[0]>=0)select_cast(m.slots[0],false);
            }
            project_toast(zh?("已载入并一键选角："+entry.name):("Loaded & cast: "+entry.name));
        }else{
            project_toast(zh?("已载入舞库："+entry.name):("Loaded: "+entry.name));
        }
        remember_group();
    }

    // Native actor card matching WuWaLive avatar_card style + number & mirror badges
    bool draw_project_actor_card(const char* id,int index,const char* name,int role,
                                 uint64_t texture,float width,bool active,bool inGroup,bool mirrored){
        namespace ui=wuwa_live_ui;
        const auto* uv=role>0?wuwa_live_avatars::find(role):nullptr;
        const float img=(std::min)(40.f,(std::max)(24.f,width-14.f));
        const float height=img+ImGui::GetFontSize()*1.45f+16.f;
        const bool clicked=ImGui::InvisibleButton(id,ImVec2(width,height),ImGuiButtonFlags_EnableNav);
        const bool hovered=ImGui::IsItemHovered()||ImGui::IsItemFocused();
        const ImVec2 lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
        auto* draw=ImGui::GetWindowDrawList();
        auto fade=[&](ImU32 col)->ImU32{
            if(inGroup)return col;
            const unsigned a=(col>>IM_COL32_A_SHIFT)&0xffu;
            return (col&0x00ffffffu)|((a*200u/255u)<<IM_COL32_A_SHIFT);
        };
        const ImU32 bg=active?ui::selected_bg_col():hovered?ui::hover_bg_col():IM_COL32(33,43,57,255);
        draw->AddRectFilled(lo,hi,fade(bg),5.f);
        if(active)draw->AddRect(lo,hi,fade(IM_COL32(101,205,220,145)),5.f,0,1.2f);

        {
            ui::FontScope sm(12);
            char numText[8]{};
            std::snprintf(numText,sizeof(numText),"%d",index+1);
            draw->AddText(ImVec2(lo.x+5.f,lo.y+3.f),fade(active?ui::accent_col():IM_COL32(149,169,189,255)),numText);
            if(mirrored){
                const char* mTxt="镜";
                const float mw=ImGui::CalcTextSize(mTxt).x;
                draw->AddText(ImVec2(hi.x-mw-5.f,lo.y+3.f),fade(IM_COL32(240,197,140,255)),mTxt);
            }
        }
        const ImVec2 imgMin(lo.x+(width-img)*.5f,lo.y+6.f);
        const ImVec2 imgMax(imgMin.x+img,imgMin.y+img);
        if(uv&&texture&&avatar_draw_available()){
            draw->AddImageRounded(ImTextureRef(texture),imgMin,imgMax,
                ImVec2(uv->u0,uv->v0),ImVec2(uv->u1,uv->v1),fade(IM_COL32_WHITE),6.f);
        }else{
            draw->AddRectFilled(imgMin,imgMax,fade(IM_COL32(42,55,72,255)),6.f);
            const char* mark="+";
            const auto ms=ImGui::CalcTextSize(mark);
            draw->AddText(ImVec2(imgMin.x+(img-ms.x)*.5f,imgMin.y+(img-ms.y)*.5f),fade(IM_COL32(149,169,189,255)),mark);
        }
        const std::string shown=project_truncate_utf8(name,width-6.f);
        const ImVec2 ns=ImGui::CalcTextSize(shown.c_str());
        const float nx=lo.x+(std::max)(3.f,(width-ns.x)*.5f);
        const float ny=imgMax.y+4.f+ImGui::GetFontSize()*.18f;
        draw->PushClipRect(lo,ImVec2(hi.x-3.f,hi.y),true);
        draw->AddText(ImVec2(nx,ny),fade(role>0?IM_COL32(232,239,246,255):IM_COL32(149,169,189,255)),shown.c_str());
        draw->PopClipRect();
        return clicked;
    }

    // =========================================================================
    // Right Side-Pane (280px when F11 expands 480px -> 760px)
    // =========================================================================
    void draw_project_side_roles(const wuwa_live_duo::ActorStage& stage,uint64_t texture,bool zh,bool ready,bool locked){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& m=mmd_;
        constexpr int N=duo::ActorStage::max_actors;
        const int side=std::clamp(m.editSide,0,m.dancers-1);
        const int slot=m.slots[side];
        const float w=ImGui::GetContentRegionAvail().x;

        ImGui::AlignTextToFramePadding();
        ImGui::Text(zh?"为 %d 号选角":"Cast #%d",group_*2+side+1);
        ImGui::SameLine(w-56.f);
        if(ui::choice(zh?"关闭":"Close",false,{56.f,26.f})){close_project_side_pane();return;}

        if(!ready){
            ui::muted(zh?"进入大世界并启用 WuWaLive 后可选角。":"Enter world & enable WuWaLive to cast.");
            return;
        }
        ImGui::BeginDisabled(locked);
        // 1. Existing actors on stage not assigned to another project actor (quick reuse without spawning duplicate!)
        int empty=-1,onStage=0;
        for(int k=0;k<N;++k){
            if(stage.actors[k].model<0){if(empty<0)empty=k;}
            else if(!project_slot_used_elsewhere(k,group_,side))++onStage;
        }
        if(onStage>0){
            ui::muted(zh?"舞台上的演员（直接复用）":"On stage (reuse)");
            int j=0;
            const float cell=(w-4.f*float(std::min(onStage,2)-1))/float(std::min(onStage,2));
            for(int k=0;k<N;++k){
                const auto& actor=stage.actors[k];
                if(actor.model<0||project_slot_used_elsewhere(k,group_,side))continue;
                if(j%2)ImGui::SameLine(0,4);
                const auto& role=duo::roles[actor.model];
                char lbl[64]{};
                std::snprintf(lbl,sizeof(lbl),"%d·%s##reuse_%d",k+1,zh?role.zh:role.en,k);
                if(ui::choice(lbl,k==slot,{cell,27.f})){
                    m.slots[side]=k;m.created[k]=0;m.error.clear();
                    remember_group();
                    close_project_side_pane();
                    ImGui::EndDisabled();
                    return;
                }
                ++j;
            }
        }

        // 2. One-click cached cast pair for current album (r15 feature!)
        if(const auto* entry=m.selected();entry&&m.source.empty()&&!entry->pairs.empty()){
            ImGui::Separator();
            ui::muted(zh?"一键选角 · 已有缓存组合":"One-click cached cast");
            int shownPairs=0;
            for(const auto& item:entry->pairs){
                const auto [a,b]=item.first;
                const auto valid=[](int k){return duo::owns_model(k);};
                if(!valid(a)||(entry->dancers==2&&!valid(b)))continue;
                std::string lbl=zh?"一键：":"Cast: ";
                lbl+=zh?duo::roles[a].zh:duo::roles[a].en;
                if(entry->dancers==2){lbl+=" / ";lbl+=zh?duo::roles[b].zh:duo::roles[b].en;}
                lbl+="##rcpair_"+std::to_string(shownPairs);
                if(ui::choice(lbl.c_str(),false,{w,27.f})){
                    const std::pair<int,int> pr{a,b};
                    apply_album_to_current_group(*entry,&pr,zh);
                    close_project_side_pane();
                    ImGui::EndDisabled();
                    return;
                }
                if(++shownPairs>=4)break;
            }
        }

        ImGui::Separator();
        const bool own=slot>=0&&slot<N&&m.created[slot]==stage.actors[slot].session&&
            stage.actors[slot].action.empty()&&!stage.actors[slot].held&&!stage.actors[slot].preview;
        const int target=own?slot:empty;
        if(target<0){
            ImGui::TextWrapped("%s",zh?"舞台已满（6 位）。请复用上方舞台演员，或在站位页腾出空位。":"Stage full (6). Reuse an actor above or free a slot in Place.");
            ImGui::EndDisabled();
            return;
        }
        ImGui::SetNextItemWidth(w);
        if(ui::input_with_hint("##mmd_role_q",zh?"搜索角色或服装…":"Search role...",partner_filter_.data(),partner_filter_.size()))
            partner_picker_page_=0;

        const auto q=project_lower_ascii(partner_filter_.data());
        std::vector<int> indices;
        indices.reserve(std::size(duo::roles));
        for(int i=0;i<int(std::size(duo::roles));++i){
            if(!duo::owns_model(i)||!wuwa_live_mmd::supported_model(i))continue;
            const auto& r=duo::roles[i];
            if(!q.empty()&&project_lower_ascii(r.zh).find(q)==std::string::npos
               &&project_lower_ascii(r.en).find(q)==std::string::npos)continue;
            indices.push_back(i);
        }
        if(indices.empty()&&q.empty())ui::muted(zh?"暂无已确认持有的角色或服装":"No confirmed characters or outfits.");
        constexpr size_t cols=3,perPage=12;
        const size_t pages=indices.empty()?1:(indices.size()+perPage-1)/perPage;
        if(partner_picker_page_>=pages)partner_picker_page_=pages-1;
        const float cell=(w-float(cols-1)*5.f)/float(cols);
        const size_t begin=partner_picker_page_*perPage;
        const size_t end=(std::min)(indices.size(),begin+perPage);
        const int curModel=slot>=0?stage.actors[slot].model:-1;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(5.f,5.f));
        for(size_t k=begin;k<end;++k){
            if((k-begin)%cols)ImGui::SameLine();
            const int idx=indices[k];
            const auto& r=duo::roles[idx];
            char id[32]{};
            std::snprintf(id,sizeof(id),"##mrgrid_%d",idx);
            if(avatar_card(id,zh?r.zh:r.en,r.id,texture,cell,idx==curModel)){
                auto& desk=duo::desk;
                std::scoped_lock lock(desk.mutex);
                auto& live=desk.stage;
                if(!desk.enabled&&!live.hand&&live.actors[target].revision==stage.actors[target].revision){
                    live.assign(target,idx);
                    m.slots[side]=target;
                    m.created[target]=live.actors[target].session;
                    m.error.clear();
                    select_cast(target,false);
                    remember_group();
                    project_toast(zh?("已选角色："+std::string(r.zh)):("Cast: "+std::string(r.en)));
                    close_project_side_pane();
                }
            }
        }
        ImGui::PopStyleVar();
        if(indices.empty())ui::muted(zh?"没有匹配的角色":"No matching roles");
        if(pages>1)ui::pager("##mmd_role_pages",partner_picker_page_,indices.size(),perPage,zh);
        ImGui::EndDisabled();
    }

    void draw_duet_placement(float w,bool zh,bool locked){
        namespace ui=wuwa_live_ui;
        auto& m=mmd_;
        const bool ownNow=m.resolved_own_stage();
        const float half=(w-6.f)*.5f;
        ImGui::BeginDisabled(locked);
        if(ui::choice(zh?"舞台站位":"Own spots",ownNow,{half,27.f})){
            m.placementMode=1;
            wuwa_live_dance::player.keepStagePlacement.store(true);
            remember_group();
            project_toast(zh?"舞台站位：分开跳不重合":"Own spots: no overlap");
        }
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"两人按各自摆放位置独立起舞，跳同一支舞不会重合":"Each dancer dances at their own spot");
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"VMD 原站位":"VMD positions",!ownNow,{half,27.f})){
            m.placementMode=2;
            wuwa_live_dance::player.keepStagePlacement.store(false);
            remember_group();
            project_toast(zh?"VMD 原站位：适配双人舞":"VMD positions for duets");
        }
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"两人对齐同一原点，适合探戈/牵手等双人编舞":"Align pair to one origin for duets");
        ImGui::EndDisabled();
    }

    void draw_project_side_stage(const wuwa_live_duo::ActorStage& stage,uint64_t texture,bool zh,bool locked){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& p=projects_[project_];
        auto& m=mmd_;
        const float w=ImGui::GetContentRegionAvail().x;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(zh?"演员站位":"Stage placement");
        ImGui::SameLine(w-56.f);
        if(ui::choice(zh?"完成":"Done",false,{56.f,26.f})){close_project_side_pane();return;}

        // 1. Formation mode: Own stage vs Shared origin (only relevant for 2-actor duets; 3-6 actors always use own spots)
        if(p.count==2){
            draw_duet_placement(w,zh,locked);
        }else if(p.count>=3){
            ui::muted(zh?"多人同台自动按各自站位独立起舞":"Multi-actor projects always dance at each actor's own spot");
        }

        // 2. Map toolbar: Snap, 3D Guide Marker, Face Origin
        auto& guide=duo::desk.guide_origin;
        const bool showingGuide=stage.origin!=0&&guide.load()==stage.origin;
        const float third=(w-8.f)/3.f;
        if(ui::choice(zh?"吸附 10cm":"Snap 10cm",projectMapSnap_,{third,25.f}))projectMapSnap_=!projectMapSnap_;
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"坐标轴":"3D Axis",showingGuide,{third,25.f}))guide.store(showingGuide?0:stage.origin);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"在游戏内显示红绿蓝起点坐标轴":"Show 3D origin axis in game");
        ImGui::SameLine(0,4);
        ImGui::BeginDisabled(locked);
        if(ui::choice(zh?"朝向原点":"Face 0",false,{third,25.f})){
            auto edited=stage;
            for(int k=0;k<duo::ActorStage::max_actors;++k)if(edited.actors[k].model>=0&&(edited.actors[k].side!=0.f||edited.actors[k].forward!=0.f))
                edited.actors[k].yaw=project_wrap_deg(std::atan2(-edited.actors[k].side,-edited.actors[k].forward)*57.2957795f);
            std::scoped_lock lock(duo::desk.mutex);
            if(!duo::desk.enabled&&!duo::desk.stage.hand)duo::desk.stage.apply_positions(edited);
        }
        ImGui::EndDisabled();

        // 3. Interactive 2D Draggable Map
        const float mapH=186.f;
        const float extent=350.f;
        const ImVec2 top=ImGui::GetCursorScreenPos();
        const ImVec2 bot(top.x+w,top.y+mapH);
        const ImVec2 originPx(top.x+w*.5f,top.y+mapH*.78f);
        const float scaleX=(w-28.f)/(extent*2.f);
        const float scaleY=(mapH-30.f)/(extent*1.4f);
        const float scale=(std::min)(scaleX,scaleY);
        auto toScreen=[&](float side,float fwd){return ImVec2(originPx.x+side*scale,originPx.y-fwd*scale);};

        ImGui::InvisibleButton("##mmd_stage_2d",{w,mapH},ImGuiButtonFlags_MouseButtonLeft);
        const ImVec2 mouse=ImGui::GetIO().MousePos;
        auto edited=stage;
        bool mutated=false;
        if(!locked&&ImGui::IsItemClicked(0)){
            int hitSlot=-1,hitActorIdx=-1;
            float best=22.f;
            for(int i=0;i<p.count;++i){
                const int g=i/2,s=i%2;
                const int slot=(g==group_)?m.slots[s]:p.groups[g].slots[s];
                if(slot<0||slot>=duo::ActorStage::max_actors||stage.actors[slot].model<0)continue;
                const auto pt=toScreen(stage.actors[slot].side,stage.actors[slot].forward);
                const float dist=std::hypot(mouse.x-pt.x,mouse.y-pt.y);
                if(dist<best){best=dist;hitSlot=slot;hitActorIdx=i;}
            }
            if(hitSlot>=0){
                projectMapDragSlot_=hitSlot;
                projectMapDragMouse_=mouse;
                projectMapDragSide_=stage.actors[hitSlot].side;
                projectMapDragFwd_=stage.actors[hitSlot].forward;
                const int hg=hitActorIdx/2,hs=hitActorIdx%2;
                if(hg!=group_){remember_group();activate_project(project_,hg);}
                m.editSide=hs;
            }
        }
        if(!locked&&projectMapDragSlot_>=0&&ImGui::IsItemActive()&&ImGui::IsMouseDown(0)){
            float nx=projectMapDragSide_+(mouse.x-projectMapDragMouse_.x)/scale;
            float ny=projectMapDragFwd_-(mouse.y-projectMapDragMouse_.y)/scale;
            if(projectMapSnap_){nx=std::round(nx/10.f)*10.f;ny=std::round(ny/10.f)*10.f;}
            nx=std::clamp(nx,-duo::ActorStage::extent,duo::ActorStage::extent);
            ny=std::clamp(ny,-duo::ActorStage::extent,duo::ActorStage::extent);
            if(edited.actors[projectMapDragSlot_].side!=nx||edited.actors[projectMapDragSlot_].forward!=ny){
                edited.actors[projectMapDragSlot_].side=nx;
                edited.actors[projectMapDragSlot_].forward=ny;
                mutated=true;
            }
        }
        if(!ImGui::IsMouseDown(0))projectMapDragSlot_=-1;

        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(top,bot,IM_COL32(13,21,32,255),6.f);
        draw->AddRect(top,bot,IM_COL32(47,59,76,255),6.f);
        draw->PushClipRect(top,bot,true);
        for(int g=-5;g<=5;++g){
            const float gx=originPx.x+float(g)*100.f*scale;
            const float gy=originPx.y-float(g)*100.f*scale;
            draw->AddLine(ImVec2(gx,top.y),ImVec2(gx,bot.y),g==0?IM_COL32(54,82,102,255):IM_COL32(29,44,62,255));
            draw->AddLine(ImVec2(top.x,gy),ImVec2(bot.x,gy),g==0?IM_COL32(54,82,102,255):IM_COL32(29,44,62,255));
        }
        draw->AddCircleFilled(originPx,10.f,IM_COL32(44,39,36,255),20);
        draw->AddCircle(originPx,10.f,IM_COL32(240,197,140,255),20,1.5f);
        {
            ui::FontScope mf(12);
            const char* oTxt=zh?"起":"0";
            const auto os=ImGui::CalcTextSize(oTxt);
            draw->AddText(ImVec2(originPx.x-os.x*.5f,originPx.y-os.y*.5f),IM_COL32(240,197,140,255),oTxt);
        }
        if(p.count==2&&m.slots[0]>=0&&m.slots[1]>=0&&edited.actors[m.slots[0]].model>=0&&edited.actors[m.slots[1]].model>=0){
            const auto p0=toScreen(edited.actors[m.slots[0]].side,edited.actors[m.slots[0]].forward);
            const auto p1=toScreen(edited.actors[m.slots[1]].side,edited.actors[m.slots[1]].forward);
            draw->AddLine(p0,p1,IM_COL32(240,197,140,175),1.5f);
            char distBuf[32]{};
            std::snprintf(distBuf,sizeof(distBuf),"%.0f cm",
                std::hypot(edited.actors[m.slots[0]].side-edited.actors[m.slots[1]].side,
                           edited.actors[m.slots[0]].forward-edited.actors[m.slots[1]].forward));
            ui::FontScope mf(12);
            draw->AddText(ImVec2(top.x+7.f,top.y+5.f),IM_COL32(240,197,140,255),distBuf);
        }
        for(int i=0;i<p.count;++i){
            const int g=i/2,s=i%2;
            const int slot=(g==group_)?m.slots[s]:p.groups[g].slots[s];
            if(slot<0||slot>=duo::ActorStage::max_actors||edited.actors[slot].model<0)continue;
            const auto& ac=edited.actors[slot];
            const auto pt=toScreen(ac.side,ac.forward);
            const bool isSel=(g==group_&&s==m.editSide);
            const bool inCur=(p.count>2||g==group_);
            const float rad=14.f;
            const auto* uv=wuwa_live_avatars::find(duo::roles[ac.model].id);
            if(uv&&texture&&avatar_draw_available()){
                draw->AddImageRounded(ImTextureRef(texture),ImVec2(pt.x-rad,pt.y-rad),ImVec2(pt.x+rad,pt.y+rad),
                    ImVec2(uv->u0,uv->v0),ImVec2(uv->u1,uv->v1),inCur?IM_COL32_WHITE:IM_COL32(255,255,255,115),rad);
            }else{
                draw->AddCircleFilled(pt,rad,IM_COL32(34,65,83,inCur?255:120),20);
            }
            draw->AddCircle(pt,rad,isSel?ui::accent_col():IM_COL32(180,204,224,inCur?210:110),20,isSel?2.2f:1.3f);
            const ImVec2 badge(pt.x+rad-3.f,pt.y+rad-3.f);
            draw->AddCircleFilled(badge,7.5f,isSel?ui::accent_col():IM_COL32(47,59,76,255),14);
            ui::FontScope mf(12);
            char nb[4]{};std::snprintf(nb,sizeof(nb),"%d",i+1);
            const auto ns=ImGui::CalcTextSize(nb);
            draw->AddText(ImVec2(badge.x-ns.x*.5f,badge.y-ns.y*.5f),isSel?IM_COL32(11,28,34,255):IM_COL32(232,239,246,255),nb);
        }
        draw->PopClipRect();

        // 4. Current Actor X / Y / Height Z / Yaw sliders + +/- 1cm/1deg buttons!
        const int curSide=std::clamp(m.editSide,0,m.dancers-1);
        const int curSlot=m.slots[curSide];
        if(curSlot>=0&&curSlot<duo::ActorStage::max_actors&&edited.actors[curSlot].model>=0){
            auto& ac=edited.actors[curSlot];
            ImGui::BeginDisabled(locked);
            auto axisRow=[&](const char* key,const char* label,float& val,float lo,float hi,const char* unit,bool accentLabel){
                ImGui::PushID(key);
                if(accentLabel)ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ui::FontScope f(12);
                ImGui::TextUnformatted(label);
                if(accentLabel)ImGui::PopStyleColor();
                char vBuf[24]{};
                std::snprintf(vBuf,sizeof(vBuf),"%.0f%s",val,unit);
                ImGui::SameLine(w-ImGui::CalcTextSize(vBuf).x);
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ImGui::TextUnformatted(vBuf);
                ImGui::PopStyleColor();
                float v=val;
                bool ch=ui::slider("##s",&v,lo,hi,w-58.f);
                ImGui::SameLine(0,4);
                if(ui::choice("-",false,{25.f,24.f})){v=std::clamp(v-1.f,lo,hi);ch=true;}
                ImGui::SameLine(0,4);
                if(ui::choice("+",false,{25.f,24.f})){v=std::clamp(v+1.f,lo,hi);ch=true;}
                if(ch){val=v;mutated=true;}
                ImGui::PopID();
            };
            char xLabel[40]{};
            std::snprintf(xLabel,sizeof(xLabel),zh?"%d 号左右 X":"#%d X",group_*2+curSide+1);
            axisRow("ax",xLabel,ac.side,-duo::ActorStage::extent,duo::ActorStage::extent," cm",false);
            axisRow("ay",zh?"前后 Y":"Forward Y",ac.forward,-duo::ActorStage::extent,duo::ActorStage::extent," cm",false);
            axisRow("az",zh?"上下高度 Z":"Height Z",ac.height,-duo::ActorStage::elevation,duo::ActorStage::elevation," cm",true);
            axisRow("aw",zh?"朝向 Yaw":"Yaw",ac.yaw,-180.f,180.f,"°",false);
            ImGui::EndDisabled();
        }else{
            ui::muted(zh?"请先为当前演员选角":"Cast current actor first");
        }

        // 5. Presets: Line / Arc / Circle / Zero Z
        const int occ=edited.occupied();
        const bool multi=(occ&(occ-1))!=0;
        const float qW=(w-12.f)/4.f;
        ImGui::BeginDisabled(locked);
        ImGui::BeginDisabled(!multi);
        if(ui::choice(zh?"并肩":"Line",false,{qW,26.f})){edited.arrange(occ,0);mutated=true;}
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"合影":"Arc",false,{qW,26.f})){edited.arrange(occ,1);mutated=true;}
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"围圈":"Ring",false,{qW,26.f})){edited.arrange(occ,2);mutated=true;}
        ImGui::EndDisabled();
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"归零Z":"Zero Z",false,{qW,26.f})){
            for(int k=0;k<duo::ActorStage::max_actors;++k)if(edited.actors[k].model>=0)edited.actors[k].height=0.f;
            mutated=true;
        }
        ImGui::EndDisabled();

        if(mutated&&!locked){
            std::scoped_lock lock(duo::desk.mutex);
            if(!duo::desk.enabled&&!duo::desk.stage.hand)duo::desk.stage.apply_positions(edited);
        }
    }

    void draw_project_side_library(bool zh,bool ready,bool locked){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& m=mmd_;
        const float w=ImGui::GetContentRegionAvail().x;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(zh?"已有舞库":"Dance library");
        ImGui::SameLine(w-56.f);
        if(ui::choice(zh?"关闭":"Close",false,{56.f,26.f})){close_project_side_pane();return;}

        ImGui::SetNextItemWidth(w-60.f);
        ui::input_with_hint("##mmd_lib_q",zh?"搜索舞库…":"Search...",projectLibFilter_,sizeof(projectLibFilter_));
        ImGui::SameLine(0,5);
        ImGui::BeginDisabled(locked);
        if(ui::choice(zh?"刷新":"Ref",false,{55.f,30.f}))m.submit({});
        ImGui::EndDisabled();

        if(!m.library||m.library->library.empty()){
            ui::muted(zh?"暂无已导入舞库，点「批量导入」添加 ZIP / VMD。":"No albums yet. Click Import to add ZIP / VMD.");
            return;
        }
        ui::muted(zh?"载入旧舞库缓存，或点下方一键选角秒播":"Load album or one-click cached cast");
        const auto q=project_lower_ascii(projectLibFilter_);
        ImGui::BeginChild("##mmd_lib_list",{w,380.f},ImGuiChildFlags_None);
        int shown=0;
        for(const auto& e:m.library->library){
            if(!q.empty()&&project_lower_ascii(e.name).find(q)==std::string::npos)continue;
            ++shown;
            ImGui::PushID(&e);
            const bool isSel=m.source.empty()&&e.folder==m.album;
            std::string title=(e.dancers==2?(zh?"[双] ":"[2] "):(zh?"[单] ":"[1] "))+e.name;
            ImGui::BeginDisabled(locked);
            if(ui::choice(project_truncate_utf8(title,w-18.f).c_str(),isSel,{w-8.f,28.f})){
                apply_album_to_current_group(e,nullptr,zh);
                close_project_side_pane();
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s (%zu)",e.name.c_str(),e.pairs.size());
            // Cached cast one-click buttons (r15 feature!)
            if(ready&&!e.pairs.empty()){
                int pCount=0;
                for(const auto& item:e.pairs){
                    const auto [a,b]=item.first;
                    const auto valid=[](int k){return duo::owns_model(k);};
                    if(!valid(a)||(e.dancers==2&&!valid(b)))continue;
                    std::string pl=zh?"  一键选角：":"  Cast: ";
                    pl+=zh?duo::roles[a].zh:duo::roles[a].en;
                    if(e.dancers==2){pl+=" / ";pl+=zh?duo::roles[b].zh:duo::roles[b].en;}
                    pl+="##lp_"+std::to_string(pCount);
                    if(ui::choice(project_truncate_utf8(pl,w-18.f).c_str(),false,{w-8.f,24.f})){
                        const std::pair<int,int> pr{a,b};
                        apply_album_to_current_group(e,&pr,zh);
                        close_project_side_pane();
                    }
                    if(++pCount>=2)break;
                }
            }
            ImGui::EndDisabled();
            ImGui::Separator();
            ImGui::PopID();
        }
        if(!shown)ui::muted(zh?"没有匹配的舞库曲目":"No matching albums");
        ImGui::EndChild();
    }

    // =========================================================================
    // Main Column Card 1 (Saved Projects + Actor Strip) & Card 2 (6 Tracks)
    // =========================================================================
    void draw_project_card1_and_card2(const wuwa_live_duo::ActorStage& stage,uint64_t texture,bool zh,bool ready,bool busy){
        (void)ready;
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        namespace mm=wuwa_live_mmd;
        auto& p=projects_[project_];
        auto& m=mmd_;
        const bool locked=busy||stage.hand!=0;

        // Keep slot mapping clean against live stage across all project groups
        constexpr int N=duo::ActorStage::max_actors;
        if(m.dancers==2&&m.slots[1]==m.slots[0])m.slots[1]=-1;
        for(int s=0;s<m.dancers;++s){
            if(m.slots[s]>=0&&(m.slots[s]>=N||stage.actors[m.slots[s]].model<0))m.slots[s]=-1;
        }
        for(int gi=0;gi<(p.count+1)/2;++gi){
            if(gi==group_)continue;
            const int dn=std::clamp(p.count-gi*2,1,2);
            for(int s=0;s<dn;++s){
                int& sl=p.groups[gi].slots[s];
                if(sl>=0&&(sl>=N||stage.actors[sl].model<0))sl=-1;
            }
        }
        m.editSide=std::clamp(m.editSide,0,m.dancers-1);

        // ---------------------------------------------------------------------
        // CARD 1: Saved Projects Bar (4 visible + All ▾ + New + Save) + Actors
        // ---------------------------------------------------------------------
        if(ui::section("##mmd_card_projects")){
            const float w=ImGui::GetContentRegionAvail().x;
            const int total=int(projects_.size());
            const int visCount=(std::min)(4,total);
            const int winStart=std::max(0,std::min(project_-3,total-visCount));
            const float rightBtns=28.f+4.f+28.f+4.f+52.f+4.f; // ▾ + + + 保存
            const float tabW=(w-rightBtns-4.f*float(std::max(0,visCount-1)))/float(std::max(1,visCount));

            for(int off=0;off<visCount;++off){
                const int i=winStart+off;
                if(off)ImGui::SameLine(0,4);
                ImGui::PushID(100+i);
                const bool active=(i==project_);
                if(projectRenaming_==i&&!locked){
                    if(projectRenameFocus_){ImGui::SetKeyboardFocusHere();projectRenameFocus_=false;}
                    ImGui::SetNextItemWidth(tabW);
                    const bool enter=ImGui::InputText("##ren",projectName_,sizeof(projectName_),
                        ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
                    if(enter||ImGui::IsItemDeactivatedAfterEdit()){
                        if(projectName_[0]){
                            projects_[i].name=projectName_;
                            if(i==project_)remember_group();
                        }
                        projectRenaming_=-1;
                    }else if(ImGui::IsItemDeactivated()){
                        projectRenaming_=-1;
                    }
                }else{
                    const bool dirty=is_project_dirty(i);
                    std::string shown=project_truncate_utf8(projects_[i].name+(dirty?"*":""),tabW-8.f);
                    ImGui::BeginDisabled(locked&&!active);
                    if(ui::choice((shown+"###ptab").c_str(),active,{tabW,30.f})){
                        if(!active&&!locked){
                            remember_group();
                            activate_project(i,0);
                            close_project_side_pane();
                        }
                    }
                    if(ImGui::IsItemHovered()){
                        if(active&&!locked&&ImGui::IsMouseDoubleClicked(0)){
                            projectRenaming_=i;projectRenameFocus_=true;
                            std::snprintf(projectName_,sizeof(projectName_),"%s",projects_[i].name.c_str());
                        }
                        if(!ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopupId))
                            ImGui::SetTooltip("%s",zh?"双击改名 · 右键保存 / 另存 / 还原 / 删除":"Double-click rename / Right-click menu");
                    }
                    if(!locked&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)&&ImGui::IsMouseClicked(ImGuiMouseButton_Right)){
                        ImGui::OpenPopup("##proj_ctx");
                    }
                    ImGui::EndDisabled();
                    if(!locked&&ImGui::BeginPopup("##proj_ctx")){
                        if(i!=project_){remember_group();activate_project(i,0);}
                        const bool d=is_project_dirty(i);
                        ImGui::TextDisabled("%s%s",projects_[i].name.c_str(),d?(zh?" · 未保存":" *"):"");
                        ImGui::Separator();
                        if(ImGui::Selectable(zh?"保存当前项目":"Save project"))save_project_index(i,zh);
                        if(ImGui::Selectable(zh?"重命名":"Rename")){
                            projectRenaming_=i;projectRenameFocus_=true;
                            std::snprintf(projectName_,sizeof(projectName_),"%s",projects_[i].name.c_str());
                        }
                        if(ImGui::Selectable(zh?"另存为新项目":"Duplicate")){
                            remember_group();
                            MmdProject copy=projects_[i];
                            copy.name+=zh?" 副本":" Copy";
                            copy.editHistory.clear();
                            for(auto& g:copy.groups){g.slots[0]=g.slots[1]=-1;g.last.reset();g.library.reset();}
                            if(!copy.editId.empty()||!copy.edit.empty()){
                                copy.editId=wuwa_live_timeline::generate_edit_id();
                                copy.editSaveGen=1ull;
                                copy.edit.saveGen=1ull;
                                bool hadPrev=false;
                                if(wuwa_live_timeline::write_wle_atomic(
                                       wuwa_live_dance::directory,copy.editId,copy.edit,1ull,hadPrev)==wuwa_live_timeline::WleStatus::Ok){
                                    copy.savedEdit=copy.edit;
                                }else{
                                    copy.editId.clear();copy.editSaveGen=0;
                                }
                            }
                            projects_.push_back(copy);
                            savedProjects_.push_back(copy);
                            activate_project(int(projects_.size())-1,0);
                            write_saved_projects_disk();
                            project_toast(zh?("已另存为「"+copy.name+"」"):("Duplicated "+copy.name));
                        }
                        if(d&&ImGui::Selectable(zh?"还原到上次保存":"Revert to saved"))revert_project_index(i,zh);
                        ImGui::Separator();
                        ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(240,161,156,255));
                        if(ImGui::Selectable(zh?"删除项目（保留舞库）":"Delete project")){
                            projects_.erase(projects_.begin()+i);
                            if(i<int(savedProjects_.size()))savedProjects_.erase(savedProjects_.begin()+i);
                            if(projects_.empty()){
                                projects_.push_back({zh?"项目 1":"Project 1"});
                                savedProjects_=projects_;
                            }
                            activate_project(std::min(i,int(projects_.size())-1),0);
                            write_saved_projects_disk();
                            project_toast(zh?"已删除项目":"Project deleted");
                        }
                        ImGui::PopStyleColor();
                        ImGui::EndPopup();
                    }
                }
                ImGui::PopID();
            }

            // All Projects button (uses guaranteed msyh glyph)
            ImGui::SameLine(0,4);
            ImGui::BeginDisabled(locked);
            if(ui::choice("…##all_proj",total>4,{28.f,30.f}))ImGui::OpenPopup("##all_proj_popup");
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"全部项目列表":"All projects");
            if(ImGui::BeginPopup("##all_proj_popup")){
                ImGui::TextDisabled(zh?"全部项目（%d 个）":"All projects (%d)",total);
                ImGui::Separator();
                for(int i=0;i<total;++i){
                    char row[180]{};
                    std::snprintf(row,sizeof(row),"%s%s  (%d%s)##ap_%d",
                        projects_[i].name.c_str(),is_project_dirty(i)?"*":"",
                        projects_[i].count,zh?"人":"p",i);
                    if(ImGui::Selectable(row,i==project_)){
                        if(i!=project_){remember_group();activate_project(i,0);close_project_side_pane();}
                    }
                }
                ImGui::Separator();
                if(ImGui::Selectable(zh?"+ 新建项目":"+ New project")){
                    remember_group();
                    MmdProject np{zh?("项目 "+std::to_string(projects_.size()+1)):("Project "+std::to_string(projects_.size()+1))};
                    projects_.push_back(np);
                    savedProjects_.push_back(np);
                    activate_project(int(projects_.size())-1,0);
                    write_saved_projects_disk();
                }
                ImGui::EndPopup();
            }

            // New Project + button
            ImGui::SameLine(0,4);
            if(ui::choice("+##pnew",false,{28.f,30.f})){
                remember_group();
                MmdProject np{zh?("项目 "+std::to_string(projects_.size()+1)):("Project "+std::to_string(projects_.size()+1))};
                projects_.push_back(np);
                savedProjects_.push_back(np);
                activate_project(int(projects_.size())-1,0);
                write_saved_projects_disk();
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"新建项目":"New project");

            // Explicit Manual Save button (保存 / 保存*)
            ImGui::SameLine(0,4);
            const bool curDirty=is_project_dirty(project_);
            if(ui::choice(curDirty?(zh?"保存*##psave":"Save*##psave"):(zh?"保存##psave":"Save##psave"),curDirty,{52.f,30.f})){
                save_project_index(project_,zh);
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"保存当前项目配置到本地":"Save project");
            ImGui::EndDisabled();

            // Actor Strip (1..6 + Add button, flat project model — no group split!)
            const bool canAdd=p.count<6;
            const int items=p.count+(canAdd?1:0);
            const int cols=std::clamp(items,4,6);
            const float cardW=(w-6.f*float(cols-1))/float(cols);
            for(int i=0;i<p.count;++i){
                if(i)ImGui::SameLine(0,6);
                const int gi=i/2,si=i%2;
                const auto& gRef=(gi==group_)?m:p.groups[gi];
                const int slot=gRef.slots[si];
                const bool hasRole=slot>=0&&slot<duo::ActorStage::max_actors&&stage.actors[slot].model>=0;
                const int roleId=hasRole?duo::roles[stage.actors[slot].model].id:0;
                const char* roleName=hasRole?(zh?duo::roles[stage.actors[slot].model].zh:duo::roles[stage.actors[slot].model].en):(zh?"选角色":"Cast");
                const bool active=(gi==group_&&si==m.editSide);

                ImGui::PushID(200+i);
                const bool clicked=draw_project_actor_card("##acard",i,roleName,roleId,texture,cardW,active,true,gRef.mirror[si]);
                if(clicked&&!locked){
                    const bool wasActive=active;
                    if(gi!=group_){remember_group();activate_project(project_,gi);}
                    m.editSide=si;
                    if(wasActive||!hasRole){
                        projectSidePane_=ProjectSidePane::Roles;
                        partner_filter_.fill(0);partner_picker_page_=0;
                    }
                }
                if(ImGui::IsItemHovered()&&!ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopupId)){
                    ImGui::SetTooltip("%s",zh?"左键切换/选角 · 右键换角 / 互换 / 复制 / 同步全员 / 镜像 / 物理 / 移除":"Left: select/cast · Right: actor menu");
                }
                if(!locked&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)&&ImGui::IsMouseClicked(ImGuiMouseButton_Right)){
                    ImGui::OpenPopup("##actor_ctx");
                }
                if(!locked&&ImGui::BeginPopup("##actor_ctx")){
                    if(gi!=group_){remember_group();activate_project(project_,gi);}
                    m.editSide=si;
                    ImGui::TextDisabled("%d %s · %s",i+1,zh?"号":"#",roleName);
                    ImGui::Separator();
                    if(ImGui::Selectable(zh?"更换角色":"Change role")){
                        projectSidePane_=ProjectSidePane::Roles;
                        partner_filter_.fill(0);partner_picker_page_=0;
                    }
                    for(int o=0;o<p.count;++o){
                        if(o==i)continue;
                        char sw[48]{};
                        std::snprintf(sw,sizeof(sw),zh?"与 %d 号互换角色##sw%d":"Swap with #%d##sw%d",o+1,o);
                        if(ImGui::Selectable(sw))swap_project_roles(i,o,zh);
                    }
                    if(p.count<6&&ImGui::Selectable(zh?"复制配轨到新演员":"Duplicate tracks to new"))
                        duplicate_actor_to_new(i,zh);
                    if(p.count>=2&&ImGui::Selectable(zh?"同步 1 号舞曲到全员":"Sync #1 motion to all"))
                        sync_lead_motion_to_all(zh);
                    ImGui::Separator();
                    char mLbl[64]{};
                    std::snprintf(mLbl,sizeof(mLbl),zh?"动作镜像（反方向）  %s":"Mirror motion  %s",
                        m.mirror[si]?(zh?"[开]":"[On]"):(zh?"[关]":"[Off]"));
                    if(ImGui::Selectable(mLbl,m.mirror[si])){
                        m.mirror[si]=!m.mirror[si];
                        if(auto ens=wuwa_live_dance::player.ensemble.load()){
                            for(int k=0;k<ens->count;++k)if(ens->members[k].stageSlot==m.slots[si])wuwa_live_dance::player.mirror[k].store(m.mirror[si]);
                        }else{
                            wuwa_live_dance::player.mirror[si].store(m.mirror[si]);
                        }
                        remember_group();
                        project_toast(m.mirror[si]?(zh?"已开启左右镜像":"Mirror on"):(zh?"已关闭镜像":"Mirror off"));
                    }
                    ImGui::TextDisabled("%s",zh?"衣发物理":"Cloth & hair physics");
                    const char* pLabels[3]{zh?"自动":"Auto",zh?"原生":"Native",zh?"自研":"Local"};
                    const int curChoice=hasRole?m.choiceFor(stage,si):wuwa_live_dance::Automatic;
                    const int curModel=hasRole?stage.actors[slot].model:-1;
                    const bool nativeReady=wuwa_live_mmd::native_package_ready();
                    ImGui::BeginDisabled(!hasRole);
                    for(int pm=0;pm<3;++pm){
                        if(pm)ImGui::SameLine(0,4);
                        char pb[32]{};std::snprintf(pb,sizeof(pb),"%s##pm%d",pLabels[pm],pm);
                        if(mmd_physics_choice(pb,pm,curChoice,nativeReady,curModel,{52.f,24.f},zh)){
                            m.choiceFor(stage,si)=pm;
                            m.savePhysics();
                            project_toast(zh?("物理："+std::string(pLabels[pm])):("Physics: "+std::string(pLabels[pm])));
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::Separator();
                    if(hasRole&&ImGui::Selectable(zh?"清空选角（保留轨道）":"Clear role (keep tracks)")){
                        m.slots[si]=-1;remember_group();
                        project_toast(zh?"已清空选角":"Cleared role");
                    }
                    if(p.count>1){
                        ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(240,161,156,255));
                        if(ImGui::Selectable(zh?"移除此演员":"Remove actor"))remove_project_actor(i,zh);
                        ImGui::PopStyleColor();
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if(canAdd){
                ImGui::SameLine(0,6);
                const float img=(std::min)(40.f,(std::max)(24.f,cardW-14.f));
                const float cardH=img+ImGui::GetFontSize()*1.45f+16.f;
                ImGui::BeginDisabled(locked);
                if(ui::choice("+##add_actor",false,{cardW,cardH}))add_project_actor(zh);
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"添加演员（最多 6 位）":"Add actor (up to 6)");
                ImGui::EndDisabled();
            }

            if(p.count==2)draw_duet_placement(ImGui::GetContentRegionAvail().x,zh,locked);
            else if(p.count>2)ui::muted(zh?"未指定动作的演员自动跟随 1 号":"Unassigned motions follow #1");
            if(!projectNotice_.empty()&&GetTickCount64()<projectNoticeUntil_){
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ui::FontScope nf(12);
                ImGui::TextWrapped("%s",projectNotice_.c_str());
                ImGui::PopStyleColor();
            }
            if(projectReadError_)ui::muted(zh?"项目文件损坏，本次不会覆盖原文件。":"Project file unreadable; existing file kept.");
            else if(projectWriteError_)ui::muted(zh?"项目保存失败，请检查文件权限。":"Could not write projects file.");
        }
        ui::end_section();

        // ---------------------------------------------------------------------
        // CARD 2: Current Actor's 6 Clean Tracks + Library / Import + Stage / Settings
        // ---------------------------------------------------------------------
        if(ui::section("##mmd_card_tracks")){
            const float w=ImGui::GetContentRegionAvail().x;
            const int side=m.editSide;
            const int slot=m.slots[side];
            const bool hasRole=slot>=0&&slot<duo::ActorStage::max_actors&&stage.actors[slot].model>=0;
            const char* roleName=hasRole?(zh?duo::roles[stage.actors[slot].model].zh:duo::roles[stage.actors[slot].model].en):(zh?"未选角":"Unassigned");

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(9.f,6.f));
            ImGui::AlignTextToFramePadding();
            char hdr[96]{};
            std::snprintf(hdr,sizeof(hdr),zh?"%d 号 · %s%s":"#%d · %s%s",
                group_*2+side+1,roleName,m.mirror[side]?(zh?" · 镜像":" · Mirror"):"");
            ImGui::TextUnformatted(project_truncate_utf8(hdr,w-146.f).c_str());
            ImGui::SameLine(w-138.f);
            if(ui::choice(zh?"舞库":"Library",projectSidePane_==ProjectSidePane::Library,{58.f,26.f})){
                projectSidePane_=projectSidePane_==ProjectSidePane::Library?ProjectSidePane::None:ProjectSidePane::Library;
            }
            ImGui::SameLine(0,6);
            ImGui::BeginDisabled(locked);
            if(ui::choice(zh?"批量导入":"Import",false,{74.f,26.f})){
                browse_motion(-1);
            }
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"在 F11 内选择 ZIP 或 VMD（自动识别动作/表情/口型/视线/镜头/音乐）":"Open system file picker for ZIP or VMD");

            const int actorIdx=group_*2+side;
            const auto& leadGroup=(group_==0)?m:p.groups[0];
            const auto leadData=group_tracks(leadGroup);
            const auto baseData=m.tracks();
            struct RowSpec { int row; int idx; const char* zhLbl; const char* enLbl; const char* zhEmpty; const char* enEmpty; };
            const RowSpec rows[6]{
                {0, side,        "动作","Motion","选择动作","Select motion"},
                {1, side?10:2,   "镜头","Camera","自动全景","Auto framing"},
                {2, 4+side,      "表情","Face",  "随动作","From motion"},
                {3, side?11:3,   "音乐","Music", "静音","Silent"},
                {4, 6+side,      "口型","Lip",   "随表情或动作","From face/motion"},
                {5, 8+side,      "视线","Gaze",  "随表情或动作","From face/motion"},
            };

            const float lblW=40.f,btnW=30.f,valW=w-lblW-btnW-10.f;
            const auto* entry=m.selected();
            const bool hasSrc=!m.source.empty();

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(9.f,7.f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(6.f,6.f));
            for(const auto& r:rows){
                ImGui::PushID(400+r.row);
                const bool projectShareLead=actorIdx>0&&(r.row==1||r.row==3)&&(p.count>=3||m.resolved_own_stage());
                const std::string& chg=m.changes[r.idx];
                const std::string& def=baseData[r.idx];
                const bool modified=!projectShareLead&&!chg.empty();
                const bool isShare=projectShareLead||(side==1&&(r.row==1||r.row==3)&&chg.empty()&&def.empty()&&
                    ((r.row==1&&m.cameraSide==0)||(r.row==3&&m.audioSide==0)));
                const bool isOwner=p.count==2&&!m.resolved_own_stage()&&!isShare&&((r.row==1&&m.cameraSide==side)||(r.row==3&&m.audioSide==side));

                std::string shown;
                bool isAuto=false,isEmpty=false;
                if(r.row==0&&follows_lead(m,side,actorIdx)){
                    shown=(zh?"跟随 1 号 · ":"Follow #1 · ")+mmd_filename(leadGroup.changes[0].empty()?leadData[0]:leadGroup.changes[0]);
                    isAuto=true;
                }else if(isShare){
                    const int leadIdx=r.row==1?2:3;
                    const std::string leadVal=mmd_filename(leadGroup.changes[leadIdx].empty()?leadData[leadIdx]:(leadGroup.changes[leadIdx]=="-"?"":leadGroup.changes[leadIdx]));
                    shown=(zh?"自动共用 1 号":"Use #1");
                    if(!leadVal.empty())shown+=" · "+leadVal;
                    isAuto=true;
                }else if(chg=="-"){
                    shown=zh?r.zhEmpty:r.enEmpty;
                    isEmpty=true;
                }else{
                    const std::string raw=mmd_filename(modified?chg:def);
                    if(raw.empty()){
                        // For face/lip/gaze with an active body motion, show "随 xxx.vmd"
                        if(r.row==2||r.row==4||r.row==5){
                            const std::string bodyF=mmd_filename(m.changes[side].empty()?baseData[side]:(m.changes[side]=="-"?"":m.changes[side]));
                            const std::string faceF=mmd_filename(m.changes[4+side].empty()?baseData[4+side]:(m.changes[4+side]=="-"?"":m.changes[4+side]));
                            const std::string& ref=(r.row==4&&!faceF.empty())?faceF:bodyF;
                            if(!ref.empty()){
                                shown=(zh?"随 ":"From ")+ref;
                                isAuto=true;
                            }else{
                                shown=zh?r.zhEmpty:r.enEmpty;
                                isEmpty=true;
                            }
                        }else{
                            shown=zh?r.zhEmpty:r.enEmpty;
                            isEmpty=true;
                        }
                    }else{
                        shown=raw;
                    }
                }
                if(isOwner&&!isEmpty)shown+=(zh?"  [播放]":"  [Active]");

                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s",zh?r.zhLbl:r.enLbl);
                ImGui::SameLine(lblW);

                ImGui::BeginDisabled(locked);
                if(isAuto)ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                else if(isEmpty)ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(127,147,168,255));
                else if(modified)ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(240,197,140,255));
                const std::string btnText=project_truncate_utf8(shown,valW-16.f)+"###tval";
                if(ui::choice(btnText.c_str(),false,{valW,28.f})){
                    if(projectShareLead){
                        if(group_!=0){remember_group();activate_project(project_,0);}
                        m.editSide=0;
                        project_toast(zh?"镜头与音乐由 1 号演员统一提供，已切至 1 号":"Camera & music come from actor #1");
                    }else{
                        ImGui::OpenPopup("##tmenu");
                    }
                }
                if(isAuto||isEmpty||modified)ImGui::PopStyleColor();
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",projectShareLead?(zh?"播放项目时自动使用 1 号演员的镜头与音乐（点击切至 1 号编辑）":"Project uses actor #1 camera & music (click to edit #1)"):shown.c_str());

                // Lightweight native track popup menu (OS picker / share / owner / auto / undo / clear / ZIP pool)
                if(!projectShareLead&&ImGui::BeginPopup("##tmenu")){
                    ImGui::TextDisabled("%d %s · %s",actorIdx+1,zh?"号":"#",zh?r.zhLbl:r.enLbl);
                    ImGui::Separator();
                    if(ImGui::Selectable(zh?"从电脑选择文件…":"Choose file from disk...")){
                        browse_motion(r.idx);
                    }
                    if(p.count==2&&side==1&&(r.row==1||r.row==3)){
                        char sh[48]{};
                        std::snprintf(sh,sizeof(sh),zh?"共用 1 号%s":"Share #1 %s",zh?r.zhLbl:r.enLbl);
                        if(ImGui::Selectable(sh,isShare)){
                            m.changes[r.idx].clear();
                            if(r.row==1)m.cameraSide=0; else m.audioSide=0;
                            remember_group();
                        }
                    }
                    if(p.count==2&&!m.resolved_own_stage()&&(r.row==1||r.row==3)){
                        char ow[64]{};
                        std::snprintf(ow,sizeof(ow),zh?"设为播放%s%s":"Use for playback %s%s",
                            zh?r.zhLbl:r.enLbl,isOwner?(zh?"  [当前]":"  [Active]"):"");
                        if(ImGui::Selectable(ow,isOwner)){
                            if(r.row==1)m.cameraSide=side; else m.audioSide=side;
                            remember_group();
                        }
                    }
                    if(r.row==2||r.row==4||r.row==5){
                        if(ImGui::Selectable(zh?"自动跟随动作 / 表情":"Auto follow motion/face")){
                            m.changes[r.idx].clear();
                            if(hasSrc){
                                if(r.row==2)m.face[side]=-1;
                                if(r.row==4)m.lip[side]=-1;
                                if(r.row==5)m.gaze[side]=-1;
                            }
                            remember_group();
                        }
                    }
                    if(modified&&ImGui::Selectable(zh?"还原默认轨（撤销修改）":"Restore default track")){
                        m.changes[r.idx].clear();
                        remember_group();
                    }
                    if(ImGui::Selectable(zh?"清空 / 不使用":"Clear / None")){
                        if(hasSrc&&r.idx<10){
                            m.changes[r.idx].clear();
                            if(r.row==0)m.body[side]=-1;
                            else if(r.row==1)m.camera=-1;
                            else if(r.row==2)m.face[side]=-1;
                            else if(r.row==3)m.audio=-1;
                            else if(r.row==4)m.lip[side]=-1;
                            else if(r.row==5)m.gaze[side]=-1;
                        }else if(!def.empty()){
                            m.changes[r.idx]="-";
                        }else{
                            m.changes[r.idx].clear();
                        }
                        remember_group();
                    }
                    // Multi-track candidate list inside imported ZIP / folder (never writes ZIP-internal name into changes!)
                    if(hasSrc){
                        const std::vector<std::string>* pool=nullptr;
                        int* targetIdx=nullptr;
                        if(r.row==0){pool=&m.source.bodies;targetIdx=&m.body[side];}
                        else if(r.row==1&&side==0){pool=&m.source.cameras;targetIdx=&m.camera;}
                        else if(r.row==2){pool=&m.source.faces;targetIdx=&m.face[side];}
                        else if(r.row==3&&side==0){pool=&m.source.sounds;targetIdx=&m.audio;}
                        else if(r.row==4){pool=&m.source.lips;targetIdx=&m.lip[side];}
                        else if(r.row==5){pool=&m.source.gazes;targetIdx=&m.gaze[side];}
                        if(pool&&!pool->empty()&&targetIdx){
                            ImGui::Separator();
                            ImGui::TextDisabled("%s",zh?"当前包内可选轨道":"Tracks in package");
                            for(int fi=0;fi<int(pool->size());++fi){
                                ImGui::PushID(fi);
                                const bool sel=(!modified&&*targetIdx==fi);
                                if(ImGui::Selectable(mmd_filename((*pool)[fi]).c_str(),sel)){
                                    *targetIdx=fi;
                                    m.changes[r.idx].clear();
                                    remember_group();
                                }
                                ImGui::PopID();
                            }
                        }
                    }
                    ImGui::EndPopup();
                }

                // Right-side Undo or Clear button (guaranteed msyh glyphs)
                ImGui::SameLine(0,4);
                const bool canAct=!projectShareLead&&(modified||!isEmpty);
                ImGui::BeginDisabled(!canAct);
                if(ui::choice(modified?(zh?"撤##tu":"U##tu"):"×##tc",false,{btnW,28.f})){
                    if(modified){
                        m.changes[r.idx].clear();
                    }else if(hasSrc&&r.idx<10){
                        if(r.row==0)m.body[side]=-1;
                        else if(r.row==1)m.camera=-1;
                        else if(r.row==2)m.face[side]=-1;
                        else if(r.row==3)m.audio=-1;
                        else if(r.row==4)m.lip[side]=-1;
                        else if(r.row==5)m.gaze[side]=-1;
                    }else if(!def.empty()){
                        m.changes[r.idx]="-";
                    }
                    remember_group();
                }
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",modified?(zh?"还原默认轨":"Restore default"):(zh?"清空轨道":"Clear track"));
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::PopStyleVar(2);

            if(entry&&m.mixed())ui::muted(zh?"准备时将另存混编，保留原舞库。":"Saves a separate mix; original album kept.");

            // Bottom 3 Side-Pane buttons: Stage | Camera | Settings (clean, zero layout breakage)
            const float thirdBtn=(w-10.f)/3.f;
            const char* stageLbl=p.count==2
                ?(m.resolved_own_stage()?(zh?"站位 · 各自":"Stage · Own"):(zh?"站位 · 合拍":"Stage · Pair"))
                :(zh?"站位":"Stage");
            if(ui::choice(stageLbl,projectSidePane_==ProjectSidePane::Stage,{thirdBtn,28.f})){
                projectSidePane_=projectSidePane_==ProjectSidePane::Stage?ProjectSidePane::None:ProjectSidePane::Stage;
            }
            ImGui::SameLine(0,5);
            const bool camActive=wuwa_live_dance::stage_camera_customized();
            const char* camLbl=camActive?(zh?"镜头 · 开":"Cam · On"):(zh?"镜头":"Camera");
            if(ui::choice(camLbl,projectSidePane_==ProjectSidePane::Camera,{thirdBtn,28.f})){
                projectSidePane_=projectSidePane_==ProjectSidePane::Camera?ProjectSidePane::None:ProjectSidePane::Camera;
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"打开独立镜头窗口：舞台 MV 导播、大舞台画幅与电影光学（景深/柔光/暗角/宽银幕）。":"Open Camera side pane: Stage MV Director, large-stage framing & UE4 optics.");
            ImGui::SameLine(0,5);
            if(ui::choice(zh?"播放设置":"Settings",projectSidePane_==ProjectSidePane::Settings,{thirdBtn,28.f})){
                if(projectSidePane_==ProjectSidePane::Settings){
                    projectSidePane_=ProjectSidePane::None;
                }else{
                    projectSidePane_=ProjectSidePane::Settings;
                    cacheStats_=wuwa_live_mmd::scan_cache_stats();
                    cacheStatsLoaded_=true;
                    cacheConfirmUntil_=0;
                }
            }
        }
        ui::end_section();
    }
