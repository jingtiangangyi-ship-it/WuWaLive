#pragma once
#include "WuWaLivePoseMath.hpp"
#include <mutex>
#include <atomic>
#include <bit>

namespace wuwa_live_native_bones {
template <class T> class Published {
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T)%4==0);
    using Words=std::array<uint32_t,sizeof(T)/4>;
    std::array<std::atomic<uint32_t>,sizeof(T)/4> words_{};
    std::atomic<uint64_t> sequence_{};
public:
    void write(const T& value) noexcept {
        const auto words=std::bit_cast<Words>(value);
        sequence_.fetch_add(1,std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (size_t i=0;i<words.size();++i) words_[i].store(words[i],std::memory_order_relaxed);
        sequence_.fetch_add(1,std::memory_order_release);
    }
    bool read(T& value) const noexcept {
        for (int attempt=0;attempt<3;++attempt) {
            const auto before=sequence_.load(std::memory_order_acquire);
            if (!before || (before&1)) continue;
            Words words;
            for (size_t i=0;i<words.size();++i) words[i]=words_[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (sequence_.load(std::memory_order_relaxed)!=before) continue;
            value=std::bit_cast<T>(words);
            return true;
        }
        return false;
    }
};

}

namespace wuwa_live_preview {
using Skeleton=std::array<wuwa_live_pose::Transform,512>;
using JointMap=std::array<int,wuwa_live_pose::slots>;
// Only the selected, paused actor supplies an unedited base pose.
struct Snapshot {
    std::mutex mutex;
    int slot=-1,session{},revision{},count{};
    JointMap mapped{};
    Skeleton local{};
};
inline Snapshot snapshot;
inline std::atomic<bool> first_frame{};
inline std::atomic<uint32_t> stage_refresh_ms{};
// The F11 thread is the only writer. A new panel session invalidates earlier edits.
struct Edit {
    int slot,session,revision,serial;
    wuwa_live_pose::BoneOffsets angles;
};
inline wuwa_live_native_bones::Published<Edit> latest;
inline std::atomic<int> applied{};
}
