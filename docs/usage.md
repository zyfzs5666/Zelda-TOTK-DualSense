# 使用与排查 / Usage and troubleshooting

## 日常使用

- 先打开控制台的「概览」。拔插 USB 时看在线状态和电量。连接后可分别试触左右握把。
- 默认使用 Windows 界面语言，支持中文和英文。可在启动程序的环境中设置 TOTK_DS5_LANG 为 zh 或 en。
- 只有随游戏运行时才会识别攻击、脚步及菜单等真实事件。独立模式可测试握把、扳机与事件预览。
- 「配置管理」可以导出和导入 ds5_config.bin 格式的备份。更新或重新解压时保留 %LOCALAPPDATA%\TotKDualSenseHaptics 即可沿用设置。

## Diagnostics

| Symptom | Check |
| --- | --- |
| Offline | Connect a data-capable cable and verify Windows sees Wireless Controller. Exit competing controller-output software. |
| HID fallback | Enable the DualSense playback endpoint. For PCM, its Windows mix format must be 48 kHz, four channels. Bluetooth uses the HID path. |
| Launcher asks for the game again | Check that the saved executable still exists and that Windows lets your user write to the app data directory. Hold Shift while opening the launcher to update the path. |
| Bridge fails to start | Launch Recomp directly to check installation. Confirm 0.5.0+afae80c9 with 1.2.1 game data. Close the game and restart it through the launcher. Use the same Windows account and privilege level for both programs. |
| Audio effects fade after changing devices | Game loopback follows the default multimedia endpoint. Allow a few seconds for the stream to reopen and keep game playback on that endpoint. Test event-specific effects independently. |
| Trigger stays firm after a crash | Exit the game and wait for the watchdog. If necessary, disconnect and reconnect the controller. Use **Release all** in the control panel before changing controller-management apps. |

The launcher and watchdog write small diagnostic logs in %LOCALAPPDATA%\TotKDualSenseHaptics. Advanced bridge diagnostics are opt-in through TOTK_DS5_TRACE=1 in the environment that starts the game. The resulting bridge log and CSV can contain local timestamps, runtime addresses and in-game coordinates. Review both before attaching excerpts to a GitHub issue.
