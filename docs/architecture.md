# 功能与架构 / Features and architecture

| Feature / 功能 | Implementation / 实现 |
| --- | --- |
| DualSense integration and battery / 手柄适配与电量 | Win32 HID enumerates Sony DualSense and Edge by VID/PID. Battery and charging come from input reports. The owner polls and shares status with the GUI. |
| High-definition haptics / 高精度震动 | WASAPI matches the USB audio endpoint to the HID device container. It sends left/right grip PCM in the rear channels of a 48 kHz quad stream. HID is the fallback. |
| Attacks and stereo direction / 攻击与左右方向 | The supported runtime exposes weapon pose, animation phase and movement context. Velocity and acceleration shape the waveform. Sweep direction and weapon position modulate both grips. |
| Combos, jumping strikes and charge / 连招、跳劈与蓄力 | Attack identity and phase keep repeated samples from retriggering the same hit. Charge flashes, holds and releases have separate envelopes. Ground impact combines motion, height and falloff. |
| Footsteps / 脚步 | Native foot contacts provide side, gait and timing. Surface signals select gains. SDL game audio contributes texture, while low-speed and duplicate contact filtering protect the timing. |
| Menus / 菜单 | Inventory, map and quick equipment state drives open/close, page, focus, equip/unequip, confirm/cancel and map movement cues. Settings include an interval limit. |
| Jump, fall, swim / 跳跃、落地、游泳 | Runtime state and movement drive lift-off and landing cues. Swim strokes and dash events use separate envelopes. |
| Native rumble, audio and hit feedback / 原生振动、音频与受击 | The bridge classifies SDL rumble and feeds the engine. WASAPI loopback extracts low and high transients and is gated by gameplay state. |
| Weather and hoofbeats / 天气与马蹄 | Preview and synthesis paths are present. Runtime coverage depends on signals available from the supported game build. |
| Adaptive triggers / 自适应扳机 | L2 shield and R2 bow settings drive resistive effects. The bow ramps through draw stages and maintains resistance at full draw. The watchdog attempts to neutralize triggers when the game exits. |
| Profiles and tuning / 调参与配置 | Live changes use shared memory in game mode. The panel saves profile version 8 per user and accepts older settings through the existing migration decoder. |

The project is native C11. The Windows launcher locates the chosen Recomp executable and starts or attaches to that local game session. The bridge checks known runtime signatures and the game data version before it initializes game feedback. The GUI may run standalone using the same controller engine. Its rendering, event engine and configuration code are shared with the runtime bridge through the controller and IPC interfaces.

Developers can find envelope and mixing logic in ds5_engine.c, input and output ownership in ds5_controller.c, game-event integration in ds5_bridge.c, and game-audio capture and controller PCM in ds5_audio.c and ds5_pcm.c. Game files and SDL are prerequisites supplied by the user's own Recomp installation.
