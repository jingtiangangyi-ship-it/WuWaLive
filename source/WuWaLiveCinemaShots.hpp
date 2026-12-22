#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>

namespace wuwa_live_shots {
using Vec = std::array<float, 3>;
inline uint64_t clock_us() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
inline bool intentional_mouse_look(int64_t x,int64_t y) {
    return std::abs(x)+std::abs(y)>8;
}
inline float smootherstep(float p) {
    p=std::clamp(p,0.0f,1.0f);
    return p*p*p*(p*(p*6-15)+10);
}
inline constexpr float letterbox_aspect = 2.05f;
inline float letterbox_height(float width,float height,float progress) {
    return std::max(0.0f,(height-width/letterbox_aspect)*.5f)*progress;
}
inline float distance(const Vec& a,const Vec& b) {
    return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2]);
}
enum class Size { close_up, medium, full };
struct Shot {
    Size size;
    float yaw_from,yaw_to,distance_from,distance_to,height_from,height_to,focus_height_from,focus_height_to;
    float composition,fov,fstop,seconds,rack_focus_cm;
};
inline constexpr std::array<Shot,30> shots{{
    // Classic portraits, full shots and tilt-up racks.
    {Size::close_up, 22, 36, 1.32f, 1.22f, .90f, .95f, .82f, .82f,  .06f, 38,  .90f,  8.5f, 0.0f},
    {Size::close_up,-28,-12, 1.52f, 1.26f, .88f, .94f, .81f, .81f, -.06f, 38,  .85f,  9.0f, 0.0f},
    {Size::close_up, 62, 44, 1.38f, 1.28f, .72f, .80f, .83f, .83f, -.16f, 37,  .85f,  8.5f, 0.0f},
    {Size::medium,  -22, -4, 1.72f, 1.58f, .80f, .88f, .74f, .74f, -.08f, 40, 1.00f,  9.0f, 0.0f},
    {Size::medium,  -52,-34, 1.76f, 1.62f, .84f, .90f, .76f, .76f,  .20f, 40,  .95f,  9.0f, 0.0f},
    {Size::medium,   14, -8, 1.65f, 1.55f, .56f, .68f, .74f, .74f,  .05f, 41, 1.00f,  9.5f, 0.0f},
    {Size::medium,  -26,-44, 1.78f, 1.66f,1.24f,1.30f, .76f, .76f, -.14f, 41, 1.05f,  9.0f, 0.0f},
    {Size::full,     18,  4, 2.02f, 1.92f, .44f, .62f, .66f, .66f,  .06f, 44, 1.15f,  9.5f, 0.0f},
    {Size::full,     34, 50, 2.05f, 1.88f, .80f, .90f, .70f, .70f, -.18f, 43, 1.15f,  9.0f, 0.0f},
    {Size::full,    -58, 57, 1.92f, 1.92f, .82f, .90f, .73f, .73f,  .00f, 42, 1.10f, 11.0f, 0.0f},
    {Size::close_up, 28, 14, 2.35f, 1.46f, .44f, .90f, .44f, .82f,  .06f, 39,  .90f,  9.5f, 35.0f},
    {Size::medium,  -38,-18, 2.40f, 1.62f, .36f, .86f, .38f, .78f,  .12f, 40,  .95f, 10.0f, 35.0f},
    // Eye-level push, left and right profiles, low and high portraits.
    {Size::close_up,  6,  2, 1.72f, 1.53f,1.04f,1.01f, .93f, .96f,  .03f, 30,  .82f,  8.3f, 0.0f},
    {Size::close_up,-46,-63, 1.44f, 1.36f, .98f,1.00f, .90f, .91f,  .13f, 33,  .84f,  8.6f, 0.0f},
    {Size::close_up, 62, 43, 1.29f, 1.40f,1.04f, .98f, .90f, .88f, -.14f, 34,  .86f,  8.1f, 0.0f},
    {Size::close_up,-14,-31, 1.70f, 1.60f, .73f, .86f, .88f, .93f, -.07f, 28,  .80f,  7.8f, 0.0f},
    {Size::close_up, 17, 29, 1.37f, 1.25f,1.27f,1.19f, .85f, .95f,  .09f, 36,  .92f,  8.7f, 0.0f},
    // High portrait track, low diagonal push and right-side negative space.
    {Size::medium,   28, 43, 1.73f, 1.62f,1.43f,1.30f, .77f, .82f, -.10f, 37, 1.02f,  8.8f, 0.0f},
    {Size::medium,  -66,-47, 1.84f, 1.54f, .49f, .77f, .69f, .81f,  .09f, 38,  .98f,  9.3f, 0.0f},
    {Size::medium,   39, 53, 1.65f, 1.80f, .93f,1.04f, .74f, .77f, -.30f, 36,  .96f,  8.5f, 0.0f},
    // Rear three-quarter reveals in both directions, with distinct tracks and elevations.
    {Size::medium,  122, 37, 1.84f, 1.56f,1.06f, .93f, .73f, .82f, -.12f, 38,  .99f,  9.6f, 0.0f},
    {Size::medium, -122,-37, 1.84f, 1.56f,1.06f, .93f, .73f, .82f,  .12f, 38,  .99f,  9.6f, 0.0f},
    {Size::full,    132, 51, 2.23f, 1.95f, .69f, .90f, .60f, .73f, -.12f, 46, 1.14f, 10.4f, 0.0f},
    {Size::full,   -132,-51, 2.23f, 1.95f, .69f, .90f, .60f, .73f,  .12f, 46, 1.14f, 10.4f, 0.0f},
    {Size::full,    138, 54, 2.18f, 2.40f,1.52f,1.09f, .67f, .73f,  .08f, 48, 1.20f, 10.5f, 0.0f},
    // Wide orbit, low hero rise and descending crane pull-back.
    {Size::full,    -68, 82, 2.20f, 2.20f, .99f,1.08f, .70f, .70f,  .00f, 46, 1.16f, 11.0f, 0.0f},
    {Size::full,    -48,-18, 2.25f, 1.98f, .28f, .62f, .60f, .74f,  .08f, 44, 1.11f, 10.0f, 0.0f},
    {Size::full,    -57,-24, 2.08f, 2.65f,1.65f, .99f, .65f, .69f, -.09f, 52, 1.22f, 10.8f, 0.0f},
    // Skirt-to-eyes tilt and a long-lens push with a deep-to-face rack.
    {Size::full,    -24,-43, 2.22f, 2.05f, .38f, .50f, .38f, .94f,  .10f, 50, 1.07f,  9.8f, 42.0f},
    {Size::close_up,-34,-20, 1.62f, 1.34f, .98f,1.04f, .90f, .94f, -.08f, 34,  .87f,  9.3f, 40.0f}
}};
enum class Quadrant { left_front, right_front, rear };
inline constexpr Quadrant quadrant(const Shot& shot) {
    if(shot.yaw_from<=-90||shot.yaw_from>=90)return Quadrant::rear;
    return shot.yaw_to<0?Quadrant::left_front:Quadrant::right_front;
}
struct Pose { Vec position{},rotation{}; float fov{}; };
struct Subject { Vec root{},head{}; float yaw{}; };
struct Landmarks {
    // Pelvis, neck, left/right upper arm, elbow and wrist, knees, feet,
    // index fingertips, six hair samples and six held-object samples.
    std::array<Vec,26> points{};
    unsigned mask{};
    bool has(size_t i) const {return (mask & (1u<<i))!=0;}
};
struct Frame {
    uint64_t now{}, owner{}, activity{};
    bool eligible{}, active_input{};
    int delay_seconds{15};
    Pose shoulder;
    Subject subject;
    uint64_t look_activity{};
    bool active_look{};
    Landmarks landmarks{};
};
struct Output {
    Pose pose;
    float letterbox{}, cut_fade{}, distance{}, fstop{}, blur_amount{}, blur_radius{};
    int shot{-1};
    unsigned decisions{};
    float vignette{},bloom{};
    bool override_view{}, hide_hud{}, dof{};
};
struct Framing { Pose pose; Vec focus; };
inline constexpr float radians=std::numbers::pi_v<float>/180;
inline float face_depth(const Pose& pose,const Vec& head) {
    const float pitch=pose.rotation[0]*radians,yaw=pose.rotation[1]*radians;
    const Vec forward{std::cos(pitch)*std::cos(yaw),std::cos(pitch)*std::sin(yaw),std::sin(pitch)};
    return std::max(30.0f,(head[0]-pose.position[0])*forward[0]+
        (head[1]-pose.position[1])*forward[1]+(head[2]-pose.position[2])*forward[2]);
}
inline float subject_height(const Subject& subject) {
    return std::clamp(subject.head[2]-subject.root[2],95.0f,200.0f);
}
inline float crown_pitch(const Subject& subject,const Pose& pose,float visible_half_angle) {
    const float dx=subject.head[0]-pose.position[0],dy=subject.head[1]-pose.position[1];
    const float crown_z=subject.head[2]+0.14f*subject_height(subject);
    const float dz=crown_z-pose.position[2];
    const float crown_angle=std::atan2(dz,std::max(10.0f,std::hypot(dx,dy)));
    const float yaw=pose.rotation[1]*radians;
    const float forward=dx*std::cos(yaw)+dy*std::sin(yaw);
    // Composition shifts yaw off centre. Also constrain the crown in camera space.
    const float projected_angle=std::atan2(dz,std::max(10.0f,forward));
    return std::clamp(std::max(pose.rotation[0],
        (std::max(crown_angle,projected_angle)-0.84f*visible_half_angle)/radians),-80.0f,80.0f);
}
inline float visible_half_angle(float fov) {
    return std::atan(std::tan(fov*0.5f*radians)/letterbox_aspect);
}
inline bool tilt_up_reveal(const Shot& shot) {
    return shot.focus_height_to-shot.focus_height_from>.15f;
}
inline Framing frame_shot(const Subject& subject, const Shot& shot,float progress) {
    const float h=subject_height(subject);
    const float t=smootherstep(progress), angle=(subject.yaw+std::lerp(shot.yaw_from,shot.yaw_to,t))*radians;
    const float range=h*std::lerp(shot.distance_from,shot.distance_to,t);
    const Vec side{-std::sin(angle),std::cos(angle),0};
    const Vec position{subject.root[0]+range*std::cos(angle),subject.root[1]+range*std::sin(angle),
        subject.root[2]+h*std::lerp(shot.height_from,shot.height_to,t)};
    const float focus_height=std::lerp(shot.focus_height_from,shot.focus_height_to,t);
    const Vec focus{std::lerp(subject.root[0],subject.head[0],focus_height),
        std::lerp(subject.root[1],subject.head[1],focus_height),subject.head[2]-h*(1-focus_height)};
    const float shift=range*std::tan(shot.fov*.5f*radians)*shot.composition;
    const float dx=focus[0]+side[0]*shift-position[0],dy=focus[1]+side[1]*shift-position[1];
    Pose pose{position,{std::atan2(focus[2]-position[2],std::hypot(dx,dy))/radians,
        std::atan2(dy,dx)/radians,0.0f},shot.fov};
    pose.rotation[0]=crown_pitch(subject,pose,visible_half_angle(shot.fov));
    return {pose,focus};
}
inline float shot_focus_depth(const Framing& view,const Subject& subject,const Shot& shot,float play_time) {
    const float face=face_depth(view.pose,subject.head);
    if(shot.rack_focus_cm==0)return face;
    const float rack_offset=shot.rack_focus_cm*(1-smootherstep(play_time/1.8f));
    if(!tilt_up_reveal(shot))return face+rack_offset;
    // Keep the opening detail on the protected foreground side of the focal plane.
    const float detail=face_depth(view.pose,view.focus)+rack_offset;
    return std::lerp(detail,face,smootherstep(play_time/shot.seconds));
}
inline Vec blend(const Vec& from,const Vec& to,float t) {
    return {std::lerp(from[0],to[0],t),std::lerp(from[1],to[1],t),std::lerp(from[2],to[2],t)};
}
inline Pose arc(const Pose& from,const Pose& to,const Vec& root,float progress) {
    const float x0=from.position[0]-root[0],y0=from.position[1]-root[1];
    const float x1=to.position[0]-root[0],y1=to.position[1]-root[1];
    const float start=std::atan2(y0,x0),end=std::atan2(y1,x1);
    const float angle=start+std::remainder(end-start,2*std::numbers::pi_v<float>)*progress;
    const float radius=std::lerp(std::hypot(x0,y0),std::hypot(x1,y1),progress);
    return {{root[0]+std::cos(angle)*radius,root[1]+std::sin(angle)*radius,
        std::lerp(from.position[2],to.position[2],progress)},
        {std::lerp(from.rotation[0],to.rotation[0],progress),
         std::remainder(from.rotation[1]+std::remainder(to.rotation[1]-from.rotation[1],360.0f)*progress,360.0f),
         std::lerp(from.rotation[2],to.rotation[2],progress)},
        std::lerp(from.fov,to.fov,progress)};
}
}
#include "WuWaLiveCinemaDirection.hpp"
namespace wuwa_live_shots {
class Director {
    Direction direction_{};

    enum class Transition { entry, slide };
    static_assert(shots.size()<64);
    static constexpr uint64_t all_shots=(1ULL<<shots.size())-1;
    uint64_t owner_{},activity_{},look_activity_{},idle_since_{},last_tick_{},shot_start_{},enter_{},exit_{};
    uint64_t used_{},rng_{},session_seq_{};
    int shot_{-1},last_opening_{-1};
    Transition transition_{};
    unsigned links_{};
    uint64_t slide_us_{2000000};
    float slide_turn_{};
    Subject subject_{};
    float last_head_height_{};
    Pose from_{},last_{};
    Vec from_focus_{},last_focus_{};
    float from_distance_{},last_distance_{};
    float exit_letterbox_{},last_letterbox_{},from_fstop_{16},last_fstop_{16};
    bool exit_path_{};

    static uint64_t mix_seed(uint64_t value) {
        value=(value^(value>>30))*0xbf58476d1ce4e5b9ULL;
        value=(value^(value>>27))*0x94d049bb133111ebULL;
        return value^(value>>31);
    }
    void seed_session(uint64_t now) {
        if(!rng_){
            std::random_device entropy;
            const uint64_t high=entropy();
            rng_=(high<<32)|entropy();
        }
        rng_=mix_seed(rng_+now)^std::rotl(mix_seed(clock_us()),17)^
            mix_seed(owner_)^mix_seed(session_seq_+1);
        if(!rng_)rng_=0x9e3779b97f4a7c15ULL;
    }
    uint64_t random_word() {
        rng_^=rng_>>12;
        rng_^=rng_<<25;
        rng_^=rng_>>27;
        return rng_*2685821657736338717ULL;
    }
    static constexpr int group(int shot) {
        return 3*static_cast<int>(shots[shot].size)+static_cast<int>(quadrant(shots[shot]));
    }
    static bool can_alternate(std::array<int,9>& counts,int remaining,int previous) {
        if(!remaining)return true;
        std::array<int,3> sizes{},quadrants{};
        for(int k=0;k<9;++k){
            sizes[k/3]+=counts[k];
            quadrants[k%3]+=counts[k];
        }
        // A group adjacent to the previous shot has one fewer available slot.
        for(int k=0;k<3;++k){
            if(sizes[k]>(remaining+(k!=previous/3))/2||
               quadrants[k]>(remaining+(k!=previous%3))/2)return false;
        }
        std::array<int,4> candidates{};
        int length=0;
        for(int k=0;k<9;++k){
            if(counts[k]&&k/3!=previous/3&&k%3!=previous%3)candidates[length++]=k;
        }
        const auto demand=[&](int k){return sizes[k/3]+quadrants[k%3]+counts[k];};
        std::sort(candidates.begin(),candidates.begin()+length,[&](int a,int b){return demand(a)>demand(b);});
        for(int i=0;i<length;++i){
            const int k=candidates[i];
            --counts[k];
            const bool fits=can_alternate(counts,remaining-1,k);
            ++counts[k];
            if(fits)return true;
        }
        return false;
    }
    static bool can_finish_bag(uint64_t remaining,int first) {
        remaining&=~(1ULL<<first);
        std::array<int,9> counts{};
        for(uint64_t bits=remaining;bits;bits&=bits-1)++counts[group(std::countr_zero(bits))];
        return can_alternate(counts,std::popcount(remaining),group(first));
    }
    template<class Clear,class Sweep>
    bool clear_shot(int next,Clear& clear,Sweep& sweep) const {
        auto previous=direction_.frame(subject_,next,0,0,0);
        if(!clear(previous.pose.position,previous.focus))return false;
        // The middle of a complete orbit moves too far for quarter samples.
        const int steps=next==grand_tour?16:next==corkscrew||next>=bow_left?8:4;
        for(int i=1;i<=steps;++i){
            const float t=static_cast<float>(i)/steps;
            const auto view=direction_.frame(subject_,next,t,0,0);
            if(!clear(view.pose.position,view.focus)||!sweep(previous.pose.position,view.pose.position))return false;
            previous=view;
        }
        return true;
    }
    template<class Clear,class Sweep>
    int choose_adaptive(Clear& clear,Sweep& sweep) {
        // Rank complete moves, then check the connecting arc and the shot.
        // A visible destination behind a wall is not a usable next move.
        constexpr uint64_t full_bag=(1ULL<<track_count)-1;
        if(used_==full_bag)used_=0;
        struct Ranked {int index;float score;};
        std::array<Ranked,track_count> ranked{};
        int count=0;
        const bool energetic=direction_.motion>.58f;
        for(int k=0;k<track_count;k++){
            const auto& shot=track(k);
            if(k==shot_||(shot_<0&&k==last_opening_))continue;
            if((k==left_detail||k==right_detail)&&(!direction_.gesture(subject_,k)||energetic))continue;
            const auto start=direction_.frame(subject_,k,0,0,0);
            const int cover=direction_.obstruction(start.pose.position,subject_);
            float score=static_cast<float>(random_word()%1000)*.001f;
            if(used_&(1ULL<<k))score-=9.f;
            if(k>=dolly)score+=.27f;
            if(k>=grand_tour)score+=.12f;
            if(k>=bow_left && shot_>=0 && links_%4==2)score+=3.2f;
            if(k==stage_reveal && energetic)score+=.8f;
            if(shot_<0){
                if(std::abs(shot.yaw_from)>65||shot.rack_focus_cm>0)score-=2.f;
                const auto start_ray=sub(from_.position,subject_.root);
                const float bearing=std::atan2(start_ray[1],start_ray[0])/radians;
                score-=std::abs(std::remainder(bearing-subject_.yaw-shot.yaw_from,360.f))*.007f;
                if(k==dolly||k==rise||k==dream)score+=.6f;
                if(k==bow_left||k==bow_right)score+=1.3f;
            }else{
                const float link=std::remainder(bearing(start.pose,subject_.root)-bearing(last_,subject_.root),360.f);
                const float previous=track(shot_).yaw_to-track(shot_).yaw_from;
                if(std::abs(link)>12.f){
                    if(link*previous<0)score-=1.1f;
                    if(link*(shot.yaw_to-shot.yaw_from)<0)score-=1.4f;
                }
                score-=std::abs(link)*.014f;
                if(shot.size==track(shot_).size)score-=.52f;
                if(quadrant(shot)==quadrant(track(shot_)))score-=.3f;
                if((shot_==left_detail||shot_==right_detail)&&k==left_profile)score+=1.5f;
                if((shot_==right_profile||shot_==dolly)&&shot.size==Size::full)score+=.87f;
            }
            if(k==left_detail||k==right_detail)score+=1.3f;
            if(energetic)score+=shot.size==Size::full?1.8f:shot.size==Size::close_up?-2.f:0.f;
            if(direction_.seated&&shot.height_from<.5f)score-=1.2f;
            if(cover>=3&&std::abs(shot.yaw_from)<90)score-=shot.size==Size::close_up?8.f:1.1f;
            if((direction_.body.mask>>20)&&shot.size==Size::medium)score+=.42f;
            ranked[count++]={k,score};
        }
        std::sort(ranked.begin(),ranked.begin()+count,[](auto a,auto b){return a.score>b.score;});
        for(int i=0;i<count;i++){
            const int k=ranked[i].index;
            if(shot_>=0 && !clear_slide(direction_.frame(subject_,k,0,0,0),clear,sweep))continue;
            if(!clear_shot(k,clear,sweep))continue;
            if(used_&(1ULL<<k))used_=0;
            used_|=1ULL<<k;
            return k;
        }
        return -1;
    }
    template<class Clear,class Sweep>
    int choose(Clear& clear,Sweep& sweep) {
        if(direction_.active)return choose_adaptive(clear,sweep);
        std::array<int,shots.size()> order{};
        for(size_t i=0;i<order.size();++i)order[i]=static_cast<int>(i);
        for(size_t i=order.size();i>1;--i)std::swap(order[i-1],order[random_word()%i]);

        uint64_t checked=0,visible=0;
        const auto scan=[&](uint64_t remaining,auto accept){
            for(const int k:order){
                const uint64_t bit=1ULL<<k;
                if(k==shot_||!(remaining&bit)||!accept(k))continue;
                if(!(checked&bit)){
                    checked|=bit;
                    if((shot_<0||clear_slide(direction_.frame(subject_,k,0,0,0),clear,sweep)) &&
                        clear_shot(k,clear,sweep))visible|=bit;
                }
                if(visible&bit)return k;
            }
            return -1;
        };
        int next=-1;
        if(shot_<0){
            const auto opening_friendly=[&](int k){
                const auto& shot=shots[k];
                return k!=last_opening_&&shot.rack_focus_cm==0&&std::abs(shot.yaw_from)<=60&&
                    shot.height_from>=.50f&&shot.fstop<=1.20f&&can_finish_bag(all_shots,k);
            };
            next=scan(all_shots,opening_friendly);
            if(next<0)next=scan(all_shots,[&](int k){return k!=last_opening_;});
            if(next<0)next=scan(all_shots,[](int){return true;});
        }else{
            const auto other_size=[&](int k){return shots[k].size!=shots[shot_].size;};
            const auto strict=[&](int k){return other_size(k)&&quadrant(shots[k])!=quadrant(shots[shot_]);};
            for(;;){
                const uint64_t remaining=all_shots&~used_;
                // Reserve a complete alternating order when possible, then relax for walls.
                next=scan(remaining,[&](int k){return strict(k)&&can_finish_bag(remaining,k);});
                if(next<0)next=scan(remaining,strict);
                if(next<0)next=scan(remaining,other_size);
                if(next<0)next=scan(remaining,[](int){return true;});
                if(next>=0||!used_)break;
                used_=0;
            }
        }
        if(next>=0)used_|=1ULL<<next;
        return next;
    }
    // Lock the winding at the start of a connecting arc. A head turn
    // crossing 180 degrees must not reverse the camera halfway through.
    static float bearing(const Pose& pose,const Vec& root) {
        return std::atan2(pose.position[1]-root[1],pose.position[0]-root[0])/radians;
    }
    float orbit_radius(const Pose& pose) const {
        return std::hypot(pose.position[0]-subject_.root[0],pose.position[1]-subject_.root[1]);
    }
    Pose slide(const Pose& to,float t) const {
        if(!direction_.active)return arc(from_,to,subject_.root,t);
        const auto& root=subject_.root;
        const float start=bearing(from_,root);
        const float turn=slide_turn_+std::remainder(bearing(to,root)-start-slide_turn_,360.f);
        auto position=add(root,scale(radial(start+turn*t),std::lerp(orbit_radius(from_),orbit_radius(to),t)));
        position[2]=std::lerp(from_.position[2],to.position[2],t);
        const float yaw=turn+std::remainder(to.rotation[1]-from_.rotation[1]-turn,360.f);
        return {position,{std::lerp(from_.rotation[0],to.rotation[0],t),
                std::remainder(from_.rotation[1]+yaw*t,360.f),
                std::lerp(from_.rotation[2],to.rotation[2],t)},std::lerp(from_.fov,to.fov,t)};
    }
    template<class Clear,class Sweep>
    bool clear_slide(const Framing& target,Clear& clear,Sweep& sweep) const {
        Vec previous=last_.position;
        for(float t:{.25f,.5f,.75f,1.f}){
            const auto pose=arc(last_,target.pose,subject_.root,t);
            if(!clear(pose.position,blend(last_focus_,target.focus,t))||!sweep(previous,pose.position))return false;
            previous=pose.position;
        }
        return true;
    }
    float focus_depth(const Framing& target,const Pose& pose,float play_time,float progress) const {
        const auto& shot=track(shot_);
        if(direction_.active){
            const float eye=face_depth(pose,direction_.eyes(subject_));
            if(shot_==left_detail||shot_==right_detail)return face_depth(pose,target.focus);
            if(shot_==dream)return eye+direction_.height*.36f*(1-smootherstep(progress/.42f));
            if(shot_==halo)return eye-direction_.height*.22f*(1-smootherstep(progress/.38f));
            if(shot.rack_focus_cm==0)return eye;
        }
        return shot_focus_depth(target,subject_,shot,play_time);
    }
    void start_shot(int next,uint64_t now,Transition transition) {
        links_=transition==Transition::slide?links_+1:0;
        shot_=next;shot_start_=now;transition_=transition;
        from_=last_;from_focus_=last_focus_;from_distance_=last_distance_;from_fstop_=last_fstop_;
    }
    void begin_exit(uint64_t now) {
        exit_=now;from_=last_;exit_letterbox_=last_letterbox_;exit_path_=true;
        shot_=-1;used_=0;enter_=0;
    }
    bool continuous(uint64_t owner,uint64_t now) const {
        return owner_==owner&&now>=last_tick_&&now-last_tick_<=250000;
    }
public:
    void reset(){
        const auto rng=rng_,session_seq=session_seq_;
        const int last_opening=last_opening_;
        *this={};
        rng_=rng;session_seq_=session_seq;last_opening_=last_opening;
    }
    bool showcasing(uint64_t owner,uint64_t now) const {
        return shot_>=0&&continuous(owner,now);
    }
    bool tracking_subject(uint64_t owner,uint64_t now) const {
        return (shot_>=0||exit_)&&continuous(owner,now);
    }
    float last_head_height() const {return last_head_height_;}
    bool needs_subject(uint64_t now,int delay_seconds)const{
        if(delay_seconds<=0)return true;
        return shot_>=0||exit_||(idle_since_&&now>=idle_since_&&
            now-idle_since_>=1000000ull*std::clamp(delay_seconds,5,60));
    }
    template<class Clear,class Sweep>
    Output update(const Frame& in,Clear clear,Sweep sweep) {
        Output out;out.pose=in.shoulder;
        if(!in.eligible||!in.owner){reset();return out;}
        // A stalled frame in an explicit take must not restart the entry arc.
        if(shot_>=0&&in.delay_seconds<=0&&in.owner==owner_&&in.now>last_tick_&&in.now-last_tick_>100000){
            const auto skipped=in.now-last_tick_-33333;
            enter_+=skipped;
            shot_start_+=skipped;
            last_tick_+=skipped;
        }
        if(!continuous(in.owner,in.now)){
            reset();owner_=in.owner;idle_since_=in.now;activity_=in.activity;look_activity_=in.look_activity;
        }
        const auto previous_tick=last_tick_;
        const float dt=previous_tick?static_cast<float>(in.now-previous_tick)*.000001f:0.f;
        last_tick_=in.now;
        const bool interrupted=in.active_input||activity_!=in.activity;
        const bool look_before_show=shot_<0&&(in.active_look||look_activity_!=in.look_activity);
        activity_=in.activity;
        look_activity_=in.look_activity;
        if(interrupted){idle_since_=in.now;if(shot_>=0)begin_exit(in.now);}
        if(look_before_show)idle_since_=in.now;
        if(!idle_since_)idle_since_=in.now;
        if(!exit_&&shot_<0&&!interrupted&&needs_subject(in.now,in.delay_seconds)){
            subject_=in.subject;
            direction_={};
            direction_.sample(subject_,in.landmarks,0);
            from_=in.shoulder;
            last_head_height_=subject_.head[2]-subject_.root[2];
            seed_session(in.now);
            const int next=choose(clear,sweep);
            if(next>=0){
                last_opening_=next;
                ++session_seq_;
                const auto target=direction_.frame(subject_,next,0,0,0);
                enter_=in.now;last_=in.shoulder;last_.rotation[2]=0;
                last_focus_=target.focus;last_distance_=face_depth(last_,subject_.head);last_fstop_=16;
                start_shot(next,in.now,Transition::entry);
            }else idle_since_=in.now;
        }else if(shot_>=0){
            const float t=-std::expm1(-static_cast<float>(in.now-previous_tick)/250000.0f);
            subject_.root=blend(subject_.root,in.subject.root,t);
            if(direction_.active){
                direction_.sample(in.subject,in.landmarks,dt);
                // Anchor the orbit to the actor. Animated shoulder twists and
                // the return to a neutral pose should not steer the camera.
                const float delta=std::remainder(in.subject.yaw-subject_.yaw,360.f);
                subject_.yaw+=std::clamp(t*delta,-dt*30.f,dt*30.f);
            }
            const float vertical=std::lerp(subject_.head[2],in.subject.head[2],-std::expm1(-dt/.11f));
            subject_.head=blend(subject_.head,in.subject.head,direction_.active?-std::expm1(-dt/.21f):t);
            if(direction_.active)subject_.head[2]=vertical;
            last_head_height_=in.subject.head[2]-in.subject.root[2];
        }
        if(shot_>=0){
            const auto elapsed=in.now-shot_start_;
            const uint64_t transition_us=transition_==Transition::entry?2200000:slide_us_;
            const float play_time=elapsed>transition_us?(elapsed-transition_us)*.000001f:0;
            const auto& shot=track(shot_);
            float progress=std::min(1.f,play_time/shot.seconds);
            if(elapsed>=transition_us || shot_==left_detail || shot_==right_detail)
                direction_.adapt(subject_,shot_,progress,dt,clear,sweep);
            const auto target=direction_.frame(subject_,shot_,progress,direction_.turn,direction_.wide);
            const float fraction=std::min(1.f,static_cast<float>(elapsed)/transition_us);
            const float t=transition_==Transition::slide&&direction_.active?
                fraction*fraction*(3-2*fraction):smootherstep(fraction);
            const float optics=transition_==Transition::entry?smootherstep(elapsed/2000000.0f):t;
            auto pose=t==0?from_:t==1?target.pose:
                transition_==Transition::slide?slide(target.pose,t):arc(from_,target.pose,subject_.root,t);
            if(transition_==Transition::slide&&t>0&&t<1){
                const float crown=crown_pitch(subject_,pose,visible_half_angle(pose.fov));
                // Both endpoints already have their own headroom. Applying
                // the intermediate constraint at t=0 jolts a tightly fit full shot.
                const float weight=direction_.active?4.f*t*(1.f-t):1.f;
                pose.rotation[0]=std::lerp(pose.rotation[0],crown,weight);
            }
            const auto focus=blend(from_focus_,target.focus,t);
            const bool safe=clear(pose.position,focus)&&sweep(last_.position,pose.position);
            if(safe){
                last_=pose;last_focus_=focus;
                float focal=focus_depth(target,pose,play_time,progress);
                if(direction_.active){
                    const float eye=face_depth(pose,direction_.eyes(subject_));
                    const float old_offset=from_distance_-face_depth(from_,direction_.eyes(subject_));
                    focal=std::lerp(eye+old_offset,focal,optics);
                    last_distance_=focal;
                }else last_distance_=std::lerp(from_distance_,focal,optics);
                float aperture=shot.fstop;
                if(shot_==breath||shot_==curtain){
                    const float wave=std::sin(progress*std::numbers::pi_v<float>);
                    aperture+=.85f*wave*wave;
                }
                last_fstop_=std::lerp(from_fstop_,aperture,optics);
            }
            if(!safe||play_time>=shot.seconds){
                if(!safe&&!clear(last_.position,last_focus_)){
                    idle_since_=in.now;begin_exit(in.now);
                }else{
                    if(!direction_.active)direction_.sample(subject_,in.landmarks,0);
                    direction_.begin();
                    const int next=choose(clear,sweep);
                    if(next<0){idle_since_=in.now;begin_exit(in.now);}
                    else{
                        const auto next_view=direction_.frame(subject_,next,0,0,0);
                        if(direction_.active){
                            slide_turn_=std::remainder(bearing(next_view.pose,subject_.root)-bearing(last_,subject_.root),360.f);
                            const float yaw=slide_turn_+std::remainder(next_view.pose.rotation[1]-last_.rotation[1]-slide_turn_,360.f);
                            const float arc_length=.5f*(orbit_radius(last_)+orbit_radius(next_view.pose))*std::abs(slide_turn_)*radians;
                            // A tiny bridge should not look like a two-second pause.
                            const float pitch=std::abs(last_.rotation[0]-next_view.pose.rotation[0]);
                            const float seconds=std::max({.55f,pitch/21.f,std::abs(yaw)/29.f,
                                std::abs(slide_turn_)/29.f,arc_length/165.f,
                                distance(last_.position,next_view.pose.position)/155.f,
                                std::abs(last_.fov-next_view.pose.fov)/10.f});
                            slide_us_=static_cast<uint64_t>(seconds*1000000.f);
                        }
                        start_shot(next,in.now,Transition::slide);
                    }
                }
            }
            if(shot_>=0){
                if(shot_start_==in.now)progress=0;
                out.decisions=direction_.decisions();
                out.pose=last_;
                out.shot=shot_;out.override_view=out.hide_hud=out.dof=true;
                out.letterbox=last_letterbox_=smootherstep((in.now-enter_)/1600000.0f);
                out.fstop=last_fstop_;out.distance=last_distance_;
                if(direction_.active){
                    const float pulse=std::sin(progress*std::numbers::pi_v<float>);
                    const float glow=shot_==dream?.55f:shot_==halo?.46f:shot_==rise?.25f:
                        shot_==curtain?.32f:shot_==grand_tour?.18f:0.f;
                    out.vignette=.4f+(shot_==breath?.21f:shot_>=dolly?.16f:.04f)*pulse*pulse;
                    out.bloom=.675f+glow*pulse*pulse;
                    if(transition_==Transition::slide)out.decisions|=64u;
                }
                out.blur_amount=0.040f;
                out.blur_radius=smootherstep((in.now-enter_)/2000000.0f);
            }
        }
        if(exit_){
            const auto elapsed=in.now-exit_;
            out.letterbox=exit_letterbox_*(1-smootherstep(elapsed/550000.0f));
            if(elapsed>=650000){exit_=0;return out;}
            if(exit_path_){
                const float t=smootherstep(elapsed/650000.0f);
                auto pose=elapsed?arc(from_,in.shoulder,in.subject.root,t):from_;
                pose.rotation[2]=std::lerp(from_.rotation[2],in.shoulder.rotation[2],t);
                exit_path_=sweep(last_.position,pose.position)&&clear(pose.position,last_focus_);
                if(exit_path_){out.pose=last_=pose;out.override_view=true;}
            }
        }
        return out;
    }
};
}
