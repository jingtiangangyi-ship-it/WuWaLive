#pragma once
#include <atomic>
namespace wuwa_live_duo {
// Session-only values shared with Studio.Layout.Kind. Saved scene format is unchanged.
enum Interaction : int { Hands, Hug, Bridal, Piggyback, BackHug, HeadPat, HighFive, PartnerLift, DanceDip, Shake, Talk };
struct InteractionView {
    std::atomic<int> choice{},applied{};
    std::atomic<unsigned long long> generation{},confirmed{};
    std::atomic<bool> available{};
};
inline InteractionView interaction_view;
inline int facing(int kind){
    if(kind==Hands||kind==Piggyback||kind==BackHug)return 0;
    return kind==Bridal?90:180;
}
}
