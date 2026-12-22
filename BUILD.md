# Build WuWaLive 0.6 on Windows x64

## 版本与已知问题 / Version and known issues

0.6 对应 `0.42.0-mmd.47`。本次调整了托管组件的启动时机。此前出现过崩溃和选人失效，进世界、连续换人、首次播放尚待实机复核。双人构图、托举、肢体扭转及衣物穿插仍有已知问题。

The original build delays managed startup until the panel is requested. Previous builds had crashes and character selection failures. World entry, actor changes and initial playback still need in-game validation. Two-person framing, lifts, limb rotation and cloth clipping remain open issues.

| Area | Entry point |
|---|---|
| Add-on and UI | [WuWaLiveAddon.cpp](source/WuWaLiveAddon.cpp), [WuWaLivePanel.hpp](source/WuWaLivePanel.hpp) |
| Managed host | [WuWaLiveHost.cs](source/WuWaLiveHost.cs), [build script](tools/Build-WuWaLiveHost.ps1) |
| Import and playback | [MMD panel](source/WuWaLiveMmd.hpp), [conversion](WuWaLiveMMD), [session](session39) |
| Motion and physics | [body compiler](body/tools/mmd_body_compile.cpp), [worker](worker/worker.cpp), [skin](skin/skin.cpp) |
| WuWa-Poser integrations | [Notices and modifications](NOTICES.md) |

## Requirements

安装 VS 2022 桌面 C++、MSVC v143、Roslyn、Windows SDK、Git、CMake 3.24+、.NET Framework 4.x 和 .NET 10 运行时。在仓库根目录用 Windows PowerShell 5.1 执行下列命令。首次运行需要联网下载依赖。

Use Visual Studio 2022 with Desktop development with C++, MSVC v143, Roslyn, Windows SDK, Git, CMake 3.24+, .NET Framework 4.x and the .NET 10 runtime. In Windows PowerShell 5.1 with CMake on PATH run

```powershell
cmake -S . -B build-deps -G "Visual Studio 17 2022" -A x64
cmake --build build-deps --config Release --parallel 6
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Build-Mmd.ps1
```

The first script builds the managed host and `build-live/out/WuWaLive.addon64`. It uses the local SDK headers and ImGui sources. The second uses the import library in that output directory to build the standalone MMD tools and bridges in `build-live/mmd`. For a new build choose a fresh path with `-OutputDirectory` and pass it to the second script as `-BuildDirectory`. No game launch or installation occurs.

## Local inputs / 本地输入

无素材构建可以审查和编译代码。它省略头像图集、口腔模型编辑、模型预览布局和衣物预计算数据，无法据此直接运行完整 MMD 播放流程。下列输入由已有相应资源的开发者在本机提供。

* `Build.ps1 -Assets <directory>` reads `source/WuWaLiveAvatars.png`, `source/WuWaLiveOral.bin`, `source/WuWaLiveOral.hpp`, `source/WuWaLiveTongueMesh.hpp` and `layout/0.bin` through `73.bin` beneath the specified directory. Without these it uses an empty atlas and profile stream and excludes the associated preview data.
* `Build-Mmd.ps1 -Profiles <directory>` reads `drape/data/*.wpd`, `layers/data/*.bin` and `physics/surfaces/*.bin` listed in the [worker resource scripts](worker). Without these the worker compiles without its embedded profiles.
* The full runtime also uses the local rig input table, Native39 rig configuration, WuWa-Poser data and a Python runtime with NumPy. Game-derived data, runtime packages, private project files and music are excluded. This repository does not generate the full player ZIP from a clean clone.
* The conversion scripts in [WuWaLiveMMD](WuWaLiveMMD) match the original package. The [preview shader](source/Preview.hlsl) and generated shader headers are included. The legacy skin converter and physics worker keep their original header versions in their own directories.

## Reference build

Internal `0.42.0-mmd.47` zip SHA-256 is `05df76d063641fcf0521c088316cf1466fd47faaae38bc2a0d506225ae7ecca5`. Original add-on SHA-256 is `ddb22b0356a6de3140bfe9dc735caf2cfbff921bbaa8faa1688210f4caffcb94`. Public rebuilds differ because the build scripts use pinned upstream libraries, recompile the managed code and support missing asset inputs.
