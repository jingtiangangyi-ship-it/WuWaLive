# Source and licenses

Original WuWaLive code is offered under [GPL-3.0-only](LICENSE). Copyright and licenses of third-party components remain with their authors. The repositories and tags here contain source code only. Development and build preparation used AI assistance.

## WuWa-Poser

[WuWa-Poser](https://github.com/AKRTR465/Wuwa-Poser/tree/90760d04c73ccc1fda92e4818e038fa04922d575) by AKRTR465 and contributors is licensed under [AGPL-3.0](third_party/WuWa-Poser/LICENSE). That license remains in force for the included code and adaptations, including the body compiler in `body/`, native and managed playback integration in `third_party/WuWa-Poser/` and the adapted session bridge in `session39/`. Retain the [upstream notices](third_party/WuWa-Poser/THIRD_PARTY_NOTICES.md) and [dependency licenses](third_party/WuWa-Poser/licenses). Upstream notices also describe components of the original portable distribution.

Local changes through 2026-12-22 include rig and knee handling, per-actor routing, graph discovery, observer integration and managed bridge reuse. GPLv3 section 13 permits combination with AGPLv3 code. The AGPLv3 section 13 network provisions apply to the combination. The GPL grant covers the original WuWaLive portion.

## Other components

- Dear ImGui 1.92.1 and overlay headers, MIT. See [implementation](third_party/imgui/LICENSE.txt) and [overlay](source/overlay-sdk/LICENSE.txt).
- [ReShade SDK](source/vendor/reshade/LICENSE.md), see individual header notices.
- [SafetyHook](source/dependencies/notices/SafetyHook-LICENSE.txt), [Zydis](source/dependencies/notices/Zydis-LICENSE.txt) and [Zycore](source/dependencies/notices/Zycore-LICENSE.txt) are built from upstream sources pinned in CMake. The public build uses SafetyHook 0.5.4 in place of a local variant.
- [bcdec](source/bcdec.h) retains its embedded license. [nlohmann/json](third_party/WuWa-Poser/licenses/nlohmann-json-MIT.txt) retains its MIT notice.
- Motion landmarks in WuWaLiveCaptured.inl derive from the [CMU Graphics Lab Motion Capture Database](https://mocap.cs.cmu.edu/), funded by NSF grant 0196217.
- No license to the game, third-party characters, recordings or music is granted.
