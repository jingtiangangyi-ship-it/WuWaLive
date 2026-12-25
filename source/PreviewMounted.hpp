#pragma once
#include "PreviewReadPlan.hpp"

namespace preview_native {
// Section order from the three CN 4.0 meshes. Fur and constant alpha have no diffuse map.
inline constexpr const char* mountedDiffuse[][8]={
    {"Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Bangs01_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Hair01_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Face_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Up01_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Down01_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Cloth01_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Eye_D","Client/Content/Aki/Character/Role/FemaleXL/Anna/R2T1AnnaMd10011/Model/T_R2T1AnnaMd10011Alpha01_D"},
    {"Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Bangs_D","Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Hair_D","Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Face_D","Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Up_D","Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Down_D","Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Cloth_D",nullptr,"Client/Content/Aki/Character/Role/FemaleMS/Luxier/R2T1LuxierMd10011/Model/T_R2T1LuxierMd10011Eye_D"},
    {"Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Bangs_D","Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Hair_D","Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Face_D","Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Up_D","Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Down_D","Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Cloth_D","Client/Content/Aki/Character/Role/FemaleM/Aimoxishi/R2T1AimoxishiMd10011/Model/T_R2T1AimoxishiMd10011Eye_D",nullptr},
};
struct MountedMip {
    int width{},offset{},size{},flags{};
    std::array<Byte,40> modes{};
    bool parse(const Byte* bytes,int length){
        // Cooked square BC7Prep mips, largest first. Only external bulk records.
        if(!bytes||length<116)return false;
        const int levels=read<int>(bytes+28);
        if(levels<1||levels>16)return false;
        int base=0;
        for(int i=0;i<levels;++i){
            if(length<32+84*(i+1))return false;
            const auto p=bytes+32+84*i;
            const int w=read<int>(p),n=read<int>(p+68);
            if(w<128||w>16384||w!=read<int>(p+4)||read<int>(p+16)!=1980||
               n<=0||n!=read<int>(p+72)||read<int>(p+64)!=1281||n>0x40000000-base)return false;
            if(w==512||w==256||w==128){
                const int blocks=w*w/16;
                int sum=0;
                for(int j=0;j<10;++j){
                    const int count=read<int>(p+24+4*j);
                    if(count<0||count>blocks-sum)return false;
                    sum+=count;
                }
                if(sum!=blocks)return false;
                width=w;offset=base;size=n;flags=read<int>(p+20);
                std::memcpy(modes.data(),p+24,modes.size());
                return true;
            }
            base+=n;
        }
        return false;
    }
};
}
