# Silent Hill (PlayStation 1) — Can & Can't Dos (Modding Boundaries Guide)

This guide provides a comprehensive breakdown of what is technically possible and impossible when modding *Silent Hill* on the PlayStation 1, categorized using our standard traffic-light system.

---

## 🟢 GREEN LIGHT: What We Can Easily Do (100% Full Control)

With the human-reversed C decompilation project (`silent-hill-decomp`), we have direct source-level control over gameplay mechanics, character physics, weapon stats, stage logic, and asset substitution.

### 1. Player Physics & Controls
- **Movement Speeds**: Modify walking, jogging, sprinting, and backward stepping speeds in `src/bodyprog/player_control.c`.
- **Stamina & Exhaustion**: Remove Harry's panting/exhaustion mechanic, reduce recovery time, or scale sprint duration.
- **Turn Rates**: Increase turning sensitivity to make movement feel more fluid and responsive than retail 1999 tank controls.
- **Flashlight & Radio**: Adjust flashlight battery lifetime (unlimited by default) and radio static sensitivity/trigger distance.

### 2. Weapons & Combat Balancing
- **Damage & Lethality**: Adjust damage values for all firearms (Handgun, Shotgun, Hunting Rifle) and melee weapons (Kitchen Knife, Steel Pipe, Emergency Axe, Hammer, Chainsaw, Rock Drill, Hyper Blaster, Katana) in `src/bodyprog/bodyprog_combat_8008A058.c`.
- **Ammunition & Clip Sizes**: Alter magazine capacities, reload frame delays, and ammunition reserve limits.
- **Weapon Recoil & Knockback**: Increase firearm knockback to send enemies tumbling backward, or remove weapon recoil entirely.
- **Fire Rates**: Remove firing delay locks to make firearms fully automatic.

### 3. Monster Attributes & Boss Fights
- **Monster HP & Aggression**: Edit health pools, attack frequency, and movement speeds for all enemies: Air Screamers (Pterodactyls), Mumblers (Claw Monsters), Rompers, Groaners (Dogs), Larval Stalkers (Shadow Babies), Worm Heads, Creeper bugs, and Bloodsuckers.
- **Boss Balancing**: Modify phase transitions, projectile counts, and vulnerability windows for Split Head (Lizard Boss), Twinfeeler (Grub), Floatstinger (Moth), Cybil Bennett, and Incubus/Incubator.

### 4. Textures, Art & UI Overhauls
- **Character Reskins**: Replace `.TIM` textures in `CHARA/` for Harry Mason, Cybil, Cheryl, Dahlia, Lisa Garland, Dr. Kaufmann, and all monsters.
- **Level Art**: Replace wall, floor, rust, grime, and blood textures in `BG/`.
- **UI & HUD**: Customize inventory backdrops, item examination models (`ITEM/*.TMD`), status icons, and font typography.

### 5. Stage Progression, Puzzles & Cutscenes
- **Puzzle Solutions**: Reconfigure the Piano puzzle (Midwich Elementary), Zodiac puzzle, Astrological signs, Grim Reaper plates, and Nowhere clock puzzles directly in the map overlay source files (`src/maps/`).
- **Item Locations & Spawns**: Move key items (Flauros, Aglaophotis, keys, chemical bottles), health drinks, and ammo boxes.

---

## 🟡 YELLOW LIGHT: Doable, But Requires Complex / Low-Level Work

These areas involve delicate binary offsets, GTE coprocessor math, or PlayStation hardware memory boundaries:

### 1. Twin-Stick Modern Analog Controls
- **The Challenge**: Retail Silent Hill maps direction to D-pad / left stick and camera to shoulder buttons.
- **What We Can Do**: We can rewrite input polling in `libkpad.c` and `player_control.c` to map camera panning to the right analog stick (DualShock analog mode) and movement to camera-relative angles.

### 2. 60 FPS Timestep Decoupling
- **The Challenge**: The game engine relies on a variable timestep targeting 30 FPS (`TICKS_PER_SECOND 60`, with delta calculations in `game.h`).
- **What We Can Do**: We can adjust the main engine tick scheduler in `src/bodyprog/` to run at a consistent 60 FPS, but animations and physics delta times must be scaled to avoid double-speed game physics.

### 3. Volumetric Fog & Draw Distance Scaling
- **The Challenge**: The dense fog masks the PlayStation 1's limited geometry fillrate. Pushing back the fog plane increases on-screen polygon counts.
- **What We Can Do**: We can adjust GTE vertex lighting attenuation parameters and depth-cueing registers in `src/bodyprog/gfx/` to push back fog, though running on original hardware may introduce frame drops if too many polygons are drawn.

### 4. Memory Overlay Budget (Shiftability)
- **The Challenge**: Each of the 43 map overlays has a fixed address window in RAM (`0x800C0000`).
- **What We Can Do**: Adding extensive custom code or massive arrays can overflow the overlay's allocated memory buffer. Code additions must be kept lean or allocated in the dynamic heap.

---

## 🔴 RED LIGHT: What We Can't Do (Hard Boundaries)

These modifications are fundamentally impractical or impossible within the architectural boundaries of the PlayStation 1 hardware:

### 1. Online Multiplayer & Co-Op
- **The Boundary**: *Silent Hill* is built exclusively as a single-player survival horror experience. There is no network stack, serial link cable netcode, or client/server synchronization.
- **Why It's Impossible**: Architecting real-time co-op synchronization into a 1999 PS1 game with 2 MB of RAM is outside the scope of ROM/disc modding.

### 2. Modern Ultra-High-Polygon 3D Meshes
- **The Boundary**: The PS1 GPU has no hardware z-buffer (relying on GTE Ordering Tables) and only 1 MB of VRAM.
- **Why It's Impossible**: Models exceeding several hundred vertices will overflow ordering tables, cause severe polygon flickering, affine texture warping, and crash the console. All replacement 3D assets must adhere to PS1 polygon budgets.

### 3. Dynamic Real-Time Per-Pixel Lighting & Shadows
- **The Boundary**: The PlayStation 1 GPU is a fixed-function hardware rasterizer without programmable vertex or pixel shaders.
- **Why It's Impossible**: Modern dynamic shadow maps, normal mapping, and PBR shaders cannot run on the PS1 hardware. All lighting is calculated per-vertex using the GTE.

---

## Quick-Reference Feasibility Summary

| Feature / Modding Area | Feasibility | Implementation Vector |
| :--- | :--- | :--- |
| **Player Movement & Stamina** | 🟢 **Very Easy** | Edit player speeds in `src/bodyprog/player_control.c` |
| **Weapon Stats & Damage** | 🟢 **Very Easy** | Edit weapon tables in `src/bodyprog/bodyprog_combat_8008A058.c` |
| **Monster HP & Aggression** | 🟢 **Very Easy** | Adjust enemy structs in `src/bodyprog/` and `src/maps/` |
| **Texture & UI Replacement** | 🟢 **Easy** | Swap `.TIM` textures in `CHARA/`, `BG/`, and `ITEM/` |
| **Puzzle & Key Item Relocation** | 🟢 **Easy** | Edit event triggers across 43 map overlays in `src/maps/` |
| **Twin-Stick Modern Controls** | 🟡 **Moderate** | Rewrite DualShock analog input in `libkpad` / `player_control` |
| **60 FPS Physics Decoupling** | 🟡 **Complex** | Scale delta times in `game.h` and main tick loop |
| **Fog Clipping Distance** | 🟡 **Moderate** | Patch GTE depth-cueing registers in `src/bodyprog/gfx/` |
| **Overlay Code Expansion** | 🟡 **Moderate** | Keep custom code within the 512 KB overlay budget |
| **Modern High-Poly 3D Meshes** | 🔴 **Impractical** | Constrained by PS1 GTE Ordering Tables and 1 MB VRAM |
| **Online Multiplayer / Co-Op** | 🔴 **Impossible** | Engine lacks networking protocols and netcode architecture |
