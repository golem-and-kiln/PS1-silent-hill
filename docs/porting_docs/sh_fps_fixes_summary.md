# Silent Hill FPS Calibration & Root Cause Analysis

## Root Cause of the "Stretching Polygon into Space"
- In the PS1 engine / Silent Hill skeletal renderer, characters are rigid-mesh bone hierarchies that share vertex boundary envelopes in scratchpad memory (`PSX_SCRATCH_ADDR(0)`).
- When a parent bone in the arm chain (such as `HarryBone_LeftShoulder`, `LeftUpperArm`, or `LeftForearm`) was skipped/culled to try to remove shoulder clipping, the child bone (`HarryBone_LeftHand`) still referenced boundary wrist vertices in scratchpad that were never written by the skipped parent bone.
- Those uninitialized wrist vertices pointed to garbage/zero space, projecting across the entire viewport into the void as a giant stretching polygon.
- **The Fix**: The arm chain is maintained as a single unbroken hierarchy (`HarryBone_LeftShoulder` through `HarryBone_RightHand`). This completely eliminates the disconnected wrist/forearm geometry tear.

## Camera Offset (`fps_head_z`)
- **Baseline**: 919 (too far forward; camera would clip through walls when facing them up close).
- **Previous Intermediate State**: 500 (pulled back ~10 cm from the nose into the head/eye baseline).
- **Current Tuned Value**: Set to `250` (pulled back an additional ~6 cm into the head baseline for a clean, natural first-person perspective without wall clipping).
- Configurable via `fps_head_z = 250` in `config.cfg`.

## First-Person Body Visibility
- **When NOT Aiming**: Harry's body is 100% invisible (`skipped = 1`), preventing any headless running models when sprinting or turning.
- **When Aiming**: Only Harry's forearms and hands (`HarryBone_LeftForearm`, `HarryBone_LeftHand`, `HarryBone_RightForearm`, `HarryBone_RightHand`) + equipped weapon are drawn.
  - Shoulders (`HarryBone_LeftShoulder`, `RightShoulder`) and upper arms (`HarryBone_LeftUpperArm`, `RightUpperArm`) are transformed through the skeletal pipeline with `ot = NULL`. This fully computes their scratchpad boundary vertex envelopes (guaranteeing zero vertex stretching/tearing at the elbows or wrists) while suppressing polygon submission to the ordering table, cleanly hiding the shoulders and upper arms.
- **In Cutscenes**: Full character model renders normally.

## Viewmodel Pitch Stabilization & Disjointed Camera Locking
- **Problem**: When aiming at horizontal eye level, the weapon and forearms looked aligned. However, when looking up, the hands were shoved unnaturally close to the camera (showing only the tops of the hands pressed against the screen); when looking down, the hands dropped low to the camera.
- **Root Causes**:
  1. Camera View Matrix Pitch: When the camera pitched by $P = \text{viewPitch}$, the camera view matrix applied $R_X(-P)$ in view space, swinging the arms relative to the viewport.
  2. Torso & Upper Arm Flex Rotations in `player_control.c`: The engine's legacy combat aiming code applied vertical pitch tilts to `HarryBone_Torso`, `HarryBone_LeftUpperArm`, and `HarryBone_RightUpperArm` via `_aimPitch` and `g_Player_FlexRotationX`. When aiming up, Harry's torso physically bent backward around his hips in world space, thrusting his hands backward toward his face; when aiming down, his torso bent forward.
- **The Complete Fix**:
  1. **Disjointed Pose Locking (`player_control.c`)**:
     - Gated `_aimPitch` torso tilt (`HarryBone_Torso`) behind `if (!g_PcFpsCam)` (lines 1014-1020).
     - Forced `g_Player_FlexRotationX = 0` and `g_Player_FlexRotationY = 0` whenever `g_PcFpsCam` is active (lines 10563-10569).
     - Gated torso and upper arm flex matrix applications in combat and idle states behind `if (!g_PcFpsCam)` (lines 10674-10695 and lines 10748-10760).
     - Result: In first-person mode, Harry's torso and arm skeleton remains permanently fixed at the horizontal level aim-hold pose (`Pc_AimHoldKf()`), completely disjointed from vertical body flexing.
  2. **Viewmodel Counter-Rotation (`world_draw.c`)**:
     - In `Pc_ApplyFpsViewmodelTransform(MATRIX* viewMat)`:
       - Read `g_PcFpsAppliedPitch` (published each frame by `game_main.c` from the finalized camera look-at calculation).
       - Apply an exact counter-rotation $R_X(+P)$ to both `viewMat->t` and the row-vectors of `viewMat->m`:
         $$\begin{pmatrix} t_1' \\ t_2' \end{pmatrix} = \begin{pmatrix} t_1 \cos(P) - t_2 \sin(P) \\ t_1 \sin(P) + t_2 \cos(P) \end{pmatrix}$$
         $$\begin{pmatrix} m_{1, j}' \\ m_{2, j}' \end{pmatrix} = \begin{pmatrix} m_{1, j} \cos(P) - m_{2, j} \sin(P) \\ m_{1, j} \sin(P) + m_{2, j} \cos(P) \end{pmatrix}$$
     - Result: Because the skeleton is horizontal and the viewmodel counter-rotates camera pitch exactly ($R_X(+P) \cdot R_X(-P) = I$), the forearms, hands, and weapon remain locked to the camera in the exact position they occupy when looking straight ahead across the entire vertical pitch range.

## Screen-Center Square Pixel Dot Crosshair
- **Implementation**:
  - In `pc_crosshair.c`, `CH_DOT` (style 1) builds a crisp single 1x1 square pixel dot centered at $(0, 0)$ via `Ch_Rect(&p[0], 0, 0, 1, 1)`.
  - Configured with `setSemiTrans(&p[0], 0)` so the dot renders crisp and fully opaque white without chunky blurring.
  - Geometry size scaling (`Ch_ScalePrims`) is bypassed for `CH_DOT` to preserve the exact 1x1 pixel footprint.
  - Gated behind aiming (`g_SysWork.playerCombat.isAiming || g_Player_IsAiming || g_PcDebugAimLock`) so the crosshair ONLY appears when the player is actively aiming.
  - In FPS mode, defaults to `CH_DOT` so any default or cross selection renders this clean dot.
  - Toggled ON/OFF directly by the in-game Settings "Crosshair" option (`g_PcConfig.crosshair`).
  - Bullet raycasts in FPS mode cast straight from camera eye through screen center $(0,0)$, creating 100% exact point-of-aim alignment.
- **Defaults**:
  - `crosshair = 1` (ON by default in `pc_config.c` and all `config.cfg` files).
  - `crosshair_style = 1` (square pixel dot).

## Disappearing Triangles Fix (Missing Gun / Arm Chunks)
- **Root Cause**:
  - `bodyprog_80055028.c` previously defined `#define SCREEN_BOUND 1024` and evaluated `VERTEX_OOB(v0) || VERTEX_OOB(v1) || VERTEX_OOB(v2)` before submitting polygons to the ordering table.
  - In first-person mode, the camera is positioned directly next to the viewmodel arms and held weapon. During breathing/aim idle sway, vertex coordinates naturally swing near and past the $\pm 1024$ boundary.
  - Because the macro aborted the entire polygon if *any single vertex* crossed 1024, triangles that were mostly visible on-screen were completely dropped, punching large flickering holes into the gun and arms.
- **The Fix**:
  - Replaced the flawed single-vertex cull with `PolyIsAllOob3` and `PolyIsAllOob4`.
  - Polygons are only discarded if *all* vertices are off-screen on the same side ($> 2048$ or $< -2048$), or if coordinates overflow 16-bit integer bounds ($> 16384$, guarding against degenerate behind-camera projections).
  - Any polygon with partially visible vertices is preserved and passed to OpenGL, where hardware viewport clipping handles near/screen-edge clipping smoothly without geometry loss.

## Jacket Sleeve vs Hand Clipping Fix (Viewmodel Depth Layering)
- **Root Cause**:
  - The PlayStation GPU uses Painter's Algorithm via the Ordering Table (OT) without a hardware per-pixel depth buffer for skinned characters.
  - In first-person aiming, the player's elbow and forearm are positioned physically closer to the camera eye plane ($Z \approx 300$) than the hands and weapon ($Z \approx 450$).
  - Because higher OT depth indices are drawn first and lower OT depth indices are drawn last (on top), the engine naturally rendered the hand first and the forearm second, causing Harry's jacket sleeve cuff to paint directly over his hand.
- **The Fix**:
  - Introduced global viewmodel tracking in `world_draw.c`: `int g_PcFpsViewmodelPart` (0 = none, 1 = forearm / jacket sleeve, 2 = hand, 3 = held weapon).
  - In `bodyprog_bone_80044F14.c`, tagged forearms with part 1 and hands with part 2. In `world_draw.c`, tagged the held weapon with part 3.
  - In `bodyprog_80055028.c`, applied deterministic OT depth biases for both GT3 (triangles) and GT4 (quads):
    - `g_PcFpsViewmodelPart == 1` (Forearm / Jacket sleeve): `temp_t4 += 160` (biased deeper into the OT, rendered first as background).
    - `g_PcFpsViewmodelPart == 3` (Held Item / Gun): `temp_t4 += 60` (middle layer).
    - `g_PcFpsViewmodelPart == 2` (Hand): `temp_t4 = (temp_t4 > 50) ? (temp_t4 - 40) : 8` (biased closest to camera, rendered last on top of sleeve cuffs and weapon grip).
  - Result: The jacket sleeve never paints over the hand, the gun grip rests naturally in the palm, and zero clipping occurs during idle or aim sway.

## Video Tab & Fog Intensity Slider
- **Menu Architecture**:
  - In Quick Options (`pc_quick_options.c`), renamed Tab 0 from `"Graphics"` to `"Video"`, matching user expectations.
  - In the main PC Options screen (`options.c`), labeled Page 0 as `"PC_Options:_Video"` and moved `Fog_Intensity` onto Page 0 (`PCOPT_G`).
- **Slider Configuration & Scaling**:
  - **Range**: `0.00` to `1.00` in steps of `0.05` (representing 0% to 100% fog intensity).
  - **Default**: `0.75` (75% balanced fog density).
  - **Zero Level (`0.00`)**: Completely eliminates shader distance fog (`fogAmt = clamp(v_fogAmount * 0.0, 0.0, 1.0) = 0.0`), rendering distant town buildings, structures, and decals with 100% crisp visibility without fog fading.
  - **Upper Level (`1.00`)**: Renders full 100% dense atmospheric fog.
- **Config & Runtime Integration**:
  - Saved to `config.cfg` under `fog_strength` (with alias `fog_intensity`).
  - Mirrors live render global `g_PsyX_FogStrength`, providing real-time feedback in both Quick Options and the in-game Options menu without requiring a restart.

## Whole-Town Render Distance & Anti-Void Modernization
- **The Problem**:
  - The vanilla PS1 engine relied heavily on dense fog as an aggressive draw distance optimization: geometry beyond ~61 units (`0x79C` shifted) was culled entirely, exterior chunks past 2-3 cells were untextured and skipped, and integer `NCLIP` collapsed sub-pixel-tall distant roads to 0 height.
  - When the user turned fog down or to 0.00, large visual gaps, missing chunks, and voids appeared in the distance across town streets.
- **Whole-Town Far Projection Activation**:
  - Enabled `whole_map_exteriors = 1` by default in `pc_config.c` and in all `config.cfg` instances (`SH-FPS`, `modded game`, `mods`).
  - Activates upstream's unclamped GTE far projection pipeline (`g_PsxWholeMapFar`) in `PsyX_GTE.cpp`, calculating vertex projections past `0xFFFF` depth in double precision.
  - Activates `SH_WHOLEMAP_FARCAP` across all 5 world rendering loops in `bodyprog_80055028.c`, lifting per-poly far distance limits from ~61u to infinity (`0x7FFFFFFF`).
  - Activates `SH_WHOLEMAP_DEPTH_RESCUE` to catch 16-bit negative depth wraps (>128u) into the last OT bucket, sorted near-first with true cell-center view depth (`g_PsxWholeMapChunkSz`) written into the 24-bit depth buffer (`PsyX_SetNextPrimSz`).
- **Chunk Streaming & Texture Pool Acceleration**:
  - Increased `PC_WM_CLAIMS_PER_FRAME` from 3 to 16 in `bodyprog_80040B74.c`: all ~128 exterior town chunks now achieve 100% texture residency in ~0.25 seconds without stuttering or popping.
  - Whitelisted outdoor rooms `0x1B`, `0x1C`, `0x1D` in `Pc_WholeMapRoomTableEnsure` to prevent small alleys, nooks, and dead-ends from improperly classifying as indoor.
- **Frustum & View Culling Modernization**:
  - When `disableCulling` is active (default), bypassed `Pc_WholeMapChunkCulled` in `bodyprog_80040B74.c` so exterior chunks are never dropped by view cone checks.
  - Widened the safety margin in `Pc_WholeMapChunkCulled` from `CELL` to `CELL * 2` (80 units safety buffer) for robust behavior in steep-pitch lookups/lookdowns.
  - Enabled `use_pgxp = 1` across all `config.cfg` instances: guarantees sub-pixel float coordinate precision and perspective-correct texture mapping, preventing sub-pixel distant road collapse and polygon swim.
- **Interiors Draw Distance**:
  - Raised default `drawDistancePct` from 100% to 200% (~122 units, the safe boundary before s16 scratch overflow), providing maximum draw distance in interior locations without bleeding through walls.
- **Options Menu Integration**:
  - Added `Whole_Town_Render` toggle directly to Page 1 of the in-game PC Options (`PCOPT_S`).
  - Added `"Whole Town Render"` to Page 0 ("Video") of the Quick Options overlay (`s_pageGfx1`), positioned right beneath `"Fog Intensity"`.

## Resolution of "Every Map Loading at Once" Regression & Tree Trunk Culling Alignment
- **Root Cause Analysis of the Regression**:
  - Setting `_matDist = 16 * Q12_TO_Q8(CHUNK_CELL_SIZE)` at $\ge 500\%$ draw distance forced every chunk in the entire 16x16 map grid to load materials simultaneously.
  - Because PSX Silent Hill stores off-map hosted interior room islands (e.g. Levin Street house rooms, doghouse, alternate world variations, cutscene areas) within unused exterior map grid coordinates, and exterior maps returned `true` for all loaded chunks unconditionally, lifting the far cap to infinity caused all 129 chunks to submit simultaneously.
  - This consumed 10.6 MB of packet arena, overflowed `MAX_DRAW_SPLITS` (16,384 splits dropped), dropped frames to ~3 FPS, and created overlapping z-fighting room islands.
- **Root Cause Analysis of Missing Tree Trunks (Leaves Floating Alone)**:
  - Tree leaves are billboards (`Gfx_BillboardDraw`) testing single clump centers via unsigned 16-bit depths, rendering out to the full far cap.
  - Tree trunks are 3D meshes (`func_8005AC50` / `Gfx_MeshDraw`) whose vertex depths wrap negative in signed `s16 field_18C` past 128 units.
  - Before depth rescue was hooked into `drawDistancePct > 100`, any quad whose vertex depths crossed 128 units was discarded by `depth <= 0`, cutting off trunks ~30 units closer than billboard leaves.
- **The Complete Fix**:
  1. **Strictly Enforced `whole_map_exteriors = 0`**: Never set `whole_map_exteriors = 1` in code or config.
  2. **Harmonized Scenery & Billboard Far Culling**:
     - Scenery texturing reach `_matDist` in `bodyprog_80040B74.c` is calculated as `((0x79C << 3) * drawDistancePct) / 100 + Q12_TO_Q8(CHUNK_CELL_SIZE)`.
     - At 200% default, this equals 41,408 Q8 units (~161.75 units / 4 chunks).
     - Far caps in `Gfx_MeshDraw`, `func_80059D50`, `func_8005AC50`, and `Gfx_BillboardDraw` all share the exact same `(0x79C << 3)` base and 1-chunk boundary buffer, guaranteeing that tree trunks, buildings, road surfaces, and billboard foliage cut off at the exact same distance.
  3. **Universal Depth Rescue Active for Extended Distances**:
     - `SH_WHOLEMAP_DEPTH_RESCUE` stays active whenever `drawDistancePct > 100`, clamping vertices $\ge 128$ units into the final OT bucket rather than dropping them as negative depths.
  4. **Clamped Options & Safe Limits**:
     - Options menu `VAL_DRAWDIST` clamped to `{ 100, 150, 200, 250 }` (`"200%_Default"`, `"250%_Max"`).
     - Console command `DRAWDIST` and config parser clamped to `[100, 250]`.
     - Preserves locked 60 FPS, keeps packet arena under 1 MB, and prevents `MAX_DRAW_SPLITS` buffer overflows.

## Unarmed Punch Animation Removal
- **Background & Intended Flow**:
  - The intro alleyway ambush by demon children ("lil dudes") is a mandatory scripted death sequence where Harry is intended to be overwhelmed and knocked unconscious, transitioning to the diner/cafe.
  - An experimental unarmed punch animation (`g_PcPunchTimer`) and impact SFX (`SD_Call(164)`) had been added to Harry's unarmed state, giving Harry a synthetic punch attack when clicking Fire without a weapon.
- **Resolution**:
  - Removed `!hasWeapon` from the attack handling block in `src/bodyprog/player_control.c:2712`. Clicking Fire while unarmed now correctly does nothing.
  - During enemy grab struggles (`PlayerState_EnemyGrabTorsoFront` to `PlayerState_EnemyReleasePinnedBack`), clicking Fire continues to signal `g_Player_HasActionInput = true` to allow struggling free, without invoking any punch animation or sound.
  - Completely excised `g_PcPunchTimer` and its viewmodel forward translation from `src/bodyprog/gfx/world_draw.c`, `src/bodyprog/gfx/bodyprog_bone_80044F14.c`, and `src/bodyprog/sys/game_main.c`.

## Options Menu Readability & Sizing Overhaul
- **In-Game Options (PC Options, Main Options, Extra Options)**:
  - **Dark Semi-Transparent Backdrop Plate**: Implemented `Options_PcOptionsMenu_BackdropDraw` in `src/screens/options/options.c`. Renders a dual-pass semi-transparent charcoal quad (`POLY_F4` with `setSemiTrans` on `LAYER_40` in `g_OrderingTable2`) behind the menu elements, completely shielding text from the bright, noisy rust background image (`g_ItemInspectionImg`).
  - **Framing & Accent Lines**: Added subtle dark-crimson border lines (`LINE_F2` on `LAYER_36`) around the panel and a horizontal divider separating the title header from menu rows.
  - **1px Crisp Text Drop Shadows**: Added dark-grey drop shadows (`StringColorId_DarkGrey` at `x+1, y+1`) underneath all heading titles, reset hints, entry names, and option value strings across PC Options, Main Options, and Extra Options screens.
  - **Spacing & Column Alignment**: Expanded `valX` value column spacing from 196 to 206 for Page 0 ("Video") and Page 1 ("System"), and to 236 for Pages 2–4, eliminating crowding between long labels (`Texture_Filter`, `Disable_Culling`, `Fog_Intensity`) and their values.
- **Quick Options Overlay (`pc_quick_options.c`)**:
  - **Panel Scaling**: Increased `fullH` from `0.74 * vpH` to `0.84 * vpH` (+13.5% height) and `panelW` from `0.85 * fullH` to `1.05 * fullH` (+23.5% width, min 760px), creating a far more spacious and comfortable layout.
  - **Enlarged Text Glyphs**:
    - Row text size `px` increased from `0.50 * rowH` to `0.65 * rowH` (minimum 14px instead of 8px, a ~50% font size jump on 1080p).
    - Tab bar text size `pxTab` increased from `0.44 * tabRowH` to `0.58 * tabRowH` (min 11px).
    - Title text size increased from `0.46 * titleH` to `0.56 * titleH`.
    - Footer hint text size `hpx` increased from `0.28 * hintH` to `0.36 * hintH` (min 10px).
  - **Visual Contrast & Sliders**:
    - Panel background opacity boosted from `0.58` to `0.88`, preventing bright in-game lighting and fog from washing out text.
    - Selected row highlight opacity boosted from `0.55` to `0.78`, and alternating subtle row striping (`0.35` opacity) added for rapid scanning.
    - Slider track thickness increased from 6px to 8px; slider knob width expanded from 8px to 12px with taller knob height (`0.72 * rowH`).
