#pragma once
// Offline .09 geometry routines adapted from .25 layers/Audit.hpp.
namespace layers {
#ifdef FAST
struct Box{
    __m128 lo,hi;
    Box()=default;
    Box(V3 a,V3 b):lo(packed(a)),hi(packed(b)){}
    void add(__m128 v){lo=_mm_min_ps(lo,v);hi=_mm_max_ps(hi,v);}
    void add(V3 v){add(packed(v));}
    bool hits(const Box& b)const{
        return !_mm_movemask_ps(_mm_or_ps(_mm_cmplt_ps(hi,b.lo),_mm_cmplt_ps(b.hi,lo)));
    }
    V3 span()const{
        auto d=std::bit_cast<std::array<float,4>>(_mm_sub_ps(hi,lo));
        return {d[0],d[1],d[2]};
    }
};
#else
struct Box{
    V3 lo,hi;
    V3 span()const{return hi-lo;}
    void add(V3 p){
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    bool hits(const Box& b)const{
        return hi.x>=b.lo.x&&lo.x<=b.hi.x&&hi.y>=b.lo.y&&lo.y<=b.hi.y&&hi.z>=b.lo.z&&lo.z<=b.hi.z;
    }
};
#endif
struct Section {
    struct Split {int first,last,left,right;};
    vector<Split> nodes;
    vector<Triangle> faces;
    int split(const Mesh& mesh,int a,int b){
        int key=int(nodes.size());
        nodes.push_back({a,b,0,0});
        if(b-a>6){
            auto center=[&](Triangle t){return mesh.samples[t[0]].rest+mesh.samples[t[1]].rest+mesh.samples[t[2]].rest;};
            auto p=center(faces[a]);
            Box box{p,p};
            for(int i=a+1;i<b;++i)box.add(center(faces[i]));
            auto span=box.span();
            int axis=span.x>span.y?0:1;
            if(coord(span,axis)<span.z)axis=2;
            int mid=(a+b)/2;
            std::nth_element(faces.begin()+a,faces.begin()+mid,faces.begin()+b,
                [&](Triangle lhs,Triangle rhs){return coord(center(lhs),axis)<coord(center(rhs),axis);});
            int left=split(mesh,a,mid),right=split(mesh,mid,b);
            nodes[key].left=left;nodes[key].right=right;
        }
        return key;
    }
};
struct Surface {
    Mesh source;
    std::array<Section,12> layer;
    Surface(const Garment& g):source({},g.model.id,g.count,true){
        for(auto t:source.triangles)layer[source.samples[t[0]].kind].faces.push_back(t);
        for(auto& piece:layer)if(!piece.faces.empty())piece.split(source,0,int(piece.faces.size()));
    }
};
struct PosedMesh {
    vector<V3> p;
    std::array<vector<Box>,12> boxes,faceBounds;
    void update(const Surface& model,const FramePose& actor,const vector<int>* moving=nullptr,const V3* ready=nullptr){
        p.resize(model.source.samples.size());
        if(ready)std::copy_n(ready,p.size(),p.data());
        else if(moving){
            for(int i:*moving)p[i]=skin(model.source.samples[i],actor.skinning);
        }else for(size_t i=0;i<p.size();++i)p[i]=skin(model.source.samples[i],actor.skinning);
        for(int k=1;k<12;++k){
            if(moving&&k==Leg)continue;
            const auto& layer=model.layer[k];
            auto& bounds=boxes[k];bounds.resize(layer.nodes.size());
            auto& tri=faceBounds[k];tri.resize(layer.faces.size());
            for(size_t i=0;i<tri.size();++i){
                auto [a,b,c]=layer.faces[i];
                tri[i]={p[a],p[a]};tri[i].add(p[b]);tri[i].add(p[c]);
            }
            for(int i=int(bounds.size())-1;i>=0;--i){
                auto nd=layer.nodes[i];
                if(nd.right){
                    bounds[i]=bounds[nd.left];bounds[i].add(bounds[nd.right].lo);bounds[i].add(bounds[nd.right].hi);
                }else{
                    bounds[i]=tri[nd.first];
                    for(int j=nd.first+1;j<nd.last;++j){bounds[i].add(tri[j].lo);bounds[i].add(tri[j].hi);}
                }
            }
        }
    }
};
// Intersect the two independently skinned triangles with the opposite
// planes. Count only the common nonzero interval, excluding coplanar seams.
inline float cut(const vector<V3>& a,Triangle x,const vector<V3>& b,Triangle y){
    // Use a common origin at a shared vertex. Two planes meeting along
    // a shared edge have no other intersection unless coplanar.
    if(&a==&b){
        int shared=0;
        for(int i=0;i<3;i++)for(int j=0;j<3;j++)if(x[i]==y[j]){
            if(++shared==2)return 0;
        }
        if(shared)for(int i=0;i<3;i++)for(int j=0;j<3;j++)if(x[i]==y[j]){
            std::swap(x[0],x[i]);std::swap(y[0],y[j]);
        }
    }
    V3 pa[3]={a[x[0]],a[x[1]],a[x[2]]};
    V3 pb[3]={b[y[0]],b[y[1]],b[y[2]]};
    auto na=cross(pa[1]-pa[0],pa[2]-pa[0]);
    auto nb=cross(pb[1]-pb[0],pb[2]-pb[0]);
    auto line=cross(na,nb);
    float len=length(line);
    if(len<1.e-6f)return 0;
    line=line*(1.f/len);
    auto interval=[&](V3* p,V3 normal,V3 origin,float& lo,float& hi){
        float d[3]{};
        for(int i=0;i<3;++i)d[i]=dot(p[i]-origin,normal);
        if(std::min({d[0],d[1],d[2]})>=-1.e-6f||std::max({d[0],d[1],d[2]})<=1.e-6f)return false;
        lo=1.e9f;hi=-1.e9f;
        for(int i=0;i<3;++i){
            const int j=(i+1)%3;
            if((d[i]>=0)==(d[j]>=0))continue;
            auto middle=p[i]+(p[j]-p[i])*(d[i]/(d[i]-d[j]));
            float value=dot(middle-pa[0],line);
            lo=std::min(lo,value);hi=std::max(hi,value);
        }
        return hi>lo;
    };
    float l0,r0,l1,r1;
    if(!interval(pa,nb,pb[0],l0,r0)||!interval(pb,na,pa[0],l1,r1))return 0;
    return std::max(0.f,std::min(r0,r1)-std::max(l0,l1));
}
struct Pair {
    const Section& tree;
    const PosedMesh& mesh;
    int k;
};
struct Metric {double length=0;int pairs=0;};
inline void measure(const Pair& a,int i,const Pair& b,int j,Metric& value){
    if(!a.mesh.boxes[a.k][i].hits(b.mesh.boxes[b.k][j]))return;
    auto x=a.tree.nodes[i],y=b.tree.nodes[j];
    if(x.right&&(!y.right||x.last-x.first>=y.last-y.first)){
        measure(a,x.left,b,j,value);measure(a,x.right,b,j,value);
    }else if(y.right){
        measure(a,i,b,y.left,value);measure(a,i,b,y.right,value);
    }else for(int h=x.first;h<x.last;++h)for(int f=y.first;f<y.last;++f){
        if(!a.mesh.faceBounds[a.k][h].hits(b.mesh.faceBounds[b.k][f]))continue;
        const float arc=cut(a.mesh.p,a.tree.faces[h],b.mesh.p,b.tree.faces[f]);
        if(arc>.005f){value.length+=arc;++value.pairs;}
    }
}

template<class F> void intersect(const Pair& a,int i,const Pair& b,int j,F& hit){
    if(!a.mesh.boxes[a.k][i].hits(b.mesh.boxes[b.k][j]))return;
    auto x=a.tree.nodes[i],y=b.tree.nodes[j];
    if(x.right&&(!y.right||x.last-x.first>=y.last-y.first)){
        intersect(a,x.left,b,j,hit);intersect(a,x.right,b,j,hit);
    }else if(y.right){
        intersect(a,i,b,y.left,hit);intersect(a,i,b,y.right,hit);
    }else for(int h=x.first;h<x.last;++h)for(int f=y.first;f<y.last;++f){
        if(!a.mesh.faceBounds[a.k][h].hits(b.mesh.faceBounds[b.k][f]))continue;
        const float arc=cut(a.mesh.p,a.tree.faces[h],b.mesh.p,b.tree.faces[f]);
        if(arc>.005f)hit(a.tree.faces[h],b.tree.faces[f],arc);
    }
}
}


