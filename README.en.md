<div align="center">

# WuWaLive

### From solo poses to multi-character staging — capture every frame your way.

1–6 Character Staging · Paired Interactions · Dedicated Camera & UE4 Optics · Actions & Expressions

[Download (Releases)](https://github.com/jingtiangangyi-ship-it/WuWaLive/releases/latest) · [Getting started](#getting-started) · [Source](source) · [Build guide](BUILD.md) · [简体中文](README.md)

</div>

---

WuWaLive is a ReShade add-on for Wuthering Waves 4.0. Compared to the previous solo-only release, **WuWaLive 1.0 introduces full multi-character staging**: bring **1 to 6 owned characters** onto the same stage, arrange formations and facing, trigger paired interactions or synchronized group performances, and shoot with a dedicated gimbal-smooth camera pane and native UE4 optics.

> **Third-party mods may put your account at risk, including a possible ban. WuWaLive is completely free and strictly limited to characters and outfits already owned by your account.**

## What you can do

| Feature | How it works |
| --- | --- |
| **Multi-character staging (1–6)** | Cast 1 to 6 owned characters in one project, arrange custom stage positions, facing and mirroring, with native + layered offline XPBD cloth/hair physics (also supports custom motion and audio tracks). |
| **Paired interactions** | Frame two characters holding hands, hugging or performing paired takes, with optional first-person POV per actor. |
| **Dedicated Camera & UE4 Optics** | Open the clean Camera side pane for a 19-move gimbal-stabilized stage director (music-aware pacing, 2–3 actor sub-group framing, front-row occlusion avoidance, optional main center focus & single-actor fancam), expanded framing controls, plus native UE4 Depth of Field, Bloom, Vignette and letterbox bars across all camera modes. |
| **Actions & Pose Studio** | Browse idle animations and photo poses, fine-tune limbs and joints, and save reusable presets. |
| **Expression Editor** | Pick a preset and fine-tune eyes, mouth and gaze to match the scene. |
| **Built-in Cache Manager** | One-click cleanup for temporary/legacy files and safe recomputable cache clearing while preserving your projects and original library. |

## Download & installation

1. Download **`WuWaLive-1.0-Universal.zip`** from [Releases](https://github.com/jingtiangangyi-ship-it/WuWaLive/releases/latest) (GitHub's auto-generated Source code archive is source only and cannot be installed directly).
2. Requires **Windows x64, DirectX 12, and ReShade with Full Add-on Support**.
3. Exit the game and open `Wuthering Waves Game\Client\Binaries\Win64` (next to `Client-Win64-Shipping.exe`).
4. Extract both **`WuWaLive.addon64`** and the entire **`WuWaLiveMMD`** folder directly into `Win64`. When upgrading, back up previous files first; overwriting these two items preserves your personal settings, projects and library.

## Getting started

1. Press `F10` for the standalone panel, or `F11` when paired with [WuWaCamera](https://github.com/jingtiangangyi-ship-it/WuWaCamera).
2. For solo shots, choose a pose under Actions and refine the expression or edit joints in Studio.
3. For multi-character scenes, add 1–6 owned characters, position them in the Stage pane, and click **Camera** to open the dedicated director, framing and native UE4 optics controls.

## Compatibility & verification

* **CN 4.0 / Bilibili 4.0 / Global 4.0**: Single universal package with automatic region detection. Native cloth physics and offline layered XPBD run side by side; if a game executable update or Steam binary offset invalidates native physics addresses, WuWaLive safely falls back to layered XPBD without crashing.
* **Official SHA-256 (v1.0)**:
  * `WuWaLive-1.0-Universal.zip`: `232c5c5e6343614a6c8a41d0d10f7a820280b5f8304086271c97cf5d06f5fb8b`
  * `WuWaLive.addon64`: `ba0081d523145aa3526b12e490da38193dc350d18fd013000fc4ca7e8bee4892`
* Package excludes game assets, ReShade, WuWaCamera and third-party motion/audio files. See [BUILD.md](BUILD.md) for source build instructions.

## Feedback

Please include your game version, region, characters, feature used and steps to reproduce when [reporting an issue](https://github.com/jingtiangangyi-ship-it/WuWaLive/issues). Hide account UID details before sharing screenshots or clips.

[GPL-3.0](LICENSE) · [Credits and third-party licenses](NOTICES.md)
