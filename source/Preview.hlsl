cbuffer Projection : register(b0) {
    float2 size;
    uint first;
    float scale;
}
struct Vertex { float3 p : POSITION; float2 uv : TEXCOORD; };
struct Projected { float4 pos : SV_Position; float2 uv : TEXCOORD; };
Projected vs(Vertex v) {
    Projected o;
    o.pos=float4(v.p.xy/size*float2(2,-2)+float2(-1,1),0.5-v.p.z/2048,1);
    o.uv=v.uv;
    return o;
}
Texture2D<float4> diffuse : register(t0);
uint2 ps(Projected p,uint id:SV_PrimitiveID) : SV_Target {
    uint2 pixel=(uint2)(frac(p.uv)*512)&511;
    uint3 rgb=(uint3)round(diffuse.Load(int3(pixel,0)).rgb*255);
    float z=p.pos.z*2048*scale;
    float3 normal=normalize(float3(ddx(z),ddy(z),1));
    float light=saturate(dot(normal,float3(-.38,-.52,.76)));
    rgb=(uint3)min(255.0,rgb*(.68+.42*light)+3.0*light);
    return uint2(0xff000000u|(rgb.r<<16)|(rgb.g<<8)|rgb.b,first+3*id+1);
}
