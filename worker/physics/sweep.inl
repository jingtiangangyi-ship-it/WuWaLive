// Vertex vs moving triangle for a linearly interpolated frame interval.
// Split the cubic signed volume at its extrema before isolating each crossing.
bool crossed(const V3* a,const V3* b,int vertex,Triangle tri,V3& normal){
    auto [i,j,k]=tri;
    auto p=a[vertex]-a[i],u=a[j]-a[i],v=a[k]-a[i];
    auto dp=b[vertex]-b[i]-p,du=b[j]-b[i]-u,dv=b[k]-b[i]-v;
    auto n0=cross(u,v),n1=cross(u,dv)+cross(du,v),n2=cross(du,dv);
    double c0=dot(p,n0),c1=dot(dp,n0)+dot(p,n1),c2=dot(dp,n1)+dot(p,n2),c3=dot(dp,n2);
    auto volume=[&](double t){return ((c3*t+c2)*t+c1)*t+c0;};
    double split[4]={0};int size=1;
    auto add=[&](double t){if(t>0&&t<1)split[size++]=t;};
    if(std::abs(c3)<1.e-10){
        if(std::abs(c2)>1.e-10)add(-c1/(2*c2));
    }else{
        double disc=c2*c2-3*c3*c1;
        if(disc>0){
            double d=std::sqrt(disc);
            add((-c2-d)/(3*c3));add((-c2+d)/(3*c3));
            if(size==3&&split[1]>split[2])std::swap(split[1],split[2]);
        }
    }
    split[size++]=1;
    for(int s=1;s<size;s++){
        double lo=split[s-1],hi=split[s],start=volume(lo);
        if(start*volume(hi)>=0)continue;
        for(int step=0;step<15;step++){
            double mid=(lo+hi)*.5;
            if(volume(mid)*start>0)lo=mid;else hi=mid;
        }
        float t=float((lo+hi)*.5);
        auto r=p+dp*t,e=u+du*t,h=v+dv*t,n=cross(e,h);
        float nn=dot(n,n);
        if(nn<1.e-8f)continue;
        float x=dot(cross(r,h),n),y=dot(cross(e,r),n);
        if(x<0||y<0||x+y>nn)continue;
        normal=unit(n)*(start>0?1.f:-1.f);
        return true;
    }
    return false;
}
struct Sweep{
    vector<Box> bounds,faces;
    template<class Callback> int run(const Selection& sel,const V3* a,const V3* b,Callback contact){
        const auto& leg=sel.surf.layer[Leg];
        bounds.resize(leg.nodes.size());faces.resize(leg.faces.size());
        for(size_t f=0;f<faces.size();f++){
            auto tri=leg.faces[f];
            auto& box=faces[f];
            box={a[tri[0]],a[tri[0]]};
            for(auto j:tri){box.add(a[j]);box.add(b[j]);}
        }
        for(int i=int(bounds.size())-1;i>=0;i--){
            auto nd=leg.nodes[i];
            if(nd.right){
                bounds[i]=bounds[nd.left];
                bounds[i].add(bounds[nd.right].lo);bounds[i].add(bounds[nd.right].hi);
            }else{
                bounds[i]=faces[nd.first];
                for(int k=nd.first+1;k<nd.last;k++){bounds[i].add(faces[k].lo);bounds[i].add(faces[k].hi);}
            }
        }
        int hits=0;
        for(int vertex:sel.verts){
            Box box{a[vertex],a[vertex]};box.add(b[vertex]);
            auto visit=[&](auto&& self,int i)->bool{
                if(!box.hits(bounds[i]))return false;
                auto nd=leg.nodes[i];
                if(nd.right)return self(self,nd.left)||self(self,nd.right);
                for(int k=nd.first;k<nd.last;k++)if(box.hits(faces[k])){
                    V3 n;
                    if(crossed(a,b,vertex,leg.faces[k],n)){contact(vertex,n);return true;}
                }
                return false;
            };
            if(visit(visit,0))++hits;
        }
        return hits;
    }
};
