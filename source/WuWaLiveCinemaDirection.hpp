#pragma once

namespace wuwa_live_shots {

// The first thirty tracks retain their original indices and optical presets.
enum Feature : int { dolly=30, orbit, rise, descent, spiral, left_detail, right_detail,
    shoulder, left_profile, right_profile, dream, pullaway,
    grand_tour, portrait_arc, crane, reverse_zoom, pass_by, halo, drift, corkscrew, breath, curtain,
    bow_left, bow_right, lift_arc, shoulder_reveal, high_descent, stage_reveal, track_count };
static_assert(track_count<64);
inline constexpr std::array<Shot,track_count-shots.size()> features{{
    {Size::close_up,  12,  3,2.05f,1.10f, .98f,1.02f,.99f,.99f, .04f,24,.90f,6.2f,0},
    {Size::medium, -137, 16,1.85f,1.25f, .70f,1.02f,.75f,.94f,-.08f,39,.92f,7.4f,0},
    {Size::medium,   48, -9,2.03f,1.35f, .18f, .99f,.52f,.93f, .06f,43,.94f,7.6f,0},
    {Size::medium,  -85,-22,1.48f,1.33f,2.43f,1.04f,.66f,.93f,-.08f,42,.97f,8.4f,0},
    {Size::full,     18,173,2.30f,2.04f, .65f,2.64f,.53f,.54f, .00f,49,1.2f,10.f,0},
    {Size::close_up,-48,-14,1.12f,1.32f, .66f,1.02f,.68f,.96f,-.06f,28,.89f,6.2f,0},
    {Size::close_up, 48, 14,1.12f,1.32f, .66f,1.02f,.68f,.96f, .06f,28,.89f,6.2f,0},
    {Size::medium,  120, 39,1.16f,1.48f,1.08f, .95f,.85f,.94f,-.17f,35,.96f,6.3f,0},
    {Size::close_up,-52,-33,1.28f,1.20f,1.03f,1.01f,.98f,.98f,-.19f,27,.85f,4.3f,0},
    {Size::close_up, 33, 52,1.20f,1.28f,1.01f,1.03f,.98f,.98f, .19f,27,.85f,4.3f,0},
    {Size::close_up,-16,  5,1.57f,1.18f,1.09f, .99f,.95f,.98f,-.05f,29,.83f,6.8f,0},
    {Size::full,      7,-36,1.30f,4.25f,1.01f,1.61f,.98f,.55f, .00f,30,1.2f,9.8f,0},
    {Size::medium,  -28,332,1.86f,1.86f, .86f, .86f,.80f,.80f, .00f,43,1.1f,24.f,0},
    {Size::close_up,-32, 32,1.42f,1.42f,1.07f,1.07f,.95f,.95f,-.13f,32,.95f,11.f,0},
    {Size::full,     75,-38,2.35f,2.68f, .29f, .65f,.58f,.58f, .00f,53,1.4f,14.f,0},
    {Size::close_up,-14, 10,1.23f,2.36f,1.04f,1.04f,.98f,.98f, .03f,45,1.0f,8.3f,0},
    {Size::medium,  -54, 54,1.88f,1.88f, .83f, .98f,.82f,.92f, .19f,44,1.0f,9.4f,0},
    {Size::close_up, 73,  7,1.48f,1.17f,1.34f,1.01f,.93f,.98f, .08f,33,.90f,8.6f,0},
    {Size::medium,   36,-26,1.85f,1.53f,1.14f, .83f,.83f,.84f,-.16f,39,1.0f,10.f,0},
    {Size::medium,  148,-64,2.12f,1.46f,1.94f, .68f,.74f,.93f, .05f,44,1.1f,15.f,0},
    {Size::close_up, -8, 12,1.65f,1.65f,1.02f,1.02f,.96f,.96f, .00f,35,.94f,9.2f,0},
    {Size::medium, -105, -6,1.60f,2.17f, .52f,1.14f,.71f,.88f,-.12f,42,1.1f,10.f,0},
    // Profile to profile with a wider passing frame, then four vertical reveals.
    {Size::medium,  -64, 68,1.33f,1.29f, .92f,1.03f,.85f,.94f, .00f,35,.94f,6.4f,0},
    {Size::medium,   68,-64,1.29f,1.33f,1.03f, .92f,.94f,.85f, .00f,35,.94f,6.4f,0},
    {Size::medium,  -80, 23,1.86f,1.21f, .28f,1.04f,.53f,.97f, .00f,44,.94f,7.1f,0},
    {Size::close_up,123,  8,1.14f,1.29f, .85f,1.03f,.78f,.98f, .00f,34,.88f,7.8f,0},
    {Size::medium,   58,-37,1.58f,1.45f,2.05f, .84f,.69f,.89f, .00f,45,.98f,8.0f,0},
    {Size::full,    -48, 61,1.36f,2.70f,1.05f, .60f,.96f,.57f, .00f,32,1.1f,8.7f,0}
}};
inline constexpr const Shot& track(int k) {
    return k<dolly?shots[k]:features[k-dolly];
}
inline Vec add(Vec a,Vec b) {return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
inline Vec sub(Vec a,Vec b) {return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
inline Vec scale(Vec a,float w) {return {a[0]*w,a[1]*w,a[2]*w};}
inline float dot(Vec a,Vec b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline Vec radial(float degrees) {return {std::cos(degrees*radians),std::sin(degrees*radians),0};}
inline Vec on_segment(Vec p,Vec a,Vec b) {
    const auto ab=sub(b,a);
    return add(a,scale(ab,std::clamp(dot(sub(p,a),ab)/std::max(dot(ab,ab),.001f),0.f,1.f)));
}

// Test only foreground intersections. A hand behind the face cannot obscure it.
inline bool covers(Vec camera,Vec eye,Vec a,Vec b,float radius) {
    const Vec ray=sub(camera,eye);
    const float length=std::sqrt(dot(ray,ray));
    if(length<1)return false;
    const Vec axis=scale(ray,1.f/length);
    const auto project=[&](Vec p){return sub(p,scale(axis,dot(p,axis)));};
    const Vec from=sub(a,eye),to=sub(b,eye);
    const float start=dot(from,axis),end=dot(to,axis);
    const float near_depth=.45f*radius;
    if(std::max(start,end)<near_depth||std::min(start,end)>length)return false;
    float lo=0,hi=1;
    if(std::abs(end-start)>.001f){
        const float t0=(near_depth-start)/(end-start),t1=(length-start)/(end-start);
        lo=std::max(0.f,std::min(t0,t1));
        hi=std::min(1.f,std::max(t0,t1));
    }
    const Vec offset=on_segment({},project(blend(from,to,lo)),project(blend(from,to,hi)));
    return dot(offset,offset)<radius*radius;
}

struct Direction {
    Landmarks body{};
    float height{},motion{},turn{},target_turn{},wide{},target_wide{};
    float blocked_for{},clear_for{},release_hand{};
    bool active{},seated{};
    enum : unsigned { tracked=1,low=2,action=4,avoiding=8,widening=16,prop=32 };
    unsigned decisions() const {
        if(!active)return 0;
        return tracked|(seated?low:0u)|(motion>.58f?action:0u)|(target_turn!=0?avoiding:0u)|
            (target_wide>0?widening:0u)|(body.mask>>20?prop:0u);
    }
    void sample(const Subject& subject,const Landmarks& input,float dt) {
        if((input.mask&0xff)!=0xff)return;
        const auto& p=input.points;
        const float shoulders=distance(p[2],p[5]);
        const float torso=distance(p[0],p[1]);
        if(shoulders<10||shoulders>85||torso<16||torso>105)return;
        // Estimate standing height from bone lengths so sitting and kneeling
        // change the composition without shrinking the orbit into the subject.
        float leg=0;
        for(int i:{8,9}){
            if(input.has(i)&&input.has(i+2))
                leg=std::max(leg,distance(p[0],p[i])+distance(p[i],p[i+2]));
        }
        const float measured=std::clamp((torso+distance(p[1],subject.head)+
            (leg>32.f?leg:torso*1.85f))*1.045f,95.f,205.f);
        if(!active){height=measured;body=input;active=true;}
        const float alpha=-std::expm1(-dt/.095f);
        float speed=0;
        for(size_t i=0;i<p.size();++i) {
            if(!input.has(i))continue;
            auto& v=body.points[i];
            if(!body.has(i))v=p[i];
            if(i==4||i==7||i==1)
                speed=std::max(speed,distance(v,p[i])/height/.11f);
            v=blend(v,p[i],alpha);
        }
        body.mask=input.mask;
        motion=std::lerp(motion,std::min(3.f,speed),-std::expm1(-dt/.32f));
        height=std::lerp(height,measured,-std::expm1(-dt/2.f));
        seated=subject.head[2]-subject.root[2]<height*(seated?.83f:.74f);
    }
    Vec eyes(const Subject& s) const {
        Vec eye=add(s.head,scale(radial(s.yaw),height*.041f));
        eye[2]+=height*.039f;
        return eye;
    }
    Vec hand(int k) const {
        const int side=k==left_detail?0:1;
        const int wrist=4+3*side;
        const auto& p=body.points;
        return body.has(12+side)&&distance(p[wrist],p[12+side])<height*.16f?
            blend(p[wrist],p[12+side],.70f):p[wrist];
    }
    bool gesture(const Subject& s,int k) const {
        const auto point=hand(k);
        return point[2]>body.points[0][2]+height*.035f && distance(point,s.head)<height*.61f;
    }
    int obstruction(Vec camera,const Subject& s) const {
        if(!active)return 0;
        const auto& p=body.points;
        const auto eye=eyes(s);
        int penalty=0;
        for(int arm:{2,5}){
            if(covers(camera,eye,p[arm],p[arm+1],height*.047f)||
               covers(camera,eye,p[arm+1],p[arm+2],height*.045f)||
               covers(camera,eye,p[arm+2],hand(arm==2?left_detail:right_detail),height*.052f))penalty+=4;
        }
        for(int i:{8,9})if(body.has(i)&&covers(camera,eye,p[0],p[i],height*.067f))penalty+=4;
        for(int i=14;i<26;i++){
            if(!body.has(i))continue;
            if(covers(camera,eye,p[i],p[i],height*(i<20?.039f:.069f)))penalty+=i<20?1:4;
        }
        return penalty;
    }
    void begin() {turn=target_turn=wide=target_wide=blocked_for=clear_for=release_hand=0;}
    Framing frame(const Subject& s,int k,float progress,float offset,float widen) const {
        const auto& shot=track(k);
        if(!active)return frame_shot(s,shot,progress);
        const float t=smootherstep(progress);
        const float travel=k==orbit?smootherstep(progress/.74f):t;
        const float up=std::clamp((s.head[2]-s.root[2])/height,.32f,1.24f);
        const float pulse=4*t*(1-t);
        const auto angle=s.yaw+std::lerp(shot.yaw_from,shot.yaw_to,travel)+offset;
        const auto side=radial(angle+90);
        float radius=std::lerp(shot.distance_from,shot.distance_to,t);
        float altitude=std::lerp(shot.height_from,shot.height_to,t)+up-1.f;
        float focus_height=std::lerp(shot.focus_height_from,shot.focus_height_to,t);
        float fov=shot.fov,roll=0;
        float composition=shot.composition;
        Vec center=s.root;
        Vec focus=blend(s.root,s.head,focus_height);
        const auto eye=eyes(s);
        if(shot.size==Size::close_up) {
            center=blend(s.root,s.head,.8f);
            focus=blend(focus,eye,.60f);
        }
        if(k==dolly||k==reverse_zoom){
            focus=eye;center=eye;altitude=up+.039f;
            fov=2*std::atan(std::tan(.5f*shot.fov*radians)*shot.distance_from/radius)/radians;
        }else if(k==bow_left||k==bow_right){
            // Move physically out through the middle rather than zooming the
            // figure out of frame. Reverse the entire composition for the return.
            const float phase=k==bow_left?t:1.f-t;
            radius+=.78f*pulse;
            altitude-=.22f*pulse;
            focus=blend(focus,body.points[1],.58f*pulse);
            composition=std::lerp(.135f,-.135f,phase);
            roll=(k==bow_left?1.9f:-1.9f)*pulse;
            fov+=3.f*pulse;
        }else if(k==lift_arc){
            const float lift=smootherstep(progress/.82f);
            altitude=std::lerp(.27f,up+.055f,lift);
            focus=blend(body.points[0],eye,lift);
            fov-=12.f*t;
            composition=-.14f*pulse;
        }else if(k==shoulder_reveal){
            const float reveal=smootherstep((progress-.18f)/.68f);
            // Aim between the shoulders so a torso twist does not whip the lens.
            focus=blend(blend(body.points[2],body.points[5],.5f),eye,reveal);
            center=blend(s.head,s.root,.30f*pulse);
            radius+=.38f*pulse;
            fov-=6.f*reveal;
            composition=.16f*(1.f-reveal);
        }else if(k==high_descent){
            radius+=.48f*pulse;
            altitude+=.23f*pulse;
            composition=std::lerp(-.12f,.10f,t);
            focus=blend(focus,eye,t);
            fov-=9.f*t;
        }else if(k==stage_reveal){
            const float reveal=smootherstep(progress/.8f);
            center=blend(s.head,s.root,reveal);
            focus=blend(eye,blend(body.points[0],body.points[1],.18f),reveal);
            fov+=13.f*reveal;
            altitude+=.33f*pulse;
        }else if(k==orbit){
            roll=-5.f*4*travel*(1-travel);
            fov=std::lerp(39.f,28.f,smootherstep((progress-.53f)/.47f));
        }else if(k==rise||k==descent){
            roll=(k==rise?3.f:-6.f)*pulse;
            fov=std::lerp(shot.fov,30.f,t);
        }else if(k==left_detail||k==right_detail){
            const float rack=std::max(smootherstep(release_hand),smootherstep((progress-.20f)/.56f));
            focus=blend(hand(k),eye,rack);
            center=blend(s.root,focus,.8f);
            altitude=(focus[2]-s.root[2])/height+.065f;
            fov=std::lerp(26.f,32.f,rack);
        }else if(k==pullaway){
            radius=std::lerp(1.30f,2.88f,t);
            fov=std::lerp(30.f,46.f,t);
            center=blend(s.head,s.root,t);
        }else if(k==shoulder)roll=2.f*pulse;
        else if(k==grand_tour){
            altitude+=.55f*pulse;
            radius+=.21f*pulse;
            fov-=8.f*pulse;
        }else if(k==portrait_arc){
            composition+=.26f*t;
            radius-=.23f*pulse;
        }else if(k==crane){
            altitude+=1.75f*pulse;
        }else if(k==pass_by){
            radius-=.58f*pulse;
            composition=std::lerp(.19f,-.19f,t);
            roll=3.f*pulse;
        }else if(k==halo){
            fov-=6.f*t;
            roll=-2.5f*pulse;
        }else if(k==drift){
            roll=2.5f*pulse;
            composition=std::lerp(-.16f,.16f,t);
        }else if(k==corkscrew){
            roll=5.f*pulse;
            fov-=10.f*t;
        }else if(k==breath){
            radius-=.35f*pulse;
            fov-=6.f*pulse;
        }else if(k==curtain){
            composition+=.21f*t;
            altitude-=.28f*pulse;
        }
        if(shot.size==Size::full && k!=pullaway) {
            // Fit the current vertical extent inside the actual 2.05 crop.
            const float bottom=body.has(10)&&body.has(11)?
                std::clamp((std::min(body.points[10][2],body.points[11][2])-s.root[2])/height-.06f,-.18f,up-.24f):0.f;
            const float span=up+.15f-bottom;
            float reach=0;
            for(int i:{10,11})if(body.has(i))
                reach=std::max(reach,dot(sub(body.points[i],s.root),radial(angle))/height);
            radius=std::max(radius,span*.525f/std::tan(visible_half_angle(fov))+.45f*reach);
            radius=std::min(radius,3.05f+.45f*reach);
            focus[2]=s.root[2]+height*(bottom+.5f*span);
            altitude=std::lerp(altitude,up*.62f,.25f);
        }
        const float full=shot.size!=Size::full?0.f:k==pullaway?smootherstep((t-.52f)/.48f):
            k==stage_reveal?smootherstep((t-.34f)/.66f):1.f;
        if(shot.size==Size::medium){
            radius*=.93f;
            fov-=2.f;
        }
        radius+=std::lerp(.23f,.06f,full)*widen;
        fov+=3.f*widen;
        focus=blend(focus,blend(body.points[0],eye,.68f),.32f*widen*(1-full));
        auto pos=add(center,scale(radial(angle),height*radius));
        pos[2]=s.root[2]+height*std::max(.14f,altitude+.14f*widen);
        const auto v=sub(add(focus,scale(side,height*radius*std::tan(fov*.5f*radians)*composition)),pos);
        Pose pose{pos,{std::atan2(v[2],std::hypot(v[0],v[1]))/radians,std::atan2(v[1],v[0])/radians,roll},fov};
        // Fit the actual vertical angles in the letterbox, including raised
        // hands. High-angle shots otherwise waste much of the frame on ground.
        if(full>0){
            const auto forward=radial(pose.rotation[1]);
            const auto elevation=[&](Vec point,float pad){
                return std::atan2(point[2]+pad*height-pos[2],std::max(10.f,dot(sub(point,pos),forward)));
            };
            float top=elevation(s.head,.145f);
            for(int i:{4,7,12,13})if(body.has(i))top=std::max(top,elevation(body.points[i],.055f));
            const float bottom=body.has(10)&&body.has(11)?
                std::min(elevation(body.points[10],-.065f),elevation(body.points[11],-.065f)):elevation(s.root,0.f);
            const float half=(top-bottom)*.5f/(.935f-.035f*widen);
            const float fit=2*std::atan(letterbox_aspect*std::tan(half))/radians;
            pose.fov=std::lerp(fov,std::clamp(fit,24.f,58.f),full);
            pose.rotation[0]=std::lerp(pose.rotation[0],(top+bottom)*.5f/radians,full);
        }
        float protect=1;
        if(k==left_detail||k==right_detail)protect=std::max(smootherstep(release_hand),smootherstep((progress-.25f)/.55f));
        pose.rotation[0]=std::lerp(pose.rotation[0],crown_pitch(s,pose,visible_half_angle(pose.fov)),protect*(1-full));
        return {pose,focus};
    }

    // Keep one side once chosen. Brief occlusion is part of the performance.
    template<class Clear,class Sweep>
    void adapt(const Subject& s,int k,float progress,float dt,Clear& clear,Sweep& sweep) {
        if(!active)return;
        // Once the gesture ends, finish the reveal instead of chasing the wrist
        // back down or reversing the focus travel on the next gesture.
        if((k==left_detail||k==right_detail)&&(release_hand>0||!gesture(s,k)))
            release_hand=std::min(1.f,release_hand+dt/.9f);
        const auto nominal=frame(s,k,progress,0,0);
        const bool reveal=(k==orbit||k==shoulder||std::abs(track(k).yaw_from)>90)&&progress<.48f;
        const bool detail=(k==left_detail||k==right_detail)&&progress<.48f&&release_hand<.5f;
        const bool occluded=!reveal&&!detail&&obstruction(nominal.pose.position,s)>=3;
        blocked_for=occluded?blocked_for+dt:0;
        clear_for=occluded?0:clear_for+dt;
        // A moving orbit clears a foreground object by itself. For slower
        // portraits allow one correction, then carry that bearing into the link.
        const float travel=track(k).yaw_to-track(k).yaw_from;
        if(blocked_for>.45f && target_turn==0 && target_wide==0) {
            const auto current=frame(s,k,progress,turn,wide);
            if(obstruction(current.pose.position,s)>=3){
                float best=static_cast<float>(obstruction(current.pose.position,s));
                float chosen=target_turn;
                for(float yaw:{-23.f,23.f,-46.f,46.f}) {
                    if(std::abs(travel)>65.f || yaw*travel<0.f)continue;
                    const auto view=frame(s,k,progress,yaw,0);
                    const float cost=static_cast<float>(obstruction(view.pose.position,s))+.012f*std::abs(yaw);
                    if(cost>=best||!clear(view.pose.position,view.focus)||!sweep(current.pose.position,view.pose.position))continue;
                    best=cost;chosen=yaw;
                }
                target_turn=chosen;
                target_wide=best>=3.f?1.f:.25f;
            }
        }
        if(clear_for>1.15f)target_wide=0;
        const float step=(target_turn-turn)*(-std::expm1(-dt/.5f));
        turn+=std::clamp(step,-dt*23.f,dt*23.f);
        const float desired=std::max(target_wide,smootherstep((motion-.55f)/1.15f)*.85f);
        wide=std::lerp(wide,desired,-std::expm1(-dt/.56f));
    }
};
}
