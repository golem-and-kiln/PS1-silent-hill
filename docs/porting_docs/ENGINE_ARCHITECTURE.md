# Silent Hill (PlayStation 1) Architecture & Engine Codebase Map

## Executive Summary & Historical Significance

Released in 1999 by **Konami Computer Entertainment Tokyo (KCET)** under the creative direction of **Team Silent**, *Silent Hill* redefined the psychological horror and survival genres. While contemporary survival horror titles like *Resident Evil* relied on static pre-rendered 2D backgrounds with fixed cinematic camera angles, *Silent Hill* executed a fully real-time 3D rendered world on the hardware-constrained Sony PlayStation.

To achieve this on a console with only **2 MB of main RAM** and **1 MB of VRAM**, Team Silent designed one of the most sophisticated dynamic memory paging and overlay architectures of the 32-bit era:
- Fully dynamic real-time 3D camera tracking with cinematic pan, tilt, and follow behaviors.
- Volumetric fog and localized flashlight rendering created via GPU vertex lighting attenuation and hardware depth-fading.
- Seamless dual-world paradigm: dynamic sector transitions between the foggy Town of Silent Hill and the blood-soaked, rusted "Otherworld".
- Monolithic archive container architecture (`SILENT.` and `HILL.`) driven by an internal executable sector dispatch table.
- A 49-overlay binary ecosystem that swaps game systems, screen interfaces, and 43 distinct stage logic modules dynamically into memory.

```mermaid
flowchart TD
    CD["PlayStation CD-ROM (SLUS-00707)"] --> Exe["SLUS_007.07 (Main Executable @ 0x80010000)"]
    CD --> SilentDat["SILENT. (Data & Overlays Container)"]
    CD --> HillDat["HILL. (XA Audio & FMV Video Container)"]

    Exe --> FileTable["File Dispatch Table (filetable.c.USA.inc)"]
    Exe --> MemHandler["Memory & Overlay Coordinator"]
    Exe --> PsyQ["Psy-Q SDK 4.4.0 Kernel (GTE, GPU, SPU, CD-ROM)"]

    MemHandler --> Bodyprog["BODYPROG.BIN (Core Engine @ 0x80024000)"]
    MemHandler --> ScreenOvl["Screen Overlays (B_KONAMI, STREAM, SAVELOAD, OPTION)"]
    MemHandler --> MapOvl["43 Map Stage Overlays (MAP0_S00 - MAP7_S03 @ 0x800C0000)"]

    Bodyprog --> PlayerSys["Player & Movement System (player_control.c)"]
    Bodyprog --> CombatSys["Combat & Ballistics (bodyprog_combat_8008A058.c)"]
    Bodyprog --> CamSys["Real-Time 3D Camera Subsystem (view/)"]
    Bodyprog --> SoundSys["Konami Sound Subsystem (libsd, libsmf, sound/)"]
    Bodyprog --> WorldSys["Collision & World Streaming (world/, collision/)"]

    MapOvl --> Cutscenes["Cutscene Choreography & Event Triggers"]
    MapOvl --> MonsterAI["Area Monster Spawners & Boss AI Logic"]
    MapOvl --> Puzzles["Stage Puzzle Logic & Inventory Checks"]
```

---

## 1. PlayStation Hardware Constraints & Memory Map

The Sony PlayStation (PS1 / PSX) architecture centers around tightly partitioned memory buses:
- **Main CPU**: MIPS R3000A-compatible 32-bit RISC core (LSI CoreWare CW33300) clocked at 33.8688 MHz with a 4 KB instruction cache and 1 KB scratchpad SRAM.
- **Coprocessor 2 (GTE - Geometry Transformation Engine)**: Hardware vector and matrix coprocessor capable of 1.5 million perspective-transformed polygons per second. Handles 3D world coordinates, camera projections, and lighting normals.
- **GPU (Graphics Processing Unit)**: 32-bit rasterizer clocked at 53.2224 MHz with 1 MB of dedicated dual-port VRAM. Handles 2D/3D polygon rendering, flat/Gouraud shading, texture mapping, and 16-bit / 24-bit color framebuffers.
- **SPU (Sound Processing Unit)**: 24 hardware ADPCM voices with 512 KB sound RAM, hardware reverb, and pitch modulation.
- **Main RAM**: Exactly **2048 KB (2 MB)** unified system memory (`0x80000000` to `0x801FFFFF`).

### Silent Hill Memory Allocation Table

| Address Range | Allocation Size | System Component | Functionality |
| :--- | :--- | :--- | :--- |
| `0x80000000` - `0x8000FFFF` | 64 KB | Kernel & Bios Reserved | Hardware interrupt vectors, DMA controller registers, scratchpad. |
| `0x80010000` - `0x80023FFF` | ~80 KB | `SLUS_007.07` | Resident root executable, filesystem dispatcher, BIOS callbacks. |
| `0x80024000` - `0x800BFFFF` | ~624 KB | `BODYPROG.BIN` | Core engine: player physics, combat, collision, camera, sound driver. |
| `0x800C0000` - `0x8013FFFF` | ~512 KB | Active Stage Overlay | Swapped per area (`MAPx_Syy.BIN` or Screen overlay like `SAVELOAD.BIN`). |
| `0x80140000` - `0x801DFFFF` | ~640 KB | Dynamic Geometry & Texture Heap | 3D character models (`.ILM`), animation buffers (`.ANM`), level meshes (`.IPD`). |
| `0x801E0000` - `0x801FFFFF` | ~128 KB | Ordering Tables & Stacks | GPU ordering table (OT), packet primitives, C call stack. |

---

## 2. Dynamic Overlay Architecture

Because the full gameplay logic and 43 game environments could never fit in 2 MB of RAM, the game relies on dynamic binary overlays compiled against fixed memory addresses:

### 1. Root Memory Handler (`SLUS_007.07`)
Remains permanently resident in memory at `0x80010000`. It initializes the Psy-Q SDK, manages CD-ROM reads, checks memory cards, and dispatches execution to `BODYPROG.BIN` or screen overlays.

### 2. Core Gameplay Engine (`1ST/BODYPROG.BIN`)
Encrypted on disc with a sector XOR mask and loaded into RAM at `0x80024000`. It hosts:
- **`player_control.c`**: Harry Mason's tank controls, analog movement, strafing, flashlight orientation, posture, weapon aiming, health states, and exhaustion.
- **`bodyprog_combat_8008A058.c`**: Hit detection, projectile trajectories (Handgun, Shotgun, Hunting Rifle), melee collision (Kitchen Knife, Steel Pipe, Hammer, Axe, Chainsaw, Rock Drill), and damage calculations.
- **`view/`**: Dynamic camera system calculating camera positioning, obstacle occlusion checks, smooth pan/tilt interpolation, and perspective field of view.
- **`libsd` / `sound/`**: Sound driver communicating with the SPU for directional 3D audio, radio static proximity volume, and ambient monster cues.

### 3. Screen Overlays (`VIN/` and `1ST/`)
Independent binaries executed for discrete non-gameplay states:
- `B_KONAMI.BIN`: Boot sequence and animated Konami logo.
- `STREAM.BIN`: Full Motion Video (FMV) streaming and MDEC decompression pipeline.
- `SAVELOAD.BIN`: PlayStation Memory Card manager and savefile serialization.
- `STF_ROLL.BIN`: Ending credits display and ranking calculations.
- `OPTION.BIN`: Game configuration (control schemes, screen centering, sound mode, extra options).

### 4. 43 Map Stage Overlays (`VIN/MAPx_Syy.BIN`)
Every room, street corridor, and boss arena in the game is an independent compiled MIPS binary:
- **`MAP0_S00` - `MAP0_S02`**: Old Silent Hill intro alleyway, Cafe 5to2, bonus areas.
- **`MAP1_S00` - `MAP1_S06`**: Midwich Elementary School (Normal, Otherworld, Courtyard, Roof, Split Head boss).
- **`MAP2_S00` - `MAP2_S04`**: Old Silent Hill streets, Balkan Church, Central Silent Hill, Police Station.
- **`MAP3_S00` - `MAP3_S06`**: Alchemilla Hospital (Normal, Otherworld, Director's Office, Examination Room).
- **`MAP4_S00` - `MAP4_S06`**: Green Lion Antique Shop, Silent Hill Town Center, Floatstinger boss.
- **`MAP5_S00` - `MAP5_S03`**: Sewers, Silent Hill Resort Area, Annie's Bar, Indian Runner, Norman's Motel.
- **`MAP6_S00` - `MAP6_S05`**: Otherworld Resort Area, Lakeside Pier, Lighthouse, Cybil Bennett boss encounter.
- **`MAP7_S00` - `MAP7_S03`**: Nowhere (Hospital memory rooms, Dahlia confrontation, Incubus/Incubator final boss).

---

## 3. Disc Container Architecture (`SILENT.` & `HILL.`)

Rather than maintaining thousands of loose files across the ISO9660 filesystem (which would cause severe CD seek latency on 2x CD-ROM drives), Team Silent packed the entire game into two monolithic sector streams:

### 1. `SILENT.` Container
Contains all game programs, 3D meshes, textures, animations, and soundbanks. It has **no embedded archive header or table of contents**. Instead, the sector starting address (LBA) and byte length of every file are compiled directly into the root executable inside `src/main/filetable.c.USA.inc`.

```
SILENT. Structure:
├── 1ST/    -> B_KONAMI.BIN, BODYPROG.BIN (Encrypted with XOR byte stream)
├── ANIM/   -> .ANM (Character animations) & .DMS (Cutscene camera keyframes)
├── BG/     -> .TIM (Level textures) & .IPD (Interior static room geometry)
├── CHARA/  -> .TIM (Character textures) & .ILM (Skeletal 3D character models)
├── ITEM/   -> .TIM, .TMD, .PLM (Item screen 3D models and inventory icons)
├── MISC/   -> .DAT (Demo playback recording buffers)
├── SND/    -> .KDT (Konami tracker MIDI sequences) & .VAB (SPU soundbanks)
├── TEST/   -> Internal development prototypes and leftover test assets
├── TIM/    -> Full-screen 2D UI backdrops and map textures
└── VIN/    -> Screen overlays & 43 compiled map stage overlays (.BIN)
```

### 2. `HILL.` Container
Dedicated to streaming multimedia:
- **CD-XA Audio**: High-fidelity streaming background music and atmospheric audio.
- **MDEC Video Streams**: Full Motion Video cutscenes interleaved across CD sectors.

---

## 4. Decompilation Pipeline & Build Engineering

The `silent-hill-decomp` project targets a byte-for-byte matching build using:
- **Compilers**: Original Sony PlayStation Psy-Q GCC releases:
  - GCC 2.8.1 PSX (`tools/gcc-2.8.1-psx/cc1`) with `-O2 -G0` (overlays) and `-G8` (main executable).
  - GCC 2.7.2 CDK (`tools/gcc-2.7.2-cdk/cc1`) for specific library routines.
- **Assembly Postprocessor**: `maspsx.py` translates GCC MIPS assembly output to match the precise register allocation, branch delay slot filling, and symbol alignment of the original 1999 Psy-Q toolchain.
- **Linker & Stripping**: GNU binutils for MIPS (`mips-linux-gnu-ld` / Windows binutils in `tools/win-build/`).
- **Postbuild Encryption**: `tools/postbuild.py` applies the retail XOR encryption mask to `BODYPROG.BIN` and `B_KONAMI.BIN`.
- **Disc Re-Authoring**:
  - `tools/silentassets/insertovl.py` updates sector allocations in `filetable.c.inc` and injects recompiled binaries into `SILENT.`.
  - `mkpsxiso` builds a complete, bootable `.bin`/`.cue` image based on `rebuild.xml`.
