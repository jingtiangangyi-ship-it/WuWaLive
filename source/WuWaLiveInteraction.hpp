#pragma once
#include <atomic>
#include "WuWaLiveDance.hpp"
namespace wuwa_live_duo {
// Session-only values shared with Studio.Layout.Kind. Saved scene format is unchanged.
enum Interaction : int { Hands, Hug, Bridal, Piggyback, BackHug, HeadPat, HighFive, PartnerLift, DanceDip, Shake, Talk, Duet };
struct InteractionView {
    std::atomic<int> choice{},applied{};
    std::atomic<unsigned long long> generation{},confirmed{};
    std::atomic<bool> available{},v4{};
};
inline InteractionView interaction_view;
inline void set_mmd_lens(int lens){
    interaction_view.choice=lens>1?lens-1:0;
    wuwa_live_dance::player.camera=lens==1;
}
inline int facing(int kind){
    if(kind==Hands||kind==Piggyback||kind==BackHug)return 0;
    return kind==Bridal?90:180;
}
}
