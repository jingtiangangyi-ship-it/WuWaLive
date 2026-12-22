# WuWaLive 0.6 · MMD 测试版

[Source / 源码](source) · [Build / 编译](BUILD.md) · [GPL-3.0-only](LICENSE) · [第三方许可](NOTICES.md)

WuWaLive 是《鸣潮》Windows x64 版的 ReShade 附加组件，提供动作播放、姿势编辑、多人演员工作室及实验性的 MMD 播放。与 WuWaCamera 共用时可从 F11 面板进入。

**0.6 是计划对外使用的版本号，对应内部构建 `0.42.0-mmd.47`，标签为 `v0.6-mmd.47`。** 本次仅发布源码。该构建延后托管组件初始化，进世界、连续换人、首次播放的实机验证尚未完成。此前版本出现过崩溃和选人失效。双人构图、托举接触、肢体扭转和衣物穿插仍可能异常。

公开构建可编译插件、转换器及播放组件。头像、口型和模型预览资料、服装预计算数据、舞曲与游戏资源未随仓库发布。完整播放所需的本地输入见编译说明。未验证鸣潮 4.0 和 ACE 兼容性。使用第三方插件存在账号风险。

## English

WuWaLive is a Windows x64 ReShade add-on for Wuthering Waves. It includes animation playback, pose editing, Actor Studio and experimental MMD playback. The planned public version **0.6** maps to **0.42.0-mmd.47**. This is a source preview. The public build omits asset-dependent features. The previous test build had crashes and character selection failures. World entry, actor changes and first playback still need in-game validation. Game 4.0 and anti-cheat compatibility are unverified. Use carries account risk.

| Area | Entry point |
|---|---|
| Add-on and UI | [WuWaLiveAddon.cpp](source/WuWaLiveAddon.cpp), [WuWaLivePanel.hpp](source/WuWaLivePanel.hpp) |
| Managed host | [WuWaLiveHost.cs](source/WuWaLiveHost.cs), [build script](tools/Build-WuWaLiveHost.ps1) |
| Import and playback | [MMD panel](source/WuWaLiveMmd.hpp), [conversion](WuWaLiveMMD), [session](session39) |
| Motion and physics | [body compiler](body/tools/mmd_body_compile.cpp), [worker](worker/worker.cpp), [skin](skin/skin.cpp) |
| WuWa-Poser integrations | [Notices and modifications](NOTICES.md) |
