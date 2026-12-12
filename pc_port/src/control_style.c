/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Camera / control-style system — see control_style.h.
 *
 * Replaces the old debug-only Numpad-2 TPS toggle. The active style comes from
 * config (control_style), is toggled in-game by the rebindable Change-Camera
 * action (key_change_cam / pad_change_cam) without allow_debug_controls, and is
 * persisted back to config. The registry is published (control_styles) on boot
 * so the launcher lists exactly what this build supports. */
#include "game.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/sys/joy.h"
#include "sh_log.h"
#include "pc_config.h"
#include "control_style.h"
#include <PsyX/PsyX_public.h> /* PsyX_LookupGameControllerMapping / RawControllerBindHeld */

#include <SDL.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

int g_ControlStyle = ControlStyle_Fps;
int g_OtsSide      = 1; /* +1 = right shoulder, -1 = left */
int g_PcFpsCam     = 1; /* 1 = First Person camera active (a subset of g_DebugThirdPersonCam) */

/* Set when entering TPS/OTS from classic so the orbit camera reseeds behind Harry
 * (read + cleared in Pc_TpsCamera_Apply) instead of popping from a stale pose. */
int g_TpsCamNeedsReset = 0;

/* Harry's normalized rotation.vy recorded at Player_ControlFreeze() so
 * Player_ControlUnfreeze() can detect when a script turned Harry even
 * without raising cutscene flags (e.g. street redirect turn-backs). */
s32 g_PcFreezeStartRotY = 0;
int g_PcFreezeRotValid  = 0;

/* Runtime "TPS camera active" flag the camera + player_control code already
 * read. Driven (mirrored) by g_ControlStyle so those read sites stay unchanged.
 * Set for both TPS and OTS (OTS is TPS with a lateral offset). */
extern int g_DebugThirdPersonCam;

static const struct { const char* id; const char* label; } g_ControlStyles[] = {
    { "classic", "Classic (Default)" },
    { "tps",     "Thirdperson Shooter" },
    { "ots",     "Over the Shoulder" },
    { "fps",     "First Person" },
};

int Pc_ControlStyleCount(void)
{
    return (int)(sizeof(g_ControlStyles) / sizeof(g_ControlStyles[0]));
}

const char* Pc_ControlStyleId(int idx)
{
    if (idx < 0 || idx >= Pc_ControlStyleCount()) return "";
    return g_ControlStyles[idx].id;
}

const char* Pc_ControlStyleLabel(int idx)
{
    if (idx < 0 || idx >= Pc_ControlStyleCount()) return "";
    return g_ControlStyles[idx].label;
}

void Pc_ControlStyleSet(int style)
{
    (void)style;

    g_ControlStyle        = ControlStyle_Fps;
    g_DebugThirdPersonCam = 1;
    g_PcFpsCam            = 1;

    /* Apply the unified modern control scheme. */
    {
        extern void Pc_ApplyActiveControlScheme(void);
        Pc_ApplyActiveControlScheme();
    }

    /* Persist so the choice survives a restart and the launcher reflects it.
     * Mouse capture is managed per-frame in Pc_ControlStyleUpdate. */
    PcConfig_SaveKeyValue("control_style", Pc_ControlStyleId(ControlStyle_Fps));
}

/* Publish only First Person as the supported camera style. */
static void Pc_ControlStylePublish(void)
{
    PcConfig_SaveKeyValue("control_styles", "fps:First Person");
}

void Pc_ControlStyleInit(void)
{
    g_ControlStyle        = ControlStyle_Fps;
    g_DebugThirdPersonCam = 1;
    g_PcFpsCam            = 1;

    /* Apply the unified modern control scheme at boot. */
    {
        extern void Pc_ApplyActiveControlScheme(void);
        Pc_ApplyActiveControlScheme();
    }

    Pc_ControlStylePublish();

    SH_DBG("[CTRLSTYLE] active=%s (fps locked)", Pc_ControlStyleId(ControlStyle_Fps));
}

void Pc_ControlStyle_ReapplyBinds(void)
{
    extern void Pc_ApplyActiveControlScheme(void);
    Pc_ApplyActiveControlScheme();
}

void Pc_ControlStyleUpdate(void)
{
    extern int g_PcConsoleInputActive;
    extern int g_PcQuickOptionsActive;
    extern int g_DebugCamEnabled;
    extern int Pc_DebugMenu_IsOpen(void);
    extern int Pc_DebugMenu_IsTunerMode(void);
    extern int g_PcMapPromptActive;

    const Uint8* keys;
    int          inGameplay;
    int          wantCapture;

    inGameplay = (g_GameWork.gameState == GameState_InGame &&
                  g_SysWork.sysState   == SysState_Gameplay &&
                  !g_PcConsoleInputActive && !g_PcQuickOptionsActive && !g_PcMapPromptActive &&
                  !Pc_DebugMenu_IsOpen() && !Pc_DebugMenu_IsTunerMode());

    keys = SDL_GetKeyboardState(NULL);

    /* Backspace: cycle the aim crosshair — gameplay
     * only. Steps off -> cross (+) -> dot -> circle -> dashes -> off, driving
     * g_PcConfig.crosshair + crosshairStyle, the same gates the draw checks. */
    {
        static const char* const s_chNames[] = { "cross (+)", "dot", "circle", "dashes" };
        static int prevCh = 0;
        int        curCh  = (keys) ? keys[SDL_SCANCODE_BACKSPACE] : 0;
        if (inGameplay && curCh && !prevCh)
        {
            if (!g_PcConfig.crosshair)
            {
                g_PcConfig.crosshair      = 1;
                g_PcConfig.crosshairStyle = 0;
            }
            else if (g_PcConfig.crosshairStyle < 3)
            {
                g_PcConfig.crosshairStyle++;
            }
            else
            {
                g_PcConfig.crosshair = 0;
            }
            SH_DBG_ECHO("[CTRLSTYLE] Crosshair: %s",
                        !g_PcConfig.crosshair ? "off"
                                              : s_chNames[g_PcConfig.crosshairStyle & 3]);
        }
        prevCh = curCh;
    }

    /* Capture the mouse only while actually playing in TPS/OTS — free cursor in
     * menus / pause / console, and also while a cursor-driven puzzle is on screen
     * (those are separate 2D screens; the mouse should drive the puzzle cursor,
     * not the 3D camera, regardless of the active camera mode). */
    {
        extern int Pc_MouseCursor_PuzzleActive(void);
        wantCapture = ((g_DebugThirdPersonCam || g_DebugCamEnabled) && inGameplay && !Pc_MouseCursor_PuzzleActive());
    }
    if ((SDL_GetRelativeMouseMode() == SDL_TRUE) != (wantCapture != 0))
    {
        SDL_SetRelativeMouseMode(wantCapture ? SDL_TRUE : SDL_FALSE);
        /* Drain any accumulated relative motion on the capture transition so the
         * first TPS/OTS frame doesn't jerk the camera by the cursor's menu travel. */
        SDL_GetRelativeMouseState(NULL, NULL);
        /* Leaving relative mode hands the pointer back, so re-apply the window
         * confinement it was standing in for (GitHub #87). */
        PsyX_UpdateMouseConfinement();
    }
}

/* Is any SDL game controller attached? Used by the title screen to decide
 * whether a button hint should name the pad bind as well as the key one. Not a
 * "which device is active" signal -- SDL has no cheap answer for that -- so
 * callers that need one show both binds and let the player read the relevant
 * half. */
int Pc_ControllerAttached(void)
{
    int i;
    int n = SDL_NumJoysticks();

    for (i = 0; i < n; i++)
    {
        if (SDL_IsGameController(i))
        {
            return 1;
        }
    }
    return 0;
}
