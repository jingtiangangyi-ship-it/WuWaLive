    struct MmdPanel {
        std::shared_ptr<const wuwa_live_mmd::Result> last,library;
        wuwa_live_mmd::Files source;
        std::filesystem::path album;
        std::map<std::string,int> physics;
        bool loadedPhysics{},saveFailed{};
        static auto physicsFile(){
            return wuwa_live_dance::directory.parent_path()/L"WuWaLiveMMD"/L"physics-choices.txt";
        }
        int& choiceFor(const wuwa_live_duo::ActorStage& stage,int side){
            if(!loadedPhysics){
                loadedPhysics=true;
                std::ifstream file(physicsFile());
                std::string key;
                int mode;
                while(file>>key>>mode)if(mode>=wuwa_live_dance::Native&&mode<=wuwa_live_dance::Local)physics[key]=mode;
            }
            const int slot=slots[side],other=slots[1-side];
            const int model=stage.actors[slot].model;
            std::string key=wuwa_live_duo::roles[model].mesh;
            if(dancers==2&&other>=0&&slot>other&&stage.actors[other].model==model)key+="#2";
            return physics[key];
        }
        void savePhysics(){
            std::ofstream file(physicsFile());
            for(const auto& [key,mode]:physics)if(mode)file<<key<<' '<<mode<<'\n';
            file.close();
            saveFailed=!file;
        }
        int slots[2]{-1,-1},created[4]{},picker{-1};
        int dancers{1},body[2]{0,-1},face[2]{-1,-1},lip[2]{-1,-1},gaze[2]{-1,-1},camera{-1},audio{-1},lens{1};
        bool advanced{},autoPlay{},editing{};
        int requested{},pendingTrack{-1},editSide{},cameraSide{},audioSide{};
        std::array<std::string,12> changes{};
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
                if(body[i]>=0)data[i]=source.bodies[body[i]];
                if(face[i]>=0)data[4+i]=source.faces[face[i]];
                if(lip[i]>=0)data[6+i]=source.lips[lip[i]];
                if(gaze[i]>=0)data[8+i]=source.gazes[gaze[i]];
            }
            if(camera>=0)data[2]=source.cameras[camera];
            if(audio>=0)data[3]=source.sounds[audio];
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
        void import_files(const wuwa_live_mmd::Files& files){
            reset_tracks();source=files;picker=-1;error.clear();
            auto ext=std::filesystem::path(std::u8string(files.path.begin(),files.path.end())).extension();
            const bool package=_wcsicmp(ext.c_str(),L".zip")==0;
            dancers=requested?requested:(package&&source.bodies.size()>1?2:1);
            requested=0;
            editing=dancers==2&&source.bodies.size()==1;
            body[0]=0;body[1]=source.bodies.size()==2?1:-1;
            camera=package&&source.cameras.size()==1?0:-1;
            audio=package&&source.sounds.size()==1?0:-1;
            const auto picked=mmd_filename(files.path);
            auto automatic=[&](const auto& list){
                if(!package&&!list.empty()&&picked==list[0])return 0;
                return package&&source.bodies.size()==1&&list.size()==1?0:-1;
            };
            face[0]=automatic(source.faces);lip[0]=automatic(source.lips);
            gaze[0]=automatic(source.gazes);
            face[1]=lip[1]=gaze[1]=-1;
        }
        void sync(){
            auto& service=wuwa_live_mmd::service;
            service.poll();
            auto result=service.latest_result();
            if(!result||result==last)return;
            last=result;autoPlay=false;
            if(pendingTrack>=0){
                if(!result->picked.empty())changes[pendingTrack]=result->picked;
                pendingTrack=-1;
                if(result->error!="cancel")error=result->error;
                return;
            }
            if(!result->error.empty())requested=0;
            if(result->error=="cancel")return;
            if(!result->files.empty())import_files(result->files);
            if(result->prepared||result->task==wuwa_live_mmd::Task::Refresh){
                library=result;
                if(result->prepared){
                    album=result->folder;source={};picker=-1;
                    if(const auto* e=selected()){
                        reset_tracks(e);dancers=e->dancers;
                        if(result->started)playing=e->name;
                    }
                }else if(source.empty()&&!selected()&&!library->library.empty()){
                    choose(library->library.front());
                }
            }
            error=result->error;
        }
        void submit(wuwa_live_mmd::Request req){
            error.clear();
            autoPlay=req.play;
            if(!wuwa_live_mmd::service.submit(std::move(req))){error="busy";autoPlay=false;}
        }
    } mmd_;

    void enter_mmd(){
        auto& m=mmd_;
        m.sync();
        m.picker=-1;
        if(!m.library&&!wuwa_live_mmd::service.busy())m.submit({});
    }
    static const char* mmd_error(const std::string& code,bool zh){
        if(code=="native-package")return zh?"原生物理组件不完整，未启动播放。":"Native physics package incomplete.";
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
        if(code=="busy")return zh?"任务未启动，请稍后再试。":"Job did not start. Try again.";
        return zh?"导入失败，请检查动作文件。详情见 WuWaLiveMMD/jobs。":"Import failed. Check WuWaLiveMMD/jobs.";
    }
    static const char* mmd_phase(wuwa_live_mmd::Phase phase,bool zh){
        using Phase=wuwa_live_mmd::Phase;
        switch(phase){
        case Phase::Library:return zh?"正在读取舞库":"Reading library";
        case Phase::Dialog:return zh?"请在文件窗口选择 ZIP 或 VMD":"Select a ZIP or VMD";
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
    static void mmd_track(const char* id,const char* label,const std::vector<std::string>& files,
                          int& index,const char* empty,bool optional){
        ImGui::PushID(id);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(92);
        ImGui::SetNextItemWidth(-1);
        const auto name=index<0?std::string(empty):mmd_filename(files[index]);
        if(ImGui::BeginCombo("##file",name.c_str())){
            if(optional&&ImGui::Selectable(empty,index<0))index=-1;
            for(int i=0;i<int(files.size());++i){
                ImGui::PushID(i);
                if(ImGui::Selectable(mmd_filename(files[i]).c_str(),index==i))index=i;
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",files[i].c_str());
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    void draw_mmd_library(bool zh){
        namespace ui=wuwa_live_ui;
        auto& m=mmd_;
        const float width=ImGui::GetContentRegionAvail().x;
        if(!m.source.empty()){
            if(ui::choice(zh?"返回舞库":"Library",false,{86,28})){
                m.source={};m.error.clear();m.picker=-1;m.reset_tracks(m.selected());
                if(auto* e=m.selected())m.dancers=e->dancers;
                return;
            }
            ImGui::SameLine(0,8);
            ImGui::TextWrapped("%s",m.source.title.c_str());
            const float half=(width-6)*.5f;
            if(ui::choice(zh?"单人":"Solo",m.dancers==1,{half,29})){m.dancers=1;m.editSide=m.cameraSide=m.audioSide=0;}
            ImGui::SameLine(0,6);

            if(ui::choice(zh?"双人":"Duet",m.dancers==2,{half,29}))m.dancers=2;

            mmd_track("a",zh?"动作 A":"Motion A",m.source.bodies,m.body[0],zh?"选择动作":"Select",false);
            if(m.dancers==2){

                mmd_track("b",zh?"动作 B":"Motion B",m.source.bodies,m.body[1],zh?"选择动作":"Select",false);

            }
            for(int side=0;side<m.dancers;++side){
                if(!m.source.faces.empty()){
                    const auto label=m.dancers==1?(zh?"表情":"Face"):(side?(zh?"表情 B":"Face B"):(zh?"表情 A":"Face A"));
                    mmd_track(side?"faceB":"faceA",label,m.source.faces,m.face[side],zh?"跟随动作":"From motion",true);
                }
                if(!m.source.lips.empty()){
                    const auto label=m.dancers==1?(zh?"口型":"Lips"):(side?(zh?"口型 B":"Lips B"):(zh?"口型 A":"Lips A"));
                    mmd_track(side?"lipB":"lipA",label,m.source.lips,m.lip[side],zh?"跟随表情或动作":"From face or motion",true);
                }
                if(!m.source.gazes.empty()){
                    const auto label=m.dancers==1?(zh?"视线":"Gaze"):(side?(zh?"视线 B":"Gaze B"):(zh?"视线 A":"Gaze A"));
                    mmd_track(side?"gazeB":"gazeA",label,m.source.gazes,m.gaze[side],zh?"跟随表情或动作":"From face or motion",true);
                }
            }
            mmd_track("cam",m.dancers==1?(zh?"镜头":"Camera"):(zh?"镜头 A":"Cam A"),m.source.cameras,m.camera,zh?"自动全景":"Auto framing",true);
            mmd_track("audio",m.dancers==1?(zh?"音乐":"Music"):(zh?"音乐 A":"Audio A"),m.source.sounds,m.audio,zh?"静音":"Silent",true);
            return;
        }
        for(int mode=1;mode<=2;mode++){
            const char* label=mode==1?(zh?"＋ 单人舞":"New solo"):(zh?"＋ 双人舞":"New duet");
            if(ui::choice(label,true,{(width-96)/2,32})){
                m.requested=mode;
                wuwa_live_mmd::Request req;req.task=wuwa_live_mmd::Task::Pick;
                m.submit(std::move(req));
            }
            ImGui::SameLine(0,6);
        }
        if(ui::choice(zh?"刷新":"Refresh",false,{84,32}))m.submit({});
        if(!m.library||m.library->library.empty()){
            ImGui::TextWrapped("%s",zh?"选择 ZIP 或动作 VMD，自动查找表情、口型、视线、镜头和音乐。":
                "Choose a ZIP or motion VMD to list nearby face, lip, camera and audio files.");
            return;
        }
        const auto title=[&](const auto& e){
            return std::string(e.dancers==1?(zh?"单人  ·  ":"Solo  ·  "):(zh?"双人  ·  ":"Duet  ·  "))+e.name;
        };
        const auto* current=m.selected();
        ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##album",current?title(*current).c_str():(zh?"选择曲目":"Select a dance"))){
            int index=0;
            for(const auto& e:m.library->library){
                ImGui::PushID(index++);
                if(ImGui::Selectable(title(e).c_str(),e.folder==m.album))m.choose(e);
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",wuwa_live_mmd::utf8(e.folder.filename()).c_str());
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    void edit_mmd_tracks(bool zh){
        namespace ui=wuwa_live_ui;
        auto& m=mmd_;
        const float width=ImGui::GetContentRegionAvail().x;
        if(ui::choice(m.editing?(zh?"收起分轨":"Close tracks"):(zh?"补换分轨 · 动作 / 表情 / 音乐 / 镜头":"Edit motion / face / music / camera"),m.editing,{width,28}))m.editing=!m.editing;
        if(!m.editing)return;
        auto current=m.tracks();
        if(m.dancers==2){
            for(int i=0;i<2;i++){
                if(i)ImGui::SameLine(0,6);
                if(ui::choice(i?(zh?"演员 B":"Actor B"):(zh?"演员 A":"Actor A"),m.editSide==i,{(width-6)/2,27}))m.editSide=i;
            }
        }
        const int side=m.editSide;
        auto row=[&](int index,const char* label,const char* fallback){
            ImGui::PushID(index);
            auto& change=m.changes[index];
            auto name=mmd_filename(change.empty()?current[index]:change);
            if(name.empty()||name=="-")name=fallback;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            ImGui::SameLine(82);
            if(ui::choice((name+"###file").c_str(),!change.empty(),{width-147,27})){
                wuwa_live_mmd::Request req;req.task=wuwa_live_mmd::Task::Pick;
                req.selection=std::string("track\n")+"BBCAFFLLGGCA"[index];
                m.pendingTrack=index;m.submit(std::move(req));
            }
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",name.c_str());
            ImGui::SameLine(0,5);
            ImGui::BeginDisabled(change.empty()&&(index<2||current[index].empty()));
            if(ui::choice(change.empty()?(zh?"清除":"Clear"):(zh?"撤销":"Undo"),false,{60,27}))change=change.empty()?"-":"";
            ImGui::EndDisabled();
            ImGui::PopID();
        };
        row(side,zh?"动作":"Motion",zh?"选择动作":"Pick VMD");
        row(4+side,zh?"表情":"Face",zh?"随动作":"From motion");
        row(side?11:3,zh?"音乐":"Music",zh?"静音":"Silent");
        row(side?10:2,zh?"镜头":"Camera",zh?"自动全景":"Auto");
        row(6+side,zh?"口型":"Lip",zh?"随表情":"From face");
        row(8+side,zh?"视线":"Gaze",zh?"随表情":"From face");
        if(m.dancers==2){
            for(int i=0;i<2;i++){
                int& owner=i?m.cameraSide:m.audioSide;
                ImGui::PushID(100+i);
                ImGui::TextUnformatted(i?(zh?"播放镜头":"Lens"):(zh?"播放音乐":"Audio"));
                ImGui::SameLine(108);
                if(ui::choice("A",owner==0,{72,25}))owner=0;
                ImGui::SameLine(0,5);
                if(ui::choice("B",owner==1,{72,25}))owner=1;
                ImGui::PopID();
            }
        }
        if(m.mixed())ui::muted(zh?"准备时另存混编，保留原曲。":"Preparation saves a separate mix.");
    }
    void mmd_picker(const wuwa_live_duo::ActorStage& stage,uint64_t texture,bool zh){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& m=mmd_;
        const int side=m.picker;
        const int slot=m.slots[side],other=m.dancers==2?m.slots[1-side]:-1;
        const float width=ImGui::GetContentRegionAvail().x;
        if(ui::choice(zh?"返回":"Back",false,{78,28})){m.picker=-1;return;}
        ImGui::SameLine(0,10);
        ImGui::Text(zh?"选择演员 %c":"Cast %c",'A'+side);
        int empty=-1;
        int count=0;
        for(int k=0;k<4;++k){
            if(stage.actors[k].model<0){if(empty<0)empty=k;}
            else if(k!=other)++count;
        }
        if(count>0){
            ui::muted(zh?"舞台上的演员":"On stage");
            int j=0;
            for(int k=0;k<4;++k){
                const auto& actor=stage.actors[k];
                if(k==other||actor.model<0)continue;
                if(j++)ImGui::SameLine(0,6);
                const auto& role=duo::roles[actor.model];
                auto label=std::to_string(k+1)+" · "+(zh?role.zh:role.en);
                if(ui::choice(label.c_str(),k==slot,{(width-6*(count-1))/count,30})){
                    m.slots[side]=k;m.picker=-1;m.error.clear();
                }
            }
        }
        // Only replace a slot that this page created and that has not been edited.
        const bool own=slot>=0&&m.created[slot]==stage.actors[slot].session&&
            stage.actors[slot].action.empty()&&!stage.actors[slot].held&&!stage.actors[slot].preview;
        const int target=own?slot:empty;
        if(target<0){
            ImGui::TextWrapped("%s",zh?"舞台已满。请选择现有演员，或在站位页腾出空位。":"Stage full. Use a current actor or free a slot in Place.");
            return;
        }
        int model=-1;
        const auto title=own?(zh?"更换角色与服装":"Change character or outfit"):(zh?"新增自由演员":"Add a cast member");
        if(!pick_stage_model(zh?0u:1u,texture,title,model,true))return;
        auto& desk=duo::desk;
        std::scoped_lock lock(desk.mutex);
        auto& live=desk.stage;
        if(desk.enabled||live.hand||live.actors[target].revision!=stage.actors[target].revision)return;
        live.assign(target,model);
        m.slots[side]=target;m.created[target]=live.actors[target].session;
        m.picker=-1;m.error.clear();
        select_cast(target,false);
    }

    void draw_mmd_cast(const wuwa_live_duo::ActorStage& stage,uint64_t texture,bool zh){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& m=mmd_;
        const float width=ImGui::GetContentRegionAvail().x;
        const bool pair=m.dancers==2;
        ImGui::TextUnformatted(zh?"出演演员":"Cast");
        if(pair){
            ImGui::SameLine(0,10);
            if(ui::choice(zh?"交换 A / B":"Swap A / B",false,{108,25}))std::swap(m.slots[0],m.slots[1]);
        }
        for(int side=0;side<m.dancers;++side){
            const int slot=m.slots[side];
            if(side)ImGui::SameLine(0,8);
            ImGui::PushID(side);
            const float card=pair?(width-8)*.5f:width;
            bool click=false;
            if(slot>=0){
                auto& a=stage.actors[slot];
                const auto& r=duo::roles[a.model];
                const std::string name=std::string(side?"B  ·  ":"A  ·  ")+(zh?r.zh:r.en);
                click=avatar_card("##mmd_cast",name.c_str(),r.id,texture,card,false);
                if(remove_avatar(slot,a.session,click,zh)){
                    m.slots[side]=-1;m.created[slot]=0;click=false;
                }
            }else{
                click=ui::choice(side?(zh?"+ 选择演员 B":"+ Cast B"):(zh?"+ 选择演员 A":"+ Cast A"),
                    false,{card,56.f+ImGui::GetFontSize()*1.45f});
            }
            if(click){
                m.picker=side;
                partner_filter_.fill(0);partner_picker_page_=0;
            }
            ImGui::PopID();
        }
        const char* labels[]={zh?"自动":"Auto",zh?"原生":"Native",zh?"自研":"Local"};
        for(int side=0;side<m.dancers;++side){
            const int slot=m.slots[side];
            if(side)ImGui::SameLine(0,8);
            ImGui::PushID(100+side);
            ImGui::BeginGroup();
            ImGui::TextDisabled(zh?"%c 衣发物理":"%c physics",'A'+side);
            ImGui::SetNextItemWidth(pair?(width-8)*.5f:width);
            if(slot>=0){
                int& choice=m.choiceFor(stage,side);
                const int model=stage.actors[slot].model;
                const int mode=wuwa_live_dance::resolvePhysics(choice,model);
                const char* label=choice?labels[mode]:
                    mode==wuwa_live_dance::Local?(zh?"自动 · 自研":"Auto / Local"):(zh?"自动 · 原生":"Auto / Native");
                if(ImGui::BeginCombo("##physics",label)){
                    for(int k=0;k<3;++k){
                        if(!ImGui::Selectable(labels[k],choice==k))continue;
                        choice=k;
                        m.savePhysics();
                    }
                    ImGui::EndCombo();
                }
            }else ImGui::TextDisabled("%s",zh?"待选人":"No actor");
            ImGui::EndGroup();
            ImGui::PopID();
        }
        if(m.saveFailed)ui::muted(zh?"物理选择仅本次有效，无法写入设置。":"Physics choice could not be saved.");
        const auto* entry=m.selected();
        if(!m.source.empty()||!entry)return;
        if(!stage.active()&&!entry->pairs.empty()){
            const bool multiple=entry->imported&&entry->pairs.size()>1;
            bool open=true;
            if(multiple){
                ImGui::SetNextItemWidth(-1);
                open=ImGui::BeginCombo("##saved_cast",zh?"一键选角  ·  选择已有组合":"Cast a saved lineup");
            }
            int selection[2]{-1,-1};
            if(open){
                for(const auto& item:entry->pairs){
                    const auto [a,b]=item.first;
                    const auto valid=[](int k){return k>=0&&k<int(std::size(duo::roles));};
                    if(!valid(a)||(pair&&!valid(b)))continue;
                    const auto name=[&](int k){return zh?duo::roles[k].zh:duo::roles[k].en;};
                    std::string label=multiple?"":(zh?"一键选角  ·  ":"Cast  ·  ");
                    label+=name(a);
                    if(pair){label+=" / ";label+=name(b);}
                    ImGui::PushID(a);ImGui::PushID(b);
                    const bool chosen=multiple?ImGui::Selectable(label.c_str()):ui::choice(label.c_str(),false,{width,30});
                    ImGui::PopID();ImGui::PopID();
                    if(chosen){selection[0]=a;selection[1]=b;}
                    if(!multiple)break;
                }
                if(multiple)ImGui::EndCombo();
            }
            if(selection[0]>=0){
                auto& desk=duo::desk;
                std::scoped_lock lock(desk.mutex);
                if(desk.enabled||desk.stage.active()||desk.stage.hand)return;
                for(int s=0;s<m.dancers;++s){
                    desk.stage.assign(s,selection[s]);
                    m.slots[s]=s;m.created[s]=desk.stage.actors[s].session;
                }
                m.error.clear();
                select_cast(0,false);
            }
        }
        for(int s=0;s<m.dancers;++s){
            const auto name=mmd_filename(entry->track[s]);
            if(name.empty())continue;
            ImGui::TextDisabled("%c   %s",'A'+s,name.c_str());
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",entry->track[s].c_str());
        }
    }
    void mmd_prepare(const wuwa_live_duo::ActorStage& stage,bool play){
        namespace mm=wuwa_live_mmd;
        auto& m=mmd_;
        mm::Request req;
        req.play=play;
        req.lens=(std::min)(m.lens,m.dancers+1);
        for(int s=0;s<m.dancers;++s){
            const int slot=m.slots[s];
            req.slot[s]=slot;
            req.model[s]=stage.actors[slot].model;
            const int mode=wuwa_live_dance::resolvePhysics(m.choiceFor(stage,s),req.model[s]);
            if(mode!=wuwa_live_dance::Local)req.nativeMask|=1<<s;
            req.session[s]=stage.actors[slot].session;
        }
        if(m.mixed()){
            req.task=mm::Task::Import;
            auto base=m.source.empty()?mm::utf8(m.album):m.source.path;
            req.selection="mix\n"+base+"\n"+std::to_string(req.model[0])+"\n"+std::to_string(req.model[1])+
                "\n"+std::to_string(m.cameraSide)+"\n"+std::to_string(m.audioSide);
            auto tracks=m.tracks();
            for(int k=0;k<10;k++)req.selection+="\n"+tracks[k];
            for(auto& change:m.changes)req.selection+="\n"+change;
        }else if(!m.source.empty()){
            req.task=mm::Task::Import;
            const auto& f=m.source;
            req.selection=f.path+"\n"+std::to_string(req.model[0])+"\n"+std::to_string(req.model[1])+"\n"+
                f.bodies[m.body[0]]+"\n"+(m.dancers==2?f.bodies[m.body[1]]:"")+"\n"+
                (m.camera>=0?f.cameras[m.camera]:"")+"\n"+(m.audio>=0?f.sounds[m.audio]:"");
            auto append=[&](const auto& files,const int* indices){
                for(int s=0;s<2;++s){
                    req.selection+='\n';
                    if(s<m.dancers&&indices[s]>=0)req.selection+=files[indices[s]];
                }
            };
            append(f.faces,m.face);
            append(f.lips,m.lip);
            append(f.gazes,m.gaze);
        }else{
            req.task=mm::Task::Album;
            const auto& e=*m.selected();
            req.folder=e.folder;
            if(e.imported&&(e.upgradeFace||!e.pairs.contains({req.model[0],req.model[1]})))req.recast=true;
        }
        m.submit(std::move(req));
    }

    static std::string mmd_time(float value){
        char label[32];
        const int frame=int(std::lround(value*60.f));
        std::snprintf(label,sizeof(label),"%02d:%02d.%02d",frame/3600,(frame/60)%60,(frame%60)*100/60);
        return label;
    }
    void mmd_options(bool zh,const wuwa_live_dance::Clip* clip,int dancers){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& player=wuwa_live_dance::player;
        auto& view=duo::interaction_view;
        const float width=ImGui::GetContentRegionAvail().x;
        auto speed=player.tempo.load();
        ImGui::AlignTextToFramePadding();
        ImGui::Text(zh?"速度  %.2fx":"Speed  %.2fx",speed);
        ImGui::SameLine(117);
        bool changed=ui::slider("##mmd_speed",&speed,.35f,1.6f,width-181);
        ImGui::SameLine(0,6);
        if(ui::choice("1.0x",false,{58,26})){speed=1;changed=true;}
        if(changed){
            player.tempo=speed;
            auto& desk=duo::desk;
            std::scoped_lock lock(desk.mutex);
            auto& live=desk.stage;
            if(live.hand&&live.kind==duo::Duet)live.publish(live.lead);
        }
        const auto* entry=mmd_.selected();
        const bool importing=!mmd_.source.empty();
        const bool autoFrame=importing?mmd_.camera<0:entry&&entry->imported&&entry->cameraTrack.empty();
        const char* track=autoFrame?(zh?"自动全景":"Auto"):(zh?"配套镜头":"Track");
        const char* lens[]{zh?"自由镜头":"Free",track,
            dancers==1?(zh?"第一人称":"First person"):(zh?"第一人称 A":"POV A"),zh?"第一人称 B":"POV B"};
        const int count=dancers+2;
        const int side=view.choice.load();
        int current=clip?(player.camera.load()?1:side?side+1:0):(std::min)(mmd_.lens,count-1);
        for(int i=0;i<count;++i){
            if(i)ImGui::SameLine(0,6);
            if(ui::choice(lens[i],current==i,{(width-6*(count-1))/count,28})){
                current=mmd_.lens=i;
                if(clip){
                    auto& desk=duo::desk;
                    std::scoped_lock lock(desk.mutex);
                    if(player.active.load().get()==clip)duo::set_mmd_lens(i);
                }
            }
        }
        if(current==0){
            if(ui::choice(zh?"隐藏玩家本体":"Hide player",player.hideSpectator.load(),{width,27}))
                player.hideSpectator=!player.hideSpectator.load();
        }else if(current==1&&!autoFrame){
            auto& adapt=wuwa_live_dance::wideFraming;
            if(ui::choice(zh?"远景跟随演员":"Follow in wide shots",adapt.load(),{width,27}))adapt=!adapt.load();
        }
        if(current>1&&view.v4.load()){
            float fov=player.povFov.load();
            ImGui::AlignTextToFramePadding();
            ImGui::Text(zh?"视野  %.0f°":"FOV  %.0f°",fov);
            ImGui::SameLine(102);
            if(ui::slider("##mmd_fov",&fov,60.f,105.f,width-(clip?238:166)))player.povFov=std::round(fov);
            ImGui::SameLine(0,6);
            if(ui::choice("86°",false,{58,26}))player.povFov=86.f;
            if(clip){
                ImGui::SameLine(0,6);
                if(ui::choice(zh?"回正":"Center",false,{66,26}))player.recenter=true;
            }
        }
        if(current>0&&!view.available.load())
            ui::muted(zh?"未连接 WuWaCamera，暂用自由镜头。":"WuWaCamera unavailable. Using the free camera.");
        else if(current>0&&clip&&player.tick.load()&&!view.applied.load())
            ui::muted(zh?"等待镜头接入，请检查第一人称开关和舞台距离。":"Check first person in WuWaCamera and stage distance.");
        const float third=(width-12)/3;
        const bool audio=clip?clip->has_music:(importing?mmd_.audio>=0:!entry||!entry->imported||!entry->audioTrack.empty());
        ImGui::BeginDisabled(!audio);
        if(ui::choice(audio?(zh?"音乐":"Music"):(zh?"无音轨":"Silent"),audio&&player.music.load(),{third,28}))
            player.music=!player.music.load();
        ImGui::EndDisabled();
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"循环":"Repeat",player.loop.load(),{third,28}))player.loop=!player.loop.load();
        ImGui::SameLine(0,6);
        ImGui::BeginDisabled(clip&&clip->nativeCount()==clip->sides());
        if(ui::choice(zh?"自研衣发":"Local cloth",player.liveFabric.load(),{third,28}))player.liveFabric=!player.liveFabric.load();
        ImGui::EndDisabled();
        if(audio&&player.music.load()){
            float volume=player.volume.load();
            ImGui::AlignTextToFramePadding();
            ImGui::Text(zh?"音量  %.0f%%":"Volume  %.0f%%",volume*100);
            ImGui::SameLine(117);
            if(ui::slider("##mmd_volume",&volume,0,1,width-117))player.volume=volume;
        }
        if(!clip)return;
        if(clip->has_faces_v2()){
            const bool supplement=clip->authored_gaze!=(1<<clip->sides())-1;
            if(supplement){
                bool enabled=player.assistGaze.load();
                const char* label=enabled?(zh?"视线 · 缺失时跟随转头":"Gaze · Follow turns if missing"):
                                           (zh?"视线 · 仅使用原作":"Gaze · Authored only");
                if(ui::choice(label,enabled,{width,28}))player.assistGaze=!enabled;
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"只补没有视线轨的演员。点击切换。":"Only fills missing gaze. Click to toggle.");
            }else ui::muted(zh?"视线 · 原作":"Gaze · Authored");
        }
        if(player.sound_error.load())ui::muted(zh?"音乐输出不可用":"Audio output failed");
        if(clip)for(int s=0;s<dancers;s++){
            auto& trim=wuwa_live_dance::heightTrim[s];
            float value=trim.load();
            ImGui::PushID(300+s);
            ImGui::Text(zh?"%c 贴地  %+.1f cm":"%c Floor %+.1f cm",'A'+s,clip->floorShift[s]+value);
            ImGui::SameLine(180);
            if(ui::slider("##floor",&value,-15.f,15.f,width-257))trim=value;
            ImGui::SameLine(0,5);
            if(ui::choice(zh?"自动":"Auto",false,{68,26}))trim=0.f;
            ImGui::PopID();
        }
        auto& advanced=mmd_.advanced;
        if(ui::choice(advanced?(zh?"收起精调":"Less"):(zh?"逐帧、区间循环与音画同步":"Frame step, A/B loop and audio sync"),advanced,{width,28}))advanced=!advanced;
        if(!advanced)return;
        const float t=player.time.load();
        const float duration=clip->duration();
        const float half=(width-6)/2;
        ImGui::BeginDisabled(!player.paused.load());
        if(ui::choice(zh?"上一帧":"Prev frame",false,{half,27}))player.seek=std::max(0.f,t-1.f/60);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"下一帧":"Next frame",false,{half,27}))player.seek=std::min(duration,t+1.f/60);
        ImGui::EndDisabled();
        if(!player.paused.load())ui::muted(zh?"暂停后可逐帧查看":"Pause to step one frame at a time.");
        const float from=player.loop_from.load(),to=player.loop_to.load();
        ImGui::Text(zh?"循环区间   %s   至   %s":"Loop   %s   to   %s",mmd_time(from).c_str(),mmd_time(to<0?duration:to).c_str());
        ImGui::BeginDisabled(t>=(to<0?duration:to)-.016f);
        if(ui::choice(zh?"设为起点":"Set in",false,{third,26})){player.loop_from=t;player.loop=true;}
        ImGui::EndDisabled();ImGui::SameLine(0,6);
        ImGui::BeginDisabled(t<=from+.016f);
        if(ui::choice(zh?"设为终点":"Set out",false,{third,26})){player.loop_to=t;player.loop=true;}
        ImGui::EndDisabled();ImGui::SameLine(0,6);
        if(ui::choice(zh?"恢复全曲":"Full track",false,{third,26})){player.loop_from=0;player.loop_to=-1;}
        if(audio){
            float delay=player.audio_delay.load();
            ImGui::AlignTextToFramePadding();
            ImGui::Text(zh?"音乐延迟  %+.2fs":"Delay  %+.2fs",delay);
            ImGui::SameLine(144);
            if(ui::slider("##mmd_delay",&delay,-2,2,width-208))player.audio_delay=delay;
            ImGui::SameLine(0,6);
            if(ui::choice(zh?"归零":"Reset",false,{58,26}))player.audio_delay=0;
        }
    }
    void mmd_transport(const wuwa_live_duo::ActorStage& stage,const wuwa_live_dance::Clip& clip,bool zh){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        auto& player=wuwa_live_dance::player;
        const float width=ImGui::GetContentRegionAvail().x;
        ImGui::TextWrapped("%s",mmd_.playing.c_str());
        for(int s=0;s<clip.sides();++s){
            const auto& r=duo::roles[s?clip.reply:clip.lead];
            const char* value=player.appliedPhysics[s].load();
            const std::string_view actual=value?value:"";
            const char* status=actual=="native"?(zh?"原生":"Native"):
                actual=="cache31"?(zh?"自研缓存":"Local cache"):
                actual=="live31"?(zh?"自研实时":"Local live"):
                actual=="off"?(zh?"关闭":"Off"):actual=="embedded"?(zh?"动作内置":"Baked"):
                actual=="unsupported"?(zh?"不支持":"Unsupported"):(zh?"准备中":"Starting");
            const bool face=(clip.face_sides&(1<<s))!=0;
            ImGui::TextDisabled("%c  ·  %s  ·  %s  ·  %s",'A'+s,zh?r.zh:r.en,status,
                face?(zh?"有表情":"Face"):(zh?"无表情":"No face"));
        }
        const bool previewing=mmd_.preview.lock().get()==&clip;
        if(previewing&&wuwa_live_mmd::service.busy()){
            const int value=wuwa_live_mmd::service.progress();
            if(value>=0)ImGui::TextDisabled(zh?"动作预览  ·  衣发预计算 %d%%":"Preview  ·  Preparing cloth and hair  %d%%",value);
            else ui::muted(zh?"动作预览  ·  衣发预计算中":"Preview  ·  Preparing cloth and hair");
        }else if(previewing&&mmd_.last&&mmd_.last->cloth==wuwa_live_mmd::Cloth::Ready){
            ui::muted(zh?"预计算完成，重新播放时使用缓存。":"Cache ready for the next playback.");
        }
        const auto t=player.time.load(),duration=clip.duration();
        ImGui::Text("%s  /  %s",mmd_time(t).c_str(),mmd_time(duration).c_str());
        float progress=t;
        if(ui::slider("##mmd_progress",&progress,0,duration,width))player.seek=progress;
        const float cell=(width-18)/4;
        auto control=[&](int hand){
            auto& desk=duo::desk;
            std::scoped_lock lock(desk.mutex);
            auto& live=desk.stage;
            if(live.hand!=stage.hand||live.kind!=duo::Duet||player.active.load().get()!=&clip)return;
            live.hand=hand;live.queued=-1;
            player.paused=hand!=1;
            live.publish(live.lead);
        };
        ImGui::BeginDisabled(stage.hand==3);
        if(ui::choice("-5 s",false,{cell,32}))player.seek=std::max(0.f,t-5.f);
        ImGui::SameLine(0,6);
        if(ui::choice(stage.hand==2?(zh?"继续":"Resume"):(zh?"暂停":"Pause"),true,{cell,32}))control(stage.hand==2?1:2);
        ImGui::SameLine(0,6);
        if(ui::choice("+5 s",false,{cell,32}))player.seek=std::min(t+5.f,duration);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"停止":"Stop",false,{cell,32}))control(3);
        ImGui::EndDisabled();
    }

    void draw_mmd(const wuwa_live_state::RuntimeStatus& status,uint32_t lang,uint64_t texture){
        namespace ui=wuwa_live_ui;
        namespace duo=wuwa_live_duo;
        namespace mm=wuwa_live_mmd;
        const bool zh=lang==0;
        auto& m=mmd_;
        m.sync();
        duo::ActorStage stage;
        {
            auto& desk=duo::desk;
            std::scoped_lock lock(desk.mutex);
            stage=desk.stage;
        }
        if(stage.hand){
            if(stage.kind!=duo::Duet){
                ui::muted(zh?"请先结束当前互动。":"End the interaction first.");
                if(ui::choice(zh?"返回互动":"Open Pair",false,{150,30}))studio_page(5);
                return;
            }
            auto clip=wuwa_live_dance::player.active.load();
            if(!clip)return;
            if(!wuwa_live_dance::player.tick.load()&&stage.hand!=3){
                if(ui::section("##mmd_staging")){
                    ImGui::Text("%s    %u s",zh?"等待演员和物理就绪":"Waiting for actors and physics",mm::service.elapsed());
                    ImGui::ProgressBar(-float(ImGui::GetTime()+1.0),{-1,8},"");
                    if(ui::choice(zh?"取消播放":"Cancel playback",false,{160,30})){
                        std::scoped_lock lock(duo::desk.mutex);
                        auto& live=duo::desk.stage;
                        if(live.hand&&live.kind==duo::Duet&&wuwa_live_dance::player.active.load()==clip){
                            live.hand=3;live.queued=-1;live.publish(live.lead);
                        }
                    }
                }
                ui::end_section();
                return;
            }
            if(ui::section("##mmd_transport"))mmd_transport(stage,*clip,zh);
            ui::end_section();
            if(ui::section("##mmd_controls"))mmd_options(zh,clip.get(),clip->sides());
            ui::end_section();
            return;
        }
        const float width=ImGui::GetContentRegionAvail().x;
        const bool ready=status.in_world&&status.host_ready&&!status.faulted&&wuwa_live_settings::store.get().enabled;
        if(mm::service.busy()){
            if(ui::section("##mmd_job")){
                const auto phase=mm::service.phase();
                if(phase!=mm::Phase::Dialog&&phase!=mm::Phase::Library&&phase!=mm::Phase::Inspect){
                    if(!m.source.empty())ImGui::TextWrapped("%s",m.source.title.c_str());
                    else if(auto* album=m.selected())ImGui::TextWrapped("%s",album->name.c_str());
                }
                const int progress=phase==mm::Phase::Fabric?mm::service.progress():-1;
                ImGui::Text("%s    %u s",mmd_phase(phase,zh),mm::service.elapsed());
                if(progress>=0){ImGui::SameLine();ImGui::Text("%d%%",progress);}
                if(m.autoPlay){
                    ui::muted(zh?"完成后自动播放，可收起 F11。":"Playback will start when ready. You can close F11.");
                    if(ui::choice(zh?"取消自动播放":"Prepare only",false,{180,30})){
                        mm::service.cancel_start();m.autoPlay=false;
                    }
                    if(phase==mm::Phase::Fabric&&ready&&mm::service.can_preview(stage)){
                        ImGui::SameLine(0,6);
                        if(ui::choice(zh?"先看动作":"Preview",true,{ImGui::GetContentRegionAvail().x,30})&&mm::service.start_preview()){
                            m.autoPlay=false;
                            m.preview=wuwa_live_dance::player.active.load();
                            if(!m.source.empty())m.playing=m.source.title;
                            else if(auto* album=m.selected())m.playing=album->name;
                        }
                        ui::muted(zh?"预览时继续计算，缓存下次播放生效。":"Preview while preparing. Cache applies on replay.");
                    }
                }else if(mm::service.phase()!=mm::Phase::Dialog)
                    ui::muted(zh?"后台处理中，可收起 F11。":"Preparing in the background.");
                if(phase!=mm::Phase::Dialog)
                    ImGui::ProgressBar(progress>=0?progress*.01f:-float(ImGui::GetTime()+1.0),{-1,8},"");
            }
            ui::end_section();
            return;
        }
        if(m.slots[1]==m.slots[0])m.slots[1]=-1;
        for(int s=0;s<2;++s){
            if(m.slots[s]>=0&&stage.actors[m.slots[s]].model<0)m.slots[s]=-1;
            if(m.slots[s]<0){
                for(int k=0;k<4;++k)if(k!=m.slots[1-s]&&stage.actors[k].model>=0){
                    m.slots[s]=k;break;
                }
            }
        }
        if(m.picker>=0&&ready){mmd_picker(stage,texture,zh);return;}
        if(ui::section("##mmd_library"))draw_mmd_library(zh);
        ui::end_section();
        if(!m.error.empty())ImGui::TextWrapped("%s",mmd_error(m.error,zh));
        if(mm::service.busy())return;
        const auto* entry=m.selected();
        const bool importing=!m.source.empty();
        if(!importing&&!entry)return;
        const bool pair=m.dancers==2;
        const int i=m.slots[0],j=m.slots[1];
        const int a=i<0?-1:stage.actors[i].model;
        const int b=!pair||j<0?-1:stage.actors[j].model;
        const bool assigned=a>=0&&(!pair||b>=0);
        const bool visible=assigned&&stage.actors[i].visible&&(!pair||stage.actors[j].visible);
        const bool matching=!importing&&entry&&entry->pairs.contains({a,b});
        const bool legacy=!importing&&entry&&!entry->imported;
        if(!legacy||!entry->media[0].empty())edit_mmd_tracks(zh);
        if(mm::service.busy())return;
        const bool invalidTracks=importing&&pair&&m.changes[1].empty()&&
            (m.body[1]<0||(m.changes[0].empty()&&m.body[0]==m.body[1]));
        const bool supported=matching||(mm::supported_model(a)&&mm::supported_model(b));
        const bool canPrepare=assigned&&supported&&!invalidTracks&&(!legacy||matching||m.mixed());
        ImGui::BeginDisabled(!ready);
        if(ui::section("##mmd_cast"))draw_mmd_cast(stage,texture,zh);
        ui::end_section();
        ImGui::EndDisabled();
        if(!ready)ui::muted(zh?"进入大世界并启用 WuWaLive 后可选人。":"Enter the world and enable WuWaLive to cast actors.");
        else if(invalidTracks)ui::muted(mmd_error("tracks",zh));
        else if(!assigned)ui::muted(zh?"点击演员卡片选人，可重复使用同一角色。":"Select each actor. You can cast the same character twice.");
        else if(!supported)ui::muted(mmd_error("model",zh));
        else if(!visible)ui::muted(zh?"演员正在就位…":"Waiting for actors…");
        else if(legacy&&!matching&&!m.mixed())ui::muted(mmd_error("missing",zh));
        else if(matching&&m.last&&m.last->prepared&&m.last->folder==m.album&&m.last->model[0]==a&&m.last->model[1]==b)
            ImGui::TextDisabled(zh?"已准备  ·  %s":"Ready  ·  %s",mmd_cloth(m.last->cloth,zh));
        else if(!matching)ui::muted(zh?"首次选角会在后台适配动作并预计算衣发。":"First use prepares motion and cloth in the background.");
        if(!stage.pair_error.empty()&&stage.kind==duo::Duet)
            ImGui::TextWrapped("%s",zh?"上次播放中断，请检查演员状态和站位。":"Playback stopped. Check actor status and placement.");
        ImGui::BeginDisabled(!ready||!canPrepare);
        ImGui::BeginDisabled(!visible);
        if(ui::choice(matching&&!m.mixed()?(zh?"播放":"Play"):(zh?"准备并播放":"Prepare and play"),true,{width-126,36}))mmd_prepare(stage,true);
        ImGui::EndDisabled();
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"仅预计算":"Prepare only",false,{120,36}))mmd_prepare(stage,false);
        ImGui::EndDisabled();
        if(ui::section("##mmd_options"))mmd_options(zh,nullptr,m.dancers);
        ui::end_section();
    }
