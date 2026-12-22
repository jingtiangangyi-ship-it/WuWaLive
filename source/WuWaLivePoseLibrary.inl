    using SaveActor=wuwa_live_duo::ActorStage::Actor;
    using SaveFiles=wuwa_live_pose::PoseFiles;
    bool saves_open_=false,auto_save_=false,save_pending_=false;
    std::wstring selected_save_;
    enum class SaveAction { none,overwrite,rename,remove };
    SaveAction save_action_=SaveAction::none;

    static std::wstring draft_name(int model,int slot){
        return L"D - "+std::to_wstring(wuwa_live_duo::roles[model].id)+L"-"+std::to_wstring(model)+L"-"+std::to_wstring(slot+1);
    }
    int library_source_=0;
    std::vector<std::wstring> pose_names_,packs_;
    std::vector<std::string> pack_moves_;
    std::array<char,193> rename_title_{},pose_search_{};
    std::string pose_description_;
    std::wstring pack_name_;
    SaveFiles& current_files(){return wuwa_live_duo::desk.captures;}
    struct Document {
        int session=-1;
        std::filesystem::path file;
    };
    std::array<Document,4> documents_;
    enum class FileTask { none,save_as,import_pose,export_pose };
    FileTask file_task_=FileTask::none;
    std::filesystem::path browse_folder_;
    std::vector<std::wstring> subfolders_,external_poses_;
    std::array<char,769> folder_text_{};
    std::array<char,193> file_title_{};
    bool replace_export_=false;

    static std::wstring default_pose(const SaveActor& actor){
        return L"P - "+SaveFiles::wide(wuwa_live_duo::roles[actor.model].zh)+L" - "+SaveFiles::timestamp();
    }
    void show_personal(){
        file_task_=FileTask::none;
        saves_open_=true;
        library_source_=0;
        refresh_saves();
    }
    void save_personal(const SaveActor& actor,int slot,bool zh,const std::wstring& name,bool replace){
        if(!SaveFiles::name_ok(name)){
            capture_result_=zh?"名称无效，请缩短或去掉特殊字符":"Invalid or overly long name";return;
        }
        if(!replace&&GetFileAttributesW((current_files().folder()/(name+L".cast")).c_str())!=INVALID_FILE_ATTRIBUTES){
            capture_result_=zh?"已有同名姿势，请换个名称":"Pose already exists. Choose another name";return;
        }
        if(!write_pose(actor,slot,name,replace)){
            capture_result_=!actor.visible||actor.length<=0?(zh?"演员尚未就绪，请稍后保存":"Wait for the actor to load"):
                (zh?"保存未完成，请检查重名和目录权限":"Save failed. Check name and permissions");
            return;
        }
        show_personal();
        selected_save_=name;
        auto item=std::find(pose_names_.begin(),pose_names_.end(),name);
        if(item!=pose_names_.end())std::rotate(pose_names_.begin(),item,item+1);
        documents_[slot]={actor.session,current_files().folder()/(name+L".cast")};
        capture_result_=(zh?"已保存到我的姿势 · ":"Saved to Mine · ")+SaveFiles::utf8(name);
    }
    void quick_pose(const SaveActor& actor,int slot,bool zh){
        const auto& doc=documents_[slot];
        const bool bound=doc.session==actor.session&&!doc.file.empty();
        save_personal(actor,slot,zh,bound?doc.file.stem().wstring():default_pose(actor),bound);
    }
    void browse_pose_folder(const std::filesystem::path& folder,bool zh){
        auto files=current_files();
        if(!files.browse(folder)){
            capture_result_=zh?"无法打开此目录":"Folder unavailable";return;
        }
        browse_folder_=files.folder();
        const auto text=SaveFiles::utf8(browse_folder_.wstring());
        if(text.size()<folder_text_.size())strcpy_s(folder_text_.data(),folder_text_.size(),text.c_str());
        subfolders_.clear();external_poses_.clear();replace_export_=false;
        std::error_code error;
        for(std::filesystem::directory_iterator it(browse_folder_,error),end;!error&&it!=end;it.increment(error)){
            const auto& path=it->path();
            if(SaveFiles::directory_ok(path))subfolders_.push_back(path.filename().wstring());
        }
        std::sort(subfolders_.begin(),subfolders_.end());
        external_poses_=files.list();
        capture_result_=error?(zh?"无法列出目录":"Cannot list folder"):"";
    }
    void begin_file(FileTask task,bool zh){
        file_task_=task;replace_export_=false;file_title_.fill(0);
        save_action_=SaveAction::none;capture_result_.clear();
        if(task!=FileTask::save_as)browse_pose_folder(browse_folder_.empty()?current_files().folder():browse_folder_,zh);
    }
    void file_tools(const SaveActor& actor,int slot,bool zh,bool compact){
        namespace ui=wuwa_live_ui;
        const bool shortcut=ImGui::GetIO().KeyCtrl&&!ImGui::GetIO().WantTextInput;
        bool save=shortcut&&ImGui::IsKeyPressed(ImGuiKey_S,false);
        if(shortcut&&ImGui::IsKeyPressed(ImGuiKey_O,false))show_personal();
        if(!compact){
            ImGui::SameLine(0,4);
            save|=ui::choice(zh?"保存":"Save",false,{52,30});
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",zh?"保存到素材库 · Ctrl+S，另存为 · Ctrl+Shift+S":"Save to library · Ctrl+S, Save as · Ctrl+Shift+S");
        }
        if(save){
            if(ImGui::GetIO().KeyShift){show_personal();begin_file(FileTask::save_as,zh);}
            else quick_pose(actor,slot,zh);
        }
    }
    void file_panel(const SaveActor& actor,int slot,float width,bool zh){
        namespace ui=wuwa_live_ui;
        const bool importing=file_task_==FileTask::import_pose;
        const bool exporting=file_task_==FileTask::export_pose;
        const char* title=importing?(zh?"导入姿势":"Import pose"):exporting?(zh?"导出当前姿势":"Export pose"):(zh?"另存到我的姿势":"Save as");
        ImGui::TextUnformatted(title);
        if(importing||exporting){
            ImGui::SetNextItemWidth(width-128);
            if(ImGui::InputText("##folder",folder_text_.data(),folder_text_.size(),ImGuiInputTextFlags_EnterReturnsTrue))
                browse_pose_folder(SaveFiles::wide(folder_text_.data()),zh);
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"前往":"Go",false,{54,28}))browse_pose_folder(SaveFiles::wide(folder_text_.data()),zh);
            ImGui::SameLine(0,4);
            if(ui::choice(zh?"上级":"Up",false,{64,28}))browse_pose_folder(browse_folder_.parent_path(),zh);
            std::filesystem::path next;
            ImGui::BeginChild("##browse",{width,205});
            for(const auto& sub:subfolders_){
                if(ImGui::Selectable(("[+] "+SaveFiles::utf8(sub)).c_str()))next=browse_folder_/sub;
            }
            for(const auto& stem:external_poses_){
                if(stem.starts_with(L"S - ")||stem.starts_with(L"D - "))continue;
                auto label=SaveFiles::utf8(stem);
                if(ImGui::Selectable((label+".cast").c_str())){
                    strcpy_s(file_title_.data(),file_title_.size(),label.c_str());
                    replace_export_=false;
                }
            }
            ImGui::EndChild();
            if(!next.empty()){browse_pose_folder(next,zh);if(importing)file_title_.fill(0);}
        }
        ImGui::SetNextItemWidth(width);
        if(ui::input_with_hint("##pose_title",zh?"姿势名称":"Pose name",file_title_.data(),file_title_.size()))replace_export_=false;
        if(exporting&&ui::choice(zh?"用上方名称新建文件夹":"New folder with this name",false,{width,28})){
            auto files=current_files();
            if(files.browse(browse_folder_)&&SaveFiles::wide(folder_text_.data())==browse_folder_.wstring()&&files.new_folder(SaveFiles::wide(file_title_.data()))){
                browse_pose_folder(files.folder(),zh);
                file_title_.fill(0);
            }else capture_result_=zh?"无法新建文件夹":"Cannot create folder";
        }
        if(replace_export_)ImGui::TextWrapped("%s",zh?"已有同名文件，再次确认将覆盖":"Confirm again to replace existing file");
        if(ui::choice(zh?"确认":"Confirm",true,{(width-6)/2,30})){
            auto name=SaveFiles::wide(file_title_.data());
            if(name.size()>=5&&!_wcsicmp(name.c_str()+name.size()-5,L".cast"))name.resize(name.size()-5);
            if(!SaveFiles::name_ok(name)||name.starts_with(L"S - ")||name.starts_with(L"D - ")){
                capture_result_=zh?"请输入有效的单人姿势名称":"Invalid pose name";
            }else if(!importing&&!exporting){
                save_personal(actor,slot,zh,name.starts_with(L"P - ")?name:L"P - "+name,false);
            }else{
                auto files=current_files();
                if(!files.browse(browse_folder_)||SaveFiles::wide(folder_text_.data())!=browse_folder_.wstring()){
                    capture_result_=zh?"请先前往有效目录":"Open the folder first";
                }else if(importing){
                    std::string data;
                    if(!files.load_text(name,data)||!data.starts_with("Pose")||!wuwa_live_duo::ActorStage{}.restore(data,0)){
                        capture_result_=zh?"读取失败，请选择单人姿势":"Select a valid pose";
                    }else{
                        auto copy=name;
                        auto local=current_files().list();
                        if(std::find(local.begin(),local.end(),copy)!=local.end())copy=L"P - "+SaveFiles::timestamp();
                        if(!current_files().save_text(copy,data))capture_result_=zh?"导入失败，请检查权限或重名":"Import failed";
                        else{show_personal();selected_save_=copy;capture_result_=zh?"已导入，请点击读取":"Imported. Select Load to apply";}
                    }
                }else if(!_wcsicmp(browse_folder_.parent_path().parent_path().c_str(),current_files().folder().parent_path().parent_path().c_str())&&
                         _wcsicmp(browse_folder_.parent_path().filename().c_str(),L"My")){
                    capture_result_=zh?"分享目录只读":"Shared folders are read-only";
                }else if(!replace_export_&&GetFileAttributesW((browse_folder_/(name+L".cast")).c_str())!=INVALID_FILE_ATTRIBUTES){
                    replace_export_=true;
                }else if(write_pose(actor,slot,name,replace_export_,&files)){
                    show_personal();capture_result_=(zh?"已导出 · ":"Exported · ")+SaveFiles::utf8((browse_folder_/(name+L".cast")).wstring());
                }else capture_result_=zh?"导出失败，请检查名称和权限":"Export failed";
            }
        }
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"取消":"Cancel",false,{(width-6)/2,30})){file_task_=FileTask::none;capture_result_.clear();}
        if(!capture_result_.empty())ImGui::TextWrapped("%s",capture_result_.c_str());
    }
    void refresh_saves(){
        selected_save_.clear();pose_description_.clear();capture_result_.clear();
        save_action_=SaveAction::none;pose_search_.fill(0);
        if(library_source_==2){
            packs_=wuwa_live_settings::store.shared_actions();
            pack_name_=packs_.empty()?L"":packs_.front();
            pack_moves_=packs_.empty()?std::vector<std::string>{}:wuwa_live_settings::store.shared_actions(pack_name_);
        }else{
            pose_names_=current_files().list();
            std::reverse(pose_names_.begin(),pose_names_.end());
        }
    }
    void shared_moves(const SaveActor& actor,int slot,float width,bool zh){
        namespace ui=wuwa_live_ui;
        if(packs_.empty()){ui::muted(zh?"暂无玩家分享的动作包":"No shared motion packs");return;}
        ImGui::SetNextItemWidth(width);
        if(ImGui::BeginCombo("##packs",SaveFiles::utf8(pack_name_).c_str())){
            for(auto& name:packs_)if(ImGui::Selectable(SaveFiles::utf8(name).c_str(),name==pack_name_)){
                pack_name_=name;pack_moves_=wuwa_live_settings::store.shared_actions(name);
            }
            ImGui::EndCombo();
        }
        ui::muted(zh?"点击载入动作首帧 · 替换当前姿势":"Load first frame and replace pose");
        ImGui::BeginChild("##motions",{width,300});
        int i=0;
        for(auto& id:pack_moves_){
            const auto* e=wuwa_live_catalog::catalog.find_by_id(id);
            using Kind=wuwa_live_catalog::EntryKind;
            if(!e||(e->kind!=Kind::daily&&e->kind!=Kind::story))continue;
            auto* role=wuwa_live_duo::find_role_by_id(e->role_id);
            auto name=role?std::string(zh?role->zh:role->en)+" · "+e->label(zh?0:1):e->label(zh?0:1);
            if(name.find(pose_search_.data())==std::string::npos)continue;
            ImGui::PushID(++i);
            if(ImGui::Selectable(name.c_str())){
                if(wuwa_live_duo::studio_command(wuwa_live_duo::roles[actor.model],e).empty()){
                    capture_result_=zh?"动作不兼容":"Incompatible motion";
                }else{
                    auto& desk=wuwa_live_duo::desk;
                    auto& snap=wuwa_live_preview::snapshot;
                    std::scoped_lock lock(desk.mutex,snap.mutex);
                    auto& a=desk.stage.actors[slot];
                    if(!desk.enabled&&a.session==actor.session&&a.preview){
                        desk.stage.assign(slot,actor.model);
                        a.action=id;
                        desk.stage.seek_pose(slot,0,0);
                        resume_pose(slot,a);
                    }
                }
            }
            ImGui::PopID();
        }
        if(!i)ui::muted(zh?"无匹配动作":"No matching motion");
        ImGui::EndChild();
        if(!capture_result_.empty())ImGui::TextWrapped("%s",capture_result_.c_str());
    }
    void save_button(bool zh){
        if(wuwa_live_ui::choice(zh?"素材库":"Library",saves_open_,ImVec2(75,30))){
            saves_open_=!saves_open_;
            save_action_=SaveAction::none;
            capture_result_.clear();
            file_task_=FileTask::none;
            if(saves_open_){refresh_saves();}
        }
    }
    bool write_pose(const SaveActor& actor,int slot,const std::wstring& name,bool replace,SaveFiles* target=nullptr){
        auto& desk=wuwa_live_duo::desk;
        std::string data;
        {
            std::scoped_lock lock(desk.mutex);
            const auto& current=desk.stage.actors[slot];
            if(desk.enabled||current.session!=actor.session||!current.preview)return false;
            data=desk.stage.capture(slot);
        }
        auto& files=target?*target:desk.captures;
        std::string check;
        return files.save_text(name,data,replace)&&files.load_text(name,check)&&check==data;
    }
    void flush_draft(const SaveActor& actor,int slot,bool zh){
        if(!save_pending_||ImGui::IsMouseDown(0)||ImGui::IsMouseDown(1))return;
        save_pending_=false;
        const auto name=draft_name(actor.model,slot);
        if(write_pose(actor,slot,name,true)){
            if(saves_open_&&library_source_==0&&std::find(pose_names_.begin(),pose_names_.end(),name)==pose_names_.end())pose_names_.push_back(name);
            capture_result_=zh?"草稿已自动保存":"Draft saved";
        }else capture_result_=zh?"自动保存失败":"Autosave failed";
    }
    bool read_pose(const SaveActor& actor,int slot,SaveFiles& files,const std::wstring& name){
        auto& desk=wuwa_live_duo::desk;
        std::string data;
        if(!files.load_text(name,data)||!data.starts_with("Pose")||!wuwa_live_duo::ActorStage{}.restore(data,0))return false;
        auto& snap=wuwa_live_preview::snapshot;
        std::scoped_lock lock(desk.mutex,snap.mutex);
        auto& current=desk.stage.actors[slot];
        if(desk.enabled||current.session!=actor.session||!current.preview||!desk.stage.restore(data,slot))return false;
        resume_pose(slot,current);
        return true;
    }
    void resume_pose(int slot,SaveActor& current){
        auto& desk=wuwa_live_duo::desk;
        auto& snap=wuwa_live_preview::snapshot;
        saves_open_=false;documents_[slot]={};
        current.preview=true;
        desk.stage.publish(slot);
        snap.slot=slot;snap.session=current.session;snap.revision=current.revision;snap.count=0;
        viewport_.session=current.session;
        viewport_.audition=false;viewport_.dirty=true;
        wuwa_live_preview::applied.store(0);
        preview_serial_=0;
    }
    void draw_saves(const SaveActor& actor,int slot,bool zh){
        namespace ui=wuwa_live_ui;
        const float width=ImGui::GetContentRegionAvail().x;
        const auto draft=draft_name(actor.model,slot);
        auto heading=[&](const char* title){
            ImGui::Spacing();
            const auto pos=ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled(pos,{pos.x+3,pos.y+ImGui::GetFontSize()},ui::accent_col());
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+10);
            ImGui::TextUnformatted(title);
        };
        auto refresh=[&](const std::wstring& name,const char* message){
            refresh_saves();selected_save_=name;capture_result_=message;
        };
        auto& files=current_files();
        if(file_task_!=FileTask::none){file_panel(actor,slot,width,zh);return;}
        const float part=(width-18)/4;
        auto& doc=documents_[slot];
        const bool bound=doc.session==actor.session&&!doc.file.empty();
        if(ui::choice(zh?"快速保存":"Save",true,{part,29}))quick_pose(actor,slot,zh);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"另存为":"Save as",false,{part,29}))begin_file(FileTask::save_as,zh);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"导入":"Import",false,{part,29}))begin_file(FileTask::import_pose,zh);
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"导出":"Export",false,{part,29}))begin_file(FileTask::export_pose,zh);
        ImGui::Checkbox(zh?"自动保存草稿":"Autosave draft",&auto_save_);
        ImGui::SameLine(0,8);
        ui::muted(bound?SaveFiles::utf8(doc.file.filename().wstring()).c_str():(zh?"未命名":"Untitled"));
        if(!auto_save_)save_pending_=false;
        heading(zh?"素材库":"Library");
        ImGui::SetNextItemWidth(width-68);
        if(ui::input_with_hint("##query_pose",zh?"搜索素材或作者":"Search library",pose_search_.data(),pose_search_.size())){
            selected_save_.clear();save_action_=SaveAction::none;capture_result_.clear();
        }
        ImGui::SameLine(0,6);
        if(ui::choice(zh?"刷新":"Refresh",false,{62,28}))refresh_saves();
        const char* tabs[]={"我的姿势","玩家分享","动作包","Mine","Shared","Motions"};
        const float y=ImGui::GetCursorPosY();
        for(int i=0;i<3;++i){
            if(i)ImGui::SameLine(0,0);
            ImGui::PushID(i);
            if(ui::tab("##source",tabs[i+(zh?0:3)],library_source_==i,width/3)){
                library_source_=i;refresh_saves();
            }
            ImGui::PopID();
        }
        ImGui::SetCursorPosY(y+38);
        if(library_source_==2){shared_moves(actor,slot,width,zh);return;}
        const bool shared=library_source_==1;

        const float room=ImGui::GetContentRegionAvail().y;
        ImGui::BeginChild("##pose_list",{width,std::clamp(room-154.f,80.f,165.f)});
        int rows=0;
        auto row=[&](const std::wstring& name,const std::string& label){
            if(label.find(pose_search_.data())==std::string::npos)return;
            ImGui::PushID(++rows);
            if(ImGui::Selectable(label.c_str(),selected_save_==name,0,{0,26})){
                pose_description_.clear();
                std::string data,mesh,action;
                int mask=0,id=0;
                float time=0;
                if(files.load_text(name,data)){
                    std::istringstream input(data);
                    std::string type;
                    if(input>>type>>mask>>id>>std::quoted(mesh)>>std::quoted(action)>>time&&type.starts_with("Pose")){
                        for(auto& role:wuwa_live_duo::roles)if(role.id==id&&mesh==role.mesh){
                            auto* entry=wuwa_live_catalog::catalog.find_by_id(action);
                            pose_description_=std::string(zh?role.zh:role.en)+" · "+(entry?entry->label(zh?0:1):(zh?"待机":"Idle"));
                            break;
                        }
                    }
                }
                if(pose_description_.empty())pose_description_=zh?"无法识别姿势":"Invalid pose";
                selected_save_=name;save_action_=SaveAction::none;capture_result_.clear();
            }
            if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))ImGui::SetTooltip("%s",label.c_str());
            ImGui::PopID();
        };
        if(library_source_==0&&std::find(pose_names_.begin(),pose_names_.end(),draft)!=pose_names_.end())
            row(draft,zh?"自动草稿 · 当前演员":"Current draft");
        for(const auto& name:pose_names_){
            const auto start=name.find_last_of(L'/')+1;
            if((start!=0)!=(library_source_==1))continue;
            auto base=std::wstring_view(name).substr(start);
            if(base.starts_with(L"D - ")||base.starts_with(L"S - "))continue;
            row(name,SaveFiles::utf8(name.substr(0,start)+name.substr(start+(base.starts_with(L"P - ")?4:0))));
        }
        if(!rows)ui::muted(zh?"暂无存档":"No saves yet");
        ImGui::EndChild();
        if(!selected_save_.empty()){
            if(!pose_description_.empty())ImGui::TextWrapped("%s",pose_description_.c_str());
            const bool local=!shared&&selected_save_.find(L'/')==std::wstring::npos;
            const bool manual=local&&selected_save_!=draft;
            if(save_action_==SaveAction::none){
                const float w=manual?(width-18)/4:local?(width-6)/2:width;
                if(ui::choice(zh?"读取":"Load",true,{w,28})){
                    if(read_pose(actor,slot,files,selected_save_)){
                        if(manual)doc={viewport_.session,files.folder()/(selected_save_+L".cast")};
                        saves_open_=false;capture_result_=zh?"已读取":"Loaded";}
                    else capture_result_=zh?"角色不符或存档不可用":"Role mismatch or invalid save";
                }
                if(manual){
                    ImGui::SameLine(0,6);
                    if(ui::choice(zh?"覆盖":"Update",false,{w,28}))save_action_=SaveAction::overwrite;
                    ImGui::SameLine(0,6);
                    if(ui::choice(zh?"改名":"Rename",false,{w,28})){
                        save_action_=SaveAction::rename;
                        strcpy_s(rename_title_.data(),rename_title_.size(),SaveFiles::utf8(selected_save_.substr(selected_save_.starts_with(L"P - ")?4:0)).c_str());
                    }
                }
                if(local){
                    ImGui::SameLine(0,6);
                    if(ui::choice(zh?"删除":"Delete",false,{w,28}))save_action_=SaveAction::remove;
                }else ui::muted(zh?"分享存档只读 · 读取后可另存":"Shared · load to save a copy");
            }else{
                const bool rename=save_action_==SaveAction::rename,erase=save_action_==SaveAction::remove;
                if(rename){
                    ImGui::SetNextItemWidth(width);
                    ImGui::InputText("##rename",rename_title_.data(),rename_title_.size());
                }else ImGui::TextWrapped("%s  %s",erase?(zh?"确认删除":"Delete"):(zh?"确认覆盖":"Overwrite"),SaveFiles::utf8(selected_save_).c_str());
                if(ui::choice(zh?"确认":"Confirm",false,{(width-6)/2,28})){
                    std::wstring next=selected_save_;
                    bool ok=false;
                    if(rename){
                        next=L"P - "+SaveFiles::wide(rename_title_.data());
                        ok=rename_title_[0]&&files.rename_local(selected_save_,next);
                    }else if(erase){ok=files.remove(selected_save_);next.clear();}
                    else ok=write_pose(actor,slot,next,true);
                    if(ok&&bound&&doc.file==files.folder()/(selected_save_+L".cast")){
                        if(erase)doc={};
                        else doc.file=files.folder()/(next+L".cast");
                    }
                    if(ok)refresh(next,erase?(zh?"已删除":"Deleted"):(zh?"已更新":"Updated"));
                    else capture_result_=zh?"操作失败，请检查文件或名称":"Check file or name";
                }
                ImGui::SameLine(0,6);
                if(ui::choice(zh?"取消":"Cancel",false,{(width-6)/2,28}))save_action_=SaveAction::none;
            }
        }
        if(!capture_result_.empty())ImGui::TextWrapped("%s",capture_result_.c_str());
    }
