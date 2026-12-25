    struct MmdPanel {
        std::shared_ptr<const wuwa_live_mmd::Result> last,library;
        wuwa_live_mmd::Files source;
        std::filesystem::path album;
        std::map<std::string,int> physics;
        bool loadedPhysics{},saveFailed{};
        static auto physicsFile(){
            return wuwa_live_dance::directory.parent_path()/L"WuWaLiveMMD"/L"physics-choices.txt";
        }
        void ensure_physics_loaded(){
            if(loadedPhysics)return;
            loadedPhysics=true;
            std::ifstream file(physicsFile());
            std::string key;
            int mode;
            while(file>>key>>mode)if(mode>=wuwa_live_dance::Native&&mode<=wuwa_live_dance::Local)physics[key]=mode;
        }
        std::string physics_key(const wuwa_live_duo::ActorStage& stage,int side)const{
            const int slot=slots[side],other=slots[1-side];
            const int model=stage.actors[slot].model;
            std::string key=wuwa_live_duo::roles[model].mesh;
            if(dancers==2&&other>=0&&slot>other&&stage.actors[other].model==model)key+="#2";
            return key;
        }
        int& choiceFor(const wuwa_live_duo::ActorStage& stage,int side){
            ensure_physics_loaded();
            return physics[physics_key(stage,side)];
        }
        void savePhysics(){
            std::ofstream file(physicsFile());
            for(const auto& [key,mode]:physics)if(mode)file<<key<<' '<<mode<<'\n';
            file.close();
            saveFailed=!file;
        }
        int slots[2]{-1,-1},created[wuwa_live_duo::ActorStage::max_actors]{},picker{-1};
        int dancers{1},body[2]{0,-1},face[2]{-1,-1},lip[2]{-1,-1},gaze[2]{-1,-1},camera{-1},audio{-1},lens{1};
        bool mirror[2]{};
        int placementMode{}; // 0 = auto, 1 = own stage positions, 2 = shared paired origin
        bool advanced{},fineTune{},autoPlay{},editing{};
        int requested{},pendingTrack{-1},editSide{},cameraSide{},audioSide{};
        std::array<std::string,12> changes{};
        bool resolved_own_stage()const{
            if(placementMode==1)return true;
            if(placementMode==2)return false;
            if(dancers<2)return false;
            const auto data=tracks();
            auto eff=[&](int k){return mmd_filename(changes[k].empty()?data[k]:changes[k]=="-"?"":changes[k]);};
            const auto t0=eff(0),t1=eff(1);
            if(!t0.empty()&&!t1.empty()&&t0==t1)return true;
            if(!selected()&&!changes[0].empty()&&!changes[1].empty())return true;
            return false;
        }
        void reset_tracks(const wuwa_live_dance::Entry* e=nullptr){
            changes={};editing=false;editSide=0;pendingTrack=-1;
            cameraSide=e?e->cameraSide:0;audioSide=e?e->audioSide:0;
        }
        bool mixed()const{
            for(auto& file:changes)if(!file.empty())return true;
            auto e=source.empty()?selected():nullptr;
            return cameraSide!=(e?e->cameraSide:0)||audioSide!=(e?e->audioSide:0);
        }
        std::array<std::string,12> tracks()const{
            if(source.empty()){
                if(auto e=selected())return e->media;
                return {};
            }
            std::array<std::string,12> data{};
            for(int i=0;i<dancers;i++){
                if(body[i]>=0&&body[i]<int(source.bodies.size()))data[i]=source.bodies[body[i]];
                if(face[i]>=0&&face[i]<int(source.faces.size()))data[4+i]=source.faces[face[i]];
                if(lip[i]>=0&&lip[i]<int(source.lips.size()))data[6+i]=source.lips[lip[i]];
                if(gaze[i]>=0&&gaze[i]<int(source.gazes.size()))data[8+i]=source.gazes[gaze[i]];
            }
            if(camera>=0&&camera<int(source.cameras.size()))data[2]=source.cameras[camera];
            if(audio>=0&&audio<int(source.sounds.size()))data[3]=source.sounds[audio];
            return data;
        }
        std::string error,playing;
        std::weak_ptr<const wuwa_live_dance::Clip> preview;
        const wuwa_live_dance::Entry* selected()const{
            if(library)for(const auto& e:library->library)if(e.folder==album)return &e;
            return nullptr;
        }
        void choose(const wuwa_live_dance::Entry& entry){
            reset_tracks(&entry);album=entry.folder;
            source={};picker=-1;error.clear();
            dancers=entry.dancers;
        }
        void import_files(const wuwa_live_mmd::Files& files,int groupActors=1){
            reset_tracks();source=files;picker=-1;error.clear();
            auto ext=std::filesystem::path(std::u8string(files.path.begin(),files.path.end())).extension();
            const bool package=_wcsicmp(ext.c_str(),L".zip")==0;
            dancers=requested?requested:((package&&source.bodies.size()>1)||groupActors>=2?2:1);
            requested=0;
            editing=dancers==2&&source.bodies.size()==1;
            body[0]=0;
            body[1]=source.bodies.size()>1?1:(dancers==2&&!source.bodies.empty()?0:-1);
            camera=source.cameras.size()==1?0:-1;
            audio=source.sounds.size()==1?0:-1;
            const auto picked=mmd_filename(files.path);
            auto automatic=[&](const auto& list){
                if(!package&&!list.empty()&&picked==list[0])return 0;
                return package&&source.bodies.size()==1&&list.size()==1?0:-1;
            };
            face[0]=automatic(source.faces);lip[0]=automatic(source.lips);
            gaze[0]=automatic(source.gazes);
            face[1]=dancers==2&&body[1]==body[0]?face[0]:-1;
            lip[1]=dancers==2&&body[1]==body[0]?lip[0]:-1;
            gaze[1]=dancers==2&&body[1]==body[0]?gaze[0]:-1;
            placementMode=0;
        }
        bool sync(int groupActors=1){
            auto& service=wuwa_live_mmd::service;
            service.poll();
            auto result=service.latest_result();
            if(!result||result==last)return false;
            last=result;autoPlay=false;
            if(pendingTrack>=0){
                bool updated=false;
                if(!result->picked.empty()){changes[pendingTrack]=result->picked;updated=true;}
                pendingTrack=-1;
                if(result->error!="cancel")error=result->error;
                return updated;
            }
            if(!result->error.empty())requested=0;
            if(result->error=="cancel")return false;
            bool changed=false;
            if(!result->files.empty()){import_files(result->files,groupActors);changed=true;}
            if(result->prepared||result->task==wuwa_live_mmd::Task::Refresh){
                library=result;
                if(result->prepared){
                    if(result->groupCount<=1){
                        album=result->folder;source={};picker=-1;changed=true;
                        if(const auto* e=selected()){
                            reset_tracks(e);dancers=std::max(e->dancers,groupActors);
                            if(result->started)playing=e->name;
                        }
                    }else{
                        picker=-1;changed=true;
                        if(result->started){
                            for(const auto& e:result->library)if(e.folder==result->folder){playing=e.name;break;}
                        }
                    }
                }
            }
            error=result->error;
            return changed;
        }
        void submit(wuwa_live_mmd::Request req){
            error.clear();
            autoPlay=req.play;
            if(!wuwa_live_mmd::service.submit(std::move(req))){error="busy";autoPlay=false;}
        }
    } mmd_;

    void enter_mmd(){
        auto& m=mmd_;
        projects_open();
        m.sync(std::clamp(projects_[project_].count-group_*2,1,2));
        m.picker=-1;
        if(!m.library&&!wuwa_live_mmd::service.busy())m.submit({});
    }
    static const char* mmd_error(const std::string& code,bool zh){
        if(code=="native-package")return zh?"缺少原生物理运行组件，请完整解压 WuWaLiveMMD/Native39，或右键头像切为「自研」衣发。":"Native physics runtime missing. Re-extract WuWaLiveMMD/Native39 or switch to Local cloth.";
        if(code=="native-start")return zh?"原生物理启动失败，详情见 Native39/jobs。":"Native startup failed. See Native39/jobs.";
        if(code=="native-busy")return zh?"上一场演出尚未释放。":"Previous session has not retired.";
        if(code=="fabric")return zh?"衣发计算失败，请检查可用内存和工具文件后重试。":"Cloth processing failed. Check memory and tools.";
        if(code=="tool")return zh?"缺少 WuWaLiveMMD 工具目录，仍可播放已有舞库。":"WuWaLiveMMD is missing. Existing albums still work.";
        if(code=="dialog")return zh?"无法打开文件选择器。":"File chooser unavailable.";
        if(code=="body")return zh?"没有找到身体动作，请选择动作 VMD 或包含它的 ZIP。":"Select a body VMD or ZIP containing one.";
        if(code=="duplicate")return zh?"压缩包有同名文件，请解压后选择动作 VMD。":"Duplicate names. Extract the ZIP and select a VMD.";
        if(code=="zip")return zh?"ZIP 无法读取，请检查压缩包。":"Cannot read this ZIP.";
        if(code=="model")return zh?"该服装暂不支持动作适配，请更换演员。":"Choose an outfit supported by the motion adapter.";
        if(code=="height")return zh?"两人的身高或臂长差距过大，请更换演员。":"Select actors with more similar heights and reach.";
        if(code=="legs")return zh?"检测到腿部反拧或穿地，已停止导入，请换演员或动作。":"Leg twist or ground intersection. Try another cast or take.";
        if(code=="missing")return zh?"旧舞库没有这组选角。请换人或导入原动作。":"No matching tracks. Change cast or import the original.";
        if(code=="camera")return zh?"镜头无法转换，请改用自动全景。":"Unsupported camera. Select automatic framing.";
        if(code=="music")return zh?"音乐无法解码，请更换音轨或选择静音。":"Choose another soundtrack or select silence.";
        if(code=="file")return zh?"文件读写失败，请检查原文件和舞库目录。":"Check the source file and library permissions.";
        if(code=="tracks")return zh?"请检查所选文件的轨道类型和演员动作。":"Check file type and actor motion tracks.";
        if(code=="changed")return zh?"舞台已变化，已保留缓存，未开始播放。":"Cast changed. Prepared without playback.";
        if(code=="memory"||code=="limit")return zh?"动作或音频过大，请缩短素材。":"File too large. Use a shorter take.";
        if(code=="validation"||code=="album")return zh?"舞库数据不完整或与演员骨架不匹配。":"Incomplete album or incompatible skeleton.";
        if(code=="cancel")return zh?"已中止烘焙，临时文件已清理。":"Baking cancelled and temp files cleaned.";
        if(code=="busy")return zh?"任务未启动，请稍后再试。":"Job did not start. Try again.";
        return zh?"导入失败，请检查动作文件。详情见 WuWaLiveMMD/jobs。":"Import failed. Check WuWaLiveMMD/jobs.";
    }
    static const char* mmd_phase(wuwa_live_mmd::Phase phase,bool zh){
        using Phase=wuwa_live_mmd::Phase;
        switch(phase){
        case Phase::Library:return zh?"正在读取舞库":"Reading library";
        case Phase::Dialog:return zh?"请在系统文件窗口选择 ZIP 或 VMD（选完按 F11 返回）":"Select a file in Windows dialog";
        case Phase::Inspect:return zh?"正在识别动作和音轨":"Reading tracks";
        case Phase::Audio:return zh?"正在转换音乐":"Decoding audio";
        case Phase::Motion:return zh?"正在适配演员骨架":"Retargeting motion";
        case Phase::NativeSetup:return zh?"正在准备原生动作和物理":"Preparing native motion and physics";
        case Phase::Fabric:return zh?"正在预计算衣物、头发和配件":"Preparing cloth and hair";
        case Phase::Extract:return zh?"正在读取所选素材":"Reading selected files";
        default:return zh?"正在加载动作与缓存":"Loading motion and cache";
        }
    }
    static const char* mmd_cloth(wuwa_live_mmd::Cloth mode,bool zh){
        switch(mode){
        case wuwa_live_mmd::Cloth::Xpbd:return zh?"衣发缓存 · XPBD多层网格":"Cloth & hair · Layered XPBD";
        case wuwa_live_mmd::Cloth::Fitted:return zh?"衣发与配件缓存 · 分层避碰":"Cloth, hair & accessories · Layer fit";
        case wuwa_live_mmd::Cloth::FittedA:return zh?"衣发与配件缓存 · A 裙摆拟合":"Layer fit · Skirt A";
        case wuwa_live_mmd::Cloth::FittedB:return zh?"衣发与配件缓存 · B 裙摆拟合":"Layer fit · Skirt B";
        case wuwa_live_mmd::Cloth::Ready:return zh?"衣发已缓存":"Cloth and hair ready";
        case wuwa_live_mmd::Cloth::Prior:return zh?"沿用旧版衣发缓存":"Previous cloth and hair cache";
        case wuwa_live_mmd::Cloth::Cached:return zh?"衣发与配件缓存":"Cloth, hair & accessory cache";
        case wuwa_live_mmd::Cloth::Embedded:return zh?"内置衣发":"Baked motion";
        case wuwa_live_mmd::Cloth::Legacy:return zh?"裙骨缓存":"Skirt cache";
        default:return zh?"无缓存 · 实时衣发":"No cache · Live cloth and hair";
        }
    }
    static std::string mmd_filename(const std::string& name){
        const auto pos=name.find_last_of("/\\");
        return pos==std::string::npos?name:name.substr(pos+1);
    }

    static bool mmd_physics_choice(const char* label,int option,int choice,bool nativeReady,int model,ImVec2 size,bool zh){
        const bool hasProfile=model<0||wuwa_live_dance::has_native_profile(model);
        const bool nativeAllowed=nativeReady&&hasProfile;
        const bool unavailable=!nativeAllowed&&option==wuwa_live_dance::Native;
        if(!nativeAllowed&&choice==wuwa_live_dance::Native)choice=wuwa_live_dance::Local;
        ImGui::BeginDisabled(unavailable);
        const bool clicked=wuwa_live_ui::choice(label,choice==option,size);
        if(unavailable&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)){
            if(!hasProfile)
                ImGui::SetTooltip("%s",zh?"该角色暂未配置原生图，已自动使用 XPBD 多层衣发":"This character has no native graph; using layered XPBD");
            else
                ImGui::SetTooltip("%s",zh?"当前客户端或 Native39 组件暂未就绪原生物理，已自动使用 XPBD 多层衣发":"Native physics is unavailable on this client; using layered XPBD");
        }
        ImGui::EndDisabled();
        return clicked;
    }

    #include "WuWaLiveProjects.inl"

    const wuwa_live_dance::Entry* group_entry(const MmdPanel& gm)const{
        if(mmd_.library)for(const auto& e:mmd_.library->library)if(e.folder==gm.album)return &e;
        return nullptr;
    }
    std::array<std::string,12> group_tracks(const MmdPanel& gm)const{
        if(gm.source.empty()){
            if(const auto* e=group_entry(gm))return e->media;
            return {};
        }
        return gm.tracks();
    }
    bool group_mixed(const MmdPanel& gm)const{
        for(const auto& file:gm.changes)if(!file.empty())return true;
        const auto* e=gm.source.empty()?group_entry(gm):nullptr;
        return gm.cameraSide!=(e?e->cameraSide:0)||gm.audioSide!=(e?e->audioSide:0);
    }

    struct SoloActorMedia {
        std::string body,face,lip,gaze,camera,audio;
        bool fromAlbum{};
        bool directSoloAlbum{};
        std::filesystem::path albumFolder;
    };
    SoloActorMedia resolve_actor_media(const MmdPanel& gm,int si,bool includeCamAudio)const{
        namespace mm=wuwa_live_mmd;
        SoloActorMedia out;
        const auto* entry=group_entry(gm);
        const auto base=group_tracks(gm);
        auto resolve_side=[&](int chgIdx,int baseIdx,const wchar_t* srcName)->std::string{
            const std::string& chg=gm.changes[chgIdx];
            if(chg=="-")return {};
            if(!chg.empty())return chg;
            if(gm.source.empty()){
                if(entry&&!entry->folder.empty()&&srcName){
                    std::error_code ec;
                    const auto p=entry->folder/L"source"/srcName;
                    if(std::filesystem::is_regular_file(p,ec))return mm::utf8(p);
                }
                return base[baseIdx];
            }
            return base[baseIdx];
        };
        out.body=resolve_side(si,si,si==0?L"lead.vmd":L"partner.vmd");
        out.face=resolve_side(4+si,4+si,si==0?L"face-a.vmd":L"face-b.vmd");
        out.lip=resolve_side(6+si,6+si,si==0?L"lip-a.vmd":L"lip-b.vmd");
        out.gaze=resolve_side(8+si,8+si,si==0?L"gaze-a.vmd":L"gaze-b.vmd");
        if(includeCamAudio){
            const int camIdx=gm.cameraSide==1?10:2;
            const int audIdx=gm.audioSide==1?11:3;
            out.camera=resolve_side(camIdx,camIdx,gm.cameraSide==1?L"cam-b.vmd":L"camera.vmd");
            out.audio=resolve_side(audIdx,audIdx,gm.audioSide==1?L"audio-b.pcm":L"audio-a.pcm");
            if(out.audio.empty()&&gm.source.empty()&&entry&&!entry->audioTrack.empty()&&gm.changes[audIdx]!="-"){
                std::error_code ec;
                const auto p=entry->folder/L"music.pcm";
                if(std::filesystem::is_regular_file(p,ec))out.audio=mm::utf8(p);
            }
        }
        out.fromAlbum=gm.source.empty()&&entry!=nullptr;
        if(entry)out.albumFolder=entry->folder;
        out.directSoloAlbum=si==0&&out.fromAlbum&&entry->dancers==1&&!group_mixed(gm);
        return out;
    }

    bool fill_paired_duet_request(const MmdPanel& gm,const wuwa_live_duo::ActorStage& stage,bool nativeReady,
                                  wuwa_live_mmd::GroupRequest& gr){
        namespace mm=wuwa_live_mmd;
        gr={};
        gr.ownStage=false;
        for(int s=0;s<2;++s){
            const int slot=gm.slots[s];
            if(slot<0||slot>=wuwa_live_duo::ActorStage::max_actors)return false;
            gr.slot[s]=slot;
            gr.model[s]=stage.actors[slot].model;
            gr.displayNumber[s]=s+1;
            if(!wuwa_live_duo::owns_model(gr.model[s]))return false;
            const int choice=peek_project_physics(stage,gm,s);
            const int mode=mm::resolve_physics(choice,gr.model[s],nativeReady);
            if(mode!=wuwa_live_dance::Local&&!gm.mirror[s]){
                gr.nativeMask|=1<<s;
                if(choice==wuwa_live_dance::Native)gr.nativeExplicitMask|=1<<s;
            }
            gr.session[s]=stage.actors[slot].session;
        }
        const auto* entry=group_entry(gm);
        const bool sameBody=!gm.source.empty()&&gm.body[0]>=0&&gm.body[0]==gm.body[1];
        const bool dancerMismatch=gm.source.empty()&&entry&&entry->dancers!=2;
        const bool mixed=group_mixed(gm);
        if(sameBody||mixed||dancerMismatch||(gm.source.empty()&&entry&&!entry->imported&&!entry->pairs.contains({gr.model[0],gr.model[1]}))){
            gr.task=mm::Task::Import;
            auto base=gm.source.empty()?mm::utf8(gm.album):gm.source.path;
            if(base.empty())base=gm.changes[0];
            gr.selection="mix\n"+base+"\n"+std::to_string(gr.model[0])+"\n"+std::to_string(gr.model[1])+
                "\n"+std::to_string(gm.cameraSide)+"\n"+std::to_string(gm.audioSide);
            auto tracks=group_tracks(gm);
            for(int k=0;k<10;k++)gr.selection+="\n"+tracks[k];
            for(const auto& change:gm.changes)gr.selection+="\n"+change;
        }else if(!gm.source.empty()){
            gr.task=mm::Task::Import;
            const auto& f=gm.source;
            if(gm.body[0]<0||gm.body[0]>=int(f.bodies.size())||gm.body[1]<0||gm.body[1]>=int(f.bodies.size()))return false;
            gr.selection=f.path+"\n"+std::to_string(gr.model[0])+"\n"+std::to_string(gr.model[1])+"\n"+
                f.bodies[gm.body[0]]+"\n"+f.bodies[gm.body[1]]+"\n"+
                (gm.camera>=0?f.cameras[gm.camera]:"")+"\n"+(gm.audio>=0?f.sounds[gm.audio]:"");
            auto append=[&](const auto& files,const int* indices){
                for(int s=0;s<2;++s){
                    gr.selection+='\n';
                    if(indices[s]>=0&&indices[s]<int(files.size()))gr.selection+=files[indices[s]];
                }
            };
            append(f.faces,gm.face);
            append(f.lips,gm.lip);
            append(f.gazes,gm.gaze);
        }else if(entry){
            gr.task=mm::Task::Album;
            gr.folder=entry->folder;
            if(entry->imported&&(entry->upgradeFace||!entry->pairs.contains({gr.model[0],gr.model[1]})))gr.recast=true;
        }else{
            return false;
        }
        return true;
    }

    bool fill_solo_actor_request(const MmdPanel& gm,int actorIdx,int si,int totalActors,
                                 const SoloActorMedia& leadMedia,
                                 const wuwa_live_duo::ActorStage& stage,bool nativeReady,
                                 wuwa_live_mmd::GroupRequest& gr){
        namespace mm=wuwa_live_mmd;
        gr={};
        gr.ownStage=totalActors>=2;
        const int slot=gm.slots[si];
        if(slot<0||slot>=wuwa_live_duo::ActorStage::max_actors)return false;
        gr.slot[0]=slot;gr.slot[1]=-1;
        gr.model[0]=stage.actors[slot].model;gr.model[1]=-1;
        gr.displayNumber[0]=actorIdx+1;
        if(!wuwa_live_duo::owns_model(gr.model[0]))return false;
        const int choice=peek_project_physics(stage,gm,si);
        const int mode=mm::resolve_physics(choice,gr.model[0],nativeReady);
        if(mode!=wuwa_live_dance::Local&&!gm.mirror[si]){
            gr.nativeMask=1;
            if(choice==wuwa_live_dance::Native)gr.nativeExplicitMask=1;
        }
        gr.session[0]=stage.actors[slot].session;

        const bool isLead=(actorIdx==0);
        const auto media=resolve_actor_media(gm,si,isLead);
        if(!isLead&&!media.body.empty()&&media.body==leadMedia.body&&media.face==leadMedia.face&&
           media.lip==leadMedia.lip&&media.gaze==leadMedia.gaze){
            // Identical solo dance as actor #1: recast directly into actor #1's solo album folder (zero duplication, instant cache hit)!
            gr.task=mm::Task::Album;
            gr.reuseFirstFolder=true;
            gr.recast=true;
            return true;
        }
        const auto* entry=group_entry(gm);
        if(media.directSoloAlbum&&entry){
            gr.task=mm::Task::Album;
            gr.folder=entry->folder;
            if(entry->imported&&(entry->upgradeFace||!entry->pairs.contains({gr.model[0],-1})))gr.recast=true;
            return true;
        }
        if(si==0&&!gm.source.empty()&&!group_mixed(gm)&&isLead){
            gr.task=mm::Task::Import;
            const auto& f=gm.source;
            if(gm.body[0]<0||gm.body[0]>=int(f.bodies.size()))return false;
            gr.selection=f.path+"\n"+std::to_string(gr.model[0])+"\n-1\n"+
                f.bodies[gm.body[0]]+"\n\n"+
                (gm.camera>=0?f.cameras[gm.camera]:"")+"\n"+(gm.audio>=0?f.sounds[gm.audio]:"");
            auto append=[&](const auto& files,int idx){
                gr.selection+='\n';
                if(idx>=0&&idx<int(files.size()))gr.selection+=files[idx];
                gr.selection+='\n';
            };
            append(f.faces,gm.face[0]);
            append(f.lips,gm.lip[0]);
            append(f.gazes,gm.gaze[0]);
            return true;
        }
        // Clean 1-actor solo mix (always second=-1 so convert.py runs solo=True: full 下半身, exact height, no skin.exe, no ghost collision!).
        gr.task=mm::Task::Import;
        std::array<std::string,10> soloTracks{};
        std::array<std::string,12> soloChanges{};
        for(int k:{1,5,7,9,10,11})soloChanges[k]="-";
        std::string base;
        if(si==0){
            base=gm.source.empty()?mm::utf8(gm.album):gm.source.path;
            if(base.empty())base=gm.changes[0];
            auto tr=group_tracks(gm);
            soloTracks[0]=tr[0];soloTracks[4]=tr[4];soloTracks[6]=tr[6];soloTracks[8]=tr[8];
            soloChanges[0]=gm.changes[0];soloChanges[4]=gm.changes[4];soloChanges[6]=gm.changes[6];soloChanges[8]=gm.changes[8];
            if(isLead){
                const int camIdx=gm.cameraSide==1?10:2;
                const int audIdx=gm.audioSide==1?11:3;
                soloTracks[2]=tr[camIdx];soloTracks[3]=tr[audIdx];
                soloChanges[2]=gm.changes[camIdx];soloChanges[3]=gm.changes[audIdx];
            }else{
                soloChanges[2]="-";soloChanges[3]="-";
            }
        }else{
            // Actor sits at side 1 of a WLP2 group slot: extract its tracks cleanly into solo slot 0!
            soloChanges[2]="-";soloChanges[3]="-";
            if(!gm.source.empty()){
                base=gm.source.path;
                auto tr=group_tracks(gm);
                soloTracks[0]=tr[1];soloTracks[4]=tr[5];soloTracks[6]=tr[7];soloTracks[8]=tr[9];
                soloChanges[0]=gm.changes[1];soloChanges[4]=gm.changes[5];soloChanges[6]=gm.changes[7];soloChanges[8]=gm.changes[9];
            }else{
                if(media.body.empty())return false;
                base=media.body;
                soloChanges[0]=media.body;
                if(!media.face.empty())soloChanges[4]=media.face;
                if(!media.lip.empty())soloChanges[6]=media.lip;
                if(!media.gaze.empty())soloChanges[8]=media.gaze;
            }
        }
        if(base.empty())return false;
        gr.selection="mix\n"+base+"\n"+std::to_string(gr.model[0])+"\n-1\n0\n0";
        for(int k=0;k<10;++k)gr.selection+="\n"+soloTracks[k];
        for(const auto& change:soloChanges)gr.selection+="\n"+change;
        return true;
    }

    bool project_uses_paired_duet(const MmdProject& p)const{
        if(p.count!=2)return false;
        const auto& g0=(group_==0)?mmd_:p.groups[0];
        if(!g0.resolved_own_stage())return true;
        const auto* e0=group_entry(g0);
        return g0.source.empty()&&e0&&!e0->imported&&e0->dancers==2;
    }

    void mmd_prepare_project(const wuwa_live_duo::ActorStage& stage,bool play){
        namespace mm=wuwa_live_mmd;
        remember_group();
        const auto& p=projects_[project_];
        const bool pairedDuet=project_uses_paired_duet(p);
        wuwa_live_dance::player.keepStagePlacement.store(pairedDuet?false:(p.count>=2));
        for(int k=0;k<wuwa_live_dance::max_cast;++k)wuwa_live_dance::player.mirror[k].store(false);
        mm::Request req;
        req.play=play;
        req.lens=(std::min)(mmd_.lens,p.count+1);
        const bool nativeReady=mm::native_package_ready();
        if(pairedDuet){
            const auto& g0=(group_==0)?mmd_:p.groups[0];
            req.groupCount=1;
            if(!fill_paired_duet_request(g0,stage,nativeReady,req.groups[0]))return;
            wuwa_live_dance::player.mirror[0].store(g0.mirror[0]);
            wuwa_live_dance::player.mirror[1].store(g0.mirror[1]);
            req.task=req.groups[0].task;
            req.folder=req.groups[0].folder;
            req.selection=req.groups[0].selection;
            req.recast=req.groups[0].recast;
            req.nativeMask=req.groups[0].nativeMask;
            for(int s=0;s<2;++s){
                req.model[s]=req.groups[0].model[s];
                req.slot[s]=req.groups[0].slot[s];
                req.session[s]=req.groups[0].session[s];
            }
            mmd_.submit(std::move(req));
            return;
        }
        // Project-centric independent 1-actor .wls pipeline for 1..6 actors:
        // Actor #1 owns camera & music; every actor keeps exact height, full 下半身, and clean solo cloth/native physics!
        req.task=mm::Task::Album;
        req.groupCount=p.count;
        const auto& g0=(group_==0)?mmd_:p.groups[0];
        const auto leadMedia=resolve_actor_media(g0,0,true);
        for(int i=0;i<p.count;++i){
            const int gi=i/2,si=i%2;
            const auto& gm=(gi==group_)?mmd_:p.groups[gi];
            if(!fill_solo_actor_request(gm,i,si,p.count,leadMedia,stage,nativeReady,req.groups[i]))return;
            wuwa_live_dance::player.mirror[i].store(gm.mirror[si]);
        }
        req.folder=req.groups[0].folder;
        if(p.count==1){
            req.task=req.groups[0].task;
            req.selection=req.groups[0].selection;
            req.recast=req.groups[0].recast;
            req.nativeMask=req.groups[0].nativeMask;
            req.model[0]=req.groups[0].model[0];req.model[1]=-1;
            req.slot[0]=req.groups[0].slot[0];req.slot[1]=-1;
            req.session[0]=req.groups[0].session[0];req.session[1]=0;
        }
        mmd_.submit(std::move(req));
    }

    static std::string mmd_time(float value){
        char label[32];
        const int frame=int(std::lround(value*60.f));
        std::snprintf(label,sizeof(label),"%02d:%02d.%02d",frame/3600,(frame/60)%60,(frame%60)*100/60);
        return label;
    }

    // Always-visible Lens Bar + contextual 1-line camera control (Hide player / Wide follow / POV FOV + 86° + Center)
    void draw_mmd_camera_bar(bool zh,const wuwa_live_dance::Clip* clip,int dancers){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& player=wuwa_live_dance::player;
        auto& view=duo::interaction_view;
        const float width=ImGui::GetContentRegionAvail().x;
        const auto* entry=mmd_.selected();
        const bool importing=!mmd_.source.empty();
        const bool hasCamOverride=(!mmd_.changes[2].empty()&&mmd_.changes[2]!="-")||(!mmd_.changes[10].empty()&&mmd_.changes[10]!="-");
        const bool autoFrame=!hasCamOverride&&(importing?mmd_.camera<0:entry&&entry->imported&&entry->cameraTrack.empty());
        const char* track=autoFrame?(zh?"自动全景":"Auto"):(zh?"配套镜头":"Track");
        const int count=dancers+2;
        const int side=view.choice.load();
        int current=clip?(player.camera.load()?1:side?side+1:0):(std::min)(mmd_.lens,count-1);
        auto setLens=[&](int i){
            current=mmd_.lens=i;
            wuwa_live_dance::stageDirectorMode=0;
            remember_group();
            if(clip){
                auto& desk=duo::desk;
                std::scoped_lock lock(desk.mutex);
                if(player.active.load().get()==clip)duo::set_mmd_lens(i);
            }
        };
        ImGui::PushID(840);
        if(dancers<=2){
            const char* lens[]{zh?"自由镜头":"Free",track,
                dancers==1?(zh?"第一人称":"POV"):(zh?"第一人称 A":"POV A"),zh?"第一人称 B":"POV B"};
            for(int i=0;i<count;++i){
                if(i)ImGui::SameLine(0,5);
                if(ui::choice(lens[i],current==i,{(width-5.f*float(count-1))/float(count),28.f}))setLens(i);
            }
        }else{
            const float half=(width-5.f)*.5f;
            if(ui::choice(zh?"自由镜头":"Free",current==0,{half,27.f}))setLens(0);
            ImGui::SameLine(0,5);
            if(ui::choice(track,current==1,{half,27.f}))setLens(1);
            const auto ens=clip?player.ensemble.load():std::shared_ptr<const wuwa_live_dance::Ensemble>{};
            const float povW=(width-4.f*float(dancers-1))/float(dancers);
            for(int k=0;k<dancers;++k){
                if(k)ImGui::SameLine(0,4);
                const int num=(ens&&k<ens->count&&ens->members[k].displayNumber>0)?ens->members[k].displayNumber:(k+1);
                char pl[24]{};
                std::snprintf(pl,sizeof(pl),zh?"%d号视角##pv%d":"POV #%d##pv%d",num,k);
                if(ui::choice(pl,current==k+2,{povW,25.f}))setLens(k+2);
            }
        }
        const int dirMode=std::clamp(wuwa_live_dance::stageDirectorMode.load(),0,3);
        if(dirMode!=0){
            const int st=std::clamp(wuwa_live_dance::stageDirectorStyle.load(),0,2);
            const char* mvTxt=st==0?(zh?"导播 · 燃向韩舞":"MV · Hype")
                             :st==1?(zh?"导播 · 偶像甜美":"MV · Idol")
                                    :(zh?"导播 · 电影氛围":"MV · Cinema");
            const char* dirText=dirMode==1?mvTxt
                               :dirMode==2?(zh?"舞台导播 · 动感环绕":"Stage Director · Fast Orbit")
                                          :(zh?"舞台导播 · 锁拍单人":"Stage Director · Focus Actor");
            if(ui::choice(dirText,true,{width-64.f,27.f})){
                projectSidePane_=ProjectSidePane::Camera;
            }
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"关闭":"Off",false,{60.f,27.f}))wuwa_live_dance::stageDirectorMode=0;
        }else if(current==0){
            if(ui::choice(player.hideSpectator.load()?(zh?"隐藏玩家本体 · 开":"Hide player · On"):(zh?"隐藏玩家本体 · 关":"Hide player · Off"),
                          player.hideSpectator.load(),{width,27.f}))
                player.hideSpectator=!player.hideSpectator.load();
        }else if(current==1&&!autoFrame){
            auto& adapt=wuwa_live_dance::wideFraming;
            const int mode=std::clamp(wuwa_live_dance::camFramingMode.load(),0,2);
            const char* modeLbl=mode==0?(zh?"构图 · 原片平视":"Frame · Level")
                               :mode==1?(zh?"构图 · 强居中":"Frame · Center")
                                       :(zh?"构图 · 纯原轨":"Frame · Raw");
            const float half=(width-5.f)*.5f;
            if(ui::choice(modeLbl,mode!=2,{half,27.f}))
                wuwa_live_dance::camFramingMode=(mode+1)%3;
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"切换特写构图模式：原片平视（保持原片角度与留白）/ 强居中 / 纯原轨。更多画幅、导播与电影光学请点「镜头」。":"Switch close-up framing mode: Level / Center / Raw. Open Camera pane for Director & Optics.");
            ImGui::SameLine(0,5);
            if(ui::choice(adapt.load()?(zh?"远景跟随 · 开":"Wide follow · On"):(zh?"远景跟随 · 关":"Wide follow · Off"),
                          adapt.load(),{half,27.f}))
                adapt=!adapt.load();
        }else if(current>=2&&view.v4.load()){
            float fov=player.povFov.load();
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::Text(zh?"视野 %.0f°":"FOV %.0f°",fov);
            ImGui::PopStyleColor();
            const float rightBtns=clip?(48.f+4.f+54.f+6.f):(48.f+6.f);
            ImGui::SameLine(72.f);
            if(ui::slider("##mmd_fov",&fov,50.f,120.f,(std::max)(80.f,width-72.f-rightBtns)))
                player.povFov=std::round(fov);
            ImGui::SameLine(0,6);
            if(ui::choice("86°",false,{48.f,25.f}))player.povFov=86.f;
            if(clip){
                ImGui::SameLine(0,4);
                if(ui::choice(zh?"回正":"Center",false,{54.f,25.f}))player.recenter=true;
            }
        }
        if((current>0||dirMode!=0)&&!view.available.load())
            ui::muted(zh?"未连接 WuWaCamera，暂用自由镜头。":"WuWaCamera unavailable. Using free camera.");
        else if((current>0||dirMode!=0)&&clip&&player.tick.load()&&!view.applied.load())
            ui::muted(zh?"等待镜头接入，请检查第一人称开关和舞台距离。":"Check first person in WuWaCamera & distance.");
        ImGui::PopID();
    }

    static std::string format_cache_bytes(uint64_t bytes){
        char buf[32]{};
        if(bytes>=1024ull*1024ull*1024ull)
            std::snprintf(buf,sizeof(buf),"%.2f GB",double(bytes)/(1024.0*1024.0*1024.0));
        else if(bytes>=1024ull*1024ull)
            std::snprintf(buf,sizeof(buf),"%.1f MB",double(bytes)/(1024.0*1024.0));
        else if(bytes>=1024ull)
            std::snprintf(buf,sizeof(buf),"%.0f KB",double(bytes)/1024.0);
        else
            std::snprintf(buf,sizeof(buf),"0 MB");
        return buf;
    }

    // Dedicated Right Side-Pane: Camera, Stage MV Director & Native UE4 Optics (zero main-column clutter)
    void draw_project_side_camera(bool zh,const wuwa_live_dance::Clip* clip,int dancers,const wuwa_live_duo::ActorStage& stage,bool locked){
        (void)clip;(void)stage;(void)locked;
        namespace ui=wuwa_live_ui;
        const float w=ImGui::GetContentRegionAvail().x;
        const float half=(w-4.f)*.5f;
        const float third=(w-8.f)/3.f;
        const int actorCount=std::clamp(dancers,1,wuwa_live_dance::max_cast);

        ImGui::PushID(880);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(zh?"镜头与电影光学":"Camera & optics");
        ImGui::SameLine(w-56.f);
        if(ui::choice(zh?"完成":"Done",false,{56.f,26.f})){ImGui::PopID();close_project_side_pane();return;}

        // 1. Smart Beat-Synced MMD Stage Director v4 (gimbal-smooth, 19 moves, occlusion-aware multi-actor)
        ui::muted(zh?"舞台智能导播（稳定器防抖 · 19招 · 自动绕障）":"Smart MV Director (gimbal-smooth · 19 moves · clear sightline)");
        const int dirMode=std::clamp(wuwa_live_dance::stageDirectorMode.load(),0,3);
        const char* dirLabels[4]{zh?"关闭":"Off",zh?"快剪 MV":"Fast MV",zh?"动感环绕":"Fast Orbit",zh?"锁拍单人":"Focus"};
        for(int k=0;k<4;++k){
            if(k==1||k==3)ImGui::SameLine(0,4);
            char db[32]{};std::snprintf(db,sizeof(db),"%s##dm%d",dirLabels[k],k);
            if(ui::choice(db,dirMode==k,{half,26.f}))wuwa_live_dance::stageDirectorMode=k;
        }
        if(dirMode==1){
            const int st=std::clamp(wuwa_live_dance::stageDirectorStyle.load(),0,2);
            const char* stLabels[3]{zh?"燃向韩舞":"Hype",zh?"偶像甜美":"Idol",zh?"电影氛围":"Cinema"};
            for(int k=0;k<3;++k){
                if(k)ImGui::SameLine(0,4);
                char sb[28]{};std::snprintf(sb,sizeof(sb),"%s##ds%d",stLabels[k],k);
                if(ui::choice(sb,st==k,{third,24.f}))wuwa_live_dance::stageDirectorStyle=k;
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"燃向韩舞：三连切+扫身+甩镜+大广角低仰+绕背；偶像甜美：清爽正脸+小分队+扫人；电影氛围：长焦压缩+过肩景深+希区柯克变焦。":"Hype: staccato 3-cuts, tilt-up, whip pan & wide low; Idol: bright closeups, subgroup & lineup; Cinema: telephoto OTS & dolly zoom.");
            const int pace=std::clamp(wuwa_live_dance::stageDirectorPace.load(),0,2);
            const char* pLabels[3]{zh?"鼓点卡点":"Beat Sync",zh?"高燃快切":"Hyper",zh?"标准 MV":"MV Std"};
            for(int k=0;k<3;++k){
                if(k)ImGui::SameLine(0,4);
                char pb[28]{};std::snprintf(pb,sizeof(pb),"%s##dp%d",pLabels[k],k);
                if(ui::choice(pb,pace==k,{third,23.f}))wuwa_live_dance::stageDirectorPace=k;
            }
            if(actorCount>=2){
                int mainC=wuwa_live_dance::stageDirectorMainC.load();
                if(mainC>=actorCount){mainC=-1;wuwa_live_dance::stageDirectorMainC=-1;}
                const int cols=actorCount+1;
                const float cw=(w-3.f*float(cols-1))/float(cols);
                if(ui::choice(zh?"均分##mc":"Auto##mc",mainC<0,{cw,22.f}))wuwa_live_dance::stageDirectorMainC=-1;
                for(int k=0;k<actorCount;++k){
                    ImGui::SameLine(0,3);
                    char mb[24]{};
                    if(actorCount<=4)std::snprintf(mb,sizeof(mb),zh?"%dC##mc%d":"C%d##mc%d",k+1,k);
                    else std::snprintf(mb,sizeof(mb),"%d##mc%d",k+1,k);
                    if(ui::choice(mb,mainC==k,{cw,22.f}))wuwa_live_dance::stageDirectorMainC=k;
                }
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"指定舞台主 C 位（约占 45% 单人特写高光，其他队友仍轮流上镜）；选「均分」则全自动按动作活跃度轮切。":"Pin a main Center spotlight (~45% solo focus while teammates still rotate); Auto rotates fairly by motion energy.");
            }
            const bool dutch=wuwa_live_dance::stageDutchRoll.load();
            if(ui::choice(dutch?(zh?"荷兰角 · 开":"Dutch · On"):(zh?"荷兰角 · 关":"Dutch · Off"),dutch,{half,23.f}))
                wuwa_live_dance::stageDutchRoll=!dutch;
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"立刻切镜":"Cut now",false,{half,23.f}))
                wuwa_live_dance::stageManualCutSeq.fetch_add(1);
        }else if(dirMode==2){
            const bool dutch=wuwa_live_dance::stageDutchRoll.load();
            if(ui::choice(dutch?(zh?"动感斜倾 · 开":"Dutch roll · On"):(zh?"动感斜倾 · 关":"Dutch roll · Off"),dutch,{w,23.f}))
                wuwa_live_dance::stageDutchRoll=!dutch;
        }else if(dirMode==3){
            int focus=std::clamp(wuwa_live_dance::stageDirectorFocus.load(),0,actorCount-1);
            const float bw=(w-4.f*float(actorCount-1))/float(actorCount);
            for(int k=0;k<actorCount;++k){
                if(k)ImGui::SameLine(0,4);
                char fb[24]{};std::snprintf(fb,sizeof(fb),zh?"%d号##df%d":"#%d##df%d",k+1,k);
                if(ui::choice(fb,focus==k,{bw,23.f}))wuwa_live_dance::stageDirectorFocus=k;
            }
            const int ft=std::clamp(wuwa_live_dance::stageFocusFraming.load(),0,2);
            const char* ftLabels[3]{zh?"半身":"Half",zh?"特写":"Close-Up",zh?"全身":"Full"};
            for(int k=0;k<3;++k){
                if(k)ImGui::SameLine(0,4);
                char fb[28]{};std::snprintf(fb,sizeof(fb),"%s##dft%d",ftLabels[k],k);
                if(ui::choice(fb,ft==k,{third,23.f}))wuwa_live_dance::stageFocusFraming=k;
            }
        }

        // 2. Expanded Large-Stage Framing & Position (real-time, zero rebake)
        ImGui::Separator();
        ImGui::AlignTextToFramePadding();
        {ui::FontScope f(12);ImGui::TextDisabled("%s",zh?"大舞台画幅与机位":"Large-stage framing");}
        ImGui::SameLine(w-56.f);
        if(ui::choice(zh?"归零":"Reset",false,{56.f,22.f}))wuwa_live_dance::reset_stage_camera_framing();

        const int fmode=std::clamp(wuwa_live_dance::camFramingMode.load(),0,2);
        const char* fLabels[3]{zh?"原片平视":"Level",zh?"强居中":"Center",zh?"纯原轨":"Raw"};
        for(int k=0;k<3;++k){
            if(k)ImGui::SameLine(0,4);
            char fb[32]{};std::snprintf(fb,sizeof(fb),"%s##fm%d",fLabels[k],k);
            if(ui::choice(fb,fmode==k,{third,23.f}))wuwa_live_dance::camFramingMode=k;
        }

        float cz=wuwa_live_dance::camZoomScale.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"景别远近":"Distance");
            char vb[20]{};std::snprintf(vb,sizeof(vb),"%.2fx",cz);
            ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(vb);
            ImGui::PopStyleColor();
        }
        if(ui::slider("##cam_zoom",&cz,0.40f,3.00f,w-52.f))wuwa_live_dance::camZoomScale=cz;
        ImGui::SameLine(0,4);
        if(ui::choice("1.0x",false,{48.f,23.f}))wuwa_live_dance::camZoomScale=1.f;

        float ch=wuwa_live_dance::camHeightTrim.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"机位高度":"Height");
            char vb[20]{};std::snprintf(vb,sizeof(vb),"%+.0f cm",ch);
            ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(vb);
            ImGui::PopStyleColor();
        }
        if(ui::slider("##cam_height",&ch,-150.f,200.f,w-52.f))wuwa_live_dance::camHeightTrim=std::round(ch);
        ImGui::SameLine(0,4);
        if(ui::choice("0",false,{48.f,23.f}))wuwa_live_dance::camHeightTrim=0.f;

        float cf=wuwa_live_dance::camFovOffset.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"广角增补":"FOV offset");
            char vb[20]{};std::snprintf(vb,sizeof(vb),"%+.0f°",cf);
            ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(vb);
            ImGui::PopStyleColor();
        }
        if(ui::slider("##cam_fov_off",&cf,-20.f,45.f,w-52.f))wuwa_live_dance::camFovOffset=std::round(cf);
        ImGui::SameLine(0,4);
        if(ui::choice("0°",false,{48.f,23.f}))wuwa_live_dance::camFovOffset=0.f;

        const bool hasOffset=std::abs(wuwa_live_dance::camOffsetX.load())>0.5f||std::abs(wuwa_live_dance::camOffsetY.load())>0.5f;
        const bool showOffset=cameraOffsetOpen_||hasOffset;
        if(ui::choice(showOffset?(zh?"机位平移 (X/Y) · 收起":"Shift (X/Y) · Hide"):(zh?"机位平移 (左右 / 前后)":"Shift (Left-Right / Front-Back)"),
                      hasOffset,{w,23.f})){
            cameraOffsetOpen_=!showOffset;
        }
        if(showOffset){
            float ox=wuwa_live_dance::camOffsetX.load();
            {
                ui::FontScope f(12);
                ImGui::TextUnformatted(zh?"左右平移":"Shift X");
                char vb[20]{};std::snprintf(vb,sizeof(vb),"%+.0f cm",ox);
                ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ImGui::TextUnformatted(vb);
                ImGui::PopStyleColor();
            }
            if(ui::slider("##cam_ox",&ox,-300.f,300.f,w-52.f))wuwa_live_dance::camOffsetX=std::round(ox);
            ImGui::SameLine(0,4);
            if(ui::choice("0##ox",false,{48.f,23.f}))wuwa_live_dance::camOffsetX=0.f;

            float oy=wuwa_live_dance::camOffsetY.load();
            {
                ui::FontScope f(12);
                ImGui::TextUnformatted(zh?"前后平移":"Shift Y");
                char vb[20]{};std::snprintf(vb,sizeof(vb),"%+.0f cm",oy);
                ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ImGui::TextUnformatted(vb);
                ImGui::PopStyleColor();
            }
            if(ui::slider("##cam_oy",&oy,-300.f,300.f,w-52.f))wuwa_live_dance::camOffsetY=std::round(oy);
            ImGui::SameLine(0,4);
            if(ui::choice("0##oy",false,{48.f,23.f}))wuwa_live_dance::camOffsetY=0.f;
        }

        // 3. Native UE4 Movie Optics (applies across ALL camera modes: Free / Track / Director / POV / Studio)
        ImGui::Separator();
        ui::muted(zh?"电影光学（原生 UE4 · 全镜头生效）":"Movie optics (UE4 native · all lenses)");
        const bool isOrig=!wuwa_live_dance::stage_optics_any_postprocess()&&wuwa_live_dance::opticsLetterbox.load()==0;
        const bool isSoft=wuwa_live_dance::opticsDofEnabled.load()&&wuwa_live_dance::opticsLetterbox.load()==1&&std::abs(wuwa_live_dance::opticsFstop.load()-2.0f)<0.15f;
        const bool isMoody=wuwa_live_dance::opticsDofEnabled.load()&&wuwa_live_dance::opticsLetterbox.load()==2&&std::abs(wuwa_live_dance::opticsFstop.load()-1.35f)<0.15f;
        if(ui::choice(zh?"原画":"Clean",isOrig,{third,25.f}))wuwa_live_dance::apply_optics_preset(0);
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"电影柔光":"Cinema",isSoft,{third,25.f}))wuwa_live_dance::apply_optics_preset(1);
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"暗调舞台":"Stage",isMoody,{third,25.f}))wuwa_live_dance::apply_optics_preset(2);

        const int lb=std::clamp(wuwa_live_dance::opticsLetterbox.load(),0,2);
        const char* lbLabels[3]{zh?"黑边 · 关":"Bars Off","2.05:1","2.39:1"};
        for(int k=0;k<3;++k){
            if(k)ImGui::SameLine(0,4);
            char lbuf[28]{};std::snprintf(lbuf,sizeof(lbuf),"%s##lb%d",lbLabels[k],k);
            if(ui::choice(lbuf,lb==k,{third,23.f}))wuwa_live_dance::opticsLetterbox=k;
        }

        const bool dofOn=wuwa_live_dance::opticsDofEnabled.load();
        const bool hudOff=wuwa_live_dance::opticsHideHud.load();
        if(ui::choice(dofOn?(zh?"景深虚化 · 开":"DOF · On"):(zh?"景深虚化 · 关":"DOF · Off"),dofOn,{half,26.f}))
            wuwa_live_dance::opticsDofEnabled=!dofOn;
        ImGui::SameLine(0,4);
        if(ui::choice(hudOff?(zh?"隐藏界面 · 开":"Hide HUD · On"):(zh?"隐藏界面 · 关":"Hide HUD · Off"),hudOff,{half,26.f}))
            wuwa_live_dance::opticsHideHud=!hudOff;

        if(dofOn){
            float fstop=wuwa_live_dance::opticsFstop.load();
            {
                ui::FontScope f(12);
                ImGui::TextUnformatted(zh?"虚化光圈":"Aperture");
                char vb[20]{};std::snprintf(vb,sizeof(vb),"f/%.1f",fstop);
                ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ImGui::TextUnformatted(vb);
                ImGui::PopStyleColor();
            }
            if(ui::slider("##opt_fstop",&fstop,0.9f,8.0f,w))wuwa_live_dance::opticsFstop=fstop;

            const bool af=wuwa_live_dance::opticsAutoFocus.load();
            if(ui::choice(af?(zh?"对焦 · 自动追踪演员":"Focus · Auto actor"):(zh?"对焦 · 手动焦距":"Focus · Manual"),af,{w,23.f}))
                wuwa_live_dance::opticsAutoFocus=!af;
            if(!af){
                float fd=wuwa_live_dance::opticsFocusDist.load();
                {
                    ui::FontScope f(12);
                    ImGui::TextUnformatted(zh?"对焦距离":"Focus dist");
                    char vb[20]{};std::snprintf(vb,sizeof(vb),"%.0f cm",fd);
                    ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
                    ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                    ImGui::TextUnformatted(vb);
                    ImGui::PopStyleColor();
                }
                if(ui::slider("##opt_fdist",&fd,60.f,1200.f,w))wuwa_live_dance::opticsFocusDist=std::round(fd);
            }
        }

        float bloom=wuwa_live_dance::opticsBloom.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"柔光 Bloom":"Bloom");
            char vb[20]{};std::snprintf(vb,sizeof(vb),"%.2f",bloom);
            ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(vb);
            ImGui::PopStyleColor();
        }
        if(ui::slider("##opt_bloom",&bloom,0.f,2.0f,w))wuwa_live_dance::opticsBloom=bloom;

        float vig=wuwa_live_dance::opticsVignette.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"电影暗角":"Vignette");
            char vb[20]{};std::snprintf(vb,sizeof(vb),"%.2f",vig);
            ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(vb);
            ImGui::PopStyleColor();
        }
        if(ui::slider("##opt_vig",&vig,0.f,1.0f,w))wuwa_live_dance::opticsVignette=vig;
        ImGui::PopID();
    }

    // Complete Right Side-Pane: Playback Settings (100% of r15 controls + actor physics/mirror overview!)
    void draw_project_side_settings(bool zh,const wuwa_live_dance::Clip* clip,int dancers,const wuwa_live_duo::ActorStage& stage,bool locked){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& player=wuwa_live_dance::player;
        auto& m=mmd_;
        const float w=ImGui::GetContentRegionAvail().x;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(zh?"播放设置":"Playback settings");
        ImGui::SameLine(w-56.f);
        if(ui::choice(zh?"完成":"Done",false,{56.f,26.f})){close_project_side_pane();return;}

        // 1. Speed + 1.0x reset
        auto speed=player.tempo.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"播放速度":"Speed");
            char sb[16]{};std::snprintf(sb,sizeof(sb),"%.2fx",speed);
            ImGui::SameLine(w-ImGui::CalcTextSize(sb).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(sb);
            ImGui::PopStyleColor();
        }
        bool speedChanged=ui::slider("##mmd_speed",&speed,.35f,1.6f,w-54.f);
        ImGui::SameLine(0,4);
        if(ui::choice("1.0x",false,{50.f,24.f})){speed=1.f;speedChanged=true;}
        if(speedChanged){
            player.tempo=speed;
            auto& desk=duo::desk;
            std::scoped_lock lock(desk.mutex);
            auto& live=desk.stage;
            if(live.hand&&live.kind==duo::Duet)live.publish(live.lead);
        }

        // 2. 4-toggle row: Music | Repeat | Local cloth | Lock Bangs
        const auto* entry=m.selected();
        const bool importing=!m.source.empty();
        const bool hasAudOverride=(!m.changes[3].empty()&&m.changes[3]!="-")||(!m.changes[11].empty()&&m.changes[11]!="-");
        const bool audio=clip?clip->has_music:(hasAudOverride||(importing?m.audio>=0:!entry||!entry->imported||!entry->audioTrack.empty()));
        const float third=(w-8.f)/3.f;
        const float quarter=(w-12.f)/4.f;
        ImGui::BeginDisabled(!audio);
        if(ui::choice(audio?(zh?"音乐":"Music"):(zh?"无音轨":"Silent"),audio&&player.music.load(),{quarter,27.f}))
            player.music=!player.music.load();
        ImGui::EndDisabled();
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"循环":"Repeat",player.loop.load(),{quarter,27.f}))
            player.loop=!player.loop.load();
        ImGui::SameLine(0,4);
        const bool allNative=clip&&clip->nativeCount()==clip->sides();
        ImGui::BeginDisabled(allNative);
        if(ui::choice(zh?"自研衣发":"Local",player.liveFabric.load(),{quarter,27.f}))
            player.liveFabric=!player.liveFabric.load();
        ImGui::EndDisabled();
        ImGui::SameLine(0,4);
        const bool bangsAvailable=!allNative&&player.liveFabric.load()&&(!clip||clip->xpbd_fabric);
        ImGui::BeginDisabled(!bangsAvailable);
        if(ui::choice(zh?"固定刘海":"Bangs",player.lockBangs.load(),{quarter,27.f}))
            player.lockBangs=!player.lockBangs.load();
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"实时锁定前额刘海保持原发型，无需重新烘焙。":"Lock front bangs to sculpted pose in real time (no rebake).");
        ImGui::EndDisabled();

        // 3. Volume slider
        if(audio&&player.music.load()){
            float volume=player.volume.load();
            {
                ui::FontScope f(12);
                ImGui::TextUnformatted(zh?"音乐音量":"Volume");
                char vb[16]{};std::snprintf(vb,sizeof(vb),"%.0f%%",volume*100.f);
                ImGui::SameLine(w-ImGui::CalcTextSize(vb).x);
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ImGui::TextUnformatted(vb);
                ImGui::PopStyleColor();
            }
            if(ui::slider("##mmd_volume",&volume,0.f,1.f,w))player.volume=volume;
        }
        if(player.sound_error.load())ui::muted(zh?"音乐输出不可用":"Audio output failed");

        // 4. Gaze assist toggle
        const bool allAuthored=clip&&clip->has_faces_v2()&&clip->authored_gaze==((1<<clip->sides())-1);
        if(allAuthored){
            ui::muted(zh?"视线 · 原作":"Gaze · Authored");
        }else{
            const bool en=player.assistGaze.load();
            const char* gl=en?(zh?"视线 · 缺失时跟随转头":"Gaze · Follow if missing")
                             :(zh?"视线 · 仅使用原作":"Gaze · Authored only");
            if(ui::choice(gl,en,{w,26.f}))player.assistGaze=!en;
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"只补没有视线轨的演员。点击切换。":"Only fills missing gaze.");
        }

        // 5. Floor trim 1..N + Auto reset
        const auto ens=clip?player.ensemble.load():std::shared_ptr<const wuwa_live_dance::Ensemble>{};
        const int trimCount=std::clamp(ens?ens->count:dancers,1,wuwa_live_dance::max_cast);
        for(int s=0;s<trimCount;++s){
            auto& trim=wuwa_live_dance::heightTrim[s];
            float value=trim.load();
            float baseShift=0.f;
            if(ens&&s<ens->count&&ens->members[s].clip)baseShift=ens->members[s].clip->floorShift[ens->members[s].clipSide];
            else if(clip&&s<clip->sides())baseShift=clip->floorShift[s];
            ImGui::PushID(300+s);
            {
                ui::FontScope f(12);
                if(trimCount<=2)ImGui::Text(zh?"%c 贴地微调":"%c Floor",'A'+s);
                else{
                    const int num=(ens&&s<ens->count&&ens->members[s].displayNumber>0)?ens->members[s].displayNumber:(s+1);
                    ImGui::Text(zh?"%d号 贴地微调":"#%d Floor",num);
                }
                char fb[20]{};std::snprintf(fb,sizeof(fb),"%+.1f cm",baseShift+value);
                ImGui::SameLine(w-ImGui::CalcTextSize(fb).x);
                ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
                ImGui::TextUnformatted(fb);
                ImGui::PopStyleColor();
            }
            if(ui::slider("##floor",&value,-15.f,15.f,w-54.f))trim=value;
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"自动":"Auto",false,{50.f,24.f}))trim=0.f;
            ImGui::PopID();
        }

        // 6. Frame step + A/B Loop
        ImGui::Separator();
        const float duration=clip?clip->duration():0.f;
        const float t=clip?player.time.load():0.f;
        const float from=player.loop_from.load(),to=player.loop_to.load();
        {
            ui::FontScope f(12);
            if(clip)ImGui::Text(zh?"区间 %s - %s":"Loop %s - %s",mmd_time(from).c_str(),mmd_time(to<0?duration:to).c_str());
            else ImGui::TextDisabled("%s",zh?"逐帧与区间循环（播放后可用）":"Frame step & A/B loop");
        }
        const float half=(w-4.f)*.5f;
        ImGui::BeginDisabled(!clip||!player.paused.load());
        if(ui::choice(zh?"上一帧":"Prev",false,{half,25.f}))player.seek=(std::max)(0.f,t-1.f/60.f);
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"下一帧":"Next",false,{half,25.f}))player.seek=(std::min)(duration,t+1.f/60.f);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!clip||t>=(to<0?duration:to)-.016f);
        if(ui::choice(zh?"设起点":"Set in",false,{third,25.f})){player.loop_from=t;player.loop=true;}
        ImGui::EndDisabled();ImGui::SameLine(0,4);
        ImGui::BeginDisabled(!clip||t<=from+.016f);
        if(ui::choice(zh?"设终点":"Set out",false,{third,25.f})){player.loop_to=t;player.loop=true;}
        ImGui::EndDisabled();ImGui::SameLine(0,4);
        ImGui::BeginDisabled(!clip);
        if(ui::choice(zh?"全曲":"Full",false,{third,25.f})){player.loop_from=0.f;player.loop_to=-1.f;}
        ImGui::EndDisabled();

        // 7. Audio delay continuous slider + -50ms / Reset / +50ms
        float delay=player.audio_delay.load();
        {
            ui::FontScope f(12);
            ImGui::TextUnformatted(zh?"音画延迟":"Audio delay");
            char db[20]{};std::snprintf(db,sizeof(db),"%+.2fs",delay);
            ImGui::SameLine(w-ImGui::CalcTextSize(db).x);
            ImGui::PushStyleColor(ImGuiCol_Text,ui::accent_col());
            ImGui::TextUnformatted(db);
            ImGui::PopStyleColor();
        }
        if(ui::slider("##mmd_delay",&delay,-2.f,2.f,w))player.audio_delay=delay;
        if(ui::choice("-50ms",false,{third,24.f}))player.audio_delay=std::clamp(delay-.05f,-2.f,2.f);
        ImGui::SameLine(0,4);
        if(ui::choice(zh?"归零":"Reset",false,{third,24.f}))player.audio_delay=0.f;
        ImGui::SameLine(0,4);
        if(ui::choice("+50ms",false,{third,24.f}))player.audio_delay=std::clamp(delay+.05f,-2.f,2.f);

        // 8. Project actors physics & mirror overview (all 1..N actors)
        ImGui::Separator();
        ui::muted(zh?"演员物理与镜像（右键头像也可改）":"Actors physics & mirror");
        ImGui::BeginDisabled(locked);
        const char* pLabels[3]{zh?"自动":"Auto",zh?"原生":"Native",zh?"自研":"Local"};
        const bool nativeReady=wuwa_live_mmd::native_package_ready();
        auto& proj=projects_[project_];
        for(int i=0;i<proj.count;++i){
            const int gi=i/2,si=i%2;
            auto& gm=(gi==group_)?m:proj.groups[gi];
            ImGui::PushID(700+i);
            const int slot=gm.slots[si];
            const bool hasRole=slot>=0&&slot<duo::ActorStage::max_actors&&stage.actors[slot].model>=0;
            const int model=hasRole?stage.actors[slot].model:-1;
            const char* nm=hasRole?(zh?duo::roles[model].zh:duo::roles[model].en):(zh?"未选角":"Unassigned");
            ImGui::AlignTextToFramePadding();
            {ui::FontScope f(12);ImGui::Text("%d·%s",i+1,nm);}
            ImGui::SameLine(w-66.f);
            if(ui::choice(gm.mirror[si]?(zh?"镜像:开":"Mir:On"):(zh?"镜像:关":"Mir:Off"),gm.mirror[si],{66.f,23.f})){
                gm.mirror[si]=!gm.mirror[si];
                if(auto liveEns=player.ensemble.load()){
                    for(int k=0;k<liveEns->count;++k)if(liveEns->members[k].stageSlot==slot)player.mirror[k].store(gm.mirror[si]);
                }else if(i<wuwa_live_dance::max_cast){
                    player.mirror[i].store(gm.mirror[si]);
                }
                remember_group();
            }
            const int choice=hasRole?peek_project_physics(stage,gm,si):wuwa_live_dance::Automatic;
            ImGui::BeginDisabled(!hasRole);
            for(int k=0;k<3;++k){
                if(k)ImGui::SameLine(0,4);
                char pb[28]{};std::snprintf(pb,sizeof(pb),"%s##sp%d",pLabels[k],k);
                if(mmd_physics_choice(pb,k,choice,nativeReady,model,{third,23.f},zh)){
                    m.ensure_physics_loaded();
                    m.physics[gm.physics_key(stage,si)]=k;
                    m.savePhysics();
                }
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        if(m.saveFailed)ui::muted(zh?"物理选择无法写入设置，仅本次有效。":"Physics choice could not be saved.");
        ImGui::EndDisabled();

        // 9. MMD Cache Manager (junk & obsolete cleanup + safe recomputable cache clear)
        ImGui::Separator();
        if(!cacheStatsLoaded_){
            cacheStats_=wuwa_live_mmd::scan_cache_stats();
            cacheStatsLoaded_=true;
        }
        ImGui::AlignTextToFramePadding();
        {ui::FontScope f(12);ImGui::TextDisabled("%s",zh?"缓存管理（保留原舞库与项目）":"Cache manager (keeps library)");}
        ImGui::SameLine(w-52.f);
        if(ui::choice(zh?"刷新":"Scan",false,{52.f,22.f})){
            cacheStats_=wuwa_live_mmd::scan_cache_stats();
            cacheStatsLoaded_=true;
            cacheConfirmUntil_=0;
        }
        {
            ui::FontScope f(12);
            const auto junkTxt=format_cache_bytes(cacheStats_.junkBytes);
            const auto recTxt=format_cache_bytes(cacheStats_.recomputeBytes);
            ImGui::TextUnformatted(zh?"临时与旧版垃圾":"Temp & obsolete");
            ImGui::SameLine(w-ImGui::CalcTextSize(junkTxt.c_str()).x);
            ImGui::PushStyleColor(ImGuiCol_Text,cacheStats_.junkBytes>0?ui::accent_col():ImGui::GetColorU32(ImGuiCol_TextDisabled));
            ImGui::TextUnformatted(junkTxt.c_str());
            ImGui::PopStyleColor();

            ImGui::TextUnformatted(zh?"可重算衣发/动作缓存":"Recomputable cache");
            ImGui::SameLine(w-ImGui::CalcTextSize(recTxt.c_str()).x);
            ImGui::TextDisabled("%s",recTxt.c_str());
        }
        ImGui::BeginDisabled(locked);
        if(ui::choice(zh?"清理垃圾与旧版缓存":"Clean temp & obsolete",cacheStats_.junkBytes>0,{w,26.f})){
            uint32_t skipped=0;
            const uint64_t freed=wuwa_live_mmd::clean_junk_cache(skipped);
            cacheStats_=wuwa_live_mmd::scan_cache_stats();
            cacheConfirmUntil_=0;
            project_toast((zh?"已清理 ":"Freed ")+format_cache_bytes(freed)+(skipped?(zh?"（跳过占用项）":" (some locked)"):""));
        }
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",zh?"清理 Native39 临时作业、旧版衣发缓存与中断残片，不影响下次直接播放。":"Removes Native39 temp jobs, legacy fabric caches & .tmp files. Zero rebake needed.");

        const bool confirmNow=GetTickCount64()<cacheConfirmUntil_;
        if(confirmNow)ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(150,52,52,220));
        if(ui::choice(confirmNow?(zh?"再次点击确认清空缓存":"Click again to confirm clear")
                                :(zh?"清空重算缓存（保留舞库）":"Clear recomputable cache"),false,{w,26.f})){
            if(!confirmNow){
                cacheConfirmUntil_=GetTickCount64()+4000ull;
            }else{
                uint32_t skipped=0;
                const uint64_t freed=wuwa_live_mmd::clean_recompute_cache(skipped);
                cacheStats_=wuwa_live_mmd::scan_cache_stats();
                cacheConfirmUntil_=0;
                project_toast((zh?"已释放 ":"Freed ")+format_cache_bytes(freed)+(zh?"（原舞库完好）":" (library safe)"));
                if(!wuwa_live_mmd::service.busy())m.submit({});
            }
        }
        if(confirmNow)ImGui::PopStyleColor();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",zh?"清空 XPBD 衣发缓存、原生编译缓存和可重算动作缓存；严格保留原始 VMD、音乐、项目与内置曲目。":"Clears XPBD, Native39 body cache & recomputable .wls/.wld; strictly preserves source VMDs, audio, projects & built-in songs.");
        ImGui::EndDisabled();
    }

    void mmd_transport_body(const wuwa_live_duo::ActorStage& stage,const wuwa_live_dance::Clip& clip,bool zh){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        namespace mm=wuwa_live_mmd;
        auto& player=wuwa_live_dance::player;
        const float width=ImGui::GetContentRegionAvail().x;
        const auto ens=player.ensemble.load();
        const float duration=(ens&&ens->duration>0.f)?ens->duration:clip.duration(),t=player.time.load();

        ImGui::TextUnformatted(project_truncate_utf8(mmd_.playing.empty()?projects_[project_].name:mmd_.playing,width-110.f).c_str());
        const auto timeStr=mmd_time(t)+" / "+mmd_time(duration);
        ImGui::SameLine(width-ImGui::CalcTextSize(timeStr.c_str()).x);
        ImGui::TextDisabled("%s",timeStr.c_str());

        const int castCount=ens?ens->count:clip.sides();
        for(int k=0;k<castCount;++k){
            const int model=ens?ens->members[k].model:(k?clip.reply:clip.lead);
            const auto* mClip=ens?ens->members[k].clip.get():&clip;
            const int cSide=ens?ens->members[k].clipSide:k;
            const int num=(ens&&ens->members[k].displayNumber>0)?ens->members[k].displayNumber:(group_*2+k+1);
            if(!mClip||model<0||model>=int(std::size(duo::roles)))continue;
            const auto& r=duo::roles[model];
            const char* value=player.appliedPhysics[k].load();
            const std::string_view actual=value?value:"";
            const char* status=actual=="native"?(zh?"原生":"Native"):
                actual=="cache40xpbd"?(zh?"XPBD":"XPBD"):
                actual=="cache31"?(zh?"缓存":"Cache"):
                (actual=="live31"||actual=="liveChains")?(zh?"实时":"Live"):
                actual=="off"?(zh?"关":"Off"):actual=="embedded"?(zh?"内置":"Baked"):
                actual=="unsupported"?(zh?"不支持":"N/A"):(zh?"准备":"Init");
            const bool face=(mClip->face_sides&(1<<cSide))!=0;
            const bool mirrored=player.mirror[k].load();
            ui::FontScope f(12);
            if(castCount>2&&(k%2)==1)ImGui::SameLine(width*.5f);
            ImGui::TextDisabled("%d·%s · %s%s · %s",num,zh?r.zh:r.en,status,
                mirrored?(zh?"·镜":"·M"):"",
                face?(zh?"表情":"Face"):(zh?"无表情":"NoFace"));
        }
        if(const auto preview=mmd_.preview.lock();preview&&preview.get()==&clip){
            if(mm::service.phase()==mm::Phase::Fabric){
                const int value=mm::service.progress();
                if(value>=0)ImGui::TextDisabled(zh?"动作预览 · 衣发预计算 %d%%":"Preview · Baking cloth %d%%",value);
                else ui::muted(zh?"动作预览 · 衣发预计算中":"Preview · Baking cloth");
            }else if(mmd_.last&&mmd_.last->prepared&&mmd_.last->cloth==mm::Cloth::Ready)
                ui::muted(zh?"预计算完成，重新播放时使用缓存。":"Cache ready for next playback.");
        }
        float progress=t;
        if(ui::slider("##mmd_progress",&progress,0.f,duration,width))player.seek=progress;
        auto control=[&](int hand){
            auto& desk=duo::desk;
            std::scoped_lock lock(desk.mutex);
            auto& live=desk.stage;
            if(!live.hand||live.kind!=duo::Duet||player.active.load().get()!=&clip)return;
            if(hand!=3)player.paused=hand==2;
            live.hand=hand;
            if(hand==3)live.queued=-1;
            live.publish(live.lead);
        };
        const float cell=(width-18.f)/4.f;
        ImGui::BeginDisabled(stage.hand==3);
        if(ui::choice("-5 s",false,{cell,30.f}))player.seek=(std::max)(0.f,t-5.f);
        ImGui::SameLine(0,6);
        if(ui::choice(stage.hand==2?(zh?"继续":"Resume"):(zh?"暂停":"Pause"),true,{cell,30.f}))control(stage.hand==2?1:2);
        ImGui::SameLine(0,6);
        if(ui::choice("+5 s",false,{cell,30.f}))player.seek=(std::min)(t+5.f,duration);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"停止":"Stop",false,{cell,30.f}))control(3);
        ImGui::EndDisabled();
    }

    // Card 3: Always-visible Lens Bar + Inline FOV/Camera option + Playback / Baking / Staging / Conflict
    void draw_mmd_card3(const wuwa_live_duo::ActorStage& stage,bool zh,bool ready,bool busy){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        namespace mm=wuwa_live_mmd;
        auto& m=mmd_;
        if(!ui::section("##mmd_card_play")){ui::end_section();return;}
        const float w=ImGui::GetContentRegionAvail().x;

        if(stage.hand&&stage.kind!=duo::Duet){
            ui::muted(zh?"请先结束当前互动。":"End the interaction first.");
            if(ui::choice(zh?"返回互动":"Open Pair",false,{150.f,30.f}))studio_page(5);
            ui::end_section();
            return;
        }

        auto clip=(stage.hand&&stage.kind==duo::Duet)?wuwa_live_dance::player.active.load():std::shared_ptr<const wuwa_live_dance::Clip>{};
        auto liveEns=clip?wuwa_live_dance::player.ensemble.load():std::shared_ptr<const wuwa_live_dance::Ensemble>{};
        const int barDancers=clip?(liveEns?liveEns->count:clip->sides()):projects_[project_].count;
        draw_mmd_camera_bar(zh,clip.get(),barDancers);

        if(busy){
            const auto phase=mm::service.phase();
            if(phase!=mm::Phase::Dialog&&phase!=mm::Phase::Library&&phase!=mm::Phase::Inspect){
                if(!m.source.empty())ImGui::TextWrapped("%s",m.source.title.c_str());
                else if(auto* album=m.selected())ImGui::TextWrapped("%s",album->name.c_str());
            }
            const int progress=phase==mm::Phase::Fabric?mm::service.progress():-1;
            const int gTotal=mm::service.group_total(),gCur=mm::service.group_index()+1;
            if(gTotal>1&&phase!=mm::Phase::NativeSetup)ImGui::Text(zh?"演员 %d/%d · %s    %u s":"Actor %d/%d · %s    %u s",gCur,gTotal,mmd_phase(phase,zh),mm::service.elapsed());
            else ImGui::Text("%s    %u s",mmd_phase(phase,zh),mm::service.elapsed());
            if(progress>=0){ImGui::SameLine();ImGui::Text("%d%%",progress);}
            if(phase!=mm::Phase::Dialog)
                ImGui::ProgressBar(progress>=0?progress*.01f:-float(ImGui::GetTime()+1.0),{-1,8},"");
            if(m.autoPlay){
                ui::muted(zh?"完成后自动播放，可收起 F11。":"Starts when ready. You can close F11.");
                const bool canPrev=phase==mm::Phase::Fabric&&ready&&mm::service.can_preview(stage);
                if(phase!=mm::Phase::Dialog){
                    const float abortW=74.f;
                    const float restW=w-abortW-6.f;
                    if(canPrev){
                        const float halfRest=(restW-6.f)*.5f;
                        if(ui::choice(zh?"取消自动播":"Prep only",false,{halfRest,30.f})){
                            mm::service.cancel_start();m.autoPlay=false;
                        }
                        ImGui::SameLine(0,6);
                        if(ui::choice(zh?"先看动作":"Preview",true,{halfRest,30.f})&&mm::service.start_preview()){
                            m.autoPlay=false;
                            m.preview=wuwa_live_dance::player.active.load();
                            if(!m.source.empty())m.playing=m.source.title;
                            else if(auto* album=m.selected())m.playing=album->name;
                        }
                    }else{
                        if(ui::choice(zh?"取消自动播放":"Prepare only",false,{restW,30.f})){
                            mm::service.cancel_start();m.autoPlay=false;
                        }
                    }
                    ImGui::SameLine(0,6);
                    ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(142,48,48,220));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(175,58,58,240));
                    if(ui::choice(zh?"中止":"Abort",false,{abortW,30.f})){
                        mm::service.abort_baking();m.autoPlay=false;
                    }
                    ImGui::PopStyleColor(2);
                    if(canPrev)ui::muted(zh?"预览时继续计算，缓存下次播放生效。":"Preview while baking. Cache applies on replay.");
                }else{
                    if(ui::choice(zh?"取消自动播放":"Prepare only",false,{148.f,30.f})){
                        mm::service.cancel_start();m.autoPlay=false;
                    }
                }
            }else if(phase!=mm::Phase::Dialog){
                ui::muted(zh?"后台处理中，可收起 F11。":"Preparing in the background.");
                ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(142,48,48,220));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(175,58,58,240));
                if(ui::choice(zh?"中止烘焙":"Abort baking",false,{112.f,28.f})){
                    mm::service.abort_baking();
                }
                ImGui::PopStyleColor(2);
            }
        }else if(clip){
            if(!wuwa_live_dance::player.tick.load()&&stage.hand!=3){
                ImGui::Text("%s    %u s",zh?"等待演员和物理就绪":"Waiting for actors and physics",mm::service.elapsed());
                ImGui::ProgressBar(-float(ImGui::GetTime()+1.0),{-1,8},"");
                if(ui::choice(zh?"取消播放":"Cancel playback",false,{160.f,30.f})){
                    std::scoped_lock lock(duo::desk.mutex);
                    auto& live=duo::desk.stage;
                    if(live.hand&&live.kind==duo::Duet&&wuwa_live_dance::player.active.load()==clip){
                        live.hand=3;live.queued=-1;live.publish(live.lead);
                    }
                }
            }else{
                mmd_transport_body(stage,*clip,zh);
            }
        }else{
            if(!m.error.empty()){
                ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(242,155,155,255));
                ImGui::TextWrapped("%s",mmd_error(m.error,zh));
                ImGui::PopStyleColor();
            }
            constexpr int N=duo::ActorStage::max_actors;
            const auto& proj=projects_[project_];
            const bool pairedDuet=project_uses_paired_duet(proj);
            bool allCast=true,allVisible=true,allTracks=true,allSupported=true,dupSlot=false,allCached=true;
            int missCastIdx=-1,missTrackIdx=-1,dupIdx=-1;
            bool slotSeen[N]{};
            for(int i=0;i<proj.count;++i){
                const int gi=i/2,si=i%2;
                const auto& gm=(gi==group_)?m:proj.groups[gi];
                const int sl=gm.slots[si];
                const bool has=sl>=0&&sl<N&&stage.actors[sl].model>=0;
                if(!has){
                    if(missCastIdx<0)missCastIdx=i;
                    allCast=false;
                }else{
                    if(slotSeen[sl]){dupSlot=true;if(dupIdx<0)dupIdx=i;}
                    slotSeen[sl]=true;
                    allVisible&=stage.actors[sl].visible;
                    allSupported&=mm::supported_model(stage.actors[sl].model);
                }
                const auto gData=group_tracks(gm);
                const auto* ge=group_entry(gm);
                const bool hasTr=gm.changes[si]!="-"&&(!gm.changes[si].empty()||!gData[si].empty());
                if(!hasTr){
                    if(missTrackIdx<0)missTrackIdx=i;
                    allTracks=false;
                }
                if(!pairedDuet){
                    const bool c=has&&si==0&&gm.source.empty()&&ge&&ge->dancers==1&&!group_mixed(gm)&&
                        ge->pairs.contains({stage.actors[sl].model,-1});
                    allCached&=c;
                }
            }
            if(pairedDuet){
                const auto& g0=(group_==0)?m:proj.groups[0];
                const auto* e0=group_entry(g0);
                allCached=allCast&&g0.source.empty()&&e0&&!group_mixed(g0)&&
                    e0->pairs.contains({stage.actors[g0.slots[0]].model,stage.actors[g0.slots[1]].model});
                if(allCached)allTracks=true;
            }
            const bool allOk=allCast&&!dupSlot&&allSupported&&allTracks;

            if(!ready)ui::muted(zh?"进入大世界并启用 WuWaLive 后可以选角和播放。":"Enable WuWaLive in world to cast and play.");
            else if(dupSlot)ui::muted(zh?"同台演员需要各自占用独立舞台位，请重新选角。":"Each actor needs a distinct stage slot.");
            else if(allCast&&!allSupported)ui::muted(mmd_error("model",zh));
            else if(allCast&&!allVisible)ui::muted(zh?"等待演员模型加载现身…":"Waiting for actors to appear...");
            else if(allCached&&m.last&&m.last->prepared&&m.last->folder==proj.groups[0].album)
                ImGui::TextDisabled(zh?"已准备 · %s":"Ready · %s",mmd_cloth(m.last->cloth,zh));
            if(!stage.pair_error.empty()&&stage.kind==duo::Duet)
                ui::muted(zh?"上次演出中断，请检查演员状态和站位。":"Last playback interrupted.");

            char playText[96]{};
            if(!allCast&&ready&&missCastIdx>=0){
                std::snprintf(playText,sizeof(playText),zh?"选择 %d 号角色":"Cast #%d",missCastIdx+1);
            }else if(dupSlot&&ready&&dupIdx>=0){
                std::snprintf(playText,sizeof(playText),zh?"更换 %d 号站位":"Re-cast #%d",dupIdx+1);
            }else if(allCast&&!allTracks&&ready&&missTrackIdx>=0){
                std::snprintf(playText,sizeof(playText),zh?"选择 %d 号动作":"Pick #%d motion",missTrackIdx+1);
            }else if(allCached){
                if(proj.count>1)std::snprintf(playText,sizeof(playText),zh?"播放项目（%d人）":"Play project (%d)",proj.count);
                else std::snprintf(playText,sizeof(playText),"%s",zh?"播放项目":"Play project");
            }else{
                if(proj.count>1)std::snprintf(playText,sizeof(playText),zh?"准备并播放（%d人）":"Prepare & play (%d)",proj.count);
                else std::snprintf(playText,sizeof(playText),"%s",zh?"准备并播放":"Prepare & play");
            }

            const bool guided=ready&&(!allCast||dupSlot||!allTracks);
            const bool canPlay=ready&&allOk&&allVisible;
            ImGui::BeginDisabled(!canPlay&&!guided);
            if(ui::choice(playText,canPlay,{w-102.f,34.f})){
                if(!allCast&&missCastIdx>=0){
                    const int tg=missCastIdx/2,ts=missCastIdx%2;
                    if(tg!=group_){remember_group();activate_project(project_,tg);}
                    m.editSide=ts;
                    projectSidePane_=ProjectSidePane::Roles;
                    partner_filter_.fill(0);partner_picker_page_=0;
                }else if(dupSlot&&dupIdx>=0){
                    const int dg=dupIdx/2,ds=dupIdx%2;
                    if(dg!=group_){remember_group();activate_project(project_,dg);}
                    m.editSide=ds;
                    projectSidePane_=ProjectSidePane::Roles;
                    partner_filter_.fill(0);partner_picker_page_=0;
                }else if(!allTracks&&missTrackIdx>=0){
                    const int tg=missTrackIdx/2,ts=missTrackIdx%2;
                    if(tg!=group_){remember_group();activate_project(project_,tg);}
                    m.editSide=ts;
                    mm::Request req;req.task=mm::Task::Pick;
                    req.selection=std::string("track\n")+"BBCAFFLLGGCA"[ts];
                    m.pendingTrack=ts;
                    m.submit(std::move(req));
                }else{
                    mmd_prepare_project(stage,true);
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0,6);
            ImGui::BeginDisabled(!allOk||!ready);
            if(ui::choice(zh?"仅预计算":"Prepare",false,{96.f,34.f}))mmd_prepare_project(stage,false);
            ImGui::EndDisabled();
        }
        ui::end_section();
    }

    void draw_mmd(const wuwa_live_state::RuntimeStatus& status,uint32_t lang,uint64_t texture){
        namespace duo=wuwa_live_duo;
        namespace mm=wuwa_live_mmd;
        const bool zh=lang==0;
        auto& m=mmd_;
        projects_open();
        const int curGroupActors=std::clamp(projects_[project_].count-group_*2,1,2);
        if(m.sync(curGroupActors)){
            if(m.last&&m.last->prepared&&m.last->groupCount>1){
                auto& p=projects_[project_];
                if(m.last->started&&!p.name.empty())m.playing=p.name;
            }
            remember_group();
        }

        duo::ActorStage stage;
        {
            auto& desk=duo::desk;
            std::scoped_lock lock(desk.mutex);
            stage=desk.stage;
        }
        const bool ready=status.in_world&&status.host_ready&&!status.faulted&&wuwa_live_settings::store.get().enabled;
        const bool busy=mm::service.busy();
        const bool locked=busy||stage.hand!=0;
        const float avail=ImGui::GetContentRegionAvail().x;
        const bool showSide=project_side_open()&&avail>=620.f;

        if(showSide){
            // 2-column native layout: exact 424px main (pixel-identical to 480px mode) + 270px side-pane inside 760px F11!
            ImGui::PushStyleColor(ImGuiCol_ChildBg,IM_COL32(0,0,0,0));
            if(ImGui::BeginChild("##mmd_left_col",ImVec2(424.f,0.f),
                ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysAutoResize,
                ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
                draw_project_card1_and_card2(stage,texture,zh,ready,busy);
                draw_mmd_card3(stage,zh,ready,busy);
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            ImGui::SameLine(0.f,10.f);
            const float sideW=(std::max)(240.f,ImGui::GetContentRegionAvail().x);
            ImGui::PushStyleColor(ImGuiCol_ChildBg,IM_COL32(19,25,34,255));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,5.f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(12.f,12.f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(6.f,9.f));
            if(ImGui::BeginChild("##mmd_right_side",ImVec2(sideW,0.f),
                ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysAutoResize|ImGuiChildFlags_AlwaysUseWindowPadding|ImGuiChildFlags_Borders,
                ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
                auto clip=(stage.hand&&stage.kind==duo::Duet)?wuwa_live_dance::player.active.load():std::shared_ptr<const wuwa_live_dance::Clip>{};
                auto sideEns=clip?wuwa_live_dance::player.ensemble.load():std::shared_ptr<const wuwa_live_dance::Ensemble>{};
                const int sideDancers=clip?(sideEns?sideEns->count:clip->sides()):projects_[project_].count;
                switch(projectSidePane_){
                case ProjectSidePane::Roles:    draw_project_side_roles(stage,texture,zh,ready,locked); break;
                case ProjectSidePane::Stage:    draw_project_side_stage(stage,texture,zh,locked); break;
                case ProjectSidePane::Camera:   draw_project_side_camera(zh,clip.get(),sideDancers,stage,locked); break;
                case ProjectSidePane::Library:  draw_project_side_library(zh,ready,locked); break;
                case ProjectSidePane::Settings: draw_project_side_settings(zh,clip.get(),sideDancers,stage,locked); break;
                default: break;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor();
        }else{
            draw_project_card1_and_card2(stage,texture,zh,ready,busy);
            draw_mmd_card3(stage,zh,ready,busy);
        }
    }
