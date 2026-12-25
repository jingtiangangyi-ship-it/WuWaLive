# Build WuWaLive 1.0 on Windows x64 (Wuthering Waves 4.0)

## 版本与说明 / Version summary

**WuWaLive 1.0** 面向鸣潮 4.0（官服 / B 服 / 国际服三端通用），在原有单人动作与表情基础上新增 **1～6 人多人同台编排、双人互动、独立「镜头」侧栏（19 招稳定器防抖舞台导播 + 原生 UE4 `APostProcessVolume` 电影光学）、高速 XPBD 求解器、硬链接并行准备与内置缓存管理**，并严格限定仅调用账号已持有角色与已解锁外观。

**WuWaLive 1.0** targets Wuthering Waves 4.0 (CN, Bilibili and Global universal package). Building on the previous solo release, it adds **1–6 actor staging, paired interactions, a dedicated Camera side pane (19-move gimbal-stabilized director + native UE4 `APostProcessVolume` optics), an optimized AVX2 XPBD cloth/hair solver, hardlink/parallel native session staging, and a built-in cache manager**, while restricting casting to owned characters and unlocked outfits.

| Area | Entry point |
|---|---|
| Add-on and UI | [WuWaLiveAddon.cpp](source/WuWaLiveAddon.cpp), [WuWaLivePanel.hpp](source/WuWaLivePanel.hpp), [WuWaLiveProjects.inl](source/WuWaLiveProjects.inl), [WuWaLiveMmdPanel.inl](source/WuWaLiveMmdPanel.inl) |
| Stage Director & Optics | [WuWaLiveStageCamera.hpp](source/WuWaLiveStageCamera.hpp), [WuWaLiveCinemaPlan.hpp](source/WuWaLiveCinemaPlan.hpp), [WuWaLiveCinema.cs](source/WuWaLiveCinema.cs) |
| Managed host | [WuWaLiveHost.cs](source/WuWaLiveHost.cs), [WuWaLiveStudio.cs](source/WuWaLiveStudio.cs), [build script](tools/Build-WuWaLiveHost.ps1) |
| Multi-actor staging & cache | [WuWaLiveMmd.hpp](source/WuWaLiveMmd.hpp), [conversion scripts](WuWaLiveMMD), [session](session39) |
| Motion & cloth physics | [XPBD solver](xpbd/cpp/xpbd_solver.cpp), [body compiler](body/tools/mmd_body_compile.cpp), [legacy worker](worker/worker.cpp), [skin](skin/skin.cpp) |
| WuWa-Poser integrations | [Notices and modifications](NOTICES.md) |

## Requirements

安装 VS 2022 桌面 C++、MSVC v143、Roslyn、Windows SDK、Git、CMake 3.24+、.NET Framework 4.x 和 .NET 10 运行时。在仓库根目录用 Windows PowerShell 5.1 执行下列命令。首次运行需要联网下载依赖。

Use Visual Studio 2022 with Desktop development with C++, MSVC v143, Roslyn, Windows SDK, Git, CMake 3.24+, .NET Framework 4.x and the .NET 10 runtime. In Windows PowerShell 5.1 with CMake on PATH run:

```powershell
cmake -S . -B build-deps -G "Visual Studio 17 2022" -A x64
cmake --build build-deps --config Release --parallel 6
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Build-Mmd.ps1
```

The first script builds the `[mscorlib]`-only managed host and `build-live/out/WuWaLive.addon64`. The second builds the standalone tools and bridges in `build-live/mmd`. To compile the optimized AVX2 XPBD cloth/hair solver separately, run `xpbd/build_solver.ps1`. No game launch or installation occurs.

## Local inputs / 本地输入

无素材构建可以审查和编译核心代码。它省略头像图集、口腔模型编辑、3D 预览布局和离线物理资产，无法据此直接生成完整玩家安装包。完整发行包由具备本地提取资源的开发者提供：

* `Build.ps1 -Assets <directory>` reads `source/WuWaLiveAvatars.png`, `source/WuWaLiveOral.bin`, `source/WuWaLiveOral.hpp`, `source/WuWaLiveTongueMesh.hpp` and `layout/0.bin` through `76.bin` beneath the specified directory.
* Full runtime packaging additionally relies on local character `.xpa` collision/mesh profiles, dual-region Native39 binaries/contracts, and a portable Python + .NET runtime. Game-derived assets, private logs, settings, and third-party motion/music files are excluded from Git.

## Official v1.0 release checksums

* `WuWaLive-1.0-Universal.zip` (785 entries, 114,158,808 bytes): `232c5c5e6343614a6c8a41d0d10f7a820280b5f8304086271c97cf5d06f5fb8b`
* `WuWaLive.addon64` (15,048,192 bytes): `ba0081d523145aa3526b12e490da38193dc350d18fd013000fc4ca7e8bee4892`
* CN 4.0 verified in-game; Bilibili 4.0 and Global 4.0 passed offline assembly binding, PE signature, dual-region Native39 6-actor staging and cold-extract integrity checks (in-game & ACE status on Bilibili/Global remain unverified).
