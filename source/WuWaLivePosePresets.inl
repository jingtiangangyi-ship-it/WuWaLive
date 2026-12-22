    int pose_bank_=2;
    // Actor-space directions (+X left, +Y forward, +Z up). Fit each
    // segment to this skeleton instead of storing model-specific angles.
    struct Figure {
        float pitch,roll,turn,look,chin;
        wuwa_live_pose::V3 thigh[2],shin[2],upper[2],forearm[2];
        float toe[2];
    };
    static constexpr Figure figures_[]{
        // Ballet reach, one knee raised.
        {3,-8,18,-28,10, {{.03f,0,-1},{-.85f,.6f,-.36f}},{{0,-.06f,-1},{.67f,-.54f,-1}},
          {{.94f,.14f,.15f},{-.56f,.15f,1}},{{1,.25f,.38f},{.35f,.24f,1}}, {0,48}},
        // Arabesque: the tilted torso counterbalances the trailing leg.
        {-36,6,-12,8,24, {{.06f,-1,.08f},{-.02f,.08f,-1}},{{.1f,-1,-.17f},{.02f,-.12f,-1}},
          {{1,-.25f,.25f},{-.47f,1,.19f}},{{1,-.45f,.18f},{-.1f,1,.44f}}, {58,0}},
        // Skipping step.
        {-9,12,-24,25,4, {{.15f,.6f,-1},{-.08f,.05f,-1}},{{.15f,-1,.22f},{0,-.09f,-1}},
          {{.75f,-.65f,-.5f},{-.52f,.38f,1}},{{.6f,-.65f,-.2f},{-.26f,.15f,1}}, {38,0}},
        // Sprint, opposing elbows and knees.
        {-27,-5,20,-14,18, {{.14f,1,-.2f},{-.1f,-.62f,-1}},{{.02f,-.2f,-1},{-.12f,-1,-.24f}},
          {{.35f,-1,-.4f},{-.28f,.75f,-1}},{{.08f,.2f,-1},{.25f,.72f,1}}, {25,35}},
        // Forward lunge.
        {-18,3,-24,18,12, {{.25f,-.93f,-1},{-.22f,1,-.4f}},{{.25f,-1,-.62f},{-.13f,-.09f,-1}},
          {{.57f,-.48f,-1},{-.42f,1,.21f}},{{.77f,-.72f,-.22f},{.1f,1,.38f}}, {24,0}},
        // Side stretch.
        {-4,29,6,-11,12, {{.52f,.13f,-1},{-.52f,.13f,-1}},{{.49f,-.17f,-1},{-.49f,-.17f,-1}},
          {{.65f,.05f,-1},{.14f,.08f,1}},{{.22f,.35f,-1},{1,.14f,.48f}}, {0,0}},
        // Curtain call.
        {-29,-6,19,-13,-10, {{.16f,.27f,-1},{-.16f,-.24f,-1}},{{.05f,-.38f,-1},{-.1f,-.46f,-1}},
          {{.49f,.46f,-1},{-1,.08f,.02f}},{{-.96f,.64f,.45f},{-1,.39f,.17f}}, {0,29}},
        // Cheer.
        {6,-9,-9,10,9, {{.02f,.12f,-1},{-.49f,.26f,-1}},{{.02f,-.16f,-1},{-.2f,-1,.22f}},
          {{.37f,.13f,1},{-.93f,.47f,-.36f}},{{.11f,.11f,1},{.12f,.21f,1}}, {0,50}},
        // Turn back.
        {-6,8,47,34,-4, {{.09f,-.11f,-1},{-.22f,.54f,-1}},{{.09f,-.27f,-1},{-.06f,-.28f,-1}},
          {{.68f,-.31f,-1},{-.5f,.32f,-1}},{{.18f,-.09f,-1},{-.13f,.87f,.94f}}, {0,16}},
        // Portrait key poses: the endpoints below are refined against this actor's landmarks.
        {-6,-7,32,24,-4, {{.08f,.11f,-1},{-.17f,-.24f,-1}},{{.05f,-.19f,-1},{-.08f,-.31f,-1}},
          {{.85f,.28f,-.36f},{-.22f,.1f,-1}},{{-.65f,-.31f,.81f},{-.1f,.18f,-1}}, {0,24}},
        {-12,8,-23,17,-12, {{.07f,.27f,-1},{-.09f,-.03f,-1}},{{.07f,-.31f,-1},{-.1f,-.21f,-1}},
          {{.34f,.37f,-1},{-.14f,.52f,-1}},{{-.71f,.43f,.41f},{.83f,.44f,.36f}}, {0,0}},
        {7,-6,18,-25,12, {{.12f,-.07f,-1},{-.17f,.49f,-1}},{{.05f,-.18f,-1},{-.13f,-.64f,-1}},
          {{.27f,.3f,-1},{-.84f,.74f,.15f}},{{-.08f,.11f,-1},{.51f,.25f,.92f}}, {0,27}},
        {-5,4,-18,25,-5, {{-.05f,.07f,-1},{.22f,.21f,-1}},{{.05f,-.15f,-1},{-.04f,-.44f,-1}},
          {{.24f,.22f,-1},{-.09f,.43f,-1}},{{-.43f,.64f,-.71f},{.7f,.11f,.81f}}, {0,17}},
        {-10,-9,9,-21,1, {{.02f,.18f,-1},{-.16f,-.23f,-1}},{{.03f,-.22f,-1},{-.21f,-.41f,-1}},
          {{.39f,.71f,-.57f},{-.24f,.35f,-1}},{{-.17f,1,.26f},{.52f,.34f,.79f}}, {0,29}},
        {2,8,35,-26,-11, {{.22f,.09f,-1},{-.08f,.36f,-1}},{{.09f,-.17f,-1},{-.03f,-.44f,-1}},
          {{.12f,.36f,-1},{-.37f,.28f,-1}},{{-.41f,.63f,.75f},{.62f,.47f,.18f}}, {0,11}},
        {-12,9,-26,26,-3, {{-.24f,.95f,-.04f},{-.27f,1,-.08f}},{{-.32f,-.11f,-1},{-.35f,.18f,-1}},
          {{.57f,.6f,-1},{-.04f,.42f,-1}},{{-.61f,-.28f,.95f},{.35f,.84f,-.18f}}, {0,0}},
        {-18,-7,14,-27,4, {{.02f,.96f,.02f},{-.07f,.94f,-.04f}},{{.17f,.21f,-1},{.41f,-.26f,-1}},
          {{.32f,.38f,-1},{-.32f,.43f,-1}},{{-.63f,.91f,-.24f},{.7f,.83f,-.16f}}, {0,11}},
        {6,-7,38,26,-8, {{.22f,.95f,-.08f},{.17f,.98f,-.05f}},{{.34f,-.25f,-1},{.17f,.35f,-1}},
          {{.6f,-.3f,-1},{-.4f,.44f,-1}},{{.44f,-.57f,-1},{.55f,.87f,-.36f}}, {0,0}},
        // Everyday portrait poses. Hand targets follow the head and shoulders.
        {-6,4,13,-19,-9, {{.06f,.14f,-1},{-.12f,-.05f,-1}},{{.04f,-.19f,-1},{-.02f,-.13f,-1}},
          {{.08f,.42f,-1},{-.22f,.27f,-1}},{{-.55f,.44f,.9f},{.91f,.37f,.1f}}, {0,0}},
        {-3,-6,-19,24,4, {{.12f,.09f,-1},{-.09f,.12f,-1}},{{.1f,-.2f,-1},{-.08f,-.18f,-1}},
          {{.03f,.52f,-1},{-.02f,.67f,-1}},{{-1,.15f,.19f},{1,.03f,.21f}}, {0,0}},
        {5,7,5,-16,4, {{.05f,.08f,-1},{-.17f,.31f,-1}},{{.06f,-.16f,-1},{-.06f,-.31f,-1}},
          {{.65f,.68f,-.76f},{-.71f,.54f,-.79f}},{{-.51f,.03f,.92f},{.41f,.12f,.91f}}, {0,25}}
    };
    void refresh_pose(const JointOffsets& values){
        auto& v=viewport_;
        v.prepare(v.inputPose,values,v.width,v.height);
    }
    void world_rotation(JointOffsets& values,int j,wuwa_live_pose::Q target){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        int i=v.indices[j];
        auto parent=v.world[v.bones[i].parent].rotation;
        values[j]=angles(unit(inverse(v.unedited[i])*inverse(parent)*target));
    }
    void move_hips(JointOffsets& values,wuwa_live_pose::V3 movement){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        const auto& parent=v.world[v.bones[v.indices[0]].parent];
        auto delta=rotate(inverse(parent.rotation),movement);
        auto& t=values.pelvis;
        t=t+V3{delta.x/parent.scale.x,delta.y/parent.scale.y,delta.z/parent.scale.z};
        for(float* c:{&t.x,&t.y,&t.z})*c=std::clamp(*c,-120.f,120.f);
    }
    void fit_skirt(JointOffsets& values){
        using namespace wuwa_live_pose;
        auto& v=viewport_;
        if(!skirt_supported(v.request->model))return;
        int hip=v.indices[0];
        auto toBind=v.bind[hip].rotation*inverse(v.world[hip].rotation);
        auto lift=[&](int leg){
            auto thigh=rotate(toBind,v.world[v.indices[leg+1]].position-v.world[v.indices[leg]].position);
            if(thigh.y<=0)return 0.f;
            float angle=std::atan2(thigh.y,-thigh.z)/radians;
            return std::clamp((angle-12.f)/74.f,0.f,1.f);
        };
        values.skirt={lift(14),lift(18)};
        values.model=v.request->model;
    }
    void apply_pose(JointOffsets& values,int kind){
        using namespace wuwa_live_pose;
        using wuwa_live_soft::shortest_arc;
        auto& v=viewport_;
        const bool seated=kind>=6&&kind<9;
        const Figure* figure=kind<9?nullptr:&figures_[kind-9];
        const bool portrait=kind>=18&&kind<27;
        auto bind=[&](int j){return v.bind[v.indices[j]].position;};
        auto pos=[&](int j){return v.world[v.indices[j]].position;};
        auto ref=[&](int j){return v.bind[v.indices[j]].rotation;};
        auto aim=[&](int j,V3 direction){
            auto swing=shortest_arc(unit(bind(j+1)-bind(j)),unit(direction));
            world_rotation(values,j,swing*ref(j));
            refresh_pose(values);
        };
        v.focus=-2;
        // Set absolute directions in the preview skeleton, convert back to local
        // deltas over the frozen animation. Bone lengths come from this actor.
        {
            values.pelvis={};values.skirt={};
            world_rotation(values,0,ref(0));
            refresh_pose(values);
            for(int leg:{14,18}){
                float side=leg==14?1.f:-1.f;
                int index=leg==14?0:1;
                if(figure){
                    aim(leg,figure->thigh[index]);
                    aim(leg+1,figure->shin[index]);
                }else if(seated){
                    const float inset=std::min(.065f,.28f*std::abs(bind(leg).x-bind(0).x)/length(bind(leg+1)-bind(leg)));
                    aim(leg,{-side*inset,1,-.045f});
                    aim(leg+1,{side*.025f,kind==8?.32f:-.13f,-1});
                }else{
                    aim(leg,{side*(kind==3?.17f:.045f),.045f,-1});
                    aim(leg+1,{side*(kind==3?.12f:.025f),-.18f,-1});
                }
                auto foot=figure?axis_angle(axes[0],-figure->toe[index]):Q{};
                world_rotation(values,leg+2,foot*ref(leg+2));
                values[leg+3]=angles(unit(inverse(v.unedited[v.indices[leg+3]])*v.bones[v.indices[leg+3]].rotation));
                refresh_pose(values);
            }
            {
                float ground=std::min(bind(17).z,bind(21).z);
                move_hips(values,{0,0,ground-std::min(pos(17).z,pos(21).z)});
                refresh_pose(values);
            }
        }
        float lean=kind==4?-34.f:kind==8?-17.f:seated?-5.f:kind==5?5.f:0.f;
        float tilt=kind==2?9.f:kind==1||kind==7?-5.f:0.f;
        for(int j=1;j<=5;++j){
            float pitch=lean*std::min(j,3)/3.f;
            if(j==5)pitch+=kind==4?-10.f:kind==8?12.f:kind==5?8.f:0.f;
            auto bend=axis_angle(axes[1],tilt*j/5.f)*axis_angle(axes[0],pitch);
            if(figure){
                float t=std::min(j,3)/3.f;
                float neck=std::max(0,j-3)*.5f;
                bend=axis_angle(axes[2],figure->turn*t)*axis_angle(axes[1],figure->roll*t)
                    *axis_angle(axes[0],figure->pitch*t+figure->chin*neck)*axis_angle(axes[2],figure->look*neck);
            }
            world_rotation(values,j,bend*ref(j));
            refresh_pose(values);
        }
        for(int arm:{7,11}){
            float side=arm==7?1.f:-1.f;
            const bool greeting=arm==11&&(kind==1||kind==2||kind==7);
            const bool peace=greeting&&kind==2;
            const int first=arm==7?22:37;
            const int wrist=arm+2;
            auto lift=axis_angle(axes[1],-side*(kind==5?22.f:greeting?9.f:0.f));
            int index=arm==7?0:1;
            if(figure)lift=axis_angle(axes[2],figure->turn)*axis_angle(axes[1],figure->roll-side*std::max(0.f,figure->upper[index].z)*18.f)
                *axis_angle(axes[0],figure->pitch);
            world_rotation(values,arm-1,lift*ref(arm-1));
            refresh_pose(values);
            V3 upper{side*.24f,.04f,-1},lower{side*.08f,.34f,-1};
            V3 fingerDirection{side*.04f,.23f,-1},normal{-side,0,0};
            if(figure){
                upper=figure->upper[index];lower=figure->forearm[index];
                fingerDirection=unit(lower)+V3{side*.06f,.08f,-.16f};
                normal=std::abs(unit(fingerDirection).x)>.7f?V3{0,0,-1}:V3{-side,0,0};
            }else if(greeting){
                upper={side*(peace?.45f:.88f),.65f,peace?-.78f:-.34f};
                lower={side*(peace?-.25f:.15f),.25f,1};
                fingerDirection={side*(peace?.16f:.34f),0,1};normal={0,1,0};
            }else if(kind==3){
                upper={side*.93f,-.1f,-1};lower={-side*.92f,.67f,-.85f};
                fingerDirection={-side*.56f,.25f,-1};
            }else if(kind==4||seated){
                upper={side*.16f,kind==4?.6f:.37f,-1};
                lower={-side*.43f,1,kind==4?-.83f:kind==8?-.56f:-.52f};
                fingerDirection={-side*.28f,1,-.21f};normal={0,0,-1};
            }else if(kind==5){
                upper={side*.56f,.12f,1};lower={side*.19f,.1f,1};
                fingerDirection={side*.27f,0,1};normal={0,1,0};
            }
            aim(arm,upper);aim(arm+1,lower);
            if(portrait){
                // Lock the hand to the face, collar, opposite arm or lap in actor space.
                const float span=length(pos(arm)-pos(arm+1))+length(pos(arm+1)-pos(wrist));
                const auto head=v.world[v.indices[5]].rotation*inverse(ref(5));
                const auto chest=(pos(7)+pos(11))*.5f;
                const auto torso=v.world[v.indices[3]].rotation*inverse(ref(3));
                auto target=[&](V3 center,Q frame,V3 offset,V3 tips,V3 palm,V3 elbow){
                    v.goal=center+rotate(frame,offset)*span;
                    v.pole=pos(arm)+rotate(torso,elbow)*span;
                    fingerDirection=rotate(frame,tips);normal=rotate(frame,palm);
                    if(v.reach(values,wrist,{}))refresh_pose(values);
                };
                const V3 down{side*.29f,.32f,-1};
                if(kind==18&&!index)target(pos(5),head,{.29f,.12f,-.015f},{-.19f,-.64f,.87f},{-1,0,0},{1,.48f,-.55f});
                if(kind==19)target(chest,torso,{side*.105f,.52f,-.06f+side*.023f},{-side*.46f,-.16f,.86f},{-side,-.3f,0},down);
                if(kind==20&&index)target(pos(5),head,{-.22f,.3f,.21f},{1,.14f,.08f},{0,0,-1},{-1,.6f,.09f});
                if(kind==21&&index)target(pos(7),torso,{-.17f,.31f,-.075f},{.83f,-.77f,.25f},{0,-1,0},{-.20f,1,-.6f});
                if(kind==22&&index)target(chest,torso,{-.09f,.24f,-.26f},{.83f,-.25f,.65f},{0,-1,0},down);
                if(kind==22&&!index){fingerDirection={-.1f,1,.025f};normal={0,0,1};}
                if(kind==23&&!index)target(pos(5),head,{.154f,.32f,-.13f},{-.61f,-.18f,.87f},{0,-1,0},down);
                if(kind==23&&index)target(chest,torso,{.1f,.32f,-.49f},{1,-.1f,.22f},{0,0,1},down);
                if(kind==24&&!index)target(pos(5),head,{.26f,.17f,-.1f},{-.33f,-.1f,1},{-1,0,0},{.58f,.84f,-1});
                if(kind==25||(kind==24&&index)||(kind==26&&index)){
                    const auto knee=pos(index?19:15);
                    const auto lap=pos(0)*.32f+knee*.68f;
                    target(lap,{}, {-side*.006f,0,.23f+(kind==25&&index?.07f:0.f)},
                        {-side*.55f,.89f,-.29f},{0,0,-1},down);
                }
                if(kind==26&&!index)target(pos(0),{},{.47f,-.35f,-.11f},{.6f,-1,0},{0,0,-1},{1,-.2f,-1});
            }
            if(kind>=27){
                const float span=length(pos(arm)-pos(arm+1))+length(pos(arm+1)-pos(wrist));
                v.pole=pos(arm)+V3{side*.25f,.46f,-1}*span;
                if(kind==29){
                    v.goal=pos(5)+V3{side*.237f,.18f,-.18f}*span;
                    v.pole=pos(arm)+V3{side*.64f,.5f,-1}*span;
                    fingerDirection={-side*.21f,.04f,1};normal={-side,-.54f,0};
                }else if(kind==27&&!index){
                    v.goal=pos(5)+V3{.08f,.28f,-.14f}*span;
                    fingerDirection={-.84f,-.36f,.48f};normal={0,0,1};
                }else{
                    const auto chest=(pos(7)+pos(11))*.5f;
                    const auto yaw=axis_angle(axes[2],figure->turn);
                    v.goal=chest+rotate(yaw,V3{-side*.24f,.35f,index?-.43f:-.24f}*span);
                    fingerDirection=rotate(yaw,{-side,-.37f,.21f});normal=rotate(yaw,{side*.23f,-1,0});
                }
                if(v.reach(values,wrist,{}))refresh_pose(values);
            }
            auto knuckle=[&](int digit){
                int j=first+digit*3;
                return bind(j+int(v.distal[(j-22)/3]>=0));
            };
            auto palm=unit(knuckle(2)-bind(wrist));
            auto inward=unit(cross(palm,knuckle(4)-knuckle(1)))*side;
            auto direction=unit(fingerDirection);
            auto align=shortest_arc(palm,direction);
            auto from=rotate(align,inward);
            auto to=unit(normal-direction*dot(normal,direction));
            float twist=std::atan2(dot(direction,cross(from,to)),dot(from,to))/radians;
            world_rotation(values,wrist,axis_angle(direction,twist)*align*ref(wrist));
            for(int digit=0;digit<5;++digit){
                float curl=peace?(digit==1||digit==2?0.f:71.f):greeting||kind==5?3.f:12.f+digit*2;
                float spread=peace?(digit==1?-11.f:digit==2?11.f:0.f):greeting?(digit-2)*4.f:0.f;
                if(figure){
                    curl=kind==12||kind==16?61.f:5.f+digit*2.f;
                    spread=kind==12||kind==16?0.f:(digit-2)*2.5f;
                }
                if(kind==27&&!index)curl=digit==1?12.f:46.f;
                if(kind==29){curl=4;spread=(digit-2)*4.f;}
                if(kind==28||(kind==27&&index)){curl=15.f+digit*2.f;spread=0;}
                if(portrait){
                    constexpr float relaxed[]{21,9,15,21,29};
                    constexpr float folded[]{26,32,41,51,57};
                    const bool closed=kind==19||(kind==23&&!index);
                    curl=closed?folded[digit]:relaxed[digit];
                    if(kind==20&&index)curl*=.32f;
                    if(kind==23&&!index&&digit==1)curl=5;
                    spread=(digit-2)*(kind==22?4.f:1.6f);
                }
                flex(values,first,digit,curl,spread*side,true);
            }
            refresh_pose(values);
        }
        v.focus=-1;
        v.dirty=true;
    }
    bool pose_tools(JointOffsets& values,float width,bool zh){
        namespace ui=wuwa_live_ui;
        bool changed=false;
        const char* titles[]{"自然站立","挥手","比耶","叉腰","鞠躬","伸懒腰","端坐","坐姿挥手","坐姿前倾",
            "Stand","Wave","V sign","Hips","Bow","Stretch","Sit","Sit wave","Lean"};
        const char* dynamic[]{"舞步","飞燕","跃步","疾跑","弓步","侧伸","谢幕","欢呼","回眸",
            "Ballet","Glide","Skip","Sprint","Lunge","Side","Curtsey","Cheer","Turn"};
        const char* everyday[]{"拢发回眸","合手许愿","抬手遮阳","轻搭肩头","伸手相邀","掩嘴轻笑","侧坐听你","俯身交手","坐姿回望",
            "Tuck hair","Wish","Shade","Shoulder","Offer","Giggle","Listen","Lap","Turn"};
        const char* tabs[]{"基础","动势","日常","Basic","Action","Daily"};
        const float cell=(width-6)/3;
        for(int bank=0;bank<3;++bank){
            if(bank)ImGui::SameLine(0,3);
            if(ui::choice(tabs[bank+(zh?0:3)],pose_bank_==bank,ImVec2(cell,28)))pose_bank_=bank;
        }
        for(int i=0;i<9;++i){
            if(i%3)ImGui::SameLine(0,3);
            if(ui::choice((pose_bank_==2?everyday:pose_bank_==1?dynamic:titles)[i+(zh?0:9)],false,ImVec2((width-6)/3,25))){
                apply_pose(values,i+9*pose_bank_);changed=true;
            }
            if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("%s",zh?"套用后可继续调整 · 保留表情和服饰":"Editable pose. Keeps expressions and clothing.");
        }
        if(pose_bank_==0){
            const char* portraits[]{"托腮","抱臂","捧脸","Chin","Fold","Frame"};
            for(int i=0;i<3;++i){
                if(i)ImGui::SameLine(0,3);
                if(ui::choice(portraits[i+(zh?0:3)],false,ImVec2((width-6)/3,25))){
                    apply_pose(values,27+i);changed=true;
                }
            }
        }
        return changed;
    }
