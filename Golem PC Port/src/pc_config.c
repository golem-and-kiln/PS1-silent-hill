/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "pc_config.h"
#include "lang_pack.h"
#include "pc_title_style.h"
#include "lang_text.h"
#include "pc_binds.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stddef.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif
#include "xa_player.h"
#include "sh_log.h"

static float PcCfg_ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

float g_PcMasterVolume = 1.0f;


s_PcConfig g_PcConfig = {
    .windowWidth    = 0,
    .windowHeight   = 0,
    .fullscreen     = 2,
    .confineCursor  = 1, /* borderless/fullscreen pointer trap; alt-tab still releases it */
    .disableCulling = 1,
    .drawDistancePct = 100, /* 100 = vanilla ~61u */
    .preloadChunks  = 1,
    .vsync          = 0,
    .refreshRate    = 0,
    .fpsCap         = 30,
    .weatherSimHz      = 60,   /* 30 = console cadence (with sub-frame interpolation); 60 = per-frame */
    .cutsceneLineGapMs = 300,
    .msgVoiceTailMs    = 1000, /* added text-box voices hold 1s past the clip */
    .skipIntros     = 1,
    .showConsole    = 0,
    .psxDither      = 5,  /* 5 = Aniso 4x */
    .dithering      = 0,  /* ordered dither off by default */
    .textureFilter  = 4,  /* 4 = Aniso 4x */
    .scaling        = 2,  /* bilinear: what the present blit always did */
    .imageAdjustScope = 1, /* world frames only; menus and FMVs left alone */
    .widescreenMode  = 1, /* 0=pillarbox, 1=Hor+ (default, no bars + correct proportions), 2=stretch */
    .menuPillarbox   = 1, /* 1=pillarbox 2D screens (black bars), 0=stretch to fill */
    .allowLooseFiles = 0, /* 0=disc image only, 1=scan gamedata/load/ first */
    .residentTextures = 1, /* 1=expanded chunk-texture pool w/ per-slot GL textures (whole map textured), 0=vanilla 8+2 VRAM pool */
    .texturePacks = 1, /* 1=scan gamedata/texturemods/ for DuckStation texture packs (loose dirs or .zip) */
    .texpackCacheMb = 2048, /* composed-canvas cache RAM cap; kills pack re-compose stutter on chunk churn */
    .texpackBudgetMb = 6144, /* HD pack GL-texture cap; generous for 64-bit/real VRAM + big packs (0 = unlimited) */
    .texpackWorkerThread = 1,
    .texpackLazyMs = 4, /* per-frame wall-clock budget for the on-demand pack composer (pop-in speed vs frame cost) */
    .dumpTextures = 0, /* 1=write every decoded texture upload to gamedata/dump/ as a pack-named PNG (modding aid) */
    .attractDemos = 1,
    .menuFpsUnlock = 0, /* PSX menu cadence: one vblank, 60fps. Opt in to follow fps_cap.
                         * Cursor and repeat speeds on those screens are per-frame, so a
                         * 240Hz menu moved them four times too fast (reported). */
    .lowHealthGlow = 0, /* 1=pulsing red edge glow below 20 hp (SH2 remake style); off by default */
    .bulletDecals = 1, /* 1=bullet-hole decals at player gunshot impacts (gamedata/decal.png) */
    .globalCharaPool = 1, /* 1=all chara assets resident PC-side + chara_global.dll AI backfill (SPAWN anything anywhere) */
    .wholeMapExteriors = 0, /* EXPERIMENTAL: 0 = off (default, clean retail geometry); 1 = scenic whole-town */
    .usePgxp        = 1, /* 0=affine textures (PSX look), 1=PGXP perspective correct (WIP) */
    .itemDepthProbe = 0, /* 1=one-shot [ITEMDEPTH] depth dump per item-screen entry (diagnostic) */
    .charaPrimProbe = 0, /* 0=off, else e_CharaId to trace: one-shot [CHARAPRIM] per-model submit/reject dump */
    .psxPolySizeCull = 1, /* 1=PSX GPU parity: cull triangles with screen bbox >1023x511 (hardware never drew them) */
    .msaaSamples    = 2, /* 0=off, 2/4/8 = MSAA sample count */
    .renderer       = "gl", /* native OpenGL --- the long-tested path */
    .postProcess    = 4, /* 0=off, 4 = Color Grade */
    .tonemap        = 0, /* 0=off, 1=Reinhard, 2=ACES, 3=Filmic */
    .flashlightMode = 3, /* 0=Classic (PSX), 1=Classic+Shadows, 2=Modern, 3=Modern+Shadows */
    .perPixelFlashlight = 1, /* DERIVED from flashlightMode */
    .flashlightShadows  = 1, /* per-pixel flashlight casts real-time shadows */
    .fogStrength          = 0.625f, /* Fog density scale 0.25..1.0; 1.0 = base game, 0.25 = lightest fog (legacy 50%); 0.125 steps */
    .flashlightIntensity  = 1.70f, /* per-pixel flashlight cone brightness scale (Modern default), 0..3 */
    .flashlightSize       = 2.40f, /* per-pixel flashlight cone coverage multiplier (Modern default) */
    .flashlightIntensityFps = 1.70f, /* FPS-mode brightness (head-mounted) */
    .flashlightSizeFps      = 1.30f, /* FPS-mode coverage (tighter than third-person) */
    .postProcessIntensity = 1.0f, /* post-process effect mix, 0..1 */
    .tonemapIntensity     = 1.0f, /* tone-map mix, 0..1 */
    .brightness           = 1.0f, /* output image brightness; 1.0 = neutral */
    .contrast             = 1.0f, /* output image contrast;   1.0 = neutral */
    .saturation           = 1.0f, /* output image saturation; 1.0 = neutral */
    .masterVolume         = 1.0f, /* global master volume across all channels, 0..1 */
    .xaVolume             = 1.0f, /* XA cutscene-voice volume, 0..1; 1.0 = unchanged */
    .fmvVolume            = 1.0f, /* FMV movie (SDL PCM) volume, 0..1; 1.0 = unchanged */
    .fmvPsxVolume         = 1,    /* PSX-faithful 80/128 movie-audio attenuation (SsSetSerialVol) */
    .integerScaledVideo   = 1,    /* 1 = integer-scale FMVs relative to display with black borders */
    .enableDebugLog = 1, /* 0=no SilentHill.log, 1=write SilentHill.log (debug builds) */
    .glVerbose      = 0, /* 1 = log GL/GLSL details + shader info logs on success; failures always log */
    .allowDebugControls = 0, /* 0=off (default), 1=enable dev/cheat keys */
    .enableDebugMenu    = 1, /* deprecated: Debug Menu is always available via key_debug_menu */
    .controllerMovement = 2, /* 0=analog, 1=dpad, 2=both */
    .movementOriginal = 1,   /* 1 = PSX lower-body movement machine (default); 0 = legacy PC shim */

    .controlStyle        = 3, /* 3 = FPS (default), 0 = Classic, 1 = TPS */
    .allowMouseSecondary = 1, /* deprecated: mouse + alternate binds always active */
    .invertMouseY        = 0,
    .invertControllerX   = 0,
    .invertControllerY   = 0,
    .tpsCameraCollision  = 1, /* pull the TPS/OTS eye in off walls (off = eye may pass through geometry) */
    .tpsOtsAim           = 1, /* raising the gun in TPS eases the camera into the OTS shoulder framing */
    .crosshair           = 1, /* draw a center crosshair (1 = on by default) */
    .crosshairStyle      = 1, /* 0 = cross (+), 1 = dot (square pixel dot), 2 = circle, 3 = dashes/gap */
    .crosshairSize       = 100.0f,
    .textSize            = 100.0f,
    .aimAssist           = 1, /* OTS/TPS free-aim aim assist (mouse body-coverage + controller auto-aim) */
    .mouseCursor         = 1, /* mouse controls cursor puzzles + clickable main menu */
    .altButtonSprint     = 0, /* alt cams sprint from the run control only (off = full stick push also sprints) */
    .immersiveFpsHeadTracking = 0, /* FPS view follows head-bone rotation (experiment, off by default) */
    .control2d               = 0, /* 2D screen-relative movement (experiment, off by default) */
    .control2dSnap           = 0, /* 2D control turns into the direction (0), doesn't snap */
    .minimap                 = 0, /* minimap overlay off by default */
    .minimapPrompted         = 0, /* 1 after answering the first-map-pickup prompt */
    .anisoLevel              = 8,
    .shadowMapSize           = 2048,
    .minimapCorner           = 0, /* top-left */
    .minimapShape            = 1, /* deprecated; only feeds the old-config migration */
    .configVersion           = 0, /* absent key = pre-versioning; migration runs, then it is stamped */
    .minimapScale            = 100.0f,
    .minimapRequireMap       = 1, /* the map only appears once Harry has found it */
    .minimapShowWithoutMap   = 0, /* no map found: no minimap (1 = empty panel + arrow) */
    .dreamBlur               = 1, /* dream/ghosting screen blur (0 = loading trail only) */
    .dreamBlurStrength       = 1.0f, /* feedback gain of that blur; 1.0 = hardware */
    .loadScreenMin           = 3.0f, /* seconds the Harry loading screen stays up at least */
    .minimapOpacity          = 100.0f,
    .disableDpadMovement     = 0, /* D-pad still drives movement (off = byte-identical) */
    .menuFilter              = 0, /* menus unfiltered (off = byte-identical) */
    .adsr                = 1,    /* SPU ADSR envelopes on (BGM instrument fades) */
    .audioOutput         = 0,    /* auto: OpenAL detects the system speaker layout */
    .fpsFov              = 88.10f, /* first-person FOV */
    .tpsFov              = 71.1f, /* thirdperson FOV; 71.1 = the game's own projection, no-op */
    .tpsAimZoom          = 100.0f, /* aim dolly = the original zoom; 200 = closest, 0 = none, <0 = pull back */
    .otsFov              = 71.1f, /* OTS FOV (separate from tpsFov); no-op default */
    .otsAimZoom          = 100.0f, /* OTS aim dolly */
    .tpsRestX            = 0,     /* TPS rest offset: centred */
    .tpsRestY            = 0,
    .tpsAimX             = 3686,  /* TPS aim offset X = Q12(0.9) (matches old OTS_OFFSET_AIM when tps_ots_aim on) */
    .tpsAimY             = 0,
    .otsRestX            = 2252,  /* OTS rest offset X = Q12(0.55) (old OTS_OFFSET) */
    .otsRestY            = 0,
    .otsAimX             = 3686,  /* OTS aim offset X = Q12(0.9) (old OTS_OFFSET_AIM) */
    .otsAimY             = 0,
    .fpsHeadX            = -29,   /* FPS eye baseline, Harry body frame (Q12): right(+) */
    .fpsHeadY            = -6836, /* up (PSX +Y is down, so negative = up) */
    .fpsHeadZ            = 250,   /* forward(+) - pulled back into head to avoid clipping */
    .fpsGunX             = 0.0f,  /* FPS gun viewmodel position offset in view space */
    .fpsGunY             = 0.0f,
    .fpsGunZ             = 0.0f,
    .fpsGunPitch         = 0.0f,  /* FPS gun viewmodel rotation in degrees */
    .fpsGunYaw           = 0.0f,
    .fpsGunRoll          = 0.0f,
    .fpsVmFov            = PC_FPS_VM_FOV_DEFAULT,
    .fpsMeleeSwing       = 0.0f,  /* melee-swing camera pullback cap (world units); 0 = off (handled by viewmodel pass) */
    .reverbScale         = 0.0f, /* 0 = PsyCross default depth->wet scale */
    /* View & aspect. The two Control Types must produce the SAME picture out of
     * the box, and the reference is the maintainer's side-by-side against
     * DuckStation: Advanced at hfov 1.00 / vfov 1.08. Advanced's on-screen shape
     * is hfov x vfov / par = 1.00 x 1.08 / (35/32) = 0.9874; Simple's is
     * (4:3)/(320/224) x trim = 0.93333 x trim, so trim = 0.9874 / 0.93333 =
     * 1.058 -> 1.06. The old 0.98 was this same solve at vfov 1.0 (0.9143 /
     * 0.93333); vfov is a uniform zoom in Simple but a shape change in Advanced,
     * so the trim that keeps the modes agreeing has to move with the vfov
     * default -- at 1.08 a 0.98 trim left Simple ~7% narrower than Advanced and
     * "Reset View Settings" (which lands in Simple) no longer restored the
     * matched picture. Round-trips: the Control Type toggle maps 1.06 <-> 1.00. */
    .aspectRaw           = 0,          /* crt: the framebuffer scanned out to 4:3 */
    .crtAspectTrim       = 1.06f,
    /* 1.0 = the console picture, and now derivable rather than eyeballed.
     * DuckStation's game area measures 465x357 for the 320x224 frame
     * (exactsize.png), i.e. an on-screen pixel aspect of 0.9118, and
     * shape = hfov x vfov / par, so hfov x vfov = 0.9118 x 1.09375 = 0.997.
     * Every value below 1.0 this ever had (0.872, then 0.76 = 0.872^2, then
     * 0.92) was cancelling the fabricated 3/4 world-Y squash in GsIDMATRIX2,
     * not correcting a real aspect error. That squash is gone, so these are
     * the honest numbers. */
    /* 1.0 = the console picture, and derivable rather than eyeballed.
     * DuckStation renders the 320x224 frame at 465x357 (exactsize.png), an
     * on-screen pixel aspect of 0.9118, and shape = hfov x vfov / par, so
     * hfov x vfov = 0.9118 x 1.09375 = 0.997. With vfov back at 1.0 this is
     * 1.0, which also puts Advanced on Simple's 0.93333 x 0.98 = 0.9147.
     *
     * Every sub-1.0 value this ever held (0.872, 0.76 = 0.872^2, 0.92) was
     * cancelling the fabricated 3/4 world-Y squash in GsIDMATRIX2, not
     * correcting a real aspect error; 0.944 was the arithmetic of pairing it
     * with vfov 1.06. Both reasons are gone. */
    .worldHScale         = 1.0f,
    /* Vertical FOV as a fraction of the console's 224-row frame. 1.08 matches
     * DuckStation's picture -- the port's visual reference throughout -- which
     * shows slightly more vertical world than a console's exact 224 rows. 1.0 is
     * console-exact but reads a touch tighter than DuckStation. FOV is a near-
     * uniform vertical zoom in Simple (the shape is held by the trim), so above
     * 1.0 reveals a little more geometry top and bottom.
     *
     * Non-1.0 does NOT distort held pickups: the item-take screen and the 2D UI
     * pass pin their ortho to vscale 1 AND the PAR solve (PsxDisplayPixelAspect)
     * matches that, so aspect stays consistent. The inventory renders with Hor+
     * off (g_PcHorPlusEnabled = 0), so the vfov crop never reaches it either. */
    .worldVScale         = 1.08f,
    .pixelAspect         = 35.0f / 32.0f, /* raw mode only: the 350x240 NTSC dot */
    .worldVShift         = 0.0f,       /* the console anchor needs no correction */
    .cutsceneVShift      = 0.0f,       /* cutscenes frame via letterbox bars; neutral by default */
    .mouseSensitivity        = 1.0f,
    .controllerSensitivity   = 1.0f,

    /* === Unified Modern Control Scheme (shared by classic & altcam slots) === */
    .classic = {
        .keyUp = "W", .keyDown = "S", .keyLeft = "Left", .keyRight = "Right",
        .keyCross = "Mouse1", .keyCircle = "Z", .keyTriangle = "CapsLock", .keySquare = "Left Shift",
        .keyL1 = "A", .keyR1 = "D", .keyL2 = "NONE", .keyR2 = "Mouse2",
        .keyL3 = "NONE", .keyR3 = "NONE", .keyStart = "Return", .keySelect = "Tab",
        .keyUp2 = "Up", .keyDown2 = "Down", .keyLeft2 = "Left", .keyRight2 = "Right",
        .keyCross2 = "NONE",
        .padCross = "righttrigger", .padCircle = "y", .padTriangle = "rightshoulder", .padSquare = "leftshoulder",
        .padL1 = "NONE", .padR1 = "NONE",
        .padL2 = "NONE", .padR2 = "lefttrigger",
        .padL3 = "NONE", .padR3 = "NONE",
        .padStart = "start", .padSelect = "back",
        .padCross2 = "NONE",
        .keyChangeCam = "NONE", .padChangeCam = "NONE",
        .keyReload = "R", .padReload = "x",
        .keyCycleWeapons = "NONE", .padCycleWeapons = "NONE",
        .keyQuickHeal = "NONE", .padQuickHeal = "NONE",
        .keyReload2 = "NONE",
        .keyQuickTurn = "NONE", .padQuickTurn = "NONE",
        .keyRearLook = "NONE", .padRearLook = "NONE",
        .keyAttack = "Mouse1", .padAttack = "NONE",
        .keyInteract = "F", .padInteract = "a",
    },
    /* === ALTCAM scheme: modern FPS camera. WASD move,
     * A/D strafe, mouse aim(RMB)/shoot(LMB), F interact; controller LT aim / RT shoot, A interact. === */
    .altcam = {
        .keyUp = "W", .keyDown = "S", .keyLeft = "Left", .keyRight = "Right",
        .keyCross = "Mouse1", .keyCircle = "Z", .keyTriangle = "CapsLock", .keySquare = "Left Shift",
        .keyL1 = "A", .keyR1 = "D", .keyL2 = "NONE", .keyR2 = "Mouse2",
        .keyL3 = "NONE", .keyR3 = "NONE", .keyStart = "Return", .keySelect = "Tab",
        .keyUp2 = "Up", .keyDown2 = "Down", .keyLeft2 = "Left", .keyRight2 = "Right",
        .keyCross2 = "NONE",
        .padCross = "righttrigger", .padCircle = "y", .padTriangle = "rightshoulder", .padSquare = "leftshoulder",
        .padL1 = "NONE", .padR1 = "NONE",
        .padL2 = "NONE", .padR2 = "lefttrigger",
        .padL3 = "NONE", .padR3 = "NONE",
        .padStart = "start", .padSelect = "back",
        .padCross2 = "NONE",
        .keyChangeCam = "NONE", .padChangeCam = "NONE",
        .keyReload = "R", .padReload = "x",
        .keyCycleWeapons = "NONE", .padCycleWeapons = "NONE",
        .keyQuickHeal = "NONE", .padQuickHeal = "NONE",
        .keyReload2 = "NONE",
        .keyQuickTurn = "NONE", .padQuickTurn = "NONE",
        .keyRearLook = "NONE", .padRearLook = "NONE",
        .keyAttack = "Mouse1", .padAttack = "NONE",
        .keyInteract = "F", .padInteract = "a",
    },
    .keyQuickSave = "F5", .keyQuickLoad = "F9",
    .keyDebugMenu = "F8", .padDebugMenu = "NONE",
    .keyCrouch = "C", .padCrouch = "b",
    .keyQuickOptions = "NONE", .padQuickOptions = "NONE",
    .keySwapShoulder = "Mouse3",
    .keyConsole = "`",
    .keyGfxCycle = "\\",
    .keyGfxPrev  = "[",
    .keyGfxNext  = "]",
    .keyExitGame = "Escape",

    .language       = 0, /* 0=en 1=de 2=fr 3=es 4=it --- PAL-disc text language; USA: menu translations on fan-patched discs */
    .jpLanguage     = 0, /* 0=ja 1=zh 2=en --- NTSC-J text language */
    .crossRegionLanguages = 1, /* see pc_config.h */
    .tpsRestZoom    = 0.0f, /* the original resting distance */
    .otsRestZoom    = 0.0f,
    .menuStyle      = TITLE_STYLE_AUTO, /* the disc's own title screen */
    .region         = 0, /* 0=auto (USA wins) 1=usa 2=pal 3=jap --- preferred disc when several are present */
    .discImage      = "", /* exact .bin in gamedata/ (launcher Disc dropdown); empty = auto */
    .uncensored     = 0, /* 0=retail PAL Mumblers (default); 1=restore Grey Children on EUR (matches US) */
    .pcPortCredits  = 1, /* 1=append the PC Port Credits block to the staff roll; 0=vanilla roll */
    .playerCharacter = "harry", /* play as: harry|lisa|cybil|kaufmann|dahlia|... (also - / = in K view) */
    .femaleVoicePitch = 140, /* voiced cries; breath caps at 118 of its own. 0 = off */
    .discordRichPresence = 1,  /* show current area on the player's Discord profile (needs a discord_app_id) */
    .discordAppId        = "", /* project's Discord application id; empty = compiled-in default / off */
    .retroAchievements   = 0,  /* opt-in; needs a launcher sign-in to do anything */
    .raUsername          = "",
    .raToken             = "", /* connect token from the launcher --- never the password */
    .raSfx               = "playstation", /* trophy.wav, the cue this port shipped with */
    .raSpectator         = 0,  /* 1 = evaluate + toast locally but never submit (testing) */
    .mapName             = "map0_s00",
    .rayLighting         = 1,
    .rayVolumetric       = 0.65f,
    .raySsgi             = 0.55f,
    .rayAo               = 0.55f
};

/* Blue-blood fix (#41): a per-map buffer overrun writes a stray value into
 * g_GameWork.config.extraBloodColor on some maps (e.g. 2 = green), re-paletting
 * all blood. The only legitimate writers (options menu, save load, settings
 * reset) mirror their value here; Map_EffectTexturesLoad re-applies it every map
 * load, so map corruption can't change the player's blood color. Default 0/red. */
unsigned char g_PcTrustedBloodColor = 0;

/* Per-scheme control-binding config keys -> offset within ControlScheme. The
 * same base key with an "_altcam" suffix targets the altcam scheme; without it,
 * the classic scheme (resolved in the parser below). */
static const struct { const char* key; size_t off; } s_SchemeBinds[] = {
    { "key_up",       offsetof(ControlScheme, keyUp)       },
    { "key_down",     offsetof(ControlScheme, keyDown)     },
    { "key_left",     offsetof(ControlScheme, keyLeft)     },
    { "key_right",    offsetof(ControlScheme, keyRight)    },
    { "key_cross",    offsetof(ControlScheme, keyCross)    },
    { "key_circle",   offsetof(ControlScheme, keyCircle)   },
    { "key_triangle", offsetof(ControlScheme, keyTriangle) },
    { "key_square",   offsetof(ControlScheme, keySquare)   },
    { "key_l1",       offsetof(ControlScheme, keyL1)       },
    { "key_r1",       offsetof(ControlScheme, keyR1)       },
    { "key_l2",       offsetof(ControlScheme, keyL2)       },
    { "key_r2",       offsetof(ControlScheme, keyR2)       },
    { "key_l3",       offsetof(ControlScheme, keyL3)       },
    { "key_r3",       offsetof(ControlScheme, keyR3)       },
    { "key_start",    offsetof(ControlScheme, keyStart)    },
    { "key_select",   offsetof(ControlScheme, keySelect)   },
    { "key_up_2",       offsetof(ControlScheme, keyUp2)       },
    { "key_down_2",     offsetof(ControlScheme, keyDown2)     },
    { "key_left_2",     offsetof(ControlScheme, keyLeft2)     },
    { "key_right_2",    offsetof(ControlScheme, keyRight2)    },
    { "key_cross_2",    offsetof(ControlScheme, keyCross2)    },
    { "key_circle_2",   offsetof(ControlScheme, keyCircle2)   },
    { "key_triangle_2", offsetof(ControlScheme, keyTriangle2) },
    { "key_square_2",   offsetof(ControlScheme, keySquare2)   },
    { "key_l1_2",       offsetof(ControlScheme, keyL12)       },
    { "key_r1_2",       offsetof(ControlScheme, keyR12)       },
    { "key_l2_2",       offsetof(ControlScheme, keyL22)       },
    { "key_r2_2",       offsetof(ControlScheme, keyR22)       },
    { "key_l3_2",       offsetof(ControlScheme, keyL32)       },
    { "key_r3_2",       offsetof(ControlScheme, keyR32)       },
    { "key_start_2",    offsetof(ControlScheme, keyStart2)    },
    { "key_select_2",   offsetof(ControlScheme, keySelect2)   },
    { "pad_cross",    offsetof(ControlScheme, padCross)    },
    { "pad_circle",   offsetof(ControlScheme, padCircle)   },
    { "pad_triangle", offsetof(ControlScheme, padTriangle) },
    { "pad_square",   offsetof(ControlScheme, padSquare)   },
    { "pad_l1",       offsetof(ControlScheme, padL1)       },
    { "pad_r1",       offsetof(ControlScheme, padR1)       },
    { "pad_l2",       offsetof(ControlScheme, padL2)       },
    { "pad_r2",       offsetof(ControlScheme, padR2)       },
    { "pad_l3",       offsetof(ControlScheme, padL3)       },
    { "pad_r3",       offsetof(ControlScheme, padR3)       },
    { "pad_start",    offsetof(ControlScheme, padStart)    },
    { "pad_select",   offsetof(ControlScheme, padSelect)   },
    { "pad_cross_2",    offsetof(ControlScheme, padCross2)    },
    { "pad_circle_2",   offsetof(ControlScheme, padCircle2)   },
    { "pad_triangle_2", offsetof(ControlScheme, padTriangle2) },
    { "pad_square_2",   offsetof(ControlScheme, padSquare2)   },
    { "pad_l1_2",       offsetof(ControlScheme, padL12)       },
    { "pad_r1_2",       offsetof(ControlScheme, padR12)       },
    { "pad_l2_2",       offsetof(ControlScheme, padL22)       },
    { "pad_r2_2",       offsetof(ControlScheme, padR22)       },
    { "pad_l3_2",       offsetof(ControlScheme, padL32)       },
    { "pad_r3_2",       offsetof(ControlScheme, padR32)       },
    { "pad_start_2",    offsetof(ControlScheme, padStart2)    },
    { "pad_select_2",   offsetof(ControlScheme, padSelect2)   },
    /* PC-only actions --- per-scheme (base key = classic, "_altcam" = altcam). */
    { "key_change_cam",    offsetof(ControlScheme, keyChangeCam)    },
    { "pad_change_cam",    offsetof(ControlScheme, padChangeCam)    },
    { "key_reload",        offsetof(ControlScheme, keyReload)       },
    { "pad_reload",        offsetof(ControlScheme, padReload)       },
    { "key_cycle_weapons", offsetof(ControlScheme, keyCycleWeapons) },
    { "pad_cycle_weapons", offsetof(ControlScheme, padCycleWeapons) },
    { "key_quick_heal",    offsetof(ControlScheme, keyQuickHeal)    },
    { "pad_quick_heal",    offsetof(ControlScheme, padQuickHeal)    },
    { "key_reload_2",      offsetof(ControlScheme, keyReload2)      },
    { "key_quick_turn",    offsetof(ControlScheme, keyQuickTurn)    },
    { "pad_quick_turn",    offsetof(ControlScheme, padQuickTurn)    },
    { "key_rear_look",     offsetof(ControlScheme, keyRearLook)     },
    { "pad_rear_look",     offsetof(ControlScheme, padRearLook)     },
    { "key_attack",        offsetof(ControlScheme, keyAttack)       },
    { "pad_attack",        offsetof(ControlScheme, padAttack)       },
    { "key_interact",      offsetof(ControlScheme, keyInteract)     },
    { "pad_interact",      offsetof(ControlScheme, padInteract)     },
};

/* Global (scheme-independent) binds -> offset within s_PcConfig. */
static const struct { const char* key; size_t off; } s_GlobalBinds[] = {
    { "key_quicksave",     offsetof(s_PcConfig, keyQuickSave)    },
    { "key_quick_options", offsetof(s_PcConfig, keyQuickOptions) },
    { "pad_quick_options", offsetof(s_PcConfig, padQuickOptions) },
    { "key_quickload",     offsetof(s_PcConfig, keyQuickLoad)    },
    { "key_debug_menu",    offsetof(s_PcConfig, keyDebugMenu)    },
    { "pad_debug_menu",    offsetof(s_PcConfig, padDebugMenu)    },
    { "key_crouch",        offsetof(s_PcConfig, keyCrouch)       },
    { "pad_crouch",        offsetof(s_PcConfig, padCrouch)       },
    { "key_swap_shoulder", offsetof(s_PcConfig, keySwapShoulder) },
    { "pad_swap_shoulder", offsetof(s_PcConfig, padSwapShoulder) },
    { "key_console",       offsetof(s_PcConfig, keyConsole)      },
    { "key_gfx_cycle",     offsetof(s_PcConfig, keyGfxCycle)     },
    { "key_gfx_prev",      offsetof(s_PcConfig, keyGfxPrev)      },
    { "key_gfx_next",      offsetof(s_PcConfig, keyGfxNext)      },
    { "key_exit_game",     offsetof(s_PcConfig, keyExitGame)     },
};

/* Remembered at load time so PcConfig_SaveMapName writes the same file. */
static char s_configPath[512] = "config.cfg";

static void TrimWhitespace(char* s)
{
    /* trim trailing */
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n'))
    {
        s[--len] = '\0';
    }
    /* trim leading */
    char* start = s;
    while (*start == ' ' || *start == '\t') start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
}

/* Set while parsing when the file carries an explicit flashlight_mode key;
 * without one, mode is derived from the legacy pp/shadows keys after the parse. */
static int s_sawFlashlightMode = 0;
/* Either independent key present means this config predates nothing and the
 * legacy psx_dither must NOT overwrite it. */
static int s_sawDitherKeys = 0;
static int s_sawMouseSens  = 0;

void Pc_FlashlightModeApply(int mode, int persist)
{
    extern int   g_PsyX_UsePerPixelFlashlight;
    extern int   g_PsyX_UseFlashlightShadows;
    extern int   g_PsyX_FlashlightStyle;
    extern float g_PsyX_FlashlightIntensity;
    extern float g_PsyX_FlashlightSize;

    int pp, style, shadows;
    int swapped = 0;

    if (mode < 0 || mode > 3) mode = 0;
    pp      = (mode != 0);
    style   = (mode == 1) ? 1 : 0; /* 1 = classic (PSX-calibrated), 0 = modern */
    shadows = (mode == 1 || mode == 3);

    /* Each per-pixel style has its own calibrated intensity/size defaults
     * (Modern 1.70/2.40, Classic+Shadows 1.20/3.00). Swap only when the
     * current value IS the other style's default --- a customized value is a
     * user choice and follows them across styles. */
    if (pp)
    {
        float defInt  = style ? 1.20f : 1.70f, otherInt  = style ? 1.70f : 1.20f;
        float defSize = style ? 3.00f : 2.40f, otherSize = style ? 2.40f : 3.00f;
        if (g_PcConfig.flashlightIntensity > otherInt - 0.005f &&
            g_PcConfig.flashlightIntensity < otherInt + 0.005f)
        {
            g_PcConfig.flashlightIntensity = defInt;
            swapped = 1;
        }
        if (g_PcConfig.flashlightSize > otherSize - 0.005f &&
            g_PcConfig.flashlightSize < otherSize + 0.005f)
        {
            g_PcConfig.flashlightSize = defSize;
            swapped = 1;
        }
        g_PsyX_FlashlightIntensity = g_PcConfig.flashlightIntensity;
        g_PsyX_FlashlightSize      = g_PcConfig.flashlightSize;
    }

    g_PcConfig.flashlightMode     = mode;
    g_PcConfig.perPixelFlashlight = pp;
    g_PcConfig.flashlightShadows  = shadows;

    g_PsyX_UsePerPixelFlashlight = pp;
    g_PsyX_UseFlashlightShadows  = shadows;
    g_PsyX_FlashlightStyle       = style;

    if (persist)
    {
        char b[16];
        snprintf(b, sizeof(b), "%d", mode);
        PcConfig_SaveKeyValue("flashlight_mode", b);
        PcConfig_SaveKeyValue("per_pixel_flashlight", pp ? "1" : "0");
        PcConfig_SaveKeyValue("flashlight_shadows", shadows ? "1" : "0");
        if (swapped)
        {
            snprintf(b, sizeof(b), "%.2f", g_PcConfig.flashlightIntensity);
            PcConfig_SaveKeyValue("flashlight_intensity", b);
            snprintf(b, sizeof(b), "%.2f", g_PcConfig.flashlightSize);
            PcConfig_SaveKeyValue("flashlight_size", b);
        }
    }
}

const char* Pc_FlashlightModeLabel(int mode)
{
    static const char* const s_names[] = { "Classic", "Classic + Shadows", "Modern", "Modern + Shadows" };
    return s_names[(mode >= 0 && mode <= 3) ? mode : 0];
}

/* Snapshot of the compile-time defaults, taken before any config file is
 * parsed, so a runtime "reset to defaults" can restore them. */
static s_PcConfig s_PcConfigDefaults;
static int        s_defaultsCaptured = 0;

const s_PcConfig* PcConfig_Defaults(void)
{
    if (!s_defaultsCaptured) { s_PcConfigDefaults = g_PcConfig; s_defaultsCaptured = 1; }
    return &s_PcConfigDefaults;
}

void PcConfig_Load(const char* path)
{
    /* g_PcConfig still holds the static initializer here --- capture it. */
    if (!s_defaultsCaptured) { s_PcConfigDefaults = g_PcConfig; s_defaultsCaptured = 1; }

    if (path) {
        strncpy(s_configPath, path, sizeof(s_configPath) - 1);
        s_configPath[sizeof(s_configPath) - 1] = '\0';
    }

    FILE* f = fopen(path, "r");
    if (!f)
    {
        fprintf(stderr, "[CONFIG] %s not found, using defaults (%dx%d, fullscreen=%d, map=%s)\n",
                path, g_PcConfig.windowWidth, g_PcConfig.windowHeight,
                g_PcConfig.fullscreen, g_PcConfig.mapName);
        return;
    }

    fprintf(stderr, "[CONFIG] Loading %s\n", path);
    s_sawFlashlightMode = 0;
    s_sawDitherKeys     = 0;
    s_sawMouseSens      = 0;

    char line[256];
    while (fgets(line, sizeof(line), f))
    {
        /* skip comments and empty lines */
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';' || *p == '\n' || *p == '\r' || *p == '\0')
            continue;

        char key[64] = {0};
        char value[128] = {0};

        /* Custom key binds are stored as the console line that made them,
         * not as key = value, so they are taken before the = test. */
        if (strncmp(p, "bind ", 5) == 0 || strncmp(p, "BIND ", 5) == 0)
        {
            PcBinds_ParseConfigLine(p + 5);
            continue;
        }

        char* eq = strchr(p, '=');
        if (!eq) continue;

        size_t keyLen = (size_t)(eq - p);
        if (keyLen >= sizeof(key)) keyLen = sizeof(key) - 1;
        strncpy(key, p, keyLen);
        key[keyLen] = '\0';
        TrimWhitespace(key);

        strncpy(value, eq + 1, sizeof(value) - 1);
        value[sizeof(value) - 1] = '\0';
        TrimWhitespace(value);

        if (strcmp(key, "width") == 0)
        {
            int v = atoi(value);
            if (v >= 320) g_PcConfig.windowWidth = v;
            else if (v == 0) g_PcConfig.windowWidth = 0;
        }
        else if (strcmp(key, "height") == 0)
        {
            int v = atoi(value);
            if (v >= 240) g_PcConfig.windowHeight = v;
            else if (v == 0) g_PcConfig.windowHeight = 0;
        }
        else if (strcmp(key, "fullscreen") == 0)
        {
            /* 0 = windowed, 1 = exclusive fullscreen, 2 = borderless. */
            int v = atoi(value);
            if (v < 0 || v > 2) v = 0;
            g_PcConfig.fullscreen = v;
        }
        else if (strcmp(key, "confine_cursor") == 0)
        {
            g_PcConfig.confineCursor = (atoi(value) != 0);
        }
        else if (strcmp(key, "disable_culling") == 0)
        {
            g_PcConfig.disableCulling = (atoi(value) != 0);
        }
        else if (strcmp(key, "fog_strength") == 0 || strcmp(key, "fog_intensity") == 0)
        {
            float f = (float)atof(value);
            if (f < 0.25f) f = 0.25f;
            if (f > 1.0f)  f = 1.0f;
            f = (float)((int)(f * 8.0f + 0.5f)) / 8.0f;
            g_PcConfig.fogStrength = f;
        }
        else if (strcmp(key, "draw_distance_pct") == 0)
        {
            /* Safe maximum: 200% default, 250% max. Avoids overflowing MAX_DRAW_SPLITS or texturing off-grid interior islands. */
            int pct = atoi(value);
            if (pct < 100) pct = 100;
            if (pct > 250) pct = 250;
            g_PcConfig.drawDistancePct = pct;
        }
        else if (strcmp(key, "preload_chunks") == 0)
        {
            g_PcConfig.preloadChunks = (atoi(value) != 0);
        }
        else if (strcmp(key, "vsync") == 0)
        {
            g_PcConfig.vsync = atoi(value);
        }
        else if (strcmp(key, "refresh_rate") == 0)
        {
            int v = atoi(value);
            if (v >= 0) g_PcConfig.refreshRate = v;
        }
        else if (strcmp(key, "fps_cap") == 0)
        {
            g_PcConfig.fpsCap = atoi(value);
        }
        else if (strcmp(key, "msg_voice_tail_ms") == 0)
        {
            int v = atoi(value);
            if (v < 0)     v = 0;
            if (v > 10000) v = 10000;
            g_PcConfig.msgVoiceTailMs = v;
        }
        else if (strcmp(key, "cutscene_line_gap_ms") == 0)
        {
            g_PcConfig.cutsceneLineGapMs = atoi(value);
        }
        else if (strcmp(key, "weather_sim_hz") == 0)
        {
            g_PcConfig.weatherSimHz = (atoi(value) == 30) ? 30 : 60;
        }
        else if (strcmp(key, "skip_intros") == 0)
        {
            int v = atoi(value);
            if (v < 0) v = 0;
            if (v > 3) v = 3;
            g_PcConfig.skipIntros = v;
        }
        else if (strcmp(key, "show_console") == 0)
        {
            int v = atoi(value);
            if (v < 0 || v > 3) v = 0;
            g_PcConfig.showConsole = v;
        }
        else if (strcmp(key, "psx_dither") == 0)
        {
            /* 0..7: off, dither, bilinear, trilinear, aniso 2x/4x/8x/16x. The
             * old 0..2 clamp outlived the filter rework and folded every mode
             * above bilinear back to bilinear on each boot -- the setting saved
             * fine and was destroyed on load. */
            int v = atoi(value);
            if (v < 0) v = 0;
            if (v > 7) v = 7;
            g_PcConfig.psxDither = v;
        }
        else if (strcmp(key, "dithering") == 0)
        {
            g_PcConfig.dithering = (atoi(value) != 0);
            s_sawDitherKeys = 1;
        }
        else if (strcmp(key, "texture_filter") == 0)
        {
            int v = atoi(value);
            if (v < 0) v = 0;
            if (v > 6) v = 6;
            g_PcConfig.textureFilter = v;
            s_sawDitherKeys = 1;
        }
        else if (strcmp(key, "image_adjust_scope") == 0)
        {
            g_PcConfig.imageAdjustScope = (atoi(value) != 0);
        }
        else if (strcmp(key, "scaling") == 0)
        {
            int v = atoi(value);
            if (v < 0 || v > 3) v = 2;
            g_PcConfig.scaling = v;
        }
        else if (strcmp(key, "menu_filter") == 0)
        {
            g_PcConfig.menuFilter = (atoi(value) != 0);
        }
        else if (strcmp(key, "widescreen_mode") == 0)
        {
            int v = atoi(value);
            if (v < 0 || v > 2) v = 0; /* invalid -> default to pillarbox */
            g_PcConfig.widescreenMode = v;
        }
        else if (strcmp(key, "menu_pillarbox") == 0)
        {
            g_PcConfig.menuPillarbox = (atoi(value) != 0);
        }
        else if (strcmp(key, "allow_loose_files") == 0)
        {
            g_PcConfig.allowLooseFiles = (atoi(value) != 0);
        }
        else if (strcmp(key, "global_chara_pool") == 0)
        {
            g_PcConfig.globalCharaPool = (atoi(value) != 0);
        }
        else if (strcmp(key, "resident_textures") == 0)
        {
            g_PcConfig.residentTextures = (atoi(value) != 0);
        }
        else if (strcmp(key, "texture_packs") == 0)
        {
            g_PcConfig.texturePacks = (atoi(value) != 0);
        }
        else if (strcmp(key, "texpack_cache_mb") == 0)
        {
            int mb = atoi(value);
            if (mb < 0) mb = 0;
            if (mb > 32768) mb = 32768;
            g_PcConfig.texpackCacheMb = mb;
        }
        else if (strcmp(key, "texpack_budget_mb") == 0)
        {
            int mb = atoi(value);
            if (mb < 0) mb = 0;
            if (mb > 65536) mb = 65536;
            g_PcConfig.texpackBudgetMb = mb;
            g_PcConfig.texpackBudgetUserSet = 1;
        }
        else if (strcmp(key, "texpack_lazy_ms") == 0)
        {
            int ms = atoi(value);
            if (ms < 1) ms = 1;
            if (ms > 100) ms = 100;
            g_PcConfig.texpackLazyMs = ms;
        }
        else if (strcmp(key, "texpack_worker") == 0)
        {
            g_PcConfig.texpackWorkerThread = (atoi(value) != 0);
        }
        else if (strcmp(key, "dump_textures") == 0)
        {
            g_PcConfig.dumpTextures = (atoi(value) != 0);
        }
        else if (strcmp(key, "attract_demos") == 0)
        {
            g_PcConfig.attractDemos = (atoi(value) != 0);
        }
        else if (strcmp(key, "menu_fps_unlock") == 0)
        {
            g_PcConfig.menuFpsUnlock = (atoi(value) != 0);
        }
        else if (strcmp(key, "low_health_glow") == 0)
        {
            g_PcConfig.lowHealthGlow = (atoi(value) != 0);
        }
        else if (strcmp(key, "bullet_decals") == 0)
        {
            g_PcConfig.bulletDecals = (atoi(value) != 0);
        }
        else if (strcmp(key, "whole_map_exteriors") == 0)
        {
            g_PcConfig.wholeMapExteriors = (atoi(value) != 0);
        }
        else if (strcmp(key, "use_pgxp") == 0)
        {
            g_PcConfig.usePgxp = (atoi(value) != 0);
        }
        else if (strcmp(key, "item_depth_probe") == 0)
        {
            g_PcConfig.itemDepthProbe = (atoi(value) != 0);
        }
        else if (strcmp(key, "chara_prim_probe") == 0)
        {
            /* charaId, not a bool --- 0 means off and no chara is id 0 (Chara_None). */
            g_PcConfig.charaPrimProbe = atoi(value);
        }
        else if (strcmp(key, "psx_poly_size_cull") == 0)
        {
            g_PcConfig.psxPolySizeCull = (atoi(value) != 0);
        }
        else if (strcmp(key, "msaa") == 0)
        {
            /* Antialiasing sample count: 0 (off), 2, 4, 8. Anything else snaps
             * to the nearest sane value so a bad config can't wedge the driver. */
            int v = atoi(value);
            if      (v >= 8) v = 8;
            else if (v >= 4) v = 4;
            else if (v >= 2) v = 2;
            else             v = 0;
            g_PcConfig.msaaSamples = v;
        }
        else if (strcmp(key, "renderer") == 0)
        {
            /* Validated in main_pc.c against PsyX_Backend_FromName, which maps
             * anything unrecognised back to "gl" --- a typo here must never stop
             * the game booting. */
            strncpy(g_PcConfig.renderer, value, sizeof(g_PcConfig.renderer) - 1);
            g_PcConfig.renderer[sizeof(g_PcConfig.renderer) - 1] = '\0';
        }
        else if (strcmp(key, "post_process") == 0)
        {
            int v = atoi(value);
            if (v < 0) v = 0;
            g_PcConfig.postProcess = v;
        }
        else if (strcmp(key, "tonemap") == 0)
        {
            int v = atoi(value);
            if (v < 0) v = 0;
            if (v > 3) v = 3;
            g_PcConfig.tonemap = v;
        }
        else if (strcmp(key, "flashlight_mode") == 0)
        {
            int v = atoi(value);
            if (v < 0) v = 0;
            if (v > 3) v = 3;
            g_PcConfig.flashlightMode = v;
            s_sawFlashlightMode = 1;
        }
        else if (strcmp(key, "per_pixel_flashlight") == 0)
        {
            g_PcConfig.perPixelFlashlight = (atoi(value) != 0);
        }
        else if (strcmp(key, "flashlight_shadows") == 0)
        {
            g_PcConfig.flashlightShadows = (atoi(value) != 0);
        }
        else if (strcmp(key, "flashlight_intensity") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 3.0f) v = 3.0f;
            g_PcConfig.flashlightIntensity = v;
        }
        else if (strcmp(key, "flashlight_size") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 3.0f) v = 3.0f;
            g_PcConfig.flashlightSize = v;
        }
        else if (strcmp(key, "flashlight_intensity_fps") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 3.0f) v = 3.0f;
            g_PcConfig.flashlightIntensityFps = v;
        }
        else if (strcmp(key, "flashlight_size_fps") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 3.0f) v = 3.0f;
            g_PcConfig.flashlightSizeFps = v;
        }
        else if (strcmp(key, "master_volume") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.masterVolume = v;
        }
        else if (strcmp(key, "xa_volume") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.xaVolume = v;
        }
        else if (strcmp(key, "fmv_volume") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.fmvVolume = v;
        }
        else if (strcmp(key, "fmv_psx_volume") == 0)
        {
            g_PcConfig.fmvPsxVolume = atoi(value) ? 1 : 0;
        }
        else if (strcmp(key, "integer_scaled_video") == 0)
        {
            g_PcConfig.integerScaledVideo = atoi(value) ? 1 : 0;
        }
        else if (strcmp(key, "post_process_intensity") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.postProcessIntensity = v;
        }
        else if (strcmp(key, "tonemap_intensity") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.tonemapIntensity = v;
        }
        else if (strcmp(key, "brightness") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.25f) v = 0.25f;
            if (v > 2.0f)  v = 2.0f;
            g_PcConfig.brightness = v;
        }
        else if (strcmp(key, "contrast") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.5f) v = 0.5f;
            if (v > 2.0f) v = 2.0f;
            g_PcConfig.contrast = v;
        }
        else if (strcmp(key, "saturation") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 2.0f) v = 2.0f;
            g_PcConfig.saturation = v;
        }
        else if (strcmp(key, "enable_debug_log") == 0)
        {
            g_PcConfig.enableDebugLog = (atoi(value) != 0);
        }
        else if (strcmp(key, "gl_verbose") == 0)
        {
            g_PcConfig.glVerbose = (atoi(value) != 0);
        }
        else if (strcmp(key, "allow_debug_controls") == 0)
        {
            g_PcConfig.allowDebugControls = (atoi(value) != 0);
        }
        else if (strcmp(key, "enable_debug_menu") == 0)
        {
            g_PcConfig.enableDebugMenu = (atoi(value) != 0);
        }
        else if (strcmp(key, "controller_movement") == 0)
        {
            if (strcmp(value, "analog") == 0)    g_PcConfig.controllerMovement = 0;
            else if (strcmp(value, "dpad") == 0) g_PcConfig.controllerMovement = 1;
            else                                 g_PcConfig.controllerMovement = 2; /* both */
        }
        else if (strcmp(key, "movement_original") == 0)
        {
            g_PcConfig.movementOriginal = (atoi(value) != 0);
        }
        else if (strcmp(key, "cross_region_languages") == 0)
        {
            g_PcConfig.crossRegionLanguages = (atoi(value) != 0);
        }
        else if (strcmp(key, "language") == 0)
        {
            /* Language id string. Index order matches the PAL disc's
             * option-menu / VIN2-5 dir order. Unknown -> English. */
            if (strcmp(value, "en_us") == 0)   g_PcConfig.language = LANG_EN_US;
            else if (strcmp(value, "de") == 0) g_PcConfig.language = 1;
            else if (strcmp(value, "fr") == 0) g_PcConfig.language = 2;
            else if (strcmp(value, "es") == 0) g_PcConfig.language = 3;
            else if (strcmp(value, "it") == 0) g_PcConfig.language = 4;
            else
            {
                /* Anything else is a pack code: whatever .lang files are
                 * installed in gamedata/lang, including ones a mod dropped
                 * there. Unknown (pack removed) falls back to English. */
                int slot = Pc_LangPackListFind(value);

                g_PcConfig.language = (slot >= 0) ? (LANG_PACK_FIRST + slot) : 0;
            }
        }
        else if (strcmp(key, "menu_style") == 0)
        {
            /* Which title screen to show. Unknown -> follow the disc. */
            g_PcConfig.menuStyle = (strcmp(value, "us") == 0 ||
                                    strcmp(value, "western") == 0)  ? TITLE_STYLE_US
                                 : (strcmp(value, "pal") == 0)      ? TITLE_STYLE_PAL
                                 : (strcmp(value, "japanese") == 0 ||
                                    strcmp(value, "jp") == 0)       ? TITLE_STYLE_JP
                                                                    : TITLE_STYLE_AUTO;
        }
        else if (strcmp(key, "jp_language") == 0)
        {
            /* NTSC-J text language. Unknown -> Japanese. */
            g_PcConfig.jpLanguage = (strcmp(value, "zh") == 0) ? JP_LANG_CHINESE
                                  : (strcmp(value, "en") == 0) ? JP_LANG_ENGLISH
                                                               : JP_LANG_JAPANESE;
        }
        else if (strcmp(key, "region") == 0)
        {
            /* Preferred disc region (launcher Region dropdown). */
            if (strcmp(value, "usa") == 0)      g_PcConfig.region = 1;
            else if (strcmp(value, "pal") == 0) g_PcConfig.region = 2;
            else if (strcmp(value, "jap") == 0) g_PcConfig.region = 3;
            else                                g_PcConfig.region = 0;
        }
        else if (strcmp(key, "disc_image") == 0)
        {
            if (strlen(value) < sizeof(g_PcConfig.discImage))
            {
                strncpy(g_PcConfig.discImage, value, sizeof(g_PcConfig.discImage) - 1);
                g_PcConfig.discImage[sizeof(g_PcConfig.discImage) - 1] = '\0';
            }
        }
        else if (strcmp(key, "uncensored") == 0)
        {
            g_PcConfig.uncensored = (atoi(value) != 0);
        }
        else if (strcmp(key, "pc_port_credits") == 0)
        {
            g_PcConfig.pcPortCredits = (atoi(value) != 0);
        }
        else if (strcmp(key, "player_character") == 0)
        {
            strncpy(g_PcConfig.playerCharacter, value, sizeof(g_PcConfig.playerCharacter) - 1);
            g_PcConfig.playerCharacter[sizeof(g_PcConfig.playerCharacter) - 1] = '\0';
        }
        else if (strcmp(key, "female_voice_pitch") == 0)
        {
            /* Clamped at parse as well as at use: a typo'd 1180 would overflow
             * the s16 the engine stashes the pitch in and land negative. */
            int v = atoi(value);

            if (v != 0)
            {
                if (v < 100) v = 100;
                if (v > 200) v = 200;
            }
            g_PcConfig.femaleVoicePitch = v;
        }
        else if (strcmp(key, "control_style") == 0)
        {
            /* Only OTS (2) and FPS (3) are supported. */
            if (strcmp(value, "ots") == 0 || strcmp(value, "tps") == 0)
                g_PcConfig.controlStyle = 2;
            else
                g_PcConfig.controlStyle = 3;
        }
        else if (strcmp(key, "allow_mouse_secondary") == 0)
        {
            g_PcConfig.allowMouseSecondary = (atoi(value) != 0);
        }
        else if (strcmp(key, "invert_mouse_y") == 0)
        {
            g_PcConfig.invertMouseY = (atoi(value) != 0);
        }
        else if (strcmp(key, "invert_controller_x") == 0)
        {
            g_PcConfig.invertControllerX = (atoi(value) != 0);
        }
        else if (strcmp(key, "invert_controller_y") == 0)
        {
            g_PcConfig.invertControllerY = (atoi(value) != 0);
        }
        else if (strcmp(key, "tps_rest_zoom_amount") == 0 ||
                 strcmp(key, "ots_rest_zoom_amount") == 0)
        {
            float v = (float)atof(value);
            if (v < -200.0f) v = -200.0f;
            if (v >  200.0f) v =  200.0f;
            if (key[0] == 't') g_PcConfig.tpsRestZoom = v;
            else               g_PcConfig.otsRestZoom = v;
        }
        else if (strcmp(key, "tps_aim_zoom_amount") == 0)
        {
            float v = (float)atof(value);
            if (v < -200.0f) v = -200.0f;
            if (v >  200.0f) v =  200.0f;
            g_PcConfig.tpsAimZoom = v;
        }
        else if (strcmp(key, "ots_aim_zoom_amount") == 0)
        {
            float v = (float)atof(value);
            if (v < -200.0f) v = -200.0f;
            if (v >  200.0f) v =  200.0f;
            g_PcConfig.otsAimZoom = v;
        }
        else if (strcmp(key, "ots_fov") == 0)
        {
            float v = (float)atof(value);
            if (v < 40.0f)  v = 40.0f;
            if (v > 140.0f) v = 140.0f;
            g_PcConfig.otsFov = v;
        }
        else if (strcmp(key, "tps_rest_x") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.tpsRestX = v; }
        else if (strcmp(key, "tps_rest_y") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.tpsRestY = v; }
        else if (strcmp(key, "tps_aim_x")  == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.tpsAimX  = v; }
        else if (strcmp(key, "tps_aim_y")  == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.tpsAimY  = v; }
        else if (strcmp(key, "ots_rest_x") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.otsRestX = v; }
        else if (strcmp(key, "ots_rest_y") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.otsRestY = v; }
        else if (strcmp(key, "ots_aim_x")  == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.otsAimX  = v; }
        else if (strcmp(key, "ots_aim_y")  == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.otsAimY  = v; }
        else if (strcmp(key, "tps_aim_zoom") == 0)
        {
            /* Superseded by the tps_aim_zoom_amount slider. Kept so an existing
             * config that still carries the old on/off key lands on the matching
             * end of the new range instead of silently reverting to the default.
             * The old "on" full zoom is the 100% (default) position; 200% is a
             * new, deeper 2x zoom that the checkbox never reached. */
            g_PcConfig.tpsAimZoom = (atoi(value) != 0) ? 100.0f : 0.0f;
        }
        else if (strcmp(key, "tps_fov") == 0)
        {
            float v = (float)atof(value);
            if (v < 40.0f)  v = 40.0f;
            if (v > 140.0f) v = 140.0f;
            g_PcConfig.tpsFov = v;
        }
        else if (strcmp(key, "fps_head_x") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.fpsHeadX = v; }
        else if (strcmp(key, "fps_head_y") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.fpsHeadY = v; }
        else if (strcmp(key, "fps_head_z") == 0) { int v = atoi(value); if (v < -20000) v = -20000; if (v > 20000) v = 20000; g_PcConfig.fpsHeadZ = v; }
        else if (strcmp(key, "fps_gun_x") == 0) { g_PcConfig.fpsGunX = (float)atof(value); }
        else if (strcmp(key, "fps_gun_y") == 0) { g_PcConfig.fpsGunY = (float)atof(value); }
        else if (strcmp(key, "fps_gun_z") == 0) { g_PcConfig.fpsGunZ = (float)atof(value); }
        else if (strcmp(key, "fps_gun_pitch") == 0) { g_PcConfig.fpsGunPitch = (float)atof(value); }
        else if (strcmp(key, "fps_gun_yaw") == 0) { g_PcConfig.fpsGunYaw = (float)atof(value); }
        else if (strcmp(key, "fps_gun_roll") == 0) { g_PcConfig.fpsGunRoll = (float)atof(value); }
        else if (strcmp(key, "fps_melee_swing") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.fpsMeleeSwing = v;
        }
        else if (strcmp(key, "tps_ots_aim") == 0)
        {
            g_PcConfig.tpsOtsAim = (atoi(value) != 0);
        }
        else if (strcmp(key, "tps_camera_collision") == 0)
        {
            g_PcConfig.tpsCameraCollision = (atoi(value) != 0);
        }
        else if (strcmp(key, "crosshair") == 0)
        {
            g_PcConfig.crosshair = (atoi(value) != 0);
        }
        else if (strcmp(key, "crosshair_style") == 0)
        {
            int v = atoi(value);
            if (v < 0) v = 0;
            if (v > 3) v = 3;
            g_PcConfig.crosshairStyle = v;
        }
        else if (strcmp(key, "crosshair_size") == 0)
        {
            float v = (float)atof(value);
            if (v < 25.0f) v = 25.0f;
            if (v > 125.0f) v = 125.0f;
            g_PcConfig.crosshairSize = v;
        }
        else if (strcmp(key, "text_size") == 0)
        {
            float v = (float)atof(value);
            if (v < 100.0f) v = 100.0f;
            if (v > 150.0f) v = 150.0f;
            g_PcConfig.textSize = v;
        }
        else if (strcmp(key, "mouse_cursor") == 0)
        {
            g_PcConfig.mouseCursor = (atoi(value) != 0);
        }
        else if (strcmp(key, "aim_assist") == 0)
        {
            g_PcConfig.aimAssist = (atoi(value) != 0);
        }
        else if (strcmp(key, "altcam_button_sprint") == 0)
        {
            g_PcConfig.altButtonSprint = (atoi(value) != 0);
        }
        else if (strcmp(key, "adsr") == 0)
        {
            g_PcConfig.adsr = (atoi(value) != 0);
        }
        else if (strcmp(key, "audio_output") == 0)
        {
            /* Unknown values map to auto so a hand-edited config can't wedge audio. */
            if      (strcmp(value, "stereo") == 0) g_PcConfig.audioOutput = 1;
            else if (strcmp(value, "quad")   == 0) g_PcConfig.audioOutput = 2;
            else if (strcmp(value, "51")     == 0) g_PcConfig.audioOutput = 3;
            else if (strcmp(value, "71")     == 0) g_PcConfig.audioOutput = 4;
            else if (strcmp(value, "hrtf")   == 0) g_PcConfig.audioOutput = 5;
            else                                   g_PcConfig.audioOutput = 0;
        }
        else if (strcmp(key, "fps_fov") == 0)
        {
            float v = (float)atof(value);
            if (v < 40.0f)  v = 40.0f;
            if (v > 140.0f) v = 140.0f;
            g_PcConfig.fpsFov = v;
        }
        else if (strcmp(key, "fps_vm_fov") == 0)
        {
            g_PcConfig.fpsVmFov = PcCfg_ClampF((float)atof(value), 35.0f, 125.0f);
        }
        else if (strcmp(key, "crt_aspect_trim") == 0)
        {
            float v = (float)atof(value);
            if (v > 0.0f) g_PcConfig.crtAspectTrim = PcCfg_ClampF(v, 0.50f, 1.50f);
        }
        else if (strcmp(key, "world_hscale") == 0)
        {
            float v = (float)atof(value);
            if (v > 0.0f) g_PcConfig.worldHScale = PcCfg_ClampF(v, 0.25f, 2.00f);
        }
        else if (strcmp(key, "world_vscale") == 0)
        {
            float v = (float)atof(value);
            if (v > 0.0f) g_PcConfig.worldVScale = PcCfg_ClampF(v, 0.25f, 2.00f);
        }
        else if (strcmp(key, "pixel_aspect") == 0)
        {
            float v = (float)atof(value);
            if (v > 0.0f) g_PcConfig.pixelAspect = PcCfg_ClampF(v, 0.50f, 2.00f);
        }
        else if (strcmp(key, "world_vshift") == 0)
        {
            g_PcConfig.worldVShift = PcCfg_ClampF((float)atof(value), -60.0f, 60.0f);
        }

        else if (strcmp(key, "cutscene_vshift") == 0)
        {
            g_PcConfig.cutsceneVShift = PcCfg_ClampF((float)atof(value), -60.0f, 60.0f);
        }
        else if (strcmp(key, "display_aspect") == 0)
        {
            g_PcConfig.aspectRaw = (strcmp(value, "raw") == 0 ||
                                    strcmp(value, "accurate") == 0) ? 1 : 0;
        }
        else if (strcmp(key, "reverb_scale") == 0)
        {
            g_PcConfig.reverbScale = (float)atof(value);
        }
        else if (strcmp(key, "immersive_fps_head_tracking") == 0)
        {
            g_PcConfig.immersiveFpsHeadTracking = (atoi(value) != 0);
        }
        else if (strcmp(key, "control_2d") == 0)
        {
            g_PcConfig.control2d = (atoi(value) != 0);
        }
        else if (strcmp(key, "control_2d_snap") == 0)
        {
            g_PcConfig.control2dSnap = (atoi(value) != 0);
        }
        else if (strcmp(key, "minimap") == 0)
        {
            /* 0 = No, 1 = Yes (square only). Coerce any non-zero legacy value
             * (such as old shape 2 = circle) to 1. */
            g_PcConfig.minimap = (atoi(value) != 0) ? 1 : 0;
        }
        else if (strcmp(key, "minimap_prompted") == 0)
        {
            g_PcConfig.minimapPrompted = (atoi(value) != 0) ? 1 : 0;
        }
        else if (strcmp(key, "ray_lighting") == 0)
        {
            g_PcConfig.rayLighting = (atoi(value) != 0) ? 1 : 0;
        }
        else if (strcmp(key, "ray_volumetric") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.5f) v = 1.5f;
            g_PcConfig.rayVolumetric = v;
        }
        else if (strcmp(key, "ray_ssgi") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.5f) v = 1.5f;
            g_PcConfig.raySsgi = v;
        }
        else if (strcmp(key, "ray_ao") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.5f) v = 1.5f;
            g_PcConfig.rayAo = v;
        }
else if (strcmp(key, "enable_plugins") == 0)
        {
            g_PcConfig.enablePlugins = (atoi(value) != 0);
        }
        else if (strcmp(key, "allow_unrecognized_dlls") == 0)
        {
            /* Downgrades ONLY the map-DLL unknown-import verdict to a logged
             * pass (toolchain-drift escape hatch). Flagrant imports and
             * invalid binaries always block. */
            extern int g_DllAllowUnrecognized;
            g_DllAllowUnrecognized = (atoi(value) != 0);
        }
        else if (strcmp(key, "minimap_require_map") == 0)
        {
            /* Area map is always required; recognize legacy key without warning. */
            g_PcConfig.minimapRequireMap = 1;
        }
        else if (strcmp(key, "minimap_show_without_map") == 0)
        {
            /* Minimap always stays hidden without an area map. */
            g_PcConfig.minimapShowWithoutMap = 0;
        }
        else if (strcmp(key, "dream_blur") == 0)
        {
            extern int g_cfg_dreamFeedback;
            g_PcConfig.dreamBlur = (atoi(value) != 0);
            g_cfg_dreamFeedback  = g_PcConfig.dreamBlur;
        }
        else if (strcmp(key, "dream_blur_strength") == 0)
        {
            extern float g_PsxFeedbackDampBlend;
            float v = (float)atof(value);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_PcConfig.dreamBlurStrength = v;
            g_PsxFeedbackDampBlend       = v;
        }
        else if (strcmp(key, "load_screen_min") == 0)
        {
            extern int g_PcLoadScreenMinVblanks;
            float v = (float)atof(value);
            if (v < 0.0f)  v = 0.0f;
            if (v > 10.0f) v = 10.0f;
            g_PcConfig.loadScreenMin = v;
            g_PcLoadScreenMinVblanks = (int)(v * 60.0f + 0.5f);
        }
        else if (strcmp(key, "minimap_scale") == 0)
        {
            float v = (float)atof(value);
            if (v < MINIMAP_SCALE_MIN) v = MINIMAP_SCALE_MIN;
            if (v > MINIMAP_SCALE_MAX) v = MINIMAP_SCALE_MAX;
            g_PcConfig.minimapScale = v;
        }
        else if (strcmp(key, "aniso_level") == 0)
        {
            int v = atoi(value);
            g_PcConfig.anisoLevel = (v < 1) ? 1 : ((v > 16) ? 16 : v);
        }
        else if (strcmp(key, "shadow_resolution") == 0)
        {
            int v = atoi(value);
            g_PcConfig.shadowMapSize = (v < 256) ? 256 : ((v > 8192) ? 8192 : v);
        }
        else if (strcmp(key, "minimap_corner") == 0)
        {
            int v = atoi(value);
            g_PcConfig.minimapCorner = (v < 0) ? 0 : ((v > 3) ? 3 : v);
        }
        else if (strcmp(key, "minimap_shape") == 0)
        {
            /* Deprecated: square is the only minimap shape. Recognize key silently. */
            g_PcConfig.minimapShape = (atoi(value) != 0);
        }
        else if (strcmp(key, "config_version") == 0)
        {
            g_PcConfig.configVersion = atoi(value);
        }
        else if (strcmp(key, "minimap_opacity") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.0f)   v = 0.0f;
            if (v > 100.0f) v = 100.0f;
            g_PcConfig.minimapOpacity = v;
        }
        else if (strcmp(key, "disable_dpad_movement") == 0)
        {
            g_PcConfig.disableDpadMovement = (atoi(value) != 0);
        }
        else if (strcmp(key, "mouse_sensitivity") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.05f) v = 0.05f;
            if (v > 2.0f)  v = 2.0f;
            g_PcConfig.mouseSensitivity = v;
            s_sawMouseSens = 1;
        }
        else if (strcmp(key, "controller_sensitivity") == 0)
        {
            float v = (float)atof(value);
            if (v < 0.1f) v = 0.1f;
            if (v > 4.0f) v = 4.0f;
            g_PcConfig.controllerSensitivity = v;
        }
        else if (strcmp(key, "unlimited_enemies") == 0)
        {
            g_PcConfig.unlimitedEnemies = (atoi(value) != 0);
        }
        else if (strcmp(key, "randomizer") == 0)
        {
            g_PcConfig.randomizer = (atoi(value) != 0);
        }
        else if (strcmp(key, "discord_rich_presence") == 0)
        {
            g_PcConfig.discordRichPresence = (atoi(value) != 0);
        }
        else if (strcmp(key, "discord_app_id") == 0)
        {
            if (strlen(value) < sizeof(g_PcConfig.discordAppId))
            {
                strncpy(g_PcConfig.discordAppId, value, sizeof(g_PcConfig.discordAppId) - 1);
                g_PcConfig.discordAppId[sizeof(g_PcConfig.discordAppId) - 1] = '\0';
            }
        }
        else if (strcmp(key, "retroachievements") == 0)
        {
            g_PcConfig.retroAchievements = atoi(value) ? 1 : 0;
        }
        else if (strcmp(key, "ra_username") == 0)
        {
            if (strlen(value) < sizeof(g_PcConfig.raUsername))
            {
                strncpy(g_PcConfig.raUsername, value, sizeof(g_PcConfig.raUsername) - 1);
                g_PcConfig.raUsername[sizeof(g_PcConfig.raUsername) - 1] = '\0';
            }
        }
        else if (strcmp(key, "ra_token") == 0)
        {
            if (strlen(value) < sizeof(g_PcConfig.raToken))
            {
                strncpy(g_PcConfig.raToken, value, sizeof(g_PcConfig.raToken) - 1);
                g_PcConfig.raToken[sizeof(g_PcConfig.raToken) - 1] = '\0';
            }
        }
        else if (strcmp(key, "ra_spectator") == 0)
        {
            g_PcConfig.raSpectator = (atoi(value) != 0);
        }
        else if (strcmp(key, "ra_hash_override") == 0)
        {
            if (strlen(value) < sizeof(g_PcConfig.raHashOverride))
            {
                strncpy(g_PcConfig.raHashOverride, value,
                        sizeof(g_PcConfig.raHashOverride) - 1);
                g_PcConfig.raHashOverride[sizeof(g_PcConfig.raHashOverride) - 1] = '\0';
            }
        }
        else if (strcmp(key, "ra_sfx") == 0)
        {
            if (strlen(value) < sizeof(g_PcConfig.raSfx))
            {
                strncpy(g_PcConfig.raSfx, value, sizeof(g_PcConfig.raSfx) - 1);
                g_PcConfig.raSfx[sizeof(g_PcConfig.raSfx) - 1] = '\0';
            }
        }
        else if (strcmp(key, "control_styles") == 0)
        {
            /* Game-owned registry list, published for the launcher's dropdown.
             * The game writes it on boot; it reads nothing back. Ignore. */
        }
        else if (strcmp(key, "map") == 0)
        {
            if (strlen(value) > 0 && strlen(value) < sizeof(g_PcConfig.mapName))
            {
                strncpy(g_PcConfig.mapName, value, sizeof(g_PcConfig.mapName) - 1);
                g_PcConfig.mapName[sizeof(g_PcConfig.mapName) - 1] = '\0';
            }
        }
        else if (strncmp(key, "launcher_", 9) == 0)
        {
            /* Launcher-managed keys (launcher_repo_url / _branch / _build) live in
             * this same config.cfg under the "## Launcher" section. The game owns
             * none of them --- ignore silently so they don't hit the unknown-key
             * warning below. */
        }
        else
        {
            /* Control bindings. Per-scheme keys (key_*, pad_*, +_2) optionally
             * carry an "_altcam" suffix selecting the alternate-camera scheme;
             * without it they target classic. Global meta-binds (quicksave /
             * change_cam / swap_shoulder) have no scheme. Table-driven copy. */
            char base[64];
            ControlScheme* scheme = &g_PcConfig.classic;
            size_t klen = strlen(key);
            size_t bi;
            int matched = 0;
            const size_t suflen = 7; /* strlen("_altcam") */

            strncpy(base, key, sizeof(base) - 1);
            base[sizeof(base) - 1] = '\0';
            if (klen > suflen && strcmp(key + klen - suflen, "_altcam") == 0)
            {
                scheme = &g_PcConfig.altcam;
                base[klen - suflen] = '\0';
            }

            for (bi = 0; bi < sizeof(s_SchemeBinds) / sizeof(s_SchemeBinds[0]); bi++)
            {
                if (strcmp(base, s_SchemeBinds[bi].key) == 0)
                {
                    char* field = (char*)scheme + s_SchemeBinds[bi].off;
                    strncpy(field, value, 23);
                    field[23] = '\0';
                    matched = 1;
                    break;
                }
            }
            for (bi = 0; !matched && bi < sizeof(s_GlobalBinds) / sizeof(s_GlobalBinds[0]); bi++)
            {
                if (strcmp(key, s_GlobalBinds[bi].key) == 0)
                {
                    char* field = (char*)&g_PcConfig + s_GlobalBinds[bi].off;
                    strncpy(field, value, 23);
                    field[23] = '\0';
                    matched = 1;
                }
            }
            if (!matched)
                {
                    /* Not a game key and not a keybind: keep it for mods so a map
                     * DLL can read its own settings via Pc_ModConfig_Value. */
                    extern void Pc_ModConfig_Store(const char* k, const char* v);
                    Pc_ModConfig_Store(key, value);
                    fprintf(stderr, "[CONFIG] key '%s' kept for mods\n", key);
                }
        }
    }

    fclose(f);

    /* Unify control schemes: keep classic slot mirrored with altcam so any
     * legacy config or menu lookup sees the unified modern bindings. */
    g_PcConfig.classic = g_PcConfig.altcam;

    /* Configs from before flashlight_mode existed carry only the legacy
     * pp/shadows keys. pp+shadows was the pre-calibration per-pixel look, so
     * it maps to Modern + Shadows --- those users keep the flashlight they had. */
    if (!s_sawFlashlightMode && g_PcConfig.perPixelFlashlight)
    {
        g_PcConfig.flashlightMode = g_PcConfig.flashlightShadows ? 3 : 2;
    }

    /* psx_dither used to carry the dither flag AND the filtering mode in one
     * value, so the two could not be combined. Translate it into the pair when
     * the config has not been written by a build that knows them, and leave the
     * player's look exactly as it was. */
    if (g_PcConfig.psxDither >= 0 && !s_sawDitherKeys)
    {
        switch (g_PcConfig.psxDither)
        {
            case 1:  g_PcConfig.dithering = 1; g_PcConfig.textureFilter = 0; break;
            case 2:  g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 1; break;
            case 3:  g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 2; break;
            case 4:  g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 3; break;
            case 5:  g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 4; break;
            case 6:  g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 5; break;
            case 7:  g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 6; break;
            default: g_PcConfig.dithering = 0; g_PcConfig.textureFilter = 0; break;
        }
        SH_LOG("[CFG] psx_dither = %d migrated to dithering = %d, texture_filter = %d",
               g_PcConfig.psxDither, g_PcConfig.dithering, g_PcConfig.textureFilter);
    }

    /* Default migration: reapply a changed persisted DEFAULT to users still sitting
     * on the previous default, so an improved default reaches everyone on update
     * while a value the player deliberately set is left alone. Each step only fires
     * when the value still equals the OLD default; version-gated so it runs once,
     * then config_version is stamped forward and saved. Absent keys already loaded
     * as the new default, so only a persisted old value needs rewriting. Add a step
     * and bump PC_CONFIG_VERSION whenever a config-written default changes. */
    if (g_PcConfig.configVersion < PC_CONFIG_VERSION)
    {
        char vbuf[24];

        /* v1: vertical FOV default 1.0 -> 1.08 (DuckStation match). */
        if (g_PcConfig.configVersion < 1 &&
            g_PcConfig.worldVScale > 0.999f && g_PcConfig.worldVScale < 1.001f)
        {
            extern float g_PsxWorldVScale;
            g_PcConfig.worldVScale = 1.08f;
            g_PsxWorldVScale       = 1.08f;
            snprintf(vbuf, sizeof(vbuf), "%.2f", g_PcConfig.worldVScale);
            PcConfig_SaveKeyValue("world_vscale", vbuf);
        }

        /* v2: Simple aspect trim 0.98 -> 1.06, so Simple's default shape equals
         * Advanced's (hfov 1.00, vfov 1.08) again. The two diverged once vfov
         * moved to 1.08: a uniform zoom in Simple, a shape change in Advanced.
         * Inert while display_aspect = raw, but migrating it keeps the Control
         * Type toggle round-tripping 1.06 <-> 1.00 for that user too. */
        if (g_PcConfig.configVersion < 2 &&
            g_PcConfig.crtAspectTrim > 0.979f && g_PcConfig.crtAspectTrim < 0.981f)
        {
            extern float g_PsxCrtAspectTrim;
            g_PcConfig.crtAspectTrim = 1.06f;
            g_PsxCrtAspectTrim       = 1.06f;
            snprintf(vbuf, sizeof(vbuf), "%.2f", g_PcConfig.crtAspectTrim);
            PcConfig_SaveKeyValue("crt_aspect_trim", vbuf);
        }

        /* v3: menu_fps_unlock 1 -> 0. Every screen it covers counts cursor
         * movement and input repeat per FRAME, not per second, so a menu running
         * at the display rate moved them several times too fast (reported). The
         * PSX ran all of them on a single vblank. Anyone who wants the smoother
         * menus back sets the key again. */
        if (g_PcConfig.configVersion < 3 && g_PcConfig.menuFpsUnlock == 1)
        {
            g_PcConfig.menuFpsUnlock = 0;
            PcConfig_SaveKeyValue("menu_fps_unlock", "0");
        }

        /* v4: updated default video & flashlight profile matching SH-FPS. */
        if (g_PcConfig.configVersion < 4)
        {
            if (g_PcConfig.dithering == 1 && g_PcConfig.textureFilter == 0)
            {
                g_PcConfig.dithering     = 0;
                g_PcConfig.textureFilter = 4;
                g_PcConfig.psxDither     = 5;
                PcConfig_SaveKeyValue("dithering", "0");
                PcConfig_SaveKeyValue("texture_filter", "4");
                PcConfig_SaveKeyValue("psx_dither", "5");
            }
            if (g_PcConfig.msaaSamples == 0)
            {
                g_PcConfig.msaaSamples = 2;
                PcConfig_SaveKeyValue("msaa", "2");
            }
            if (g_PcConfig.postProcess == 0)
            {
                g_PcConfig.postProcess = 4;
                PcConfig_SaveKeyValue("post_process", "4");
            }
            if (g_PcConfig.fogStrength > 0.999f)
            {
                g_PcConfig.fogStrength = 0.625f;
                PcConfig_SaveKeyValue("fog_strength", "0.625");
            }
            if (g_PcConfig.bulletDecals == 0)
            {
                g_PcConfig.bulletDecals = 1;
                PcConfig_SaveKeyValue("bullet_decals", "1");
            }
            if (g_PcConfig.weatherSimHz == 30)
            {
                g_PcConfig.weatherSimHz = 60;
                PcConfig_SaveKeyValue("weather_sim_hz", "60");
            }
            if (g_PcConfig.flashlightMode == 0)
            {
                g_PcConfig.flashlightMode      = 3;
                g_PcConfig.perPixelFlashlight  = 1;
                g_PcConfig.flashlightShadows   = 1;
                g_PcConfig.flashlightIntensity = 1.70f;
                g_PcConfig.flashlightSize      = 2.40f;
                PcConfig_SaveKeyValue("flashlight_mode", "3");
                PcConfig_SaveKeyValue("per_pixel_flashlight", "1");
                PcConfig_SaveKeyValue("flashlight_shadows", "1");
                PcConfig_SaveKeyValue("flashlight_intensity", "1.70");
                PcConfig_SaveKeyValue("flashlight_size", "2.40");
            }
        }

        /* v5: rescale mouse_sensitivity (legacy 0.20 -> 1.00) and sync default hotkeys. */
        if (g_PcConfig.configVersion < 5)
        {
            if (s_sawMouseSens)
            {
                g_PcConfig.mouseSensitivity = PcCfg_ClampF(g_PcConfig.mouseSensitivity * 5.0f, 0.05f, 2.0f);
                snprintf(vbuf, sizeof(vbuf), "%.3f", g_PcConfig.mouseSensitivity);
                PcConfig_SaveKeyValue("mouse_sensitivity", vbuf);
            }
            if (strcmp(g_PcConfig.keyQuickSave, "F6") == 0)
            {
                snprintf(g_PcConfig.keyQuickSave, sizeof(g_PcConfig.keyQuickSave), "F5");
                PcConfig_SaveKeyValue("key_quicksave", "F5");
            }
            if (strcmp(g_PcConfig.keyQuickLoad, "F7") == 0)
            {
                snprintf(g_PcConfig.keyQuickLoad, sizeof(g_PcConfig.keyQuickLoad), "F9");
                PcConfig_SaveKeyValue("key_quickload", "F9");
            }
            if (strcmp(g_PcConfig.altcam.keyChangeCam, "F9") == 0)
            {
                snprintf(g_PcConfig.classic.keyChangeCam, sizeof(g_PcConfig.classic.keyChangeCam), "F7");
                snprintf(g_PcConfig.altcam.keyChangeCam, sizeof(g_PcConfig.altcam.keyChangeCam), "F7");
                PcConfig_SaveKeyValue("key_change_cam", "F7");
                PcConfig_SaveKeyValue("key_change_cam_altcam", "F7");
            }
        }

        /* v6: free F8 for the Weapon Position Debug Menu by moving default Change Camera F8 -> F7. */
        if (g_PcConfig.configVersion < 6)
        {
            if (strcmp(g_PcConfig.classic.keyChangeCam, "F8") == 0)
            {
                snprintf(g_PcConfig.classic.keyChangeCam, sizeof(g_PcConfig.classic.keyChangeCam), "F7");
                PcConfig_SaveKeyValue("key_change_cam", "F7");
            }
            if (strcmp(g_PcConfig.altcam.keyChangeCam, "F8") == 0)
            {
                snprintf(g_PcConfig.altcam.keyChangeCam, sizeof(g_PcConfig.altcam.keyChangeCam), "F7");
                PcConfig_SaveKeyValue("key_change_cam_altcam", "F7");
            }
        }

        /* v7: lock FPS camera, split Shoot/Interact defaults, add Debug Menu bind, clear removed binds. */
        if (g_PcConfig.configVersion < 7)
        {
            g_PcConfig.controlStyle = 3;
            snprintf(g_PcConfig.classic.keyCross2, sizeof(g_PcConfig.classic.keyCross2), "NONE");
            snprintf(g_PcConfig.altcam.keyCross2, sizeof(g_PcConfig.altcam.keyCross2), "NONE");
            snprintf(g_PcConfig.classic.padCross2, sizeof(g_PcConfig.classic.padCross2), "NONE");
            snprintf(g_PcConfig.altcam.padCross2, sizeof(g_PcConfig.altcam.padCross2), "NONE");
            snprintf(g_PcConfig.classic.keyCycleWeapons, sizeof(g_PcConfig.classic.keyCycleWeapons), "NONE");
            snprintf(g_PcConfig.altcam.keyCycleWeapons, sizeof(g_PcConfig.altcam.keyCycleWeapons), "NONE");
            snprintf(g_PcConfig.classic.padCycleWeapons, sizeof(g_PcConfig.classic.padCycleWeapons), "NONE");
            snprintf(g_PcConfig.altcam.padCycleWeapons, sizeof(g_PcConfig.altcam.padCycleWeapons), "NONE");
            snprintf(g_PcConfig.classic.keyQuickHeal, sizeof(g_PcConfig.classic.keyQuickHeal), "NONE");
            snprintf(g_PcConfig.altcam.keyQuickHeal, sizeof(g_PcConfig.altcam.keyQuickHeal), "NONE");
            snprintf(g_PcConfig.classic.padQuickHeal, sizeof(g_PcConfig.classic.padQuickHeal), "NONE");
            snprintf(g_PcConfig.altcam.padQuickHeal, sizeof(g_PcConfig.altcam.padQuickHeal), "NONE");
            snprintf(g_PcConfig.classic.keyChangeCam, sizeof(g_PcConfig.classic.keyChangeCam), "NONE");
            snprintf(g_PcConfig.altcam.keyChangeCam, sizeof(g_PcConfig.altcam.keyChangeCam), "NONE");
            snprintf(g_PcConfig.classic.padChangeCam, sizeof(g_PcConfig.classic.padChangeCam), "NONE");
            snprintf(g_PcConfig.altcam.padChangeCam, sizeof(g_PcConfig.altcam.padChangeCam), "NONE");
            snprintf(g_PcConfig.classic.keyL2, sizeof(g_PcConfig.classic.keyL2), "NONE");
            snprintf(g_PcConfig.altcam.keyL2, sizeof(g_PcConfig.altcam.keyL2), "NONE");
            snprintf(g_PcConfig.classic.padL2, sizeof(g_PcConfig.classic.padL2), "NONE");
            snprintf(g_PcConfig.altcam.padL2, sizeof(g_PcConfig.altcam.padL2), "NONE");
            snprintf(g_PcConfig.keyQuickOptions, sizeof(g_PcConfig.keyQuickOptions), "NONE");
            snprintf(g_PcConfig.padQuickOptions, sizeof(g_PcConfig.padQuickOptions), "NONE");

            if (g_PcConfig.altcam.keyInteract[0] == '\0' || strcmp(g_PcConfig.altcam.keyInteract, "NONE") == 0)
            {
                snprintf(g_PcConfig.classic.keyInteract, sizeof(g_PcConfig.classic.keyInteract), "F");
                snprintf(g_PcConfig.altcam.keyInteract, sizeof(g_PcConfig.altcam.keyInteract), "F");
            }
            if (g_PcConfig.altcam.padInteract[0] == '\0' || strcmp(g_PcConfig.altcam.padInteract, "NONE") == 0)
            {
                snprintf(g_PcConfig.classic.padInteract, sizeof(g_PcConfig.classic.padInteract), "a");
                snprintf(g_PcConfig.altcam.padInteract, sizeof(g_PcConfig.altcam.padInteract), "a");
            }
            if (g_PcConfig.keyDebugMenu[0] == '\0')
                snprintf(g_PcConfig.keyDebugMenu, sizeof(g_PcConfig.keyDebugMenu), "F8");
            if (g_PcConfig.padDebugMenu[0] == '\0')
                snprintf(g_PcConfig.padDebugMenu, sizeof(g_PcConfig.padDebugMenu), "NONE");

            {
                const char* keys[] = {
                    "control_style",
                    "key_cross_2", "key_cross_2_altcam",
                    "pad_cross_2", "pad_cross_2_altcam",
                    "key_cycle_weapons", "key_cycle_weapons_altcam",
                    "pad_cycle_weapons", "pad_cycle_weapons_altcam",
                    "key_quick_heal", "key_quick_heal_altcam",
                    "pad_quick_heal", "pad_quick_heal_altcam",
                    "key_change_cam", "key_change_cam_altcam",
                    "pad_change_cam", "pad_change_cam_altcam",
                    "key_l2", "key_l2_altcam",
                    "pad_l2", "pad_l2_altcam",
                    "key_quick_options", "pad_quick_options",
                    "key_interact", "key_interact_altcam",
                    "pad_interact", "pad_interact_altcam",
                    "key_debug_menu", "pad_debug_menu",
                };
                const char* vals[] = {
                    "fps",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    g_PcConfig.altcam.keyInteract, g_PcConfig.altcam.keyInteract,
                    g_PcConfig.altcam.padInteract, g_PcConfig.altcam.padInteract,
                    g_PcConfig.keyDebugMenu, g_PcConfig.padDebugMenu,
                };
                PcConfig_SaveKeyValues(keys, vals, (int)(sizeof(keys) / sizeof(keys[0])));
            }
        }

        if (g_PcConfig.configVersion < 8)
        {
            if (g_PcConfig.keyCrouch[0] == '\0')
                snprintf(g_PcConfig.keyCrouch, sizeof(g_PcConfig.keyCrouch), "C");
            if (g_PcConfig.padCrouch[0] == '\0')
                snprintf(g_PcConfig.padCrouch, sizeof(g_PcConfig.padCrouch), "b");
            {
                const char* keys[] = { "key_crouch", "pad_crouch" };
                const char* vals[] = { g_PcConfig.keyCrouch, g_PcConfig.padCrouch };
                PcConfig_SaveKeyValues(keys, vals, 2);
            }
        }

        /* v9: modern twin-stick layout (RB Map, Y Flashlight, X Reload, B Crouch, no L3/R3) + invert_controller_x. */
        if (g_PcConfig.configVersion < 9)
        {
            snprintf(g_PcConfig.classic.padCircle,   sizeof(g_PcConfig.classic.padCircle),   "y");
            snprintf(g_PcConfig.altcam.padCircle,    sizeof(g_PcConfig.altcam.padCircle),    "y");
            snprintf(g_PcConfig.classic.padTriangle, sizeof(g_PcConfig.classic.padTriangle), "rightshoulder");
            snprintf(g_PcConfig.altcam.padTriangle,  sizeof(g_PcConfig.altcam.padTriangle),  "rightshoulder");
            snprintf(g_PcConfig.classic.padReload,   sizeof(g_PcConfig.classic.padReload),   "x");
            snprintf(g_PcConfig.altcam.padReload,    sizeof(g_PcConfig.altcam.padReload),    "x");
            snprintf(g_PcConfig.classic.padL3,       sizeof(g_PcConfig.classic.padL3),       "NONE");
            snprintf(g_PcConfig.altcam.padL3,        sizeof(g_PcConfig.altcam.padL3),        "NONE");
            snprintf(g_PcConfig.classic.padR3,       sizeof(g_PcConfig.classic.padR3),       "NONE");
            snprintf(g_PcConfig.altcam.padR3,        sizeof(g_PcConfig.altcam.padR3),        "NONE");
            snprintf(g_PcConfig.padCrouch,           sizeof(g_PcConfig.padCrouch),           "b");
            {
                char invX[8];
                snprintf(invX, sizeof(invX), "%d", g_PcConfig.invertControllerX ? 1 : 0);
                const char* keys[] = {
                    "pad_circle", "pad_circle_altcam",
                    "pad_triangle", "pad_triangle_altcam",
                    "pad_reload", "pad_reload_altcam",
                    "pad_l3", "pad_l3_altcam",
                    "pad_r3", "pad_r3_altcam",
                    "pad_crouch",
                    "invert_controller_x"
                };
                const char* vals[] = {
                    "y", "y",
                    "rightshoulder", "rightshoulder",
                    "x", "x",
                    "NONE", "NONE",
                    "NONE", "NONE",
                    "b",
                    invX
                };
                PcConfig_SaveKeyValues(keys, vals, (int)(sizeof(keys) / sizeof(keys[0])));
            }
        }

        g_PcConfig.configVersion = PC_CONFIG_VERSION;
        snprintf(vbuf, sizeof(vbuf), "%d", g_PcConfig.configVersion);
        PcConfig_SaveKeyValue("config_version", vbuf);
    }

    PcConfig_LoadWeaponOffsets();

    fprintf(stderr, "[CONFIG] Resolution: %dx%d, Fullscreen: %d, DisableCulling: %d, Map: %s\n",
            g_PcConfig.windowWidth, g_PcConfig.windowHeight,
            g_PcConfig.fullscreen, g_PcConfig.disableCulling, g_PcConfig.mapName);
}

/* Rewrite (or append) a single `key = value` line in the loaded config file,
 * preserving every other line and comment. */
/* Echo the config file as it was actually read, so a user-submitted log says
 * what the run was configured with instead of us guessing. Dumps the raw lines
 * rather than the parsed struct on purpose: it costs nothing to maintain as
 * keys come and go, and it also shows keys we do NOT parse, which is how a
 * typo in someone's config becomes visible instead of silently doing nothing.
 * ra_token is redacted -- logs get posted in public issues. */
void PcConfig_LogEffective(const char* path)
{
    FILE* f = fopen(path, "r");
    char  line[512];
    int   n = 0;

    if (f == NULL)
    {
        SH_DBG("[CFG] %s not found -- every setting is at its compiled-in default", path);
        return;
    }

    SH_DBG("[CFG] ---- %s ----", path);
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char* p = line;
        char* e;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';' || *p == '\r' ||
            *p == '\n' || *p == '\0')
            continue;
        e = p + strlen(p);
        while (e > p && (e[-1] == '\r' || e[-1] == '\n' ||
                         e[-1] == ' ' || e[-1] == '\t'))
            *--e = '\0';
        if (*p == '\0')
            continue;
        if (strncmp(p, "ra_token", 8) == 0)
            SH_DBG("[CFG] ra_token = <redacted>");
        else
            SH_DBG("[CFG] %s", p);
        n++;
    }
    fclose(f);
    SH_DBG("[CFG] ---- %d setting(s) ----", n);
}

void PcConfig_SaveKeyValues(const char* const* keys, const char* const* values, int count)
{
    /* Big enough to hold the whole config with headroom: the file grows as new
     * settings are toggled (each unknown key appends a line), and any line past
     * this cap would be dropped on the next save --- silently resetting those keys
     * to their defaults. The full keybind config is ~380 lines already. */
    static char lines[1024][256];
    static char found[256];
    int   n = 0;
    int   i, k;
    FILE* f;

    if (keys == NULL || values == NULL || count <= 0)
        return;
    if (count > (int)sizeof(found))
        count = (int)sizeof(found);
    memset(found, 0, (size_t)count);

    f = fopen(s_configPath, "r");
    if (!f)
        return;
    while (n < (int)(sizeof(lines) / sizeof(lines[0])) &&
           fgets(lines[n], sizeof(lines[n]), f))
        n++;
    fclose(f);

    for (i = 0; i < n; i++)
    {
        char*  p = lines[i];
        char   key[64] = {0};
        char*  eq;
        size_t kl;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';') continue;
        eq = strchr(p, '=');
        if (!eq) continue;
        kl = (size_t)(eq - p);
        if (kl >= sizeof(key)) kl = sizeof(key) - 1;
        strncpy(key, p, kl);
        key[kl] = '\0';
        TrimWhitespace(key);
        for (k = 0; k < count; k++)
        {
            if (!found[k] && keys[k] != NULL && values[k] != NULL && strcmp(key, keys[k]) == 0)
            {
                snprintf(lines[i], sizeof(lines[i]), "%s = %s\n", keys[k], values[k]);
                found[k] = 1;
                break;
            }
        }
    }

    f = fopen(s_configPath, "w");
    if (!f)
        return;
    for (i = 0; i < n; i++)
        fputs(lines[i], f);
    for (k = 0; k < count; k++)
    {
        if (!found[k] && keys[k] != NULL && keys[k][0] != '\0' && values[k] != NULL)
            fprintf(f, "%s = %s\n", keys[k], values[k]);
    }
    fclose(f);
}

/* Custom key binds are not key = value lines, so they get their own writer:
 * drop every existing bind line and its header, then re-append the section.
 * They are written exactly as typed so a bind set can be copied out of the
 * file, pasted into a message, and pasted back. */
void PcConfig_SaveBindLines(const char* const* lines, int count)
{
    static char buf[1024][256];
    int   n = 0;
    int   i;
    FILE* f;

    f = fopen(s_configPath, "r");
    if (!f)
        return;
    while (n < (int)(sizeof(buf) / sizeof(buf[0])) && fgets(buf[n], sizeof(buf[n]), f))
    {
        char* p = buf[n];
        while (*p == 0x20 || *p == 0x09) p++;
        if (strncmp(p, "bind ", 5) == 0 || strncmp(p, "BIND ", 5) == 0)
            continue;
        if (strncmp(p, "# --- Custom key binds", 22) == 0)
            continue;
        n++;
    }
    fclose(f);

    /* Trim trailing blank lines so the section does not drift down the file
     * every time it is rewritten. */
    while (n > 0)
    {
        char* p = buf[n - 1];
        while (*p == 0x20 || *p == 0x09 || *p == 0x0D || *p == 0x0A) p++;
        if (*p != 0)
            break;
        n--;
    }

    f = fopen(s_configPath, "w");
    if (!f)
        return;
    for (i = 0; i < n; i++)
        fputs(buf[i], f);
    if (count > 0)
    {
        fputs("\n# --- Custom key binds (console: bind / unbind / unbindall) ---\n", f);
        for (i = 0; i < count; i++)
        {
            if (lines[i] != NULL && lines[i][0] != 0)
                fprintf(f, "%s\n", lines[i]);
        }
    }
    fclose(f);
}

void PcConfig_SaveKeyValue(const char* cfgKey, const char* cfgValue)
{
    if (cfgKey == NULL || cfgKey[0] == '\0' || cfgValue == NULL)
        return;
    PcConfig_SaveKeyValues(&cfgKey, &cfgValue, 1);
}

void PcConfig_ApplyXaVolume(float norm)
{
    char buf[16];
    if (norm < 0.0f) norm = 0.0f;
    if (norm > 1.0f) norm = 1.0f;
    g_PcConfig.xaVolume = norm;
    XaPlayer_SetMasterVolume(norm); /* sets g_PcXaVolume + live source gain */
    snprintf(buf, sizeof(buf), "%.3f", norm);
    PcConfig_SaveKeyValue("xa_volume", buf);
}

void PcConfig_ApplyMasterVolume(float norm, int persist)
{
    extern void PsyX_SPUAL_SetMasterVolume(float gain);
    char buf[16];
    if (norm < 0.0f) norm = 0.0f;
    if (norm > 1.0f) norm = 1.0f;
    g_PcConfig.masterVolume = norm;
    g_PcMasterVolume        = norm;
    PsyX_SPUAL_SetMasterVolume(norm);
    if (persist)
    {
        snprintf(buf, sizeof(buf), "%.3f", norm);
        PcConfig_SaveKeyValue("master_volume", buf);
    }
}

/* Rewrite the `map = ...` line. Used by the in-game map-cycle debug keys so the
 * choice persists to the next New Game / launch. */
void PcConfig_SaveMapName(const char* mapName)
{
    if (mapName == NULL || mapName[0] == '\0')
        return;
    PcConfig_SaveKeyValue("map", mapName);
}


/* The controller-configuration screen displays these; nothing writes through
 * them. The pad D-pad is movement owned by PsyCross, not a bindable scheme
 * field, so those bits return "". */
const char* PcConfig_BindName(unsigned short btnFlag, int device, int scheme, int slot)
{
    const ControlScheme* s = (scheme != 0) ? &g_PcConfig.altcam : &g_PcConfig.classic;
    const char*          v = NULL;

#define PICK(BTN)                                                                  \
    (device != 0 ? (slot != 0 ? s->pad##BTN##2 : s->pad##BTN)                      \
                 : (slot != 0 ? s->key##BTN##2 : s->key##BTN))

    switch (btnFlag)
    {
        case 1u << 0:  v = PICK(Select);   break;
        case 1u << 1:  v = PICK(L3);       break;
        case 1u << 2:  v = PICK(R3);       break;
        case 1u << 3:  v = PICK(Start);    break;
        case 1u << 8:  v = PICK(L2);       break;
        case 1u << 9:  v = PICK(R2);       break;
        case 1u << 10: v = PICK(L1);       break;
        case 1u << 11: v = PICK(R1);       break;
        case 1u << 12: v = PICK(Triangle); break;
        case 1u << 13: v = PICK(Circle);   break;
        case 1u << 14: v = PICK(Cross);    break;
        case 1u << 15: v = PICK(Square);   break;
        default:       return "";
    }

#undef PICK

    if (v == NULL || v[0] == '\0' || strcmp(v, "NONE") == 0)
        return "";

    return v;
}

int g_PcBindsGen = 0;

static char* PcConfig_BindFieldIn(s_PcConfig* cfg, const char* key, int scheme, int* outPerScheme)
{
    size_t i;

    if (outPerScheme) *outPerScheme = 0;
    if (key == NULL)
        return NULL;
    for (i = 0; i < sizeof(s_SchemeBinds) / sizeof(s_SchemeBinds[0]); i++)
    {
        if (strcmp(key, s_SchemeBinds[i].key) == 0)
        {
            ControlScheme* sc = (scheme != 0) ? &cfg->altcam : &cfg->classic;
            if (outPerScheme) *outPerScheme = 1;
            return (char*)sc + s_SchemeBinds[i].off;
        }
    }
    for (i = 0; i < sizeof(s_GlobalBinds) / sizeof(s_GlobalBinds[0]); i++)
    {
        if (strcmp(key, s_GlobalBinds[i].key) == 0)
            return (char*)cfg + s_GlobalBinds[i].off;
    }
    return NULL;
}

char* PcConfig_BindField(const char* key, int scheme, int* outPerScheme)
{
    return PcConfig_BindFieldIn(&g_PcConfig, key, scheme, outPerScheme);
}

const char* PcConfig_BindDefault(const char* key, int scheme)
{
    const char* v;

    if (!s_defaultsCaptured) { s_PcConfigDefaults = g_PcConfig; s_defaultsCaptured = 1; }
    v = PcConfig_BindFieldIn(&s_PcConfigDefaults, key, scheme, NULL);
    return v ? v : "";
}

void PcConfig_SaveFpsGunPos(void)
{
    char bX[32], bY[32], bZ[32], bP[32], bYaw[32], bR[32];
    snprintf(bX, sizeof(bX), "%.2f", g_PcConfig.fpsGunX);
    snprintf(bY, sizeof(bY), "%.2f", g_PcConfig.fpsGunY);
    snprintf(bZ, sizeof(bZ), "%.2f", g_PcConfig.fpsGunZ);
    snprintf(bP, sizeof(bP), "%.2f", g_PcConfig.fpsGunPitch);
    snprintf(bYaw, sizeof(bYaw), "%.2f", g_PcConfig.fpsGunYaw);
    snprintf(bR, sizeof(bR), "%.2f", g_PcConfig.fpsGunRoll);

    const char* keys[6] = { "fps_gun_x", "fps_gun_y", "fps_gun_z", "fps_gun_pitch", "fps_gun_yaw", "fps_gun_roll" };
    const char* vals[6] = { bX, bY, bZ, bP, bYaw, bR };
    PcConfig_SaveKeyValues(keys, vals, 6);
}

/* ------------------------------------------------------------------ */
/* Per-Weapon FPS Viewmodel Offsets (User Data/Configs/weapon_offsets.cfg) */
/* ------------------------------------------------------------------ */

#define PC_WEAPON_OFFSETS_PATH "User Data/Configs/weapon_offsets.cfg"

s_PcWeaponOffset g_PcWeaponOffsets[PC_WEAPON_OFFSET_COUNT] = { { 0 } };

static const struct {
    int         itemId;
    const char* section;
    const char* display;
} s_WeaponMeta[PC_WEAPON_OFFSET_COUNT] = {
    { 160, "Handgun",       "Handgun"       }, /* InvItemId_Handgun */
    { 162, "Shotgun",       "Shotgun"       }, /* InvItemId_Shotgun */
    { 161, "HuntingRifle",  "Hunting Rifle" }, /* InvItemId_HuntingRifle */
    { 163, "HyperBlaster",  "Hyper Blaster" }, /* InvItemId_HyperBlaster */
    { 128, "KitchenKnife",  "Kitchen Knife" }, /* InvItemId_KitchenKnife */
    { 129, "SteelPipe",     "Steel Pipe"    }, /* InvItemId_SteelPipe */
    { 132, "RockHammer",    "Rock Hammer"   }, /* InvItemId_Hammer */
    { 135, "Axe",           "Axe"           }, /* InvItemId_Axe */
    { 134, "Katana",        "Katana"        }, /* InvItemId_Katana */
    { 133, "Chainsaw",      "Chainsaw"      }, /* InvItemId_Chainsaw */
    { 130, "RockDrill",     "Rock Drill"    }, /* InvItemId_RockDrill */
};

static int PcCfg_EqNoCase(const char* a, const char* b)
{
    if (!a || !b) return 0;
    while (*a && *b)
    {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static char* PcCfg_Trim(char* s)
{
    char* e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = '\0';
    return s;
}

int PcConfig_WeaponIndexFromItemId(int itemId)
{
    int i;
    for (i = 0; i < PC_WEAPON_OFFSET_COUNT; i++)
    {
        if (s_WeaponMeta[i].itemId == itemId)
            return i;
    }
    return -1;
}

int PcConfig_WeaponItemId(int idx)
{
    if (idx < 0 || idx >= PC_WEAPON_OFFSET_COUNT)
        return -1;
    return s_WeaponMeta[idx].itemId;
}

s_PcWeaponOffset* PcConfig_WeaponOffsetForItemId(int itemId)
{
    int idx = PcConfig_WeaponIndexFromItemId(itemId);
    return (idx >= 0) ? &g_PcWeaponOffsets[idx] : NULL;
}

const char* PcConfig_WeaponOffsetKeyName(int idx)
{
    if (idx < 0 || idx >= PC_WEAPON_OFFSET_COUNT)
        return "";
    return s_WeaponMeta[idx].section;
}

const char* PcConfig_WeaponOffsetDisplayName(int idx)
{
    if (idx < 0 || idx >= PC_WEAPON_OFFSET_COUNT)
        return "";
    return s_WeaponMeta[idx].display;
}

void PcConfig_LoadWeaponOffsets(void)
{
    FILE* f;
    char  line[256];
    int   curIdx = -1;

    memset(g_PcWeaponOffsets, 0, sizeof(g_PcWeaponOffsets));

    f = fopen(PC_WEAPON_OFFSETS_PATH, "r");
    if (!f)
        return;

    while (fgets(line, sizeof(line), f) != NULL)
    {
        char* p = PcCfg_Trim(line);
        size_t len;
        char* eq;
        char* key;
        char* val;
        char* endPtr;
        float fv;

        if (*p == '\0' || *p == '#' || *p == ';')
            continue;

        len = strlen(p);
        if (p[0] == '[' && len >= 2 && p[len - 1] == ']')
        {
            int i;
            p[len - 1] = '\0';
            p = PcCfg_Trim(p + 1);
            curIdx = -1;
            for (i = 0; i < PC_WEAPON_OFFSET_COUNT; i++)
            {
                if (PcCfg_EqNoCase(p, s_WeaponMeta[i].section) ||
                    PcCfg_EqNoCase(p, s_WeaponMeta[i].display))
                {
                    curIdx = i;
                    break;
                }
            }
            continue;
        }

        if (curIdx < 0 || curIdx >= PC_WEAPON_OFFSET_COUNT)
            continue;

        eq = strchr(p, '=');
        if (!eq)
            continue;

        *eq = '\0';
        key = PcCfg_Trim(p);
        val = PcCfg_Trim(eq + 1);
        if (*val == '\0')
            continue;

        endPtr = NULL;
        fv = strtof(val, &endPtr);
        if (endPtr == val)
            continue;

        if      (PcCfg_EqNoCase(key, "hand_x"))     g_PcWeaponOffsets[curIdx].handX     = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "hand_y"))     g_PcWeaponOffsets[curIdx].handY     = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "hand_z"))     g_PcWeaponOffsets[curIdx].handZ     = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "hand_pitch")) g_PcWeaponOffsets[curIdx].handPitch = PcCfg_ClampF(fv, -180.0f, 180.0f);
        else if (PcCfg_EqNoCase(key, "hand_yaw"))   g_PcWeaponOffsets[curIdx].handYaw   = PcCfg_ClampF(fv, -180.0f, 180.0f);
        else if (PcCfg_EqNoCase(key, "hand_roll"))  g_PcWeaponOffsets[curIdx].handRoll  = PcCfg_ClampF(fv, -180.0f, 180.0f);
        else if (PcCfg_EqNoCase(key, "rig_x"))      g_PcWeaponOffsets[curIdx].rigX      = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "rig_y"))      g_PcWeaponOffsets[curIdx].rigY      = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "rig_z"))      g_PcWeaponOffsets[curIdx].rigZ      = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "rig_pitch"))  g_PcWeaponOffsets[curIdx].rigPitch  = PcCfg_ClampF(fv, -180.0f, 180.0f);
        else if (PcCfg_EqNoCase(key, "rig_yaw"))    g_PcWeaponOffsets[curIdx].rigYaw    = PcCfg_ClampF(fv, -180.0f, 180.0f);
        else if (PcCfg_EqNoCase(key, "rig_roll"))   g_PcWeaponOffsets[curIdx].rigRoll   = PcCfg_ClampF(fv, -180.0f, 180.0f);
        else if (PcCfg_EqNoCase(key, "fire_x"))     g_PcWeaponOffsets[curIdx].fireX     = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "fire_y"))     g_PcWeaponOffsets[curIdx].fireY     = PcCfg_ClampF(fv, -120.0f, 120.0f);
        else if (PcCfg_EqNoCase(key, "fire_z"))     g_PcWeaponOffsets[curIdx].fireZ     = PcCfg_ClampF(fv, -120.0f, 120.0f);
    }

    fclose(f);
    SH_DBG("[CONFIG] Loaded weapon offsets from %s", PC_WEAPON_OFFSETS_PATH);
}

int PcConfig_SaveWeaponOffsets(void)
{
    FILE* f;
    int   i;

#ifdef _WIN32
    _mkdir("User Data");
    _mkdir("User Data/Configs");
#else
    mkdir("User Data", 0755);
    mkdir("User Data/Configs", 0755);
#endif

    f = fopen(PC_WEAPON_OFFSETS_PATH, "w");
    if (!f)
    {
        SH_DBG("[CONFIG] Failed to write %s", PC_WEAPON_OFFSETS_PATH);
        return 0;
    }

    fprintf(f, "# Silent Hill FPS Per-Weapon Offsets\n");
    fprintf(f, "# hand_* : weapon position & rotation inside Harry's hand (+X right, +Y up, +Z forward, deg)\n");
    fprintf(f, "# rig_*  : per-weapon arms+weapon delta on top of global fps_gun_* (+X right, +Y up, +Z forward, deg)\n");
    fprintf(f, "# fire_* : muzzle flash & smoke origin relative to FPS weapon hand (+X right, +Y up, +Z forward)\n\n");

    for (i = 0; i < PC_WEAPON_OFFSET_COUNT; i++)
    {
        const s_PcWeaponOffset* o = &g_PcWeaponOffsets[i];
        fprintf(f, "[%s]\n", s_WeaponMeta[i].section);
        fprintf(f, "hand_x = %.2f\n", o->handX);
        fprintf(f, "hand_y = %.2f\n", o->handY);
        fprintf(f, "hand_z = %.2f\n", o->handZ);
        fprintf(f, "hand_pitch = %.2f\n", o->handPitch);
        fprintf(f, "hand_yaw = %.2f\n", o->handYaw);
        fprintf(f, "hand_roll = %.2f\n", o->handRoll);
        fprintf(f, "rig_x = %.2f\n", o->rigX);
        fprintf(f, "rig_y = %.2f\n", o->rigY);
        fprintf(f, "rig_z = %.2f\n", o->rigZ);
        fprintf(f, "rig_pitch = %.2f\n", o->rigPitch);
        fprintf(f, "rig_yaw = %.2f\n", o->rigYaw);
        fprintf(f, "rig_roll = %.2f\n", o->rigRoll);
        fprintf(f, "fire_x = %.2f\n", o->fireX);
        fprintf(f, "fire_y = %.2f\n", o->fireY);
        fprintf(f, "fire_z = %.2f\n\n", o->fireZ);
    }

    fclose(f);
    SH_DBG("[CONFIG] Saved weapon offsets to %s", PC_WEAPON_OFFSETS_PATH);
    return 1;
}


