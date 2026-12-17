# Silent Hill - Native PC Port Architecture & Guide

## 1. Overview: Decompilation vs. Native PC Port

Understanding the distinction between the two Silent Hill 1 projects is essential:

| Feature | Upstream Decompilation (`shdecompilations`) | Native PC Port (`SlickAmogus` / `sh1pc.com`) |
| :--- | :--- | :--- |
| **Primary Goal** | 1:1 Byte-matching reverse-engineering of original PS1 binaries | Fully playable, native Windows/Linux port with modern features |
| **Target Architecture** | MIPS R3000A (PlayStation 1 ASIC hardware) | x86_64 Modern PC (Windows / Linux) |
| **Compiler Toolchain** | Ancient MIPS GCC 2.7.2 / 2.8.1 (`gcc-psx`, `mips-as`) | Modern MinGW-w64 GCC 13+ / Clang / CMake + Ninja |
| **Execution Method** | Requires PlayStation 1 Emulator (or real hardware) | **Native Windows Application (`SilentHillPC.exe`)** |
| **Rendering Backend** | PSX VRAM / GTE fixed-point coprocessor | **OpenGL / Vulkan / Direct3D 11 (via SDL2)** |
| **Audio Backend** | PSX SPU 24-channel ADPCM | **OpenAL 3D Spatial Audio & Reverb** |
| **Overlays Architecture** | Raw PS1 binary slices loaded into fixed RAM offsets | Native 64-bit Windows dynamic link libraries (`maps/*.dll`) |
| **Resolution & Framerate** | Fixed 320x240 @ 30/60 FPS | Arbitrary resolution (4K, Ultrawide 21:9), Uncapped FPS |

---

## 2. Technical Architecture & PsyCross HAL

Rather than emulating a virtual machine or doing slow instruction translation, the native port uses **PsyCross** as a Hardware Abstraction Layer (HAL):

```
┌─────────────────────────────────────────────────────────────┐
│                 Silent Hill Native Engine                   │
│   (Decompiled C Game Logic: Harry, Monsters, Stages, Story) │
└──────────────────────────────┬──────────────────────────────┘
                               │ Calls Sony Psy-Q C API
┌──────────────────────────────▼──────────────────────────────┐
│                      PsyCross HAL                           │
│  Translates Psy-Q calls directly to host OS abstractions    │
│  - GTE 3D Vector Math  ──► Modern SIMD / FPU math           │
│  - PSX GPU Primitives  ──► Direct3D 11 / OpenGL / Vulkan    │
│  - PSX SPU Audio       ──► OpenAL 3D Positional Audio       │
│  - PSX Controller/Pad  ──► SDL2 Gamepad & Keyboard / Mouse  │
│  - PSX CD-ROM / Files  ──► Native Disc Image & Loose Assets │
└──────────────────────────────┬──────────────────────────────┘
                               │
┌──────────────────────────────▼──────────────────────────────┐
│                    Host Operating System                    │
│                 Windows 10/11 x64 / Linux                   │
└─────────────────────────────────────────────────────────────┘
```

### Map Overlays as Native DLLs
On original PlayStation hardware, RAM was strictly limited to 2 MB. To accommodate this, the game swapped map-specific C logic in and out of memory. The PC port compiles each of the 43 game map stages into a native Windows DLL:
- `modded game/maps/map0_s00.dll` through `map7_s03.dll`
When Harry transitions between stages, `SilentHillPC.exe` dynamically loads the corresponding map DLL via `LoadLibraryW`.

---

## 3. Directory Layout (Jank Mods 100% Portability)

All runtime files, saves, and configs strictly adhere to the [AGENTS.md](file:///R:/AI%20Coding/Jank%20Mods/AGENTS.md) Zero Host Pollution standard:

```
Silent Hill/
├── vanilla game/                      # Untouchable pristine reference (Read-Only)
│   ├── Silent Hill (USA).bin          # Original Redump verified disc image
│   └── Silent Hill (USA).cue
├── modded game/                       # Active Native PC Port Runtime
│   ├── SilentHillPC.exe               # 64-bit Native Windows Application
│   ├── SDL2.dll, libopenal-1.dll      # Hardware abstraction libraries
│   ├── libgcc_s_seh-1.dll, etc.       # Standard runtime dependencies
│   ├── maps/                          # Native x64 map overlay DLLs (43 stages)
│   │   ├── map0_s00.dll
│   │   └── ...
│   ├── gamedata/                      # Hardlinked retail disc image
│   │   └── Silent Hill (USA).bin
│   ├── save -> User Data/Save         # NTFS directory junction (0 host pollution)
│   ├── config.cfg -> User Data/Configs# Hardlink to self-contained config
│   └── User Data/                     # 100% Self-Contained Storage
│       ├── Configs/                   # config.cfg (Graphics, audio, binds)
│       ├── Logs/                      # Engine traces & crash dumps
│       ├── Save/                      # Native saves & quicksaves
│       └── Screenshots/               # In-game captures
├── utilities/
│   ├── silent-hill-pc/                # Full C/C++ source code of the PC port
│   │   ├── pc_port/                   # Engine wrapper, launcher & shaders
│   │   └── pc_port/PsyCross/          # Hardware abstraction layer source
│   ├── build-pc-native.cmd / .ps1     # Native compilation pipeline
│   ├── run-sh-fps.cmd                 # Native SH-FPS launcher
│   └── docs/                          # Architecture documentation
└── <path/to/Silent> Hill.lnk                 # Root shortcut (desktop / AZ-5 button macro integration)
```

---

## 4. Playing the Native Game

### Launching
- Run [`<path/to/Silent Hill.lnk>`](file:///R:/Silent%20Hill.lnk) or [`Silent Hill\utilities\run-sh-fps.cmd`](file:///R:/PC%20Games/Silent%20Hill/utilities/run-sh-fps.cmd).
- The game launches directly into high-resolution, hardware-accelerated Windows execution with zero emulator overhead.

### Key Features & Controls
- **F8**: **In-Game Debug Menu** (Reset debug zone, Close game).
- **F10**: Live In-Game Quick Options Overlay (Graphics, Audio, Camera, HUD, Cheats, Debug).
- **F9**: Toggle Camera Mode (Fixed Classic PSX, Over-The-Shoulder, Third-Person, First-Person).
- **F6 / F7**: Quick Save / Quick Load.
- **R**: Instant Reload weapon.
- **Controls**: Full native controller support (Xbox, DualShock, DualSense) and mouse-look.

---

## 5. Main Menu DEBUG & In-Game Debug System

### Main Menu Layout
The main menu entries are arranged as follows:
```
START
DEBUG
OPTION
EXIT
```
*(If previous savegames exist, `LOAD` and `CONTINUE` are displayed above `START`.)*

### Main Menu "DEBUG" Selection
Clicking **DEBUG** on the main menu immediately boots into the first playable zone of the game (`map0_s00` - Old Silent Hill alleyway sequence) with:
- **Instant Movement**: Opening car cutscene is skipped; player control is unfrozen and immediately active.
- **All Weapons Equipped & Loaded**:
  - Melee: Kitchen Knife, Steel Pipe, Rock Drill, Hammer, Chainsaw, Katana, Axe.
  - Firearms: Handgun (15 rds), Shotgun (6 rds), Hunting Rifle (6 rds), HyperBlaster (1 rd, fire gate unlocked).
- **Infinite Ammunition**: Handgun Bullets (200), Shotgun Shells (100), Rifle Shells (100), Gasoline (5), with `g_PcInfiniteAmmo = 1` active so firing consumes zero rounds.
- **Infinite Health (God Mode)**: 100% health held permanently with `g_PcGodMode = 1` preventing all damage.
- **Supplies**: 10 First Aid Kits, 10 Health Drinks, 10 Ampoules.
- **Equipment**: Flashlight turned ON, Pocket Radio turned ON.

### In-Game Debug Popup Menu (<kbd>F8</kbd>)
Pressing <kbd>F8</kbd> during gameplay opens a modal popup menu with two options:
1. **RESET**: Restores the debug zone (`map0_s00`), restores health to 100%, restocks all weapons and ammunition, enables god mode and infinite ammo, and repositions the player at the start of the zone.
2. **CLOSE GAME**: Closes the game cleanly (`exit(0)`).

**Controls within the Debug Menu**:
- <kbd>Up</kbd> / <kbd>Down</kbd> (or <kbd>W</kbd> / <kbd>S</kbd>, or Gamepad D-Pad/LStick): Change selection.
- <kbd>Enter</kbd> / <kbd>Space</kbd> (or Gamepad Confirm / Mouse Left Click): Confirm selection.
- <kbd>F8</kbd> / <kbd>Escape</kbd> (or Gamepad Cancel): Dismiss menu and resume gameplay.
- **Mouse Navigation**: Hovering over buttons highlights them; clicking activates them.

---

## 6. First-Person Camera & Classic WASD Control Scheme

### Overview
The PC port features a full native **First-Person Camera (FPS)** mode active by default, providing standard PC FPS locomotion and mouselook while seamlessly interacting with the game's original logic, collision, combat, and world events.

### Camera Positioning & Head Invisibility
- **Head Anchor**: The camera is positioned directly inside Harry's head bone between the eyes (`g_PcFpsOffset = { -29, -6836, 919 }`).
- **Head Suppression**: Harry's head bone is automatically hidden from rendering while the first-person camera is inside the head (`g_PcHideHarryFpsBody`), preventing camera clipping into face/teeth geometry while preserving third-person cutscenes and mirrors.
- **Head Bob & Motion Smoothing**: Head sway and bobbing from 3rd-person animations are dampened during movement so locomotion feels like a smooth modern PC FPS glide rather than a jarring camera stumble.

### Controls & Input Mapping
- **Movement**:
  - <kbd>W</kbd>: Move Forward
  - <kbd>S</kbd>: Move Backward
  - <kbd>A</kbd>: Strafe Left
  - <kbd>D</kbd>: Strafe Right
  - <kbd>Left Shift</kbd>: Sprint / Run
- **Secondary Keys**: Arrow keys (<kbd>Up</kbd>, <kbd>Down</kbd>, <kbd>Left</kbd>, <kbd>Right</kbd>) remain supported.
- **Actions**:
  - <kbd>Mouse Left Click</kbd> / <kbd>C</kbd>: Attack / Shoot
  - <kbd>Mouse Right Click</kbd>: Aim weapon
  - <kbd>E</kbd> / <kbd>Space</kbd>: Action / Examine / Interact
  - <kbd>F</kbd>: Toggle Flashlight
  - <kbd>Tab</kbd>: Map
  - <kbd>R</kbd>: Instant Reload
  - <kbd>F9</kbd>: Cycle Camera Mode (FPS $\rightarrow$ Classic $\rightarrow$ TPS $\rightarrow$ OTS)
  - <kbd>F8</kbd>: Debug Menu modal (Reset zone, Close game)

### Real-Time Mouse Steering & Interaction Alignment
- **360° Mouse Turning**: Moving the mouse horizontally turns the camera yaw (`g_TpsCamYaw`) freely through 360° without artificial clamps or restrictions.
- **Real-Time Body Steering**: Harry's character body yaw (`player->rotation.vy`) continuously tracks the mouse yaw every frame.
- **World Interaction Alignment**: Because Harry's body turns in real time with the mouse, interaction checks (which require Harry to face within 30° of doors, key items, or inspectable objects) trigger immediately wherever the player points the crosshair/view.

### Smooth Gliding Locomotion
- **Continuous Strafe Gliding**: Lateral movement (<kbd>A</kbd> / <kbd>D</kbd>) replaces the discrete 3rd-person sidestep shuffle animation with continuous, frame-rate scaled lateral gliding (`2.6` units/s walk, `4.5` units/s sprint).
- **Forward & Backward Gliding**: Forward and backward movement operates at responsive FPS speeds (`2.6` walk / `4.5` run forward; `-2.2` walk / `-3.5` run backward) without 3rd-person tank turn delays, inertia lags, or clumsy jump-back accidents.
- **Wall Sweeping**: All lateral, forward, and diagonal movement continues to pass through `Collision_WallDetect` to guarantee zero wall clipping.

### In-Game Pause & Options Menu (<kbd>Escape</kbd> / <kbd>F8</kbd>)
- **Zero-Crash Escape Key Routing**: Pressing <kbd>Escape</kbd> during gameplay suspends engine execution safely without invoking the PSX warm reset routine or quitting abruptly. Pressing <kbd>Escape</kbd> again cleanly resumes gameplay.
- **Full Game Simulation Freeze**: While the pause menu is visible, `g_DeltaTime`, `g_DeltaTimeRaw`, and `g_GravitySpeed` are zeroed, freezing all enemy AI, character animations, physics calculations, and voice lines.
- **Free Mouse Cursor & Unconfined Pointer**: The mouse is released from relative capture mode (`SDL_SetRelativeMouseMode(SDL_FALSE)`), enabling full mouse hover and click interactions on all menu options.
- **Menu Options**:
  1. **CONTINUE**: Unfreezes game simulation, re-engages mouse capture, and returns to gameplay.
  2. **OPTIONS**: Opens the in-game Quick Options overlay (Graphics, Audio, Camera FOV, Controls, Keybinds, Cheats). Closing options seamlessly returns to the pause menu.
  3. **RESET ZONE**: Reloads the current debug zone (`map0_s00`) with full loadout, health, and infinite ammo.
  4. **MAIN MENU**: Safely resets audio/engine state and transitions back to the main title screen without closing the application.
  5. **EXIT GAME**: Flushes debug logs and cleanly terminates the process to desktop.
- **Dual Invocation**: Accessible via both <kbd>Escape</kbd> and <kbd>F8</kbd>, with full keyboard (Arrows / WASD / Enter / Space), mouse, and gamepad (D-Pad / Stick / Cross / Circle / Start) navigation.

### Mouse Sensitivity Tuning & 3x Lower Starting Default
- **Calibrated Default Sensitivity**: Default starting mouse sensitivity was reduced 3x from `1.0f` to `0.33f` across [`pc_config.h`](file:///R:/AI%20Coding/Jank%20Mods/Silent%20Hill/utilities/silent-hill-pc/pc_port/include/pc_config.h), [`pc_config.c`](file:///R:/AI%20Coding/Jank%20Mods/Silent%20Hill/utilities/silent-hill-pc/pc_port/src/pc_config.c), and all `config.cfg` files. This delivers smooth, steady look-speed out-of-the-box without frantic cursor leaps on high-DPI mice.
- **Ubiquitous In-Game Access**:
  - Available under **Controls** in both the primary Options menu and Quick Options (<kbd>F10</kbd>).
  - Also embedded directly into the active **View / Camera pages** (`s_page2Fps`, `s_page2Tps`, and `s_page2Ots`) so players can tune sensitivity simultaneously with camera FOV and head positioning in real time.

### Integer-Scaled FMV Video Playback
- **Aspect-Ratio Preserved Display Scaling**: Configurable via `integer_scaled_video = 0|1` (default `1` / ON; accessible via Options Graphics page and Quick Options Graphics page).
- **Exact Integer Multiplier**:
  - Multiplier $K = \min(\lfloor W_{\text{window}} / W_{\text{video}} \rfloor, \lfloor H_{\text{window}} / H_{\text{video}} \rfloor)$ with $K \ge 1$.
  - Rendered dimensions are $W_{\text{render}} = K \cdot W_{\text{video}}$ and $H_{\text{render}} = K \cdot H_{\text{video}}$.
  - E.g., a 200px tall video on an 1120px tall display scales at $5\times = 1000\text{px}$ (since $6\times = 1200\text{px} > 1120\text{px}$).
- **Pixel-Crisp Presentation**: Automatically switches OpenGL texture sampling from `GL_LINEAR` to `GL_NEAREST` when integer scaling is active, eliminating bilinear blur.
- **Centered Pillar/Letterboxing**: The remaining margin outside the integer-scaled frame is rendered with clean black borders centered within the display target.

### Close-Range Geometry & Texture Warping (Affine Mapping vs. PGXP)
- **Root Cause (PS1 Hardware Constraints)**:
  1. **Affine Texture Mapping**: The original PlayStation GPU lacks hardware for perspective-correct texture mapping. Textures $(u, v)$ are linearly interpolated in 2D screen space rather than divided by depth $W$ per pixel. At distance, this linear approximation looks acceptable. At point-blank range, large depth ratios across triangles ($Z_{\text{far}} / Z_{\text{near}} \gg 1$) cause textures to buckle and bend diagonally along triangle dividing edges.
  2. **GTE Hardware Divider Saturation**: The PS1 GTE hardware divide saturates when view depth $SZ < H/2$ (~120 GTE units, or ~3 cm from the camera), freezing vertex projection scaling and causing geometry to shear.
  3. **No 3D Near-Plane Clipping**: Original hardware does not clip polygons in homogeneous 3D coordinates against a near plane; straddling triangles distort toward screen margins.
- **Why First-Person Mode Exposes It**:
  - In vanilla Silent Hill (3rd-person fixed cameras), the camera sat 2.5 meters away from Harry and walls, masking these hardware limitations.
  - In First-Person Mode, the camera is positioned directly inside Harry's head ($Z_{\text{offset}} = +919$), bringing the viewpoint within centimeters of props, poles, and doorframes.
- **PGXP Solution (Precision Geometry Transform Pipeline eXtended)**:
  - Enabled via `use_pgxp = 1` in `config.cfg` and accessible live in the in-game Quick Options Graphics page (`s_pageGfx1`).
  - **Perspective-Correct Texture Mapping**: Vertex shaders receive true view depth $W$, enabling the GPU to perform full $1/W$ perspective-correct interpolation and eliminating diagonal texture shearing.
  - **Floating-Point Subpixel Precision**: Bypasses 16-bit integer pixel truncation, eliminating vertex swimming and jitter.
  - **Sutherland–Hodgman Near-Plane Clipping**: View-space clipper (`PgxpNearClipEmit`) dynamically clips triangles crossing the camera near plane ($Z_{\text{near}} = 16.0$) before projection, preventing polygon tearing at point-blank range.

### Quick Options Modernization: Clickable Tabs & Visual Graphical Sliders
- **Dual-Row Clickable Tab Bar**:
  - Replaced the bottom keybind navigation row (`[Q] Previous / Next [E]`) with a top-mounted 10-tab navigation system (`s_tabs[10]`).
  - Arranged in 2 neat rows of 5 columns across the header (`tabColW = (tabBarR - tabBarL) / 5.0f`):
    - Row 1: **Graphics**, **Lighting**, **Camera**, **Controls**, **Audio**
    - Row 2: **HUD**, **Cheats**, **Actions**, **Debug**, **Dbg Acts**
  - Active tab rendered with dark burgundy highlight (`0.52f, 0.16f, 0.12f`) and radiant gold underline indicator (`0.95f, 0.78f, 0.35f`), plus hover highlights and instant mouse click-to-switch.
  - Full keyboard & gamepad tab cycling supported via <kbd>Tab</kbd> / <kbd>Shift+Tab</kbd>, <kbd>PageDown</kbd> / <kbd>PageUp</kbd>, and gamepad shoulder triggers.
  - Dedicated **[X] Close Button** at the top right of the panel title bar.
- **Visual Graphical Sliders**:
  - Replaced raw numeric text readouts with interactive, analog-styled visual sliders for all scalar options (`fog_strength`, `flashlight_intensity`, `flashlight_size`, `fmv_volume`, `mouse_sensitivity`, `controller_sensitivity`, `fps_fov`, `tps_fov`, `ots_fov`, `minimap_scale`, `minimap_opacity`, `crosshair_size`, `text_size`, BGM/SFX volumes, dream blur, CRT trim, view scaling, camera zooms, and head/aim offsets).
  - Composed of:
    - **Recessed Groove Track**: Dark beveled channel centered along the row.
    - **Progress Fill Bar**: Warm amber fill reflecting the current value's normalized percentage $[0.0, 1.0]$.
    - **Draggable Thumb Knob**: Highlighted rectangular handle indicating exact position.
    - **Live Numeric Readout**: Right-aligned formatted text showing exact scalar values.
  - **Full Mouse Click & Continuous Dragging**:
    - Clicking anywhere on a slider track jumps directly to that value.
    - Holding left mouse button tracks the cursor continuously across the screen (`s_sliderDragRow`), providing silky-smooth live tuning even when the cursor drifts vertically outside the row.
    - Left/Right arrow keys and mouse wheel continue to step sliders by their discrete increment (`fstep`).

### Keybind Menu Streamlining & Modern Out-of-the-Box Defaults
- **Simplified WASD Movement Rows**:
  - Removed obsolete "Turn Left" and "Turn Right" rows from the controls panel.
  - Moved "Sidestep Left" (`key_l1` / `pad_l1`) and "Sidestep Right" (`key_r1` / `pad_r1`) directly into the directional block.
  - Cleanly renamed the 4 movement binds to:
    - **Up** (`W` / stick)
    - **Down** (`S` / stick)
    - **Left** (`A` / `L1`)
    - **Right** (`D` / `R1`)
- **Pruned Unneeded Action Rows**:
  - Completely removed the 4 legacy / unneeded action rows from the keybind panel:
    - **Quick Turn**
    - **Rear Look**
    - **Change Camera**
    - **Swap Shoulder**
- **Modern Defaults For All Users**:
  - Established the player's active configuration as the permanent built-in default in `s_PcConfig g_PcConfig` and `PcConfig_Defaults()`:
    - **Display**: Borderless windowed fullscreen at native monitor resolution (`width = 0`, `height = 0`, `fullscreen = 2`).
    - **Flow**: Skip intros directly to opening movie before start menu (`skip_intros = 1`).
    - **Visuals**: PGXP subpixel precision and perspective-correct texture mapping ON (`use_pgxp = 1`), Integer-Scaled FMVs ON (`integer_scaled_video = 1`).
    - **Camera & Look**: First-Person Camera default (`control_style = fps`), FOV 88.10 (`fps_fov = 88.10`), Mouse Sensitivity 0.30 (`mouse_sensitivity = 0.300`).
    - **Keybindings**: WASD movement with A/D strafe, Mouse 1 Fire, Mouse 2 Aim, `Left Shift` Run, `Z` Flashlight, `CapsLock` Map, `Tab` Inventory, `Return` Pause, `E` Secondary Action, `Q` Cycle Weapons, `X` Quick Heal.
  - Resetting to defaults in-game or starting without a prior configuration restores these exact modern settings.

### First-Person Aiming Viewmodel, Impact Effects & Mechanical Gunplay
- **First-Person Aiming Viewmodel & Hand Gripping**:
  - Held firearm models (`WorldGfx_HeldItemDraw`) and Harry's right hand (`10RHAND2` bone in `func_80045534`) are dynamically brought up into camera view when holding Aim (Mouse 2) or while tuning in the options/debug menus.
  - Handgun muzzle flash and smoke puffs are transformed relative to the viewmodel space (`Pc_GetFpsGunWorldMatrix`), ensuring synchronized effects.
  - Position is fully configurable via Gun X (`fps_gun_x`), Gun Y (`fps_gun_y`), and Gun Z (`fps_gun_z`) sliders in Options -> Camera/View, and directly accessible via the F8 Pause/Debug Menu -> `GUN POSITION (FPS)`.
- **Pure Mechanical Gunplay (No Auto-Aim, Exact Screen Center)**:
  - Auto-target scanning, enemy lock-on, and body auto-turning are disabled in first-person mode (`targetNpcIdx = NO_VALUE`, `g_Player_TargetNpcIdx = NO_VALUE`).
  - Bullet scatter is eliminated for first-person player firearm shots (`sp48 = 0`), guaranteeing hits travel directly through the screen center where the player aims.
  - No intrusive dot crosshairs are drawn (`crosshair = 0`), preserving complete visual immersion while rewarding player precision.
- **Mirrored Bullet Impact Smoke Puff**:
  - Handgun smoke particles (type 20) spawn at bullet impact points on world geometry.
  - UV coordinates are mirrored horizontally (`field_B |= 0x80`), and particle velocity vectors are oriented back towards the player.
- **50% Texture Darkening Impact Decal with 5s Fade**:
  - Bullet impacts place a localized 4-pixel (~3.6cm) darkening decal at the hit coordinates.
  - Decal uses PSX semi-transparent black blending (`0.5 * Back`) to darken underlying textures by ~50% without flattening texture detail.
  - Fades smoothly back to normal and expires after 5.0 seconds.

### SH-FPS High-Definition Texture Pack Integration
- **Isolated HD Workspace**: [`SH-FPS/`](file:///R:/AI%20Coding/Jank%20Mods/Silent%20Hill/SH-FPS/) is a dedicated workspace containing the native PC port with the complete 11,019-texture high-definition pack active.
- **DuckStation Format Ingestion**:
  - The native engine's `tex_pack.c` parses standard DuckStation VRAM replacement hashes (`texupload-*`), organizing 11,017 valid texture entries into sub-image composited GL textures up to 4096x4096.
  - Pack is located at `SH-FPS/gamedata/texturemods/SH-FPS/` and ranked #1 in `loadorder.txt`.
- **Memory & Cache Calibration**:
  - `texpack_cache_mb = 2048` (2 GB host RAM cache) prevents stutter during level/chunk transitions.
  - `texpack_budget_mb = 6144` (VRAM ceiling auto-calibrated to 45% of available GPU VRAM).
  - `texpack_worker = 1` offloads decompression and compositing onto background threads.
- **Dedicated Launchers**:
  - Run [`Play Silent Hill (SH-FPS).cmd`](file:///R:/AI%20Coding/Jank%20Mods/Silent%20Hill/Play%20Silent%20Hill%20%28SH-FPS%29.cmd), `.bat`, or `.desktop` from the game root.
  - Launches with 100% User Data containment into `SH-FPS/User Data/`.

---

## 7. Compiling from Source

To compile `SilentHillPC.exe` and all map DLLs from source:

1. **Toolchain Requirement**:
   - MSYS2 with MinGW-w64 toolchain:
     ```bash
     pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-SDL2 mingw-w64-x86_64-openal
     ```
2. **Automated Build**:
   - Run [`utilities\build-pc-native.cmd`](file:///R:/AI%20Coding/Jank%20Mods/Silent%20Hill/utilities/build-pc-native.cmd) or [`build.bat`](file:///R:/AI%20Coding/Jank%20Mods/Silent%20Hill/build.bat).
   - The script automatically compiles `SilentHillPC.exe` and `maps/*.dll` and deploys them to `modded game/` and `mods/`.


