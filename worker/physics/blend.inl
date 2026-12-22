// Choose a continuous strength curve over the clip, including the unchanged pose.
constexpr int K=7;
using Costs=std::array<double,K>;
vector<Costs> costs(N);
vector<std::array<int,K>> parent(N);
vector<float> strength(N);
auto blend=[&](int f,float alpha,Transform* local){
    int start=f*g.count;
    std::copy_n(baseline.data()+start,g.count,local);
    for(int b:sel.active)local[b].rotation=slerp(baseline[start+b].rotation,work[start+b].rotation,alpha);
};
parallelFrames(0,N,threads,[&](int f,int w){
    auto& x=pool[w];
    x.local.resize(g.count);
    Hit base{};
    for(int k=0;k<K;k++){
        blend(f,k/float(K-1),x.local.data());
        x.prepare(g,x.local.data());
#ifdef FAST
        x.mesh.update(sel.surf,x.pose,k?&sel.verts:nullptr);
#else
        x.mesh.update(sel.surf,x.pose);
#endif
        auto h=x.audit(sel);
        if(!k)base=h;
        auto penalty=[](double len,double old){
            return (len>0?(old>0?8.:35.):0.)+std::sqrt(len)+1.25*std::max(0.,len-old);
        };
        costs[f][k]=penalty(h.leg,base.leg)+penalty(h.cloth,base.cloth)+penalty(h.fold,base.fold)+2.*std::max(0.,h.fold-base.fold)
                    +.04*h.nearCount+.25*h.below+.075*(6-k)*(6-k);
    }
});
for(int f=1;f<N;f++)for(int k=0;k<K;k++){
    double best=1.e30;
    for(int j=std::max(0,k-1);j<=std::min(K-1,k+1);j++){
        double value=costs[f-1][j]+(j==k?0.:2.);
        if(value<best){best=value;parent[f][k]=j;}
    }
    costs[f][k]+=best;
}
int key=int(std::min_element(costs.back().begin(),costs.back().end())-costs.back().begin());
for(int f=N-1;f>=0;f--){
    strength[f]=key/float(K-1);
    key=parent[f][key];
}
for(int f=0;f<N;f++){
    float a=0;
    for(int j=-3;j<=3;j++)a+=strength[std::clamp(f+j,0,N-1)]*(4-std::abs(j))/16;
    for(int b:sel.active){
        int i=f*g.count+b;
        work[i].rotation=slerp(baseline[i].rotation,work[i].rotation,a);
    }
}



// Filter only the correction, never the original dance.
auto filtered=work;
for(int bone:sel.active){
    vector<V3> residual(N);
    for(int f=0;f<N;f++){
        int i=f*g.count+bone;
        residual[f]=logRotation(inverse(baseline[i].rotation)*work[i].rotation);
    }
    for(int f=2;f<N-2;f++){
        int i=f*g.count+bone;
        auto avg=(residual[f]*6+(residual[f-1]+residual[f+1])*4+residual[f-2]+residual[f+2])*(1.f/16.f);
        filtered[i].rotation=unit(baseline[i].rotation*rotation(avg));
    }
}

// Keep smooth motion where it does not reopen a resolved contact.
// Fade the filter on adjacent frames to avoid one-frame switches.
vector<float> allowed(N,1.f);
parallelFrames(0,N,threads,[&](int f,int w){
    auto& x=pool[w];
    auto testPose=[&](const vector<Transform>& poses){
        x.prepare(g,poses.data()+f*g.count);
        x.mesh.update(sel.surf,x.pose);
        return x.audit(sel);
    };
    auto before=testPose(work),after=testPose(filtered);
    if((!before.leg&&after.leg)||(!before.cloth&&after.cloth)||(!before.fold&&after.fold))
        allowed[f]=0;
});
for(int f=0;f<N;f++){
    float amount=allowed[f];
    for(int d=-3;d<=3;d++)amount=std::min(amount,allowed[std::clamp(f+d,0,N-1)]+.25f*std::abs(d));
    if(amount>0)for(int b:sel.active){
        int i=f*g.count+b;
        work[i].rotation=slerp(work[i].rotation,filtered[i].rotation,amount);
    }
}
