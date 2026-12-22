// Smooth the added layer only. Back off locally when a previously clear
// pose gains a cut, keeping hair and the body outside this adjustment.
const auto width=sel.active.size();
vector<V3> correction(width*N);
for(int f=0;f<N;f++)for(size_t k=0;k<width;k++){
    int j=f*g.count+sel.active[k];
    correction[f*width+k]=logRotation(inverse(baseline[j].rotation)*work[j].rotation);
}
for(int f=2;f<N-2;f++)for(size_t k=0;k<width;k++){
    int j=f*g.count+sel.active[k];
    size_t i=f*width+k;
    auto avg=(correction[i]*6+(correction[i-width]+correction[i+width])*4
              +correction[i-width*2]+correction[i+width*2])*(1.f/16);
    work[j].rotation=unit(baseline[j].rotation*rotation(avg));
}
vector<float> cap(N,1.f),current(N,1.f);
auto targetPose=work;
vector<int> pending(N);
std::iota(pending.begin(),pending.end(),0);
for(int cycle=0;cycle<5&&!pending.empty();cycle++){
    parallelFrames(0,int(pending.size()),threads,[&](int index,int w){
        int f=pending[index];
        auto& x=pool[w];
        auto apply=[&](float a){
            for(int b:sel.active){
                int i=f*g.count+b;
                work[i].rotation=a==0?baseline[i].rotation:slerp(baseline[i].rotation,targetPose[i].rotation,a);
            }
        };
        while(current[f]>0){
            x.prepare(g,work.data()+f*g.count);
            x.mesh.update(sel.surf,x.pose);
            auto h=x.audit(sel);
            auto before=originalHits[f];
            if((before.leg||!h.leg)&&(before.cloth||!h.cloth)&&(before.fold||!h.fold))break;
            current[f]=cycle==4?0.f:std::max(0.f,current[f]-.2f);
            cap[f]=current[f];
            apply(current[f]);
        }
    });
    pending.clear();
    if(cycle==4)break;
    for(int f=0;f<N;f++){
        float a=1.f;
        for(int k=-6;k<=6;k++){
            float ceiling=cap[std::clamp(f+k,0,N-1)];
            a=std::min(a,ceiling+(1-ceiling)*smooth_weight(std::abs(k)/6.f));
        }
        if(a>=current[f])continue;
        current[f]=a;
        for(int b:sel.active){
            int i=f*g.count+b;
            work[i].rotation=slerp(baseline[i].rotation,targetPose[i].rotation,a);
        }
        pending.push_back(f);
    }
}
