<div align="center">
  <h1>Silent Hill (PS1) — Golem Project</h1>
  <p>Vibe coded &amp; customized by <a href="https://github.com/sheeshfr"><b>SheeshFr</b></a></p>
</div>

---

**`sh1ps1-golem`** is the private Golem repository for **Silent Hill** (PS1 / SLUS-00707), housing the native PC port source tree (`pc_port/` + `PsyCross`), underlying decompilation C/header sources (`src/`, `include/`), and custom SheeshFr / Golem gameplay, HUD, and input enhancements for **Golem Play**.

## Upstream Attribution

Instead of linking this private repository as a formal GitHub fork, upstream credit is documented explicitly here:

- **Silent Hill Native PC Port:** Built upon the work of **SlickAmogus / Chris Hardin** and the Silent Hill PC Port contributors ([sh1pc.com](https://sh1pc.com/), [`SlickAmogus/silent-hill-decomp`](https://github.com/SlickAmogus/silent-hill-decomp), and [`SlickAmogus/PsyCross`](https://github.com/SlickAmogus/PsyCross)).
- **Matching PS1 Decompilation:** Built on the **[silent-hill-decomp](https://github.com/shdecompilations/silent-hill-decomp)** project and its contributors.

## Custom SheeshFr / Golem Additions Included

On top of the upstream native PC port, this workspace includes custom gameplay, HUD, and control modifications authored under `pc_port/src/` and the interleaved engine sources:

- **Diegetic 4-Slot Quick Slots** (`pc_port/src/pc_quick_slots.c`) — KF4-inspired keys `1`–`4` weapon/healing slot bar with auto-reconciliation and auto-population.
- **Alchemilla Hospital CRT ECG HUD** (`pc_port/src/pc_health_hud.c`) — diegetic top-right vital-signs indicator with live PQRST waveform sweep.
- **Combat, Crosshair & Control Style** (`pc_port/src/pc_combat.c`, `pc_port/src/pc_crosshair.c`, `pc_port/src/control_style.c`).
- **Mouse Inventory, Quick Options, Bind Panel & Debug Menu** (`pc_port/src/pc_inventory_mouse.c`, `pc_port/src/pc_quick_options.c`, `pc_port/src/pc_bind_panel.c`, `pc_port/src/pc_debug_menu.c`).
- **Hi-Res Texture Override & Engine Tweaks** (`pc_port/src/hires_override.c` and corresponding `src/` / `PsyCross/` adjustments).

## Repository Layout

- `pc_port/` — Native C/C++ PC port source (`src/`, `include/`, `PsyCross/`, `launcher/`, `localization/`, `build_gen/`, `assets/`, `CMakeLists.txt`, `build.bat`, `build.sh`).
- `src/`, `include/` — Underlying PlayStation decompilation C sources and headers required by CMake (`DECOMP_DIR`).
- `docs/porting_docs/` — Native PC port and high-FPS porting architecture notes.
- `golem_catalog.json` / `.golem-published.json` — Golem Build & Golem Play catalog metadata.

## Building Locally (Windows — MSYS2 MinGW64 + Ninja)

1. Install [MSYS2](https://www.msys2.org/) and install packages in an **MSYS2 MinGW x64** shell:
   ```bash
   pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-SDL2 mingw-w64-x86_64-openal mingw-w64-x86_64-libjpeg-turbo
   ```
2. Supply your own legally dumped retail US disc image (`Silent Hill (USA).bin` + `.cue`) in `pc_port/build/gamedata/`.
3. Build from `pc_port/` via `build.bat` (or `cmake .. -G Ninja -DSH_BUILD_MAP_DLLS=ON && cmake --build .`).

## Legal & Clean-Room Notice

- **PC Port & `SH_PC_PORT` Additions (`pc_port/`):** Licensed under the **GNU General Public License v3.0 or later** — see [`LICENSE`](LICENSE) and [`COPYRIGHT.md`](COPYRIGHT.md).
- **Decompilation (`src/`, `include/`):** No copyright claimed or license granted over Konami's original Silent Hill game code; see [`COPYRIGHT.md`](COPYRIGHT.md) §2 for full attribution to `silent-hill-decomp`.
- **No Retail Game Data:** This repository contains **zero** copyrighted retail disc images, `.bin`/`.cue` dumps, XA/STR streams, or compiled executables. Supply your own legally dumped copy of **Silent Hill (USA)** (`SLUS-00707`) to play.
