#pragma once
#include "DrapeInput.hpp"

namespace drape {
// The polar limb sections leave gaps around the ankle, toes and folded
// knees. Add pressure at the actual cloth triangle, including its interior.
// This pass works on posed skin samples, never on undeformed bind AABBs.
struct Bounds {
    V3 lo,hi;
    void grow(V3 p){
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
};
inline float coord(V3 v,int i){return i==0?v.x:i==1?v.y:v.z;}
struct Cluster {
    int first,last,right,after;
};
struct Topology {
    vector<Cluster> nodes;
    vector<Triangle> faces;
    explicit Topology(const SolveData& d,const Profile& s):faces(s.panels){
        assert(s.cloth.size()==d.samples.size()&&!faces.empty());
        build(d.samples,0,int(faces.size()));
    }
    int build(const vector<Sample>& rest,int first,int last){
        int k=int(nodes.size());
        nodes.push_back({first,last,0,0});
        if(last-first>5){
            auto center=[&](Triangle t){return rest[t[0]].rest+rest[t[1]].rest+rest[t[2]].rest;};
            V3 v=center(faces[first]);
            Bounds box{v,v};
            for(int i=first+1;i<last;++i)box.grow(center(faces[i]));
            V3 ext=box.hi-box.lo;
            int ax=ext.x>ext.y?0:1;
            if(ext.z>coord(ext,ax))ax=2;
            int mid=(first+last)/2;
            std::nth_element(faces.begin()+first,faces.begin()+mid,faces.begin()+last,
                [&](Triangle a,Triangle b){return coord(center(a),ax)<coord(center(b),ax);});
            build(rest,first,mid);
            int right=build(rest,mid,last);
            nodes[k].right=right;
        }
        nodes[k].after=int(nodes.size());
        return k;
    }
};
// Return the barycentric weights of the nearest point on a closed triangle.
inline V3 closest(V3 a,V3 b,V3 c,V3 point){
    V3 ab=b-a,ac=c-a,ap=point-a;
    float d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0&&d2<=0)return {1,0,0};
    V3 bp=point-b;
    float d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0&&d4<=d3)return {0,1,0};
    float vc=d1*d4-d3*d2;
    if(vc<=0&&d1>=0&&d3<=0){
        float u=d1/std::max(1e-12f,d1-d3);return {1-u,u,0};
    }
    V3 cp=point-c;
    float d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0&&d5<=d6)return {0,0,1};
    float vb=d5*d2-d1*d6;
    if(vb<=0&&d2>=0&&d6<=0){
        float u=d2/std::max(1e-12f,d2-d6);return {1-u,0,u};
    }
    float va=d3*d6-d5*d4;
    if(va<=0&&d4>=d3&&d5>=d6){
        float u=(d4-d3)/std::max(1e-12f,d4-d3+d5-d6);return {0,1-u,u};
    }
    float den=1.f/std::max(1e-12f,va+vb+vc);
    return {1.f-(vb+vc)*den,vb*den,vc*den};
}
struct Pressure {
    V3 bary{},direction{};
    float depth=-.4f;
    bool partner=false;
};
struct CollisionFit {
    const Profile& mine;
    const Motion* other;
    Topology tree;
    explicit CollisionFit(const SolveData& d):mine(d.profile),other(d.other),tree(d,mine){}
};
struct MeshScratch {
    struct Block {
        __m128 lo,hi;
        void grow(__m128 p){lo=_mm_min_ps(lo,p);hi=_mm_max_ps(hi,p);}
        bool overlaps(__m128 center,__m128 radius)const{
            auto below=_mm_cmplt_ps(center,_mm_sub_ps(lo,radius));
            auto above=_mm_cmpgt_ps(center,_mm_add_ps(hi,radius));
            return !_mm_movemask_ps(_mm_or_ps(below,above));
        }
    };
    vector<Block> box;
    vector<__m128> vertices;
    vector<Pressure> pressure;
    vector<V3> points,normals;
    void refit(const Topology& tree,const vector<V3>& x){
        box.resize(tree.nodes.size());
        vertices.resize(x.size());
        for(size_t i=0;i<x.size();++i)vertices[i]=packed(x[i]);
        pressure.assign(tree.faces.size(),Pressure{});
        for(int i=int(box.size())-1;i>=0;--i){
            const auto& node=tree.nodes[i];
            if(node.right){
                box[i]=box[i+1];box[i].grow(box[node.right].lo);box[i].grow(box[node.right].hi);
            }else{
                auto a=vertices[tree.faces[node.first][0]];
                box[i]={a,a};
                for(int j=node.first;j<node.last;++j)for(int k:tree.faces[j])box[i].grow(vertices[k]);
            }
        }
    }
    void query(const Topology& tree,const vector<V3>& x,V3 p,V3 n,bool partner){
        const float inset=1.15f;
        const V3 center=p-n*inset;
        const float margin=partner?.85f:.62f;
        const float radius=inset+margin+.4f;
        const auto c4=packed(center),r4=_mm_set1_ps(radius);
        for(int k=0;k<int(box.size());){
            const auto& node=tree.nodes[k];
            if(!box[k].overlaps(c4,r4)){k=node.after;continue;}
            ++k;
            if(node.right)continue;
            for(int j=node.first;j<node.last;++j){
                auto [u,v,w]=tree.faces[j];
                auto pa=vertices[u],pb=vertices[v],pc=vertices[w];
                Block face{_mm_min_ps(pa,_mm_min_ps(pb,pc)),_mm_max_ps(pa,_mm_max_ps(pb,pc))};
                // A farther support cannot improve this face. Widen the
                // interval slightly for the barycentric reconstruction.
                const float reach=inset+margin-pressure[j].depth+.001f;
                if(!face.overlaps(c4,_mm_set1_ps(reach)))continue;
                V3 a=x[u],b=x[v],c=x[w];
                V3 weight=closest(a,b,c,center);
                V3 offset=a*weight.x+b*weight.y+c*weight.z-center;
                float sq=dot(offset,offset);
                if(sq>radius*radius)continue;
                float len=std::sqrt(sq);
                float depth=inset+margin-len;
                if(depth<=pressure[j].depth)continue;
                V3 outward=unit(offset);
                // A support deep inside the clothing must not pull the cloth
                // through the limb to the opposite side.
                float align=dot(outward,n);
                if(align<-.1f&&len>.85f)continue;
                pressure[j]={weight,unit(outward*std::clamp(align,0.f,1.f)+n*.48f),depth,partner};
            }
        }
    }
    void project(const CollisionFit& fit,const SolveData& d,const vector<V3>& x,int f,bool partner){
        if(partner&&d.peer<0)return;
        const Profile& body=partner?fit.other->profile:fit.mine;
        const Skinning* poses=partner?fit.other->skin.data()+fit.other->count*f:d.skin.data()+d.rig*f;
        const auto& a=d.frame[f];
        Q rot=partner?a.inverseHip*d.fromPeer:a.inverseHip;
        const V3 origin=rotate(a.inverseHip,a.hip);
        points.resize(body.legs.size());normals.resize(body.legs.size());
        for(size_t j=0;j<body.legs.size();++j){
            auto& v=body.legs[j];
            V3 p{},n{};
            for(int h=0;h<4;++h)if(v.weight[h]>0){
                const auto& m=poses[int(v.bone[h])];
                p=p+(rotate(m.rot,v.pos)+m.translation)*v.weight[h];
                n=n+rotate(m.rot,v.normal)*v.weight[h];
            }
            points[j]=rotate(rot,p)-origin;
            normals[j]=rotate(rot,n);
        }
        for(auto [u,v,w]:body.cloud){
            V3 p=(points[u]+points[v]+points[w])*(1.f/3.f);
            if(!box[0].overlaps(packed(p),_mm_set1_ps(3.7f)))continue;
            query(fit.tree,x,p,unit(normals[u]+normals[v]+normals[w]),partner);
        }
    }
};
}
