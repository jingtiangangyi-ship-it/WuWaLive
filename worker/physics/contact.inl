// The closest proxy may belong to the opposite leg. Use the intersected
// triangle's own side and segment to orient its contact plane.
V3 center=(mesh.p[right[0]]+mesh.p[right[1]]+mesh.p[right[2]])*(1.f/3);
V3 restCenter=(pts[right[0]].rest+pts[right[1]].rest+pts[right[2]].rest)*(1.f/3);

auto* bones=g.model.rig.index.data()+16;
float best=1.e10f;
V3 radial{};
for(int segment=0;segment<7;segment++){
    if(segment==3)continue;
    V3 base=g.rest[bones[segment]].position;
    V3 axis=g.rest[bones[segment+1]].position-base;
    float fraction=std::clamp(dot(restCenter-base,axis)/std::max(.001f,dot(axis,axis)),0.f,1.f);
    V3 offset=restCenter-base-axis*fraction;
    if(dot(offset,offset)<best){
        best=dot(offset,offset);
        auto jointStart=pose.world[bones[segment]].position,bp=pose.world[bones[segment+1]].position;
        radial=center-jointStart-(bp-jointStart)*fraction;
    }
}
V3 normal=unit(cross(mesh.p[right[1]]-mesh.p[right[0]],mesh.p[right[2]]-mesh.p[right[0]]));
if(dot(normal,radial)<0)normal=normal*(-1.f);
normal=unit(normal+unit(radial)*.7f);
for(int vertex:left){
    float depth=dot(center-mesh.p[vertex],normal)+.9f;
    if(depth>0)push(g,sel,vertex,normal,std::min(depth,3.f),28.f);
}


