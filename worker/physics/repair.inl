// Revisit only frames near a remaining contact, starting at the blended pose.
vector<Hit> startHits(N);
parallelFrames(0,N,threads,[&](int f,int w){
    auto& x=pool[w];
    x.prepare(g,work.data()+f*g.count);
    x.mesh.update(sel.surf,x.pose);
    startHits[f]=x.audit(sel);
});
vector<int> selected;
for(int f=0;f<N;f++){
    for(int j=std::max(f-7,0);j<=std::min(f+7,N-1);j++)
        if(startHits[j].leg>0){selected.push_back(f);break;}
}

const int refinements=10;
using RowCost=std::array<float,refinements+1>;
vector<RowCost> losses(N);
vector<vector<Q>> poses(refinements+1,vector<Q>(N*sel.active.size()));
std::fill(impulse.begin(),impulse.end(),V3{});
for(int iteration=0;iteration<=refinements;iteration++){
    parallelFrames(0,int(selected.size()),threads,[&](int idx,int w){
        int f=selected[idx];
        auto& x=pool[w];
        auto local=work.data()+f*g.count;
        x.prepare(g,local);
        x.mesh.update(sel.surf,x.pose);
        auto before=startHits[f];
        auto now=iteration?x.audit(sel):before;
        auto cost=[](double val,double orig){
            if(val<=0)return 0.f;
            return float((orig>0?10:100)+std::sqrt(val)+std::max(0.,val-orig)*1.5);
        };
        losses[f][iteration]=cost(now.leg,before.leg)+cost(now.cloth,before.cloth)
          +cost(now.fold,before.fold)+.035f*now.nearCount+.4f*now.below+.08f*iteration;
        for(size_t j=0;j<sel.active.size();j++)poses[iteration][f*sel.active.size()+j]=local[sel.active[j]].rotation;
        if(iteration==refinements)return;
        auto step=impulse.data()+f*g.count;
        if(now.leg>0)x.solve(g,sel,step,1.2f,nullptr,peerAt(f),true);
        else for(int b:sel.active)step[b]={};
    });
    if(iteration==refinements)break;
    for(int f:selected)for(int b:sel.active){
        V3 v{};
        for(int k=-4;k<=4;k++)v=v+impulse[std::clamp(f+k,0,N-1)*g.count+b]*float(5-std::abs(k));
        auto& q=work[f*g.count+b].rotation;
        q=unit(q*rotation(v*(.85f/25)));
    }
}
vector<std::array<int,refinements+1>> back(N);
for(int f=1;f<N;f++)for(int k=0;k<=refinements;k++){
    float best=1.e30f;
    for(int j=0;j<=refinements;j++){
        float score=losses[f-1][j]+1.1f*(k-j)*(k-j);
        if(score<best){best=score;back[f][k]=j;}
    }
    losses[f][k]+=best;
}
vector<int> pick(N);
pick.back()=int(std::min_element(losses.back().begin(),losses.back().end())-losses.back().begin());
for(int f=N-1;f>0;f--)pick[f-1]=back[f][pick[f]];
vector<V3> shift(N*sel.active.size());
for(int f:selected)for(size_t j=0;j<sel.active.size();j++){
    int i=f*g.count+sel.active[j];
    auto pos=f*sel.active.size()+j;
    shift[pos]=logRotation(inverse(poses[0][pos])*poses[pick[f]][pos]);
    work[i].rotation=poses[0][pos];
}


for(int f:selected)for(size_t j=0;j<sel.active.size();j++){
    V3 avg{};
    constexpr float kernel[]={1,6,15,20,15,6,1};
    for(int k=-3;k<=3;k++)
        avg=avg+shift[std::clamp(f+k,0,N-1)*sel.active.size()+j]*kernel[k+3];
    auto& q=work[f*g.count+sel.active[j]].rotation;
    q=unit(q*rotation(avg*(1.f/64.f)));
}
