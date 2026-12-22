// Each common edge defines a hinge. Preserve authored pleats in the bind pose.
struct Hinge {
    int a,b,c,d;
    float limit;
    template<class Point> float evaluate(Point point,V3* grad=nullptr) const {
        V3 edge=point(b)-point(a),u=point(c)-point(a),v=point(d)-point(a);
        float sq=dot(edge,edge);
        if(sq<.01f)return -1;
        float t0=dot(u,edge)/sq,t1=dot(v,edge)/sq;
        u=u-edge*t0;v=v-edge*t1;
        #ifdef FAST
        if(grad&&dot(u,v)<=0)return -1;
#endif
        float l=length(u),r=length(v);
        if(l<.1f||r<.1f)return -1;
        u=u*(1/l);v=v*(1/r);
        float cosAngle=dot(u,v);
        if(grad&&cosAngle>limit){
            grad[2]=(u*cosAngle-v)*(1/l);
            grad[3]=(v*cosAngle-u)*(1/r);
            grad[1]=grad[2]*(-t0)+grad[3]*(-t1);
            grad[0]=(grad[1]+grad[2]+grad[3])*(-1.f);
        }
        return cosAngle;
    }
};
vector<Hinge> hingesFor(const Surface& surf){
    std::map<std::pair<int,int>,vector<int>> edges;
    for(int i=1;i<Leg;i++)for(auto face:surf.layer[i].faces)
        for(int j=0;j<3;j++)edges[std::minmax(face[j],face[(j+1)%3])].push_back(face[(j+2)%3]);
    vector<Hinge> hinges;
    for(auto& [edge,tips]:edges)if(tips.size()==2){
        Hinge h{edge.first,edge.second,tips[0],tips[1],0};
        float rest=h.evaluate([&](int j){return surf.source.samples[j].rest;});
        h.limit=std::max(.65f,rest+.12f);
        if(h.limit<.98f)hinges.push_back(h);
    }
    return hinges;
}
