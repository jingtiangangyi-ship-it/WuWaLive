void correct(const Take& take,int side,const Selection& sel,Track& track,
             const Track& original,const Track& input,int start,int end,int halo){
    const auto& g=take.actors[side];
    const int first=std::max(0,start-halo);
    const int N=std::min(take.clip.frames,end+halo)-first;
    constexpr float room=3.8f;
    int count=int(sel.surf.source.samples.size());
    vector<Worker> pool(threads,Worker(g.count));
    vector<Transform> baseline(N*g.count),work(N*g.count);
    vector<Hit> originalHits(N);
    auto hands=std::make_unique<dance::LiveFabric[]>(threads);
    vector<Body> partner;
    if(take.clip.sides()==2){
        const auto& other=take.actors[1-side];
        partner.resize(N);
        parallelFrames(0,N,threads,[&](int f,int w){
            auto& x=pool[w];
            x.local.resize(other.count);
            take.pose(first+f,1-side,take.clip.fabric[1-side],x.local.data(),hands[w]);
            x.prepare(other,x.local.data());
            partner[f]=x.pose.legs;
        });
    }
    auto peerAt=[&](int f)->const Body* {return partner.empty()?nullptr:&partner[f];};
    parallelFrames(0,N,threads,[&](int f,int w){
        auto local=baseline.data()+f*g.count;
        take.pose(first+f,side,original,local,hands[w]);
        {
            auto& x=pool[w];
            x.prepare(g,local);
            x.mesh.update(sel.surf,x.pose);
            originalHits[f]=x.audit(sel);
            take.pose(first+f,side,input,work.data()+f*g.count,hands[w]);
        }
    });
    vector<V3> swept,impulse(g.count*N);
    for(int pass=0;pass<14;pass++){
        const bool sweeping=pass%3==0;
        if(sweeping){
            swept.resize(N*count);
            parallelFrames(0,N,threads,[&](int f,int w){
                pool[w].prepare(g,work.data()+f*g.count);
                auto& pose=pool[w].pose;
                for(int j=0;j<count;j++)swept[f*count+j]=skin(sel.surf.source.samples[j],pose.skinning);
            });
        }
        parallelFrames(0,N,threads,[&](int f,int w){
            auto& x=pool[w];
            x.prepare(g,work.data()+f*g.count);
            #ifdef FAST
            x.mesh.update(sel.surf,x.pose,nullptr,sweeping?swept.data()+f*count:nullptr);
#else
            x.mesh.update(sel.surf,x.pose);
#endif
            x.solve(g,sel,impulse.data()+f*g.count,room,!sweeping||!f?nullptr:swept.data()+(f-1)*count,peerAt(f));
        });
        for(int f=0;f<N;f++)for(int b:sel.active){
            V3 v{};
            for(int k=-7;k<=7;k++)v=v+impulse[std::clamp(f+k,0,N-1)*g.count+b]*float(8-std::abs(k));
            auto& q=work[f*g.count+b].rotation;
            q=unit(q*rotation(v*(.7f/64)));
        }

    }
    #include "blend.inl"
    #include "repair.inl"
    {
        #include "release.inl"
    }
    for(int b:sel.active){
        auto column=std::find(track.bones.begin(),track.bones.end(),b);
        if(column==track.bones.end())throw std::runtime_error("Missing cloth column");
        size_t k=column-track.bones.begin();
        for(int f=start;f<end;f++)track.values[f*track.bones.size()+k]=work[(f-first)*g.count+b].rotation;
    }
}
