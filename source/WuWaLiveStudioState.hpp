#pragma once
#include "WuWaLiveCatalog.hpp"
#include "WuWaLiveInteraction.hpp"
#include "WuWaLivePoseFile.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <mutex>

namespace wuwa_live_duo {
inline constexpr int max_guests = 3;

struct Role {
    int id;
    const char *zh,*en,*mesh,*graph,*idle,*skeleton;
    float crown; // LOD0 upper surface above the head pivot, cm (central 6 cm radius).
    float thighRadius; // Mid-thigh support radius in cm. Includes fitted clothing.
    bool baseIdle=false;
};
inline constexpr Role roles[]{
#include "WuWaLiveStudioRoles.hpp"
};

// Only complete (role ID, mesh asset) pairs from the in-world roster qualify.
inline std::array<std::atomic<bool>,std::size(roles)> owned_models{};
inline bool owns_model(int index){
    return index>=0&&index<int(std::size(roles))&&owned_models[index].load();
}

inline const Role* find_role_by_id(int role_id) {
    for (const auto& r : roles) if (r.id == role_id && !r.baseIdle) return &r;
    for (const auto& r : roles) if (r.id == role_id) return &r;
    return nullptr;
}

inline std::string idle_command(const Role& model){
    if(model.baseIdle){
        for(const auto& base:roles)
            if(base.id==model.id&&!base.baseIdle)
                return "X|"+std::to_string(base.id)+"\t"+base.skeleton+"\t"+base.mesh+"\tS|"+base.idle;
        // Story-only models without native clips borrow a FemaleM donor idle.
        if(const auto* donor=find_role_by_id(1102))
            return "X|"+std::to_string(donor->id)+"\t"+donor->skeleton+"\t"+donor->mesh+"\tS|"+model.idle;
    }
    return "N|S|"+std::string(model.idle);
}

inline std::string studio_command(const Role& r,const wuwa_live_catalog::Entry* entry){
        auto command = entry ? wuwa_live_catalog::catalog.library_command(*entry, r.id, r.skeleton, 1) : idle_command(r);
        if (command.starts_with("N|/Game/") && *r.graph)
            command = "X|" + std::to_string(r.id) + "\t" + r.skeleton + "\t" + r.mesh + "\t" + command.substr(2);
        return command;
}

inline float wrap_degrees(float deg) {
    while (deg > 180.f) deg -= 360.f;
    while (deg <= -180.f) deg += 360.f;
    return deg;
}

struct Track {
    std::string action,face;
    float time=0, rate=1;
    bool paused=false;
    int seek=0,step=0;
};

struct ExtraGuest {
    bool active=false;
    int model=0;
    float side=0, forward=0, height=0, yaw=0;
    bool snap=true;
    int placement=0;
    Track track;
};

struct Scene {
    int model=0;
    float side=110, forward=0, height=0, yaw=0;
    bool snap=true,mirror=false;
    float delay=0;
    int cue=0,transport=0;
    int placement=0;
    Interaction kind=Hands;
    int hand=0; // Session only: 1 play, 2 pause, 3 release.
    Track main,guest;

    // Additional companion slots (slots 1 and 2; slot 0 lives in the top-level fields above for Duo1/Duo2 compatibility).
    std::array<ExtraGuest, max_guests - 1> extra{};
    // Free-choice interaction pair: -1 = player, 0..2 = companion slot 1..3.
    int pair_a=-1;
    int pair_b=0;

    bool slot_active(int slot) const {
        if (slot == 0) return true;
        if (slot > 0 && slot < max_guests) return extra[slot - 1].active;
        return false;
    }
    void set_slot_active(int slot, bool v) {
        if (slot > 0 && slot < max_guests) extra[slot - 1].active = v;
    }
    int& slot_model(int slot) { return slot == 0 ? model : extra[slot - 1].model; }
    int slot_model(int slot) const { return slot == 0 ? model : extra[slot - 1].model; }
    float& slot_side(int slot) { return slot == 0 ? side : extra[slot - 1].side; }
    float slot_side(int slot) const { return slot == 0 ? side : extra[slot - 1].side; }
    float& slot_forward(int slot) { return slot == 0 ? forward : extra[slot - 1].forward; }
    float slot_forward(int slot) const { return slot == 0 ? forward : extra[slot - 1].forward; }
    float& slot_height(int slot) { return slot == 0 ? height : extra[slot - 1].height; }
    float slot_height(int slot) const { return slot == 0 ? height : extra[slot - 1].height; }
    float& slot_yaw(int slot) { return slot == 0 ? yaw : extra[slot - 1].yaw; }
    float slot_yaw(int slot) const { return slot == 0 ? yaw : extra[slot - 1].yaw; }
    bool& slot_snap(int slot) { return slot == 0 ? snap : extra[slot - 1].snap; }
    bool slot_snap(int slot) const { return slot == 0 ? snap : extra[slot - 1].snap; }
    int& slot_placement(int slot) { return slot == 0 ? placement : extra[slot - 1].placement; }
    int slot_placement(int slot) const { return slot == 0 ? placement : extra[slot - 1].placement; }
    Track& slot_track(int slot) { return slot == 0 ? guest : extra[slot - 1].track; }
    const Track& slot_track(int slot) const { return slot == 0 ? guest : extra[slot - 1].track; }

    int active_guest_count() const {
        int n = 1;
        for (int i = 1; i < max_guests; ++i) if (extra[i - 1].active) ++n;
        return n;
    }

    bool actor_present(int actor) const {
        if (actor == -1) return true;
        return actor >= 0 && actor < max_guests && slot_active(actor);
    }

    void normalize_pair() {
        if (!actor_present(pair_a)) pair_a = -1;
        if (!actor_present(pair_b)) pair_b = 0;
        if (pair_a == pair_b) pair_b = (pair_a == 0) ? -1 : 0;
    }

    void swap_pair() {
        normalize_pair();
        std::swap(pair_a, pair_b);
    }

    void place_slot(int slot, int preset) {
        if (slot < 0 || slot >= max_guests) return;
        ++slot_placement(slot);
        slot_side(slot) = preset == 0 ? 100.f : 0.f;
        slot_forward(slot) = preset == 1 ? 125.f : preset == 2 ? -65.f : preset == 3 ? 105.f : 0.f;
        slot_yaw(slot) = preset == 1 || preset == 2 ? 180.f : 0.f;
        slot_height(slot) = 0;
        slot_snap(slot) = true;
    }

    void place(int preset) { place_slot(0, preset); }

    void copy_slot_placement(int slot, const Scene& from) {
        slot_side(slot) = from.slot_side(slot);
        slot_forward(slot) = from.slot_forward(slot);
        slot_height(slot) = from.slot_height(slot);
        slot_yaw(slot) = from.slot_yaw(slot);
        slot_snap(slot) = from.slot_snap(slot);
        slot_placement(slot) = from.slot_placement(slot);
    }

    bool placement_fits_save() const {
        for (int i=0;i<max_guests;++i)
            if (slot_active(i) && (std::abs(slot_side(i))>500 || std::abs(slot_forward(i))>500 ||
                                   std::abs(slot_height(i))>300 || std::abs(slot_yaw(i))>180)) return false;
        return true;
    }

    // Apply automatic spacing for any directed pair (pair_a -> pair_b) in player-local stage coordinates.
    // Returns which companion slot was repositioned (0..2).
    int apply_pair_spacing(float dist_cm, Interaction k) {
        normalize_pair();
        const float rel_side = (k == Hands) ? dist_cm : 0.f;
        const float rel_fwd = (k == Hands) ? 0.f : (k == Piggyback ? -dist_cm : dist_cm);
        const float rel_yaw = float(facing(k));
        constexpr float deg2rad = 3.14159265358979323846f / 180.f;

        if (pair_a == -1 && pair_b >= 0) {
            // Player is A at (0,0,0,0); place companion B directly.
            ++slot_placement(pair_b);
            slot_side(pair_b) = std::clamp(rel_side, -500.f, 500.f);
            slot_forward(pair_b) = std::clamp(rel_fwd, -500.f, 500.f);
            slot_height(pair_b) = 0.f;
            slot_yaw(pair_b) = wrap_degrees(rel_yaw);
            slot_snap(pair_b) = true;
            return pair_b;
        }
        if (pair_a >= 0 && pair_b == -1) {
            // Companion A acts on stationary Player B at (0,0,0,0): place A at exact inverse rigid transform.
            const float yaw_a = wrap_degrees(-rel_yaw);
            const float c = std::cos(yaw_a * deg2rad);
            const float s = std::sin(yaw_a * deg2rad);
            ++slot_placement(pair_a);
            slot_side(pair_a) = std::clamp(-(rel_side * c + rel_fwd * s), -500.f, 500.f);
            slot_forward(pair_a) = std::clamp(-(-rel_side * s + rel_fwd * c), -500.f, 500.f);
            slot_height(pair_a) = 0.f;
            slot_yaw(pair_a) = yaw_a;
            slot_snap(pair_a) = true;
            return pair_a;
        }
        // Companion A acts on Companion B: keep A stationary, place B in A's local frame.
        const float yaw_a = slot_yaw(pair_a);
        const float c = std::cos(yaw_a * deg2rad);
        const float s = std::sin(yaw_a * deg2rad);
        ++slot_placement(pair_b);
        slot_side(pair_b) = slot_side(pair_a) + rel_side * c + rel_fwd * s;
        slot_forward(pair_b) = slot_forward(pair_a) - rel_side * s + rel_fwd * c;
        slot_height(pair_b) = slot_height(pair_a);
        slot_yaw(pair_b) = wrap_degrees(yaw_a + rel_yaw);
        slot_snap(pair_b) = slot_snap(pair_a);
        return pair_b;
    }

    // Group formation presets for 1..3 active companions relative to Player at (0, 0, yaw=0).
    // 0 = Line (一字排开), 1 = Semi-circle facing camera/player (半圆合影),
    // 2 = V-Squad (V字小队), 3 = Circle hangout (围坐/面对面圈).
    void apply_formation(int formation) {
        std::array<int, max_guests> active_slots{};
        int count = 0;
        for (int i = 0; i < max_guests; ++i)
            if (slot_active(i)) active_slots[count++] = i;
        for (int idx = 0; idx < count; ++idx) {
            const int s = active_slots[idx];
            ++slot_placement(s);
            slot_height(s) = 0.f;
            slot_snap(s) = true;
            if (formation == 0) { // Line abreast: Player at center/left, companions evenly spaced along side
                static constexpr float x1[] = { 105.f };
                static constexpr float x2[] = { -105.f, 105.f };
                static constexpr float x3[] = { -110.f, 110.f, 220.f };
                slot_side(s) = count == 1 ? x1[idx] : count == 2 ? x2[idx] : x3[idx];
                slot_forward(s) = 0.f;
                slot_yaw(s) = 0.f;
            } else if (formation == 1) { // Semi-circle photo arc around Player
                static constexpr float sx1[] = { 100.f }; static constexpr float sy1[] = { 45.f }; static constexpr float ay1[] = { -22.f };
                static constexpr float sx2[] = { -105.f, 105.f }; static constexpr float sy2[] = { 40.f, 40.f }; static constexpr float ay2[] = { 22.f, -22.f };
                static constexpr float sx3[] = { -120.f, 120.f, 0.f }; static constexpr float sy3[] = { 45.f, 45.f, -95.f }; static constexpr float ay3[] = { 24.f, -24.f, 0.f };
                slot_side(s) = count == 1 ? sx1[idx] : count == 2 ? sx2[idx] : sx3[idx];
                slot_forward(s) = count == 1 ? sy1[idx] : count == 2 ? sy2[idx] : sy3[idx];
                slot_yaw(s) = count == 1 ? ay1[idx] : count == 2 ? ay2[idx] : ay3[idx];
            } else if (formation == 2) { // V-Squad behind/beside Player
                static constexpr float vx[] = { -95.f, 95.f, 0.f };
                static constexpr float vy[] = { -85.f, -85.f, -170.f };
                slot_side(s) = vx[idx];
                slot_forward(s) = vy[idx];
                slot_yaw(s) = 0.f;
            } else { // Circle facing center/each other
                static constexpr float cx1[] = { 0.f }; static constexpr float cy1[] = { 130.f }; static constexpr float cyaw1[] = { 180.f };
                static constexpr float cx2[] = { -95.f, 95.f }; static constexpr float cy2[] = { 125.f, 125.f }; static constexpr float cyaw2[] = { 145.f, -145.f };
                static constexpr float cx3[] = { -110.f, 110.f, 0.f }; static constexpr float cy3[] = { 95.f, 95.f, 190.f }; static constexpr float cyaw3[] = { 130.f, -130.f, 180.f };
                slot_side(s) = count == 1 ? cx1[idx] : count == 2 ? cx2[idx] : cx3[idx];
                slot_forward(s) = count == 1 ? cy1[idx] : count == 2 ? cy2[idx] : cy3[idx];
                slot_yaw(s) = count == 1 ? cyaw1[idx] : count == 2 ? cyaw2[idx] : cyaw3[idx];
            }
        }
    }

    void together(float time,bool hold){
        main.time=time;
        main.paused=hold;
        main.step=0;
        ++main.seek;
        for (int i = 0; i < max_guests; ++i) {
            if (!slot_active(i)) continue;
            auto& t = slot_track(i);
            t.time = (std::max)(0.f, time - delay);
            t.paused = hold;
            t.step = 0;
            ++t.seek;
        }
        ++cue;
    }
    void link_motion(const wuwa_live_catalog::Entry& entry,float rate,float time=0,bool paused=false){
        main.action=entry.id;
        main.rate=rate;
        for(int i=0;i<max_guests;++i){
            auto& t=slot_track(i);
            if(slot_active(i)&&accepts_slot(i,entry)){t.action=entry.id;t.rate=rate;}
            else t.action.clear();
        }
        together(time,paused);
    }
    void change_partner_slot(int slot, int index){
        if (slot < 0 || slot >= max_guests) return;
        slot_model(slot) = index;
        slot_track(slot) = {};
        if (slot == 0) main.seek = main.step = cue = transport = 0;
    }
    void change_partner(int index){ change_partner_slot(0, index); }
    bool accepts_slot(int slot, const wuwa_live_catalog::Entry& entry) const {
        if (slot < 0 || slot >= max_guests) return false;
        const auto& role = roles[slot_model(slot)];
        return !wuwa_live_catalog::catalog.library_command(entry, role.id, role.skeleton, 1).empty();
    }
    bool accepts_any(const wuwa_live_catalog::Entry& entry) const {
        bool any_active = false;
        for (int i = 0; i < max_guests; ++i) {
            if (!slot_active(i)) continue;
            any_active = true;
            if (accepts_slot(i, entry)) return true;
        }
        return !any_active && accepts_slot(0, entry);
    }
    bool accepts(const wuwa_live_catalog::Entry& entry) const { return accepts_slot(0, entry); }

    bool has_squad_extras() const {
        for (const auto& e : extra) if (e.active) return true;
        return pair_a != -1 || pair_b != 0;
    }

    std::string encode(const std::string& player) const {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        if (!has_squad_extras()) {
            out<<"Duo2 "<<std::quoted(player)<<' '<<std::quoted(roles[model].mesh)<<' '
               <<side<<' '<<forward<<' '<<height<<' '<<yaw<<' '<<snap;
            for(const auto* t:{&main,&guest})
                out<<' '<<std::quoted(t->action)<<' '<<std::quoted(t->face)<<' '<<t->time<<' '<<t->rate<<' '<<t->paused;
            out<<' '<<0<<' '<<mirror<<' '<<delay;
            return out.str();
        }
        out<<"Squad1 "<<std::quoted(player)<<' '<<pair_a<<' '<<pair_b<<' '<<mirror<<' '<<delay
           <<' '<<std::quoted(main.action)<<' '<<std::quoted(main.face)<<' '<<main.time<<' '<<main.rate<<' '<<main.paused;
        int count = 0;
        for (int i = 0; i < max_guests; ++i) if (slot_active(i)) ++count;
        out<<' '<<count;
        for (int i = 0; i < max_guests; ++i) {
            if (!slot_active(i)) continue;
            const auto& t = slot_track(i);
            out<<' '<<i<<' '<<std::quoted(roles[slot_model(i)].mesh)
               <<' '<<slot_side(i)<<' '<<slot_forward(i)<<' '<<slot_height(i)<<' '<<slot_yaw(i)<<' '<<slot_snap(i)
               <<' '<<std::quoted(t.action)<<' '<<std::quoted(t.face)<<' '<<t.time<<' '<<t.rate<<' '<<t.paused;
        }
        return out.str();
    }
    static bool decode_track(std::istringstream& in, Track& t) {
        if(!(in>>std::quoted(t.action)>>std::quoted(t.face)>>t.time>>t.rate>>t.paused)
           ||!(t.time>=0&&t.time<86400&&t.rate>=.25f&&t.rate<=2.f)
           ||t.face.size()>=8192||(!t.face.empty()&&!t.face.starts_with("M|"))
           ||t.face.find_first_of("\r\n\0",0,3)!=std::string::npos)return false;
        if(!t.action.empty()){
            auto* e=wuwa_live_catalog::catalog.find_by_id(t.action);
            if(!e|| (e->kind!=wuwa_live_catalog::EntryKind::daily && e->kind!=wuwa_live_catalog::EntryKind::story))return false;
        }
        return true;
    }
    static bool decode(const std::string& text,const std::string& player,Scene& result) {
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        Scene s;
        std::string version,owner;
        if(!(in>>version>>std::quoted(owner))||owner!=player)return false;
        if(version=="Squad1"){
            int count=0;
            if(!(in>>s.pair_a>>s.pair_b>>s.mirror>>s.delay)||!(s.delay>=0&&s.delay<=5))return false;
            if(!decode_track(in,s.main))return false;
            if(!(in>>count)||count<1||count>max_guests)return false;
            bool seen_slot[max_guests]{};
            for(int k=0;k<count;++k){
                int idx=-1;
                std::string mesh;
                float sd=0,fw=0,ht=0,yw=0;
                bool sn=true;
                Track tr;
                if(!(in>>idx>>std::quoted(mesh)>>sd>>fw>>ht>>yw>>sn)
                   ||idx<0||idx>=max_guests||seen_slot[idx]
                   ||std::abs(sd)>500||std::abs(fw)>500||std::abs(ht)>300||std::abs(yw)>180)return false;
                if(!decode_track(in,tr))return false;
                int m=0;
                while(m<int(std::size(roles))&&roles[m].mesh!=mesh)++m;
                if(!owns_model(m))return false;
                seen_slot[idx]=true;
                if(idx>0)s.extra[idx-1].active=true;
                s.slot_model(idx)=m;
                s.slot_side(idx)=sd;s.slot_forward(idx)=fw;s.slot_height(idx)=ht;s.slot_yaw(idx)=yw;s.slot_snap(idx)=sn;
                s.slot_track(idx)=std::move(tr);
            }
            if(!seen_slot[0])return false;
            if(in>>version)return false;
            s.normalize_pair();
            result=std::move(s);
            return true;
        }
        std::string mesh;
        if(!(in>>std::quoted(mesh)>>s.side>>s.forward>>s.height>>s.yaw>>s.snap)
            ||(version!="Duo1"&&version!="Duo2")||std::abs(s.side)>500||std::abs(s.forward)>500||
            std::abs(s.height)>300||std::abs(s.yaw)>180)return false;
        while(s.model<int(std::size(roles))&&roles[s.model].mesh!=mesh)++s.model;
        if(!owns_model(s.model))return false;
        for(auto* t:{&s.main,&s.guest}) if(!decode_track(in,*t)) return false;
        bool legacyLook=false; // Consume the retired flag without reactivating saved gaze.
        if(version=="Duo2"&&(!(in>>legacyLook>>s.mirror>>s.delay)||!(s.delay>=0&&s.delay<=5)))return false;
        if(in>>version)return false;
        s.pair_a=-1;s.pair_b=0;
        result=std::move(s);
        return true;
    }
};

struct LivePose {
    float side=0, forward=0, height=0, yaw=0;
    bool valid=false;

    void copy_to(Scene& scene, int slot) const {
        scene.slot_side(slot)=side;
        scene.slot_forward(slot)=forward;
        scene.slot_height(slot)=height;
        scene.slot_yaw(slot)=yaw;
    }
};

struct SlotRuntime {
    int revision=1, session=0, placement=0;
    bool visible=false, away=false;
    LivePose live;
    float pair_distance=0;
    float length=0;
    std::string status, wire;
};

// Separate from the player/guest timeline. No required lead actor.
struct ActorStage {
    static constexpr int max_actors=wuwa_live_dance::max_cast;
    static constexpr float extent=2000.f, elevation=1500.f;
    struct Actor {
        int model=-1, session=0, revision=0;
        float side=0, forward=210, yaw=180, height=0;
        bool visible=false;
        std::string wire, error, expression;
        std::string action;
        int placement=0,seek=0,step=0;
        bool held=false;
        float position=0,length=0,target=0,rate=1;
        wuwa_live_pose::JointOffsets offsets{};
        int applied=0;
        bool rig_failed=false,preview=false;
        int face_effects=0,trail_length=100;
        bool trail_motion=false;
        bool needs_rig() const {return editing()||(offsets.fabric&&wuwa_live_pose::fabric_supported(model));}
        bool editing() const { return held && (preview || wuwa_live_pose::has_offsets(offsets)); }
    };
    std::array<Actor,max_actors> actors{};
    int lead=-1,reply=-1,hand=0,kind=0,queued=-1;
    int castCount=0;
    std::array<int,max_actors> castSlots{-1,-1,-1,-1,-1,-1};
    int nativeCast{};
    float tempo=1;
    std::string pair_error;
    bool in_cast(int i)const{
        if(i<0||i>=max_actors)return false;
        for(int k=0;k<castCount;++k)if(castSlots[k]==i)return true;
        return false;
    }
    bool involved(int i)const{return hand&&(i==lead||i==reply||in_cast(i));}
    void finish_pair(){
        if(!hand)return;
        const int i=lead,j=reply,n=castCount;
        const auto slots=castSlots;
        if(kind==Duet){wuwa_live_dance::player.stop();interaction_view.choice=0;}
        nativeCast=false;hand=0;queued=-1;lead=reply=-1;castCount=0;castSlots.fill(-1);
        auto pub=[&](int slot){
            if(slot>=0&&slot<max_actors)publish(slot);
        };
        if(n>0){
            for(int k=0;k<n;++k)pub(slots[k]);
            if(i>=0&&!std::any_of(slots.begin(),slots.begin()+n,[i](int s){return s==i;}))pub(i);
            if(j>=0&&j!=i&&!std::any_of(slots.begin(),slots.begin()+n,[j](int s){return s==j;}))pub(j);
        }else{
            pub(i);if(j!=i)pub(j);
        }
    }
    bool is_native_slot(int i)const{
        if(!nativeCast||!hand||kind!=Duet)return false;
        if(castCount>0){
            for(int k=0;k<castCount;++k)if(castSlots[k]==i&&(nativeCast&(1<<k)))return true;
            return false;
        }
        return (i==lead&&(nativeCast&1))||(i==reply&&(nativeCast&2));
    }
    bool play_mmd_ensemble(std::shared_ptr<const wuwa_live_dance::Ensemble> ens,int lens,bool startPaused=false){
        if(hand||!ens||ens->count<=0||ens->count>max_actors||!ens->primaryClip)return false;
        bool used[max_actors]{};
        for(int k=0;k<ens->count;++k){
            const auto& m=ens->members[k];
            if(!m.clip||m.stageSlot<0||m.stageSlot>=max_actors||used[m.stageSlot])return false;
            if(m.groupLead<0||m.groupLead>=ens->count)return false;
            if(m.clipSide<0||m.clipSide>=m.clip->sides())return false;
            if((m.clipSide?m.clip->reply:m.clip->lead)!=m.model)return false;
            if(!owns_model(m.model)||!actors[m.stageSlot].visible||actors[m.stageSlot].model!=m.model)return false;
            used[m.stageSlot]=true;
        }
        const int mask=ens->nativeMask&((1<<ens->count)-1);
        if(mask){
            std::vector<std::string_view> nativeMeshes;
            for(int k=0;k<ens->count;++k)
                if(mask&(1<<k))nativeMeshes.push_back(roles[ens->members[k].model].mesh);
            if(!wuwa_live_session::coordinator.begin_cast(nativeMeshes,GetTickCount64()))return false;
        }
        nativeCast=mask;
        set_mmd_lens(lens);
        castCount=ens->count;
        castSlots.fill(-1);
        for(int k=0;k<castCount;++k)castSlots[k]=ens->members[k].stageSlot;
        lead=castSlots[0];
        reply=castCount>=2?castSlots[1]:castSlots[0];
        std::array<wuwa_live_dance::cinematography::Placement,wuwa_live_dance::max_cast> marks{};
        for(int k=0;k<castCount;++k){
            const auto& actor=actors[castSlots[k]];
            marks[k]={actor.forward,actor.side,actor.height,actor.yaw};
        }
        auto plan=std::make_shared<wuwa_live_dance::cinematography::Programs>();
        plan->cinema=wuwa_live_dance::plan_performance(*ens,marks);
        plan->mv=wuwa_live_dance::plan_mmd(*ens,marks);
        wuwa_live_dance::player.start_ensemble(std::move(ens),std::move(plan));
        pair_error.clear();
        wuwa_live_dance::player.paused=startPaused;
        kind=Duet;hand=startPaused?2:1;
        for(int k=0;k<castCount;++k)publish(castSlots[k]);
        return true;
    }
    // A solo owns just one free actor. The managed wire reuses its slot for PairB.
    bool play_mmd(int i,int j,int lens,std::shared_ptr<const wuwa_live_dance::Clip> clip){
        if(hand||!clip||i<0||i>=max_actors||j<0||j>=max_actors||!owns_model(clip->lead)||(clip->sides()==2&&!owns_model(clip->reply))||!actors[i].visible||actors[i].model!=clip->lead)return false;
        if(clip->sides()==1){
            if(i!=j)return false;
        }else if(i==j||!actors[j].visible||actors[j].model!=clip->reply)return false;
        auto ens=std::make_shared<wuwa_live_dance::Ensemble>();
        ens->count=clip->sides();
        ens->nativeMask=clip->nativeMask;
        ens->primaryClip=clip;
        ens->duration=clip->duration();
        const bool own=wuwa_live_dance::player.keepStagePlacement.load();
        ens->members[0]={clip,0,0,0,i,clip->lead,1,own};
        if(clip->sides()==2)ens->members[1]={clip,1,0,0,j,clip->reply,2,own};
        return play_mmd_ensemble(std::move(ens),lens);
    }
    void play_pair(int i,int j,int action){
        if(hand){
            queued=action;hand=3;
            publish(lead);
            return;
        }
        if(i<0||i>=max_actors||j<0||j>=max_actors||i==j||!actors[i].visible||!actors[j].visible)return;
        castCount=0;castSlots.fill(-1);
        lead=i;reply=j;kind=action;hand=1;
        pair_error.clear();
        publish(i);publish(j);
    }
    bool place_pair(float distance){
        auto& a=actors[lead];
        auto& b=actors[reply];
        if(kind==Duet){
            auto ens=wuwa_live_dance::player.ensemble.load();
            if(ens&&ens->count>0){
                for(int k=0;k<ens->count;++k){
                    const int s=ens->members[k].stageSlot;
                    if(s<0||s>=max_actors||actors[s].model!=ens->members[k].model)return false;
                }
                // Keep all actor placements intact. Reply and ensemble roots transform into their group stages.
                for(int k=1;k<ens->count;++k){
                    ++actors[ens->members[k].stageSlot].placement;
                    publish(ens->members[k].stageSlot);
                }
                if(ens->count==1){++b.placement;publish(reply);}
                return true;
            }
            auto clip=wuwa_live_dance::player.active.load();
            if(!clip||a.model!=clip->lead||(lead==reply?clip->sides()!=1:b.model!=clip->reply))return false;
            // Keep both actor placements intact. The reply root is transformed into the lead stage.
            ++b.placement;publish(reply);return true;
        }
        const float angle=(a.yaw+(kind==Hands?90.f:0.f))*wuwa_live_pose::radians;
        if(kind==Piggyback)distance=-distance;
        const float x=a.side+distance*std::sin(angle),y=a.forward+distance*std::cos(angle);
        if(std::abs(x)>extent||std::abs(y)>extent)return false;
        b.side=x;b.forward=y;b.height=a.height;b.yaw=wrap_degrees(a.yaw+facing(kind));
        ++b.placement;publish(reply);
        return true;
    }
    int origin=0;
    int occupied() const {
        int mask=0;
        for(int i=0;i<max_actors;++i)if(actors[i].model>=0)mask|=1<<i;
        return mask;
    }
    // Apply one rigid transform to the selection. Limit the group, not each member.
    void transform(int mask,float dx,float dy,float dz,float degrees){
        float x=0,y=0,count=0;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            x+=actors[i].side;y+=actors[i].forward;count+=1;
        }
        if(!count)return;
        x/=count;y/=count;
        const float rad=degrees*.01745329252f,c=std::cos(rad),s=std::sin(rad);
        float left=-10000,right=10000,back=-10000,front=10000;
        std::array<float,max_actors> side{},forward{};
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            const auto& a=actors[i];
            side[i]=a.side+(a.side-x)*(c-1)+(a.forward-y)*s;
            forward[i]=a.forward+(a.forward-y)*(c-1)-(a.side-x)*s;
            left=std::max(left,-extent-side[i]);right=std::min(right,extent-side[i]);
            back=std::max(back,-extent-forward[i]);front=std::min(front,extent-forward[i]);
            dz=std::clamp(dz,-elevation-a.height,elevation-a.height);
        }
        if(left>right || back>front)return;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            auto& a=actors[i];
            a.side=side[i]+std::clamp(dx,left,right);
            a.forward=forward[i]+std::clamp(dy,back,front);
            a.height+=dz;
            if(degrees!=0)a.yaw=wrap_degrees(a.yaw+degrees);
        }
    }
    void arrange(int mask,int preset){
        int n=0;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i))++n;
        int j=0;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            auto& a=actors[i];
            const float offset=float(j)-.5f*float(n-1);
            if(preset==0){
                a.side=offset*95;a.forward=210;a.yaw=180;
            }else if(preset==1){
                const float angle=offset*32.f;
                a.side=235*std::sin(angle*.01745329252f);
                a.forward=235*std::cos(angle*.01745329252f);
                a.yaw=wrap_degrees(angle+180);
            }else{
                const float angle=360.f*float(j)/float(n)-90.f;
                a.side=95*std::sin(angle*.01745329252f);
                a.forward=210+95*std::cos(angle*.01745329252f);
                a.yaw=wrap_degrees(angle+180);
            }
            ++j;
        }
    }
    void apply_positions(const ActorStage& edited){
        for(int i=0;i<max_actors;++i){
            auto& a=actors[i];
            const auto& b=edited.actors[i];
            if(a.model<0 || a.revision!=b.revision)continue;
            if(a.side==b.side && a.forward==b.forward && a.height==b.height && a.yaw==b.yaw)continue;
            a.side=b.side;a.forward=b.forward;a.height=b.height;a.yaw=b.yaw;
            ++a.placement;
            publish(i);
        }
    }
    bool active() const {
        return std::any_of(actors.begin(),actors.end(),[](const Actor& a){return a.model>=0;});
    }
    static std::string face_command(const Actor& actor){
        if(!actor.offsets.expressive())return {};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<"M|1000|100|1|";
        bool comma=false;
        for(size_t k=0;k<actor.offsets.face.size();++k){
            const float value=actor.offsets.face[k];
            if(value==0)continue;
            if(comma)out<<',';
            out<<wuwa_live_pose::expressions[k]<<'='<<std::max(value,0.f);
            comma=true;
        }
        return out.str();
    }
    // Recreate actors without recycling session IDs from a suspended cast.
    void resume_cast(const ActorStage& saved){
        for(int i=0;i<max_actors;++i){
            const auto& previous=saved.actors[i];
            if(!owns_model(previous.model))continue;
            assign(i,previous.model);
            auto& a=actors[i];
            a.side=previous.side;a.forward=previous.forward;a.height=previous.height;a.yaw=previous.yaw;
            a.rate=previous.rate;a.offsets=previous.offsets;a.action=previous.action;
            if(previous.held||previous.position>0)seek_pose(i,previous.position,0);
            a.held=previous.held;
            publish(i);
        }
    }
    void publish(int i){
        auto& a=actors[i];
        ++a.revision;
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text<<"Actor\n"<<origin<<'\n'<<(a.model<0?0:a.session);
        if(a.model>=0){
            const auto& r=roles[a.model];
            text<<'\n'<<r.id<<'\n'<<r.mesh<<'\n'<<(is_native_slot(i)?"@Studio37":r.graph)<<'\n'<<studio_command(r,involved(i)?nullptr:wuwa_live_catalog::catalog.find_by_id(a.action))<<'\n'<<r.idle
                <<'\n'<<a.side<<'\n'<<a.forward<<'\n'<<a.height<<'\n'<<a.yaw<<'\n'<<a.placement
                <<'\n'<<a.held<<'\n'<<a.seek<<'\n'<<a.target<<'\n'<<a.step<<'\n'<<a.rate<<'\n'<<(a.editing()?1:a.needs_rig()?2:0);
            if(i==lead||a.face_effects||a.offsets.tongue[0])text<<'\n'<<a.face_effects<<'\n'<<a.trail_length<<'\n'<<a.trail_motion;
            if(i==lead||a.offsets.tongue[0])for(int v:a.offsets.tongue)text<<'\n'<<v;
            if(i==lead&&hand){
                text<<'\n'<<hand<<'\n'<<kind<<'\n'<<lead+3<<'\n'<<reply+3<<'\n'<<(kind==Duet?wuwa_live_dance::player.tempo.load():tempo);
                if(kind==Duet&&castCount>2){
                    text<<'\n';
                    for(int k=0;k<castCount;++k){
                        if(k)text<<',';
                        text<<(castSlots[k]+3);
                    }
                }
            }
        }
        a.wire=text.str();
        a.expression=face_command(a);
    }
    void assign(int i,int model){
        if(i<0||i>=max_actors)return;
        if(model>=0&&!owns_model(model))return;
        if(involved(i))finish_pair();
        auto& a=actors[i];
        if(model>=0 && !active())++origin;
        if(a.model<0){
            constexpr float offsets[]{-60,60,-180,180,-300,300};
            a.side=offsets[i];a.forward=210;a.height=0;a.yaw=180;
        }
        a.action.clear();
        a.rate=1;
        a.applied=0;a.rig_failed=false;a.preview=false;a.offsets={};a.face_effects=0;a.trail_length=100;a.trail_motion=false;
        a.position=a.length=a.target=0;
        a.held=false;
        a.seek=a.step=0;
        a.model=model;
        ++a.session;
        a.visible=false;
        a.error.clear();
        publish(i);
    }
    void clear(){
        for(int i=0;i<int(actors.size());++i)if(actors[i].model>=0)assign(i,-1);
    }
    // Store catalog identities and local coordinates, never playback handles or sessions.
    std::string capture(int focus) const {
        const int mask=focus<0?occupied():occupied()&(1<<focus);
        if(!mask)return {};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        bool advanced=false,translated=false,extended=false,effects=false,trail=false,oral=false,fine=false;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            const auto& a=actors[i];
            oral|=a.offsets.tongue[0]!=0;
            fine|=a.offsets.tongue[2]||a.offsets.tongue[3]||a.offsets.tongue[4];
            effects|=a.face_effects!=0;
            trail|=(a.face_effects&4)&&(a.trail_length!=100||a.trail_motion);
            for(size_t k=0;k<a.offsets.face.size();++k){
                float v=a.offsets.face[k];
                if(v!=0&&(!a.held||k>=24||v<0||v>1))extended=true;
            }
            if(a.held&&(wuwa_live_pose::adjusted(a.offsets.pelvis)||a.offsets.skirt.x>0||a.offsets.skirt.y>0))translated=true;
            if(a.held&&(a.offsets.used||a.offsets.expressive()))advanced=true;
        }
        trail|=oral;
        effects|=trail;
        extended|=effects;
        translated|=extended;
        advanced|=translated;
        out<<std::setprecision(9)<<(fine?(focus<0?"Stage9 ":"Pose9 "):oral?(focus<0?"Stage8 ":"Pose8 "):trail?(focus<0?"Stage7 ":"Pose7 "):effects?(focus<0?"Stage6 ":"Pose6 "):extended?(focus<0?"Stage5 ":"Pose5 "):translated?(focus<0?"Stage4 ":"Pose4 "):advanced?(focus<0?"Stage3 ":"Pose3 "):(focus<0?"Stage2 ":"Pose2 "))<<mask;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            const auto& a=actors[i];
            if(!a.visible || a.length<=0)return {};
            const auto& r=roles[a.model];
            out<<'\n'<<r.id<<' '<<std::quoted(r.mesh)<<' '<<std::quoted(a.action)<<' '<<a.position
               <<' '<<a.side<<' '<<a.forward<<' '<<a.height<<' '<<a.yaw<<' '<<a.rate;
            if(effects)out<<' '<<a.face_effects;
            if(trail)out<<' '<<a.trail_length<<' '<<a.trail_motion;
            if(oral)for(int j=0;j<(fine?5:2);++j)out<<' '<<a.offsets.tongue[j];
            if(!a.held&&!extended){out<<(translated?" 0 0 0 0 0 0 0 0":advanced?" 0 0 0":" 0");continue;}
            const wuwa_live_pose::JointOffsets empty{};
            const auto& edits=a.held?a.offsets:empty;
            out<<' '<<std::count_if(edits.begin(),edits.end(),wuwa_live_pose::adjusted);
            for(size_t j=0;j<edits.size();++j){
                const auto v=edits[j];
                if(wuwa_live_pose::adjusted(v))out<<' '<<j<<' '<<v.x<<' '<<v.y<<' '<<v.z;
            }
            if(advanced){
                if(translated){
                    const auto p=edits.pelvis;
                    out<<' '<<p.x<<' '<<p.y<<' '<<p.z<<' '<<edits.skirt.x<<' '<<edits.skirt.y;
                }
                out<<' '<<edits.used;
                for(int k=0;k<edits.used;++k){
                    const auto& v=edits.changes[k];
                    const auto& rig=wuwa_live_pose::detail_rigs[a.model];
                    for(int j=rig.start;j<rig.end;++j)if(wuwa_live_pose::details[j].index==v.index){
                        out<<' '<<wuwa_live_pose::details[j].name;
                        break;
                    }
                    out<<' '<<v.rotation.x<<' '<<v.rotation.y<<' '<<v.rotation.z<<' '<<v.shift.x<<' '<<v.shift.y<<' '<<v.shift.z;
                }
                out<<' '<<std::count_if(a.offsets.face.begin(),a.offsets.face.end(),[](float v){return v!=0;});
                for(size_t k=0;k<a.offsets.face.size();++k)if(a.offsets.face[k]!=0)out<<' '<<k<<' '<<a.offsets.face[k];
            }
        }
        return out.str();
    }
    bool restore(const std::string& text,int focus){
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        std::string type;
        int mask=0;
        if(!(in>>type>>mask)||mask<1||mask>=(1<<max_actors))return false;
        const bool fine=type=="Pose9"||type=="Stage9";
        const bool oral=fine||type=="Pose8"||type=="Stage8";
        const bool trail=oral||type=="Pose7"||type=="Stage7";
        const bool effects=trail||type=="Pose6"||type=="Stage6";
        const bool extended=effects||type=="Pose5"||type=="Stage5";
        const bool translated=extended||type=="Pose4"||type=="Stage4";
        const bool advanced=translated||type=="Pose3"||type=="Stage3";
        const bool one=type=="Pose1" || type=="Pose2" || type=="Pose3" || type=="Pose4" || type=="Pose5" || type=="Pose6" || type=="Pose7" || type=="Pose8" || type=="Pose9";
        const bool joints=advanced||type=="Pose2" || type=="Stage2";
        if(one?(focus<0||focus>=max_actors||(mask&(mask-1))!=0):type!="Stage1" && type!="Stage2" && !advanced)return false;
        auto draft=*this;
        for(int i=0;i<max_actors;++i)if(mask&(1<<i)){
            int id=0;
            std::string mesh,action;
            float time,x,y,z,yaw,rate;
            if(!(in>>id>>std::quoted(mesh)>>std::quoted(action)>>time>>x>>y>>z>>yaw>>rate)
                ||!(time>=0&&time<86400&&std::abs(x)<=extent&&std::abs(y)<=extent&&std::abs(z)<=elevation
                     &&std::abs(yaw)<=180&&(rate==1||rate==.5f||rate==.25f)))return false;
            int model=-1;
            for(int k=0;k<int(std::size(roles));++k)
                if(roles[k].id==id && roles[k].mesh==mesh){model=k;break;}
            if(!owns_model(model))return false;
            const int dest=one?focus:i;
            auto& a=draft.actors[dest];
            if(one && a.model>=0){
                if(roles[a.model].id!=id)return false;
                model=a.model;
                x=a.side;y=a.forward;z=a.height;yaw=a.yaw;
            }
            if(!action.empty()){
                const auto* entry=wuwa_live_catalog::catalog.find_by_id(action);
                using Kind=wuwa_live_catalog::EntryKind;
                if(!entry || (entry->kind!=Kind::daily && entry->kind!=Kind::story)
                    || studio_command(roles[model],entry).empty())return false;
            }
            draft.assign(dest,model);
            if(effects&&(!(in>>a.face_effects)||a.face_effects<0||a.face_effects>7||(a.face_effects&&model==23)))return false;
            if(trail&&(!(in>>a.trail_length>>a.trail_motion)||a.trail_length<5||a.trail_length>100))return false;
            if(oral){
                auto& t=a.offsets.tongue;
                if(!(in>>t[0]>>t[1])||t[0]<0||t[0]>100||t[1]<-100||t[1]>100||
                   (!t[0]&&t[1])||(t[0]&&(model==23||model>=74)))return false;
                if(fine)for(int j=2;j<5;++j)if(!(in>>t[j])||t[j]<-100||t[j]>100||(!t[0]&&t[j]))return false;
            }
            a.action=action;a.side=x;a.forward=y;a.height=z;a.yaw=yaw;a.rate=rate;
            if(joints){
                size_t count=0;
                if(!(in>>count)||count>a.offsets.size())return false;
                for(size_t n=0;n<count;++n){
                    size_t index=0;
                    wuwa_live_pose::V3 v;
                    if(!(in>>index>>v.x>>v.y>>v.z)||index>=a.offsets.size()||
                        !wuwa_live_pose::finite(v)||std::abs(v.x)>180||std::abs(v.y)>180||std::abs(v.z)>180||
                        !wuwa_live_pose::adjusted(v)||wuwa_live_pose::adjusted(a.offsets[index]))return false;
                    a.offsets[index]=v;
                }
            }
            if(advanced){
                if(mesh!=roles[model].mesh)return false;
                auto& offsets=a.offsets;
                const auto& rig=wuwa_live_pose::detail_rigs[model];
                offsets.model=model;
                if(translated){
                    auto& p=offsets.pelvis;
                    if(!(in>>p.x>>p.y>>p.z)||!wuwa_live_pose::finite(p)||
                        std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})>120.f)return false;
                    auto& skirt=offsets.skirt;
                    if(!(in>>skirt.x>>skirt.y)||!(skirt.x>=0&&skirt.x<=1&&skirt.y>=0&&skirt.y<=1))return false;
                    if((skirt.x>0||skirt.y>0)&&!wuwa_live_pose::skirt_supported(model))return false;
                }
                int count;
                if(!(in>>count)||count<0||count>int(offsets.changes.size()))return false;
                for(int k=0;k<count;++k){
                    std::string name;
                    wuwa_live_pose::V3 r,t;
                    if(!(in>>name>>r.x>>r.y>>r.z>>t.x>>t.y>>t.z))return false;
                    if(!wuwa_live_pose::finite(r)||!wuwa_live_pose::finite(t)||
                       std::max({std::abs(r.x),std::abs(r.y),std::abs(r.z)})>180||
                       std::max({std::abs(t.x),std::abs(t.y),std::abs(t.z)})>10)return false;
                    int j=rig.start;
                    while(j<rig.end&&name!=wuwa_live_pose::details[j].name)++j;
                    if(j==rig.end)return false;
                    int bone=wuwa_live_pose::details[j].index;
                    if(offsets.find(bone)>=0)return false;
                    offsets.changes[offsets.used++]={bone,r,t};
                }
                if(!(in>>count)||count<0||count>int(offsets.face.size()))return false;
                for(int k=0;k<count;++k){
                    size_t index;float value;
                    if(!(in>>index>>value)||index>=offsets.face.size()||(!extended&&index>=24)||!wuwa_live_preview::shapes[model][index].count||
                        !(extended?(value==-1||(value>0&&value<=1.35f)):(value>0&&value<=1))||offsets.face[index]!=0)return false;
                    offsets.face[index]=value;
                }
            }
            draft.seek_pose(dest,time,0);
        }
        if(!(in>>std::ws).eof())return false;
        if(!one)for(int i=0;i<max_actors;++i)if(!(mask&(1<<i)) && draft.actors[i].model>=0)draft.assign(i,-1);
        *this=std::move(draft);
        return true;
    }
    void set_motion(int i,const std::string& id){
        auto& a=actors[i];
        if(a.action==id)return;
        a.action=id;
        const auto face=a.offsets.face;
        const auto tongue=a.offsets.tongue;
        a.offsets={};a.offsets.face=face;a.offsets.tongue=tongue;a.applied=0;a.rig_failed=false;a.preview=false;
        a.error.clear();
        a.position=a.length=0;
        a.held=false;
        a.visible=false;
        publish(i);
    }
    void seek_pose(int i,float time,int step){
        auto& a=actors[i];
        a.held=true;
        a.position=a.target=time;
        a.step=step;
        ++a.seek;
        publish(i);
    }
    int poll(int i,int revision,int session,int state,float position,float length,char* config,char* face,const char* reason){
        auto& a=actors[i];
        const bool graphLost=state<0&&involved(i)&&revision==a.revision&&session==a.session;
        if(nativeCast&&hand&&kind==Duet&&(graphLost||
           wuwa_live_session::coordinator.state()==wuwa_live_session::Phase::Idle)){
            wuwa_live_session::coordinator.end();
            // A failed graph load leaves a null StudioActor with the old session ID.
            if(graphLost)++a.session;
            nativeCast=0;
            pair_error="Native session ended; using local playback";
            if(castCount>0){
                for(int k=0;k<castCount;++k)if(castSlots[k]>=0&&castSlots[k]<max_actors)publish(castSlots[k]);
            }else{
                publish(lead);
                if(reply!=lead)publish(reply);
            }
        }
        if(revision==a.revision && a.model>=0 && session==a.session){
            if(state<0){
                const bool rejected=reason && std::string_view(reason)=="STUDIO_INVALID_CLIP" && !a.action.empty();
                assign(i,rejected?a.model:-1);
                a.error=reason?reason:"";
            }else{
                a.visible=(state&1)!=0;
                if(a.visible && length>0 && position>=0){
                    a.position=position;
                    a.length=length;
                }
            }
        }
        if(i==lead&&hand&&session==a.session&&revision==a.revision&&reason){
            const std::string_view status(reason);
            if(status=="HAND_DONE"&&queued>=0){
                if(kind==Duet){
                    wuwa_live_dance::player.stop();
                    nativeCast=false;
                    const int prevN=castCount;
                    const auto prevSlots=castSlots;
                    castCount=0;castSlots.fill(-1);
                    for(int k=0;k<prevN;++k)if(prevSlots[k]>=0&&prevSlots[k]<max_actors&&prevSlots[k]!=i)publish(prevSlots[k]);
                    if(reply!=lead&&reply>=0&&reply<max_actors&&(prevN==0||!std::any_of(prevSlots.begin(),prevSlots.begin()+prevN,[this](int s){return s==reply;})))publish(reply);
                }
                kind=queued;queued=-1;hand=1;publish(i);
            }else if(status=="HAND_DONE"||status=="HAND_LOST"||status=="HAND_RANGE"||status=="PAIR_UNAVAILABLE"){
                if(status!="HAND_DONE")pair_error=reason;
                finish_pair();
            }
        }
        if(revision==a.revision)return revision;
        std::memcpy(config,a.wire.c_str(),a.wire.size()+1);
        std::memcpy(face,a.expression.c_str(),a.expression.size()+1);
        return a.revision;
    }
};

struct OriginGuide {
    int origin{};
    float x{},y{},ahead_x{},ahead_y{};
    uint64_t tick{};
    float right_x{},right_y{},up_x{},up_y{};
};
struct Desk {
    std::atomic<int> guide_origin{};
    OriginGuide guide;
    ActorStage stage;
    std::mutex mutex;
    Scene scene;
    int revision=1,session=0;
    bool enabled=false,visible=false,away=false,moving=false;
    float primary_length=0, guest_length=0;
    std::string status, wire;
    std::array<SlotRuntime, max_guests> slots{};
    wuwa_live_pose::PoseFiles files,captures;
    Desk(){
        int default0=0, default1=1, default2=2;
        for(int i=0;i<int(std::size(roles));++i)if(roles[i].id==1311){default0=i;break;}
        default1=(default0+1)%int(std::size(roles));
        default2=(default0+2)%int(std::size(roles));
        scene.model=default0;
        scene.extra[0].model=default1;
        scene.extra[0].side=-110.f;
        scene.extra[1].model=default2;
        scene.extra[1].side=0.f;
        scene.extra[1].forward=135.f;
        scene.extra[1].yaw=180.f;
    }

    static int canonical_role_id(int id) noexcept {
        if(id==1406||id==1501||id==1605)return 1309;
        if(id==1408||id==1502||id==1604)return 1310;
        return id;
    }
    static std::string canonical_mesh_leaf(std::string_view path){
        const auto dot=path.rfind('.');
        const auto slash=path.rfind('/');
        const size_t start=(dot!=std::string_view::npos&&(slash==std::string_view::npos||dot>slash))
            ?dot+1:(slash!=std::string_view::npos?slash+1:0);
        std::string leaf(path.substr(start));
        for(char& ch:leaf)if(ch>='A'&&ch<='Z')ch=char(ch-'A'+'a');
        if(leaf.size()>5&&leaf.ends_with("_body"))leaf.resize(leaf.size()-5);
        else if(leaf.size()>2&&leaf.ends_with("_1"))leaf.resize(leaf.size()-2);
        return leaf;
    }

    // Called under the desk lock. Revoke existing actors before the next pose update.
    void refresh_roster(std::string_view data){
        std::array<bool,std::size(roles)> allowed{};
        while(!data.empty()){
            const auto end=data.find('\n');
            const auto row=data.substr(0,end);
            const auto tab=row.find('\t');
            if(tab!=std::string_view::npos){
                int rowId=0;
                const auto idStr=row.substr(0,tab);
                bool okId=!idStr.empty();
                for(char c:idStr){
                    if(c<'0'||c>'9'){okId=false;break;}
                    rowId=rowId*10+(c-'0');
                }
                if(okId){
                    const int cid=canonical_role_id(rowId);
                    const auto leaf=canonical_mesh_leaf(row.substr(tab+1));
                    if(!leaf.empty()){
                        for(size_t i=0;i<std::size(roles);++i){
                            const auto& role=roles[i];
                            if(canonical_role_id(role.id)==cid&&canonical_mesh_leaf(role.mesh)==leaf)allowed[i]=true;
                        }
                    }
                }
            }
            if(end==std::string_view::npos)break;
            data.remove_prefix(end+1);
        }
        int first=-1;
        for(int i=0;i<int(allowed.size());++i){
            owned_models[i].store(allowed[i]);
            if(first<0&&allowed[i])first=i;
        }
        for(int i=0;i<int(stage.actors.size());++i)
            if(stage.actors[i].model>=0&&!owns_model(stage.actors[i].model))stage.assign(i,-1);
        bool reset=false;
        for(int i=0;i<max_guests;++i){
            if(owns_model(scene.slot_model(i)))continue;
            if(scene.slot_active(i))reset=true;
            if(first>=0)scene.change_partner_slot(i,first);
        }
        if(reset){
            enabled=false;
            update(true);
        }
    }

    std::string build_slot_wire(int slot) const {
        const auto& r = roles[scene.slot_model(slot)];
        const auto& g = scene.slot_track(slot);
        auto* entry = wuwa_live_catalog::catalog.find_by_id(g.action);
        auto command = studio_command(r,entry);
        auto* main = wuwa_live_catalog::catalog.find_by_id(scene.main.action);
        const bool slot_on = enabled && scene.slot_active(slot) && owns_model(scene.slot_model(slot));
        const int sid = slot_on ? (slot == 0 ? session : slots[slot].session) : 0;
        const bool mirror_on = scene.mirror && !g.action.empty() && g.action == scene.main.action;
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << sid << '\n' << r.id << '\n' << r.mesh << '\n' << r.graph << '\n' << command << '\n'
            << scene.slot_side(slot) << '\n' << scene.slot_forward(slot) << '\n' << scene.slot_height(slot) << '\n'
            << scene.slot_yaw(slot) << '\n' << scene.slot_snap(slot) << '\n'
            << g.rate << '\n' << g.paused << '\n' << g.seek << '\n' << g.time << '\n'
            << scene.main.seek << '\n' << scene.main.time << '\n' << scene.main.paused << '\n'
            << (main ? main->asset_path : "") << '\n' << (main ? main->loop_clip_path : "") << '\n'
            << r.idle << '\n' << g.step << '\n' << scene.main.step << '\n'
            << 0 << '\n' << mirror_on << '\n' << scene.delay << '\n' << scene.cue << '\n'
            << scene.transport << '\n' << scene.hand << '\n' << scene.slot_placement(slot) << '\n'
            << (scene.hand ? scene.kind : 0) << '\n' << (!entry) << '\n'
            << scene.pair_a << '\n' << scene.pair_b << '\n'
            << slots[slot].pair_distance << '\n' << facing(scene.kind);
        return out.str();
    }

    void publish_live_pose(int slot, int expected_session, int placement, LivePose pose) {
        if (slot<0 || slot>=max_guests || !enabled || !scene.slot_active(slot)) return;
        auto& rt=slots[slot];
        if (expected_session==rt.session && placement==rt.placement) rt.live=pose;
    }

    void space_pair(float distance, Interaction kind) {
        scene.normalize_pair();
        const bool both_guests=scene.pair_a>=0 && scene.pair_b>=0;
        if (both_guests) {
            const auto& a=slots[scene.pair_a];
            if (a.away && a.live.valid) {
                scene.slot_side(scene.pair_a)=a.live.side;
                scene.slot_forward(scene.pair_a)=a.live.forward;
                scene.slot_yaw(scene.pair_a)=a.live.yaw;
            }
        }
        const int moved=scene.apply_pair_spacing(distance,kind);
        if (both_guests) {
            const auto& a=slots[scene.pair_a];
            if (a.live.valid) scene.slot_height(moved)=a.live.height;
            scene.slot_snap(moved)=false;
        }
        update_slot(moved,false,both_guests?distance:0.f);
    }

    void update_slot(int slot, bool restart = false, float pair_distance = 0.f) {
        if (slot < 0 || slot >= max_guests) return;
        scene.normalize_pair();
        if (!enabled) scene.hand = 0;
        auto& rt=slots[slot];
        if (restart || rt.placement!=scene.slot_placement(slot) || !enabled || !scene.slot_active(slot)) {
            rt.placement=scene.slot_placement(slot);
            rt.live={};
            rt.away=false;
            rt.pair_distance=pair_distance;
            if (slot==0) away=false;
        }
        if (slot == 0) {
            if (restart) { away = moving = false; ++session; visible = false; guest_length = 0; status.clear(); }
            ++revision;
            wire = build_slot_wire(0);
            slots[0].revision = revision;
            slots[0].session = session;
            slots[0].visible = visible;
            slots[0].away = away;
            slots[0].length = guest_length;
            slots[0].status = status;
            slots[0].wire = wire;
        } else {
            if (restart) { rt.away = false; ++rt.session; rt.visible = false; rt.length = 0; rt.status.clear(); }
            ++rt.revision;
            rt.wire = build_slot_wire(slot);
        }
    }

    void update(bool restart = false) {
        scene.normalize_pair();
        if (!enabled) scene.hand = 0;
        update_slot(0, restart);
        for (int i = 1; i < max_guests; ++i) {
            const bool should_restart = restart && (enabled ? scene.slot_active(i) : slots[i].session > 0);
            update_slot(i, should_restart);
        }
    }

    void add_guest(int slot, int model_idx = -1) {
        if (slot <= 0 || slot >= max_guests) return;
        auto& eg = scene.extra[slot - 1];
        if (model_idx >= 0 && model_idx < int(std::size(roles))) eg.model = model_idx;
        if (!eg.active) {
            eg.active = true;
            eg.track = {};
            // Place nicely to the left or front so it never spawns directly on top of slot 0.
            if (slot == 1) { eg.side = -110.f; eg.forward = 0.f; eg.height = 0.f; eg.yaw = 0.f; }
            else { eg.side = 0.f; eg.forward = 135.f; eg.height = 0.f; eg.yaw = 180.f; }
            eg.snap = true;
            ++eg.placement;
        }
        if (slots[slot].session == 0) slots[slot].session = 1;
        update_slot(slot, true);
    }

    void remove_guest(int slot) {
        if (slot <= 0 || slot >= max_guests) return;
        if (scene.pair_a == slot || scene.pair_b == slot) scene.hand = 0;
        scene.extra[slot - 1].active = false;
        scene.extra[slot - 1].track = {};
        scene.normalize_pair();
        update_slot(slot, true);
        update_slot(0, false); // keep pair_a/pair_b in slot 0 wire in sync
    }
};
inline Desk desk;
} // namespace wuwa_live_duo
