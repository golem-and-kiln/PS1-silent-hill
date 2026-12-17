<div align="center">
  <h1>Silent Hill (PS1)</h1>
  <h3>Kiln Decomp &amp; Golem PC Port</h3>
  <p>Vibe coded &amp; customized by <a href="https://github.com/sheeshfr"><b>SheeshFr</b></a></p>
  <p><a href="https://github.com/Golem-and-Kiln/golem"><b>Play it via Golem NOW!</b></a></p>
</div>

---

**`sh1ps1`** separates the PlayStation 1 decompilation base from the native PC port and custom modifications for **Silent Hill** (PS1).

| Folder | Purpose |
|---|---|
| **[`Kiln Decomp/`](Kiln%20Decomp/)** | Underlying PlayStation 1 C decompilation sources and headers (`src/`, `include/`, `docs/`) required by CMake (`DECOMP_DIR`), kept separate from PC port code. |
| **[`Golem PC Port/`](Golem%20PC%20Port/)** | Native C/C++ PC port source (`src/`, `include/`, `PsyCross/`, `launcher/`, `localization/`, `CMakeLists.txt`, `build.bat`, `build.sh`) and custom gameplay/UX enhancements for **Golem**. |

## Upstream Attribution

- **PS1 Decompilation &amp; PC Port Base:** Built upon **[SlickAmogus/silent-hill-decomp](https://github.com/SlickAmogus/silent-hill-decomp)**.
- **Graphics / PSX HAL:** Built with **PsyCross**.

## Building Locally (Windows &mdash; MSYS2 MinGW64 + Ninja)

`cmd
cd "Golem PC Port"
build.bat
`

## Legal & Clean-Room Notice

This repository contains **no copyrighted game assets, retail disc images (`.bin`/`.cue`), or PS1 BIOS files**. Supply your own legally dumped copy locally to build or play.