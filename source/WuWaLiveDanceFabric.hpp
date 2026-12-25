#pragma once
// Real-time cloth & hair solver adapter for duet dances (Plan C).
// Powered by exact polar-cross-section limb SDFs (WuWaLiveSdfCloth.hpp).
// Automatically skips double-simulation when a clip is marked as offline-baked (Plan B).
#include "WuWaLiveHandContact.hpp"
#include "WuWaLiveSdfCloth.hpp"

namespace wuwa_live_dance {
struct LiveFabric {
    wuwa_live_sdf::ClothState solver;
    FabricMotion motion;
    std::mutex guard;
    uint64_t session{};
    float previous{};
    int identity{-1};

    static bool supported(int id, int count) {
        return id >= 0 && id < int(std::size(detail_rigs)) && count <= 512 &&
               detail_rigs[id].count == count &&
               (wuwa_live_sdf::supported(id) || fabric_supported(id));
    }

    static void component(const Transform* local, Transform* world, int model, int count) {
        const auto parents = fabric_parents + fabric_starts[model];
        world[0] = local[0];
        for (int k = 1; k < count; ++k) {
            const auto& parent = world[parents[k]];
            world[k].position = parent.position + rotate(parent.rotation, product(parent.scale, local[k].position));
            world[k].rotation = unit(parent.rotation * local[k].rotation);
            world[k].scale = product(parent.scale, local[k].scale);
        }
    }

    template<class Frame>
    const char* apply(const Clip& clip, const Frame& frame, int side, Transform* local, bool enabled,
                      bool ownStage = false, bool allowCache = true) {
        const int model = side ? clip.reply : clip.lead;
        const int other = side ? clip.lead : clip.reply;
        const int count = clip.parts[side].count;
        const auto& peer = clip.parts[1 - side];
        std::scoped_lock lock(guard);
        const bool run_cloth = enabled && !clip.cloth_baked && (supported(model, count) || clip.fabric[side].is_wfc4);
        const float fade = run_cloth
            ? smooth_weight((frame.time - .18f) / .20f) * smooth_weight((clip.duration() - frame.time - .18f) / .20f)
            : 0.f;

        // Disabling cloth must not disengage the pair's hand contact.
        if (count > 512) {
            identity = -1;
            solver.clear();
            return "unsupported";
        }

        // Single shared peer pose sampling pass (used by BOTH hand contact IK & partner cloth collisions!).
        static thread_local Transform world[512], partner[512], sampled[512];
        bool has_partner = false;
        const bool need_peer = peer.count > 0 && peer.count <= 512 && detail_rigs[other].count == peer.count;
        if (need_peer) {
            for (int i = 0; i < peer.count; ++i) {
                sampled[i].rotation = {};
                sampled[i].scale = {1.f, 1.f, 1.f};
                sampled[i].position = {};
            }
            // Evaluate partner in its OWN frame first, then rigidly transform into my component frame.
            // Previously passing {world[side], world[side]} broke side=1 whenever world[0] != world[1]
            // (leaving side=1 hand IK firing <7% and shifting side=1 partner cloth SDFs!).
            if (clip.apply(frame, 1 - side, sampled, peer.count, false, ownStage)) {
                component(sampled, partner, other, peer.count);
                const auto& src = frame.world[1 - side];
                const auto& dst = frame.world[side];
                const Q dst_inv = inverse(dst.rotation);
                const Q dq = unit(dst_inv * src.rotation);
                const V3 dt{float(src.x - dst.x), float(src.y - dst.y), float(src.z - dst.z)};
                for (int i = 0; i < peer.count; ++i) {
                    partner[i].position = rotate(dst_inv, dt + rotate(src.rotation, partner[i].position));
                    partner[i].rotation = unit(dq * partner[i].rotation);
                }
                has_partner = true;
            }
        }

        // 1) Universal symmetric two-person hand contact magnet IK (only for shared-origin unmirrored duets).
        if (has_partner && !ownStage && allowCache) {
            component(local, world, model, count);
            const auto* my_par = fabric_parents + fabric_starts[model];
            const float hand_fade = smooth_weight((frame.time - .22f) / .20f) * smooth_weight((clip.duration() - frame.time - .22f) / .20f);
            wuwa_live_hand_contact::apply(
                local, world, model, count, my_par, detail_rigs[model].mapped.data(),
                partner, other, peer.count, detail_rigs[other].mapped.data(), hand_fade);
        }

        if (!run_cloth || fade <= 0.f) {
            identity = -1;
            solver.clear();
            return !enabled?"off":clip.cloth_baked?"embedded":run_cloth?"fade":"unsupported";
        }

        const auto& track=clip.fabric[side];
        if(allowCache && !track.bones.empty()){
            const auto t=clip.sample(frame.time);
            const auto width=track.bones.size();
            const bool has_deltas=track.is_wfc4 && track.deltas.size()==track.values.size();
            const bool lock_bangs=has_deltas && player.lockBangs.load() && track.bang_mask.size()==width;
            for(size_t j=0;j<width;++j){
                if(lock_bangs && track.bang_mask[j])continue;
                const int bone=track.bones[j];
                const Q q_cache=slerp(track.values[t.i*width+j],track.values[t.j*width+j],t.a);
                if(has_deltas){
                    const V3 d=track.deltas[t.i*width+j]*(1.f-t.a)+track.deltas[t.j*width+j]*t.a;
                    local[bone].rotation=fade<1.f?slerp(local[bone].rotation,q_cache,fade):q_cache;
                    local[bone].position=local[bone].position+d*fade;
                }else{
                    local[bone].rotation=q_cache;
                }
            }
            return has_deltas?"cache40xpbd":"cache31";
        }

        const float elapsed = frame.time - previous;
        const bool reset = session != frame.generation || identity != model || elapsed < 0.f || elapsed > .14f;
        session = frame.generation;
        identity = model;
        previous = frame.time;

        if (!wuwa_live_sdf::supported(model)) {
            // Use the skeleton chains when a fitted SDF is unavailable.
            if(reset)motion.model=-1;
            simulate_fabric(local,model,&motion,static_cast<int>(frame.generation),
                            static_cast<uint64_t>(std::max(0.f,frame.time)*1000.f),fade);
            return "liveChains";
        }

        const auto parents = fabric_parents + fabric_starts[model];
        component(local, world, model, count);

        wuwa_live_sdf::RuntimeLimbSeg partner_segs[6];
        wuwa_live_cloth::TaperedCapsule partner_caps[wuwa_live_cloth::kFittedCapsulesPerModel];
        int p_cnt = 0, pc_cnt = 0;
        if (has_partner && wuwa_live_sdf::supported(other)) {
            p_cnt = wuwa_live_sdf::build_limb_segs(partner_segs, partner, other);
            if (wuwa_live_cloth::fitted_supported(other))
                pc_cnt = wuwa_live_cloth::build_capsules(partner_caps, partner, other, 0.f);
        }

        wuwa_live_sdf::Config cfg{};
        cfg.blend_weight = fade;
        cfg.reset = reset;

        const auto& bake=clip.skirts[side];
        Q corrections[512];
        bool driven[512]{};
        if(allowCache && !bake.bones.empty()){
            const auto t=clip.sample(frame.time);
            const auto width=bake.bones.size();
            for(size_t j=0;j<width;++j){
                const int bone=bake.bones[j];
                driven[bone]=true;
                corrections[bone]=slerp(bake.values[t.i*width+j],bake.values[t.j*width+j],t.a);
            }
            cfg.driven=driven;
            cfg.corrections=corrections;
        }

        const auto& mapped = detail_rigs[model].mapped;
        wuwa_live_sdf::solve(
            local, world, model, count, parents,
            mapped[0], mapped[5], solver, elapsed, cfg,
            partner_segs, p_cnt, partner_caps, pc_cnt);
        return "live31";
    }
};
#include "WuWaLiveFabricCache.inl"
} // namespace wuwa_live_dance
