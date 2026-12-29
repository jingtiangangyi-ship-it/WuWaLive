<div align="center">

# WuWaLive

### From solo poses to multi-character staging — capture every frame your way.

1–6 Character Staging · Paired Interactions · Dedicated Camera & UE4 Optics · Actions & Expressions

[Download (Releases)](https://github.com/jingtiangangyi-ship-it/WuWaLive/releases/latest) · [Getting started](#getting-started) · [Source](source) · [Build guide](BUILD.md) · [简体中文](README.md)

</div>

---

WuWaLive is a ReShade add-on for Wuthering Waves 4.0. Building on 1.0's 1–6 multi-character staging and native UE4 optics, **WuWaLive 1.1 upgrades the full timeline into a unified studio**: all 7 track types (Body / Left Hand / Right Hand / Stage Root / Contact Lock / Face & Gaze / Tongue / Camera) now share independent In/Out single-end fades with draggable gold slope handles, shot/A-B scoped continuous keyframes with Bezier easing, ContactKey animation, MMD Flow music-aware camera direction, camera-swap cache reuse, and improved XPBD cloth physics.

> **Third-party mods may put your account at risk, including a possible ban. WuWaLive is completely free and strictly limited to characters and outfits already owned by your account.**

## What you can do

| Feature | How it works |
| --- | --- |
| **Multi-character staging (1–6)** | Cast 1 to 6 owned characters in one project, arrange custom stage positions, facing and mirroring, with native + layered offline XPBD cloth/hair physics (also supports custom motion and audio tracks). |
| **Paired interactions** | Frame two characters holding hands, hugging or performing paired takes, with optional first-person POV per actor. |
| **Dedicated Camera & MMD Flow** | Switch between MMD Flow and Movie Director modes in the Camera side pane, with music-aware continuous tracking & cuts (19 gimbal-stabilized moves, sub-group framing, occlusion avoidance, main center bias & single-actor fancam) plus native UE4 Depth of Field, Bloom, Vignette and letterbox bars. |
| **All-Track Timeline & Single-End Fades (New in v1.1)** | Independent In/Out fade buttons, Hard Cut toggle and draggable top gold slope handles on every track's clips (Body, Hands, Root, Contact, Face, Tongue, Camera), plus shot/A-B scoped continuous keyframes, Bezier curve editing and ContactKey animation. |
| **Actions, Pose & 180-Channel Face Studio** | Browse idle animations and photo poses, fine-tune joints, 180-channel expressions, gaze and tongue, and save reusable project files. |
| **Built-in Cache Manager** | One-click cleanup for temporary/legacy files and safe recomputable cache clearing while preserving your projects and original library. |

## Download & installation

1. Download **`WuWaLive-1.1-Universal.zip`** from [Releases](https://github.com/jingtiangangyi-ship-it/WuWaLive/releases/latest) (GitHub's auto-generated Source code archive is source only and cannot be installed directly).
2. Requires **Windows x64, DirectX 12, and ReShade with Full Add-on Support**.
3. Exit the game and open `Wuthering Waves Game\Client\Binaries\Win64` (next to `Client-Win64-Shipping.exe`).
4. Extract both **`WuWaLive.addon64`** and the entire **`WuWaLiveMMD`** folder directly into `Win64`. When upgrading, back up previous files first; overwriting these two items preserves your personal settings, projects and library.

## Getting started

1. Press `F10` for the standalone panel, or `F11` when paired with [WuWaCamera](https://github.com/jingtiangangyi-ship-it/WuWaCamera).
2. For solo shots, choose a pose under Actions and refine the expression or edit joints in Studio.
3. For multi-character scenes, add 1–6 owned characters, position them in the Stage pane, and click **Camera** to open the dedicated director, framing and native UE4 optics controls.

## Compatibility & verification

* **CN 4.0 / Bilibili 4.0 / Global 4.0**: Single universal package with automatic region detection. Native cloth physics and offline layered XPBD run side by side; if a game executable update or Steam binary offset invalidates native physics addresses, WuWaLive safely falls back to layered XPBD without crashing.
* **Official SHA-256 (v1.1)**:
  * `WuWaLive-1.1-Universal.zip`: `09595811a40b6f3c23e0604075e97f19c2ff0a7611130c0852cb14caa18eca38`
  * `WuWaLive.addon64`: `53a92d2087edae481bf0e913b81e68770e395ecc3b7c799e7a06faa1f1a7059e`
  * `WuWaLiveMMD/xpbd/xpbd_solver.exe`: `9359a0f16e966c6ce39319d43b5b78cfdd306222ea8b354dc557d8cd22e4b776`
* Package excludes game assets, ReShade, WuWaCamera and third-party motion/audio files. See [BUILD.md](BUILD.md) for source build instructions.

## Feedback

Please include your game version, region, characters, feature used and steps to reproduce when [reporting an issue](https://github.com/jingtiangangyi-ship-it/WuWaLive/issues). Hide account UID details before sharing screenshots or clips.

[GPL-3.0](LICENSE) · [Credits and third-party licenses](NOTICES.md)
