cbuffer Stage : register(b0) {
    row_major float4x4 ViewProj;
    uint actorTag;
    uint firstTri;
    float tintGain;
    uint lineColor;
    float3 light;
    float padding;
};
struct Vertex { float3 p : POSITION; float2 uv : TEXCOORD; };
struct Projected { float4 pos : SV_Position; float2 uv : TEXCOORD; float3 world : TEXCOORD1; };
Projected vs(Vertex v) {
    Projected o;
    o.pos=mul(ViewProj,float4(v.p,1));
    o.uv=v.uv;
    o.world=v.p;
    return o;
}
Texture2D<float4> diffuse : register(t0);
uint2 ps(Projected p,uint id:SV_PrimitiveID) : SV_Target {
    if(!actorTag)return uint2(lineColor,0);
    uint2 pixel=(uint2)(frac(p.uv)*512)&511;
    float3 color=diffuse.Load(int3(pixel,0)).rgb;
    float3 n=normalize(cross(ddx(p.world),ddy(p.world)));
    float brightness=.68+.42*saturate(dot(n,light));
    uint3 rgb=(uint3)round(saturate((color*brightness+.012)*tintGain)*255);
    return uint2(0xff000000u|(rgb.r<<16)|(rgb.g<<8)|rgb.b,actorTag|(firstTri+id+1));
}
