#pragma once
#include "WuWaLivePoseDeadline.hpp"
#include "WuWaLiveInteraction.hpp"
#include <Windows.h>
#include <intrin.h>
#include <safetyhook.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <bit>
#include <mutex>
#include "WuWaLivePoseMath.hpp"
#include "Native35.hpp"
#include "WuWaLivePreview.hpp"
#include "WuWaCameraExtensionAbi.h"

namespace wuwa_live_native_bones {

inline constexpr int entry_pattern[] = {
    0x48, 0x85, 0xD2, 0x0F, 0x84, -1, -1, -1, -1, 0x48, 0x8B, 0xC4,
    0x48, 0x89, 0x78, 0x20, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81,
    0xEC, -1, -1, -1, -1, 0x48, 0x89, 0x58, 0x08, 0x49, 0x8B, 0xF9, 0x8B,
    0x9A, 0xD0, 0x03, 0x00, 0x00
};
inline constexpr uint8_t parent_read[] = {0x48, 0x63, 0x4C, 0xC8, 0x0C};
inline constexpr size_t parent_window = 0x280;

struct Signature {
    size_t offset{}, matches{};
    bool parent_found{};
    bool valid() const noexcept { return matches == 1 && parent_found; }
};

inline Signature scan(std::span<const uint8_t> code, bool layout40 = false) noexcept {
    Signature result;
    size_t consumed = 0;
    while (code.size() >= std::size(entry_pattern)) {
        const auto* first = static_cast<const uint8_t*>(
            std::memchr(code.data(), entry_pattern[0], code.size() - std::size(entry_pattern) + 1));
        if (!first) break;
        const size_t offset = static_cast<size_t>(first - code.data());
        bool equal = true;
        for (size_t i = 1; i < std::size(entry_pattern); ++i) {
            // Reference skeleton count is at 0x3D8 on the reviewed CN, Bilibili and Global 4.0 images.
            const int expected = layout40 && i == std::size(entry_pattern) - 4 ? 0xD8 : entry_pattern[i];
            if (expected != -1 && first[i] != expected) {
                equal = false;
                break;
            }
        }
        if (equal) {
            if (++result.matches != 1) break;
            result.offset = consumed + offset;
            const auto window = code.subspan(offset, (std::min)(code.size() - offset, parent_window + 1));
            result.parent_found = std::search(window.begin(), window.end(), std::begin(parent_read),
                std::end(parent_read)) != window.end();
        }
        consumed += offset + 1;
        code = code.subspan(offset + 1);
    }
    return result;
}

inline bool readable(const void* data, size_t size, const void* image) noexcept {
    auto address = reinterpret_cast<uintptr_t>(data);
    while (size) {
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &page, sizeof(page))
            || page.State != MEM_COMMIT || page.AllocationBase != image || (page.Protect & PAGE_GUARD)) return false;
        switch (page.Protect & 0xff) {
        case PAGE_READONLY: case PAGE_READWRITE: case PAGE_WRITECOPY:
        case PAGE_EXECUTE_READ: case PAGE_EXECUTE_READWRITE: case PAGE_EXECUTE_WRITECOPY:
            break;
        default: return false;
        }
        const size_t covered = (std::min)(size,
            reinterpret_cast<uintptr_t>(page.BaseAddress) + page.RegionSize - address);
        address += covered;
        size -= covered;
    }
    return true;
}

inline bool executable_code(const IMAGE_SECTION_HEADER& section) noexcept {
    constexpr DWORD code_flags = IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE;
    return (section.Characteristics & code_flags) == code_flags;
}

inline const uint8_t* locate_main_entry(const uint8_t* image, size_t& image_size) noexcept {
    if (!image || !readable(image, sizeof(IMAGE_DOS_HEADER), image)) return {};
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER))
        || dos->e_lfanew > 0x100000) return {};
    const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    if (!readable(pe, sizeof(*pe), image) || pe->Signature != IMAGE_NT_SIGNATURE
        || pe->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64
        || pe->FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64)
        || pe->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return {};
    const auto* sections = IMAGE_FIRST_SECTION(pe);
    if (!readable(sections, pe->FileHeader.NumberOfSections * sizeof(*sections), image)) return {};
    const uint8_t* entry = nullptr;
    const auto size = pe->OptionalHeader.SizeOfImage;
    const auto timestamp = pe->FileHeader.TimeDateStamp;
    const bool cn_or_bili40 = (size == 0xB901000 || size == 0xB8FD000) && timestamp == 0x6B203AD1;
    const bool global40 = size == 0xB85F000 && timestamp == 0x6B203ACB;
    const size_t expected_entry = cn_or_bili40 ? 0x55FF7F0 : global40 ? 0x55EDFB0 : 0;
    size_t total_matches = 0;
    // The official client labels its .text-equivalent code section ".std".
    // Inspect every executable code section to enforce uniqueness across the image.
    for (WORD i = 0; i < pe->FileHeader.NumberOfSections; ++i) {
        const auto& section = sections[i];
        if (!executable_code(section)) continue;
        const auto length = section.Misc.VirtualSize;
        if (!length || section.VirtualAddress >= size || length > size - section.VirtualAddress) return nullptr;
        const auto* start = image + section.VirtualAddress;
        if (!readable(start, length, image)) return nullptr;
        const std::span<const uint8_t> code{start, length};
        const Signature signatures[]{scan(code, true), expected_entry ? Signature{} : scan(code, false)};
        for (const auto& sig : signatures) {
            if (!sig.matches) continue;
            total_matches += sig.matches;
            if (total_matches != 1 || !sig.valid()) return nullptr;
            if (expected_entry && section.VirtualAddress + sig.offset != expected_entry) return nullptr;
            entry = start + sig.offset;
        }
    }
    if (total_matches != 1) return nullptr;
    image_size = pe->OptionalHeader.SizeOfImage;
    return entry;
}

using Angles = std::array<float, 3>;
using Indices = std::array<int, 3>;
inline constexpr Indices missing_indices{-1, -1, -1};

struct Snapshot {
    uintptr_t mesh, asset;
    bool enabled;
    Indices indices;
    std::array<Angles, 3> angles;
};
static_assert(std::is_trivial_v<Snapshot> && std::is_standard_layout_v<Snapshot>);
static_assert(std::atomic<uintptr_t>::is_always_lock_free && std::atomic<float>::is_always_lock_free);

inline bool has_rotation(const Angles& angles) noexcept {
    for (float angle : angles)
        if (std::isfinite(angle) && std::abs(angle) >= 0.01f) return true;
    return false;
}

inline float clamp_angle(float angle) noexcept {
    return std::isfinite(angle) ? (std::clamp)(angle, -60.f, 60.f) : 0.f;
}

// Writers are serialized by BoneProbeBus. Atomics also cover payload reads that lose a race
// with a writer. A worker that cannot obtain a coherent snapshot leaves the evaluation alone.
class Publication {
    std::atomic<uint64_t> sequence_{0};
    std::atomic<uintptr_t> mesh_{0}, asset_{0};
    std::atomic<bool> enabled_{false};
    std::atomic<int> indices_[3]{};
    std::atomic<float> angles_[3][3]{};

public:
    void publish(const Snapshot& value) noexcept {
        sequence_.fetch_add(1);
        mesh_.store(value.mesh);
        asset_.store(value.asset);
        enabled_.store(value.enabled);
        for (size_t i = 0; i < value.indices.size(); ++i) {
            indices_[i].store(value.indices[i]);
            for (size_t axis = 0; axis < value.angles[i].size(); ++axis)
                angles_[i][axis].store(value.angles[i][axis]);
        }
        sequence_.fetch_add(1);
    }

    bool matches(uintptr_t mesh, uintptr_t asset) const noexcept {
        return mesh && asset && mesh == mesh_.load(std::memory_order_relaxed)
            && asset == asset_.load(std::memory_order_relaxed);
    }

    bool read(uintptr_t mesh, uintptr_t asset, Snapshot& value) const noexcept {
        for (int attempt = 0; attempt < 3; ++attempt) {
            const auto before = sequence_.load();
            if (before & 1) continue;
            value.mesh = mesh_.load();
            value.asset = asset_.load();
            if (value.mesh != mesh || value.asset != asset) return false;
            value.enabled = enabled_.load();
            if (value.enabled) {
                for (size_t i = 0; i < value.indices.size(); ++i) {
                    value.indices[i] = indices_[i].load();
                    for (size_t axis = 0; axis < value.angles[i].size(); ++axis)
                        value.angles[i][axis] = angles_[i][axis].load();
                }
            }
            if (sequence_.load() == before) return true;
        }
        return false;
    }
};

struct LocalArray {
    void* data;
    int32_t num, max;
};
static_assert(sizeof(LocalArray) == 16 && offsetof(LocalArray, num) == 8);
inline constexpr size_t transform_stride = 48;

struct Quaternion { float x, y, z, w; };
static_assert(sizeof(Quaternion) == 16);

inline Quaternion multiply(Quaternion a, Quaternion b) noexcept {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

inline float length_squared(Quaternion q) noexcept {
    return q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
}

inline Quaternion euler_to_quat(const Angles& angles) noexcept {
    constexpr float half_radians = 0.00872664626f;
    const float x = clamp_angle(angles[0]) * half_radians;
    const float y = clamp_angle(angles[1]) * half_radians;
    const float z = clamp_angle(angles[2]) * half_radians;
    // Apply local X, then Y, then Z within the delta.
    return multiply(multiply({0, 0, std::sin(z), std::cos(z)}, {0, std::sin(y), 0, std::cos(y)}),
        {std::sin(x), 0, 0, std::cos(x)});
}

struct Diagnostics {
    std::atomic<uint64_t> hits{0}, writes{0}, first_write_tick{0}, last_write_tick{0};
    std::atomic<uintptr_t> caller_rva{0};
    std::atomic<DWORD> worker_tid{0};
    std::atomic<int32_t> local_num{0};
};

using Fill = void (*)(void*, void*, void*, void*);

// Multiple workers can read the same LocalSpace. A mutation has to exclude those reads
// until its stack backup is restored. Non-target evaluations never enter this gate.
class LocalEvaluation {
    static constexpr uint32_t exclusive = uint32_t{1} << 31;
    static inline std::array<std::atomic<uint32_t>, 256> gates_{};
    static inline thread_local LocalEvaluation* current_{};
    LocalEvaluation* previous_{current_};
    std::atomic<uint32_t>* gate_;
    const void* data_;
    bool acquired_{};
    bool may_write_;

public:
    LocalEvaluation(const void* data, bool write) noexcept
        : gate_(&gates_[(reinterpret_cast<uintptr_t>(data) >> 4) % gates_.size()]), data_(data), may_write_(write) {
        LocalEvaluation* owner = nullptr;
        for (auto* entry = previous_; entry; entry = entry->previous_) {
            if (entry->data_ == data) may_write_ = false;
            if (entry->gate_ == gate_ && entry->acquired_) owner = entry;
        }
        if (owner) {
            may_write_ &= owner->may_write_;
        } else {
            for (;;) {
                auto readers = gate_->load(std::memory_order_relaxed);
                if (may_write_ ? readers == 0 : readers < exclusive) {
                    const auto requested = may_write_ ? exclusive : readers + 1;
                    if (gate_->compare_exchange_weak(readers, requested, std::memory_order_acquire,
                        std::memory_order_relaxed)) break;
                }
                if (!SwitchToThread()) YieldProcessor();
            }
            acquired_ = true;
        }
        current_ = this;
    }

    ~LocalEvaluation() {
        current_ = previous_;
        if (acquired_) gate_->fetch_sub(may_write_ ? exclusive : 1, std::memory_order_release);
    }

    bool may_write() const noexcept { return may_write_; }
};

inline void invoke(const Publication& publication, Diagnostics& stats, Fill original,
    void* mesh, void* asset, void* local, void* comp, uintptr_t caller_rva) {
    const auto mesh_ptr = reinterpret_cast<uintptr_t>(mesh), asset_ptr = reinterpret_cast<uintptr_t>(asset);
    if (!publication.matches(mesh_ptr, asset_ptr)) {
        original(mesh, asset, local, comp);
        return;
    }

    const auto* array = static_cast<const LocalArray*>(local);
    stats.caller_rva.store(caller_rva, std::memory_order_relaxed);
    stats.worker_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
    stats.local_num.store(array ? array->num : 0, std::memory_order_relaxed);
    stats.hits.fetch_add(1, std::memory_order_relaxed);
    if (!array || !array->data || array->num <= 0 || array->num >= 4096 || array->max < array->num) {
        original(mesh, asset, local, comp);
        return;
    }

    Snapshot target{};
    const bool active = publication.read(mesh_ptr, asset_ptr, target) && target.enabled
        && std::any_of(target.angles.begin(), target.angles.end(), has_rotation);
    LocalEvaluation evaluation(array->data, active);
    if (!evaluation.may_write() || !publication.read(mesh_ptr, asset_ptr, target)
        || !target.enabled || std::none_of(target.angles.begin(), target.angles.end(), has_rotation)) {
        original(mesh, asset, local, comp);
        return;
    }

    // Restore bytes on this stack before handing the shared local storage to another worker.
    struct Restore {
        struct Slot { std::byte* address; Quaternion rotation; };
        std::array<Slot, 3> slots;
        size_t size{};
        ~Restore() {
            while (size) {
                const auto& slot = slots[--size];
                std::memcpy(slot.address, &slot.rotation, sizeof(slot.rotation));
            }
        }
    } restore;
    for (size_t i = 0; i < target.indices.size(); ++i) {
        const int index = target.indices[i];
        if (index < 0 || index >= array->num || !has_rotation(target.angles[i])) continue;
        auto* slot = static_cast<std::byte*>(array->data) + index * transform_stride;
        const auto end = restore.slots.begin() + restore.size;
        if (std::any_of(restore.slots.begin(), end, [slot](const auto& saved) { return saved.address == slot; })) continue;
        Quaternion base;
        std::memcpy(&base, slot, sizeof(base));
        const float norm = length_squared(base);
        if (!(norm >= 0.25f && norm <= 4.f)) continue;
        auto delta = multiply(base, euler_to_quat(target.angles[i]));
        const float inverse = 1.f / std::sqrt(length_squared(delta));
        delta = {delta.x * inverse, delta.y * inverse, delta.z * inverse, delta.w * inverse};
        restore.slots[restore.size++] = {slot, base};
        std::memcpy(slot, &delta, sizeof(delta));
    }
    if (restore.size) {
        const auto now = GetTickCount64();
        uint64_t unset = 0;
        stats.first_write_tick.compare_exchange_strong(unset, now, std::memory_order_relaxed);
        // Several animation workers may finish writes in a different order.
        auto last = stats.last_write_tick.load(std::memory_order_relaxed);
        while (last < now && !stats.last_write_tick.compare_exchange_weak(last, now, std::memory_order_relaxed)) {}
        stats.writes.fetch_add(1, std::memory_order_relaxed);
    }
    original(mesh, asset, local, comp);
}

enum class HookState { waiting, ready, sig_unavailable, hook_unavailable };
inline Diagnostics diagnostics;
inline std::atomic<HookState> state{HookState::waiting};
inline std::atomic<DWORD> game_tid{0};

namespace pose = wuwa_live_pose;

} // namespace wuwa_live_native_bones

#include "WuWaLiveCrossBones.hpp"

namespace wuwa_live_native_bones {

struct Rig {
    uintptr_t mesh{},asset{};
    int count{},pelvis_parent{-1};
    std::array<int,pose::slots> index{};
    std::array<uint32_t,pose::max_bones/32> freeze_mask{};
    bool frozen(int i) const { return (freeze_mask[i/32] & (uint32_t{1}<<(i%32)))!=0; }
    void mark(int i) { freeze_mask[i/32]|=uint32_t{1}<<(i%32); }
    bool applies(uintptr_t m,uintptr_t a) const { return count>0 && m==mesh && a==asset; }
};
struct EditSnapshot { uint64_t session{}; pose::Edit edit{}; uint32_t reserved{}; };
struct PoseFrame {
    uint64_t session{};
    uint32_t visible{};
    float height{};
    std::array<pose::Transform,pose::joints> world{};
    std::array<pose::Q,pose::joints> frozen_basis{};
    pose::V3 sagittal_normal{};
    std::array<pose::V3,3> pelvis_axes{};
};
struct FallbackCamera { uint64_t session{},tick{}; pose::Camera view{}; uint32_t reserved{}; };
enum class Phase : uint64_t { off, requested, armed, captured };

class PoseSession {
    std::mutex commands_;
    std::atomic<uint64_t> ticket_{};
    std::atomic<uint64_t> requested_at_{};
    std::atomic<uintptr_t> rig_mesh_{},rig_asset_{};
    std::atomic_flag evaluating_{};
    static inline thread_local bool inside_pose_{};
    uint64_t base_session_{};
    pose::Edit accepted_edit_{};
    std::array<pose::Transform,pose::max_bones> base_;
    PoseFrame calibration_{};
    std::array<pose::V3,pose::fingers> finger_axes_{};
    std::array<float,pose::fingers> finger_bend_{};
    pose::V3 sagittal_world_{};

    static bool transform_valid(const pose::Transform& t) {
        const float n=pose::norm2(t.rotation);
        return n>0.9f && n<1.1f && pose::finite(t.position) && pose::finite(t.scale);
    }
    static bool component_world(const void* mesh,pose::Transform& value) noexcept {
        __try { std::memcpy(&value,static_cast<const std::byte*>(mesh)+0x1e0,sizeof(value)); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return transform_valid(value) && std::abs(value.scale.x)>1e-5f && std::abs(value.scale.y)>1e-5f
            && std::abs(value.scale.z)>1e-5f;
    }
    static float digit_angle(pose::Hand hand,size_t digit,size_t segment) {
        using H=pose::Hand;
        const bool extended=hand==H::open || (hand==H::point && digit==1) || (hand==H::victory && (digit==1 || digit==2));
        if (extended) return 0.f;
        if (!digit) return hand==H::relaxed ? 12.f : 24.f;
        if (hand==H::relaxed) return 12.f+3.f*static_cast<float>(digit+segment);
        constexpr float fist[]{58.f,82.f,59.f};
        return fist[segment];
    }
    void calibrate(const Rig& rig,const pose::Transform* comp,const pose::Transform& ctw) {
        calibration_={};
        const auto index=rig.index;
        const auto exists=[&](size_t j) { return index[j]>=0 && transform_valid(comp[index[j]]); };
        const auto point=[&](size_t j) { return comp[index[j]].position; };
        for (size_t j=0;j<pose::joints;++j) if (exists(j)) calibration_.frozen_basis[j]=pose::unit(comp[index[j]].rotation);
        const auto chain=[&](size_t first,size_t last) {
            float length=0;
            for (size_t j=first;j<=last;++j) if (index[j]>=0) length+=pose::length(base_[index[j]].position);
            return length;
        };
        calibration_.height=chain(1,5)+(std::max)(chain(14,16),chain(18,20));
        const auto right=pose::rotate(pose::inverse(pose::unit(ctw.rotation)),sagittal_world_);
        calibration_.sagittal_normal=pose::unit(right);
        finger_axes_={};
        finger_bend_={};
        for (size_t side=0;side<2;++side) {
            const size_t first=pose::joints+side*15,hand=side?13:9;
            if (!exists(hand)||!exists(first+3)||!exists(first+6)||!exists(first+12)) continue;
            const auto across=pose::unit(point(first+12)-point(first+3));
            const auto palm=pose::unit(point(first+6)-point(hand));
            const auto palmar=pose::unit(pose::cross(palm,across))*(side?1.f:-1.f);
            for (size_t digit=0;digit<5;++digit) {
                const size_t start=first+digit*3;
                if (!exists(start)||!exists(start+1)||!exists(start+2)) continue;
                const auto proximal=pose::unit(point(start+1)-point(start));
                const auto middle=pose::unit(point(start+2)-point(start+1));
                const auto hinge=pose::unit(pose::cross(proximal,palmar));
                const auto bend=[&](pose::V3 from,pose::V3 to) {
                    return std::atan2(pose::dot(hinge,pose::cross(from,to)),pose::dot(from,to))/pose::radians;
                };
                const float pre_bend[]{digit==0?0.f:bend(palm,proximal),bend(proximal,middle),0.f};
                for (size_t segment=0;segment<3;++segment) {
                    const auto slot=start+segment;
                    finger_axes_[slot-pose::joints]=pose::rotate(pose::inverse(pose::unit(comp[index[slot]].rotation)),hinge);
                    finger_bend_[slot-pose::joints]=pre_bend[segment];
                }
            }
        }
    }

public:
    Published<Rig> rig_publication;
    Published<EditSnapshot> edits;
    Published<PoseFrame> output;
    Published<FallbackCamera> camera;

    static Phase phase(uint64_t ticket) { return static_cast<Phase>(ticket&3); }
    static uint64_t id(uint64_t ticket) { return ticket>>2; }
    uint64_t ticket() const { return ticket_.load(); }
    bool running() const { return phase(ticket())!=Phase::off; }
    bool ready() const { return rig_mesh_.load()!=0; }
    void stop() {
        std::scoped_lock lock(commands_);
        ticket_.fetch_and(~uint64_t{3});
    }
    bool start() {
        std::scoped_lock lock(commands_);
        if (state.load()!=HookState::ready || !ready()) return false;
        if (running()) return true;
        const auto next=id(ticket())+1;
        requested_at_.store(GetTickCount64());
        edits.write({next,{}});
        ticket_.store((next<<2)|static_cast<uint64_t>(Phase::requested));
        return true;
    }
    void expire(uint64_t now) {
        auto current=ticket();
        const auto requested=requested_at_.load();
        if ((phase(current)==Phase::requested || phase(current)==Phase::armed) && now>=requested && now-requested>2000)
            ticket_.compare_exchange_strong(current,current&~uint64_t{3});
    }
    void set_rig(Rig value) {
        std::scoped_lock lock(commands_);
        ticket_.fetch_and(~uint64_t{3});
        rig_mesh_.store(0);
        rig_publication.write(value);
        rig_asset_.store(value.asset);
        if (value.count>0) rig_mesh_.store(value.mesh);
    }
    uint64_t managed_tick(int operation,pose::V3 right) {
        if (operation==2) return ticket();
        std::scoped_lock lock(commands_);
        auto current=ticket();
        if (!operation) { ticket_.fetch_and(~uint64_t{3}); return 0; }
        if (phase(current)==Phase::requested) {
            character_right.write({id(current),pose::unit(right),0});
            ticket_.compare_exchange_strong(current,(current&~uint64_t{3})|static_cast<uint64_t>(Phase::armed));
        }
        return ticket();
    }
    bool apply(uint64_t session,const pose::Edit& edit) {
        std::scoped_lock lock(commands_);
        const auto current=ticket();
        if (id(current)!=session || phase(current)!=Phase::captured) return false;
        edits.write({session,edit});
        return true;
    }
    uint64_t select_host(uintptr_t mesh,uintptr_t asset)const {
        if(!mesh||!asset||mesh!=rig_mesh_.load(std::memory_order_acquire)||asset!=rig_asset_.load(std::memory_order_acquire))return 0;
        const auto value=ticket();
        if(phase(value)==Phase::off)return 0;
        diagnostics.worker_tid.store(GetCurrentThreadId(),std::memory_order_relaxed);
        diagnostics.hits.fetch_add(1,std::memory_order_relaxed);
        return value;
    }
    // Hosted passes use an evaluation-private buffer. If the session is busy,
    // the caller still owns this pose and the host can pass through immediately.
    bool prepare_host(uint64_t current,const WuWaCameraBoneEvaluationV1& pass){
        if(phase(current)!=Phase::captured||evaluating_.test_and_set(std::memory_order_acquire))return false;
        struct Exit {std::atomic_flag& flag;~Exit(){flag.clear(std::memory_order_release);}} exit{evaluating_};
        Rig target;
        if(ticket()!=current||!rig_publication.read(target)||!target.applies(pass.mesh,pass.asset)||
           static_cast<uint32_t>(target.count)!=pass.bone_count||base_session_!=id(current)||!pass.local_copy)return false;
        EditSnapshot edit;
        if(edits.read(edit)&&edit.session==id(current))accepted_edit_=edit.edit;
        auto* local=static_cast<pose::Transform*>(pass.local_copy);
        for(int i=0;i<target.count;++i)if(target.frozen(i))local[i]=base_[i];
        edit_locals(target,local);
        return ticket()==current;
    }
    void finish_host(uint64_t current,const WuWaCameraBoneEvaluationV1& pass){
        if(phase(current)<Phase::armed||evaluating_.test_and_set(std::memory_order_acquire))return;
        struct Exit {std::atomic_flag& flag;~Exit(){flag.clear(std::memory_order_release);}} exit{evaluating_};
        Rig target;
        if(ticket()!=current||!rig_publication.read(target)||!target.applies(pass.mesh,pass.asset)||
           static_cast<uint32_t>(target.count)!=pass.bone_count||!pass.visual_component)return;
        diagnostics.local_num.store(target.count,std::memory_order_relaxed);
        pose::Transform ctw;
        if(!component_world(reinterpret_cast<const void*>(pass.mesh),ctw))return;
        const auto* result=static_cast<const pose::Transform*>(pass.visual_component);
        const auto session=id(current);
        if(phase(current)==Phase::armed){
            const auto* local=static_cast<const pose::Transform*>(pass.stock_local);
            for(int i=0;i<target.count;++i)if(target.frozen(i))base_[i]=local[i];
            capture_pose(target,result,ctw,current);
        }else if(base_session_==session&&pass.local_copy){
            publish_frame(target,result,ctw,session);
            const auto now=GetTickCount64();
            uint64_t unset=0;
            diagnostics.first_write_tick.compare_exchange_strong(unset,now,std::memory_order_relaxed);
            diagnostics.last_write_tick.store(now,std::memory_order_relaxed);
            diagnostics.writes.fetch_add(1,std::memory_order_relaxed);
        }
    }
    void evaluate(Diagnostics& stats,Fill original,void* mesh,void* asset,void* local,void* comp,uintptr_t caller) {
        const auto call=[&] { original(mesh,asset,local,comp); };
        const auto* array=static_cast<const LocalArray*>(local);
        if (!array||!array->data||array->num<=0||array->num>pose::max_bones||array->max<array->num) { call(); return; }
        const auto current=ticket();
        const auto mesh_id=reinterpret_cast<uintptr_t>(mesh),asset_id=reinterpret_cast<uintptr_t>(asset);
        const bool match=mesh_id&&asset_id&&mesh_id==rig_mesh_.load(std::memory_order_relaxed)
            && asset_id==rig_asset_.load(std::memory_order_relaxed);
        const bool active=match && phase(current)>=Phase::armed && !inside_pose_;
        // Readers also enter the existing per-buffer gate during cancellation and mesh transitions.
        LocalEvaluation evaluation(array->data,active);
        if (match) {
            stats.hits.fetch_add(1,std::memory_order_relaxed);
            stats.local_num.store(array->num,std::memory_order_relaxed);
            stats.caller_rva.store(caller,std::memory_order_relaxed);
            stats.worker_tid.store(GetCurrentThreadId(),std::memory_order_relaxed);
        }
        if (!active||!evaluation.may_write()) { call(); return; }
        Rig target;
        if (!rig_publication.read(target)||!target.applies(mesh_id,asset_id)||target.count!=array->num) { call(); return; }
        while (evaluating_.test_and_set(std::memory_order_acquire)) {
            if (id(ticket())!=id(current)||phase(ticket())==Phase::off) { call(); return; }
            if (!SwitchToThread()) YieldProcessor();
        }
        struct Release {
            std::atomic_flag& flag;
            ~Release() { inside_pose_=false; flag.clear(std::memory_order_release); }
        } release{evaluating_};
        inside_pose_=true;
        const auto latest=ticket();
        if (id(latest)!=id(current)||phase(latest)<Phase::armed) { call(); return; }
        const auto session=id(current);
        auto* local_data=static_cast<pose::Transform*>(array->data);
        const auto* component=static_cast<const LocalArray*>(comp);
        pose::Transform ctw;
        if (!component_world(mesh,ctw)) {
            auto expected=latest;
            ticket_.compare_exchange_strong(expected,latest&~uint64_t{3});
            call(); return;
        }
        if (phase(latest)==Phase::armed) {
            for (int i=0;i<array->num;++i) if (target.frozen(i)) std::memcpy(&base_[i],&local_data[i],sizeof(base_[i]));
            call();
            if (!component||!component->data||component->num<target.count||component->max<component->num) return;
            // Reuse the unedited component result to resolve both limb bases and finger hinges.
            const auto* result=static_cast<const pose::Transform*>(component->data);
            capture_pose(target,result,ctw,latest);
            return;
        }
        EditSnapshot edit;
        if (base_session_!=session || ticket()!=latest) { call(); return; }
        if (edits.read(edit)&&edit.session==session) accepted_edit_=edit.edit;
        apply_frozen(target,local_data,component,ctw,latest,original,mesh,asset,local,comp);
        const auto now=GetTickCount64();
        uint64_t unset=0;
        stats.first_write_tick.compare_exchange_strong(unset,now,std::memory_order_relaxed);
        stats.last_write_tick.store(now,std::memory_order_relaxed);
        stats.writes.fetch_add(1,std::memory_order_relaxed);
    }
    struct RightSnapshot { uint64_t session; pose::V3 right; uint32_t reserved; };
    Published<RightSnapshot> character_right;

private:
    void capture_pose(const Rig& target,const pose::Transform* result,const pose::Transform& ctw,uint64_t current){
        if(!transform_valid(result[target.index[0]])||!transform_valid(result[target.index[5]]))return;
        const auto session=id(current);
        RightSnapshot right;
        sagittal_world_=character_right.read(right)&&right.session==session?right.right:pose::V3{};
        calibrate(target,result,ctw);
        if(!(calibration_.height>1.f)||!std::isfinite(calibration_.height))return;
        base_session_=session;
        accepted_edit_={};
        publish_frame(target,result,ctw,session);
        ticket_.compare_exchange_strong(current,(session<<2)|static_cast<uint64_t>(Phase::captured));
    }
    void edit_locals(const Rig& target,pose::Transform* local){
        for(size_t j=0;j<target.index.size();++j){
            if(target.index[j]<0)continue;
            auto& bone=local[target.index[j]];
            pose::Q delta;
            if(j<pose::joints)delta=accepted_edit_.rotation[j];
            else{
                const size_t digit=j-pose::joints;
                const auto hand=accepted_edit_.hands[digit/15];
                if(hand==pose::Hand::base||pose::length(finger_axes_[digit])<0.5f)continue;
                delta=pose::axis_angle(finger_axes_[digit],digit_angle(hand,(digit%15)/3,digit%3)-finger_bend_[digit]);
            }
            if(pose::rotated(delta))bone.rotation=pose::unit(bone.rotation*delta);
        }
        auto& pelvis=local[target.index[0]];
        if(pose::dot(accepted_edit_.pelvis,accepted_edit_.pelvis)>0)
            pelvis.position=pelvis.position+accepted_edit_.pelvis*calibration_.height;
    }
    // Reserve the stack backup only for an active, validated pose evaluation.
    __declspec(noinline) void apply_frozen(const Rig& target,pose::Transform* local_data,const LocalArray* component,
        const pose::Transform& ctw,uint64_t latest,Fill original,void* mesh,void* asset,void* local,void* comp) {
        {
            struct Restore {
                const Rig& rig;
                pose::Transform* local;
                std::array<std::byte,pose::max_bones*sizeof(pose::Transform)> backup;
                Restore(const Rig& value,pose::Transform* data):rig(value),local(data) {}
                std::byte* at(int i) { return backup.data()+static_cast<size_t>(i)*sizeof(pose::Transform); }
                ~Restore() { for (int i=0;i<rig.count;++i) if (rig.frozen(i)) std::memcpy(&local[i],at(i),sizeof(local[i])); }
            } restore{target,local_data};
            for (int i=0;i<target.count;++i) if (target.frozen(i)) {
                std::memcpy(restore.at(i),&local_data[i],sizeof(base_[i]));
                std::memcpy(&local_data[i],&base_[i],sizeof(base_[i]));
            }
            edit_locals(target,local_data);
            original(mesh,asset,local,comp);
            if (ticket()==latest && component && component->data && component->num>=target.count && component->max>=component->num)
                publish_frame(target,static_cast<const pose::Transform*>(component->data),ctw,id(latest));
        }
    }
    void publish_frame(const Rig& rig,const pose::Transform* result,const pose::Transform& ctw,uint64_t session) {
        auto frame=calibration_;
        frame.session=session;
        const auto world_rotation=pose::unit(ctw.rotation);
        for (size_t j=0;j<pose::joints;++j) {
            const auto i=rig.index[j];
            if (i<0||!transform_valid(result[i])) continue;
            auto bone=result[i];
            bone.position=ctw.position+pose::rotate(world_rotation,pose::product(ctw.scale,bone.position));
            bone.rotation=pose::unit(world_rotation*bone.rotation);
            bone.scale=pose::product(ctw.scale,bone.scale);
            frame.world[j]=bone;
            if (transform_valid(bone)) frame.visible|=uint32_t{1}<<j;
        }
        const auto parent=rig.pelvis_parent;
        if (parent>=0 && !transform_valid(result[parent])) { output.write({}); return; }
        for (size_t i=0;i<3;++i) {
            const auto component_axis=parent<0?pose::axes[i]:pose::rotate(pose::unit(result[parent].rotation),
                pose::product(result[parent].scale,pose::axes[i]));
            frame.pelvis_axes[i]=pose::rotate(world_rotation,pose::product(ctw.scale,component_axis));
        }
        output.write(frame);
    }
};

inline PoseSession studio;
inline constexpr WuWaCameraBoneConsumerV1 host_consumer{
    sizeof(WuWaCameraBoneConsumerV1),WUWACAMERA_BONE_ABI_VERSION,nullptr,
    +[](void*)->int{return studio.ready()?1:0;},
    +[](void*,uintptr_t mesh,uintptr_t asset)->uint64_t{return studio.select_host(mesh,asset);},
    +[](void*,uint64_t ticket,const WuWaCameraBoneEvaluationV1* pass)->int{
        return studio.prepare_host(ticket,*pass)?1:0;
    },
    +[](void*,uint64_t ticket,const WuWaCameraBoneEvaluationV1* pass){
        studio.finish_host(ticket,*pass);
    }
};

// Applied to the final local pose, including a pose supplied by CrossSession.
// Never write back into the animation graph's input buffer.
#include "WuWaLiveHandhold.hpp"
#include "WuWaLiveEmbrace.hpp"
#include "WuWaLiveCarry.hpp"
#include "WuWaLiveChoreography.hpp"
#include "WuWaLiveClothAudit.inl"
#include "Native35.inl"
struct DuoPose {
    static constexpr int max_cast=wuwa_live_dance::max_cast;
    native35::Route nativeRoute[max_cast];
    ClothAudit cloth[max_cast];
    wuwa_live_dance::LiveFabric danceFabric[max_cast];
    struct ActorEdit {
        int session{},revision{};
        pose::BoneOffsets angles{};
        bool preview{};
    };
    struct MirrorSlot {
        std::atomic<uintptr_t> mesh{};
        std::atomic<bool> active{};
        Published<CrossRig> rig;
    };
    Published<CrossRigs> rigs;
    std::atomic<uintptr_t> player{},partner{};
    std::array<std::atomic<uintptr_t>,max_cast> castMesh{};
    std::array<Published<CrossRig>,max_cast> castRig{};
    // Opt-in, single-writer per slot. No UI locks, allocations or GPU work here.
    struct StagePose {
        uint64_t generation{},sample{};
        int count{};
        bool mirrored{};
        native35::Route::Mode route{};
        const void* editPtr{};
        wuwa_live_preview::Skeleton local{};
    };
    std::atomic<bool> observingStage{};
    std::array<Published<StagePose>,max_cast> stagePoses;
    std::array<std::atomic_flag,max_cast> stageWriting{};
    uint64_t stageSerial{};
    struct CastWorlds {
        uint64_t sample{};
        float time{};
        uint64_t generation{};
        std::array<handhold::World,max_cast> world{};
    };
    Published<CastWorlds> ensembleWorlds;
    std::array<Published<handhold::World>,max_cast> stagedWorld;
    std::atomic<uint64_t> controls{};
    Published<choreography::Frame> hands;
    struct Eye {
        uint64_t generation{},tick{};
        float pose[5]{};
        pose::V3 head{},neck{},skull{};
    };
    Published<Eye> eyes[max_cast];
    struct LiveBody {
        uint64_t generation{},tick{};
        pose::V3 pelvis{},chest{},head{},leftHand{},rightHand{};
        float feetZ{};
        pose::V3 stageFront{},stageRight{},liveFront{};
    };
    Published<LiveBody> liveBodies[max_cast];
    static LiveBody live_body_pose(const CrossRig& rig,const pose::Transform* data,
                                   const choreography::Frame& frame,int side,uint64_t now){
        using namespace pose;
        CrossGripPose cs;
        grip_component_pose(rig,data,cs);
        if(rig.upper_neck>=0)
            cs[7]=grip_compose(grip_compose(cs[6],data[rig.upper_neck]),data[rig.index[7]]);
        const auto& w=frame.world[side];
        const auto toWorld=[&](const V3& p){
            const V3 r=rotate(w.rotation,product(w.scale,p));
            return V3{float(w.x)+r.x,float(w.y)+r.y,float(w.z)+r.z};
        };
        const V3 rightLocal=handhold::lateral(rig);
        const V3 frontLocal=pose::cross(rightLocal,axes[2]);
        const Q headTurn=unit(cs[7].rotation*inverse(rig.reference[7].rotation));
        const V3 headFwd=rotate(headTurn,frontLocal);
        const V3 headUp=rotate(headTurn,axes[2]);
        const float size=std::clamp(handhold::arm(rig,1)/55.f,.8f,1.2f);
        const V3 eyeLocal=cs[7].position+(headFwd*6.1f+headUp*4.2f)*size;

        const V3 pelvisW=toWorld(cs[2].position);
        const V3 chestW=toWorld(cs[5].position);
        const V3 headW=toWorld(eyeLocal);
        const V3 lHandW=toWorld(cs[11].position);
        const V3 rHandW=toWorld(cs[15].position);
        const V3 lFootW=toWorld(cs[18].position);
        const V3 rFootW=toWorld(cs[22].position);
        const float feetZ=(std::min)(lFootW.z,rFootW.z)-8.f;

        V3 stFront=rotate(w.rotation,frontLocal);stFront.z=0.f;
        stFront=length(stFront)>1e-4f?unit(stFront):V3{1.f,0.f,0.f};
        V3 stRight=rotate(w.rotation,rightLocal);stRight.z=0.f;
        stRight=length(stRight)>1e-4f?unit(stRight):V3{-stFront.y,stFront.x,0.f};

        const Q chestTurn=unit(cs[5].rotation*inverse(rig.reference[5].rotation));
        V3 liveFwd=rotate(w.rotation*chestTurn,frontLocal);liveFwd.z=0.f;
        liveFwd=length(liveFwd)>1e-4f?unit(liveFwd):stFront;

        return {frame.generation,now,pelvisW,chestW,headW,lHandW,rHandW,feetZ,stFront,stRight,liveFwd};
    }
    struct CameraFace {
        uint64_t generation{},tick{};
        float time{};
        pose::V3 center{};
    };
    Published<CameraFace> faces[2];
    static CameraFace cameraFace(const CrossRig& rig,const pose::Transform* local,
                                 const choreography::Frame& frame,int side){
        using namespace pose;
        Transform head=local[rig.index[0]];
        for(int i=1;i<=7;++i){
            if(i==7&&rig.upper_neck>=0)head=grip_compose(head,local[rig.upper_neck]);
            head=grip_compose(head,local[rig.index[i]]);
        }
        const auto& w=frame.world[side];
        const auto& origin=frame.world[0];
        const V3 shift{float(w.x-origin.x),float(w.y-origin.y),float(w.z-origin.z)};
        const auto eye=head.position+rotate(head.rotation,product(head.scale,V3{6.1f,0.f,3.9f}));
        return {frame.generation,frame.tick,frame.time,shift+rotate(w.rotation,product(w.scale,eye))};
    }
    Published<choreography::Landmarks> attention[2];
    int gaze(int side) const {
        choreography::Landmarks sample;
        choreography::Frame current;
        if((side!=0&&side!=1)||!(controls.load()&holding)||!hands.read(current)||
            !attention[side].read(sample)||sample.generation!=current.generation||
            GetTickCount64()-sample.tick>150)return 0;
        return sample.gaze;
    }
    std::atomic<int> castSlots[max_cast]{-1,-1,-1,-1,-1,-1};
    static Eye eye_pose(const CrossRig& rig,const pose::Transform* data,const choreography::Frame& frame,int side,pose::Q glance={}){
        using namespace pose;
        CrossGripPose cs;
        grip_component_pose(rig,data,cs);
        if(rig.upper_neck>=0)
            cs[7]=grip_compose(grip_compose(cs[6],data[rig.upper_neck]),data[rig.index[7]]);
        const auto& w=frame.world[side];
        const Q turn=unit(cs[7].rotation*inverse(rig.reference[7].rotation));
        const V3 forward=rotate(turn,pose::cross(handhold::lateral(rig),axes[2]));
        // Keep the camera at the solved eye but only follow part of a social glance.
        auto view=turn*inverse(glance)*slerp(Q{},glance,.44f);
        if(frame.kind==wuwa_live_duo::Shake||frame.kind==wuwa_live_duo::Talk)
            view=slerp(view,Q{},.49f*frame.weight);
        const V3 gaze=unit(rotate(w.rotation*view,pose::cross(handhold::lateral(rig),axes[2])));
        const float size=std::clamp(handhold::arm(rig,1)/55.f,.8f,1.2f);
        const bool close=frame.kind==wuwa_live_duo::Hug||frame.kind==wuwa_live_duo::BackHug||
            frame.kind==wuwa_live_duo::Piggyback||frame.kind==wuwa_live_duo::Bridal;
        const float inset=close?2.1f*handhold::ease(frame.time,.55f,1.88f)*choreography::release_weight(frame):0.f;
        const V3 eye=cs[7].position+(forward*(6.5f-inset)+rotate(turn,axes[2])*5.f)*size;
        const V3 offset=rotate(w.rotation,product(w.scale,eye));
        const auto landmark=[&](int i){
            const auto v=rotate(w.rotation,product(w.scale,cs[i].position));
            return V3{float(w.x+v.x),float(w.y+v.y),float(w.z+v.z)};
        };
        return {frame.generation,frame.tick,{float(w.x+offset.x),float(w.y+offset.y),float(w.z+offset.z),
            std::atan2(gaze.z,std::hypot(gaze.x,gaze.y))/radians,std::atan2(gaze.y,gaze.x)/radians},landmark(7),landmark(6),
            landmark(7)+rotate(w.rotation,product(w.scale,rotate(turn,axes[2])*(6.f*size)))};
    }
    WuWaLivePoseDeadline deadlines[max_cast]{};
    int recovering{};
    std::atomic<uint64_t> seen[max_cast]{},failed{};
    // Slots 0-2 reflect companions. Slots 3-8 apply only the independent actor's own edits.
    static constexpr int first_actor=3;
    std::array<MirrorSlot,first_actor+max_cast> mirrors{};
    struct EditSlot {
        std::mutex fabricMutex;
        pose::FabricMotion motion{};
        wuwa_live_sdf::ClothState sdfMotion{};
        uint64_t sdfTick{};
        Published<ActorEdit> draft;
        std::atomic<int> bound{},applied{};
    };
    std::array<EditSlot,max_cast> edits{};
    void submit_actor(int index,int session,int revision,const pose::BoneOffsets& angles,bool preview=false){
        if(index<0||index>=max_cast)return;
        auto& edit=edits[index];
        if(edit.bound.load()!=session)clear_mirror(index+first_actor);
        edit.draft.write({session,revision,angles,preview});
    }
    void publish_cast_world(int index,const handhold::World& w){
        if(index>=0&&index<max_cast)stagedWorld[index].write(w);
    }
    bool bind_cast(int index,const CrossRig& target){
        if(index<2||index>=max_cast||!cross_rig_valid(target))return false;
        castMesh[index].store(0);
        seen[index].store(0);
        castRig[index].write(target);
        castMesh[index].store(target.mesh);
        return true;
    }
    uint64_t generation{};
    static constexpr uint64_t holding=1ull<<49;
    int contact(const handhold::World& a,const handhold::World& b,float t,float release,int kind,
                const pose::Transform* donor=nullptr){
        CrossRigs pair;
        if(!rigs.read(pair)||!player.load())return -1;
        if(kind==wuwa_live_duo::Duet){
            auto& dance=wuwa_live_dance::player;
            auto ens=dance.ensemble.load();
            if(!ens||ens->count<1||ens->count>max_cast)return -1;
            const auto& m0=ens->members[0];
            if(!m0.clip||!m0.clip->parts[m0.clipSide].matches(pair.source))return -1;
            if(ens->count>=2){
                const auto& m1=ens->members[1];
                if(!partner.load()||!m1.clip||!m1.clip->parts[m1.clipSide].matches(pair.target))return -1;
            }else if(pair.target.mesh!=0)return -1;
            for(int p=2;p<ens->count;++p){
                const auto& mp=ens->members[p];
                CrossRig cr{};
                if(!mp.clip||!castMesh[p].load()||!castRig[p].read(cr)||!mp.clip->parts[mp.clipSide].matches(cr))return -1;
            }
            if(t<0){
                dance.previous=0;dance.generation=pair.generation;
                for(auto& d:deadlines)d={};
                recovering=0;
                return 1;
            }
            if(dance.generation!=pair.generation||failed.load()==pair.generation)return -3;
            const auto now=GetTickCount64();
            // Publish a zero-time pose for all ensemble actors before audio and camera start.
            bool missingSeen=false;
            for(int i=0;i<ens->count;++i)if(!seen[i].load()){missingSeen=true;break;}
            const auto previousTick=dance.tick.load();
            const bool waiting=!previousTick&&missingSeen;
            if(waiting)dance.previous=t;
            else if(!dance.advance(t,ens->duration,now))return 2;
            choreography::Frame frame{};
            frame.generation=pair.generation;frame.tick=now;frame.time=dance.time.load();
            frame.kind=kind;frame.world[0]=a;frame.world[1]=b;
            CastWorlds cw{};
            cw.generation=pair.generation;
            cw.sample=frame.stageSample=++stageSerial;
            cw.time=frame.time;
            cw.world[0]=a;cw.world[1]=b;
            for(int p=2;p<ens->count;++p){
                handhold::World wp{};
                if(!stagedWorld[p].read(wp))wp=a;
                cw.world[p]=wp;
            }
            ensembleWorlds.write(cw);
            hands.write(frame);
            const uint64_t grace=observingStage.load(std::memory_order_relaxed)?1200ULL:300ULL;
            for(int i=0;i<ens->count;++i){
                const auto stamp=seen[i].load();
                if(!deadlines[i].accepts(stamp,previousTick,now,grace))return t>0?(-4-i):0;
                if(deadlines[i].recoveryStart)recovering|=1<<i;
                else recovering&=~(1<<i);
            }
            return 1;
        }
        if(!partner.load())return -1;
        if(t<0){
            const auto side=kind>=wuwa_live_duo::Piggyback?choreography::spacing(pair,a,b,kind):
                kind==2?carry::spacing(pair,a,b):kind==1?embrace::spacing(pair,a,b):handhold::spacing(pair,a,b);
            if(!(side>0&&side<=500))return -1;
            return int(side*100+.5f);
        }
        const auto now=GetTickCount64();
        if(failed.load()==pair.generation)return -3;
        choreography::Frame frame{};
        frame.generation=pair.generation;frame.tick=now;frame.time=t;frame.release=release;
        frame.kind=kind;frame.world[0]=a;frame.world[1]=b;
        const bool ready=kind>=wuwa_live_duo::Piggyback?choreography::plan(pair,a,b,frame):
            kind==2?carry::plan(pair,a,b,frame,donor):kind==1?embrace::plan(pair,a,b,frame):handhold::plan(pair,a,b,frame);
        if(!ready)return -2;
        hands.write(frame);
        for(int i=0;i<2;++i){
            const auto stamp=seen[i].load();
            if(!stamp||now>stamp+300)return t>0?(-4-i):0;
        }
        return 1;
    }
    void clear(){
        controls.store(0);player.store(0);partner.store(0);
        for(auto& m:castMesh)m.store(0);
        for(auto& s:seen)s.store(0);
        for(auto& slot:castSlots)slot.store(-1);
    }
    bool bind_mirror(int slot,const CrossRig& target){
        if(slot<0||slot>=int(mirrors.size())||!cross_rig_valid(target))return false;
        auto& ms=mirrors[slot];
        if(slot>=first_actor){
            auto& edit=edits[slot-first_actor];
            ActorEdit frame;
            if(!edit.draft.read(frame)||!frame.session)return false;
            edit.bound.store(frame.session);
        }
        ms.active.store(false);
        ms.mesh.store(0);
        ms.rig.write(target);
        ms.mesh.store(target.mesh);
        ms.active.store(true);
        return true;
    }
    void clear_mirror(int slot){
        if(slot<0||slot>=int(mirrors.size()))return;
        mirrors[slot].active.store(false);
        mirrors[slot].mesh.store(0);
        if(slot>=first_actor){
            edits[slot-first_actor].bound.store(0);
            edits[slot-first_actor].applied.store(0);
        }
    }
    void clear_mirrors(){
        for(int i=0;i<int(mirrors.size());++i)clear_mirror(i);
    }
    bool bind_solo(const CrossRig& a){
        clear();
        if(!cross_rig_valid(a))return false;
        seen[0].store(0);
        rigs.write({++generation,a,{},0,0});
        player.store(a.mesh);
        return true;
    }
    bool bind(const CrossRig& a,const CrossRig& b,float crown,float thighRadius){
        clear();
        if(!cross_rig_valid(a)||!cross_rig_valid(b)||a.mesh==b.mesh)return false;
        seen[0].store(0);seen[1].store(0);
        rigs.write({++generation,a,b,crown,thighRadius});player.store(a.mesh);partner.store(b.mesh);return true;
    }
    bool relevant(void* m) const {
        const auto ptr=reinterpret_cast<uintptr_t>(m);
        if(controls.load()){
            if(player.load()==ptr||partner.load()==ptr)return true;
            for(int p=2;p<max_cast;++p)if(castMesh[p].load()==ptr)return true;
        }
        for(const auto& ms:mirrors)if(ms.active.load()&&ms.mesh.load()==ptr)return true;
        return false;
    }
    static bool adjust(const CrossRig& r,pose::Transform* data,bool reflect,float yaw,float pitch){
        using namespace pose;
        auto right=r.reference[20].position-r.reference[16].position;
        right.z=0;right=unit(right);
        if(length(right)<.9f)return false;
        std::array<Q,cross_bones> before{},after{};
        const size_t count=reflect?cross_bones:7;
        auto parent=[&](size_t i,const auto& chain){
            Q q=i?chain[r.parent[i]]:Q{};
            if(i==7&&r.upper_neck>=0)q=unit(q*data[r.upper_neck].rotation);
            return q;
        };
        if(reflect&&r.upper_neck>=0&&!cross_rotation_valid(data[r.upper_neck].rotation))return false;
        for(size_t i=0;i<count;++i){
            const auto q=data[r.index[i]].rotation;
            if(!cross_rotation_valid(q))return false;
            before[i]=unit(parent(i,before)*q);
        }
        const Q turn=axis_angle(axes[2],yaw)*axis_angle(right,-pitch);
        for(size_t i=0;i<count;++i){
            Q goal=before[i];
            if(reflect){
                size_t other=i;
                if(i>=cross_first_finger)other=i<cross_first_finger+15?i+15:i-15;
                else if(i>=2&&pairs[i-2]>=0)other=2+pairs[i-2];
                const Q delta=unit(inverse(r.reference[other].rotation)*before[other]);
                goal=unit(r.reference[i].rotation*mirror(delta,r.reference[other].rotation,r.reference[i].rotation,right));
            }
            if(i==6||i==7)goal=unit(turn*goal);
            after[i]=goal;
            if(reflect||i==6)data[r.index[i]].rotation=unit(inverse(parent(i,after))*goal);
        }
        if(reflect){
            auto& pelvis=data[r.index[2]].position;
            const auto localRight=rotate(inverse(after[1]),right);
            const auto rest=rotate(inverse(r.reference[1].rotation),r.reference[2].position-r.reference[1].position);
            pelvis=pelvis-localRight*(2*dot(pelvis-rest,localRight));
        }
        return true;
    }
    static bool mirror_dance(const CrossRig& r,const wuwa_live_dance::Clip& clip,
                             const choreography::Frame& frame,int side,pose::Transform* output,bool ownStage){
        using namespace pose;
        auto right=r.reference[20].position-r.reference[16].position;
        right.z=0;right=unit(right);
        if(length(right)<.9f)return false;
        const auto& p=clip.parts[side];
        const auto& w=frame.world[side];
        const auto& origin=ownStage?w:frame.world[0];
        const Q stage=origin.rotation*(ownStage?p.basis:clip.parts[0].basis);
        const Q relative=ownStage?Q{}:unit(inverse(w.rotation)*stage*inverse(p.basis));
        const V3 shift=ownStage?V3{}:V3{float(origin.x-w.x),float(origin.y-w.y),float(origin.z-w.z)};
        const V3 anchor=rotate(inverse(w.rotation),shift+V3{0,0,clip.height(side)})+rotate(relative,p.bind[0]);
        const V3 plane=rotate(relative,right);
        auto& root=output[r.index[0]];
        const V3 disp=root.position-anchor;
        root.position=anchor+(disp-plane*(2.f*dot(disp,plane)));
        if(!ownStage)root.rotation=unit(inverse(relative)*root.rotation);
        if(!adjust(r,output,true,0.f,0.f))return false;
        if(!ownStage)root.rotation=unit(relative*root.rotation);
        return true;
    }
    static void fabric(const CrossRig& mr,pose::Transform* data,int count,EditSlot& edit,const ActorEdit& frame,float gain=1.f){
        if(!frame.angles.fabric)return;
        const int model=frame.angles.model;
        if(model<0||model>=int(std::size(pose::detail_rigs)))return;
        const auto& rig=pose::detail_rigs[model];
        if(count!=rig.count||!std::equal(rig.mapped.begin(),rig.mapped.end(),mr.index.begin()+cross_pelvis))return;
        const uint64_t now_ms=static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        std::unique_lock lock(edit.fabricMutex,std::try_to_lock);
        if(wuwa_live_sdf::supported(model)&&count<=512){
            static thread_local pose::Transform world[512];
            wuwa_live_dance::LiveFabric::component(data,world,model,count);
            const auto* parents=pose::fabric_parents+pose::fabric_starts[model];
            wuwa_live_sdf::ClothState temp_state;
            auto& st=lock.owns_lock()?edit.sdfMotion:temp_state;
            const bool reset=!lock.owns_lock()||st.session!=uint64_t(frame.session)||st.model!=model||
                now_ms<edit.sdfTick||now_ms-edit.sdfTick>=250;
            const uint64_t delta_ms=reset?0:(now_ms-edit.sdfTick);
            const float elapsed=(reset||delta_ms<8)?0.f:delta_ms*.001f;
            wuwa_live_sdf::Config cfg{};
            cfg.blend_weight=std::clamp(gain,0.f,1.f);
            cfg.reset=reset;
            cfg.sway_gain=0.95f;
            wuwa_live_sdf::solve(data,world,model,count,parents,rig.mapped[0],rig.mapped[5],st,elapsed,cfg);
            if(lock.owns_lock()){
                st.session=uint64_t(frame.session);
                // Only advance sdfTick when resetting or >= 8ms accumulated so 1ms callbacks never divide by 0/1ms!
                if(reset||delta_ms>=8)edit.sdfTick=now_ms;
            }
            return;
        }
        if(pose::fabric_supported(model)){
            pose::simulate_fabric(data,model,
                lock.owns_lock()?&edit.motion:nullptr,frame.session,now_ms,gain);
        }
    }
    __declspec(noinline) bool apply(Fill original,void* mesh,void* asset,void* local,void* comp){
        const auto flags=controls.load();
        const bool contactActive=(flags&holding)!=0;
        const auto* a=static_cast<const LocalArray*>(local);
        static thread_local std::array<pose::Transform,pose::max_bones> copy;
        const auto ptr=reinterpret_cast<uintptr_t>(mesh);
        auto is_active_cast=[&](uintptr_t p)noexcept{
            if(player.load()==p||partner.load()==p)return true;
            for(int i=2;i<max_cast;++i)if(castMesh[i].load()==p)return true;
            return false;
        };
        if(!contactActive||!is_active_cast(ptr)){
            for(int slot=0;slot<int(mirrors.size());++slot){
                auto& ms=mirrors[slot];
                if(!ms.active.load()||ms.mesh.load()!=ptr)continue;
                CrossRig mr;
                if(!ms.rig.read(mr)||!mr.matches(mesh,asset))continue;
                if(!a||!a->data||a->num>mr.count||a->max<a->num||
                   a->num<=*std::max_element(mr.index.begin(),mr.index.end())||mr.upper_neck>=a->num)return false;
                std::memcpy(copy.data(),a->data,sizeof(pose::Transform)*a->num);
                ActorEdit frame;
                int preview_serial=0;
                if(slot<first_actor){
                    if(!adjust(mr,copy.data(),true,0,0))return false;
                }else{
                    auto& edit=edits[slot-first_actor];
                    if(!edit.draft.read(frame)||!frame.session||frame.session!=edit.bound.load())return false;
                    if(frame.preview){
                        wuwa_live_preview::Edit live;
                        if(wuwa_live_preview::latest.read(live) && live.slot==slot-first_actor &&
                           live.session==frame.session && live.revision==frame.revision){
                            const int model=frame.angles.model;
                            frame.angles=live.angles;
                            if(model>=0)frame.angles.model=model;
                            preview_serial=live.serial;
                        }
                        auto& view=wuwa_live_preview::snapshot;
                        std::unique_lock lock(view.mutex,std::try_to_lock);
                        if(lock && view.slot==slot-first_actor && view.session==frame.session && frame.revision>=view.revision){
                            const bool first=view.count==0;
                            if(mr.count<=int(view.local.size()) && a->num==mr.count){
                                std::copy_n(mr.index.begin()+cross_pelvis,view.mapped.size(),view.mapped.begin());
                                std::copy_n(copy.begin(),mr.count,view.local.begin());
                                view.count=mr.count;
                            }else view.count=-1;
                            if(first)wuwa_live_preview::first_frame.store(true);
                        }
                    }
                    if(pose::adjusted(frame.angles.pelvis)){
                        auto& hips=copy[mr.index[cross_pelvis]];
                        hips.position=hips.position+frame.angles.pelvis;
                    }
                    if(frame.angles.used||frame.angles.skirt.x>0||frame.angles.skirt.y>0){
                        if(frame.angles.model<0||frame.angles.model>=int(std::size(pose::detail_rigs)))return false;
                        const auto& rig=pose::detail_rigs[frame.angles.model];
                        if(a->num!=rig.count||!std::equal(rig.mapped.begin(),rig.mapped.end(),mr.index.begin()+cross_pelvis))return false;
                        pose::apply_skirt(copy.data(),frame.angles);
                        for(int i=0;i<frame.angles.used;++i){
                            const auto& change=frame.angles.changes[i];
                            auto& bone=copy[change.index];
                            if(!cross_transform_valid(bone))return false;
                            bone.rotation=pose::unit(bone.rotation*pose::euler(change.rotation));
                            bone.position=bone.position+change.shift;
                        }
                    }
                    for(size_t j=0;j<frame.angles.size();++j){
                        const auto delta=frame.angles[j];
                        if(!pose::adjusted(delta))continue;
                        auto& rotation=copy[mr.index[cross_pelvis+j]].rotation;
                        if(!cross_rotation_valid(rotation))return false;
                        rotation=pose::unit(rotation*pose::euler(delta));
                    }
                    fabric(mr,copy.data(),a->num,edit,frame);
                }
                LocalArray work{copy.data(),a->num,a->num};
                original(mesh,asset,&work,comp);
                if(preview_serial)wuwa_live_preview::applied.store(preview_serial);
                if(slot>=first_actor)edits[slot-first_actor].applied.store(frame.revision);
                return true;
            }
        }
        CrossRigs pair;
        if(!flags||!rigs.read(pair))return false;
        int castIdx=-1;
        CrossRig extraRig{};
        if(pair.source.matches(mesh,asset))castIdx=0;
        else if(pair.target.matches(mesh,asset))castIdx=1;
        else if(contactActive){
            for(int p=2;p<max_cast;++p){
                if(castMesh[p].load()==ptr&&castRig[p].read(extraRig)&&extraRig.matches(mesh,asset)){
                    castIdx=p;break;
                }
            }
        }
        if(castIdx<0)return false;
        const bool guest=castIdx==1;
        const auto& r=(castIdx==0)?pair.source:(castIdx==1?pair.target:extraRig);
        if(!a||!a->data||a->num>r.count||a->max<a->num||a->num<=*std::max_element(r.index.begin(),r.index.end()))return false;
        const auto degrees=[&](int shift){return float(int((flags>>shift)&4095)-2048)*.025f;};
        const float yaw=castIdx<2?degrees(guest?24:0):0.f,pitch=castIdx<2?degrees(guest?36:12):0.f;
        const bool flip=guest&&(flags&(1ull<<48));
        if(!contactActive&&!flip&&yaw==0&&pitch==0)return false;
        if(r.upper_neck>=a->num)return false;
        std::memcpy(copy.data(),a->data,sizeof(pose::Transform)*a->num);
        if(castIdx<2&&!adjust(r,copy.data(),flip,yaw,pitch))return false;
        if(contactActive){
            choreography::Frame frame;
            const auto now=GetTickCount64();
            if(!hands.read(frame)||frame.generation!=pair.generation||now>frame.tick+300||
               failed.load()==pair.generation)return false;
            for(int index:r.tip_index)
                if(index>=a->num||(index>=0&&!cross_transform_valid(copy[index])))return false;
            for(int index:r.index)if(!cross_transform_valid(copy[index]))return false;
            if(frame.kind==wuwa_live_duo::Duet){
                auto ens=wuwa_live_dance::player.ensemble.load();
                if(!ens||castIdx>=ens->count||frame.generation!=wuwa_live_dance::player.generation.load()){
                    failed.store(frame.generation);return false;
                }
                const auto& mem=ens->members[castIdx];
                const auto& clip=mem.clip;
                const int side=mem.clipSide;
                CastWorlds cw{};
                choreography::Frame gframe=frame;
                const bool haveWorlds=ensembleWorlds.read(cw)&&cw.generation==frame.generation;
                if(haveWorlds){
                    gframe.world[0]=cw.world[mem.groupLead];
                    const int peerWorldIdx=(clip&&clip->sides()==2&&side==0&&castIdx+1<ens->count)?(castIdx+1):castIdx;
                    gframe.world[1]=cw.world[peerWorldIdx];
                }
                if(clip&&gframe.time>clip->duration())gframe.time=clip->duration();
                auto& view=wuwa_live_duo::interaction_view;
                const bool firstPerson=!wuwa_live_dance::player.camera.load()&&view.choice.load()==castIdx+1;
                const bool confirmed=firstPerson&&view.applied.load()==castIdx+1&&
                    view.generation.load()==frame.generation&&now-view.confirmed.load()<100;
                const char* applied=nullptr;
                const auto route=nativeRoute[castIdx].mode(r,gframe,side);
                const bool mirrorSide=wuwa_live_dance::player.mirror[castIdx].load();
                // Acquire ONE immutable timeline edit snapshot per actor callback batch.
                const auto editSnap=wuwa_live_dance::player.timelineEdit.load(std::memory_order_acquire);
                const auto publishStage=[&](const pose::Transform* data){
                    if(!observingStage.load(std::memory_order_relaxed)||!haveWorlds||
                       cw.sample!=frame.stageSample||a->num>512)return;
                    if(stageWriting[castIdx].test_and_set(std::memory_order_acquire))return;
                    StagePose sample{};
                    sample.generation=frame.generation;sample.sample=frame.stageSample;
                    sample.route=route;sample.mirrored=mirrorSide;
                    sample.editPtr=editSnap.get();
                    if(data){
                        sample.count=a->num;
                        std::copy_n(data,a->num,sample.local.begin());
                    }
                    stagePoses[castIdx].write(sample);
                    stageWriting[castIdx].clear(std::memory_order_release);
                };
                if(route==native35::Route::Mode::Missing){publishStage(nullptr);return false;}
                const bool ownStage=mem.ownStage;
                const bool hasContacts=editSnap&&!editSnap->contacts.empty();
                bool mirAll[max_cast]{};
                bool natAll[max_cast]{};
                float contactSup[wuwa_live_timeline::kMaxActors][2]{};
                bool needContactSolve=false;
                if(hasContacts){
                    for(int k=0;k<ens->count;++k){
                        mirAll[k]=wuwa_live_dance::player.mirror[k].load();
                        natAll[k]=((ens->nativeMask&(1<<k))!=0)||nativeRoute[k].is_native(gframe.generation,gframe.tick);
                    }
                    wuwa_live_timeline::compute_contact_hand_suppression(
                        editSnap.get(),ens->count,mirAll,natAll,gframe.time,contactSup);
                    for(const auto& c:editSnap->contacts){
                        if(c.sourceActor==castIdx&&wuwa_live_timeline::eval_contact_weight(c,gframe.time)>1e-4f){
                            needContactSolve=true;break;
                        }
                    }
                }
                const int peerActorSlot=(clip&&clip->sides()==2)?(side==0?castIdx+1:castIdx-1):-1;
                const float* mySup=hasContacts?contactSup[castIdx]:nullptr;
                const float* peSup=(hasContacts&&peerActorSlot>=0&&peerActorSlot<ens->count)?contactSup[peerActorSlot]:nullptr;
                auto solveContacts=[&](pose::Transform* myLocal){
                    if(!needContactSolve||!haveWorlds||!ens->members[0].clip)return;
                    namespace tl=wuwa_live_timeline;
                    // Build transitive actor dependency mask starting from castIdx so callback order never matters.
                    uint32_t neededMask=1u<<castIdx;
                    for(int iter=0;iter<ens->count;++iter){
                        uint32_t nextMask=neededMask;
                        for(const auto& c:editSnap->contacts){
                            if(!(neededMask&(1u<<c.sourceActor)))continue;
                            if(c.targetType==tl::ContactTargetType::ActorAnchor&&
                               c.targetActor>=0&&c.targetActor<ens->count&&
                               !natAll[c.targetActor]&&
                               tl::eval_contact_weight(c,gframe.time)>1e-4f){
                                nextMask|=1u<<c.targetActor;
                            }
                        }
                        if(nextMask==neededMask)break;
                        neededMask=nextMask;
                    }
                    static thread_local std::array<std::array<pose::Transform,512>,max_cast> depLocal;
                    static thread_local std::array<std::array<pose::Transform,512>,max_cast> depWorld;
                    static thread_local std::array<std::array<pose::Transform,512>,max_cast> depBind;
                    static thread_local wuwa_live_dance::LiveFabric depFabric;
                    tl::ContactActorView views[max_cast]{};
                    const auto& origin=cw.world[0];
                    const auto& leadMem=ens->members[0];
                    const pose::Q invOrigin=pose::inverse(origin.rotation*leadMem.clip->parts[leadMem.clipSide].basis);
                    auto fillBind=[&](int k,int model,int cnt,const CrossRig* cr){
                        auto& bd=depBind[k];
                        for(int b=0;b<cnt;++b)bd[b]={{0,0,0,1},{0,0,0},0,{1,1,1},0};
                        if(!cr)return false;
                        for(size_t i=0;i<cross_bones;++i){
                            const int bi=cr->index[i];
                            if(bi>=0&&bi<cnt)bd[bi]=cr->reference[i];
                        }
                        (void)model;
                        return true;
                    };
                    for(int k=0;k<ens->count;++k){
                        if(!(neededMask&(1u<<k)))continue;
                        const auto& mk=ens->members[k];
                        if(!mk.clip||mk.model<0||mk.model>=int(std::size(pose::detail_rigs)))continue;
                        const int cnt=mk.clip->parts[mk.clipSide].count;
                        if(cnt<=0||cnt>512||pose::detail_rigs[mk.model].count!=cnt)continue;
                        const auto& wk=cw.world[k];
                        auto& vw=views[k];
                        vw.parents=wuwa_live_dance::fabric_parents+wuwa_live_dance::fabric_starts[mk.model];
                        vw.mapped=pose::detail_rigs[mk.model].mapped.data();
                        vw.boneCount=cnt;
                        vw.mirrored=mirAll[k];
                        vw.isNative=natAll[k];
                        vw.stageShift=pose::rotate(invOrigin,pose::V3{float(wk.x-origin.x),float(wk.y-origin.y),float(wk.z-origin.z)});
                        vw.stageRot=pose::unit(invOrigin*wk.rotation);
                        vw.stageScale=wk.scale;
                        CrossRig depRig{};
                        const CrossRig* kRig=nullptr;
                        if(k==castIdx)kRig=&r;
                        else if(k<2)kRig=(k==0?&pair.source:&pair.target);
                        else if(castRig[k].read(depRig))kRig=&depRig;
                        if(fillBind(k,mk.model,cnt,kRig))vw.bind=depBind[k].data();
                        if(k==castIdx){
                            vw.local=myLocal;
                            vw.compWorld=depWorld[k].data();
                            tl::assemble_component_pose(vw.local,vw.compWorld,vw.parents,cnt);
                            vw.valid=true;
                        }else if(!natAll[k]){
                            const int dPeer=(mk.clip->sides()==2)?(mk.clipSide==0?k+1:k-1):-1;
                            choreography::Frame df=gframe;
                            df.world[0]=cw.world[mk.groupLead];
                            df.world[1]=(mk.clip->sides()==2&&mk.clipSide==0&&dPeer>=0&&dPeer<ens->count)?cw.world[dPeer]:cw.world[k];
                            if(df.time>mk.clip->duration())df.time=mk.clip->duration();
                            const auto& dp=mk.clip->parts[mk.clipSide];
                            const float* f0=mk.clip->frames>0?dp.at(0):nullptr;
                            for(int b=0;b<cnt;++b){
                                const pose::Q rq=f0?pose::Q{f0[3+4*b],f0[4+4*b],f0[5+4*b],f0[6+4*b]}:pose::Q{0.f,0.f,0.f,1.f};
                                const pose::V3 rp=b<int(dp.bind.size())?dp.bind[b]:pose::V3{};
                                depLocal[k][b]={rq,rp,0u,{1.f,1.f,1.f},0u};
                            }
                            const char* depApp=nullptr;
                            const float* dPeSup=(dPeer>=0&&dPeer<ens->count)?contactSup[dPeer]:nullptr;
                            if(native35::finish(native35::Route::Mode::Legacy,*mk.clip,df,mk.clipSide,nullptr,
                                   depLocal[k].data(),cnt,false,depFabric,false,depApp,mk.ownStage,mirAll[k],
                                   [&](pose::Transform* out){
                                       return kRig&&mk.clip->parts[mk.clipSide].matches(*kRig)&&
                                           mirror_dance(*kRig,*mk.clip,df,mk.clipSide,out,mk.ownStage);
                                   },k,editSnap.get(),contactSup[k],dPeSup)){
                                vw.local=depLocal[k].data();
                                vw.compWorld=depWorld[k].data();
                                tl::assemble_component_pose(vw.local,vw.compWorld,vw.parents,cnt);
                                vw.valid=true;
                            }
                        }
                    }
                    tl::solve_stage_contacts(editSnap.get(),gframe.time,views,ens->count,nullptr,true);
                };
                if(!clip||!clip->parts[side].matches(r)||!native35::finish(route,*clip,gframe,side,
                       static_cast<const pose::Transform*>(a->data),copy.data(),a->num,confirmed,
                       danceFabric[castIdx],wuwa_live_dance::player.liveFabric.load(),applied,
                       ownStage,mirrorSide,[&](pose::Transform* out){return mirror_dance(r,*clip,gframe,side,out,ownStage);},castIdx,editSnap.get(),mySup,peSup,solveContacts)){
                    failed.store(frame.generation);return false;
                }
                wuwa_live_dance::player.appliedPhysics[castIdx].store(applied);
                cloth[castIdx].observe(applied,frame.generation,now,gframe.time,mem.model,r,
                    static_cast<const pose::Transform*>(a->data),copy.data());
                // Always publish live world-space body landmarks for all 1..6 actors (Native39 & XPBD alike!)
                liveBodies[castIdx].write(live_body_pose(r,copy.data(),gframe,side,now));
                if(castIdx<2&&wuwa_live_dance::player.camera.load())
                    faces[castIdx].write(cameraFace(r,copy.data(),gframe,side));
                if(firstPerson){
                    if(!confirmed&&clip->transition(gframe.time)){
                        static thread_local std::array<pose::Transform,pose::max_bones> proposal;
                        std::copy_n(copy.begin(),a->num,proposal.begin());
                        if(!clip->apply(gframe,side,proposal.data(),a->num,true,ownStage,castIdx))return false;
                        if(editSnap){
                            const auto ep=wuwa_live_timeline::eval_actor_pose(editSnap.get(),castIdx,gframe.time);
                            if(ep.active){
                                const auto& p=clip->parts[side];
                                const auto& w=gframe.world[side];
                                const auto& origin=ownStage?w:gframe.world[0];
                                const pose::Q stage=origin.rotation*(ownStage?p.basis:clip->parts[0].basis);
                                const pose::Q stageToComp=pose::unit(pose::inverse(w.rotation)*stage);
                                wuwa_live_timeline::apply_pose_to_local(proposal.data(),a->num,pose::detail_rigs[mem.model].mapped.data(),ep,stageToComp);
                            }
                        }
                        if(mirrorSide&&route==native35::Route::Mode::Legacy&&!mirror_dance(r,*clip,gframe,side,proposal.data(),ownStage))return false;
                        eyes[castIdx].write(eye_pose(r,proposal.data(),gframe,side));
                    }else eyes[castIdx].write(eye_pose(r,copy.data(),gframe,side));
                    if(confirmed&&!view.v4.load()){
                        auto& head=copy[r.index[7]];head.scale={.001f,.001f,.001f};
                    }
                }
                publishStage(copy.data());
                seen[castIdx].store(now);
                LocalArray work{copy.data(),a->num,a->num};
                original(mesh,asset,&work,comp);
                return true;
            }
            if(castIdx>=2)return false;
            const bool solved=frame.kind>=wuwa_live_duo::Piggyback?choreography::solve(r,copy.data(),frame,guest?1:0):
                frame.kind==2?carry::solve(r,copy.data(),frame,guest?1:0):
                frame.kind==1?embrace::solve(r,copy.data(),frame,guest?1:0):
                handhold::solve(r,copy.data(),frame,guest?1:0);
            if(!solved){
                failed.store(frame.generation);
                return false;
            }
            const int side=guest?1:0;
            choreography::respond(r,copy.data(),frame,side);
            choreography::Landmarks partnerPose{};
            attention[1-side].read(partnerPose);
            const auto sample=choreography::attend(r,copy.data(),frame,side,partnerPose);
            attention[side].write(sample);
            const int slot=castSlots[side].load();
            if(slot>=0){
                auto& edit=edits[slot];
                ActorEdit draft;
                if(edit.draft.read(draft)&&draft.session){
                    const float settle=handhold::ease(frame.time,.5f,1.6f)*choreography::release_weight(frame);
                    fabric(r,copy.data(),a->num,edit,draft,1.f-.18f*settle);
                }
            }
            auto& view=wuwa_live_duo::interaction_view;
            if(view.choice.load()==side+1){
                eyes[side].write(eye_pose(r,copy.data(),frame,side,sample.turn));
                if(slot>=0&&view.applied.load()==side+1&&view.generation.load()==frame.generation&&
                   now-view.confirmed.load()<100){
                    auto& head=copy[r.index[7]];
                    head.scale={.001f,.001f,.001f};
                }
            }
            seen[side].store(now);
        }
        LocalArray work{copy.data(),a->num,a->num};
        original(mesh,asset,&work,comp);
        return true;
    }
};
inline DuoPose duo_pose;

class Hook {
    SafetyHookInline hook_;
    bool attempted_{};
    uintptr_t module_base_{};
    uintptr_t module_end_{};
    static inline std::atomic<Fill> original_{nullptr};
    static inline std::atomic_uint in_flight_{0};

    static void fill_pair(void* mesh,void* asset,void* local,void* comp){
        auto original=original_.load();
        if(!duo_pose.apply(original,mesh,asset,local,comp))original(mesh,asset,local,comp);
    }
    static void detour(void* mesh, void* asset, void* local, void* comp);

public:
    const char* install_once() {
        if (attempted_) return nullptr;
        attempted_ = true;
        const auto* image = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
        size_t image_size = 0;
        auto* entry = const_cast<uint8_t*>(locate_main_entry(image, image_size));
        if (!entry) {
            state.store(HookState::sig_unavailable);
            return "NATIVE_SIG_UNAVAILABLE";
        }
        module_base_ = reinterpret_cast<uintptr_t>(image);
        module_end_ = module_base_ + image_size;
        auto created = SafetyHookInline::create(entry, reinterpret_cast<void*>(&detour), SafetyHookInline::StartDisabled);
        // A suspended thread can already be at the detour before its first instruction.
        // Keep that code mapped even if ReShade releases the addon after AddonUninit.
        HMODULE keep_alive{};
        if (!created || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&detour), &keep_alive)) {
            state.store(HookState::hook_unavailable);
            return "NATIVE_HOOK_UNAVAILABLE";
        }
        hook_ = std::move(*created);
        original_.store(hook_.original<Fill>());
        if (!hook_.enable()) {
            hook_.reset();
            original_.store(nullptr);
            state.store(HookState::hook_unavailable);
            return "NATIVE_HOOK_UNAVAILABLE";
        }
        state.store(HookState::ready);
        return "NATIVE_HOOK_READY";
    }

    // Publication must already be cleared, and the installer must be stopped.
    bool shutdown() noexcept {
        if (!hook_) return true;
        if (!hook_.disable()) return false;
        original_.store(reinterpret_cast<Fill>(hook_.target()));
        const auto deadline = GetTickCount64() + 100;
        while (in_flight_.load() != 0 && GetTickCount64() < deadline) Sleep(1);
        // Keep the disabled trampoline alive if a worker is still returning from it.
        if (in_flight_.load() != 0) return false;
        hook_.reset();
        state.store(HookState::waiting);
        return true;
    }
};

inline Hook hook;

inline void Hook::detour(void* mesh, void* asset, void* local, void* comp) {
    struct InFlight {
        InFlight() { in_flight_.fetch_add(1); }
        ~InFlight() { in_flight_.fetch_sub(1); }
    } in_flight;
    const auto return_address = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto caller = return_address >= hook.module_base_ && return_address < hook.module_end_
        ? return_address - hook.module_base_ : 0;
    const auto fill = duo_pose.relevant(mesh)&&!studio.running()?&fill_pair:original_.load();
    if (!studio.running()) {
        const auto now_tick = GetTickCount64();
        for (auto& gc : guest_cross_pool) {
            if (gc.relevant(mesh) && gc.evaluate(fill, mesh, asset, local, comp, now_tick)) return;
        }
        if (cross.relevant(mesh) && cross.evaluate(fill, mesh, asset, local, comp, now_tick)) return;
    }
    studio.evaluate(diagnostics, fill, mesh, asset, local, comp, caller);
}

} // namespace wuwa_live_native_bones


