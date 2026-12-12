/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * pc_debug_menu.c - In-Game Debug Popup Menu (F8) and Debug Session Lifecycle
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <PsyX/common/glad.h>

#include "stb_truetype.h"

#include "game.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/game_boot/game_boot.h"
#include "bodyprog/items.h"
#include "bodyprog/item_screens.h"
#include "bodyprog/math/math.h"
#include "bodyprog/savegame.h"
#include "bodyprog/screen/screen_data.h"
#include "bodyprog/screen/screen_draw.h"
#include "bodyprog/sound/sfx_id_enum.h"
#include "bodyprog/sound/sound_system.h"
#include "main/fsqueue.h"

#include "pc_debug_menu.h"
#include "pc_mouse_cursor.h"
#include "pc_config.h"
#include "pc_cheats.h"
#include "sh_log.h"

/* Globals from game_main.c */
extern int g_PcGodMode;
extern int g_PcInfiniteAmmo;

/* ------------------------------------------------------------------ */
/* Debug Session & Lifecycle                                          */
/* ------------------------------------------------------------------ */

void Pc_Debug_ApplyLoadout(void)
{
    s_InventoryItem* items;
    int idx = 0;

    if (!g_SavegamePtr)
        return;

    items = g_SavegamePtr->items;
    memset(items, 0, sizeof(g_SavegamePtr->items));

    /* Portable equipment */
    items[idx].id_0 = InvItemId_Flashlight;     items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_PocketRadio;    items[idx++].count_1 = 1;

    /* All Melee Weapons */
    items[idx].id_0 = InvItemId_KitchenKnife;   items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_SteelPipe;      items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_Hammer;         items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_Axe;            items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_Katana;         items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_Chainsaw;       items[idx++].count_1 = 1;
    items[idx].id_0 = InvItemId_RockDrill;      items[idx++].count_1 = 1;

    /* All Firearms (count is loaded clip rounds) */
    items[idx].id_0 = InvItemId_Handgun;        items[idx++].count_1 = 15;
    items[idx].id_0 = InvItemId_Shotgun;        items[idx++].count_1 = 6;
    items[idx].id_0 = InvItemId_HuntingRifle;   items[idx++].count_1 = 6;
    items[idx].id_0 = InvItemId_HyperBlaster;   items[idx++].count_1 = 1;

    /* Ammunition */
    items[idx].id_0 = InvItemId_HandgunBullets; items[idx++].count_1 = 200;
    items[idx].id_0 = InvItemId_ShotgunShells;  items[idx++].count_1 = 100;
    items[idx].id_0 = InvItemId_RifleShells;    items[idx++].count_1 = 100;

    /* Fuel & Health Supplies */
    items[idx].id_0 = InvItemId_GasolineTank;   items[idx++].count_1 = 5;
    items[idx].id_0 = InvItemId_FirstAidKit;    items[idx++].count_1 = 10;
    items[idx].id_0 = InvItemId_HealthDrink;    items[idx++].count_1 = 10;
    items[idx].id_0 = InvItemId_Ampoule;        items[idx++].count_1 = 10;

    /* Unlock HyperBlaster firing check (normally gated on UFO ending) */
    g_SavegamePtr->clearGameEndings |= GameEndingFlag_Ufo;

    /* Initial equipment & device toggles */
    g_SavegamePtr->equippedWeapon   = InvItemId_Handgun;
    g_SavegamePtr->itemToggleFlags |= ItemToggleFlag_RadioOn;
    g_SavegamePtr->itemToggleFlags &= ~ItemToggleFlag_FlashlightOff;

    /* Recount & sort inventory */
    g_SavegamePtr->inventorySlotCount = func_8004F190(g_SavegamePtr);

    /* Setup player combat state */
    g_SysWork.playerCombat.weaponAttack = WEAPON_ATTACK(EquippedWeaponId_Handgun, AttackInputType_Tap);
    g_SysWork.playerWork.player.health  = Q12(100.0f);
    g_SavegamePtr->playerHealth         = Q12(100.0f);

    /* Load handgun model and make visible */
    {
        extern s32 WorldGfx_PlayerPrevHeldItem(s_PlayerCombat* combat);
        extern void func_8003D01C(void);
        WorldGfx_PlayerPrevHeldItem(&g_SysWork.playerCombat);
        func_8003D01C();
    }

    /* Skip opening car wake-up cutscene so player gets instant movement */
    Savegame_EventFlagSet(EventFlag_1);

    /* Unfreeze player movement */
    Player_ControlUnfreeze(true);

    /* Infinite Ammo (God Mode / infinite health disabled by default per user request) */
    g_PcGodMode = 0;
    g_PcInfiniteAmmo = 1;

    SH_DBG("[DEBUG] Applied debug loadout: All weapons, infinite ammo, map0_s00");
}

void Pc_Debug_SpawnSession(void)
{
    int mapId = 0; /* map0_s00 */

    GameBoot_SavegameInitialize(mapId, 1); /* Normal difficulty */
    GameBoot_PlayerInit();
    g_SysWork.processFlags = ProcessFlag_NewGame;
    GameBoot_MapLoad(mapId);
    GameFs_StreamBinLoad();
    SD_Call(Sfx_MenuStartGame);

    Pc_Debug_ApplyLoadout();
}

void Pc_Debug_ResetZone(void)
{
    e_GameState prevState;

    Pc_DebugMenu_Close();

    /* Stop any active audio and radio noise */
    Sd_AudioStop();
    Game_RadioSoundStop();

    /* Reset session state */
    Pc_Debug_SpawnSession();

    /* Position Harry at the starting waypoint */
    Chara_PositionSet(&g_MapOverlayHdr.mapPoints[0]);
    Player_ControlUnfreeze(true);

    /* Reset camera & screen fade */
    vcReturnPreAutoCamWork(true);
    ScreenFade_Start(true, true, false);

    prevState = g_GameWork.gameState;
    g_GameWork.gameStateSteps[0] = 0;
    g_GameWork.gameStateSteps[1] = 0;
    g_GameWork.gameStateSteps[2] = 0;
    g_SysWork.counters_1C[0] = 0;
    g_SysWork.counters_1C[1] = 0;
    g_GameWork.gameStatePrev = prevState;
    g_GameWork.gameState = GameState_MainLoadScreen;
    SysWork_StateSetNext(SysState_Gameplay);

    SH_DBG("[DEBUG] Reset zone reloaded map0_s00");
}

/* ------------------------------------------------------------------ */
/* Debug / Pause Menu UI State                                        */
/* ------------------------------------------------------------------ */

enum { DM_CLOSED = 0, DM_OPENING, DM_SHOWN, DM_CLOSING, DM_TUNER_MODE };

enum {
    DM_BTN_CONTINUE = 0,
    DM_BTN_OPTIONS,
    DM_BTN_GUN_POS,
    DM_BTN_RESET,
    DM_BTN_MAINMENU,
    DM_BTN_EXIT,
    DM_BTN_COUNT
};

static const char* const s_btnLabels[DM_BTN_COUNT] = {
    "CONTINUE",
    "OPTIONS",
    "GUN POSITION (FPS)",
    "RESET ZONE",
    "MAIN MENU",
    "EXIT GAME"
};

int g_PcDebugAimLock = 0;

enum { DM_TAB_WEAPONS = 0, DM_TAB_CHEATS = 1, DM_TAB_DEBUG = 2, DM_TAB_COUNT = 3 };
#define DM_TUNER_SLIDER_COUNT 7
#define DM_LIST_MAX_ROWS      16
#define DM_DD_VISIBLE         10

static int    s_tunerTab = DM_TAB_WEAPONS;
static int    s_tunerAimLockPref = 1;
static int    s_tunerWeaponIdx = 0;
static int    s_tunerTarget = 0;      /* 0 = Weapon in Hand, 1 = Arms + Weapon, 2 = Set Fire Location */
static int    s_tunerFine = 0;        /* 0 = Coarse, 1 = Fine (10x slower) */
static float  s_tunerFineBase[DM_TUNER_SLIDER_COUNT] = { 0 };
static int    s_tunerSel = 0;         /* 0..6 selected slider row */
static int    s_tunerDragSlider = -1; /* 0..6 while dragging, else -1 */
static int    s_tunerReturnToPause = 0;
static Uint32 s_savedNotifyTicks = 0;
static int    s_savedNotifyOk = 1;

static int    s_dmListSel = 0;
static int    s_dmDdRow = -1;
static int    s_dmDdSel = 0;
static int    s_dmDdScroll = 0;

static int    s_previewActive = 0;
static int    s_previewSlot = -1;
static u8     s_previewItemId = 0;
static u8     s_previewOrigEquipped = InvItemId_Unequipped;
static s8     s_previewOrigAttack = NO_VALUE;
static s8     s_previewOrigInvIdx = 0;

typedef struct {
    float l, r, b, t;
} DmRect;

static struct {
    DmRect panel;
    DmRect btnTab[DM_TAB_COUNT];
    DmRect btnClose;
    DmRect btnPrevWep, btnNextWep;
    DmRect btnTargetHand, btnTargetRig, btnTargetFire;
    DmRect btnAimLock, btnFine, btnTestFire;
    DmRect sliderRow[DM_TUNER_SLIDER_COUNT];
    DmRect sliderTrack[DM_TUNER_SLIDER_COUNT];
    DmRect btnReset, btnSave;
    DmRect listRow[DM_LIST_MAX_ROWS];
    int    listRowCount;
    DmRect ddBox;
    DmRect ddItem[DM_DD_VISIBLE];
    int    ddVisibleCount;
    float  uiS;
} s_tgeo;
static int s_tunerGeoValid = 0;

static int    s_phase = DM_CLOSED;
static Uint32 s_phaseStart = 0;
#define DM_OPEN_MS  160u
#define DM_CLOSE_MS 120u

static int s_sel = 0; /* 0 .. DM_BTN_COUNT - 1 */

int g_PcReturnToPauseMenu = 0;

/* GL Resources */
static GLuint s_prog, s_vao, s_vbo;
static GLint  s_locColor;
static int    s_glReady = 0;
static GLuint s_texWhite = 0;

#define DM_GARBAGE 64
static GLuint s_garbage[DM_GARBAGE];
static int    s_garbageCount = 0;

/* stb_truetype font */
static stbtt_fontinfo s_font;
static unsigned char* s_fontData = NULL;
static int            s_fontOk = 0;
static int            s_fontsTried = 0;

/* Baked textures */
static GLuint s_texTitle = 0;
static GLuint s_texBtns[DM_BTN_COUNT] = { 0 };
static GLuint s_texHint = 0;
static int    s_titleW, s_titleH;
static int    s_btnW[DM_BTN_COUNT], s_btnH[DM_BTN_COUNT];
static int    s_hintW, s_hintH;
static int    s_bakedForPx = 0;

/* Mouse hit-test geometry (viewport px, origin bottom-left) */
static float s_vpW = 1920.0f, s_vpH = 1080.0f;
static float s_geoBtnL = 0.0f, s_geoBtnR = 0.0f;
static float s_geoBtn_B[DM_BTN_COUNT] = { 0.0f };
static float s_geoBtn_T[DM_BTN_COUNT] = { 0.0f };
static int   s_geoValid = 0;

static GLuint s_texCursor = 0;

/* ------------------------------------------------------------------ */
/* Public State Helpers                                               */
/* ------------------------------------------------------------------ */

static float* dm_tuner_val_ptr(int sliderIdx)
{
    s_PcWeaponOffset* o;
    if (sliderIdx == 6)
        return &g_PcConfig.fpsVmFov;
    if (s_tunerWeaponIdx < 0 || s_tunerWeaponIdx >= PC_WEAPON_OFFSET_COUNT)
        return NULL;
    o = &g_PcWeaponOffsets[s_tunerWeaponIdx];
    if (s_tunerTarget == 0)
    {
        switch (sliderIdx)
        {
            case 0: return &o->handX;
            case 1: return &o->handY;
            case 2: return &o->handZ;
            case 3: return &o->handPitch;
            case 4: return &o->handYaw;
            case 5: return &o->handRoll;
        }
    }
    else if (s_tunerTarget == 1)
    {
        switch (sliderIdx)
        {
            case 0: return &o->rigX;
            case 1: return &o->rigY;
            case 2: return &o->rigZ;
            case 3: return &o->rigPitch;
            case 4: return &o->rigYaw;
            case 5: return &o->rigRoll;
        }
    }
    else
    {
        switch (sliderIdx)
        {
            case 0: return &o->fireX;
            case 1: return &o->fireY;
            case 2: return &o->fireZ;
        }
    }
    return NULL;
}

static int dm_tuner_active_slider_count(void)
{
    return (s_tunerTarget == 2) ? 3 : DM_TUNER_SLIDER_COUNT;
}

static int dm_tuner_weapon_fire_attack(e_InvItemId id)
{
    switch (id)
    {
        case InvItemId_Handgun:      return WEAPON_ATTACK(EquippedWeaponId_Handgun, AttackInputType_Tap);
        case InvItemId_Shotgun:      return WEAPON_ATTACK(EquippedWeaponId_Shotgun, AttackInputType_Tap);
        case InvItemId_HuntingRifle: return WEAPON_ATTACK(EquippedWeaponId_HuntingRifle, AttackInputType_Tap);
        case InvItemId_Chainsaw:     return WEAPON_ATTACK(EquippedWeaponId_Chainsaw, AttackInputType_Tap);
        case InvItemId_RockDrill:    return WEAPON_ATTACK(EquippedWeaponId_RockDrill, AttackInputType_Tap);
        default:                     return NO_VALUE;
    }
}

static void dm_tuner_test_fire(void)
{
    extern VECTOR3 g_TpsCamFwd;
    extern void func_8006342C(s32 weaponAttack, q3_12 rotY, q3_12 rotX, GsCOORDINATE2* coord);
    e_InvItemId curId = (e_InvItemId)PcConfig_WeaponItemId(s_tunerWeaponIdx);
    s32 weaponAttack = dm_tuner_weapon_fire_attack(curId);
    s32 yaw, pitch, horiz, dx6, dz6, dy6;

    if (weaponAttack == NO_VALUE ||
        g_MapOverlayHdr.unkTable1_4C == NULL ||
        g_MapOverlayHdr.unkTable1Count_50 <= 0)
    {
        Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
        return;
    }

    dx6   = g_TpsCamFwd.vx >> 6;
    dz6   = g_TpsCamFwd.vz >> 6;
    dy6   = g_TpsCamFwd.vy >> 6;
    yaw   = ratan2(g_TpsCamFwd.vx, g_TpsCamFwd.vz);
    horiz = SquareRoot0((u32)(SQUARE(dx6) + SQUARE(dz6)));
    pitch = (horiz != 0 || dy6 != 0) ? ratan2(horiz, dy6) : Q12_ANGLE(90.0f);
    if (pitch < Q12_ANGLE(33.75f))  pitch = Q12_ANGLE(33.75f);
    if (pitch > Q12_ANGLE(146.25f)) pitch = Q12_ANGLE(146.25f);

    func_8006342C(weaponAttack, (q3_12)pitch, (q3_12)yaw, g_SysWork.playerBoneCoords);
    Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
}

static void dm_tuner_abs_bounds(int sliderIdx, float* outMin, float* outMax)
{
    if (sliderIdx == 6)
    {
        *outMin = 35.0f;
        *outMax = 125.0f;
    }
    else
    {
        float m = (sliderIdx < 3) ? 80.0f : 90.0f;
        *outMin = -m;
        *outMax =  m;
    }
}

static void dm_tuner_range(int sliderIdx, float* outMin, float* outMax)
{
    float aMin, aMax;
    dm_tuner_abs_bounds(sliderIdx, &aMin, &aMax);
    if (!s_tunerFine)
    {
        *outMin = aMin;
        *outMax = aMax;
    }
    else
    {
        float halfSpan = (aMax - aMin) * 0.05f;
        float lo = s_tunerFineBase[sliderIdx] - halfSpan;
        float hi = s_tunerFineBase[sliderIdx] + halfSpan;
        if (lo < aMin) lo = aMin;
        if (hi > aMax) hi = aMax;
        *outMin = lo;
        *outMax = hi;
    }
}

static void dm_tuner_capture_fine_base(void)
{
    int i;
    for (i = 0; i < DM_TUNER_SLIDER_COUNT; i++)
    {
        float* p = dm_tuner_val_ptr(i);
        s_tunerFineBase[i] = p ? *p : 0.0f;
    }
}

static float dm_tuner_round2(float v)
{
    return floorf(v * 100.0f + (v >= 0.0f ? 0.5f : -0.5f)) * 0.01f;
}

static void dm_tuner_sync_aim_lock(void)
{
    g_PcDebugAimLock = (s_phase == DM_TUNER_MODE && s_tunerTab == DM_TAB_WEAPONS) ? s_tunerAimLockPref : 0;
}

static int dm_tuner_find_owned_slot(e_InvItemId itemId)
{
    int i, count;
    if (g_SavegamePtr == NULL || itemId == InvItemId_Unequipped || itemId == NO_VALUE)
        return -1;
    count = (int)g_SavegamePtr->inventorySlotCount;
    if (count > INV_ITEM_COUNT_MAX) count = INV_ITEM_COUNT_MAX;
    for (i = 0; i < count; i++)
    {
        if (s_previewActive && i == s_previewSlot)
            continue;
        if (g_SavegamePtr->items[i].id_0 == (u8)itemId)
            return i;
    }
    return -1;
}

static void dm_tuner_remove_preview_slot(void)
{
    int count, i;
    if (!s_previewActive || g_SavegamePtr == NULL)
    {
        s_previewActive = 0;
        s_previewSlot   = -1;
        s_previewItemId = 0;
        return;
    }
    count = (int)g_SavegamePtr->inventorySlotCount;
    if (count > INV_ITEM_COUNT_MAX) count = INV_ITEM_COUNT_MAX;

    if (s_previewSlot >= 0 && s_previewSlot < count &&
        g_SavegamePtr->items[s_previewSlot].id_0 == s_previewItemId)
    {
        for (i = s_previewSlot; i + 1 < count; i++)
        {
            g_SavegamePtr->items[i] = g_SavegamePtr->items[i + 1];
        }
        memset(&g_SavegamePtr->items[count - 1], 0, sizeof(g_SavegamePtr->items[0]));
        g_SavegamePtr->inventorySlotCount = (u8)(count - 1);
    }

    s_previewActive = 0;
    s_previewSlot   = -1;
    s_previewItemId = 0;
}

static void dm_tuner_clear_preview(void)
{
    if (!s_previewActive || g_SavegamePtr == NULL)
        return;

    dm_tuner_remove_preview_slot();

    g_SavegamePtr->equippedWeapon             = s_previewOrigEquipped;
    g_SysWork.playerCombat.weaponAttack       = s_previewOrigAttack;
    g_SysWork.playerCombat.weaponInventoryIdx = s_previewOrigInvIdx;

    {
        extern s32  WorldGfx_PlayerPrevHeldItem(s_PlayerCombat* combat);
        extern void func_8003D01C(void);
        extern void func_8003D03C(void);
        WorldGfx_PlayerPrevHeldItem(&g_SysWork.playerCombat);
        if (g_SysWork.playerCombat.weaponAttack == NO_VALUE)
            func_8003D03C();
        else
            func_8003D01C();
    }
}

static void dm_tuner_equip_weapon_idx(int idx)
{
    e_InvItemId id;
    int         ownedSlot;
    extern s32  WorldGfx_PlayerHeldItemSet(e_InvItemId itemId);
    extern void func_8003D01C(void);

    if (g_SavegamePtr == NULL || idx < 0 || idx >= PC_WEAPON_OFFSET_COUNT)
        return;

    id        = (e_InvItemId)PcConfig_WeaponItemId(idx);
    ownedSlot = dm_tuner_find_owned_slot(id);

    if (ownedSlot >= 0)
    {
        if (s_previewActive)
        {
            dm_tuner_remove_preview_slot();
            ownedSlot = dm_tuner_find_owned_slot(id);
        }
        g_SysWork.playerCombat.weaponInventoryIdx = (s8)ownedSlot;
        g_SavegamePtr->equippedWeapon             = (u8)id;
        g_SysWork.playerCombat.weaponAttack       = (s8)(id - InvItemId_KitchenKnife);
    }
    else
    {
        int count;
        if (!s_previewActive)
        {
            s_previewOrigEquipped = g_SavegamePtr->equippedWeapon;
            s_previewOrigAttack   = g_SysWork.playerCombat.weaponAttack;
            s_previewOrigInvIdx   = g_SysWork.playerCombat.weaponInventoryIdx;
        }
        else
        {
            dm_tuner_remove_preview_slot();
        }

        count = (int)g_SavegamePtr->inventorySlotCount;
        if (count >= 0 && count < INV_ITEM_COUNT_MAX)
        {
            g_SavegamePtr->items[count].id_0    = (u8)id;
            g_SavegamePtr->items[count].count_1 = (id >= InvItemId_Handgun && id <= InvItemId_HyperBlaster) ? 50 : 1;
            g_SavegamePtr->inventorySlotCount   = (u8)(count + 1);
            s_previewSlot                       = count;
            g_SysWork.playerCombat.weaponInventoryIdx = (s8)count;
        }
        else
        {
            s_previewSlot = -1;
        }
        s_previewItemId                     = (u8)id;
        s_previewActive                     = 1;
        g_SavegamePtr->equippedWeapon       = (u8)id;
        g_SysWork.playerCombat.weaponAttack = (s8)(id - InvItemId_KitchenKnife);
    }

    WorldGfx_PlayerHeldItemSet(id);
    func_8003D01C();
}

static void dm_tuner_switch_weapon(int delta)
{
    s_tunerWeaponIdx = (s_tunerWeaponIdx + delta + PC_WEAPON_OFFSET_COUNT) % PC_WEAPON_OFFSET_COUNT;
    dm_tuner_equip_weapon_idx(s_tunerWeaponIdx);
    dm_tuner_capture_fine_base();
    s_tunerDragSlider = -1;
    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
}

static int dm_cheats_build_order(int cpage, int* outIdx, int maxCount)
{
    int n = Pc_Cheats_Count(cpage), i, k = 0;
    for (i = 0; i < n && k < maxCount; i++)
    {
        if (!Pc_Cheats_IsAction(cpage, i))
            outIdx[k++] = i;
    }
    for (i = 0; i < n && k < maxCount; i++)
    {
        if (Pc_Cheats_IsAction(cpage, i))
            outIdx[k++] = i;
    }
    return k;
}

static void dm_tuner_sync_weapon_on_tab(void)
{
    int idx = -1;
    if (g_SavegamePtr != NULL)
        idx = PcConfig_WeaponIndexFromItemId((int)g_SavegamePtr->equippedWeapon);
    if (idx >= 0)
    {
        s_tunerWeaponIdx = idx;
    }
    else
    {
        s_tunerWeaponIdx = 0;
        dm_tuner_equip_weapon_idx(0);
    }
    dm_tuner_capture_fine_base();
}

static void dm_tuner_switch_tab(int newTab)
{
    if (newTab < 0 || newTab >= DM_TAB_COUNT || newTab == s_tunerTab)
        return;

    s_dmDdRow         = -1;
    s_tunerDragSlider = -1;
    if (s_tunerTab == DM_TAB_WEAPONS)
        dm_tuner_clear_preview();

    s_tunerTab  = newTab;
    s_dmListSel = 0;
    dm_tuner_sync_aim_lock();

    if (s_tunerTab == DM_TAB_WEAPONS)
        dm_tuner_sync_weapon_on_tab();

    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
}

static void dm_tuner_enter(void)
{
    s_phase            = DM_TUNER_MODE;
    s_tunerAimLockPref = 1;
    s_tunerDragSlider  = -1;
    s_tunerFine        = 0;
    s_dmListSel        = 0;
    s_dmDdRow          = -1;
    s_tunerGeoValid    = 0;
    s_geoValid         = 0;
    s_savedNotifyTicks = 0;

    dm_tuner_sync_aim_lock();
    if (s_tunerTab == DM_TAB_WEAPONS)
        dm_tuner_sync_weapon_on_tab();

    Pc_MouseCursor_ConsumeClicks();
    Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
}

static void dm_tuner_exit(int toPause)
{
    dm_tuner_clear_preview();
    s_phase           = toPause ? DM_SHOWN : DM_CLOSED;
    s_dmDdRow         = -1;
    s_tunerDragSlider = -1;
    s_tunerGeoValid   = 0;
    s_geoValid        = 0;
    dm_tuner_sync_aim_lock();
    Pc_MouseCursor_ConsumeClicks();
    Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
}

int Pc_DebugMenu_IsOpen(void)
{
    return (s_phase != DM_CLOSED && s_phase != DM_TUNER_MODE);
}

int Pc_DebugMenu_IsTunerMode(void)
{
    return (s_phase == DM_TUNER_MODE);
}

void Pc_DebugMenu_Open(void)
{
    s_phase      = DM_OPENING;
    s_phaseStart = SDL_GetTicks();
    s_sel        = 0;
    Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
}

void Pc_DebugMenu_OpenTuner(void)
{
    s_tunerReturnToPause = 0;
    dm_tuner_enter();
}

void Pc_DebugMenu_Close(void)
{
    if (s_phase == DM_TUNER_MODE)
    {
        dm_tuner_exit(0);
        return;
    }
    if (s_phase != DM_CLOSED && s_phase != DM_CLOSING)
    {
        s_phase      = DM_CLOSING;
        s_phaseStart = SDL_GetTicks();
        Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
    }
}

void Pc_DebugMenu_Toggle(void)
{
    if (Pc_DebugMenu_IsOpen())
        Pc_DebugMenu_Close();
    else
        Pc_DebugMenu_Open();
}

void Pc_DebugMenu_ToggleTuner(void)
{
    if (s_phase == DM_TUNER_MODE)
        dm_tuner_exit(0);
    else if (s_phase == DM_CLOSED)
        Pc_DebugMenu_OpenTuner();
}

void Pc_DebugMenu_OpenOptions(void)
{
    s_phase = DM_CLOSED;
    s_geoValid = 0;
    g_PcReturnToPauseMenu = 1;
    {
        extern void Pc_QuickOptions_Toggle(void);
        Pc_QuickOptions_Toggle();
    }
}

void Pc_DebugMenu_OpenGunPosition(void)
{
    s_tunerTab           = DM_TAB_WEAPONS;
    s_tunerReturnToPause = 1;
    dm_tuner_enter();
}

void Pc_ReturnToMainMenu(void)
{
    s_phase = DM_CLOSED;
    s_geoValid = 0;

    /* Stop active sounds, music, and radio noise */
    Sd_AudioStop();
    Game_RadioSoundStop();

    /* Stop attract demo if active */
    if (g_SysWork.sysFlags & SysFlag_DemoActive)
    {
        Demo_Stop();
    }

    /* Clear any freeze-frame presentation hold */
    {
        extern int g_PsxPresentLastFrame;
        extern int g_PcFreezeReleasePending;
        g_PsxPresentLastFrame    = 0;
        g_PcFreezeReleasePending = 0;
    }

    /* Cancel any God mode / cheats if active */
    g_PcGodMode = 0;
    g_PcInfiniteAmmo = 0;

    /* Unfreeze player movement */
    Player_ControlUnfreeze(true);

    /* Prevent attract demo from immediately firing on main menu */
    {
        extern s8 g_Demo_ReproducedCount;
        g_Demo_ReproducedCount = 2;
    }

    /* Reset system and transition to MainMenu */
    SysWork_Clear();
    sd_work_init();
    Sd_AmbientSfxSet(1);

    GameFs_TitleGfxLoad();
    Fs_QueueWaitForEmpty();
    Joy_Update();

    g_GameWork.gameState = GameState_MainMenu;
    g_GameWork.gameStateSteps[0] = 0;
    g_GameWork.gameStateSteps[1] = 0;
    g_GameWork.gameStateSteps[2] = 0;
    g_SysWork.counters_1C[0] = 0;
    g_SysWork.counters_1C[1] = 0;

    SysWork_StateSetNext(SysState_Gameplay);
    ScreenFade_Start(true, true, false);
    g_ScreenFadeTimestep = Q12(2.0f);

    SH_DBG("[PAUSE MENU] Returned to Main Menu");
}

/* ------------------------------------------------------------------ */
/* GL Primitives                                                      */
/* ------------------------------------------------------------------ */

static GLuint dm_make_shader(GLenum type, const char* src)
{
    GLuint sh = glCreateShader(type);
    GLint  ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512];
        glGetShaderInfoLog(sh, (GLsizei)sizeof(log), NULL, log);
        SH_DBG("[DEBUG MENU] shader failed: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static void dm_gl_init(void)
{
    static const char* vs_src =
        "attribute vec2 a_pos;\n"
        "attribute vec2 a_uv;\n"
        "varying vec2 v_uv;\n"
        "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
    static const char* fs_src =
        "#ifdef GL_ES\n"
        "precision mediump float;\n"
        "#endif\n"
        "varying vec2 v_uv;\n"
        "uniform sampler2D u_tex;\n"
        "uniform vec4 u_color;\n"
        "void main() { gl_FragColor = texture2D(u_tex, v_uv) * u_color; }\n";

    GLuint vs, fs;
    GLint  ok = 0, prevVao = 0, prevBuf = 0, prevProg = 0;

    s_glReady = -1;
    vs = dm_make_shader(GL_VERTEX_SHADER, vs_src);
    fs = dm_make_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs)
        return;

    s_prog = glCreateProgram();
    glAttachShader(s_prog, vs);
    glAttachShader(s_prog, fs);
    glBindAttribLocation(s_prog, 0, "a_pos");
    glBindAttribLocation(s_prog, 1, "a_uv");
    glLinkProgram(s_prog);
    glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok)
    {
        char log[512];
        glGetProgramInfoLog(s_prog, (GLsizei)sizeof(log), NULL, log);
        SH_DBG("[DEBUG MENU] link failed: %s", log);
        glDeleteProgram(s_prog);
        s_prog = 0;
        return;
    }

    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glUseProgram(s_prog);
    glUniform1i(glGetUniformLocation(s_prog, "u_tex"), 0);
    s_locColor = glGetUniformLocation(s_prog, "u_color");
    glUseProgram((GLuint)prevProg);

    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf);
    glGenVertexArrays(1, &s_vao);
    glBindVertexArray(s_vao);
    glGenBuffers(1, &s_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, 6 * 4 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glBindVertexArray((GLuint)prevVao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prevBuf);
    s_glReady = 1;
}

static void dm_upload_into(GLuint* texSlot, const unsigned char* rgba, int w, int h, int nearest)
{
    if (!*texSlot || !glIsTexture(*texSlot))
    {
        glGenTextures(1, texSlot);
        if (!*texSlot)
            return;
        glBindTexture(GL_TEXTURE_2D, *texSlot);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D, *texSlot);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

static GLuint dm_upload_rgba(const unsigned char* rgba, int w, int h)
{
    GLuint t = 0;
    dm_upload_into(&t, rgba, w, h, 0);
    return t;
}

static void dm_gl_pump(void)
{
    int i;
    for (i = 0; i < s_garbageCount; i++)
        glDeleteTextures(1, &s_garbage[i]);
    s_garbageCount = 0;
}

static void dm_retire(GLuint tex)
{
    if (!tex)
        return;
    if (s_garbageCount >= DM_GARBAGE)
        dm_gl_pump();
    s_garbage[s_garbageCount++] = tex;
}

static void dm_quad(GLuint tex, float x0, float yTop, float x1, float yBot,
                    float r, float g, float b, float a)
{
    float v[6][4];
    if (!tex)
        return;
    v[0][0] = x0; v[0][1] = yTop; v[0][2] = 0; v[0][3] = 0;
    v[1][0] = x0; v[1][1] = yBot; v[1][2] = 0; v[1][3] = 1;
    v[2][0] = x1; v[2][1] = yTop; v[2][2] = 1; v[2][3] = 0;
    v[3][0] = x1; v[3][1] = yTop; v[3][2] = 1; v[3][3] = 0;
    v[4][0] = x0; v[4][1] = yBot; v[4][2] = 0; v[4][3] = 1;
    v[5][0] = x1; v[5][1] = yBot; v[5][2] = 1; v[5][3] = 1;
    glUniform4f(s_locColor, r, g, b, a);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(v), v);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

/* ------------------------------------------------------------------ */
/* Fonts & Text Baking                                                */
/* ------------------------------------------------------------------ */

static unsigned char* dm_read_file(const char* path)
{
    FILE* f = fopen(path, "rb");
    long  n;
    unsigned char* buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return NULL; }
    buf = (unsigned char*)malloc((size_t)n);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return NULL; }
    fclose(f);
    return buf;
}

static void dm_fonts_init(void)
{
    static const char* paths[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "gamedata/font/Oswald-Regular.ttf",
        "gamedata/font/BarlowSemiCondensed-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    int i;
    if (s_fontsTried)
        return;
    s_fontsTried = 1;
    for (i = 0; i < (int)(sizeof(paths) / sizeof(paths[0])); i++)
    {
        unsigned char* data = dm_read_file(paths[i]);
        if (!data)
            continue;
        if (stbtt_InitFont(&s_font, data, stbtt_GetFontOffsetForIndex(data, 0)))
        {
            s_fontData = data;
            s_fontOk   = 1;
            return;
        }
        free(data);
    }
    SH_DBG("[DEBUG MENU] no usable font found");
}

static void dm_bake_into(GLuint* texSlot, const char* text, float px, int* outW, int* outH)
{
    const char* p;
    float scale, penX, baseY;
    int   asc, desc, gap, W, H, i, pad = 1, prev = 0;
    unsigned char *cov, *rgba, *scratch;

    if (!s_fontOk || !text || !text[0] || px < 4.0f)
        return;

    scale = stbtt_ScaleForPixelHeight(&s_font, px);
    stbtt_GetFontVMetrics(&s_font, &asc, &desc, &gap);
    H     = (int)ceilf((float)(asc - desc) * scale) + pad * 2;
    baseY = (float)pad + (float)asc * scale;

    penX = (float)pad;
    for (p = text; *p; p++)
    {
        int adv, lsb;
        if (prev)
            penX += scale * (float)stbtt_GetCodepointKernAdvance(&s_font, prev, *p);
        stbtt_GetCodepointHMetrics(&s_font, *p, &adv, &lsb);
        penX += (float)adv * scale;
        prev  = *p;
    }
    W = (int)ceilf(penX) + pad;
    if (W <= 0 || H <= 0)
        return;

    cov  = (unsigned char*)calloc(1, (size_t)W * (size_t)H);
    rgba = (unsigned char*)calloc(1, (size_t)W * (size_t)H * 4u);
    if (!cov || !rgba) { free(cov); free(rgba); return; }

    penX = (float)pad;
    prev = 0;
    for (p = text; *p; p++)
    {
        int adv, lsb, x0, y0, x1, y1, gw, gh;
        if (prev)
            penX += scale * (float)stbtt_GetCodepointKernAdvance(&s_font, prev, *p);
        stbtt_GetCodepointHMetrics(&s_font, *p, &adv, &lsb);
        stbtt_GetCodepointBitmapBox(&s_font, *p, scale, scale, &x0, &y0, &x1, &y1);
        gw = x1 - x0;
        gh = y1 - y0;
        if (gw > 0 && gh > 0)
        {
            int bx = (int)penX + x0;
            int by = (int)baseY + y0;
            scratch = (unsigned char*)malloc((size_t)gw * (size_t)gh);
            if (scratch)
            {
                int r, c;
                stbtt_MakeCodepointBitmap(&s_font, scratch, gw, gh, gw, scale, scale, *p);
                for (r = 0; r < gh; r++)
                {
                    int dy = by + r;
                    if (dy < 0 || dy >= H) continue;
                    for (c = 0; c < gw; c++)
                    {
                        int dx = bx + c;
                        if (dx < 0 || dx >= W) continue;
                        cov[dy * W + dx] = scratch[r * gw + c];
                    }
                }
                free(scratch);
            }
        }
        penX += (float)adv * scale;
        prev  = *p;
    }

    for (i = 0; i < W * H; i++)
    {
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = cov[i];
    }
    free(cov);

    dm_upload_into(texSlot, rgba, W, H, 0);
    free(rgba);
    if (outW) *outW = W;
    if (outH) *outH = H;
}

static GLuint dm_bake(const char* text, float px, int* outW, int* outH)
{
    GLuint tex = 0;
    dm_bake_into(&tex, text, px, outW, outH);
    return tex;
}

static void dm_free_text(void)
{
    int i;
    dm_retire(s_texTitle); s_texTitle = 0;
    for (i = 0; i < DM_BTN_COUNT; i++)
    {
        dm_retire(s_texBtns[i]); s_texBtns[i] = 0;
    }
    dm_retire(s_texHint);  s_texHint  = 0;
}

static void dm_build_white(void)
{
    if (!s_texWhite || !glIsTexture(s_texWhite))
    {
        unsigned char px[4] = { 255, 255, 255, 255 };
        s_texWhite = dm_upload_rgba(px, 1, 1);
    }
}

static int dm_rect_hit(DmRect rc, float x, float y)
{
    return (x >= rc.l && x <= rc.r && y >= rc.b && y <= rc.t);
}

static void dm_tuner_reset_current(void)
{
    int i;
    for (i = 0; i < 6; i++)
    {
        float* p = dm_tuner_val_ptr(i);
        if (p) *p = 0.0f;
    }
    dm_tuner_capture_fine_base();
    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
}

static void dm_tuner_save_all(void)
{
    char fovBuf[32];
    s_savedNotifyOk = PcConfig_SaveWeaponOffsets();
    snprintf(fovBuf, sizeof(fovBuf), "%.2f", g_PcConfig.fpsVmFov);
    PcConfig_SaveKeyValue("fps_vm_fov", fovBuf);
    s_savedNotifyTicks = SDL_GetTicks();
    if (s_savedNotifyTicks == 0) s_savedNotifyTicks = 1;
    Sd_PlaySfx(s_savedNotifyOk ? Sfx_MenuConfirm : Sfx_MenuCancel, 0, 64);
}

static void dm_tuner_nudge_slider(int sliderIdx, float delta)
{
    float* p = dm_tuner_val_ptr(sliderIdx);
    float  aMin, aMax, lo, hi, nv;
    if (!p)
        return;
    dm_tuner_abs_bounds(sliderIdx, &aMin, &aMax);
    nv = dm_tuner_round2(*p + delta);
    if (nv < aMin) nv = aMin;
    if (nv > aMax) nv = aMax;
    *p = nv;

    if (s_tunerFine)
    {
        dm_tuner_range(sliderIdx, &lo, &hi);
        if (nv < lo) s_tunerFineBase[sliderIdx] += (nv - lo);
        else if (nv > hi) s_tunerFineBase[sliderIdx] += (nv - hi);
    }
}

static void dm_tuner_set_slider_from_x(int sliderIdx, float mpx)
{
    float* p = dm_tuner_val_ptr(sliderIdx);
    DmRect tr;
    float  lo, hi, w, t;
    if (!p || sliderIdx < 0 || sliderIdx >= DM_TUNER_SLIDER_COUNT)
        return;
    tr = s_tgeo.sliderTrack[sliderIdx];
    w  = tr.r - tr.l;
    if (w <= 1.0f)
        return;
    t = (mpx - tr.l) / w;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    dm_tuner_range(sliderIdx, &lo, &hi);
    *p = dm_tuner_round2(lo + t * (hi - lo));
}

/* ------------------------------------------------------------------ */
/* Input Handling                                                     */
/* ------------------------------------------------------------------ */

void Pc_DebugMenu_Update(void)
{
    const Uint8* keys = SDL_GetKeyboardState(NULL);
    static int   s_prevEsc = 0, s_prevUp = 0, s_prevDown = 0, s_prevEnter = 0;
    int          curEsc, curUp, curDown, curEnter;
    extern int   g_PcConsoleInputActive;

    if (!keys)
        return;

    if (s_phase == DM_TUNER_MODE)
    {
        static int    s_prevTab = 0, s_prevT = 0, s_prevR = 0, s_prevTestFire = 0;
        static int    s_prevLBrack = 0, s_prevRBrack = 0;
        static int    s_prevPgUp = 0, s_prevPgDn = 0;
        static Uint32 s_repeatLastLeft = 0, s_repeatStartLeft = 0;
        static Uint32 s_repeatLastRight = 0, s_repeatStartRight = 0;
        float mx, my, step;
        float mpx = -1.0f, py = -1.0f;
        int   hasMouse = 0;
        int   lClick, lHeld, rClick, wheel;
        int   curTab, curT, curR, curLBrack, curRBrack, curPgUp, curPgDn, i;
        int   cpage = (s_tunerTab == DM_TAB_DEBUG) ? PC_CHEATS_PAGE_DEBUG : PC_CHEATS_PAGE_CHEATS;
        int   order[DM_LIST_MAX_ROWS];
        int   rowCount = 0;

        if (g_GameWork.gameState != GameState_InGame ||
            (g_SysWork.sysFlags & SysFlag_DemoActive))
        {
            dm_tuner_exit(0);
            s_prevEsc = keys[SDL_SCANCODE_ESCAPE];
            return;
        }

        if (s_tunerTab != DM_TAB_WEAPONS)
        {
            rowCount = dm_cheats_build_order(cpage, order, DM_LIST_MAX_ROWS);
            if (rowCount > 0)
            {
                if (s_dmListSel < 0) s_dmListSel = 0;
                if (s_dmListSel >= rowCount) s_dmListSel = rowCount - 1;
            }
            else
            {
                s_dmListSel = 0;
            }
            if (s_dmDdRow >= rowCount)
                s_dmDdRow = -1;
        }
        else
        {
            s_dmDdRow = -1;
        }

        hasMouse = (s_tunerGeoValid && Pc_MouseCursor_ViewportPos(&mx, &my));
        if (hasMouse)
        {
            mpx = mx * s_vpW;
            py  = (1.0f - my) * s_vpH;
        }
        lClick = Pc_MouseCursor_LeftClicked();
        lHeld  = Pc_MouseCursor_LeftHeld();
        rClick = Pc_MouseCursor_RightClicked();
        wheel  = Pc_MouseCursor_WheelStep();

        curEsc   = keys[SDL_SCANCODE_ESCAPE];
        curUp    = keys[SDL_SCANCODE_UP];
        curDown  = keys[SDL_SCANCODE_DOWN];
        curEnter = keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER];

        /* Open dropdown owns input on Cheats / Debug tabs */
        if (s_tunerTab != DM_TAB_WEAPONS && s_dmDdRow >= 0 && s_dmDdRow < rowCount)
        {
            int realIdx = order[s_dmDdRow];
            int ddCount = Pc_Cheats_ListCount(cpage, realIdx);
            int vis     = (ddCount < DM_DD_VISIBLE) ? ddCount : DM_DD_VISIBLE;

            if (ddCount <= 0)
            {
                s_dmDdRow = -1;
            }
            else
            {
                if ((curEsc && !s_prevEsc) || rClick)
                {
                    Pc_MouseCursor_ConsumeClicks();
                    s_dmDdRow = -1;
                    s_prevEsc = curEsc;
                    s_prevUp = curUp;
                    s_prevDown = curDown;
                    s_prevEnter = curEnter;
                    Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                    return;
                }

                if (curUp && !s_prevUp)
                {
                    s_dmDdSel = (s_dmDdSel + ddCount - 1) % ddCount;
                    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                }
                if (curDown && !s_prevDown)
                {
                    s_dmDdSel = (s_dmDdSel + 1) % ddCount;
                    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                }
                if (s_dmDdSel < s_dmDdScroll) s_dmDdScroll = s_dmDdSel;
                if (s_dmDdSel >= s_dmDdScroll + vis) s_dmDdScroll = s_dmDdSel - vis + 1;

                if (wheel != 0)
                    s_dmDdScroll += (wheel > 0) ? -1 : 1;

                if (s_dmDdScroll > ddCount - vis) s_dmDdScroll = ddCount - vis;
                if (s_dmDdScroll < 0) s_dmDdScroll = 0;
                if (s_dmDdSel < s_dmDdScroll) s_dmDdSel = s_dmDdScroll;
                if (s_dmDdSel >= s_dmDdScroll + vis) s_dmDdSel = s_dmDdScroll + vis - 1;

                if (hasMouse && s_tgeo.ddVisibleCount > 0)
                {
                    int mMoved = Pc_MouseCursor_Moved();
                    if (mMoved || wheel != 0 || lClick)
                    {
                        for (i = 0; i < s_tgeo.ddVisibleCount && i < vis; i++)
                        {
                            if (dm_rect_hit(s_tgeo.ddItem[i], mpx, py))
                            {
                                s_dmDdSel = s_dmDdScroll + i;
                                if (lClick)
                                {
                                    Pc_MouseCursor_ConsumeClicks();
                                    Pc_Cheats_ListSet(cpage, realIdx, s_dmDdSel);
                                    s_dmDdRow = -1;
                                    s_prevEsc = curEsc;
                                    s_prevUp = curUp;
                                    s_prevDown = curDown;
                                    s_prevEnter = curEnter;
                                    return;
                                }
                                break;
                            }
                        }
                    }
                    if (lClick && !dm_rect_hit(s_tgeo.ddBox, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        s_dmDdRow = -1;
                        s_prevEsc = curEsc;
                        s_prevUp = curUp;
                        s_prevDown = curDown;
                        s_prevEnter = curEnter;
                        Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                        return;
                    }
                }

                if (curEnter && !s_prevEnter)
                {
                    Pc_Cheats_ListSet(cpage, realIdx, s_dmDdSel);
                    s_dmDdRow = -1;
                }

                s_prevEsc   = curEsc;
                s_prevUp    = curUp;
                s_prevDown  = curDown;
                s_prevEnter = curEnter;
                return;
            }
        }

        if (curEsc && !s_prevEsc)
        {
            dm_tuner_exit(s_tunerReturnToPause);
            s_prevEsc = curEsc;
            return;
        }
        s_prevEsc = curEsc;

        /* Drag continuation on Weapons tab */
        if (s_tunerTab == DM_TAB_WEAPONS && s_tunerDragSlider >= 0)
        {
            if (hasMouse && lHeld)
                dm_tuner_set_slider_from_x(s_tunerDragSlider, mpx);
            else if (!lHeld)
                s_tunerDragSlider = -1;
        }
        else if (!lHeld)
        {
            s_tunerDragSlider = -1;
        }

        /* Shared top bar clicks (Close + Tabs) */
        if (hasMouse && lClick)
        {
            if (dm_rect_hit(s_tgeo.btnClose, mpx, py))
            {
                Pc_MouseCursor_ConsumeClicks();
                dm_tuner_exit(s_tunerReturnToPause);
                return;
            }
            for (i = 0; i < DM_TAB_COUNT; i++)
            {
                if (dm_rect_hit(s_tgeo.btnTab[i], mpx, py))
                {
                    Pc_MouseCursor_ConsumeClicks();
                    dm_tuner_switch_tab(i);
                    s_prevUp = curUp;
                    s_prevDown = curDown;
                    s_prevEnter = curEnter;
                    return;
                }
            }
        }

        /* PageUp / PageDown switch tabs everywhere */
        curPgUp = keys[SDL_SCANCODE_PAGEUP];
        curPgDn = keys[SDL_SCANCODE_PAGEDOWN];
        if (curPgUp && !s_prevPgUp)
            dm_tuner_switch_tab((s_tunerTab + DM_TAB_COUNT - 1) % DM_TAB_COUNT);
        else if (curPgDn && !s_prevPgDn)
            dm_tuner_switch_tab((s_tunerTab + 1) % DM_TAB_COUNT);
        s_prevPgUp = curPgUp;
        s_prevPgDn = curPgDn;

        curTab = keys[SDL_SCANCODE_TAB];
        if (s_tunerTab == DM_TAB_WEAPONS)
        {
            int activeCount = dm_tuner_active_slider_count();
            int curTestFire = (keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_F]) ? 1 : 0;
            step = s_tunerFine ? 0.1f : 1.0f;

            if (s_tunerSel >= activeCount)
                s_tunerSel = activeCount - 1;

            if (hasMouse)
            {
                if (lClick)
                {
                    if (dm_rect_hit(s_tgeo.btnPrevWep, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        dm_tuner_switch_weapon(-1);
                    }
                    else if (dm_rect_hit(s_tgeo.btnNextWep, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        dm_tuner_switch_weapon(1);
                    }
                    else if (dm_rect_hit(s_tgeo.btnTargetHand, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        if (s_tunerTarget != 0)
                        {
                            s_tunerTarget = 0;
                            dm_tuner_capture_fine_base();
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                        }
                    }
                    else if (dm_rect_hit(s_tgeo.btnTargetRig, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        if (s_tunerTarget != 1)
                        {
                            s_tunerTarget = 1;
                            dm_tuner_capture_fine_base();
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                        }
                    }
                    else if (dm_rect_hit(s_tgeo.btnTargetFire, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        if (s_tunerTarget != 2)
                        {
                            s_tunerTarget = 2;
                            if (s_tunerSel >= 3)
                                s_tunerSel = 0;
                            dm_tuner_capture_fine_base();
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                        }
                    }
                    else if (s_tunerTarget == 2 && dm_rect_hit(s_tgeo.btnTestFire, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        dm_tuner_test_fire();
                    }
                    else if (dm_rect_hit(s_tgeo.btnAimLock, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        s_tunerAimLockPref = !s_tunerAimLockPref;
                        dm_tuner_sync_aim_lock();
                        Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                    }
                    else if (dm_rect_hit(s_tgeo.btnFine, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        s_tunerFine = !s_tunerFine;
                        if (s_tunerFine)
                            dm_tuner_capture_fine_base();
                        Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                    }
                    else if (dm_rect_hit(s_tgeo.btnReset, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        dm_tuner_reset_current();
                    }
                    else if (dm_rect_hit(s_tgeo.btnSave, mpx, py))
                    {
                        Pc_MouseCursor_ConsumeClicks();
                        dm_tuner_save_all();
                    }
                    else
                    {
                        for (i = 0; i < activeCount; i++)
                        {
                            if (dm_rect_hit(s_tgeo.sliderRow[i], mpx, py))
                            {
                                Pc_MouseCursor_ConsumeClicks();
                                s_tunerSel        = i;
                                s_tunerDragSlider = i;
                                dm_tuner_set_slider_from_x(i, mpx);
                                break;
                            }
                        }
                    }
                }

                if (rClick)
                {
                    for (i = 0; i < activeCount; i++)
                    {
                        if (dm_rect_hit(s_tgeo.sliderRow[i], mpx, py))
                        {
                            float* p   = dm_tuner_val_ptr(i);
                            float  def = (i == 6) ? PC_FPS_VM_FOV_DEFAULT : 0.0f;
                            Pc_MouseCursor_ConsumeClicks();
                            if (p) *p = def;
                            s_tunerFineBase[i] = def;
                            s_tunerSel         = i;
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                            break;
                        }
                    }
                }

                if (wheel != 0)
                {
                    for (i = 0; i < activeCount; i++)
                    {
                        if (dm_rect_hit(s_tgeo.sliderRow[i], mpx, py))
                        {
                            s_tunerSel = i;
                            dm_tuner_nudge_slider(i, (float)wheel * step);
                            break;
                        }
                    }
                }
            }

            if (s_tunerTarget == 2 && curTestFire && !s_prevTestFire)
                dm_tuner_test_fire();
            s_prevTestFire = curTestFire;

            /* Weapons-tab keyboard shortcuts */
            if (curTab && !s_prevTab)
            {
                s_tunerFine = !s_tunerFine;
                if (s_tunerFine)
                    dm_tuner_capture_fine_base();
                Sd_PlaySfx(Sfx_MenuMove, 0, 64);
            }
            s_prevTab = curTab;

            curT = keys[SDL_SCANCODE_T];
            if (curT && !s_prevT)
            {
                s_tunerAimLockPref = !s_tunerAimLockPref;
                dm_tuner_sync_aim_lock();
                Sd_PlaySfx(Sfx_MenuMove, 0, 64);
            }
            s_prevT = curT;

            curLBrack = keys[SDL_SCANCODE_LEFTBRACKET];
            curRBrack = keys[SDL_SCANCODE_RIGHTBRACKET];
            if (curLBrack && !s_prevLBrack) dm_tuner_switch_weapon(-1);
            if (curRBrack && !s_prevRBrack) dm_tuner_switch_weapon(1);
            s_prevLBrack = curLBrack;
            s_prevRBrack = curRBrack;

            if (curUp && !s_prevUp)
            {
                s_tunerSel = (s_tunerSel + activeCount - 1) % activeCount;
                Sd_PlaySfx(Sfx_MenuMove, 0, 64);
            }
            if (curDown && !s_prevDown)
            {
                s_tunerSel = (s_tunerSel + 1) % activeCount;
                Sd_PlaySfx(Sfx_MenuMove, 0, 64);
            }
            s_prevUp   = curUp;
            s_prevDown = curDown;

            {
                Uint32 now = SDL_GetTicks();
                if (keys[SDL_SCANCODE_LEFT])
                {
                    if (s_repeatStartLeft == 0)
                    {
                        s_repeatStartLeft = s_repeatLastLeft = now;
                        dm_tuner_nudge_slider(s_tunerSel, -step);
                    }
                    else if (now - s_repeatStartLeft > 240u && now - s_repeatLastLeft > 35u)
                    {
                        s_repeatLastLeft = now;
                        dm_tuner_nudge_slider(s_tunerSel, -step);
                    }
                }
                else
                {
                    s_repeatStartLeft = 0;
                }

                if (keys[SDL_SCANCODE_RIGHT])
                {
                    if (s_repeatStartRight == 0)
                    {
                        s_repeatStartRight = s_repeatLastRight = now;
                        dm_tuner_nudge_slider(s_tunerSel, step);
                    }
                    else if (now - s_repeatStartRight > 240u && now - s_repeatLastRight > 35u)
                    {
                        s_repeatLastRight = now;
                        dm_tuner_nudge_slider(s_tunerSel, step);
                    }
                }
                else
                {
                    s_repeatStartRight = 0;
                }
            }

            curR = keys[SDL_SCANCODE_R];
            if (curR && !s_prevR)
                dm_tuner_reset_current();
            s_prevR = curR;

            if (curEnter && !s_prevEnter)
                dm_tuner_save_all();
            s_prevEnter = curEnter;
            return;
        }
        else
        {
            /* Cheats / Debug tabs */
            if (curTab && !s_prevTab)
            {
                dm_tuner_switch_tab((s_tunerTab + 1) % DM_TAB_COUNT);
                s_prevTab = curTab;
                s_prevUp = curUp;
                s_prevDown = curDown;
                s_prevEnter = curEnter;
                return;
            }
            s_prevTab = curTab;

            if (hasMouse && rowCount > 0)
            {
                int mMoved = Pc_MouseCursor_Moved();
                for (i = 0; i < rowCount && i < s_tgeo.listRowCount; i++)
                {
                    if (dm_rect_hit(s_tgeo.listRow[i], mpx, py))
                    {
                        int realIdx = order[i];
                        if (mMoved) s_dmListSel = i;
                        if (lClick)
                        {
                            int listN = Pc_Cheats_ListCount(cpage, realIdx);
                            Pc_MouseCursor_ConsumeClicks();
                            s_dmListSel = i;
                            if (listN > 0 && mpx > (s_tgeo.listRow[i].l + s_tgeo.listRow[i].r) * 0.5f)
                            {
                                int vis = (listN < DM_DD_VISIBLE) ? listN : DM_DD_VISIBLE;
                                s_dmDdRow    = i;
                                s_dmDdSel    = Pc_Cheats_ListGet(cpage, realIdx);
                                s_dmDdScroll = s_dmDdSel - vis / 2;
                                if (s_dmDdScroll > listN - vis) s_dmDdScroll = listN - vis;
                                if (s_dmDdScroll < 0) s_dmDdScroll = 0;
                                Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                            }
                            else
                            {
                                Pc_Cheats_Confirm(cpage, realIdx);
                            }
                            break;
                        }
                        if (wheel != 0 && !Pc_Cheats_IsAction(cpage, realIdx))
                        {
                            s_dmListSel = i;
                            Pc_Cheats_Adjust(cpage, realIdx, wheel > 0 ? +1 : -1);
                            break;
                        }
                    }
                }
            }

            if (rowCount > 0)
            {
                if (curUp && !s_prevUp)
                {
                    s_dmListSel = (s_dmListSel + rowCount - 1) % rowCount;
                    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                }
                if (curDown && !s_prevDown)
                {
                    s_dmListSel = (s_dmListSel + 1) % rowCount;
                    Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                }
            }
            s_prevUp   = curUp;
            s_prevDown = curDown;

            if (rowCount > 0)
            {
                int realIdx = order[s_dmListSel];
                int isAct   = Pc_Cheats_IsAction(cpage, realIdx);
                Uint32 now  = SDL_GetTicks();

                if (!isAct && keys[SDL_SCANCODE_LEFT])
                {
                    if (s_repeatStartLeft == 0)
                    {
                        s_repeatStartLeft = s_repeatLastLeft = now;
                        Pc_Cheats_Adjust(cpage, realIdx, -1);
                    }
                    else if (now - s_repeatStartLeft > 260u && now - s_repeatLastLeft > 75u)
                    {
                        s_repeatLastLeft = now;
                        Pc_Cheats_Adjust(cpage, realIdx, -1);
                    }
                }
                else
                {
                    s_repeatStartLeft = 0;
                }

                if (!isAct && keys[SDL_SCANCODE_RIGHT])
                {
                    if (s_repeatStartRight == 0)
                    {
                        s_repeatStartRight = s_repeatLastRight = now;
                        Pc_Cheats_Adjust(cpage, realIdx, +1);
                    }
                    else if (now - s_repeatStartRight > 260u && now - s_repeatLastRight > 75u)
                    {
                        s_repeatLastRight = now;
                        Pc_Cheats_Adjust(cpage, realIdx, +1);
                    }
                }
                else
                {
                    s_repeatStartRight = 0;
                }

                if (curEnter && !s_prevEnter)
                    Pc_Cheats_Confirm(cpage, realIdx);
            }
            s_prevEnter = curEnter;
            return;
        }
    }

    if (s_phase != DM_SHOWN)
    {
        s_prevEsc = s_prevUp = s_prevDown = s_prevEnter = 0;
        return;
    }

    if (Pc_MouseCursor_RightClicked())
    {
        Pc_MouseCursor_ConsumeClicks();
        Pc_DebugMenu_Close();
        s_prevEsc = 0;
        return;
    }

    /* When menu is shown, handle navigation and actions */
    curEsc   = keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_Z];
    curUp    = keys[SDL_SCANCODE_UP]   || keys[SDL_SCANCODE_W];
    curDown  = keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S];
    curEnter = keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER] || keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_E];

    /* Also read controller */
    if (g_Controller0)
    {
        const s_ControllerConfig* cc = &g_GameWorkPtr->config.controllerConfig;
        if (g_Controller0->clickedBtnFlags & (ControllerFlag_LStickUp | ControllerFlag_DpadUp))
            curUp = 1;
        if (g_Controller0->clickedBtnFlags & (ControllerFlag_LStickDown | ControllerFlag_DpadDown))
            curDown = 1;
        if (g_Controller0->clickedBtnFlags & (cc->enter | cc->action))
            curEnter = 1;
        if (g_Controller0->clickedBtnFlags & (cc->cancel | cc->option | ControllerFlag_Start | ControllerFlag_Select))
            curEsc = 1;
    }

    /* Cancel / Close */
    if (curEsc && !s_prevEsc)
    {
        Pc_DebugMenu_Close();
        s_prevEsc = curEsc;
        return;
    }
    s_prevEsc = curEsc;

    /* Navigation */
    if (curUp && !s_prevUp)
    {
        s_sel = (s_sel - 1 + DM_BTN_COUNT) % DM_BTN_COUNT;
        Sd_PlaySfx(Sfx_MenuMove, 0, 64);
    }
    s_prevUp = curUp;

    if (curDown && !s_prevDown)
    {
        s_sel = (s_sel + 1) % DM_BTN_COUNT;
        Sd_PlaySfx(Sfx_MenuMove, 0, 64);
    }
    s_prevDown = curDown;

    /* Mouse navigation and clicking */
    {
        int   mMoved       = Pc_MouseCursor_Moved();
        int   mClick       = Pc_MouseCursor_LeftClicked();
        int   mouseConfirm = 0;
        float mx, my;

        if (s_geoValid && (mMoved || mClick) && Pc_MouseCursor_ViewportPos(&mx, &my))
        {
            float py  = (1.0f - my) * s_vpH;
            float mpx = mx * s_vpW;
            int   i;

            if (mpx >= s_geoBtnL && mpx <= s_geoBtnR)
            {
                for (i = 0; i < DM_BTN_COUNT; i++)
                {
                    if (py >= s_geoBtn_B[i] && py <= s_geoBtn_T[i])
                    {
                        if (s_sel != i)
                        {
                            s_sel = i;
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                        }
                        if (mClick)
                        {
                            Pc_MouseCursor_ConsumeClicks();
                            mouseConfirm = 1;
                        }
                        break;
                    }
                }
            }
        }

        /* Confirm selection */
        if ((curEnter && !s_prevEnter) || mouseConfirm)
        {
            Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
            switch (s_sel)
            {
                case DM_BTN_CONTINUE:
                    /* CONTINUE -> Close menu and resume */
                    Pc_DebugMenu_Close();
                    break;

                case DM_BTN_OPTIONS:
                    /* OPTIONS -> Open Quick Options overlay */
                    Pc_DebugMenu_OpenOptions();
                    break;

                case DM_BTN_GUN_POS:
                    /* GUN POSITION (FPS) -> Open Quick Options to Camera tab */
                    Pc_DebugMenu_OpenGunPosition();
                    break;

                case DM_BTN_RESET:
                    /* RESET ZONE -> Reload debug zone */
                    Pc_Debug_ResetZone();
                    break;

                case DM_BTN_MAINMENU:
                    /* MAIN MENU -> Return to Title */
                    Pc_ReturnToMainMenu();
                    break;

                case DM_BTN_EXIT:
                    /* EXIT GAME -> Clean exit */
                    SH_DBG("[PAUSE MENU] Close Game selected - exiting");
                    if (g_ShDebugLog)
                        fflush(g_ShDebugLog);
                    {
                        extern void PsyX_Exit(void);
                        PsyX_Exit();
                    }
                    break;
            }
        }
        s_prevEnter = curEnter;
    }
}

#define TUNER_HUD_MAX_LINES 96
static char   s_tunerCachedText[TUNER_HUD_MAX_LINES][128];
static float  s_tunerCachedPx[TUNER_HUD_MAX_LINES];
static GLuint s_tunerCachedTex[TUNER_HUD_MAX_LINES] = { 0 };
static int    s_tunerCachedW[TUNER_HUD_MAX_LINES];
static int    s_tunerCachedH[TUNER_HUD_MAX_LINES];

static void dm_draw_cursor(float vpW, float vpH, float dim)
{
    if (!s_texCursor || !glIsTexture(s_texCursor))
    {
        unsigned char rgba[32 * 32 * 4];
        if (Pc_MouseCursor_SpriteRgba(rgba))
            dm_upload_into(&s_texCursor, rgba, 32, 32, 1);
        else
            s_texCursor = 0;
    }
    if (s_texCursor)
    {
        float cx, cy, cw, ch;
        if (Pc_MouseCursor_GlRect(vpW, vpH, &cx, &cy, &cw, &ch))
        {
            #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
            #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
            dm_quad(s_texCursor, NX(cx), NY(cy), NX(cx + cw), NY(cy - ch), 1.0f, 1.0f, 1.0f, dim);
            #undef NX
            #undef NY
        }
    }
}

static void dm_draw_box(DmRect rc, float fillR, float fillG, float fillB, float fillA,
                        float bdrPx, float bdrR, float bdrG, float bdrB, float bdrA,
                        float vpW, float vpH)
{
    #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
    #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
    if (fillA > 0.0f)
        dm_quad(s_texWhite, NX(rc.l), NY(rc.t), NX(rc.r), NY(rc.b), fillR, fillG, fillB, fillA);
    if (bdrPx > 0.0f && bdrA > 0.0f)
    {
        dm_quad(s_texWhite, NX(rc.l), NY(rc.t), NX(rc.r), NY(rc.t - bdrPx), bdrR, bdrG, bdrB, bdrA);
        dm_quad(s_texWhite, NX(rc.l), NY(rc.b + bdrPx), NX(rc.r), NY(rc.b), bdrR, bdrG, bdrB, bdrA);
        dm_quad(s_texWhite, NX(rc.l), NY(rc.t), NX(rc.l + bdrPx), NY(rc.b), bdrR, bdrG, bdrB, bdrA);
        dm_quad(s_texWhite, NX(rc.r - bdrPx), NY(rc.t), NX(rc.r), NY(rc.b), bdrR, bdrG, bdrB, bdrA);
    }
    #undef NX
    #undef NY
}

/* align: 0 = left at rc.l+padX, 1 = centered in rc, 2 = right at rc.r-padX */
static void dm_draw_tuner_text_aligned(int slot, const char* str, float px, DmRect rc,
                                       int align, float padX,
                                       float r, float g, float b, float a,
                                       float vpW, float vpH)
{
    if (slot < 0 || slot >= TUNER_HUD_MAX_LINES || !str || !str[0])
        return;

    if (strcmp(s_tunerCachedText[slot], str) != 0 ||
        fabsf(s_tunerCachedPx[slot] - px) > 0.5f ||
        !s_tunerCachedTex[slot] ||
        !glIsTexture(s_tunerCachedTex[slot]))
    {
        dm_bake_into(&s_tunerCachedTex[slot], str, px, &s_tunerCachedW[slot], &s_tunerCachedH[slot]);
        s_tunerCachedPx[slot] = px;
        strncpy(s_tunerCachedText[slot], str, sizeof(s_tunerCachedText[slot]) - 1);
        s_tunerCachedText[slot][sizeof(s_tunerCachedText[slot]) - 1] = '\0';
    }

    if (s_tunerCachedTex[slot])
    {
        float w = (float)s_tunerCachedW[slot];
        float h = (float)s_tunerCachedH[slot];
        float x;
        float y = rc.b + ((rc.t - rc.b) + h) * 0.5f;
        if (align == 1)      x = rc.l + ((rc.r - rc.l) - w) * 0.5f;
        else if (align == 2) x = rc.r - padX - w;
        else                 x = rc.l + padX;
        #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
        #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
        dm_quad(s_tunerCachedTex[slot], NX(x), NY(y), NX(x + w), NY(y - h), r, g, b, a);
        #undef NX
        #undef NY
    }
}

static void dm_draw_btn(int slot, const char* label, float px, DmRect rc,
                        int active, int hovered, float uiS, float vpW, float vpH,
                        float actR, float actG, float actB)
{
    float fillR = active ? actR : (hovered ? 0.16f : 0.10f);
    float fillG = active ? actG : (hovered ? 0.17f : 0.11f);
    float fillB = active ? actB : (hovered ? 0.21f : 0.14f);
    float fillA = active ? 0.92f : 0.88f;
    float bdrR  = (active || hovered) ? 0.95f : 0.38f;
    float bdrG  = active ? 0.62f : (hovered ? 0.72f : 0.40f);
    float bdrB  = active ? 0.42f : (hovered ? 0.52f : 0.46f);
    float bdrA  = (active || hovered) ? 0.95f : 0.55f;
    float tc    = (active || hovered) ? 1.0f : 0.82f;
    dm_draw_box(rc, fillR, fillG, fillB, fillA, (active ? 1.5f : 1.0f) * uiS, bdrR, bdrG, bdrB, bdrA, vpW, vpH);
    dm_draw_tuner_text_aligned(slot, label, px, rc, 1, 0.0f, tc, tc, tc, 1.0f, vpW, vpH);
}

static void dm_draw_tuner_hud(float vpW, float vpH)
{
    static const char* const s_tabNames[DM_TAB_COUNT] = { "Weapons", "Cheats", "Debug" };
    static const char* const s_sliderNames[DM_TUNER_SLIDER_COUNT] = {
        "Pos X (L/R)",
        "Pos Y (U/D)",
        "Pos Z (F/B)",
        "Pitch",
        "Yaw",
        "Roll",
        "Viewmodel FOV"
    };
    static const char* const s_fireSliderNames[3] = {
        "Fire X (L/R)",
        "Fire Y (U/D)",
        "Fire Z (F/B)"
    };
    extern int g_PcFpsCam;

    float uiS = vpH / 1080.0f;
    if (uiS < 0.68f) uiS = 0.68f;
    if (uiS > 1.50f) uiS = 1.50f;
    if (660.0f * uiS > vpH)
        uiS = (vpH - 16.0f) / 660.0f;
    if (uiS < 0.50f) uiS = 0.50f;

    float panelW = 406.0f * uiS;
    float panelL = 20.0f * uiS;
    float panelT = vpH - 22.0f * uiS;
    float panelR = panelL + panelW;
    float padX   = 14.0f * uiS;
    float inL    = panelL + padX;
    float inR    = panelR - padX;
    float inW    = inR - inL;
    float hdrH   = 36.0f * uiS;
    float curY;
    float panelH, panelB;
    float mx, my, mpx = -1.0f, mpy = -1.0f;
    int   hasHover = 0;
    int   i;
    char  buf[128];

    int cpage = (s_tunerTab == DM_TAB_DEBUG) ? PC_CHEATS_PAGE_DEBUG : PC_CHEATS_PAGE_CHEATS;
    int order[DM_LIST_MAX_ROWS];
    int rowCount = 0;

    if (s_tunerTab != DM_TAB_WEAPONS)
        rowCount = dm_cheats_build_order(cpage, order, DM_LIST_MAX_ROWS);

    if (s_tunerTab == DM_TAB_WEAPONS)
        panelH = (s_tunerTarget == 2) ? (476.0f * uiS) : (626.0f * uiS);
    else
        panelH = (46.0f + (float)rowCount * 37.0f + 34.0f) * uiS;

    panelB = panelT - panelH;

    /* Live 3D-projected crosshair for Set Fire Location mode */
    if (s_tunerTab == DM_TAB_WEAPONS && s_tunerTarget == 2 && g_PcFpsCam)
    {
        extern int Pc_FpsGetFireLocationView(s32 itemId, double outVmPos[3]);
        extern s32 Pc_FpsViewmodel_GeomScreen(void);
        extern int GR_ProjectViewPointToViewport(float vx, float vy, float vz, float geomH, float* outNormX, float* outNormY);
        e_InvItemId curId = (e_InvItemId)PcConfig_WeaponItemId(s_tunerWeaponIdx);
        double vmPos[3];
        float nx = 0.0f, ny = 0.0f;
        if (Pc_FpsGetFireLocationView((s32)curId, vmPos) &&
            GR_ProjectViewPointToViewport((float)vmPos[0], (float)vmPos[1], (float)vmPos[2],
                                          (float)Pc_FpsViewmodel_GeomScreen(), &nx, &ny) &&
            nx >= 0.0f && nx <= 1.0f && ny >= 0.0f && ny <= 1.0f)
        {
            float cx = nx * vpW;
            float cy = ny * vpH;
            float rIn  = 4.0f * uiS;
            float rOut = 14.0f * uiS;
            float th   = 1.5f * uiS;
            float dot  = 2.5f * uiS;
            #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
            #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
            /* Dark contrast outline */
            dm_quad(s_texWhite, NX(cx - rOut - 1.0f), NY(cy + th + 1.0f), NX(cx - rIn + 1.0f), NY(cy - th - 1.0f), 0.0f, 0.0f, 0.0f, 0.85f);
            dm_quad(s_texWhite, NX(cx + rIn - 1.0f),  NY(cy + th + 1.0f), NX(cx + rOut + 1.0f), NY(cy - th - 1.0f), 0.0f, 0.0f, 0.0f, 0.85f);
            dm_quad(s_texWhite, NX(cx - th - 1.0f),   NY(cy + rOut + 1.0f), NX(cx + th + 1.0f), NY(cy + rIn - 1.0f), 0.0f, 0.0f, 0.0f, 0.85f);
            dm_quad(s_texWhite, NX(cx - th - 1.0f),   NY(cy - rIn + 1.0f),  NX(cx + th + 1.0f), NY(cy - rOut - 1.0f), 0.0f, 0.0f, 0.0f, 0.85f);
            /* Bright orange crosshair + center dot */
            dm_quad(s_texWhite, NX(cx - rOut), NY(cy + th), NX(cx - rIn), NY(cy - th), 1.0f, 0.58f, 0.14f, 0.98f);
            dm_quad(s_texWhite, NX(cx + rIn),  NY(cy + th), NX(cx + rOut), NY(cy - th), 1.0f, 0.58f, 0.14f, 0.98f);
            dm_quad(s_texWhite, NX(cx - th),   NY(cy + rOut), NX(cx + th), NY(cy + rIn), 1.0f, 0.58f, 0.14f, 0.98f);
            dm_quad(s_texWhite, NX(cx - th),   NY(cy - rIn),  NX(cx + th), NY(cy - rOut), 1.0f, 0.58f, 0.14f, 0.98f);
            dm_quad(s_texWhite, NX(cx - dot),  NY(cy + dot),  NX(cx + dot), NY(cy - dot), 1.0f, 0.92f, 0.35f, 1.0f);
            #undef NX
            #undef NY
        }
    }

    s_vpW = vpW;
    s_vpH = vpH;
    s_tgeo.uiS   = uiS;
    s_tgeo.panel = (DmRect){ panelL, panelR, panelB, panelT };
    s_tgeo.listRowCount   = 0;
    s_tgeo.ddVisibleCount = 0;

    /* Top bar: [Weapons] [Cheats] [Debug] + [X] */
    DmRect hdrRc   = { panelL + 2.0f, panelR - 2.0f, panelT - hdrH, panelT - 2.0f };
    float closeSz  = 24.0f * uiS;
    s_tgeo.btnClose = (DmRect){
        panelR - 8.0f * uiS - closeSz, panelR - 8.0f * uiS,
        panelT - hdrH * 0.5f - closeSz * 0.5f, panelT - hdrH * 0.5f + closeSz * 0.5f
    };
    float tabAreaL = panelL + 8.0f * uiS;
    float tabAreaR = s_tgeo.btnClose.l - 6.0f * uiS;
    float tabGap   = 4.0f * uiS;
    float tabW     = (tabAreaR - tabAreaL - (float)(DM_TAB_COUNT - 1) * tabGap) / (float)DM_TAB_COUNT;
    for (i = 0; i < DM_TAB_COUNT; i++)
    {
        float tl = tabAreaL + (float)i * (tabW + tabGap);
        s_tgeo.btnTab[i] = (DmRect){ tl, tl + tabW, panelT - hdrH + 4.0f * uiS, panelT - 4.0f * uiS };
    }

    if (Pc_MouseCursor_ViewportPos(&mx, &my))
    {
        mpx      = mx * vpW;
        mpy      = (1.0f - my) * vpH;
        hasHover = 1;
    }

    /* Panel shell & top tab bar */
    dm_draw_box(s_tgeo.panel, 0.05f, 0.06f, 0.08f, 0.87f, 2.0f * uiS, 0.55f, 0.20f, 0.15f, 0.85f, vpW, vpH);
    dm_draw_box(hdrRc, 0.10f, 0.07f, 0.08f, 0.94f, 0.0f, 0, 0, 0, 0, vpW, vpH);
    {
        #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
        #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
        dm_quad(s_texWhite, NX(panelL + 2.0f), NY(panelT - hdrH), NX(panelR - 2.0f), NY(panelT - hdrH - 2.0f * uiS),
                0.70f, 0.22f, 0.16f, 0.95f);
        #undef NX
        #undef NY
    }

    for (i = 0; i < DM_TAB_COUNT; i++)
    {
        int isAct = (s_tunerTab == i);
        int isHov = hasHover && dm_rect_hit(s_tgeo.btnTab[i], mpx, mpy);
        dm_draw_btn(i, s_tabNames[i], 13.5f * uiS, s_tgeo.btnTab[i],
                    isAct, isHov, uiS, vpW, vpH, 0.52f, 0.16f, 0.12f);
        if (isAct)
        {
            #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
            #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
            dm_quad(s_texWhite, NX(s_tgeo.btnTab[i].l), NY(s_tgeo.btnTab[i].b + 2.5f * uiS),
                    NX(s_tgeo.btnTab[i].r), NY(s_tgeo.btnTab[i].b), 0.95f, 0.78f, 0.35f, 1.0f);
            #undef NX
            #undef NY
        }
    }
    dm_draw_btn(3, "X", 14.0f * uiS, s_tgeo.btnClose,
                0, hasHover && dm_rect_hit(s_tgeo.btnClose, mpx, mpy), uiS, vpW, vpH, 0.55f, 0.16f, 0.12f);

    curY = panelT - hdrH - 10.0f * uiS;

    if (s_tunerTab == DM_TAB_WEAPONS)
    {
        /* Row 1: < Weapon Name > */
        float  r1H      = 30.0f * uiS;
        float  navW     = 34.0f * uiS;
        s_tgeo.btnPrevWep = (DmRect){ inL, inL + navW, curY - r1H, curY };
        s_tgeo.btnNextWep = (DmRect){ inR - navW, inR, curY - r1H, curY };
        DmRect wepBoxRc   = { inL + navW + 6.0f * uiS, inR - navW - 6.0f * uiS, curY - r1H, curY };
        curY -= r1H + 8.0f * uiS;

        /* Row 2: Weapon in Hand | Arms + Weapon | Set Fire Loc */
        float r2H    = 28.0f * uiS;
        float halfW  = (inW - 6.0f * uiS) * 0.5f;
        float gap3   = 4.0f * uiS;
        float thirdW = (inW - 2.0f * gap3) / 3.0f;
        s_tgeo.btnTargetHand = (DmRect){ inL, inL + thirdW, curY - r2H, curY };
        s_tgeo.btnTargetRig  = (DmRect){ inL + thirdW + gap3, inL + 2.0f * thirdW + gap3, curY - r2H, curY };
        s_tgeo.btnTargetFire = (DmRect){ inR - thirdW, inR, curY - r2H, curY };
        curY -= r2H + 6.0f * uiS;

        /* Row 3: Aim Lock | Fine Mode */
        float r3H = 26.0f * uiS;
        s_tgeo.btnAimLock = (DmRect){ inL, inL + halfW, curY - r3H, curY };
        s_tgeo.btnFine    = (DmRect){ inR - halfW, inR, curY - r3H, curY };
        curY -= r3H + 10.0f * uiS;

        float div1Y = curY;
        curY -= 8.0f * uiS;

        /* Interactive Sliders (7 normally, 3 for Set Fire Location) */
        int   activeCount = dm_tuner_active_slider_count();
        float slH   = 47.0f * uiS;
        float slGap = 5.0f * uiS;
        for (i = 0; i < DM_TUNER_SLIDER_COUNT; i++)
        {
            if (i < activeCount)
            {
                DmRect rowRc = { inL, inR, curY - slH, curY };
                DmRect trkRc = {
                    inL + 10.0f * uiS, inR - 10.0f * uiS,
                    rowRc.b + 9.0f * uiS, rowRc.b + 17.0f * uiS
                };
                s_tgeo.sliderRow[i]   = rowRc;
                s_tgeo.sliderTrack[i] = trkRc;
                curY -= slH + slGap;
            }
            else
            {
                s_tgeo.sliderRow[i]   = (DmRect){ 0.0f, 0.0f, 0.0f, 0.0f };
                s_tgeo.sliderTrack[i] = (DmRect){ 0.0f, 0.0f, 0.0f, 0.0f };
            }
        }

        DmRect fireInfoRc = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (s_tunerTarget == 2)
        {
            float tfH = 34.0f * uiS;
            curY -= 4.0f * uiS;
            s_tgeo.btnTestFire = (DmRect){ inL, inR, curY - tfH, curY };
            curY -= tfH + 8.0f * uiS;
            fireInfoRc = (DmRect){ inL, inR, curY - 22.0f * uiS, curY };
            curY -= 22.0f * uiS + 8.0f * uiS;
        }
        else
        {
            s_tgeo.btnTestFire = (DmRect){ 0.0f, 0.0f, 0.0f, 0.0f };
            curY += slGap - 8.0f * uiS;
        }
        float div2Y = curY;
        curY -= 10.0f * uiS;

        /* Action row: Reset Weapon | SAVE TO DISK */
        float actH = 32.0f * uiS;
        s_tgeo.btnReset = (DmRect){ inL, inL + halfW, curY - actH, curY };
        s_tgeo.btnSave  = (DmRect){ inR - halfW, inR, curY - actH, curY };
        curY -= actH + 8.0f * uiS;

        DmRect footerRc = { inL, inR, panelB + 6.0f * uiS, curY };
        s_tunerGeoValid = 1;

        {
            #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
            #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
            dm_quad(s_texWhite, NX(inL), NY(div1Y), NX(inR), NY(div1Y - 1.0f * uiS), 0.35f, 0.35f, 0.42f, 0.55f);
            dm_quad(s_texWhite, NX(inL), NY(div2Y), NX(inR), NY(div2Y - 1.0f * uiS), 0.35f, 0.35f, 0.42f, 0.55f);
            #undef NX
            #undef NY
        }

        /* Weapon selector */
        dm_draw_btn(4, "<", 15.0f * uiS, s_tgeo.btnPrevWep,
                    0, hasHover && dm_rect_hit(s_tgeo.btnPrevWep, mpx, mpy), uiS, vpW, vpH, 0.45f, 0.16f, 0.12f);
        dm_draw_btn(6, ">", 15.0f * uiS, s_tgeo.btnNextWep,
                    0, hasHover && dm_rect_hit(s_tgeo.btnNextWep, mpx, mpy), uiS, vpW, vpH, 0.45f, 0.16f, 0.12f);
        dm_draw_box(wepBoxRc, 0.08f, 0.09f, 0.12f, 0.92f, 1.0f * uiS, 0.35f, 0.38f, 0.45f, 0.65f, vpW, vpH);
        {
            e_InvItemId curId = (e_InvItemId)PcConfig_WeaponItemId(s_tunerWeaponIdx);
            int         owned = (dm_tuner_find_owned_slot(curId) >= 0);
            const char* wName = PcConfig_WeaponOffsetDisplayName(s_tunerWeaponIdx);
            snprintf(buf, sizeof(buf), "%s (%d/%d)%s", wName, s_tunerWeaponIdx + 1, PC_WEAPON_OFFSET_COUNT,
                     owned ? "" : " [Preview]");
            dm_draw_tuner_text_aligned(5, buf, 13.5f * uiS, wepBoxRc, 1, 0.0f,
                                       owned ? 0.45f : 0.95f, owned ? 0.92f : 0.78f, owned ? 1.0f : 0.40f, 1.0f, vpW, vpH);
        }

        /* Target tabs */
        dm_draw_btn(7, "Weapon in Hand", 12.0f * uiS, s_tgeo.btnTargetHand,
                    s_tunerTarget == 0, hasHover && dm_rect_hit(s_tgeo.btnTargetHand, mpx, mpy),
                    uiS, vpW, vpH, 0.52f, 0.18f, 0.14f);
        dm_draw_btn(8, "Arms + Weapon", 12.0f * uiS, s_tgeo.btnTargetRig,
                    s_tunerTarget == 1, hasHover && dm_rect_hit(s_tgeo.btnTargetRig, mpx, mpy),
                    uiS, vpW, vpH, 0.18f, 0.36f, 0.54f);
        dm_draw_btn(11, "Set Fire Loc", 12.0f * uiS, s_tgeo.btnTargetFire,
                    s_tunerTarget == 2, hasHover && dm_rect_hit(s_tgeo.btnTargetFire, mpx, mpy),
                    uiS, vpW, vpH, 0.68f, 0.32f, 0.08f);

        /* Aim Stance & Fine Mode toggles */
        dm_draw_btn(9, s_tunerAimLockPref ? "Aim: LOCKED UP" : "Aim: NORMAL", 12.5f * uiS, s_tgeo.btnAimLock,
                    s_tunerAimLockPref != 0, hasHover && dm_rect_hit(s_tgeo.btnAimLock, mpx, mpy),
                    uiS, vpW, vpH, 0.16f, 0.44f, 0.24f);
        dm_draw_btn(10, s_tunerFine ? "Fine: ON (10x)" : "Fine: OFF", 12.5f * uiS, s_tgeo.btnFine,
                    s_tunerFine != 0, hasHover && dm_rect_hit(s_tgeo.btnFine, mpx, mpy),
                    uiS, vpW, vpH, 0.52f, 0.38f, 0.12f);

        /* Interactive sliders */
        for (i = 0; i < activeCount; i++)
        {
            float* ptr     = dm_tuner_val_ptr(i);
            float  val     = ptr ? *ptr : 0.0f;
            float  lo, hi, span, t, refVal, tRef;
            int    hov     = hasHover && dm_rect_hit(s_tgeo.sliderRow[i], mpx, mpy);
            int    active  = (s_tunerDragSlider == i) || (s_tunerSel == i);
            DmRect rowRc   = s_tgeo.sliderRow[i];
            DmRect trkRc   = s_tgeo.sliderTrack[i];
            DmRect hdrBand = { rowRc.l, rowRc.r, rowRc.t - 23.0f * uiS, rowRc.t };
            float  accR    = (i == 6) ? 0.24f : ((s_tunerTarget == 0) ? 0.85f : ((s_tunerTarget == 1) ? 0.32f : 0.95f));
            float  accG    = (i == 6) ? 0.74f : ((s_tunerTarget == 0) ? 0.30f : ((s_tunerTarget == 1) ? 0.68f : 0.55f));
            float  accB    = (i == 6) ? 0.84f : ((s_tunerTarget == 0) ? 0.22f : ((s_tunerTarget == 1) ? 0.95f : 0.16f));
            const char* label = (s_tunerTarget == 2) ? s_fireSliderNames[i] : s_sliderNames[i];

            dm_tuner_range(i, &lo, &hi);
            span = (hi - lo);
            t    = (span > 0.0001f) ? (val - lo) / span : 0.5f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;

            dm_draw_box(rowRc,
                        active ? 0.12f : (hov ? 0.10f : 0.075f),
                        active ? 0.13f : (hov ? 0.11f : 0.085f),
                        active ? 0.17f : (hov ? 0.14f : 0.11f),
                        0.85f,
                        (active || hov) ? 1.2f * uiS : 1.0f * uiS,
                        (active || hov) ? accR : 0.25f,
                        (active || hov) ? accG : 0.27f,
                        (active || hov) ? accB : 0.33f,
                        (active || hov) ? 0.85f : 0.55f,
                        vpW, vpH);

            dm_draw_tuner_text_aligned(12 + i, label, 13.0f * uiS, hdrBand, 0, 10.0f * uiS,
                                       (active || hov) ? 1.0f : 0.88f, (active || hov) ? 1.0f : 0.88f, 0.92f, 1.0f, vpW, vpH);

            if (i == 6)
                snprintf(buf, sizeof(buf), "%.1f deg", val);
            else
                snprintf(buf, sizeof(buf), (i >= 3) ? "%+.2f deg" : "%+.2f", val);
            dm_draw_tuner_text_aligned(20 + i, buf, 13.0f * uiS, hdrBand, 2, 10.0f * uiS,
                                       1.0f, 0.92f, 0.70f, 1.0f, vpW, vpH);

            /* Recessed track */
            dm_draw_box(trkRc, 0.03f, 0.035f, 0.05f, 0.95f, 1.0f * uiS, 0.28f, 0.30f, 0.36f, 0.8f, vpW, vpH);

            refVal      = (i == 6) ? PC_FPS_VM_FOV_DEFAULT : 0.0f;
            int hasRef  = (lo <= refVal && hi >= refVal && span > 0.0001f);
            float trkW  = trkRc.r - trkRc.l;
            float thumbX = trkRc.l + t * trkW;
            tRef        = hasRef ? ((refVal - lo) / span) : 0.5f;
            float refX  = trkRc.l + tRef * trkW;
            float fillL = trkRc.l;
            float fillR = thumbX;
            if (hasRef)
            {
                fillL = (thumbX < refX) ? thumbX : refX;
                fillR = (thumbX > refX) ? thumbX : refX;
            }

            #define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
            #define NY(py_) (-1.0f + 2.0f * (py_) / vpH)
            if (fillR - fillL >= 1.0f)
            {
                dm_quad(s_texWhite, NX(fillL), NY(trkRc.t - 1.0f * uiS), NX(fillR), NY(trkRc.b + 1.0f * uiS),
                        accR, accG, accB, 0.90f);
            }
            if (hasRef)
            {
                dm_quad(s_texWhite, NX(refX - 0.75f * uiS), NY(trkRc.t + 3.0f * uiS),
                        NX(refX + 0.75f * uiS), NY(trkRc.b - 3.0f * uiS),
                        0.75f, 0.78f, 0.85f, 0.70f);
            }
            #undef NX
            #undef NY

            /* Thumb handle */
            float thW = 5.0f * uiS;
            float thH = 5.0f * uiS;
            DmRect thRc = { thumbX - thW, thumbX + thW, trkRc.b - thH, trkRc.t + thH };
            dm_draw_box(thRc,
                        (s_tunerDragSlider == i || hov) ? 1.0f : 0.90f,
                        (s_tunerDragSlider == i || hov) ? 0.94f : 0.88f,
                        (s_tunerDragSlider == i || hov) ? 0.78f : 0.84f,
                        1.0f,
                        1.0f * uiS,
                        0.15f, 0.15f, 0.18f, 0.95f, vpW, vpH);
        }

        if (s_tunerTarget == 2)
        {
            e_InvItemId curId = (e_InvItemId)PcConfig_WeaponItemId(s_tunerWeaponIdx);
            int         hasEffect = (dm_tuner_weapon_fire_attack(curId) != NO_VALUE);
            dm_draw_btn(31, "TEST FIRE (Muzzle + Smoke)", 13.0f * uiS, s_tgeo.btnTestFire,
                        1, hasHover && dm_rect_hit(s_tgeo.btnTestFire, mpx, mpy), uiS, vpW, vpH, 0.68f, 0.24f, 0.10f);
            dm_draw_tuner_text_aligned(19,
                                       hasEffect ? "Orange crosshair = live fire origin | Space/F: Test Fire"
                                                 : "Melee weapon (marker only - no muzzle flash)",
                                       11.5f * uiS, fireInfoRc, 1, 0.0f,
                                       0.98f, 0.74f, 0.38f, 1.0f, vpW, vpH);
        }

        /* Action buttons */
        dm_draw_btn(28, "Reset Weapon", 13.5f * uiS, s_tgeo.btnReset,
                    0, hasHover && dm_rect_hit(s_tgeo.btnReset, mpx, mpy), uiS, vpW, vpH, 0.45f, 0.16f, 0.12f);
        dm_draw_btn(29, "SAVE TO DISK", 13.5f * uiS, s_tgeo.btnSave,
                    1, hasHover && dm_rect_hit(s_tgeo.btnSave, mpx, mpy), uiS, vpW, vpH, 0.48f, 0.16f, 0.12f);

        /* Footer status */
        if (s_savedNotifyTicks != 0 && (SDL_GetTicks() - s_savedNotifyTicks) < 3000u)
        {
            dm_draw_tuner_text_aligned(30,
                                       s_savedNotifyOk ? "Saved weapon_offsets.cfg + fps_vm_fov!"
                                                       : "ERROR: Failed to save weapon_offsets.cfg",
                                       12.0f * uiS, footerRc, 1, 0.0f,
                                       s_savedNotifyOk ? 0.25f : 1.0f,
                                       s_savedNotifyOk ? 1.0f  : 0.30f,
                                       0.35f, 1.0f, vpW, vpH);
        }
        else
        {
            char footerHint[128];
            const char* dbgKey = g_PcConfig.keyDebugMenu;
            if (dbgKey && dbgKey[0] && SDL_strcasecmp(dbgKey, "NONE") != 0)
                snprintf(footerHint, sizeof(footerHint), "Drag/Wheel sliders | RMB slider: Zero | %s/Esc: Close", dbgKey);
            else
                snprintf(footerHint, sizeof(footerHint), "Drag/Wheel sliders | RMB slider: Zero | Esc: Close");
            dm_draw_tuner_text_aligned(30, footerHint,
                                       11.5f * uiS, footerRc, 1, 0.0f,
                                       0.72f, 0.75f, 0.80f, 1.0f, vpW, vpH);
        }
    }
    else
    {
        /* Cheats / Debug list layout */
        float rowH   = 32.0f * uiS;
        float rowGap = 5.0f * uiS;

        for (i = 0; i < rowCount && i < DM_LIST_MAX_ROWS; i++)
        {
            s_tgeo.listRow[i] = (DmRect){ inL, inR, curY - rowH, curY };
            curY -= rowH + rowGap;
        }
        s_tgeo.listRowCount = (rowCount < DM_LIST_MAX_ROWS) ? rowCount : DM_LIST_MAX_ROWS;

        DmRect footerRc = { inL, inR, panelB + 6.0f * uiS, panelB + 28.0f * uiS };
        s_tunerGeoValid = 1;

        for (i = 0; i < s_tgeo.listRowCount; i++)
        {
            int         realIdx = order[i];
            int         isAct   = Pc_Cheats_IsAction(cpage, realIdx);
            const char* name    = Pc_Cheats_Name(cpage, realIdx);
            const char* val     = Pc_Cheats_Label(cpage, realIdx, buf, (int)sizeof(buf));
            int         hov     = hasHover && dm_rect_hit(s_tgeo.listRow[i], mpx, mpy);
            int         sel     = (s_dmListSel == i);
            DmRect      rc      = s_tgeo.listRow[i];

            if (isAct)
            {
                dm_draw_box(rc,
                            sel ? 0.32f : (hov ? 0.18f : 0.10f),
                            sel ? 0.14f : (hov ? 0.13f : 0.10f),
                            sel ? 0.12f : (hov ? 0.15f : 0.13f),
                            0.90f,
                            (sel || hov) ? 1.2f * uiS : 1.0f * uiS,
                            (sel || hov) ? 0.85f : 0.35f,
                            (sel || hov) ? 0.42f : 0.35f,
                            (sel || hov) ? 0.30f : 0.42f,
                            0.85f, vpW, vpH);
                dm_draw_tuner_text_aligned(32 + i, name, 13.0f * uiS, rc, 1, 0.0f,
                                           (sel || hov) ? 1.0f : 0.90f,
                                           (sel || hov) ? 0.94f : 0.84f,
                                           (sel || hov) ? 0.72f : 0.68f,
                                           1.0f, vpW, vpH);
            }
            else
            {
                float vr = 0.85f, vg = 0.85f, vb = 0.88f;
                int   isList = (Pc_Cheats_ListCount(cpage, realIdx) > 0);
                if (strcmp(val, "On") == 0)
                {
                    vr = 0.32f; vg = 0.95f; vb = 0.45f;
                }
                else if (strcmp(val, "Off") == 0)
                {
                    vr = 0.55f; vg = 0.58f; vb = 0.65f;
                }
                else if (isList)
                {
                    vr = 0.45f; vg = 0.90f; vb = 1.0f;
                }

                dm_draw_box(rc,
                            sel ? 0.16f : (hov ? 0.12f : 0.075f),
                            sel ? 0.13f : (hov ? 0.12f : 0.085f),
                            sel ? 0.17f : (hov ? 0.15f : 0.11f),
                            0.88f,
                            (sel || hov) ? 1.2f * uiS : 1.0f * uiS,
                            (sel || hov) ? 0.80f : 0.25f,
                            (sel || hov) ? 0.36f : 0.27f,
                            (sel || hov) ? 0.28f : 0.33f,
                            (sel || hov) ? 0.85f : 0.55f,
                            vpW, vpH);

                dm_draw_tuner_text_aligned(32 + i, name, 13.0f * uiS, rc, 0, 10.0f * uiS,
                                           (sel || hov) ? 1.0f : 0.88f,
                                           (sel || hov) ? 1.0f : 0.88f,
                                           0.92f, 1.0f, vpW, vpH);
                if (val && val[0])
                {
                    dm_draw_tuner_text_aligned(48 + i, val, 12.5f * uiS, rc, 2, 10.0f * uiS,
                                               vr, vg, vb, 1.0f, vpW, vpH);
                }
            }
        }

        dm_draw_tuner_text_aligned(30, "Click row: Toggle/Run | Click >: List | PgUp/PgDn: Tabs",
                                   11.5f * uiS, footerRc, 1, 0.0f,
                                   0.72f, 0.75f, 0.80f, 1.0f, vpW, vpH);

        /* Scrollable dropdown popup for Starting map / Spawn */
        if (s_dmDdRow >= 0 && s_dmDdRow < s_tgeo.listRowCount)
        {
            int realIdx = order[s_dmDdRow];
            int ddCount = Pc_Cheats_ListCount(cpage, realIdx);
            if (ddCount > 0)
            {
                int   vis   = (ddCount < DM_DD_VISIBLE) ? ddCount : DM_DD_VISIBLE;
                float ddH   = 26.0f * uiS;
                float ddW   = 300.0f * uiS;
                float ddL   = panelR + 6.0f * uiS;
                float ddR   = ddL + ddW;
                float ddTop = s_tgeo.listRow[s_dmDdRow].t;
                if (ddR > vpW - 10.0f * uiS)
                {
                    ddR = vpW - 10.0f * uiS;
                    ddL = ddR - ddW;
                }
                if (ddTop - (float)vis * ddH < 12.0f * uiS)
                    ddTop = 12.0f * uiS + (float)vis * ddH;
                if (ddTop > vpH - 12.0f * uiS)
                    ddTop = vpH - 12.0f * uiS;

                if (s_dmDdScroll > ddCount - vis) s_dmDdScroll = ddCount - vis;
                if (s_dmDdScroll < 0) s_dmDdScroll = 0;

                s_tgeo.ddBox = (DmRect){ ddL, ddR, ddTop - (float)vis * ddH, ddTop };
                dm_draw_box(s_tgeo.ddBox, 0.04f, 0.045f, 0.06f, 0.96f, 1.5f * uiS, 0.75f, 0.25f, 0.18f, 0.95f, vpW, vpH);

                for (i = 0; i < vis; i++)
                {
                    int         idx = s_dmDdScroll + i;
                    float       et  = ddTop - (float)i * ddH;
                    DmRect      irc = { ddL + 2.0f * uiS, ddR - 2.0f * uiS, et - ddH, et };
                    const char* dnm = Pc_Cheats_ListName(cpage, realIdx, idx);
                    int         cur = (idx == s_dmDdSel);
                    int         ihv = hasHover && dm_rect_hit(irc, mpx, mpy);

                    s_tgeo.ddItem[i] = irc;
                    if (cur || ihv)
                    {
                        dm_draw_box(irc,
                                    cur ? 0.45f : 0.22f, cur ? 0.16f : 0.16f, cur ? 0.12f : 0.18f,
                                    0.85f, 0.0f, 0, 0, 0, 0, vpW, vpH);
                    }
                    if (dnm && dnm[0])
                    {
                        dm_draw_tuner_text_aligned(64 + i, dnm, 12.0f * uiS, irc, 0, 8.0f * uiS,
                                                   cur ? 1.0f : 0.86f, cur ? 0.95f : 0.88f, cur ? 0.75f : 0.92f,
                                                   1.0f, vpW, vpH);
                    }
                }
                s_tgeo.ddVisibleCount = vis;
            }
        }
    }

    dm_draw_cursor(vpW, vpH, 1.0f);
}

/* ------------------------------------------------------------------ */
/* Draw                                                               */
/* ------------------------------------------------------------------ */

void Pc_DebugMenu_Draw(void)
{
    GLint vp[4];
    float vpW, vpH, panelW, panelH, panelL, panelR, panelT, panelB;
    float titleH, hintH, pad, btnAreaT, btnAreaB, totalBtnH, gap, btnW, btnH, btnL, btnR, dim = 1.0f;
    int   px, b;

    GLint  prevProg = 0, prevVao = 0, prevBuf = 0, prevTex = 0, prevUnit = GL_TEXTURE0, prevAlign = 4;
    GLint  prevSrcRgb = GL_ONE, prevDstRgb = GL_ZERO, prevSrcA = GL_ONE, prevDstA = GL_ZERO;
    GLint  prevEqRgb = GL_FUNC_ADD, prevEqA = GL_FUNC_ADD;
    GLboolean prevBlend, prevDepth, prevCull;

    if (s_phase == DM_CLOSED)
        return;

    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0)
        return;
    vpW = (float)vp[2];
    vpH = (float)vp[3];

    if (!s_glReady)
        dm_gl_init();
    if (s_glReady != 1)
        return;
    if (!s_fontsTried)
        dm_fonts_init();

    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevUnit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    glGetIntegerv(GL_BLEND_SRC_RGB, &prevSrcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &prevDstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &prevSrcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &prevDstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &prevEqRgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &prevEqA);
    prevBlend = glIsEnabled(GL_BLEND);
    prevDepth = glIsEnabled(GL_DEPTH_TEST);
    prevCull  = glIsEnabled(GL_CULL_FACE);

    dm_gl_pump();

    if (s_phase == DM_TUNER_MODE)
    {
        dm_build_white();

        glUseProgram(s_prog);
        glBindVertexArray(s_vao);
        glBindBuffer(GL_ARRAY_BUFFER, s_vbo);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(GL_FUNC_ADD);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        dm_draw_tuner_hud(vpW, vpH);
        goto restore;
    }

    /* Animation transition */
    {
        Uint32 age = SDL_GetTicks() - s_phaseStart;
        if (s_phase == DM_OPENING)
        {
            dim = (float)age / (float)DM_OPEN_MS;
            if (dim >= 1.0f) { dim = 1.0f; s_phase = DM_SHOWN; }
        }
        else if (s_phase == DM_CLOSING)
        {
            dim = 1.0f - (float)age / (float)DM_CLOSE_MS;
            if (dim <= 0.0f) { s_phase = DM_CLOSED; s_geoValid = 0; goto restore; }
        }
    }

    /* Layout geometry */
    panelH = 0.60f * vpH;
    titleH = panelH * 0.15f;
    hintH  = panelH * 0.09f;
    pad    = panelH * 0.06f;

    panelW = 0.36f * vpW;
    if (panelW < (float)s_hintW + 2.0f * pad) panelW = (float)s_hintW + 2.0f * pad;
    if (panelW > 0.85f * vpW) panelW = 0.85f * vpW;

    panelL = (vpW - panelW) * 0.5f;
    panelR = panelL + panelW;
    panelB = (vpH - panelH) * 0.5f;
    panelT = panelB + panelH;

    btnAreaT  = panelT - titleH - panelH * 0.03f;
    btnAreaB  = panelB + hintH + panelH * 0.03f;
    totalBtnH = btnAreaT - btnAreaB;
    gap       = totalBtnH * 0.035f;
    btnH      = (totalBtnH - (float)(DM_BTN_COUNT - 1) * gap) / (float)DM_BTN_COUNT;
    btnW      = panelW * 0.78f;
    btnL      = panelL + (panelW - btnW) * 0.5f;
    btnR      = btnL + btnW;

    px = (int)(btnH * 0.52f);
    if (px < 10) px = 10;

    if (s_bakedForPx != px)
    {
        dm_free_text();
        s_bakedForPx = px;
    }

    if (!s_texTitle) s_texTitle = dm_bake("PAUSE MENU", (float)(int)(titleH * 0.55f), &s_titleW, &s_titleH);
    for (b = 0; b < DM_BTN_COUNT; b++)
    {
        if (!s_texBtns[b])
            s_texBtns[b] = dm_bake(s_btnLabels[b], (float)px, &s_btnW[b], &s_btnH[b]);
    }
    if (!s_texHint)  s_texHint  = dm_bake("Up/Down: Select   [Enter]: Confirm   [Esc]: Resume",
                                         (float)(int)(hintH * 0.55f), &s_hintW, &s_hintH);

    for (b = 0; b < DM_BTN_COUNT; b++)
    {
        float bT = btnAreaT - (float)b * (btnH + gap);
        float bB = bT - btnH;
        s_geoBtn_T[b] = bT;
        s_geoBtn_B[b] = bB;
    }

    /* Store geometry for mouse */
    s_vpW = vpW; s_vpH = vpH;
    s_geoBtnL = btnL; s_geoBtnR = btnR;
    s_geoValid = 1;

    dm_build_white();

    glUseProgram(s_prog);
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

#define NX(px_) (-1.0f + 2.0f * (px_) / vpW)
#define NY(py_) (-1.0f + 2.0f * (py_) / vpH)

    /* Fullscreen dim */
    dm_quad(s_texWhite, NX(0.0f), NY(vpH), NX(vpW), NY(0.0f), 0.0f, 0.0f, 0.0f, 0.65f * dim);

    /* Panel background */
    dm_quad(s_texWhite, NX(panelL), NY(panelT), NX(panelR), NY(panelB), 0.06f, 0.06f, 0.08f, 0.95f * dim);
    /* Outer border */
    dm_quad(s_texWhite, NX(panelL), NY(panelT), NX(panelR), NY(panelT - 2.0f), 0.45f, 0.45f, 0.50f, 0.8f * dim);
    dm_quad(s_texWhite, NX(panelL), NY(panelB + 2.0f), NX(panelR), NY(panelB), 0.45f, 0.45f, 0.50f, 0.8f * dim);
    dm_quad(s_texWhite, NX(panelL), NY(panelT), NX(panelL + 2.0f), NY(panelB), 0.45f, 0.45f, 0.50f, 0.8f * dim);
    dm_quad(s_texWhite, NX(panelR - 2.0f), NY(panelT), NX(panelR), NY(panelB), 0.45f, 0.45f, 0.50f, 0.8f * dim);

    /* Title banner */
    dm_quad(s_texWhite, NX(panelL + 2.0f), NY(panelT - 2.0f), NX(panelR - 2.0f), NY(panelT - titleH),
            0.12f, 0.07f, 0.07f, 0.95f * dim);
    dm_quad(s_texWhite, NX(panelL + 2.0f), NY(panelT - titleH), NX(panelR - 2.0f), NY(panelT - titleH - 2.0f),
            0.55f, 0.15f, 0.10f, dim);

    if (s_texTitle)
    {
        float tx = panelL + (panelW - (float)s_titleW) * 0.5f;
        float ty = panelT - (titleH - (float)s_titleH) * 0.5f;
        dm_quad(s_texTitle, NX(tx), NY(ty), NX(tx + s_titleW), NY(ty - s_titleH), 1.0f, 0.88f, 0.4f, dim);
    }

    /* Buttons */
    for (b = 0; b < DM_BTN_COUNT; b++)
    {
        float  bT  = s_geoBtn_T[b];
        float  bB  = s_geoBtn_B[b];
        GLuint tex = s_texBtns[b];
        int    tw  = s_btnW[b];
        int    th  = s_btnH[b];

        if (b == s_sel)
        {
            /* Selected button: rich rust/crimson fill */
            dm_quad(s_texWhite, NX(btnL), NY(bT), NX(btnR), NY(bB), 0.45f, 0.16f, 0.12f, 0.88f * dim);
            /* Glowing border */
            dm_quad(s_texWhite, NX(btnL), NY(bT), NX(btnR), NY(bT - 1.5f), 0.95f, 0.5f, 0.3f, 0.9f * dim);
            dm_quad(s_texWhite, NX(btnL), NY(bB + 1.5f), NX(btnR), NY(bB), 0.95f, 0.5f, 0.3f, 0.9f * dim);
            dm_quad(s_texWhite, NX(btnL), NY(bT), NX(btnL + 1.5f), NY(bB), 0.95f, 0.5f, 0.3f, 0.9f * dim);
            dm_quad(s_texWhite, NX(btnR - 1.5f), NY(bT), NX(btnR), NY(bB), 0.95f, 0.5f, 0.3f, 0.9f * dim);
        }
        else
        {
            /* Unselected button */
            dm_quad(s_texWhite, NX(btnL), NY(bT), NX(btnR), NY(bB), 1.0f, 1.0f, 1.0f, 0.05f * dim);
            dm_quad(s_texWhite, NX(btnL), NY(bT), NX(btnR), NY(bT - 1.0f), 1.0f, 1.0f, 1.0f, 0.18f * dim);
            dm_quad(s_texWhite, NX(btnL), NY(bB + 1.0f), NX(btnR), NY(bB), 1.0f, 1.0f, 1.0f, 0.18f * dim);
            dm_quad(s_texWhite, NX(btnL), NY(bT), NX(btnL + 1.0f), NY(bB), 1.0f, 1.0f, 1.0f, 0.18f * dim);
            dm_quad(s_texWhite, NX(btnR - 1.0f), NY(bT), NX(btnR), NY(bB), 1.0f, 1.0f, 1.0f, 0.18f * dim);
        }

        if (tex)
        {
            float tx = btnL + (btnW - (float)tw) * 0.5f;
            float ty = bB + (btnH + (float)th) * 0.5f;
            float c  = (b == s_sel) ? 1.0f : 0.75f;
            dm_quad(tex, NX(tx), NY(ty), NX(tx + tw), NY(ty - th), c, c, c, dim);
        }
    }

    /* Footer hint */
    if (s_texHint)
    {
        float hx = panelL + (panelW - (float)s_hintW) * 0.5f;
        float hy = panelB + hintH * 0.72f;
        dm_quad(s_texHint, NX(hx), NY(hy), NX(hx + s_hintW), NY(hy - s_hintH), 0.72f, 0.72f, 0.76f, dim);
    }

    /* Mouse cursor */
#undef NX
#undef NY
    dm_draw_cursor(vpW, vpH, dim);

restore:
    glUseProgram((GLuint)prevProg);
    glBindVertexArray((GLuint)prevVao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prevBuf);
    glActiveTexture((GLenum)prevUnit);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    glBlendFuncSeparate((GLenum)prevSrcRgb, (GLenum)prevDstRgb, (GLenum)prevSrcA, (GLenum)prevDstA);
    glBlendEquationSeparate((GLenum)prevEqRgb, (GLenum)prevEqA);
    if (!prevBlend) glDisable(GL_BLEND);
    if (prevDepth)  glEnable(GL_DEPTH_TEST);
    if (prevCull)   glEnable(GL_CULL_FACE);

    /* PsyCross caches the last bound texture ID; invalidate so GR_SetTexture re-binds. */
    {
        extern unsigned int g_lastBoundTexture;
        g_lastBoundTexture = (unsigned int)-1;
    }
}
