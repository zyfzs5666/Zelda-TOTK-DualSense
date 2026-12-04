# TotK DualSense Haptics

[中文](#中文) · [English](#english)

![控制台概览实拍 / Screenshot of the control panel overview](docs/control-panel.jpg)

## 中文

适用于 TotK Recomp 的 Windows DualSense 触觉扩展。控制台可以独立预览震动，也可以随游戏启动并实时调参。

### 功能

- 单手、双手和长柄武器根据动作阶段与轨迹驱动左右握把。支持连招、方向变化、跳劈、砸地和蓄力提示。
- 实际落脚事件驱动脚步，结合玩法状态、材质与游戏音频塑造质感。菜单的打开、切页、确认、装备和地图移动可分别预览。
- 跳跃落地、游泳冲刺、游戏原生振动和音频冲击可参与反馈。雨滴与马蹄还提供手动预览，游戏状态覆盖见功能清单。
- USB 48 kHz 四声道 PCM 细触觉、L2 举盾与 R2 拉弓阻力、DS5 电量和充电状态、配置自动保存及备份。 [功能清单](docs/architecture.md)

### 安装与首次启动

1. 目标系统为 64 位 Windows 10 22H2 和 Windows 11。本轮实测为 Windows 11。请提前安装 **TotK Recomp 0.5.0+afae80c9**，按上游说明以你自己合法取得的 **1.2.1** 游戏数据配置，并确认能直接启动。 [TotK Recomp](https://github.com/valentderah/totk-pc-recomp)
2. 下载 Windows x64 ZIP，完整解压到你有写权限的短路径。启动器、控制台、桥接 DLL 和看门狗放在同一目录。ZIP 可在解压后直接运行，使用 Windows HID 和音频组件。
3. 用支持数据传输的 USB 线连接原装 DualSense。独立测试时双击 **TotKDualSenseHaptics.exe**，在「概览」测试左右握把并查看连接、电量与输出类型。
4. 进游戏时双击 **TotKDualSenseGame.exe**，首次选择游戏目录里的 **totk.exe**。启动器会记住路径。按住 Shift 打开启动器可换一个游戏路径。游戏与启动器应使用同一账户，以普通权限运行。
5. 看到「游戏桥接运行中」后进入游戏。「武器与连招」「其他游戏触觉」「自适应扳机」可实时调参。建议先用默认值体验，再调整或导出备份。

### 手柄、排查与卸载

- **原装 DualSense + USB** 是目前有实机证据的组合。若显示 HID 兼容，请在 Windows 声音设置启用手柄播放设备，确认其混音格式为 48 kHz 四声道。游戏声音可继续由耳机或扬声器播放。
- **蓝牙**可在 Windows「蓝牙和设备」中配对。长按 Create 和 PS，灯条闪烁后选择 Wireless Controller。蓝牙用 HID，USB PCM 需要数据线。蓝牙输出仍待硬件验收。
- **DualSense Edge** 具有设备识别代码，PCM、扳机和蓝牙仍待硬件验收。第三方兼容手柄不在支持范围内。
- 手柄离线时换一根 USB 数据线，退出可能接管振动的 DS4Windows、DSX 或 Steam Input，再重新连接。桥接失败时核对游戏版本，直接运行游戏确认其依赖可用，然后退出游戏并重新打开启动器。
- 软件通过本机游戏进程加载桥接 DLL，使用 ZIP 形式提供，尚未签名。故障排查及未验证矩阵见下方链接。
- 更新前退出控制台和游戏，再替换整套程序。配置保存在 %LOCALAPPDATA%\TotKDualSenseHaptics。卸载时退出游戏和控制台，删除解压目录。要清除设置、路径记录及日志，可再删除这个用户数据目录。 [使用和排查](docs/usage.md) · [验证记录](docs/verification.md)

报告问题时请注明 Windows 版本、游戏和 Recomp 版本、手柄型号、连接方式、输出状态及复现步骤。 [开发说明](CONTRIBUTING.md) · [版本记录](CHANGELOG.md)

## English

A native Windows haptics extension for TotK Recomp and Sony DualSense. Open the control panel for previews, or launch the game through the bridge to tune feedback as you play.

### Features

- One-handed, two-handed and spear attacks follow weapon motion and animation phases. Feedback includes stereo direction, combos, jumping attacks, ground impacts and charge cues.
- Footstep feedback follows in-game foot contacts. Surface, speed and game audio shape the effect. Inventory, equipment and map interactions have their own menu cues.
- The engine handles landings, swimming, native game rumble and audio transients. Rain and hoofbeat previews are available, with limits on where the game supplies their events.
- USB 48 kHz four-channel PCM, L2 shield resistance, R2 draw resistance and bowstring feedback, controller battery status, autosave and profile backup. [Feature inventory](docs/architecture.md)

### Install and play

1. The target platforms are 64-bit Windows 10 22H2 and Windows 11. This candidate has been tested on Windows 11. Install **TotK Recomp 0.5.0+afae80c9** separately and follow its setup instructions using your own legally obtained **1.2.1** game data. Confirm that the game launches on its own. [TotK Recomp](https://github.com/valentderah/totk-pc-recomp)
2. Download the Windows x64 ZIP and extract all of it to a short path in a directory you can write to. Keep the launcher, control panel, bridge DLL and watchdog together. The archive uses Windows HID and audio components.
3. Connect a standard Sony DualSense with a USB data cable. Double-click **TotKDualSenseHaptics.exe** to check the controller, output and battery in **Overview** and try both grips.
4. Double-click **TotKDualSenseGame.exe** and select **totk.exe** from your Recomp installation. The launcher remembers your selection. Hold Shift while opening the launcher to choose a different copy. Run the game and launcher as the same Windows user with standard privileges.
5. When the panel says **Game bridge active**, enter gameplay. Use **Weapons and combos**, **Game events** and **Adaptive triggers** to tune the effects. Save a profile backup from **Profiles**.

### Controllers, troubleshooting and removal

- **Standard DualSense over USB** has hardware evidence. If you see HID fallback, enable the controller playback device in Windows and check that its mix format is 48 kHz quadraphonic. You can leave game audio on your speakers or headphones.
- **Bluetooth** pairing is available in Windows Bluetooth settings. Hold Create and PS until the light bar blinks, then select Wireless Controller. Bluetooth uses HID and still needs hardware validation. USB PCM requires a data cable.
- **DualSense Edge** has device detection code. PCM, triggers and Bluetooth are pending hardware validation. Third-party pads fall outside the support scope.
- If the controller stays offline, try a USB data cable and exit any app managing vibration, such as DS4Windows, DSX or Steam Input. If the bridge fails, verify the game version, run the game directly to check its dependencies, then quit it and reopen the launcher.
- The launcher loads its bridge DLL into the local game process. Release builds are unsigned. See the support matrix for unverified scenarios.
- Close the game and panel before replacing all the extracted binaries with a new version. The profile lives in %LOCALAPPDATA%\TotKDualSenseHaptics. To uninstall, close the game and panel and delete the extracted directory. Remove the user data folder only if you want to clear your settings and logs. [Usage and troubleshooting](docs/usage.md) · [Verification](docs/verification.md)

When filing a GitHub issue, include your Windows build, Recomp and game versions, DualSense model, connection, output mode and reproduction steps. [Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md)
