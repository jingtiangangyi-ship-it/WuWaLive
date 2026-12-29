#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#pragma comment(lib,"d3d11.lib")
namespace wuwa_live_preview {
#include "Preview_vs.h"
#include "Preview_ps.h"

// Private offscreen device, no game context, swap chain or present callback.
struct PreviewGpu {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Device> device;
    Ptr<ID3D11DeviceContext> context;
    Ptr<ID3D11VertexShader> vertex;
    Ptr<ID3D11PixelShader> pixel;
    Ptr<ID3D11InputLayout> layout;
    Ptr<ID3D11RasterizerState> raster;
    Ptr<ID3D11Buffer> points,indices,params;
    Ptr<ID3D11RenderTargetView> color;
    Ptr<ID3D11DepthStencilView> depth;
    Ptr<ID3D11Texture2D> readback;
    std::vector<Ptr<ID3D11ShaderResourceView>> maps;
    int width{},height{},hand=-1;
    struct Params {float w,h;UINT start;float scale;};
    static void require(HRESULT hr){if(FAILED(hr))throw hr;}
    void pipeline(const BYTE* vs,size_t vsSize,const BYTE* ps,size_t psSize,UINT bytes){
        const D3D_FEATURE_LEVEL feature=D3D_FEATURE_LEVEL_11_0;
        require(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&feature,1,D3D11_SDK_VERSION,&device,nullptr,&context));
        require(device->CreateVertexShader(vs,vsSize,nullptr,&vertex));
        require(device->CreatePixelShader(ps,psSize,nullptr,&pixel));
        D3D11_INPUT_ELEMENT_DESC attrs[]{
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
        require(device->CreateInputLayout(attrs,2,vs,vsSize,&layout));
        D3D11_RASTERIZER_DESC rs{};
        rs.CullMode=D3D11_CULL_NONE;rs.FillMode=D3D11_FILL_SOLID;rs.DepthClipEnable=TRUE;
        require(device->CreateRasterizerState(&rs,&raster));
        context->RSSetState(raster.Get());
        context->IASetInputLayout(layout.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex.Get(),nullptr,0);
        context->PSSetShader(pixel.Get(),nullptr,0);
        D3D11_BUFFER_DESC b{};
        b.Usage=D3D11_USAGE_DEFAULT;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;b.ByteWidth=bytes;
        require(device->CreateBuffer(&b,nullptr,&params));
        context->VSSetConstantBuffers(0,1,params.GetAddressOf());context->PSSetConstantBuffers(0,1,params.GetAddressOf());
    }
    void create(const Viewport& v){
        pipeline(preview_vs,sizeof preview_vs,preview_ps,sizeof preview_ps,sizeof(Params));
        D3D11_BUFFER_DESC b{};
        b.BindFlags=D3D11_BIND_VERTEX_BUFFER;b.ByteWidth=UINT(v.size*sizeof(Viewport::Point));
        b.Usage=D3D11_USAGE_DYNAMIC;b.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        require(device->CreateBuffer(&b,nullptr,&points));
        UINT stride=sizeof(Viewport::Point),offset=0;
        context->IASetVertexBuffers(0,1,points.GetAddressOf(),&stride,&offset);
        textures(v,maps);
    }
    void textures(const Viewport& v,std::vector<Ptr<ID3D11ShaderResourceView>>& output){
        output.resize(v.section_count);
        for(int s=0;s<v.section_count;++s){
            if(!v.sections[s].count)continue;
            D3D11_TEXTURE2D_DESC d{512,512,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
            D3D11_SUBRESOURCE_DATA init{v.sections[s].texels,2048,0};
            Ptr<ID3D11Texture2D> texture;
            require(device->CreateTexture2D(&d,&init,&texture));
            require(device->CreateShaderResourceView(texture.Get(),nullptr,&output[s]));
        }
    }
    void resize(UINT w,UINT h){
        D3D11_TEXTURE2D_DESC d{w,h,1,1,DXGI_FORMAT_R32G32_UINT,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
        Ptr<ID3D11Texture2D> target,z;
        require(device->CreateTexture2D(&d,nullptr,&target));
        require(device->CreateRenderTargetView(target.Get(),nullptr,color.ReleaseAndGetAddressOf()));
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        require(device->CreateTexture2D(&d,nullptr,readback.ReleaseAndGetAddressOf()));
        d.Format=DXGI_FORMAT_D32_FLOAT;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;d.CPUAccessFlags=0;
        require(device->CreateTexture2D(&d,nullptr,&z));
        require(device->CreateDepthStencilView(z.Get(),nullptr,depth.ReleaseAndGetAddressOf()));
        context->OMSetRenderTargets(1,color.GetAddressOf(),depth.Get());
        D3D11_VIEWPORT port{0,0,float(w),float(h),0,1};
        context->RSSetViewports(1,&port);
        width=int(w);height=int(h);
    }
    void draw(Viewport& v){
        if(!device)create(v);
        if(width!=v.width||height!=v.height)resize(v.width,v.height);
        if(hand!=v.solo){
            const unsigned n=v.request->data[4];
            std::vector<unsigned> data(v.triangles,v.triangles+n);
            if(v.solo){
                auto visible=[&](unsigned i){return v.handBones[int(v.vertices[data[i]].bone[0])];};
                for(unsigned i=0;i+2<n;i+=3)
                    if(!visible(i)&&!visible(i+1)&&!visible(i+2))data[i+1]=data[i+2]=data[i];
            }
            D3D11_BUFFER_DESC b{};b.ByteWidth=n*4;b.BindFlags=D3D11_BIND_INDEX_BUFFER;b.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA init{data.data(),0,0};
            require(device->CreateBuffer(&b,&init,indices.ReleaseAndGetAddressOf()));
            context->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R32_UINT,0);
            hand=v.solo;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        require(context->Map(points.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped));
        std::memcpy(mapped.pData,v.points.data(),v.size*sizeof(Viewport::Point));
        context->Unmap(points.Get(),0);
        const float zero[4]{};
        context->ClearRenderTargetView(color.Get(),zero);
        context->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        for(int s=0;s<v.section_count;++s){
            const auto& part=v.sections[s];if(!part.count)continue;
            Params p{float(width),float(height),part.start,v.scale};
            context->UpdateSubresource(params.Get(),0,nullptr,&p,0,0);
            context->PSSetShaderResources(0,1,maps[s].GetAddressOf());
            context->DrawIndexed(part.count,part.start,0);
        }
        download(v);
    }
    void download(Viewport& v){
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Ptr<ID3D11Resource> target;
        color->GetResource(&target);
        context->CopyResource(readback.Get(),target.Get());
        require(context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped));
        for(int y=0;y<height;++y){
            auto row=reinterpret_cast<const unsigned*>(static_cast<const unsigned char*>(mapped.pData)+size_t(y)*mapped.RowPitch);
            for(int x=0;x<width;++x){
                v.pixels[y*width+x]=row[2*x];
                v.hit[y*width+x]=row[2*x+1];
            }
        }
        context->Unmap(readback.Get(),0);
    }
};
inline bool Viewport::hardware(){
    if(gpuFailed)return false;
    try{
        if(!gpu)gpu=std::make_shared<PreviewGpu>();
        gpu->draw(*this);
        return true;
    }catch(HRESULT code){
        gpu.reset();gpuFailed=code;return false;
    }
}
}
