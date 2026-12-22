#pragma once
#include "WuWaLiveAvatars.hpp"
#include <reshade_api.hpp>
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace wuwa_live_avatars {

inline constexpr unsigned edge = 1024, pitch = edge * 4, bytes = edge * pitch;

inline const Entry* find(int role_id) {
    const auto it = std::lower_bound(entries.begin(), entries.end(), role_id,
        [](const Entry& entry, int id) { return entry.role_id < id; });
    return it != entries.end() && it->role_id == role_id ? &*it : nullptr;
}

inline std::vector<BYTE> decode_png(const void* data, DWORD size) {
    if (!data || !size) return {};
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return {};
    struct Apartment {
        HRESULT status;
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } com{apartment};

    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT width{}, height{};
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(static_cast<const BYTE*>(data)), size)) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) ||
        width != edge || height != edge ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                    nullptr, 0.0, WICBitmapPaletteTypeCustom))) return {};

    std::vector<BYTE> pixels(bytes);
    if (FAILED(converter->CopyPixels(nullptr, pitch, bytes, pixels.data()))) return {};
    return pixels;
}

template<typename Device = reshade::api::device, typename Queue = reshade::api::command_queue>
class AtlasCache {
    struct Texture {
        Device* device{};
        Queue* queue{};
        reshade::api::resource resource{};
        reshade::api::resource_view view{};

        void release() {
            if (!resource.handle && !view.handle) return;
            queue->wait_idle();
            if (view.handle) device->destroy_resource_view(view);
            if (resource.handle) device->destroy_resource(resource);
            view = {};
            resource = {};
        }
    };
    std::unordered_map<const void*, Texture> textures_;

public:
    AtlasCache() = default;
    AtlasCache(const AtlasCache&) = delete;
    AtlasCache& operator=(const AtlasCache&) = delete;

    template<typename Decode>
    uint64_t get(const void* runtime, Device* device, Queue* queue, Decode decode) {
        namespace api = reshade::api;
        auto [it, inserted] = textures_.try_emplace(runtime);
        auto& texture = it->second;
        if (!inserted && texture.device == device && texture.queue == queue) return texture.view.handle;
        texture.release();
        texture.device = device;
        texture.queue = queue;
        if (!device || !queue) return 0;

        auto pixels = decode();
        if (pixels.size() != bytes) return 0;
        constexpr auto format = api::format::r8g8b8a8_unorm;
        constexpr auto sampled = api::resource_usage::shader_resource;
        const api::subresource_data data{pixels.data(), pitch, bytes};
        if (!device->create_resource(
                api::resource_desc(edge, edge, 1, 1, format, 1, api::memory_heap::default_,
                                   sampled | api::resource_usage::copy_dest),
                &data, sampled, &texture.resource) ||
            !device->create_resource_view(texture.resource, sampled, api::resource_view_desc(format), &texture.view)) {
            texture.release();
        }
        return texture.view.handle;
    }

    void destroy_runtime(const void* runtime) {
        const auto it = textures_.find(runtime);
        if (it == textures_.end()) return;
        it->second.release();
        textures_.erase(it);
    }

    void destroy_device(Device* device) {
        for (auto it = textures_.begin(); it != textures_.end();) {
            if (it->second.device == device) {
                it->second.release();
                it = textures_.erase(it);
            } else ++it;
        }
    }

    void clear() {
        for (auto& item : textures_) item.second.release();
        textures_.clear();
    }
};

} // namespace wuwa_live_avatars
