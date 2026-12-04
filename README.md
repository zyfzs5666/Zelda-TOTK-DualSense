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

## 下载与使用

1. **准备游戏。** 先安装 TotK Recomp `0.5.0+afae80c9`，按上游说明使用你合法取得的 `1.2.1` 游戏数据配置，并确认 `totk.exe` 能单独启动。本项目的 ZIP 只包含触觉工具。 [TotK Recomp](https://github.com/valentderah/totk-pc-recomp)
2. **下载并解压。** 在 GitHub Release 的 **Assets** 中下载 `Zelda-TOTK-DualSense-1.0.0-rc.1-windows-x64.zip`，完整解压到一个文件夹。程序解压即可运行。旁边的 `.sha256` 文件可用于核对下载是否完整。 [下载页面](https://github.com/zyfzs5666/Zelda-TOTK-DualSense/releases/tag/v1.0.0-rc.1)
3. **连接手柄并测试。** 用支持数据传输的 USB 线连接原装 DualSense。打开 `TotKDualSenseHaptics.exe`，在「概览」查看连接、电量和输出模式，并试触左右握把。
4. **启动游戏。** 打开 `TotKDualSenseGame.exe`，首次运行时选中游戏安装目录里的 `totk.exe`。看到控制台显示「游戏桥接运行中」后即可游玩。启动器会记住路径，按住 Shift 打开启动器可重新选择。
5. **调整反馈。** 在「武器与连招」「其他游戏触觉」和「自适应扳机」中调节强度。设置会自动保存，也可以在「配置管理」中导出备份。

**系统与手柄。** 本候选版已在 Windows 11 x64 上验证启动与游戏接入。Windows 10 x64、蓝牙和 DualSense Edge 仍待实测。48 kHz 四声道 PCM 触觉需要 USB 连接和可用的 DualSense 播放设备。

**常见问题。** 手柄离线时，先检查 USB 线是否支持数据传输，再退出可能接管手柄的 DS4Windows、DSX 或 Steam Input。若显示「HID 兼容」，请在 Windows 声音设置中检查 DualSense 播放设备是否启用，以及是否设为 48 kHz 四声道。游戏桥接失败时，先确认 `totk.exe` 能单独启动，再核对 Recomp 和游戏数据版本。


### 手柄、排查与卸载

- **原装 DualSense + USB** 是目前有实机证据的组合。若显示 HID 兼容，请在 Windows 声音设置启用手柄播放设备，确认其混音格式为 48 kHz 四声道。游戏声音可继续由耳机或扬声器播放。
- 应该仅能通过usb连接实现功能，未测试蓝牙连接下功能能否实现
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

## Download and play

1. Install TotK Recomp `0.5.0+afae80c9` separately using your own legally obtained `1.2.1` game data. Confirm that `totk.exe` launches on its own. [TotK Recomp](https://github.com/valentderah/totk-pc-recomp)
2. Download the Windows x64 ZIP from **Assets** and extract the whole archive into one folder. The `.sha256` file is optional and lets you verify the download. [Release downloads](https://github.com/zyfzs5666/Zelda-TOTK-DualSense/releases/tag/v1.0.0-rc.1)
3. Connect a standard DualSense with a USB data cable. Open `TotKDualSenseHaptics.exe` to check the connection, battery and output mode, and test both grips.
4. Open `TotKDualSenseGame.exe` and select `totk.exe` on first launch. Start playing once the panel shows **Game bridge active**. Hold Shift while opening the launcher to select a different game path.
5. Tune your feedback in **Weapons and combos**, **Game events** and **Adaptive triggers**. Changes save automatically. Use **Profiles** to export a backup.

Startup and game integration were verified on Windows 11 x64. Windows 10 x64, Bluetooth and DualSense Edge still need testing. Full 48 kHz quadraphonic PCM haptics require USB and an enabled DualSense playback device.

### Controllers, troubleshooting and removal

- **Standard DualSense over USB** has hardware evidence. If you see HID fallback, enable the controller playback device in Windows and check that its mix format is 48 kHz quadraphonic. You can leave game audio on your speakers or headphones.
- The functionality currently appears to be achievable only via a USB connection. Whether it works over Bluetooth has not yet been tested.
- **DualSense Edge** has device detection code. PCM, triggers and Bluetooth are pending hardware validation. Third-party pads fall outside the support scope.
- If the controller stays offline, try a USB data cable and exit any app managing vibration, such as DS4Windows, DSX or Steam Input. If the bridge fails, verify the game version, run the game directly to check its dependencies, then quit it and reopen the launcher.
- The launcher loads its bridge DLL into the local game process. Release builds are unsigned. See the support matrix for unverified scenarios.
- Close the game and panel before replacing all the extracted binaries with a new version. The profile lives in %LOCALAPPDATA%\TotKDualSenseHaptics. To uninstall, close the game and panel and delete the extracted directory. Remove the user data folder only if you want to clear your settings and logs. [Usage and troubleshooting](docs/usage.md) · [Verification](docs/verification.md)

When filing a GitHub issue, include your Windows build, Recomp and game versions, DualSense model, connection, output mode and reproduction steps. [Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md)
