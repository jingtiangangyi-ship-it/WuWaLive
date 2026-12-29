#pragma once
#include <cstdint>
struct WuWaLivePoseDeadline {
    uint64_t recoveryStart{};
    bool accepts(uint64_t stamp,uint64_t previous,uint64_t now,uint64_t grace){
        if(!stamp)return false;
        if(now<=stamp+grace){recoveryStart=0;return true;}
        // Only a gap on the producer itself can arm recovery. Never renew
        // until an actual successful pose callback has returned.
        if(!recoveryStart&&previous&&now>previous+grace&&previous<=stamp+grace)
            recoveryStart=now;
        return recoveryStart&&now<=recoveryStart+grace;
    }
};
