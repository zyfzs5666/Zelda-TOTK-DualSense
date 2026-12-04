# Verification / 验证记录

| Scenario / 场景 | Evidence / 证据 |
| --- | --- |
| Native Windows x64 build / Windows x64 构建 | Local llvm-mingw build with warnings treated as errors. |
| Weapon direction, footsteps and menu / 攻击方向、脚步和菜单 | Existing engine suite covers stereo response, attack stages, footsteps and menu cues. The original project has local USB gameplay records. A full gameplay pass for the candidate remains pending. |
| Standalone launch without a controller / 无手柄启动 | Opened the candidate on Windows 11 build 22621. The real screenshot shows the waiting state. |
| Portable ZIP and game startup / 免安装启动与游戏接入 | Extracted to a directory with spaces and Chinese characters. The desktop launcher selected the installed game, the game reached its title screen, IPC attached, and the panel returned to standalone mode after the game exited. |
| Profiles and distribution / 配置与打包 | Observed the first-start profile in per-user storage. The automated suite verified profile writes, reopening and Unicode game-path persistence. The ZIP SHA-256 matched and the shipped x64 binaries imported Windows system DLLs. |
| Standard DualSense USB / 原装手柄 USB | An earlier build of the underlying application read a physical USB report at 100% and reported full charge. Retest the complete candidate with USB PCM and both triggers. |
| Bluetooth / 蓝牙 | The candidate includes report formatting and a CRC test. Pairing, output and trigger neutralization need a real handset test. |
| Windows 10, DualSense Edge and other computers / Windows 10、Edge 和其他电脑 | Pending hardware or VM testing. Windows Server CI tests compilation and executable behavior without a controller or game. |
| Reconnect, competing tools and exit / 重连、重复启动和退出 | Game exit was verified with the controller disconnected. The watchdog observed the exit and found no controller to release. Physical replug, trigger neutralization and conflicts with other controller tools remain pending. |
| Audio devices / 音频设备 | Validate switching the default output during gameplay, starting with no endpoint and restoring a device. |
| Long session / 长时间运行 | Gameplay CPU, memory and event latency measurement remain pending. |
| GitHub Actions and downloads / GitHub Actions 与下载 | The workflow is prepared locally. Hosted runs and public download links require publication. |

The portable archive is unsigned. The runtime requires the known Recomp layout and 1.2.1 game data. Compatibility with newer builds is pending.
