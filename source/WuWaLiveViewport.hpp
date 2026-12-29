#pragma once
#include "WuWaLivePreviewReader.hpp"
#include "WuWaLiveOral.hpp"
#include "WuWaLiveTongueMesh.hpp"
#include "WuWaLiveCrossSoftPhysics.hpp"
#include <vector>
#include <cstring>
#include <stdexcept>

namespace wuwa_live_preview {
using namespace wuwa_live_pose;
struct Raster;
struct PreviewGpu;
struct FaceCard {
    FaceWeights weights{};
    std::vector<unsigned> pixels;
};
inline constexpr int portrait_size=112;
inline constexpr int portrait_slots=12;
struct Viewport {
    std::shared_ptr<Raster> raster;
    std::array<std::shared_ptr<FaceCard>,portrait_slots> portraits{};
    bool audition{};
    FaceWeights trialFace{};
    int faceTab=-1;
    ImTextureID portrait(int index,const FaceWeights& weights);
    std::shared_ptr<PreviewGpu> gpu;
    long gpuFailed{};
    bool hardware();
    std::vector<unsigned> hit;
    int displayedWidth{},displayedHeight{};
    bool present();
    bool pump_portraits();
    struct Bone { int parent; V3 position; Q rotation; V3 scale; };
    struct Vertex { V3 point,normal; V2 uv; float bone[4],weight[4]; };
    struct Section { unsigned start,count,texels[512*512]; };
    struct Point { float x,y,z; V2 uv; };
    struct Screen {
        std::vector<unsigned> hit;
        std::vector<Point> points;
        Skeleton world{};
        V3 center{},right{},up{},front{};
        float scale{};
        int solo{};
        long error{};
    } shown;
    bool acquire();
    Point screen(V3 position)const{
        const auto d=position-shown.center;
        return {width*.5f+shown.scale*dot(d,shown.right),height*.5f-shown.scale*dot(d,shown.up),dot(d,shown.front),{}};
    }
    Point joint(int index)const{return screen(shown.world[index].position);}
    struct Surface {int bone=-1;float z{};};
    Surface surface(float x,float y)const{
        if(x<0||y<0||x>=displayedWidth||y>=displayedHeight||shown.hit.empty())return {};
        unsigned id=shown.hit[int(y)*width+int(x)];
        if(!id)return {};
        const auto* t=triangles+id-1;
        const auto& a=shown.points[t[0]];
        const auto& b=shown.points[t[1]];
        const auto& c=shown.points[t[2]];
        float dx=b.x-a.x,dy=b.y-a.y,ex=c.x-a.x,ey=c.y-a.y;
        float inv=dx*ey-dy*ex;
        if(std::abs(inv)<.00001f)return {};
        float px=int(x)+.5f-a.x,py=int(y)+.5f-a.y;
        float u=(px*ey-py*ex)/inv,v=(py*dx-px*dy)/inv;
        float weights[]{1-u-v,u,v};
        int list[12]{},n=0,best=0;
        float sum[12]{};
        for(int i=0;i<3;++i){
            const auto& vertex=vertices[t[i]];
            for(int j=0;j<4&&vertex.weight[j]>0;++j){
                int bone=int(vertex.bone[j]),k=0;
                while(k<n&&list[k]!=bone)++k;
                if(k==n)list[n++]=bone;
                sum[k]+=weights[i]*vertex.weight[j];
                if(sum[k]>sum[best])best=k;
            }
        }
        return {list[best],a.z+u*(b.z-a.z)+v*(c.z-a.z)};
    }
    bool visible(int index,float radius)const{
        auto p=joint(index);
        if(p.x<0||p.y<0||p.x>=width||p.y>=height)return false;
        const auto sample=surface(p.x,p.y);
        if(sample.bone<0)return false;
        if(sample.z-p.z>radius)return false;
        return sample.bone==index||bones[sample.bone].parent==index||
            bones[index].parent==sample.bone||sample.z-p.z<radius*.45f;
    }
    int body_slot(int index)const{
        for(int j=index;j>0;j=bones[j].parent){
            if(accessory[j])return -1;
            for(int k=0;k<52;++k)if(indices[k]==j)return k;
        }
        return -1;
    }
    std::shared_ptr<Request> request;
    JointMap indices{};
    int bone_count{},section_count{};
    const Bone* bones{};
    const Vertex* vertices{};
    const unsigned* triangles{};
    const Section* sections{};
    unsigned size{};
    Skeleton bind{},base{},world{},inputPose{};
    bool prepared{};
    std::vector<V3> skinned,shaped;
    wuwa_live_pose::FaceWeights expression{},lastExpression{};
    std::array<int,5> tongue{},lastTongue{};
    int solo{};
    std::array<Q,512> unedited{};
    std::array<int,10> distal{};
    std::array<bool,512> handBones{},accessory{};
    std::vector<Point> points;
    std::vector<unsigned> pixels;
    std::vector<float> depth;
    ImTextureID texture{};
    float logicalHeight{};
    int width{},height{},session{},focus=-1;
    bool open{},dirty=true,markers=true,grab{};
    float yaw{},pitch{},zoom=1;
    V3 center{};
    V3 right{},up{},front{};
    float scale{};
    int palmSide{};
    std::array<V3,3> palmBasis=axes;
    void palm_view(int side){
        palmSide=side;
        yaw=3.14159265f;pitch=0;dirty=true;
    }
    void home(){palmSide=0;palmBasis=axes;yaw=3.14159265f;pitch=0;zoom=1;focus=-1;center={};dirty=true;}
    bool linked=true;
    V3 pole{},goal{};
    static bool endpoint(int j){return j==9||j==13||j==16||j==20;}
    bool reach(JointOffsets& edits,int j,V3 movement){
        const auto& a=world[indices[j-2]];
        const auto& b=world[indices[j-1]];
        const auto& c=world[indices[j]];
        const V3 upper=b.position-a.position,lower=c.position-b.position;
        const float l=length(upper),r=length(lower);
        goal=goal+movement;
        const V3 target=goal-a.position;
        if(l<.01f||r<.01f||length(target)<.01f)return false;
        const V3 dir=unit(target);
        const float minimum=std::sqrt(l*l+r*r+2*l*r*std::cos((j<14?155.f:150.f)*radians));
        const float d=std::clamp(length(target),minimum,l+r-.001f);
        goal=a.position+dir*d;
        const float along=(l*l-r*r+d*d)/(2*d);
        auto bend=pole-a.position;
        bend=bend-dir*dot(bend,dir);
        if(length(bend)<.001f)bend=cross(dir,std::abs(dir.z)<.9f?axes[2]:axes[0]);
        const auto elbow=dir*along+unit(bend)*std::sqrt(std::max(0.f,l*l-along*along));
        const auto shoulder=wuwa_live_soft::shortest_arc(unit(upper),unit(elbow));
        const auto forearm=wuwa_live_soft::shortest_arc(unit(rotate(shoulder,lower)),unit(dir*d-elbow));
        auto apply=[&](int index,Q basis,Q swing){
            edits[index]=angles(unit(euler(edits[index])*inverse(basis)*swing*basis));
        };
        apply(j-2,a.rotation,shoulder);
        apply(j-1,shoulder*b.rotation,forearm);
        return true;
    }
    void assemble(Skeleton& result) const {
        for(int i=0;i<bone_count;++i){
            auto& t=result[i];
            if(i){
                const auto& p=result[bones[i].parent];
                t.position=p.position+rotate(p.rotation,product(p.scale,t.position));
                t.rotation=unit(p.rotation*t.rotation);
                t.scale=product(p.scale,t.scale);
            }
        }
    }
    void load(int model){
        request=std::make_shared<Request>(model);
        pending.store(request);
    }
    int poll(){
        if(bones)return 1;
        const int status=request->status.load();
        if(status<=0)return status;
        const auto* header=request->data.get();
        const auto bytes=header[0];
        bone_count=int(header[2]);
        size=header[3];
        const auto count=header[4];
        section_count=int(header[5]);
        if(header[1]!=unsigned(request->model)||bytes>Request::capacity||
           bone_count<54||bone_count>int(bind.size())||section_count<=0||
           bytes!=58*sizeof(unsigned)+bone_count*sizeof(Bone)+size*sizeof(Vertex)+
                  count*sizeof(unsigned)+section_count*sizeof(Section))return -1;
        std::copy_n(header+6,indices.size(),indices.begin());
        const auto& rig=detail_rigs[request->model];
        if(rig.count!=bone_count||rig.mapped!=indices)return -1;
        bones=reinterpret_cast<const Bone*>(header+58);
        vertices=reinterpret_cast<const Vertex*>(bones+bone_count);
        triangles=reinterpret_cast<const unsigned*>(vertices+size);
        sections=reinterpret_cast<const Section*>(triangles+count);
        for(int i=0;i<bone_count;++i){
            const auto& b=bones[i];
            bind[i]={b.rotation,b.position,0,b.scale,0};
        }
        assemble(bind);
        distal.fill(-1);
        accessory.fill(false);
        for(int i=rig.start;i<rig.end;++i){
            const auto& bone=details[i];
            if(bone.group>=1&&bone.group<=3)accessory[bone.index]=true;
            if(bone.group!=4)continue;
            for(int digit=0;digit<10;++digit)
                if(bones[bone.index].parent==indices[24+3*digit])distal[digit]=bone.index;
        }
        return 1;
    }
    void release(){
        raster.reset();shown={};portraits={};audition=false;faceTab=-1;
        displayedWidth=displayedHeight=0;
        request.reset();
        solo=0;expression={};lastExpression={};tongue={};lastTongue={};
        std::vector<V3>().swap(shaped);
        bones=nullptr;vertices=nullptr;triangles=nullptr;sections=nullptr;
        std::vector<Point>().swap(points);
        std::vector<V3>().swap(skinned);
        std::vector<unsigned>().swap(pixels);
        std::vector<float>().swap(depth);
        width=height=0;
    }
    Point project(V3 point) const {
        const auto d=point-center;
        return {width*.5f+scale*dot(d,right),height*.5f-scale*dot(d,up),dot(d,front),{}};
    }
    void triangle(const Point& a,const Point& b,const Point& c,const Section& material,unsigned id,bool thumbnail){
        const float dx=b.x-a.x,dy=b.y-a.y,ex=c.x-a.x,ey=c.y-a.y;
        const float area=dx*ey-dy*ex;
        if(std::abs(area)<.001f)return;
        const int left=std::max(0,int(std::min({a.x,b.x,c.x})));
        const int top=std::max(0,int(std::min({a.y,b.y,c.y})));
        const int last=std::min(width-1,int(std::max({a.x,b.x,c.x})));
        const int bottom=std::min(height-1,int(std::max({a.y,b.y,c.y})));
        if(left>last||top>bottom)return;
        const float inv=1/area;
        float light=0;
        if(thumbnail){
            // Match Preview.hlsl without resizing the main GPU render targets.
            const float dzdx=((b.z-a.z)*ey-(c.z-a.z)*dy)*inv;
            const float dzdy=((c.z-a.z)*dx-(b.z-a.z)*ex)*inv;
            light=std::clamp(dot(unit(V3{-dzdx*scale,-dzdy*scale,1.f}),V3{-.38f,-.52f,.76f}),0.f,1.f);
        }
        for(int y=top;y<=bottom;++y)for(int x=left;x<=last;++x){
            const float u=((x+.5f-a.x)*ey-(y+.5f-a.y)*ex)*inv;
            const float v=((y+.5f-a.y)*dx-(x+.5f-a.x)*dy)*inv;
            if(u<0||v<0||u+v>1)continue;
            const float z=a.z+u*(b.z-a.z)+v*(c.z-a.z);
            const int k=y*width+x;
            if(z<=depth[k])continue;
            depth[k]=z;hit[k]=id;
            const auto uv=a.uv+(b.uv-a.uv)*u+(c.uv-a.uv)*v;
            const unsigned rgba=material.texels[(int(uv.y*512+512)&511)*512+(int(uv.x*512+512)&511)];
            auto shade=[&](unsigned value){
                return thumbnail?std::min(255u,unsigned(value*(.68f+.42f*light)+3.f*light)):value;
            };
            pixels[k]=0xff000000u|(shade(rgba&255)<<16)|(shade((rgba>>8)&255)<<8)|shade((rgba>>16)&255);
        }
    }
    void prepare(const Skeleton& local,const JointOffsets& edits,int w,int h){
        if(tongue!=edits.tongue){tongue=edits.tongue;dirty=true;}
        if(expression!=edits.face){expression=edits.face;dirty=true;}
        std::copy_n(local.begin(),bone_count,world.begin());
        for(int i=0;i<bone_count;++i)unedited[i]=local[i].rotation;
        for(size_t j=0;j<indices.size();++j){
            auto& q=world[indices[j]].rotation;
            q=unit(q*euler(edits[j]));
        }
        world[indices[0]].position=world[indices[0]].position+edits.pelvis;
        apply_skirt(world.data(),edits);
        for(int i=0;i<edits.used;++i){
            const auto& change=edits.changes[i];
            auto& t=world[change.index];
            t.rotation=unit(t.rotation*euler(change.rotation));
            t.position=t.position+change.shift;
        }
        if(edits.fabric)simulate_fabric(world.data(),request->model);
        assemble(world);
        dirty=dirty||width!=w||height!=h;
        width=w;height=h;
        if(palmSide){
            int first=palmSide==1?22:37;
            auto wrist=world[indices[palmSide==1?9:13]].position;
            auto knuckle=[&](int digit){
                int j=first+digit*3;
                return world[indices[j+int(distal[(j-22)/3]>=0)]].position;
            };
            auto middle=knuckle(2);
            auto vertical=unit(middle-wrist);
            auto normal=unit(cross(vertical,knuckle(4)-knuckle(1)))*(palmSide==1?1.f:-1.f);
            if(length(normal)>.9f)palmBasis={unit(cross(normal,vertical)),normal,vertical};
            center=middle;
            focus=-2;
            zoom=std::clamp(190.f/std::max(16.f,length(middle-wrist)*2.75f),5.f,12.f);
            palmSide=0;
        }
        if(focus>=0)center=world[focus>=52?focus-52:indices[focus]].position;
        else if(focus==-1){
            auto low=world[indices[0]].position,high=low;
            for(int j=0;j<22;++j){
                const auto p=world[indices[j]].position;
                low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
                high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
            }
            // Tall hats, ears and floating accessories extend beyond the editable joints.
            skin_model();
            low.z-=14;high.z+=28;
            low.x-=20;high.x+=20;
            for(const auto& p:skinned){
                high.z=std::max(high.z,p.z+5);
                low.z=std::min(low.z,p.z-5);
                low.x=std::min(low.x,p.x-5);
                high.x=std::max(high.x,p.x+5);
            }
            center=(low+high)*.5f;
            zoom=190.f/std::max({115.f,high.z-low.z,(high.x-low.x)*h/w});
            focus=-2;
        }
        right={-std::cos(yaw),-std::sin(yaw),0};
        front={std::sin(yaw)*std::cos(pitch),-std::cos(yaw)*std::cos(pitch),std::sin(pitch)};
        auto inView=[&](V3 dir){return palmBasis[0]*dir.x+palmBasis[1]*dir.y+palmBasis[2]*dir.z;};
        right=inView(right);front=inView(front);
        up=cross(right,front);
        scale=height*zoom/190.f;
    }
    void skin_model(){
        std::copy_n(world.begin(),bone_count,base.begin());
        skinned.resize(size);
        struct Skin {
            V3 x,y,z,offset;
            V3 transform(V3 v) const {return offset+x*v.x+y*v.y+z*v.z;}
        };
        std::array<Skin,512> skin{};
        for(size_t i=0;i<size_t(bone_count);++i){
            const auto& ref=bind[i];
            const auto& t=world[i];
            const V3 ratio{t.scale.x/ref.scale.x,t.scale.y/ref.scale.y,t.scale.z/ref.scale.z};
            const auto direction=[&](V3 axis){
                return rotate(t.rotation,product(rotate(inverse(ref.rotation),axis),ratio));
            };
            auto& m=skin[i];
            m={direction(axes[0]),direction(axes[1]),direction(axes[2]),{}};
            m.offset=t.position-m.transform(ref.position);
        }
        if(lastExpression!=expression||lastTongue!=tongue){
            lastTongue=tongue;
            lastExpression=expression;
            shaped.clear();
            if(tongue[0]&&request->model<int(std::size(oralRanges))){
                shaped.resize(size);
                for(unsigned i=0;i<size;++i)shaped[i]=vertices[i].point;
                const auto range=oralRanges[request->model];
                const float reach=tongue[0]*.01f,curl=tongue[1]*.01f;
                for(int j=0;j<range.count;++j){
                    const auto& d=oralDeltas[range.start+j];
                    shaped[d.index]=shaped[d.index]+(V3{d.dx,d.dy,d.dz}+V3{d.cx,d.cy,d.cz}*curl+
                        V3{d.sx,d.sy,d.sz}*(tongue[2]*.01f)+V3{d.ax,d.ay,d.az}*(tongue[3]*.01f)+
                        V3{d.rx,d.ry,d.rz}*(tongue[4]*.01f))*reach;
                }
            }
            for(size_t k=0;k<expression.size();++k)if(expression[k]>0){
                if(shaped.empty()){
                    shaped.resize(size);
                    for(unsigned i=0;i<size;++i)shaped[i]=vertices[i].point;
                }
                for(const auto& d:request->shapesByChannel[k])
                    shaped[d.index]=shaped[d.index]+d.offset*expression[k];
            }
        }
        for(unsigned i=0;i<size;++i){
            const auto& v=vertices[i];
            const auto original=shaped.empty()?v.point:shaped[i];
            V3 p{};
            for(int j=0;j<4 && v.weight[j]>0;++j)
                p=p+skin[int(v.bone[j])].transform(original)*v.weight[j];
            skinned[i]=p;
        }
    }
    void render(bool thumbnail=false){
        const int w=width,h=height;
        const bool pose_changed=lastTongue!=tongue||lastExpression!=expression||skinned.empty()||std::memcmp(base.data(),world.data(),bone_count*sizeof(Transform))!=0;
        if(!dirty&&!pose_changed)return;
        dirty=false;
        pixels.resize(w*h);hit.resize(w*h);
        points.resize(size);
        if(thumbnail){
            // Portraits use the bind pose. Project sparse morph deltas without skinning the body.
            for(unsigned i=0;i<size;++i){
                points[i]=project(vertices[i].point);
                points[i].uv=vertices[i].uv;
            }
            for(size_t k=0;k<expression.size();++k)if(expression[k]>0){
                for(const auto& d:request->shapesByChannel[k]){
                    auto& p=points[d.index];
                    p.x+=scale*d.offset.x*expression[k];
                    p.y-=scale*d.offset.z*expression[k];
                    p.z+=d.offset.y*expression[k];
                }
            }
        }else{
            if(pose_changed)skin_model();
            for(unsigned i=0;i<size;++i){
                points[i]=project(skinned[i]);points[i].uv=vertices[i].uv;
            }
        }
        if(solo){
            int wrist=indices[solo==1?9:13];
            for(int i=0;i<bone_count;++i)handBones[i]=i==wrist||(i>0&&handBones[bones[i].parent]);
        }
        if(!thumbnail&&hardware())return;
        depth.assign(w*h,-1e8f);
        std::fill(hit.begin(),hit.end(),0);
        std::fill(pixels.begin(),pixels.end(),0);
        auto inHand=[&](unsigned i){return handBones[int(vertices[triangles[i]].bone[0])];};
        for(int s=0;s<section_count;++s){
            const auto& section=sections[s];
            for(unsigned i=section.start;i<section.start+section.count;i+=3){
                if(thumbnail){
                    const auto& a=points[triangles[i]];
                    const auto& b=points[triangles[i+1]];
                    const auto& c=points[triangles[i+2]];
                    if((a.y>=h&&b.y>=h&&c.y>=h)||(a.y<0&&b.y<0&&c.y<0))continue;
                }
                if(solo&&!inHand(i)&&!inHand(i+1)&&!inHand(i+2))continue;
                triangle(points[triangles[i]],points[triangles[i+1]],points[triangles[i+2]],section,i+1,thumbnail);
            }
        }
    }
};
// Exchange poses and finished images under the lock. Rasterize outside it.
struct Raster {
    Viewport worker;
    std::shared_ptr<FaceCard> portrait;
    bool portraitBusy{};
    Viewport::Screen finished;
    std::mutex mutex;
    Skeleton pose{};
    int solo{};
    wuwa_live_pose::FaceWeights expression{};
    std::array<int,5> tongue{};
    V3 center{},right{},up{},front{};
    int width{},height{},readyWidth{},readyHeight{};
    float scale{};
    bool requested{};
    std::vector<unsigned> ready;
};
inline std::atomic<std::shared_ptr<Raster>> raster_pending;
// One pending thumbnail per viewport. The main view always wins the next wakeup.
inline ImTextureID Viewport::portrait(int index,const FaceWeights& weights){
    if(!raster)return 0;
    auto& card=portraits[index];
    if(!card||card->weights!=weights){
        card=std::make_shared<FaceCard>();
        card->weights=weights;
    }
    std::scoped_lock lock(raster->mutex);
    if(!card->pixels.empty())return reinterpret_cast<std::uintptr_t>(card.get());
    if(!raster->portraitBusy&&!raster->portrait)raster->portrait=card;
    return 0;
}
inline bool Viewport::acquire(){
    if(!raster)return false;
    auto& job=*raster;
    std::scoped_lock lock(job.mutex);
    if(job.readyWidth==width&&job.readyHeight==height){
        job.ready.swap(pixels);
        std::swap(shown,job.finished);
        job.readyWidth=job.readyHeight=0;
        displayedWidth=width;displayedHeight=height;
    }
    return displayedWidth==width&&displayedHeight==height&&shown.solo==solo;
}
inline bool Viewport::present(){
    if(!raster){
        raster=std::make_shared<Raster>();
        raster->worker.request=request;
        if(raster->worker.poll()!=1)return false;
    }
    auto& job=*raster;
    const bool changed=dirty||std::memcmp(base.data(),world.data(),bone_count*sizeof(Transform))!=0;
    bool pendingPortrait=false;
    {
        std::scoped_lock lock(job.mutex);
        pendingPortrait=bool(job.portrait);
        if(changed){
            dirty=false;
            std::copy_n(world.begin(),bone_count,base.begin());
            std::copy_n(world.begin(),bone_count,job.pose.begin());
            job.solo=solo;job.expression=expression;job.tongue=tongue;
            job.center=center;job.right=right;job.up=up;job.front=front;
            job.width=width;job.height=height;job.scale=scale;
            job.requested=true;
        }

    }
    if(changed||pendingPortrait){
        raster_pending.store(raster);
        notify_raster();
    }
    return displayedWidth==width&&displayedHeight==height&&shown.solo==solo;
}
// Lightweight portrait-only scheduler for Timeline 3D face thumbnail picker:
// renders 112x112 CPU FaceCards on the background worker without triggering a main-viewport raster.
inline bool Viewport::pump_portraits(){
    if(!request)return false;
    if(!raster){
        raster=std::make_shared<Raster>();
        raster->worker.request=request;
        if(raster->worker.poll()!=1){raster.reset();return false;}
    }
    bool pendingPortrait=false;
    {
        std::scoped_lock lock(raster->mutex);
        pendingPortrait=bool(raster->portrait)&&!raster->portraitBusy;
    }
    if(pendingPortrait){
        raster_pending.store(raster);
        notify_raster();
    }
    return true;
}
}
