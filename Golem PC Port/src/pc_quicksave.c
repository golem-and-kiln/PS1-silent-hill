/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Quick Save / Quick Load keys (default F6/F8; rebindable via config
 * key_quicksave/key_quickload). Always active — not gated behind
 * allow_debug_controls. Opens the original save/load screens through the
 * same sequence the in-game save point (game_sys_states.c) and inventory
 * save path (item_screens_2.c case 24) use, so screen assets are loaded
 * before the state switch. */
#include "game.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/screen/screen_draw.h"
#include "bodyprog/game_boot/game_boot.h"
#include "bodyprog/memcard.h"
#include "bodyprog/sound/sound_system.h"
#include "main/fsqueue.h"
#include "sh_log.h"
#include "pc_config.h"
#include "pc_rando.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif
#include <SDL.h>

/* A boss fight is the one place a quick save can strand a run: the save records
 * the player mid-arena, and reloading it drops them back into a fight they may
 * have entered with no health or ammo, with no way back out. The original game
 * has no save point inside a boss chamber for the same reason.
 *
 * Keyed on a LIVE boss actor rather than the map/room, so it covers every boss
 * without a hand-maintained room table, and lifts by itself the moment the boss
 * dies — the walk back out of the chamber stays saveable. Quick LOAD is left
 * alone: getting out is never the problem. */
static int Pc_QuickSave_BossActive(void)
{
    static const unsigned char s_bossCharas[] = {
        Chara_SplitHead,    /* school basement / sewer */
        Chara_Floatstinger, /* Central Silent Hill otherworld */
        Chara_Twinfeeler,   /* Old Silent Hill */
        Chara_Bloodsucker,  /* sewers */
        Chara_Incubus,      /* Nowhere, final */
        Chara_MonsterCybil, /* amusement park carousel */
        Chara_Incubator     /* Nowhere, final */
    };

    int i;

    for (i = 0; i < NPC_COUNT_MAX; i++)
    {
        const s_SubCharacter* npc = &g_SysWork.npcs[i];
        int                   b;

        if (npc->health <= Q12(0.0f))
        {
            continue;
        }

        for (b = 0; b < (int)(sizeof(s_bossCharas) / sizeof(s_bossCharas[0])); b++)
        {
            if (npc->model.charaId == s_bossCharas[b])
            {
                return 1;
            }
        }
    }

    return 0;
}

#define SAVE_STATE_MAGIC   0x53544154 /* 'STAT' */
#define SAVE_STATE_VERSION 2

typedef struct {
    uint32_t   magic;
    uint32_t   version;
    s_Savegame savegame;
    s32        playerPos[3];
    s32        playerRot[3];
    s32        camYaw;
    s32        camPitch;
    s32        camAngleY;
} s_PcSaveStateData;

int Pc_SaveState_Exists(void)
{
    FILE* f = fopen("User Data/Save/savestate.bin", "rb");
    if (!f) f = fopen("save/savestate.bin", "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    return 0;
}

int Pc_SaveState_Save(void)
{
    FILE*             f;
    s_PcSaveStateData state;
    extern s32        g_TpsCamYaw, g_TpsCamPitch;

    SysWork_SavegameUpdatePlayer();

    memset(&state, 0, sizeof(state));
    state.magic   = SAVE_STATE_MAGIC;
    state.version = SAVE_STATE_VERSION;
    memcpy(&state.savegame, g_SavegamePtr, sizeof(s_Savegame));
    state.playerPos[0] = g_SysWork.playerWork.player.position.vx;
    state.playerPos[1] = g_SysWork.playerWork.player.position.vy;
    state.playerPos[2] = g_SysWork.playerWork.player.position.vz;
    state.playerRot[0] = g_SysWork.playerWork.player.rotation.vx;
    state.playerRot[1] = g_SysWork.playerWork.player.rotation.vy;
    state.playerRot[2] = g_SysWork.playerWork.player.rotation.vz;
    state.camYaw       = g_TpsCamYaw;
    state.camPitch     = g_TpsCamPitch;
    state.camAngleY    = g_SysWork.cameraAngleY;

#if defined(_WIN32)
    _mkdir("User Data");
    _mkdir("User Data/Save");
#endif

    f = fopen("User Data/Save/savestate.bin", "wb");
    if (!f) {
        f = fopen("save/savestate.bin", "wb");
    }
    if (!f) return 0;

    fwrite(&state, sizeof(state), 1, f);
    fclose(f);
    return 1;
}

int Pc_SaveState_Load(void)
{
    FILE*             f;
    s_PcSaveStateData state;
    extern u8         D_800A97D7;
    extern s32        g_TpsCamYaw, g_TpsCamPitch;
    extern int        g_TpsCamNeedsReset;
    size_t            bytesRead;

    f = fopen("User Data/Save/savestate.bin", "rb");
    if (!f) f = fopen("save/savestate.bin", "rb");
    if (!f) return 0;

    memset(&state, 0, sizeof(state));
    bytesRead = fread(&state, 1, sizeof(state), f);
    fclose(f);

    if (bytesRead < sizeof(uint32_t) * 2 || state.magic != SAVE_STATE_MAGIC)
    {
        return 0;
    }

    if (state.version == 1)
    {
        state.camYaw    = state.playerRot[1];
        state.camPitch  = 0;
        state.camAngleY = state.playerRot[1];
    }
    else if (state.version != SAVE_STATE_VERSION)
    {
        return 0;
    }

    /* Restore savegame state into active structures */
    memcpy(&g_GameWork.savegame, &state.savegame, sizeof(s_Savegame));
    g_GameWork.autosave = g_GameWork.savegame;

    /* Release pause freeze frame */
    {
        extern int g_PsxPresentLastFrame;
        extern int g_PcFreezeReleasePending;
        g_PsxPresentLastFrame    = 0;
        g_PcFreezeReleasePending = 0;
    }

    MemCard_SysDisable();
    D_800A97D7 = 1;

    GameBoot_PlayerInit();
    g_SysWork.processFlags = ProcessFlag_LoadSave;

    /* Restore live coordinates and rotations */
    g_SysWork.playerWork.player.position.vx = state.playerPos[0];
    g_SysWork.playerWork.player.position.vy = state.playerPos[1];
    g_SysWork.playerWork.player.position.vz = state.playerPos[2];
    g_SysWork.playerWork.player.rotation.vx = state.playerRot[0];
    g_SysWork.playerWork.player.rotation.vy = state.playerRot[1];
    g_SysWork.playerWork.player.rotation.vz = state.playerRot[2];
    g_SysWork.playerWork.player.headingAngle = (q3_12)state.playerRot[1];

    g_SysWork.cameraAngleY = state.camAngleY;
    g_TpsCamYaw            = state.camYaw;
    g_TpsCamPitch          = state.camPitch;
    g_TpsCamNeedsReset     = 0;

    /* Flush relative mouse motion accumulated during menu/pause so it doesn't bump the view */
    {
        int dummyX, dummyY;
        SDL_GetRelativeMouseState(&dummyX, &dummyY);
    }

    GameBoot_MapLoad(g_SavegamePtr->mapIdx);
    ScreenFade_Start(true, false, false);
    Fs_QueueWaitForEmpty();
    Settings_ScreenAndVolUpdate();
    {
        extern void Pc_QuickSlots_OnSaveLoaded(void);
        Pc_QuickSlots_OnSaveLoaded();
    }
    Game_StateSetNext(GameState_MainLoadScreen);
    return 1;
}

void Pc_QuickSaveLoadUpdate(void)
{
    static SDL_Scancode scSave   = SDL_SCANCODE_UNKNOWN;
    static SDL_Scancode scLoad   = SDL_SCANCODE_UNKNOWN;
    static int          resolved = 0;
    static int          prevSave = 0;
    static int          prevLoad = 0;

    extern int g_PcConsoleInputActive;

    const Uint8* keys;
    int          curSave;
    int          curLoad;

    if (resolved != g_PcBindsGen + 1) {
        scSave   = SDL_GetScancodeFromName(g_PcConfig.keyQuickSave);
        scLoad   = SDL_GetScancodeFromName(g_PcConfig.keyQuickLoad);
        resolved = g_PcBindsGen + 1;
    }

    /* A randomizer run cannot be saved or reloaded. */
    if (Pc_Rando_Active())
        return;

    keys = SDL_GetKeyboardState(NULL);
    if (keys == NULL)
        return;

    curSave = (scSave != SDL_SCANCODE_UNKNOWN) ? keys[scSave] : 0;
    curLoad = (scLoad != SDL_SCANCODE_UNKNOWN) ? keys[scLoad] : 0;

    /* PsyCross owns Ctrl+<key> for its renderer diagnostics, and these binds
     * read the same raw key state, so a Ctrl shortcut on a key that is also
     * bound here would fire both. The edge state below still tracks the
     * physical key, so releasing Ctrl mid-hold cannot fake a new press. */
    if (SDL_GetModState() & KMOD_CTRL)
    {
        prevSave = curSave;
        prevLoad = curLoad;
        return;
    }

    /* Gameplay only: not menus, not cutscenes/map events, not while the
     * console input line is open. */
    if (g_GameWork.gameState == GameState_InGame &&
        g_SysWork.sysState == SysState_Gameplay &&
        !g_PcConsoleInputActive)
    {
        if (curSave && !prevSave && Pc_QuickSave_BossActive()) {
            SH_DBG_ECHO("Can't save state during a boss fight");
        } else if (curSave && !prevSave) {
            SH_DBG("[QUICK] saving state (%s)", g_PcConfig.keyQuickSave);
            if (Pc_SaveState_Save()) {
                SH_DBG_ECHO("State saved");
                SD_Call(4);
            }
        } else if (curLoad && !prevLoad) {
            SH_DBG("[QUICK] loading state (%s)", g_PcConfig.keyQuickLoad);
            if (Pc_SaveState_Exists()) {
                SD_Call(4);
                Pc_SaveState_Load();
            } else {
                SH_DBG_ECHO("No save state found");
            }
        }
    }

    prevSave = curSave;
    prevLoad = curLoad;
}
