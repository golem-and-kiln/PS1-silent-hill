<div align="center">
  <h1>Silent Hill (PS1)</h1>
  <h3>Golem PC Port</h3>
  <p>Modded &amp; customized by <a href="https://github.com/sheeshfr"><b>SheeshFr</b></a></p>
  <p><a href="https://github.com/Golem-and-Kiln/golem"><img src="https://raw.githubusercontent.com/Golem-and-Kiln/golem/main/src/Assets/golem-logo.png" alt="Golem Logo" width="80" /></a></p>
  <p><a href="https://github.com/Golem-and-Kiln/golem"><b>Play it via Golem NOW!</b></a></p>
</div>

---

> **Fork & Upstream Note:** Unlike other repositories in this organization, this repository does **not** include a **Kiln Decomp**. Instead, **`Golem PC Port/`** is a modded fork built on top of the existing **[shdecompilations/silent-hill-decomp](https://github.com/shdecompilations/silent-hill-decomp)** matching PS1 decompilation and **[SlickAmogus/silent-hill-decomp](https://github.com/SlickAmogus/silent-hill-decomp)** native PC port ([sh1pc.com](https://sh1pc.com/)). For the vanilla decompilation or the upstream PC port itself, please visit those upstream repositories directly.

## Upstream Attribution

- **Silent Hill Native PC Port:** Built upon the work of **SlickAmogus / Chris Hardin** and the Silent Hill PC Port contributors ([sh1pc.com](https://sh1pc.com/), **[SlickAmogus/silent-hill-decomp](https://github.com/SlickAmogus/silent-hill-decomp)**, and **[SlickAmogus/PsyCross](https://github.com/SlickAmogus/PsyCross)**).
- **Matching PS1 Decompilation:** Built on **[shdecompilations/silent-hill-decomp](https://github.com/shdecompilations/silent-hill-decomp)** and its contributors.

## Custom SheeshFr Additions Included (`Golem PC Port/`)

On top of the upstream native PC port, this fork includes custom gameplay, HUD, and control modifications under `Golem PC Port/src/`:

- **Diegetic 4-Slot Quick Slots** (`Golem PC Port/src/pc_quick_slots.c`) — KF4-inspired keys `1`–`4` weapon/healing slot bar with auto-reconciliation and auto-population.
- **Alchemilla Hospital CRT ECG HUD** (`Golem PC Port/src/pc_health_hud.c`) — diegetic top-right vital-signs indicator with live PQRST waveform sweep.
- **Combat, Crosshair & Control Style** (`Golem PC Port/src/pc_combat.c`, `Golem PC Port/src/pc_crosshair.c`, `Golem PC Port/src/control_style.c`).
- **Mouse Inventory, Quick Options, Bind Panel & Debug Menu** (`Golem PC Port/src/pc_inventory_mouse.c`, `Golem PC Port/src/pc_quick_options.c`, `Golem PC Port/src/pc_bind_panel.c`, `Golem PC Port/src/pc_debug_menu.c`).
- **Hi-Res Texture Override & Engine Tweaks** (`Golem PC Port/src/hires_override.c` and `PsyCross/` adjustments).

## Building Locally (Windows — MSYS2 MinGW64 + Ninja)

1. Clone the upstream decompilation alongside `Golem PC Port/` (or pass `-DDECOMP_DIR=/path/to/silent-hill-decomp`):
   ```bash
   git clone https://github.com/SlickAmogus/silent-hill-decomp.git silent-hill-decomp
   ```
2. Run `Golem PC Port/build.bat` inside an MSYS2 MinGW x64 environment with your legally dumped copy of **Silent Hill (USA)** (`SLUS-00707`).

## Legal & Clean-Room Notice

- **PC Port & `SH_PC_PORT` Additions (`Golem PC Port/`):** Licensed under the **GNU General Public License v3.0 or later** — see [`LICENSE`](LICENSE) and [`COPYRIGHT.md`](COPYRIGHT.md).
- **Upstream Decompilation:** No copyright claimed or license granted over Konami's original Silent Hill game code; see [`COPYRIGHT.md`](COPYRIGHT.md) §2 for full attribution to `silent-hill-decomp`.
- **No Retail Game Data:** This repository contains **no copyrighted game assets, retail disc images (`.bin`/`.cue`), or PS1 BIOS files**. Supply your own legally dumped copy locally to build or play.
