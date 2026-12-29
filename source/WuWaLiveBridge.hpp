#pragma once
#include "WuWaLiveStudioState.hpp"
#include "WuWaLiveCatalog.hpp"
#include "WuWaLiveCinemaPlan.hpp"
#include "WuWaLiveSettings.hpp"
#include "WuWaLiveSharedState.hpp"
#include <Windows.h>
#include <bcrypt.h>
#include <safetyhook.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace wuwa_live_bridge {

inline std::string sha256_bytes(const void* data, size_t size) {
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    std::array<unsigned char, 32> digest{};
    bool ok = false;
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        if (BCryptHashData(hash, const_cast<PUCHAR>(static_cast<const unsigned char*>(data)),
                           static_cast<ULONG>(size), 0) >= 0 &&
            BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0) {
            ok = true;
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (unsigned char b : digest) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 0xF]);
    }
    return out;
}

inline std::string sha256_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return sha256_bytes(bytes.data(), bytes.size());
}

inline bool is_ascii_wstring(std::wstring_view text) noexcept {
    for (wchar_t ch : text) {
        if (static_cast<uint32_t>(ch) >= 0x80u) return false;
    }
    return !text.empty();
}

inline std::filesystem::path env_path(const wchar_t* name) {
    DWORD need = GetEnvironmentVariableW(name, nullptr, 0);
    if (!need || need > 32768) return {};
    std::wstring buf(need, L'\0');
    DWORD got = GetEnvironmentVariableW(name, buf.data(), need);
    if (!got || got >= need) return {};
    buf.resize(got);
    return std::filesystem::path(buf);
}

inline std::string mono_open_path_string(const std::filesystem::path& path) {
    const std::wstring wide = path.wstring();
    if (!is_ascii_wstring(wide)) {
        DWORD need = GetShortPathNameW(wide.c_str(), nullptr, 0);
        if (need > 0 && need < 32768) {
            std::wstring short_buf(need, L'\0');
            DWORD got = GetShortPathNameW(wide.c_str(), short_buf.data(), need);
            if (got > 0 && got < need) {
                short_buf.resize(got);
                if (is_ascii_wstring(short_buf)) {
                    std::string ascii;
                    ascii.reserve(short_buf.size());
                    for (wchar_t ch : short_buf) ascii.push_back(static_cast<char>(ch));
                    return ascii;
                }
            }
        }
    }
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

inline std::vector<std::filesystem::path> host_dll_candidates(const std::filesystem::path& game_dir) {
    constexpr wchar_t sub[] = L"host-v0.8.4-hardened";
    constexpr wchar_t dll[] = L"WuWaLive.Host.dll";
    std::vector<std::filesystem::path> out;
    const auto append_unique = [&](const std::filesystem::path& p) {
        if (p.empty()) return;
        for (const auto& existing : out) {
            if (_wcsicmp(existing.c_str(), p.c_str()) == 0) return;
        }
        out.push_back(p);
    };
    const auto game_candidate = game_dir.empty() ? std::filesystem::path{} : (game_dir / L"WuWaLive" / L"Cache" / sub / dll);
    const auto local_app = env_path(L"LOCALAPPDATA");
    const auto program_data = env_path(L"ProgramData");
    const auto temp_dir = env_path(L"TEMP");
    const auto local_candidate = local_app.empty() ? std::filesystem::path{} : (local_app / L"WuWaLive" / L"cache" / sub / dll);
    const auto progdata_candidate = program_data.empty() ? std::filesystem::path{} : (program_data / L"WuWaLive" / L"cache" / sub / dll);
    const auto temp_candidate = temp_dir.empty() ? std::filesystem::path{} : (temp_dir / L"WuWaLive" / sub / dll);

    // Prefer pure-ASCII paths first so mono_domain_assembly_open never fails on Chinese game/user folders.
    if (!game_candidate.empty() && is_ascii_wstring(game_candidate.wstring())) append_unique(game_candidate);
    if (!local_candidate.empty() && is_ascii_wstring(local_candidate.wstring())) append_unique(local_candidate);
    if (!progdata_candidate.empty() && is_ascii_wstring(progdata_candidate.wstring())) append_unique(progdata_candidate);
    if (!temp_candidate.empty() && is_ascii_wstring(temp_candidate.wstring())) append_unique(temp_candidate);
    // Keep non-ASCII paths as fallbacks (with 8.3 short-path + UTF-8 support).
    append_unique(game_candidate);
    append_unique(local_candidate);
    append_unique(progdata_candidate);
    append_unique(temp_candidate);
    return out;
}

inline void write_verified_file(const std::filesystem::path& path, const void* data, size_t size,
                                const std::string& expected_sha256) {
    if (!data || !size || size > MAXDWORD || expected_sha256.size() != 64)
        throw std::runtime_error("CACHE_INVALID_EMBEDDED_INPUT");
    if (sha256_file(path) == expected_sha256) return;
    std::filesystem::create_directories(path.parent_path());

    static std::atomic_uint sequence{};
    const auto tmp = path.parent_path() / (path.filename().wstring() + L"." +
        std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L"." +
        std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed)) + L".tmp");
    const HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category(), "CACHE_TEMP_CREATE_FAILED");
    struct RemoveTemp {
        const std::filesystem::path& path;
        ~RemoveTemp() { DeleteFileW(path.c_str()); }
    } remove_temp{tmp};
    DWORD written{};
    const BOOL wrote = WriteFile(file, data, static_cast<DWORD>(size), &written, nullptr);
    const bool complete = wrote && written == size;
    const DWORD write_error = wrote ? (complete ? ERROR_SUCCESS : ERROR_WRITE_FAULT) : GetLastError();
    const bool closed = CloseHandle(file) != FALSE;
    if (!complete || !closed)
        throw std::system_error(complete ? GetLastError() : write_error, std::system_category(), "CACHE_TEMP_WRITE_FAILED");
    if (sha256_file(tmp) != expected_sha256) throw std::runtime_error("CACHE_TEMP_SHA256_MISMATCH");
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const auto error = GetLastError();
        // A concurrent process may have published the verified bytes first.
        if (sha256_file(path) != expected_sha256)
            throw std::system_error(error, std::system_category(), "CACHE_PUBLISH_FAILED");
        return;
    }
    if (sha256_file(path) != expected_sha256) throw std::runtime_error("CACHE_FINAL_SHA256_MISMATCH");
}

template <size_t Count, class Free>
void release_handles(std::array<uint32_t, Count>& handles, Free&& free) {
    for (auto& handle : handles)
        if (const auto owned = std::exchange(handle, 0u)) free(owned);
}

inline uint32_t live_ini_hotkey(uint32_t configured, bool legacy_camera) noexcept {
    return legacy_camera && configured == VK_F11 ? VK_F10 : configured;
}

inline bool camera_allows_independent_fill(bool found_bone_host, bool has_getter,
                                          const WuWaCameraExtensionHostV1* host) noexcept {
    return !found_bone_host && (!has_getter || (host && host->abi_version == WUWACAMERA_EXT_ABI_VERSION &&
        host->size == offsetof(WuWaCameraExtensionHostV1, get_bone_host)));
}

inline bool release_bone_lease(const WuWaCameraBoneHostV1*& host, HMODULE& module, uint64_t& lease) noexcept {
    if (!host) return true;
    if (lease && !host->unregister_consumer(lease)) return false;
    lease = 0;
    host = nullptr;
    FreeLibrary(std::exchange(module, nullptr));
    return true;
}

template <class Status>
int wait_for_head_status(Status&& status, int desired, uint64_t timeout_ms) {
    const auto deadline = GetTickCount64() + timeout_ms;
    int phase = status();
    while (phase < desired && GetTickCount64() < deadline) { Sleep(1); phase = status(); }
    return phase;
}

class Bridge {
    std::mutex mutex_;
    mutable std::mutex log_mutex_;
    HMODULE runtime_{};
    SafetyHookInline head_hook_{};
    void* head_set_original_{};
    void* head_request_shutdown_{};
    void* head_shutdown_status_{};
    void* head_target_{};
    std::filesystem::path game_dir_;
    std::filesystem::path host_dll_path_;
    std::filesystem::path log_path_;
    std::string host_sha256_;
    const void* embedded_host_data_{};
    size_t embedded_host_size_{};
    std::atomic<bool> prepared_{false};
    std::atomic<bool> faulted_{false};
    std::atomic<bool> stopping_{false};
    void* preview_read_{};
    bool thread_attached_{false};
    uint64_t start_tick_{0};
    uint64_t last_attempt_tick_{0};
    unsigned prepare_failures_{0};
    std::string stage_{"WAITING_FOR_RUNTIME"};
    std::string last_logged_stage_;
    std::string last_error_;
    bool native_hit_logged_{}, native_write_logged_{}, native_steady_logged_{};
    std::filesystem::path camera_path_;
    HMODULE bone_host_module_{};
    const WuWaCameraBoneHostV1* bone_host_{};
    uint64_t bone_lease_{};
    bool independent_bones_{}, found_bone_host_{};
    static inline std::atomic<bool> cross_available_{false}, cross_owned_{false}, cross_unloading_{false};

    bool use_independent_bones() noexcept {
        if(independent_bones_)return true;
        if(!bone_host_){
            HMODULE camera{};
            if(!GetModuleHandleExW(0,L"WuWaCamera.addon64",&camera)){
                if(found_bone_host_||GetFileAttributesW(camera_path_.c_str())!=INVALID_FILE_ATTRIBUTES)return false;
                independent_bones_=true;return true;
            }
            const auto getter=reinterpret_cast<WuWaCameraGetExtensionHostV1Fn>(
                GetProcAddress(camera,"WuWaCamera_GetExtensionHostV1"));
            const auto* host=getter?getter():nullptr;
            if(host&&host->abi_version==WUWACAMERA_EXT_ABI_VERSION&&host->size>=sizeof(*host)&&host->get_bone_host){
                found_bone_host_=true;
                const auto* bones=host->get_bone_host();
                if(bones&&bones->size>=sizeof(*bones)&&bones->version==WUWACAMERA_BONE_ABI_VERSION&&
                   bones->register_consumer&&bones->unregister_consumer&&bones->state){
                    bone_host_module_=camera;bone_host_=bones;
                }
            }
            if(!bone_host_){
                // Classify the ABI while the module reference is still held.
                independent_bones_ = camera_allows_independent_fill(found_bone_host_, getter != nullptr, host);
                FreeLibrary(camera);
                return independent_bones_;
            }
        }
        if(!bone_lease_){
            bone_lease_=bone_host_->register_consumer(&wuwa_live_native_bones::host_consumer);
            if(bone_lease_)write_log("[NativeBone] PEERHOST_V1_4_REGISTERED");
        }
        namespace bones=wuwa_live_native_bones;
        const auto hosted_state=bone_host_->state();
        const auto desired=bone_lease_&&hosted_state==WUWACAMERA_BONE_READY?bones::HookState::ready:
            hosted_state==WUWACAMERA_BONE_ENTRY_UNAVAILABLE?bones::HookState::sig_unavailable:
            hosted_state==WUWACAMERA_BONE_CLOSED?bones::HookState::hook_unavailable:bones::HookState::waiting;
        if(bones::state.exchange(desired)!=desired&&desired==bones::HookState::ready)
            write_log("[NativeBone] PEERHOST_V1_4_READY");
        return false;
    }

    int ensure_cross_fill() noexcept {
        namespace bones = wuwa_live_native_bones;
        if (stopping_.load(std::memory_order_acquire)) return -1;
        std::scoped_lock lock(mutex_);
        if (stopping_.load(std::memory_order_acquire)) return -1;
        if (!is_prepared()) return 0;
        if (!use_independent_bones()) {
            if (found_bone_host_) {
                if (!bone_host_ || !bone_lease_) return -3;
                const auto st = bones::state.load();
                if (st == bones::HookState::ready) {
                    cross_available_.store(true);
                    return 1;
                }
                if (st == bones::HookState::waiting) return 0;
                return st == bones::HookState::sig_unavailable ? -2 : -3;
            }
            return GetModuleHandleW(L"WuWaCamera.addon64") ? 0 : -4;
        }
        try {
            if (const auto* result = bones::hook.install_once())
                write_log(std::string("[NativeBone] CROSS_REQUEST ") + result);
        } catch (const std::exception& error) {
            bones::state.store(bones::HookState::hook_unavailable);
            write_log(std::string("[NativeBone] CROSS_FILL_INSTALL_FAILED ") + error.what());
        }
        if (bones::state.load() == bones::HookState::sig_unavailable) return -2;
        const bool ready = bones::state.load() == bones::HookState::ready;
        cross_available_.store(ready);
        return ready ? 1 : 0;
    }

    static int request_cross_fill() noexcept;

    void write_log(std::string_view msg) const noexcept {
        if (log_path_.empty()) return;
        try {
            std::scoped_lock lock(log_mutex_);
            std::ofstream out(log_path_, std::ios::app | std::ios::binary);
            if (!out) return;
            out << "[" << GetTickCount64() << "] " << msg << "\r\n";
        } catch (...) {}
    }

    template <class R, class... A>
    R mono(const char* name, A... args) {
        using Fn = R(__cdecl*)(A...);
        auto* fn = reinterpret_cast<Fn>(GetProcAddress(runtime_, name));
        if (!fn) throw std::runtime_error(std::string("Missing Mono API: ") + name);
        return fn(args...);
    }

    bool signature_matches(void* method, bool instance, std::initializer_list<int> args, int ret_type) {
        auto* sig = mono<void*>("mono_method_signature", method);
        if (!sig) return false;
        if (!!mono<int>("mono_signature_is_instance", sig) != instance) return false;
        if (mono<uint32_t>("mono_signature_get_param_count", sig) != args.size()) return false;
        auto* ret = mono<void*>("mono_signature_get_return_type", sig);
        if (!ret || mono<int>("mono_type_get_type", ret) != ret_type) return false;
        void* cursor{};
        for (int expected : args) {
            auto* pt = mono<void*>("mono_signature_get_params", sig, &cursor);
            if (!pt || mono<int>("mono_type_get_type", pt) != expected) return false;
        }
        return true;
    }

    void* compile_and_verify(void* method) {
        auto* code = mono<void*>("mono_compile_method", method);
        auto* domain = mono<void*>("mono_domain_get");
        auto* jit = (code && domain) ? mono<void*>("mono_jit_info_table_find", domain, code) : nullptr;
        if (!jit || mono<void*>("mono_jit_info_get_method", jit) != method ||
            mono<void*>("mono_jit_info_get_code_start", jit) != code) {
            throw std::runtime_error("JIT identity verification failed");
        }
        const int size = mono<int>("mono_jit_info_get_code_size", jit);
        if (size < 16 || size > 65536) throw std::runtime_error("JIT code size outside contract");
        return code;
    }

    std::string mono_string_utf8(void* obj) {
        if (!obj) return {};
        const auto handle = mono<uint32_t>("mono_gchandle_new", obj, 1);
        if (!handle) return {};
        std::string out;
        try {
            auto* pinned = mono<void*>("mono_gchandle_get_target", handle);
            const auto len = mono<int32_t>("mono_string_length", pinned);
            const auto* chars = mono<const wchar_t*>("mono_string_chars", pinned);
            if (chars && len > 0 && len < 4096) {
                const int need = WideCharToMultiByte(CP_UTF8, 0, chars, len, nullptr, 0, nullptr, nullptr);
                if (need > 0) {
                    out.resize(static_cast<size_t>(need));
                    WideCharToMultiByte(CP_UTF8, 0, chars, len, out.data(), need, nullptr, nullptr);
                }
            }
        } catch (...) {
            mono<void>("mono_gchandle_free", handle);
            throw;
        }
        mono<void>("mono_gchandle_free", handle);
        return out;
    }

    static void __cdecl collect_assemblies(void* assembly, void* user) {
        auto& ctx = *static_cast<std::pair<Bridge*, std::array<void*, 3>>*>(user);
        auto* self = ctx.first;
        auto* image = self->mono<void*>("mono_assembly_get_image", assembly);
        const char* name = image ? self->mono<const char*>("mono_image_get_name", image) : nullptr;
        if (!name) return;
        std::string_view leaf(name);
        const size_t slash = leaf.find_last_of("/\\");
        if (slash != std::string_view::npos) leaf.remove_prefix(slash + 1);
        if (leaf == "Aki.Game" || leaf == "Aki.Game.dll") ctx.second[0] = image;
        else if (leaf == "Aki.Core" || leaf == "Aki.Core.dll") ctx.second[1] = image;
        else if (leaf == "UnrealEngine" || leaf == "UnrealEngine.dll") ctx.second[2] = image;
    }

public:
    static int __cdecl studio_slot_poll(int slot,int revision,int session,int state,float primary,float duration,
        float guest,float length,char* config,char* face,const char* reason) noexcept {
        auto& d=wuwa_live_duo::desk;
        std::scoped_lock lock(d.mutex);
        constexpr int first=wuwa_live_duo::max_guests;
        if(slot==-1){
            d.refresh_roster(reason?reason:"");
            return 0;
        }
        if(slot<0 || slot>=first+int(d.stage.actors.size()))return revision;
        if(slot>=first){
            const int index=slot-first;
            auto& bones=wuwa_live_native_bones::duo_pose;
            const int next=d.stage.poll(index,revision,session,state,guest,length,config,face,reason);
            auto& actor=d.stage.actors[index];
            if(next!=revision){
                // Playback receives cloth correction only. Never reapply frozen joint edits.
                auto angles=actor.editing()?static_cast<const wuwa_live_pose::BoneOffsets&>(actor.offsets):wuwa_live_pose::BoneOffsets{};
                angles.model=actor.model;angles.fabric=actor.offsets.fabric;
                bones.submit_actor(index,actor.needs_rig()?actor.session:0,next,angles,actor.preview);
            }
            const int applied=bones.edits[index].applied.load();
            if(!actor.applied && applied && actor.editing()){
                char message[96]{};
                std::snprintf(message,sizeof(message),"ACTOR_BONES_APPLIED slot=%d session=%d revision=%d",
                    slot,actor.session,applied);
                log_event_cb(message);
            }
            actor.applied=applied;
            actor.rig_failed=actor.held && reason && std::string_view(reason)=="PAIR_UNAVAILABLE";
            return next;
        }
        auto& rt=d.slots[slot];
        const int cur_rev = slot==0 ? d.revision : rt.revision;
        const int cur_sess = slot==0 ? d.session : rt.session;
        const bool slot_on = d.enabled && d.scene.slot_active(slot);
        if(revision==cur_rev && slot_on && session==cur_sess) {
            const bool vis = state>0 && (state&1)!=0;
            const bool mov = state>0 && (state&2)!=0;
            const bool awy = state>0 && (state&4)!=0;
            rt.visible = vis;
            rt.away = awy;
            rt.length = length;
            if(guest>=0) d.scene.slot_track(slot).time = guest;
            if(reason && rt.status!=reason) rt.status = reason;
            if(slot==0) {
                d.visible = vis;
                d.moving = mov;
                d.away = awy;
                d.primary_length = duration;
                d.guest_length = length;
                if(primary>=0) d.scene.main.time = primary;
                if(reason && d.status!=reason) d.status = reason;
                const bool first_guest_lost=state>0 && (state&8)!=0;
                if(state<0 || (first_guest_lost && d.scene.active_guest_count()==1)){
                    d.enabled=false;
                    d.update();
                }else if(first_guest_lost && d.scene.hand && (d.scene.pair_a==0 || d.scene.pair_b==0)){
                    d.scene.hand=0;
                    d.update();
                } else {
                    const bool player_in_pair = d.scene.pair_a==-1 || d.scene.pair_b==-1;
                    if(d.moving && ((d.scene.hand && player_in_pair) || d.scene.cue || !d.scene.main.action.empty())){
                        if(player_in_pair) d.scene.hand = 0;
                        d.scene.cue = 0;
                        if(d.status=="HAND_DONE") d.status.clear();
                        d.scene.main.action.clear();
                        d.update();
                    } else if(d.scene.hand && (d.status=="HAND_DONE"||d.status=="HAND_RANGE"||
                              d.status=="HAND_LOST"||d.status=="PAIR_UNAVAILABLE")){
                        d.scene.hand = 0;
                        if(d.status=="HAND_DONE") d.status.clear();
                        d.update();
                    }
                }
            } else if(state<0) {
                d.scene.set_slot_active(slot, false);
                if(d.scene.pair_a==slot || d.scene.pair_b==slot) d.scene.hand = 0;
                d.scene.normalize_pair();
                d.update_slot(slot, false);
                d.update_slot(0, false);
            }
        }
        const int latest_rev = slot==0 ? d.revision : rt.revision;
        const std::string& wire_str = slot==0 ? d.wire : rt.wire;
        const std::string& face_str = d.scene.slot_track(slot).face;
        if(revision==latest_rev||wire_str.empty())return revision;
        if(wire_str.size()>=8192||face_str.size()>=8192)return revision;
        std::memcpy(config,wire_str.c_str(),wire_str.size()+1);
        std::memcpy(face,face_str.c_str(),face_str.size()+1);
        return latest_rev;
    }

    static int __cdecl studio_poll(int revision,int session,int state,float primary,float duration,
        float guest,float length,char* config,char* face,const char* reason) noexcept {
        return studio_slot_poll(0,revision,session,state,primary,duration,guest,length,config,face,reason);
    }

    static int __cdecl stage_guide(int origin,int state,float x,float y,float ahead_x,float ahead_y) noexcept {
        auto& d=wuwa_live_duo::desk;
        if(origin<=0||d.guide_origin.load()!=origin||!wuwa_live_state::bus.panel_visible.load())return 0;
        std::scoped_lock lock(d.mutex);
        if(d.enabled||!d.stage.active()||d.stage.origin!=origin)return 0;
        if(state==2){
            if(d.guide.origin==origin){
                d.guide.right_x=x;d.guide.right_y=y;
                d.guide.up_x=ahead_x;d.guide.up_y=ahead_y;
            }
        }else if(state>=0){
            d.guide={};
            if(state&&x>=0&&x<=1&&y>=0&&y<=1&&std::isfinite(ahead_x)&&std::isfinite(ahead_y))
                d.guide={origin,x,y,ahead_x,ahead_y,GetTickCount64(),x,y,x,y};
        }
        return 1;
    }

    static void __cdecl studio_live_pose(int slot,int session,int placement,
        float side,float forward,float height,float yaw,int valid) noexcept {
        auto& d=wuwa_live_duo::desk;
        std::scoped_lock lock(d.mutex);
        d.publish_live_pose(slot,session,placement,{side,forward,height,yaw,valid!=0});
    }

    static int __cdecl poll_config_cb(
        int* enabled,
        int* look_at_camera,
        int* link_idle_cinema,
        int* cam_valid,
        int* idle_cinema_active,
        int* first_person_active,
        float* cam_x, float* cam_y, float* cam_z,
        uintptr_t* camera_pawn,
        int64_t* cmd_seq,
        int* cmd_kind,
        int* cmd_loop,
        char* asset_buf,
        int asset_buf_bytes, int64_t* face_seq = nullptr, char* face_buf = nullptr, int face_buf_bytes = 0,
        int* auto_clear_face = nullptr, int* pause_blink = nullptr) noexcept {
        if (cross_unloading_.load(std::memory_order_acquire)) return 0;
        try {
            const auto v = wuwa_live_settings::store.get();
            const auto cam = wuwa_live_state::bus.read_camera();
            const auto [cmd, face] = wuwa_live_state::bus.read_commands();
            const uint64_t now = GetTickCount64();
            const bool fresh_cam = cam.valid && cam.tick_ms > 0 && cam.tick_ms <= now && (now - cam.tick_ms) <= 200;

            if (enabled) *enabled = v.enabled ? 1 : 0;
            if (look_at_camera) *look_at_camera = 0;
            if (link_idle_cinema) *link_idle_cinema =
                (wuwa_live_state::bus.panel_visible.load() ? 16 : 0) |
                (wuwa_live_state::bus.live_canvas_visible.load() && !wuwa_live_state::bus.host_fused.load() ? 32 : 0) |
                (wuwa_live_state::bus.standalone_cursor_wanted.load(std::memory_order_acquire) ? 2 : 0) |
                (v.cross_fx_enabled ? 0 : 4) |
                (cam.idle_cinema_active && v.appreciation_enabled &&
                    wuwa_live_state::bus.cinema_requested.load() && !wuwa_live_state::bus.library_owned.load() ? 8 : 0);
            if (cam_valid) *cam_valid = fresh_cam ? 1 : 0;
            if (idle_cinema_active) *idle_cinema_active = wuwa_live_state::bus.cinema_requested.load() ? 1 : 0;
            if (first_person_active) *first_person_active = fresh_cam && cam.first_person_active ? 1 : 0;
            if (cam_x) *cam_x = fresh_cam ? cam.pos[0] : 0.0f;
            if (cam_y) *cam_y = fresh_cam ? cam.pos[1] : 0.0f;
            if (cam_z) *cam_z = fresh_cam ? cam.pos[2] : 0.0f;
            if (camera_pawn) *camera_pawn = fresh_cam ? cam.pawn : 0;
            if (cmd_seq) *cmd_seq = static_cast<int64_t>(cmd.seq);
            if (cmd_kind) *cmd_kind = static_cast<int>(cmd.kind);
            if (cmd_loop) *cmd_loop = cmd.play_mode;
            if (face_seq) *face_seq = static_cast<int64_t>(face.seq);
            if (auto_clear_face) *auto_clear_face = v.face_auto_clear ? 1 : 0;
            if (pause_blink) *pause_blink = v.face_pause_blink ? 1 : 0;
            const auto copy_command = [](char* buffer, int capacity, const std::string& path) {
                if (!buffer || capacity <= 0) return;
                const size_t size = path.size() < static_cast<size_t>(capacity) ? path.size() : 0;
                if (size) std::memcpy(buffer, path.data(), size);
                buffer[size] = '\0';
            };
            copy_command(asset_buf, asset_buf_bytes, cmd.asset_path);
            copy_command(face_buf, face_buf_bytes, face.asset_path);
            return 1;
        } catch (...) {
            return 0;
        }
    }

private:
    static void __cdecl log_event_cb(const char* message) noexcept;

    template<bool Guest,bool Pair=false>
    static int64_t __cdecl begin_cross(uintptr_t source, uintptr_t source_asset, int source_count,
        const int* source_index, const int* source_parent, const void* source_pose,
        uintptr_t target, uintptr_t target_asset, int target_count,
        const int* target_index, const int* target_parent, const void* target_pose,
        const int* source_tips, const int* target_tips, int target_upper_neck,int source_upper_neck) noexcept {
        namespace bones = wuwa_live_native_bones;
        if (!cross_available_.load() || cross_unloading_.load() || bones::studio.running()
            || !source_index || !source_parent || !source_pose || !target_index || !target_parent || !target_pose || !source_tips || !target_tips) return 0;
        bones::CrossRig a{source,source_asset,source_count}, b{target,target_asset,target_count};
        a.upper_neck=source_upper_neck; b.upper_neck=target_upper_neck;
        std::copy_n(source_index,a.index.size(),a.index.begin());
        std::copy_n(source_parent,a.parent.size(),a.parent.begin());
        std::memcpy(a.reference.data(),source_pose,sizeof(a.reference));
        std::copy_n(target_index,b.index.size(),b.index.begin());
        std::copy_n(target_parent,b.parent.size(),b.parent.begin());
        std::memcpy(b.reference.data(),target_pose,sizeof(b.reference));
        std::copy_n(source_tips,a.tip_index.size(),a.tip_index.begin());
        std::copy_n(target_tips,b.tip_index.size(),b.tip_index.begin());
        std::memcpy(a.tip_reference.data(),source_tips+bones::cross_tips,sizeof(a.tip_reference));
        std::memcpy(b.tip_reference.data(),target_tips+bones::cross_tips,sizeof(b.tip_reference));
        if constexpr(Pair){
            auto& d=wuwa_live_duo::desk;
            std::scoped_lock lock(d.mutex);
            const auto& stage=d.stage;
            if(d.enabled||!stage.hand)return 0;
            if(stage.lead==stage.reply)
                return stage.kind==wuwa_live_duo::Duet&&a.mesh==b.mesh&&bones::duo_pose.bind_solo(a)?1:0;
            const auto& responder=wuwa_live_duo::roles[stage.actors[stage.reply].model];
            return bones::duo_pose.bind(a,b,responder.crown,responder.thighRadius)?1:0;
        }
        if constexpr(Guest) {
            const size_t slot = bones::pick_guest_cross_slot(target);
            if(slot==bones::max_guest_slots)return 0;
            const uint64_t raw = bones::guest_cross_pool[slot].begin(a,b,true);
            return bones::encode_guest_generation(slot, raw);
        }
        return static_cast<int64_t>(bones::cross.begin(a,b,true));
    }

    static int __cdecl begin_mirror_slot(int slot, uintptr_t target, uintptr_t target_asset, int target_count,
        const int* target_index, const int* target_parent, const void* target_pose,
        const int* target_tips, int target_upper_neck) noexcept {
        namespace bones = wuwa_live_native_bones;
        if (!cross_available_.load() || cross_unloading_.load() || bones::studio.running()
            || !target_index || !target_parent || !target_pose || !target_tips) return 0;
        bones::CrossRig b{target, target_asset, target_count};
        b.upper_neck = target_upper_neck;
        std::copy_n(target_index, b.index.size(), b.index.begin());
        std::copy_n(target_parent, b.parent.size(), b.parent.begin());
        std::memcpy(b.reference.data(), target_pose, sizeof(b.reference));
        std::copy_n(target_tips, b.tip_index.size(), b.tip_index.begin());
        std::memcpy(b.tip_reference.data(), target_tips + bones::cross_tips, sizeof(b.tip_reference));
        if (slot >= 100 && slot < 100 + bones::DuoPose::max_cast)
            return bones::duo_pose.bind_cast(slot - 100, b) ? 1 : 0;
        return bones::duo_pose.bind_mirror(slot, b) ? 1 : 0;
    }

    static void __cdecl publish_cast_world(int index, const wuwa_live_native_bones::handhold::World* world) noexcept {
        if (world) wuwa_live_native_bones::duo_pose.publish_cast_world(index, *world);
    }

    template<bool Guest>
    static int __cdecl sample_cross(int64_t generation, uintptr_t mesh, uintptr_t asset, uint32_t frame,
        const wuwa_live_pose::Transform* pose, int count) noexcept {
        namespace bones = wuwa_live_native_bones;
        if constexpr(Guest) {
            const int slot = bones::decode_guest_slot(generation);
            if (slot >= 0) {
                return bones::guest_cross_pool[slot].sample(bones::decode_guest_generation(generation),
                    mesh, asset, frame, pose, static_cast<size_t>(count), GetTickCount64()) ? 1 : 0;
            }
            return bones::guest_cross.sample(static_cast<uint64_t>(generation), mesh, asset,
                frame, pose, static_cast<size_t>(count), GetTickCount64()) ? 1 : 0;
        }
        return bones::cross.sample(static_cast<uint64_t>(generation), mesh, asset,
            frame, pose, static_cast<size_t>(count), GetTickCount64()) ? 1 : 0;
    }

    struct SoftFrameWire {
        int64_t generation, serial;
        double x,y,z;
        float qx,qy,qz,qw,sx,sy,sz,dt;
        int32_t lod,epoch,native_cloth;
    };
    static_assert(sizeof(SoftFrameWire)==88 && offsetof(SoftFrameWire,lod)==72);

    static int __cdecl configure_cross_soft(int64_t generation,int count,const int* parents,
        const wuwa_live_pose::Transform* refs,const char* names,int name_bytes,int native_cloth) noexcept {
        if(name_bytes<=0) return 0;
        return wuwa_live_native_bones::cross.configure_soft(static_cast<uint64_t>(generation),count,parents,
            refs,names,static_cast<size_t>(name_bytes),native_cloth!=0);
    }

    static int __cdecl compare_cross_soft(int64_t generation,int64_t serial,
        const wuwa_live_pose::Transform* pose,int count,int* report) noexcept {
        return wuwa_live_native_bones::cross.compare_soft(generation,serial,GetTickCount64(),pose,count,report);
    }

    static void __cdecl publish_cross_soft(const SoftFrameWire* frame) noexcept {
        if(!frame || frame->generation<=0 || frame->serial<=0) return;
        wuwa_live_native_bones::cross.publish_soft({static_cast<uint64_t>(frame->generation),
            static_cast<uint64_t>(frame->serial),GetTickCount64(),frame->x,frame->y,frame->z,
            {frame->qx,frame->qy,frame->qz,frame->qw},{frame->sx,frame->sy,frame->sz},frame->dt,
            frame->lod,frame->epoch,frame->native_cloth!=0});
    }

    static int __cdecl hand_frame(const wuwa_live_native_bones::handhold::World* a,
        const wuwa_live_native_bones::handhold::World* b,float time,float release,int session,int kind,
        const wuwa_live_pose::Transform* donor) noexcept {
        auto& livePose=wuwa_live_native_bones::duo_pose;
        const bool danceFrame=kind==wuwa_live_duo::Duet;
        const int before=danceFrame?livePose.recovering:0;
        const int result=livePose.contact(*a,*b,time,release,kind,donor);
        if(danceFrame&&time>=0&&(before!=livePose.recovering||result<=-4)){
            char msg[144]{};
            std::snprintf(msg,sizeof msg,"MMD_POSE_%s session=%d previousMask=%d pendingMask=%d result=%d",
                result<=-4?"TIMEOUT":livePose.recovering?"STALL_WAIT":"RESUMED",session,before,livePose.recovering,result);
            log_event_cb(msg);
        }
        if(time<0&&result>0){
            auto& d=wuwa_live_duo::desk;
            std::scoped_lock lock(d.mutex);
            auto& st=d.stage;
            if(d.enabled||!st.hand||st.kind!=kind||st.actors[st.lead].session!=session||!st.place_pair(result*.01f))return -1;
            auto& pose=wuwa_live_native_bones::duo_pose;
            if(kind==wuwa_live_duo::Duet&&st.castCount>0){
                for(int k=0;k<wuwa_live_native_bones::DuoPose::max_cast;++k)
                    pose.castSlots[k].store(k<st.castCount?st.castSlots[k]:-1);
            }else{
                pose.castSlots[0].store(st.lead);
                pose.castSlots[1].store(st.reply);
                for(int k=2;k<wuwa_live_native_bones::DuoPose::max_cast;++k)pose.castSlots[k].store(-1);
            }
        }
        return result;
    }

    static int __cdecl guest_control(int operation,int64_t generation) noexcept {
        namespace bones = wuwa_live_native_bones;
        switch(operation){
        // Shared interaction phase only. Keep the existing coarse clock for deadlines.
        case 49:
            if(!wuwa_live_dance::player.tick.load())return 0;
            return wuwa_live_dance::player.hideSpectator.load()||
                wuwa_live_dance::player.camera.load()||wuwa_live_duo::interaction_view.choice.load()!=0;
        case 48: {
            auto& dance=wuwa_live_dance::player;
            auto clip=dance.active.load();
            return clip&&dance.tick.load()&&clip->has_music&&dance.music.load()&&!dance.sound_error.load()?1:0;
        }
        case 45: {
            auto& dance=wuwa_live_dance::player;
            const int g=static_cast<int>(generation);
            auto ens=dance.ensemble.load();
            if(ens&&g>=0){
                const int p=g/3, w=g%3;
                if(p<ens->count&&ens->members[p].clip){
                    const auto& m=ens->members[p];
                    return m.clip->face_word((std::min)(dance.time.load(),m.clip->duration()),m.clipSide*3+w);
                }
                return 0;
            }
            auto clip=dance.active.load();
            return clip?clip->face_word(dance.time.load(),g):0;
        }
        case 46:
        case 47: {
            // Stage 2A: case 47 and case 46 share the EXACT same slot, clip, time, and TimelineEdit snapshot
            // via a per-actor thread_local 45-word batch cache (single timelineEdit load per actor per frame!).
            namespace tl = wuwa_live_timeline;
            auto& dance = wuwa_live_dance::player;
            struct FaceBatchCache {
                const void* clipPtr{};
                int clipSide{-1};
                uint64_t editVer{};
                float time{-1.f};
                bool assist{true};
                bool useV2{false};
                std::array<int, 45> words{};
            };
            static thread_local std::array<FaceBatchCache, tl::kMaxActors> faceCache{};

            const int g = static_cast<int>(generation);
            const int p = (operation == 47) ? g : (g >= 0 ? g / 45 : -1);
            const int w = (operation == 47) ? 0 : (g >= 0 ? g % 45 : -1);
            if (p < 0 || p >= tl::kMaxActors || w < 0 || w >= 45) return 0;

            auto ens = dance.ensemble.load();
            std::shared_ptr<const wuwa_live_dance::Clip> clip;
            int clipSide = 0;
            if (ens) {
                if (p >= ens->count || !ens->members[p].clip) return 0;
                clip = ens->members[p].clip;
                clipSide = ens->members[p].clipSide;
            } else {
                clip = dance.active.load();
                if (!clip || p >= clip->sides()) return 0;
                clipSide = p;
            }

            const float rawTime = dance.time.load();
            const float evalTime = (std::min)(rawTime, clip->duration());
            const bool assist = dance.assistGaze.load();
            const uint64_t ver = dance.timelineEditVer.load(std::memory_order_acquire);
            auto& c = faceCache[size_t(p)];

            const bool cacheHit = (operation == 46) && (w != 0) &&
                c.clipPtr == clip.get() && c.clipSide == clipSide &&
                c.editVer == ver && c.time == evalTime && c.assist == assist;
            if (!cacheHit) {
                const auto editSnap = dance.timelineEdit.load(std::memory_order_acquire);
                c.clipPtr = clip.get();
                c.clipSide = clipSide;
                c.editVer = ver;
                c.time = evalTime;
                c.assist = assist;
                c.useV2 = tl::actor_uses_face_v2(clip.get(), editSnap.get(), p);
                if (c.useV2) {
                    std::array<float, tl::kFaceChannels> weights{};
                    tl::eval_actor_face_180(clip.get(), clipSide, p, evalTime, editSnap.get(), assist, weights);
                    tl::pack_face_words_v2(weights, c.words);
                } else {
                    c.words.fill(0);
                }
            }
            return (operation == 47) ? (c.useV2 ? 1 : 0) : (c.useV2 ? c.words[size_t(w)] : 0);
        }
        case 44: return static_cast<int>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count() & 0x7fffffff);
        case 43: return bones::duo_pose.gaze(static_cast<int>(generation));
        case 40: bones::duo_pose.clear();return 0;
        case 41: bones::duo_pose.controls.store(generation);return 0;
        case 42: if(generation<0) bones::duo_pose.clear_mirrors(); else bones::duo_pose.clear_mirror(static_cast<int>(generation)); return 0;
        case 7:
            if(generation<=0){ bones::clear_all_guest_cross(); return 0; }
            if(const int slot=bones::decode_guest_slot(generation); slot>=0)
                bones::guest_cross_pool[slot].retire(bones::decode_guest_generation(generation));
            else bones::guest_cross.retire(static_cast<uint64_t>(generation));
            return 0;
        default: break;
        }
        const int slot = bones::decode_guest_slot(generation);
        auto& session = (slot >= 0) ? bones::guest_cross_pool[slot] : bones::guest_cross;
        const int64_t raw = (slot >= 0) ? static_cast<int64_t>(bones::decode_guest_generation(generation)) : generation;
        switch(operation){
        case 12: case 20: return session.diagnostic(raw,operation);
        case 34: case 35: session.switch_action(raw,GetTickCount64(),operation==35);break;
        case 2: session.pause(raw,true);break;
        case 3: session.pause(raw,false,GetTickCount64());break;
        case 4: return session.status(raw,GetTickCount64());
        }
        return 0;
    }
    static int __cdecl control_cross(int operation, int64_t generation) noexcept {
        return control_cross_operation(operation, generation, &request_cross_fill);
    }

    static int __cdecl publish_cross_grip(int64_t generation, uint32_t frame,
        const wuwa_live_native_bones::CrossGripGoal* goals, int count) noexcept {
        namespace bones = wuwa_live_native_bones;
        if (generation < 0) {
            const int64_t enc = -generation;
            const int slot = bones::decode_guest_slot(enc);
            auto& rig = (slot >= 0) ? bones::guest_cross_pool[slot] : bones::guest_cross;
            const uint64_t raw = (slot >= 0) ? bones::decode_guest_generation(enc) : static_cast<uint64_t>(enc);
            return rig.publish_grip(raw, frame, goals, count, GetTickCount64()) ? 1 : 0;
        }
        return bones::cross.publish_grip(static_cast<uint64_t>(generation),
            frame, goals, count, GetTickCount64()) ? 1 : 0;
    }

    static int __cdecl read_cross_grip(int64_t generation, uint32_t* frame, wuwa_live_pose::V3* points) noexcept {
        namespace bones = wuwa_live_native_bones;
        bones::CrossGripBaseline sample;
        bool ok = false;
        if (generation < 0) {
            const int64_t enc = -generation;
            const int slot = bones::decode_guest_slot(enc);
            auto& rig = (slot >= 0) ? bones::guest_cross_pool[slot] : bones::guest_cross;
            const uint64_t raw = (slot >= 0) ? bones::decode_guest_generation(enc) : static_cast<uint64_t>(enc);
            ok = frame && points && rig.read_grip_baseline(raw, sample);
        } else {
            ok = frame && points && bones::cross.read_grip_baseline(static_cast<uint64_t>(generation), sample);
        }
        if (!ok) return 0;
        *frame=sample.engine_frame;
        std::copy(sample.points.begin(),sample.points.end(),points);
        return static_cast<int>(sample.fingers);
    }

public:
    static int control_guest(int operation, int64_t generation) noexcept {
        return guest_control(operation, generation);
    }
    template <class RequestFill>
    static int control_cross_operation(int operation, int64_t generation, RequestFill&& request_fill) noexcept {
        namespace bones = wuwa_live_native_bones;
        const auto id = static_cast<uint64_t>(generation);
        switch (operation) {
        case 0: return cross_unloading_.load() ? -1 : cross_available_.load() ? 1 : 0;
        case 1: bones::cross.stop(id, true, GetTickCount64()); break;
        case 2: bones::cross.pause(id, true); break;
        case 3: bones::cross.pause(id, false, GetTickCount64()); break;
        case 4: return cross_unloading_.load() ? -1 : bones::cross.status(id, GetTickCount64());
        case 5: cross_owned_.store(true); break;
        case 6: cross_owned_.store(false); break;
        case 7: bones::cross.clear(); break;
        case 9: bones::cross.hold(id); break;
        case 34: case 35: bones::cross.switch_action(id,GetTickCount64(),operation==35); break;
        case 19: return request_fill();
        case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 20:
            return bones::cross.diagnostic(id, operation);
        case 8: return wuwa_live_state::bus.library_rate_percent.load();
        }
        if(operation>=21 && operation<=33) return bones::cross.soft_status(id,operation);
        if(operation>=10000 && operation<10000+wuwa_live_pose::max_bones)
            return bones::cross.watch_physics(id,operation-10000);
        return 0;
    }

private:
    static void __cdecl publish_pose_rig(uintptr_t mesh, uintptr_t asset, int count, int parent,
        const int* indices, const uint32_t* mask) noexcept {
        namespace bones = wuwa_live_native_bones;
        bones::Rig rig;
        if (mesh && asset && count>0 && count<=bones::pose::max_bones && indices && mask && parent>=-1 && parent<count) {
            rig.mesh=mesh; rig.asset=asset; rig.count=count; rig.pelvis_parent=parent;
            std::copy_n(indices,rig.index.size(),rig.index.begin());
            std::copy_n(mask,rig.freeze_mask.size(),rig.freeze_mask.begin());
            for (auto& i:rig.index) if (i<0 || i>=count || !rig.frozen(i)) i=-1;
            if (rig.index[0]<0 || rig.index[5]<0) rig={};
        }
        bones::game_tid.store(GetCurrentThreadId());
        bones::studio.set_rig(rig);
    }

    static int64_t __cdecl tick_pose(int operation,float x,float y,float z) noexcept {
        return static_cast<int64_t>(wuwa_live_native_bones::studio.managed_tick(operation,{x,y,z}));
    }

    static void __cdecl report_cinema(int active, int sequence, float x, float y, float z) noexcept {
        auto feed=wuwa_live_state::bus.read_camera();
        feed.from_wuwa_camera=false;
        feed.valid = active != 0;
        feed.idle_cinema_active = active != 0;
        feed.idle_cinema_shot_seq = static_cast<uint32_t>(sequence);
        feed.idle_cinema_shot_index = sequence - 1;
        feed.pos[0] = x; feed.pos[1] = y; feed.pos[2] = z;
        feed.tick_ms = GetTickCount64();
        wuwa_live_state::bus.update_camera(feed);
        if (!active) wuwa_live_state::bus.cinema_requested.store(false);
    }
    static int __cdecl plan_cinema(wuwa_live_cinema::Frame* frame,wuwa_live_cinema::Sweep sweep) {
        try { return frame?wuwa_live_cinema::session.update(*frame,sweep):0; }
        catch(const std::exception& error) {
            OutputDebugStringA("WuWaLive CINEMA_PLANNER_FAILED: ");OutputDebugStringA(error.what());OutputDebugStringA("\n");
            return 0;
        }
    }

    static void __cdecl publish_pose_camera(int64_t ticket,float x,float y,float z,float p,float y_angle,float r,float fov) noexcept {
        namespace bones = wuwa_live_native_bones;
        bones::studio.camera.write({bones::PoseSession::id(static_cast<uint64_t>(ticket)),GetTickCount64(),{{x,y,z},{p,y_angle,r},fov}});
    }

    static void __cdecl report_face_schema(int role,int skin,const char* mesh,const char* names) noexcept {
        try {
            if(!mesh || !names || strnlen_s(mesh,4096)>=4096 || strnlen_s(names,8192)>=8192) return;
            wuwa_live_state::FaceSchema schema;
            schema.role=role; schema.skin=skin; schema.mesh=mesh;
            std::string_view rest(names);
            while(!rest.empty()) {
                const auto end=rest.find('\n');
                const auto name=rest.substr(0,end);
                if(name.empty() || name.size()>96 || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")!=name.npos
                    || schema.channels.size()>=256) return;
                schema.channels.emplace_back(name);
                if(end==rest.npos) break;
                rest.remove_prefix(end+1);
            }
            if(role<0) {
                const int slot = (skin>=0 && skin<3) ? skin : 0;
                schema.role=-role;
                schema.skin=0;
                wuwa_live_state::guest_buses[slot].update_face_schema(std::move(schema));
            } else wuwa_live_state::bus.update_face_schema(std::move(schema));
        } catch(const std::bad_alloc&) {}
    }

    static void __cdecl report_state_cb(
        int in_world,
        int role_id, int skin_id, int model_id,
        int playing, int paused, int loading,
        int look_at_active, int look_at_yielded,
        const char* mesh_path,
        const char* skeleton_path,
        const char* active_asset,
        const char* stage,
        const char* last_error, int face_capabilities, int morph_count, int expression_id) noexcept {
        try {
            wuwa_live_state::RuntimeStatus st;
            st.host_ready = true;
            st.in_world = (in_world != 0);
            st.faulted = false;
            st.role_id = role_id;
            st.skin_id = skin_id;
            st.model_id = model_id;
            st.playing = (playing != 0);
            st.paused = (paused != 0);
            st.loading = (loading != 0);
            if (wuwa_live_state::bus.library_owned.load(std::memory_order_acquire)) {
                if (st.playing || st.loading) {
                    wuwa_live_state::bus.library_seen_active.store(true, std::memory_order_release);
                    wuwa_live_state::bus.library_idle_reports.store(0, std::memory_order_release);
                } else {
                    const uint32_t idle = wuwa_live_state::bus.library_idle_reports.fetch_add(1, std::memory_order_acq_rel) + 1;
                    if (!st.in_world || wuwa_live_state::bus.library_seen_active.load(std::memory_order_acquire) || idle >= 20) {
                        wuwa_live_state::bus.library_owned.store(false, std::memory_order_release);
                        wuwa_live_state::bus.library_seen_active.store(false, std::memory_order_release);
                        wuwa_live_state::bus.library_idle_reports.store(0, std::memory_order_release);
                    }
                }
            }
            st.look_at_active = (look_at_active != 0);
            st.look_at_yielded = (look_at_yielded != 0);
            st.face_capabilities = face_capabilities & 0xFF;
            st.photo_mode_active = (face_capabilities & (1 << 8)) != 0;
            st.photo_ui_hidden = (face_capabilities & (1 << 9)) != 0;
            st.morph_count = morph_count;
            st.expression_id = expression_id;
            if (mesh_path) st.mesh_path = mesh_path;
            if (skeleton_path) st.skeleton_path = skeleton_path;
            if (active_asset) st.active_asset_path = active_asset;
            if (stage) st.stage = stage;
            if (last_error) st.last_error = last_error;
            wuwa_live_catalog::Catalog::parse_mesh_path(st.mesh_path, st.body_type, st.role_key);
            if (wuwa_live_state::bus.update_status(st)) {
                const auto& catalog = wuwa_live_catalog::catalog;
                const auto curated = catalog.curated_for(st.body_type, st.skeleton_path);
                const auto exclusive = catalog.exclusive_for(st.role_id, st.role_key, st.body_type, st.skeleton_path);
                const auto showcase = catalog.showcase_for(st.role_id, st.role_key, st.body_type, st.skeleton_path);
                const auto story = catalog.story_for(st.role_id, st.role_key, st.body_type, st.skeleton_path);
                const std::string ready = "PLAYER_READY role=" + std::to_string(st.role_id) + " mesh=" + st.mesh_path
                    + " skel=" + st.skeleton_path + " curated=" + std::to_string(curated.size())
                    + " exclusive=" + std::to_string(exclusive.size())
                    + " showcase=" + std::to_string(showcase.size())
                    + " story=" + std::to_string(story.size());
                log_event_cb(ready.c_str());
            }
        } catch (...) {}
    }

    static int64_t __cdecl clock_ms_cb() noexcept {
        return static_cast<int64_t>(GetTickCount64());
    }

    void publish_bridge_status() {
        auto st = wuwa_live_state::bus.read_status();
        st.host_ready = prepared_.load(std::memory_order_acquire);
        st.faulted = faulted_.load(std::memory_order_acquire);
        st.stage = stage_;
        if (!last_error_.empty()) st.last_error = last_error_;
        wuwa_live_state::bus.update_status(st);
        const std::string combined = stage_ + (last_error_.empty() ? "" : (" | " + last_error_));
        if (combined != last_logged_stage_) {
            last_logged_stage_ = combined;
            write_log(combined);
        }
    }

public:
    void configure(const std::filesystem::path& game_dir, const void* host_data, size_t host_size) {
        std::scoped_lock lock(mutex_);
        game_dir_ = game_dir;
        host_dll_path_ = game_dir / L"WuWaLive" / L"Cache" / L"host-v0.8.4-hardened" / L"WuWaLive.Host.dll";
        log_path_ = game_dir / L"WuWaLive.log";
        camera_path_ = game_dir / L"WuWaCamera.addon64";
        const auto preserve_log=[](const std::filesystem::path& current){
            std::error_code ec;
            const auto size=std::filesystem::file_size(current,ec);
            if(!ec&&size>0){
                std::filesystem::copy_file(current,current.parent_path()/L"WuWaLive.previous.log",
                    std::filesystem::copy_options::overwrite_existing,ec);
                if(ec)OutputDebugStringA("WuWaLive: previous session log copy failed\n");
            }
        };
        preserve_log(log_path_);
        bool log_writable = false;
        try {
            std::ofstream trunc(log_path_, std::ios::trunc | std::ios::binary);
            log_writable = trunc.good();
        } catch (...) {}
        if (!log_writable) {
            const auto local_app = env_path(L"LOCALAPPDATA");
            if (!local_app.empty()) {
                try {
                    const auto fallback_dir = local_app / L"WuWaLive";
                    std::filesystem::create_directories(fallback_dir);
                    const auto fallback_log = fallback_dir / L"WuWaLive.log";
                    preserve_log(fallback_log);
                    std::ofstream trunc(fallback_log, std::ios::trunc | std::ios::binary);
                    if (trunc.good()) log_path_ = fallback_log;
                } catch (...) {}
            }
        }
        embedded_host_data_ = host_data;
        embedded_host_size_ = host_size;
        if (host_data && host_size > 0) {
            host_sha256_ = sha256_bytes(host_data, host_size);
        }
        start_tick_ = GetTickCount64();
        prepare_failures_ = 0;
        faulted_.store(false, std::memory_order_release);
        write_log("CONFIGURED host_sha256=" + host_sha256_);
        if(!log_writable)write_log("LOG_LOCATION=LOCALAPPDATA reason=GAME_LOG_UNWRITABLE");
    }

    void log_lifecycle(const char* message) const noexcept { write_log(message); }

    bool is_prepared() const { return prepared_.load(std::memory_order_acquire); }
    bool is_faulted() const { return faulted_.load(std::memory_order_acquire); }

    int read_preview(const char* path,void* receive,void* context){
        if(!is_prepared()||stopping_.load()||!preview_read_)return 14;
        void* args[]{&path,&receive,&context};
        void* exc=nullptr;
        auto* boxed=mono<void*>("mono_runtime_invoke",preview_read_,static_cast<void*>(nullptr),args,&exc);
        if(exc||!boxed)return 15;
        auto* result=mono<const int*>("mono_object_unbox",boxed);
        return result?*result:16;
    }

    void poll_prepare() noexcept {
        if (prepared_.load(std::memory_order_acquire) || faulted_.load(std::memory_order_acquire) ||
            stopping_.load(std::memory_order_acquire)) {
            return;
        }
        const auto v = wuwa_live_settings::store.get();
        if (!v.enabled) return;

        std::scoped_lock lock(mutex_);
        if (prepared_.load(std::memory_order_acquire) || faulted_.load(std::memory_order_acquire) ||
            stopping_.load(std::memory_order_acquire)) return;

        const uint64_t now = GetTickCount64();
        // 错峰启动：进入进程至少 3500ms 后再挂载托管 DLL，避开首启 JIT 高峰竞态
        if (start_tick_ && now >= start_tick_ && (now - start_tick_) < 3500) return;
        const uint64_t retry_interval = prepare_failures_ > 0 ? (std::min)(uint64_t{5000}, uint64_t{1500} + prepare_failures_ * 500ULL) : 1500ULL;
        if (last_attempt_tick_ && now >= last_attempt_tick_ && (now - last_attempt_tick_) < retry_interval) return;
        last_attempt_tick_ = now;

        try {
            stage_ = "LOCATE_CORECLR";
            runtime_ = GetModuleHandleW(L"coreclr.dll");
            if (!runtime_) { publish_bridge_status(); return; }

            stage_ = "LOCATE_ROOT_DOMAIN";
            auto* root_domain = mono<void*>("mono_get_root_domain");
            if (!root_domain) { publish_bridge_status(); return; }

            if (!mono<void*>("mono_thread_current")) {
                if (!mono<void*>("mono_thread_attach", root_domain)) throw std::runtime_error("Mono thread attach failed");
                thread_attached_ = true;
            }
            auto* domain = mono<void*>("mono_domain_get");
            if (!domain) domain = root_domain;

            stage_ = "LOCATE_GAME_ASSEMBLIES";
            std::pair<Bridge*, std::array<void*, 3>> found{this, {}};
            mono<void>("mono_assembly_foreach", &collect_assemblies, &found);
            if (!found.second[0] || !found.second[1] || !found.second[2]) {
                publish_bridge_status();
                return;
            }

            // Ordered identically to GameApi's CharacterAnimationComponent lookup.
            void* anim_cls{};
            for (const auto* name_space : {"", "Aki.Game", "CSharpScript.Game.NewWorld.Character.Common.Component"}) {
                anim_cls = mono<void*>("mono_class_from_name", found.second[0], name_space, "CharacterAnimationComponent");
                if (anim_cls) break;
            }
            auto* target_method = anim_cls ? mono<void*>("mono_class_get_method_from_name", anim_cls, "UpdateHeadRotation", 1) : nullptr;
            if (!target_method || !signature_matches(target_method, true, {0x0c}, 0x01)) {
                stage_ = anim_cls ? "WAITING_ANIM_METHOD_SIG" : "WAITING_ANIM_CLASS";
                publish_bridge_status();
                return;
            }

            stage_ = "EXTRACT_HOST_DLL";
            if (!embedded_host_data_ || !embedded_host_size_ || host_sha256_.empty()) {
                throw std::runtime_error("Embedded WuWaLiveHost.bin missing");
            }
            const auto candidates = host_dll_candidates(game_dir_);
            std::string last_extract_err;
            bool verified=false;
            unsigned attempt=0;
            for (const auto& candidate : candidates) {
                ++attempt;
                try {
                    const auto previous=sha256_file(candidate);
                    if(previous!=host_sha256_)
                        write_verified_file(candidate, embedded_host_data_, embedded_host_size_, host_sha256_);
                    write_log("HOST_CACHE candidate="+std::to_string(attempt)+" result="+
                        (previous==host_sha256_?"REUSED":previous.empty()?"CREATED":"REPLACED_HASH_MISMATCH"));
                    host_dll_path_=candidate;
                    verified=true;
                    break;
                } catch (const std::exception& err) {
                    last_extract_err = err.what();
                    write_log("HOST_CACHE candidate="+std::to_string(attempt)+" failed="+last_extract_err);
                }
            }
            if (!verified) throw std::runtime_error(last_extract_err);

            // Keep the verified cache for diagnostics. Give Mono its own copy of
            // the same bytes instead of resolving the DLL through the game file loader.
            stage_ = "OPEN_HOST_IMAGE";
            write_log("HOST_IMAGE_BEGIN");
            const auto open_path=mono_open_path_string(host_dll_path_);
            int status=0;
            auto* image=mono<void*>("mono_image_open_from_data",embedded_host_data_,
                static_cast<uint32_t>(embedded_host_size_),1,&status);
            if(!image)throw std::runtime_error("Host image rejected: "+std::to_string(status));
            stage_ = "LOAD_HOST_ASSEMBLY";
            write_log("HOST_IMAGE_OPEN");
            auto* host_asm=mono<void*>("mono_assembly_load_from",image,open_path.c_str(),&status);
            mono<void>("mono_image_close",image);
            auto* host_img=host_asm?mono<void*>("mono_assembly_get_image",host_asm):nullptr;
            if(!host_img)throw std::runtime_error("Host assembly rejected: "+std::to_string(status));
            write_log("HOST_DLL_LOADED path="+open_path);

            auto* host_cls = mono<void*>("mono_class_from_name", host_img, "WuWaLive", "LiveHost");
            auto* bind_m = host_cls ? mono<void*>("mono_class_get_method_from_name", host_cls, "BindAssemblies", 3) : nullptr;
            auto* init_m = host_cls ? mono<void*>("mono_class_get_method_from_name", host_cls, "Initialize", 4) : nullptr;
            auto* set_orig_m = host_cls ? mono<void*>("mono_class_get_method_from_name", host_cls, "SetOriginalUpdateHeadRotation", 1) : nullptr;
            auto* hook_m = host_cls ? mono<void*>("mono_class_get_method_from_name", host_cls, "OnUpdateHeadRotation", 2) : nullptr;
            auto* request_shutdown_m = host_cls ? mono<void*>("mono_class_get_method_from_name", host_cls, "RequestHeadShutdown", 0) : nullptr;
            auto* shutdown_status_m = host_cls ? mono<void*>("mono_class_get_method_from_name", host_cls, "HeadShutdownStatus", 0) : nullptr;
            if (!bind_m || !init_m || !set_orig_m || !hook_m || !request_shutdown_m || !shutdown_status_m) {
                throw std::runtime_error("WuWaLive.LiveHost entrypoints missing");
            }
            if (!signature_matches(bind_m, false, {0x12, 0x12, 0x12}, 0x0e) ||
                !signature_matches(init_m, false, {0x18, 0x18, 0x18, 0x18}, 0x01) ||
                !signature_matches(set_orig_m, false, {0x18}, 0x01) ||
                !signature_matches(request_shutdown_m, false, {}, 0x01) ||
                !signature_matches(shutdown_status_m, false, {}, 0x08) ||
                !signature_matches(hook_m, false, {0x1c, 0x0c}, 0x01)) {
                throw std::runtime_error("WuWaLive.LiveHost signature mismatch");
            }

            preview_read_=mono<void*>("mono_class_get_method_from_name",host_cls,"ReadPreviewFile",3);
            if(preview_read_&&!signature_matches(preview_read_,false,{0x18,0x18,0x18},0x08))preview_read_=nullptr;
            stage_ = "BIND_ACTUAL_ASSEMBLIES";
            std::array<uint32_t, 3> handles{};
            const auto free_handles = [&]() {
                release_handles(handles, [&](uint32_t h) { mono<void>("mono_gchandle_free", h); });
            };
            try {
                for (size_t i = 0; i < 3; ++i) {
                    auto* asm_ptr = mono<void*>("mono_image_get_assembly", found.second[i]);
                    auto* obj = asm_ptr ? mono<void*>("mono_assembly_get_object", domain, asm_ptr) : nullptr;
                    if (!obj || !(handles[i] = mono<uint32_t>("mono_gchandle_new", obj, 1))) {
                        throw std::runtime_error("Failed to pin actual runtime assembly object");
                    }
                }
                std::array<void*, 3> bind_args{};
                for (size_t i = 0; i < 3; ++i) bind_args[i] = mono<void*>("mono_gchandle_get_target", handles[i]);
                void* exc{};
                auto* res = mono<void*>("mono_runtime_invoke", bind_m, static_cast<void*>(nullptr), bind_args.data(), &exc);
                if (exc || !res) throw std::runtime_error("BindAssemblies threw exception");
                const auto status_str = mono_string_utf8(res);
                if (status_str != "PASS") throw std::runtime_error("BindAssemblies rejected: " + status_str);
            } catch (...) {
                free_handles();
                throw;
            }
            free_handles();

            stage_ = "INITIALIZE_HOST";
            uintptr_t p_poll = reinterpret_cast<uintptr_t>(&poll_config_cb);
            uintptr_t p_report = reinterpret_cast<uintptr_t>(&report_state_cb);
            uintptr_t p_clock = reinterpret_cast<uintptr_t>(&clock_ms_cb);
            uintptr_t p_log = reinterpret_cast<uintptr_t>(&log_event_cb);
            void* init_args[]{&p_poll, &p_report, &p_clock, &p_log};
            void* exc{};
            mono<void*>("mono_runtime_invoke", init_m, static_cast<void*>(nullptr), init_args, &exc);
            if (exc) throw std::runtime_error("Initialize threw exception");

            auto* duo=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeStudio",6);
            if(!duo||!signature_matches(duo,false,{0x18,0x18,0x18,0x18,0x18,0x18},0x01))
                throw std::runtime_error("Studio bridge unavailable");
            uintptr_t poll_duo=reinterpret_cast<uintptr_t>(&studio_poll), begin_duo=reinterpret_cast<uintptr_t>(&begin_cross<true>),
                sample_duo=reinterpret_cast<uintptr_t>(&sample_cross<true>), control_duo=reinterpret_cast<uintptr_t>(&guest_control);
            uintptr_t pair_duo=reinterpret_cast<uintptr_t>(&begin_cross<true,true>);
            uintptr_t hand_duo=reinterpret_cast<uintptr_t>(&hand_frame);
            void* duo_args[]{&poll_duo,&begin_duo,&sample_duo,&control_duo,&pair_duo,&hand_duo};
            mono<void*>("mono_runtime_invoke",duo,static_cast<void*>(nullptr),duo_args,&exc);
            if(exc)throw std::runtime_error("InitializeStudio failed");

            if(auto* squad=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeStudioSquad",1);
               squad && signature_matches(squad,false,{0x18},0x01)) {
                uintptr_t poll_slot=reinterpret_cast<uintptr_t>(&studio_slot_poll);
                void* squad_args[]{&poll_slot};
                mono<void*>("mono_runtime_invoke",squad,static_cast<void*>(nullptr),squad_args,&exc);
                if(exc)throw std::runtime_error("InitializeStudioSquad failed");
            }

            if(auto* guide=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeStageGuide",1);
               guide&&signature_matches(guide,false,{0x18},0x01)){
                uintptr_t callback=reinterpret_cast<uintptr_t>(&stage_guide);
                void* args[]{&callback};
                mono<void*>("mono_runtime_invoke",guide,static_cast<void*>(nullptr),args,&exc);
                if(exc)throw std::runtime_error("InitializeStageGuide failed");
            }
            if(auto* live_pose=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeStudioLivePose",1);
               live_pose && signature_matches(live_pose,false,{0x18},0x01)) {
                uintptr_t publish_pose=reinterpret_cast<uintptr_t>(&studio_live_pose);
                void* live_pose_args[]{&publish_pose};
                mono<void*>("mono_runtime_invoke",live_pose,static_cast<void*>(nullptr),live_pose_args,&exc);
                if(exc)throw std::runtime_error("InitializeStudioLivePose failed");
            }

            if(auto* init_mirror=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeStudioMirror",1);
               init_mirror && signature_matches(init_mirror,false,{0x18},0x01)) {
                uintptr_t mirror_fn=reinterpret_cast<uintptr_t>(&begin_mirror_slot);
                void* mirror_args[]{&mirror_fn};
                mono<void*>("mono_runtime_invoke",init_mirror,static_cast<void*>(nullptr),mirror_args,&exc);
                if(exc)throw std::runtime_error("InitializeStudioMirror failed");
            }
            if(auto* init_ens=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeStudioEnsemble",1);
               init_ens && signature_matches(init_ens,false,{0x18},0x01)) {
                uintptr_t world_fn=reinterpret_cast<uintptr_t>(&publish_cast_world);
                void* ens_args[]{&world_fn};
                mono<void*>("mono_runtime_invoke",init_ens,static_cast<void*>(nullptr),ens_args,&exc);
                if(exc)throw std::runtime_error("InitializeStudioEnsemble failed");
            }

            auto* init_face = mono<void*>("mono_class_get_method_from_name", host_cls, "InitializeFaceEditor", 1);
            if (!init_face || !signature_matches(init_face,false,{0x18},0x01))
                throw std::runtime_error("Face editor bridge entrypoint unavailable");
            uintptr_t face_report=reinterpret_cast<uintptr_t>(&report_face_schema);
            void* face_args[]{&face_report};
            mono<void*>("mono_runtime_invoke",init_face,static_cast<void*>(nullptr),face_args,&exc);
            if(exc) throw std::runtime_error("InitializeFaceEditor failed");

            auto* init_cinema = mono<void*>("mono_class_get_method_from_name", host_cls, "InitializeCinema", 2);
            if (!init_cinema || !signature_matches(init_cinema, false, {0x18,0x18}, 0x01))
                throw std::runtime_error("Cinema bridge entrypoint unavailable");
            uintptr_t cinema_report = reinterpret_cast<uintptr_t>(&report_cinema);
            uintptr_t cinema_plan=reinterpret_cast<uintptr_t>(&plan_cinema);
            void* cinema_args[]{&cinema_report,&cinema_plan};
            mono<void*>("mono_runtime_invoke", init_cinema, static_cast<void*>(nullptr), cinema_args, &exc);
            if (exc) throw std::runtime_error("InitializeCinema failed");

            try {
                auto* init_pose = mono<void*>("mono_class_get_method_from_name", host_cls, "InitializePoseStudio", 3);
                if (!init_pose || !signature_matches(init_pose, false, {0x18, 0x18, 0x18}, 0x01)) {
                    throw std::runtime_error("pose studio bridge entrypoint unavailable");
                }
                uintptr_t rig = reinterpret_cast<uintptr_t>(&publish_pose_rig);
                uintptr_t tick = reinterpret_cast<uintptr_t>(&tick_pose);
                uintptr_t camera = reinterpret_cast<uintptr_t>(&publish_pose_camera);
                void* args[]{&rig, &tick, &camera};
                exc = nullptr;
                mono<void*>("mono_runtime_invoke", init_pose, static_cast<void*>(nullptr), args, &exc);
                if (exc) throw std::runtime_error("InitializePoseStudio failed");
            } catch (const std::exception& error) {
                write_log(std::string("[PoseStudio] UNAVAILABLE ") + error.what());
            }
            try {
                auto* init_cross = mono<void*>("mono_class_get_method_from_name", host_cls, "InitializeCrossAnim", 3);
                if (!init_cross || !signature_matches(init_cross, false, {0x18, 0x18, 0x18}, 0x01))
                    throw std::runtime_error("cross-animation bridge entrypoint unavailable");
                uintptr_t begin = reinterpret_cast<uintptr_t>(&begin_cross<false>);
                uintptr_t control = reinterpret_cast<uintptr_t>(&control_cross);
                uintptr_t sample = reinterpret_cast<uintptr_t>(&sample_cross<false>);
                void* args[]{&begin, &control, &sample};
                exc = nullptr;
                mono<void*>("mono_runtime_invoke", init_cross, static_cast<void*>(nullptr), args, &exc);
                if (exc) throw std::runtime_error("InitializeCrossAnim failed");
            } catch (const std::exception& error) {
                write_log(std::string("[CrossAnim] UNAVAILABLE ") + error.what());
            }
            try {
                auto* init_grip=mono<void*>("mono_class_get_method_from_name",host_cls,"InitializePropGrip",2);
                if (!init_grip || !signature_matches(init_grip,false,{0x18,0x18},0x01))
                    throw std::runtime_error("prop grip bridge entrypoint unavailable");
                uintptr_t publish=reinterpret_cast<uintptr_t>(&publish_cross_grip);
                uintptr_t read=reinterpret_cast<uintptr_t>(&read_cross_grip);
                void* args[]{&publish,&read};
                exc=nullptr;
                mono<void*>("mono_runtime_invoke",init_grip,static_cast<void*>(nullptr),args,&exc);
                if (exc) throw std::runtime_error("InitializePropGrip failed");
            } catch (const std::exception& error) {
                write_log(std::string("[CrossGrip] UNAVAILABLE ") + error.what());
            }

            try {
                auto* init = mono<void*>("mono_class_get_method_from_name",host_cls,"InitializeCrossSoftPhysics",3);
                if(!init || !signature_matches(init,false,{0x18,0x18,0x18},0x01))
                    throw std::runtime_error("InitializeCrossSoftPhysics unavailable");
                uintptr_t rig=reinterpret_cast<uintptr_t>(&configure_cross_soft);
                uintptr_t frame=reinterpret_cast<uintptr_t>(&publish_cross_soft);
                uintptr_t compare=reinterpret_cast<uintptr_t>(&compare_cross_soft);
                void* args[]{&rig,&frame,&compare};
                void* error{};
                mono<void*>("mono_runtime_invoke",init,static_cast<void*>(nullptr),args,&error);
                if(error) throw std::runtime_error("InitializeCrossSoftPhysics failed");
            } catch(const std::exception& error) {
                write_log(std::string("[CrossSoft] UNAVAILABLE ")+error.what());
            }

            stage_ = "INSTALL_HEAD_ROTATION_HOOK";
            auto* target_code = compile_and_verify(target_method);
            auto* hook_code = compile_and_verify(hook_m);
            auto created = SafetyHookInline::create(target_code, hook_code, SafetyHookInline::StartDisabled);
            if (!created) throw std::runtime_error("SafetyHook create failed");
            head_hook_ = std::move(*created);

            uintptr_t orig_tramp = reinterpret_cast<uintptr_t>(head_hook_.original<void*>());
            void* orig_args[]{&orig_tramp};
            exc = nullptr;
            mono<void*>("mono_runtime_invoke", set_orig_m, static_cast<void*>(nullptr), orig_args, &exc);
            if (exc) {
                head_hook_.reset();
                throw std::runtime_error("SetOriginalUpdateHeadRotation threw exception");
            }

            if (!head_hook_.enable()) {
                head_hook_.reset();
                throw std::runtime_error("SafetyHook enable failed");
            }

            head_set_original_ = set_orig_m;
            head_request_shutdown_ = request_shutdown_m;
            head_shutdown_status_ = shutdown_status_m;
            head_target_ = target_code;
            stage_ = "LIVE_HOST_READY";
            last_error_.clear();
            prepared_.store(true, std::memory_order_release);
            publish_bridge_status();
        } catch (const std::exception& e) {
            last_error_ = e.what();
            const bool fatal = last_error_.starts_with("Host image rejected:") || last_error_.starts_with("Host assembly rejected:") ||
                last_error_.find("BindAssemblies rejected:") != std::string::npos
                || last_error_.find("signature mismatch") != std::string::npos
                || last_error_.find("entrypoints missing") != std::string::npos;
            if (fatal || ++prepare_failures_ >= 8) {
                faulted_.store(true, std::memory_order_release);
            } else {
                write_log("PREPARE_RETRY attempt=" + std::to_string(prepare_failures_) + " stage=" + stage_ + " err=" + last_error_);
            }
            publish_bridge_status();
        } catch (...) {
            last_error_ = "Unexpected WuWaLive bridge error";
            if (++prepare_failures_ >= 8) {
                faulted_.store(true, std::memory_order_release);
            }
            publish_bridge_status();
        }
    }

    void poll_native_bones() noexcept {
        namespace bones = wuwa_live_native_bones;
        if(stopping_.load(std::memory_order_acquire))return;
        if (bones::state.load() != bones::HookState::ready) return;
        const auto& diag = bones::diagnostics;
        const auto emit = [&](const char* event, bool& logged) {
            if (logged) return;
            logged = true;
            char line[192];
            const auto tid = diag.worker_tid.load();
            snprintf(line, sizeof(line), "[NativeBone] %s hits=%llu writes=%llu caller_rva=0x%llX thread=%s/%lu local_num=%d",
                event, static_cast<unsigned long long>(diag.hits.load()), static_cast<unsigned long long>(diag.writes.load()),
                static_cast<unsigned long long>(diag.caller_rva.load()), tid == bones::game_tid.load() ? "main" : "worker",
                tid, diag.local_num.load());
            write_log(line);
        };
        if (diag.hits.load()) emit("FIRST_HIT", native_hit_logged_);
        if (diag.writes.load()) emit("FIRST_WRITE", native_write_logged_);
        if (const auto first = diag.first_write_tick.load(); first && diag.last_write_tick.load() >= first + 1000)
            emit("STEADY_1S", native_steady_logged_);
    }

    void detach_worker_thread() noexcept {
        std::scoped_lock lock(mutex_);
        if (thread_attached_ && runtime_) {
            try {
                auto* cur = mono<void*>("mono_thread_current");
                if (cur) mono<void>("mono_thread_detach", cur);
            } catch (...) {}
            thread_attached_ = false;
        }
    }

    void request_stop() noexcept {
        stopping_.store(true, std::memory_order_release);
        cross_unloading_.store(true);
    }

    // Run only after the installer thread has joined. Do not hold mutex_ while
    // the game-thread update can still be finishing a Fill readiness request.
    bool shutdown() noexcept {
        request_stop();
        bool safe = true;
        if (head_hook_) {
            void* attached{};
            try {
                if (!mono<void*>("mono_thread_current")) {
                    auto* root = mono<void*>("mono_get_root_domain");
                    if (!root || !(attached = mono<void*>("mono_thread_attach", root)))
                        throw std::runtime_error("HEAD_SHUTDOWN_THREAD_ATTACH_FAILED");
                }
                const auto invoke = [&](void* method, void** args = nullptr) {
                    void* exc{};
                    auto* result = mono<void*>("mono_runtime_invoke", method, static_cast<void*>(nullptr), args, &exc);
                    if (exc) throw std::runtime_error("HEAD_SHUTDOWN_MANAGED_INVOKE_FAILED");
                    return result;
                };
                const auto status = [&]() {
                    auto* boxed = invoke(head_shutdown_status_);
                    auto* result = boxed ? mono<const int*>("mono_object_unbox", boxed) : nullptr;
                    if (!result) throw std::runtime_error("HEAD_SHUTDOWN_STATUS_UNAVAILABLE");
                    return *result;
                };
                invoke(head_request_shutdown_);
                int phase = wait_for_head_status(status, 1, 500);
                if (!head_hook_.disable()) throw std::runtime_error("HEAD_SHUTDOWN_DISABLE_FAILED");

                // An already redirected thread may be before the managed counter
                // increment. Its first pointer load must now call restored stock code.
                uintptr_t restored = reinterpret_cast<uintptr_t>(head_target_);
                void* args[]{&restored};
                invoke(head_set_original_, args);
                if (phase != 0) phase = wait_for_head_status(status, 2, 500);
                if (phase == 2) head_hook_.reset();
                else throw std::runtime_error(phase == 0 ? "HEAD_CLEANUP_TIMEOUT" : "HEAD_IN_FLIGHT_TIMEOUT");
            } catch (const std::exception& error) {
                safe = false;
                write_log(std::string("[HeadHook] UNLOAD_TRAMPOLINE_RETAINED ") + error.what());
            }
            if (attached) {
                try { mono<void*>("mono_thread_detach", attached); }
                catch (const std::exception& error) {
                    write_log(std::string("[HeadHook] UNLOAD_THREAD_DETACH_FAILED ") + error.what());
                }
            }
        }
        if (cross_owned_.load()) {
            safe = false;
            write_log("[CrossAnim] UNLOAD_PROXY_CLEANUP_NOT_ACKNOWLEDGED");
        }
        cross_available_.store(false);
        wuwa_live_native_bones::cross.clear();
        wuwa_live_native_bones::duo_pose.clear();
        wuwa_live_native_bones::duo_pose.clear_mirrors();
        wuwa_live_native_bones::clear_all_guest_cross();
        wuwa_live_native_bones::studio.set_rig({});
        if (!release_bone_lease(bone_host_, bone_host_module_, bone_lease_)) {
            safe = false;
            write_log("[NativeBone] PEERHOST_V1_4_LEASE_RELEASE_FAILED; retaining Camera and Live modules");
        }
        if (!wuwa_live_native_bones::hook.shutdown()) {
            safe = false;
            write_log("[NativeBone] UNLOAD_TRAMPOLINE_RETAINED");
        }
        prepared_.store(false, std::memory_order_release);
        return safe;
    }
};

inline Bridge bridge;

inline int Bridge::request_cross_fill() noexcept { return bridge.ensure_cross_fill(); }

inline void __cdecl Bridge::log_event_cb(const char* message) noexcept {
    if (message && *message) bridge.write_log(message);
}

} // namespace wuwa_live_bridge

