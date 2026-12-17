/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <SDL2/SDL.h>
#include <PsyX/PsyX_public.h> /* PsyX_LookupGameControllerMapping / RawControllerBindHeld */
#include "game.h"
#include "pc_pick.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/screen/screen_data.h"
#include "bodyprog/player.h"
#include "bodyprog/chara/chara.h"
#include "bodyprog/math/math.h"
#include "bodyprog/collision/ray.h"
#include "pc_combat.h"
#include "pc_config.h"
#include "bodyprog/item_screens.h"
#include "sh_log.h"      /* SH_DBG */
#include "dbg_overlay.h" /* DbgOverlay_ToastLine — quick-heal result line */
#include <math.h>
#include <stdio.h>
#include "bodyprog/sound/sound_system.h"

extern const unsigned char* g_sdlKeyboardState;
extern int PsyX_RawControllerButtonHeld(int sdlGameControllerButton);
extern int                  g_PcAimDevice; /* 0 = mouse, 1 = controller (game_main.c) */

/* Player bullet "fat hitbox" — single source of truth shared with ray.c
 * (func_8006EE0C) and bodyprog_combat_8008A058.c (func_8008A3E0). The enemy
 * bullet-collision cylinder ([box.top..box.height] radius cylinder.field_2) is
 * only a narrow neck/upper-torso band, so only high shots registered. While the
 * PLAYER's gun bullet is traced (g_PcBulletHitActive, set around the trace in
 * func_8008A3E0), func_8006EE0C inflates that cylinder by these radius-relative
 * amounts so the whole VISIBLE body is hittable — for BOTH free-aim and the
 * classic auto-aim. The damage ray hits at the aimed height, so blood/impact
 * lands where shot. Aim-assist clamps its aim point to the SAME expanded span.
 * Both default-tunable; expand-Y is each side of the band. */
s32    g_PcBulletHitActive = 0;
q19_12 g_PcBulletVertMul   = Q12(2.0f); /* vertical reach added each side = 2x collision radius */
q19_12 g_PcBulletRadMul    = Q12(1.0f); /* horizontal radius added = 1x collision radius */

/* PC-only: one-frame request that a Quick Turn (animated 180) start this frame.
 * Set by Pc_ExtraActionsUpdate on the bind edge; consumed + cleared by
 * Player_LogicUpdate (native state machine or the movement shim). */
int g_PcQuickTurnRequest = 0;

/* PC-only: 1 while the Rear Look bind is HELD in a TPS/OTS camera. Set every
 * frame by Pc_RearLookUpdate; consumed by Pc_TpsCamera_Apply (orbit +180) and
 * the head-look override in Player_Update. */
int g_PcRearLookActive = 0;

/* PC-only: Quick Heal green screen pulse — Q12 seconds remaining. Counted down and
 * drawn each frame by Pc_HealFlashUpdate (hooked in game_main.c). 0 = no flash. */
s32 g_PcHealFlashTimer = 0;

/* Monotonic per-frame counter for the edge caches below. Bumped once per frame
 * by Pc_ExtraActionsUpdate. This must NOT be g_VBlanks: that is a per-frame
 * vblank DELTA (game_main.c, clamped MIN(...,V_BLANKS_MAX=4)), not a counter,
 * so at a steady frame rate it holds the same small value every frame and the
 * "resample once per frame" test below never fires again after slot creation.
 * The cached edge then freezes — stuck false (bind does nothing) or stuck true
 * (reload re-triggers every frame with no press), which is the reported
 * accidental/double reload. */
s32 g_PcInputFrame = 0;

/* Returns true on the frame `sdlScancode` transitions 0→1.
 *
 * Frame-stable: prev-state is sampled at most once per frame, so multiple
 * callers in the same frame all see the same rising-edge result. Without
 * this, a press that opens the inventory in gameplay state would also fire
 * a "rising edge" again the first time the inventory state queries it
 * (since each fresh slot starts with prev=0), instantly closing it. */
bool PC_KeyboardKeyClicked(int sdlScancode)
{
    #define PC_KEY_CACHE_SIZE 64 /* both schemes' reload/reload2/cycle/heal/quick-turn/weapon keys share this cache */
    static int  s_keys[PC_KEY_CACHE_SIZE]   = {0};
    static bool s_prev[PC_KEY_CACHE_SIZE]   = {0};
    static bool s_edge[PC_KEY_CACHE_SIZE]   = {0};
    static s32  s_frame[PC_KEY_CACHE_SIZE]  = {0};
    static int  s_count                     = 0;
    static bool s_initFrames                = false;

    if (!g_sdlKeyboardState) return false;

    int slot = -1;
    for (int i = 0; i < s_count; i++) {
        if (s_keys[i] == sdlScancode) { slot = i; break; }
    }
    if (slot < 0) {
        if (s_count >= PC_KEY_CACHE_SIZE) return false;
        slot = s_count++;
        s_keys[slot]  = sdlScancode;
        /* Seed prev with current held state — if the key is already down
         * when first queried, that's NOT a rising edge. */
        s_prev[slot]  = g_sdlKeyboardState[sdlScancode] != 0;
        s_edge[slot]  = false;
        s_frame[slot] = g_PcInputFrame;
        return false;
    }

    /* Resample only once per frame (per slot). Other call sites in the
     * same frame get the cached edge result. */
    if (s_frame[slot] != g_PcInputFrame) {
        bool nowHeld = g_sdlKeyboardState[sdlScancode] != 0;
        s_edge[slot] = nowHeld && !s_prev[slot];
        s_prev[slot] = nowHeld;
        s_frame[slot] = g_PcInputFrame;
    }
    return s_edge[slot];
}

/* Frame-stable rising edge of a PHYSICAL controller button (SDL game-controller
 * button index). Mirrors PC_KeyboardKeyClicked: prev-state is sampled at most once
 * per frame so multiple callers in one frame see the same edge. Reads the physical
 * controller (not the kb-merged pad), so a keyboard key on the same PSX bit can't
 * trigger a controller-only action. sdlButton < 0 (unbound) never fires. */
bool PC_RawControllerButtonClicked(int sdlButton)
{
    #define PC_PAD_CACHE_SIZE 16 /* both schemes' reload/cycle/heal/quick-turn buttons share this never-evicting cache */
    static int  s_btn[PC_PAD_CACHE_SIZE]    = {0};
    static bool s_prevP[PC_PAD_CACHE_SIZE]  = {0};
    static bool s_edgeP[PC_PAD_CACHE_SIZE]  = {0};
    static s32  s_frameP[PC_PAD_CACHE_SIZE] = {0};
    static int  s_countP                    = 0;

    if (sdlButton < 0) return false;

    int slot = -1;
    for (int i = 0; i < s_countP; i++) {
        if (s_btn[i] == sdlButton) { slot = i; break; }
    }
    if (slot < 0) {
        if (s_countP >= PC_PAD_CACHE_SIZE) return false;
        slot = s_countP++;
        s_btn[slot]    = sdlButton;
        s_prevP[slot]  = PsyX_RawControllerBindHeld(sdlButton) != 0;
        s_edgeP[slot]  = false;
        s_frameP[slot] = g_PcInputFrame;
        return false;
    }
    if (s_frameP[slot] != g_PcInputFrame) {
        bool nowHeld = PsyX_RawControllerBindHeld(sdlButton) != 0;
        s_edgeP[slot] = nowHeld && !s_prevP[slot];
        s_prevP[slot] = nowHeld;
        s_frameP[slot] = g_PcInputFrame;
    }
    return s_edgeP[slot];
}

/* Returns true on the rising edge of the manual-reload bind while a gun weapon is
 * equipped with reserve ammo available. Bound outside the PSX controller mapping so
 * every PSX button keeps its original semantics; now configurable on BOTH keyboard
 * (key_reload, default R) and controller (pad_reload, default unbound). The PSX game
 * had no manual reload — it fired automatically on empty; PC adds this convenience. */
static SDL_Scancode s_kbReload[2]  = { SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN };
static SDL_Scancode s_kbReload2[2] = { SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN }; /* keyboard secondary */
static int          s_padReload[2] = { -2, -2 }; /* [scheme]; -2 = unresolved */

static void Pc_ReloadBindsResolve(void)
{
    static int s_gen = -1;
    const ControlScheme* sc[2];
    int i;
    if (s_padReload[0] != -2 && s_gen == g_PcBindsGen) return;
    s_gen = g_PcBindsGen;
    sc[0] = &g_PcConfig.classic;
    sc[1] = &g_PcConfig.altcam;
    for (i = 0; i < 2; i++) {
        s_kbReload[i]  = SDL_GetScancodeFromName(sc[i]->keyReload);
        s_kbReload2[i] = SDL_GetScancodeFromName(sc[i]->keyReload2);
        s_padReload[i] = (sc[i]->padReload[0] != '\0')
                          ? (int)PsyX_LookupGameControllerMapping(sc[i]->padReload, SDL_CONTROLLER_BUTTON_INVALID)
                          : SDL_CONTROLLER_BUTTON_INVALID;
    }
}

/* Weapon/ammo conditions for a manual reload, evaluated at PRESS time only. */
static bool Pc_ManualReloadConditions(void)
{
    extern u8 g_Items_GunsMaxLoadAmmo[36]; /* clip capacity by weaponAttack (item_screens_3.c) */
    return g_SysWork.playerCombat.weaponAttack >= WEAPON_ATTACK(EquippedWeaponId_Handgun, AttackInputType_Tap) &&
           g_SysWork.playerCombat.totalWeaponAmmo != 0 &&
           INV_ITEM_GROUP(g_SavegamePtr->equippedWeapon) == InvItemGroup_GunWeapons &&
           /* Don't reload an already-full clip (PSX only auto-reloaded on empty):
            * without this a press on a full clip plays a pointless reload+SFX for
            * zero rounds, and a stray 2nd controller edge right after a reload tops
            * the clip re-triggers a second reload — the "double up". Same index the
            * reload itself uses: Items_AmmoReloadCalculation(gunIdx = weaponAttack). */
           g_SysWork.playerCombat.currentWeaponAmmo <
               g_Items_GunsMaxLoadAmmo[g_SysWork.playerCombat.weaponAttack] &&
           /* Not already mid-reload — rejecting the press outright (rather than
            * latching it) is what stops a second press queueing a double reload. */
           g_SysWork.playerWork.extra.upperBodyState != PlayerUpperBodyState_Reload;
}

/* Latched manual-reload request, sampled every frame in Pc_ExtraActionsUpdate and
 * consumed exactly once where the reload actually starts.
 *
 * The bind used to be sampled only from the two aim-gated call sites, so its
 * prev-state went stale whenever the gun was lowered: holding the key while
 * walking and then aiming produced a rising edge that never happened (phantom
 * reload on aim-entry), and releasing it mid-reload swallowed the next press.
 * Sampling unconditionally keeps prev current; the short latch carries a press
 * that lands on a frame the FSM can't act on (recoil, the dead frame after a
 * reload completes) instead of destroying it. */
int g_PcReloadRequest = 0;
static q19_12 s_reloadLatchT = 0;

/* Kept as the FSM-facing query — now just reads the latch. */
bool PC_PlayerManualReloadRequested(void)
{
    return g_PcReloadRequest != 0;
}

static void Pc_ManualReloadSample(int sch)
{
    int e1, e2, e3;

    Pc_ReloadBindsResolve();

    /* Evaluate all three into separate ints: `||` would short-circuit and skip
     * sampling the secondary/pad slots, leaving their prev-state stale. */
    e1 = (s_kbReload[sch]  != SDL_SCANCODE_UNKNOWN) && PC_KeyboardKeyClicked(s_kbReload[sch]);
    e2 = (s_kbReload2[sch] != SDL_SCANCODE_UNKNOWN) && PC_KeyboardKeyClicked(s_kbReload2[sch]);
    e3 = (s_padReload[sch] >= 0) && PC_RawControllerButtonClicked(s_padReload[sch]);

    if ((e1 || e2 || e3) && Pc_ManualReloadConditions()) {
        g_PcReloadRequest = 1;
        s_reloadLatchT    = Q12(0.30f);
    } else if (g_PcReloadRequest) {
        /* Keep the window short — a stale press resurfacing later IS the
         * spurious-reload symptom this is meant to remove. */
        s_reloadLatchT -= g_DeltaTime;
        if (s_reloadLatchT <= 0) g_PcReloadRequest = 0;
    }
}

/* ---- Cycle Weapons + Quick Heal (bound, dispatched once per frame) ---------- */

extern void GameFs_WeaponInfoUpdate(void); /* player.h — loads the equipped weapon model/anim */

/* Only the LIVE slots count. The game itself (Player_ItemRemove, the inventory
 * screen) never looks past inventorySlotCount; slots beyond it keep whatever
 * a previous save or session left there. Scanning all INV_ITEM_COUNT_MAX
 * found those ghosts: quick heal "used" a drink that was not in the
 * inventory (heal + green flash + toast, nothing removed) and weapon cycling
 * could pick a weapon that was no longer owned. */
static s32 Pc_FindItemSlot(u8 id)
{
    s32 i;
    for (i = 0; i < g_SavegamePtr->inventorySlotCount && i < INV_ITEM_COUNT_MAX; i++)
        if (g_SavegamePtr->items[i].id_0 == id) return i;
    return NO_VALUE;
}

s32 Pc_FindOwnedWeaponSlot(u8 invItemId)
{
    if (g_SavegamePtr == NULL) return NO_VALUE;
    return Pc_FindItemSlot(invItemId);
}

/* Safe to swap weapon / heal outside the menu: in gameplay, control enabled, and
 * the upper body idle/moving (not aiming/mid-swing/reloading — GameFs_WeaponInfoUpdate
 * does a blocking model load, so it must not fire mid-combat). */
static int Pc_ActionSafe(void)
{
    return g_GameWork.gameState == GameState_InGame &&
           g_SysWork.sysState   == SysState_Gameplay &&
           !g_Player_DisableControl &&
           g_SysWork.playerWork.extra.upperBodyState <= PlayerUpperBodyState_SidestepRightStumble;
}

/* Equip one owned weapon — mirrors the load-time re-equip block
 * (player_control.c:10312-10343) + the model reload. */
static void Pc_EquipWeapon(u8 invItemId, s32 slot)
{
    s32 groupId = INV_ITEM_GROUP(invItemId);
    s8  oldWeaponAttack = g_SysWork.playerCombat.weaponAttack;

    /* Silence the outgoing weapon, the way opening the inventory does.
     *
     * A quick switch is the whole of "open inventory, pick a weapon, close", and
     * the OPEN half is what stops weapon audio: item_screens_3.c calls
     * func_8004C564(0, NO_VALUE), whose NO_VALUE case runs func_8008B398 to take
     * all four weapon sound channels to zero. Cycling with the bound key skipped
     * it, so the chainsaw kept running audibly until the player opened the
     * inventory by hand -- and the same would hold for anything else holding a
     * weapon channel. Calling the game's own entry point rather than stopping
     * SFX ids by hand keeps the fade state machine (D_800C3960..63) consistent
     * with what the rest of the weapon-sound code expects to find. */
    func_8004C564(0, NO_VALUE);
    g_Inventory_EquippedItem                  = invItemId;
    g_SavegamePtr->equippedWeapon             = invItemId;
    g_SysWork.playerCombat.weaponAttack       = invItemId + InvItemId_KitchenKnife; /* +0x80; s8 truncates to EquippedWeaponId */
    g_SysWork.playerCombat.weaponInventoryIdx = slot;
    g_SysWork.playerCombat.currentWeaponAmmo  = g_SavegamePtr->items[slot].count_1;
    if (groupId == InvItemGroup_GunWeapons) {
        s32 a = Pc_FindItemSlot(invItemId + InvItemId_HealthDrink); /* ammo id = weapon + 32 */
        g_SysWork.playerCombat.totalWeaponAmmo = (a == NO_VALUE) ? 0 : (s8)g_SavegamePtr->items[a].count_1;
    } else {
        g_SysWork.playerCombat.totalWeaponAmmo = 0;
    }
    GameFs_WeaponInfoUpdate();

    /* Swap the VISIBLE held-weapon model too — GameFs_WeaponInfoUpdate only reloads
     * the info/anim/stat tables, NOT the geometry Harry holds (g_WorldGfxWork.heldItem).
     * Mirror the inventory-exit sequence: reattach the grip bones for the new weapon
     * class, point heldItem->itemId at the new weapon + queue its async model/texture
     * read, and un-hide it. WorldGfx_HeldItemDraw polls the async load every frame and
     * binds the new model when the read lands (a few frames later; no blocking wait, so
     * no stutter — a brief empty hand until it binds). */
    Gfx_PlayerHeldItemAttach(g_SysWork.playerCombat.weaponAttack);
    WorldGfx_PlayerPrevHeldItem(&g_SysWork.playerCombat);
    func_8003D01C();

    /* Shut the gas weapons down when switching off one.
     *
     * The chainsaw and the rock drill keep running state while equipped --
     * gasWeaponPowerTimer, which player_control counts down every frame, and
     * field_44.field_0 -- and that is what feeds the drill's smoke. The
     * inventory clears both on its way out (Inventory_ExitAnimEquippedItemUpdate,
     * item_screens_1.c:53), so switching there stops the effect; cycling with the
     * bound key never ran that path, and the smoke carried on until the player
     * opened the inventory and switched by hand.
     *
     * Same two conditions as the original, mirroring the inventory's EXIT half.
     * Check both g_Player_WeaponAttack and the previous combat weaponAttack so
     * sequential quick/wheel swaps also clear gas state before Inventory runs. */
    {
        u8 prevId = WEAPON_ATTACK_ID_GET(g_Player_WeaponAttack);
        u8 oldId  = WEAPON_ATTACK_ID_GET(oldWeaponAttack);

        if ((prevId == EquippedWeaponId_Chainsaw &&
             g_SysWork.playerCombat.weaponAttack != prevId) ||
            (prevId == EquippedWeaponId_RockDrill &&
             g_SysWork.playerCombat.weaponAttack != WEAPON_ATTACK(prevId, AttackInputType_Tap)) ||
            (oldId == EquippedWeaponId_Chainsaw &&
             g_SysWork.playerCombat.weaponAttack != oldId) ||
            (oldId == EquippedWeaponId_RockDrill &&
             g_SysWork.playerCombat.weaponAttack != WEAPON_ATTACK(oldId, AttackInputType_Tap)))
        {
            g_SysWork.playerWork.player.field_44.field_0 = 0;
            g_SysWork.playerWork.player.properties.player.gasWeaponPowerTimer = Q12(0.0f);
        }
    }

    g_Player_WeaponAttack = g_SysWork.playerCombat.weaponAttack;
}

static const u8 s_weaponCycleOrder[] = {
    InvItemId_KitchenKnife,
    InvItemId_Handgun,
    InvItemId_Shotgun,
    InvItemId_HuntingRifle,
    InvItemId_SteelPipe,
    InvItemId_Hammer,
    InvItemId_Axe,
    InvItemId_Chainsaw,
    InvItemId_RockDrill,
    InvItemId_Katana,
    InvItemId_HyperBlaster,
};

/* Step `steps` owned weapons forward (>0) or backward (<0) from `fromItemId`. */
static int Pc_StepOwnedWeapon(u8 fromItemId, int steps, u8* outItemId, s32* outSlot)
{
    s32 n = (s32)(sizeof(s_weaponCycleOrder) / sizeof(s_weaponCycleOrder[0]));
    s32 cur, dir, count, h, i, k;
    s32 chosenSlot = NO_VALUE;

    if (g_SavegamePtr == NULL || steps == 0)
        return 0;

    dir   = (steps > 0) ? 1 : -1;
    count = (steps > 0) ? steps : -steps;

    cur = (dir > 0) ? -1 : n;
    for (i = 0; i < n; i++)
    {
        if (s_weaponCycleOrder[i] == fromItemId)
        {
            cur = i;
            break;
        }
    }

    for (h = 0; h < count; h++)
    {
        int found = 0;
        for (k = 1; k <= n; k++)
        {
            s32 idx = (cur + dir * k) % n;
            s32 slot;
            if (idx < 0) idx += n;
            slot = Pc_FindItemSlot(s_weaponCycleOrder[idx]);
            if (slot != NO_VALUE)
            {
                cur        = idx;
                chosenSlot = slot;
                found      = 1;
                break;
            }
        }
        if (!found)
            return 0;
    }

    *outItemId = s_weaponCycleOrder[cur];
    *outSlot   = chosenSlot;
    return 1;
}

/* Commit a deferred aim/wheel weapon swap and reset transient combat/upper-body
 * state cleanly across Gun<->Gun, Gun<->Melee, Melee<->Melee, and Unarmed. */
void Pc_CommitAimWeaponSwap(u8 invItemId, s32 slot)
{
    extern int g_DebugThirdPersonCam;
    s_SubCharacter* player;
    s_PlayerExtra*  extra;
    u16 aimBtn;
    int keepAim, isGun;

    if (g_SavegamePtr == NULL || slot == NO_VALUE)
        return;

    Pc_EquipWeapon(invItemId, slot);

    player  = &g_SysWork.playerWork.player;
    extra   = &g_SysWork.playerWork.extra;
    aimBtn  = g_GameWorkPtr->config.controllerConfig.aim;
    keepAim = (((SDL_GetMouseState(NULL, NULL) & SDL_BUTTON(SDL_BUTTON_RIGHT)) != 0) ||
               ((g_Controller0->heldBtnFlags & aimBtn) != 0));
    isGun   = (g_SysWork.playerCombat.weaponAttack >= WEAPON_ATTACK(EquippedWeaponId_Handgun, AttackInputType_Tap));

    g_PcReloadRequest      = 0;
    g_SysWork.targetNpcIdx = NO_VALUE;
    g_Player_TargetNpcIdx  = NO_VALUE;
    player->properties.player.flags &= ~(PlayerFlag_Shooting | PlayerFlag_Unk2 | PlayerFlag_Unk11);
    extra->model.stateStep    = 0;
    extra->model.controlState = 0;

    if (keepAim)
    {
        g_SysWork.playerCombat.isAiming = true;
        if (!isGun || !g_DebugThirdPersonCam)
        {
            extra->upperBodyState = PlayerUpperBodyState_AimStart;
        }
        else
        {
            /* Free-aim gun: Pc_FreeAimGunUpperBody resets to PcGun_Aim and pins
             * the incoming weapon's Pc_AimHoldKf() on the very next tick. */
            extra->upperBodyState = PlayerUpperBodyState_None;
        }
    }
    else
    {
        g_SysWork.playerCombat.isAiming = false;
        extra->upperBodyState         = PlayerUpperBodyState_None;
        extra->model.anim.status      = ANIM_STATUS(HarryAnim_Idle, false);
        extra->model.anim.keyframeIdx = 0;
        extra->model.anim.time        = Q12(0.0f);
    }
}

/* Quantity in the first slot holding this id, 0 if absent.
 *
 * Pc_FindItemSlot matches on id_0 alone, which is right for weapons (a knife
 * legitimately carries count 0) but wrong here: a healing slot whose count has
 * been spent keeps its id until the slot is reused, so quick heal read it as
 * owned, healed off it, and flashed green with nothing in the inventory. */
static s32 Pc_HealItemCount(u8 id)
{
    s32 i;
    for (i = 0; i < g_SavegamePtr->inventorySlotCount && i < INV_ITEM_COUNT_MAX; i++)
        if (g_SavegamePtr->items[i].id_0 == id)
            return g_SavegamePtr->items[i].count_1;
    return 0;
}

/* Per-frame draw for the Quick Slots heal green pulse: an additive full-screen green TILE
 * that eases out over ~0.35s. Mirrors the screen-fade full-screen-tile path (static
 * double-buffered prims into OT2 bucket 4). Called from game_main.c after the fade
 * update. Self-gates on the timer, so it is byte-identical output when not healing. */
void Pc_HealFlashUpdate(void)
{
    static TILE     s_tile[2];
    static DR_TPAGE s_tp[2];
    int buf;
    s32 g;

    if (g_PcHealFlashTimer <= 0)
        return;

    g_PcHealFlashTimer -= g_DeltaTime; /* fps-independent countdown (Q12 seconds) */
    if (g_PcHealFlashTimer < 0)
        g_PcHealFlashTimer = 0;

    buf = g_ActiveBufferIdx;
    g   = (g_PcHealFlashTimer * 96) / Q12(0.35f); /* peak additive green ~96, eases to 0 */

    setTile(&s_tile[buf]);
    setSemiTrans(&s_tile[buf], 1);
    setRGB0(&s_tile[buf], 0, (u8)g, 0);
    setWH(&s_tile[buf], SCREEN_WIDTH * 4, SCREEN_HEIGHT * 2);
    setXY0(&s_tile[buf], -SCREEN_WIDTH, -SCREEN_HEIGHT); /* cover the full Hor+ width */

    setDrawTPage(&s_tp[buf], 0, 1, getTPageN(0, 1, 0, 0)); /* abr=1 = additive */

    AddPrim(&g_OtTags0[buf][4], &s_tile[buf]);
    AddPrim(&g_OtTags0[buf][4], &s_tp[buf]);
}

/* Low-health glow: a slow red pulse breathing in from the screen edges while
 * health is under 20 (the SH2 remake's cue). Four additive Gouraud bands,
 * red at the border fading to black inward, so it reads as a vignette rather
 * than a damage flash; the same OT2 bucket + additive tpage as the heal pulse.
 * Strength scales with the deficit (faint at 19 hp, full at the brink) and
 * breathes on a ~1.6 s cycle driven by the game clock, so it holds still with
 * the game. Optional: config low_health_glow (PC Options > HUD / quick options). */
void Pc_LowHealthGlowUpdate(void)
{
    #define GLOW_HP_MAX   20
    #define GLOW_PERIOD   Q12(1.6f)
    #define GLOW_R_MIN    36
    #define GLOW_R_MAX    112
    static POLY_G4  s_band[2][4];
    static DR_TPAGE s_tp[2];
    static s32      s_phase;
    extern int      g_PsxCutsceneActive;
    extern int      g_PsxPresentLastFrame;
    extern int      g_PcHorPlusEnabled;
    s32 hp, pulse, strength, r, halfW, halfH, dx, dy, buf, i;

    if (!g_PcConfig.lowHealthGlow)
        return;
    if (g_GameWork.gameState != GameState_InGame || g_SysWork.sysState != SysState_Gameplay)
        return;
    if (g_PsxCutsceneActive || g_PsxPresentLastFrame)
        return;

    hp = g_SysWork.playerWork.player.health >> Q12_SHIFT;
    if (hp <= 0 || hp >= GLOW_HP_MAX)
        return;

    s_phase += g_DeltaTime;
    while (s_phase >= GLOW_PERIOD)
        s_phase -= GLOW_PERIOD;
    pulse    = (Math_Sin((s32)(((s64)s_phase * 4096) / GLOW_PERIOD)) + Q12(1.0f)) >> 1; /* 0..4096 */
    strength = ((GLOW_HP_MAX - hp) * Q12(1.0f)) / GLOW_HP_MAX;                           /* 0..4096 by deficit */
    r        = GLOW_R_MIN + (((GLOW_R_MAX - GLOW_R_MIN) * pulse) >> 12);
    r        = (r * (Q12(0.5f) + (strength >> 1))) >> 12;                                 /* half at 19 hp, full at 0 */
    if (r <= 0)
        return;

    /* Centre-origin OT2 space (same as the heal tile). Hor+ shows more width
     * than the PSX frame, so the side bands follow the window's aspect. */
    halfH = SCREEN_HEIGHT / 2;
    halfW = SCREEN_WIDTH / 2;
    if (g_PcHorPlusEnabled && g_PcConfig.windowHeight > 0)
    {
        /* Same visible-extent bound the mesh cull and the overlay quads use:
         * window aspect * PAR / hfov. The old `halfH * winW / winH` dropped
         * both the pixel aspect and hfov, landing at ~199 units where the
         * visible half-extent at 16:9 is ~286 -- so the glow stopped well
         * short of the screen edges. See project_widescreen_frame_bound_class. */
        extern float g_PsxPixelAspect;
        extern float g_PsxWorldHScale;
        const float hs = (g_PsxWorldHScale > 0.01f) ? g_PsxWorldHScale : 1.0f;
        float       w  = (((float)halfH * (float)g_PcConfig.windowWidth) /
                          (float)g_PcConfig.windowHeight) * g_PsxPixelAspect / hs;

        halfW = (s32)(w + 0.5f);
        /* Cap well past 32:9 but inside the s16 prim range. */
        if (halfW > 512) halfW = 512;
        if (halfW < SCREEN_WIDTH / 2) halfW = SCREEN_WIDTH / 2;
    }
    dy  = (halfH * 27) / 100; /* halved 2026-08-25: the 55/40 bands swallowed a third of the screen */
    dx  = (halfW * 20) / 100;
    buf = g_ActiveBufferIdx;

    for (i = 0; i < 4; i++)
    {
        POLY_G4* q = &s_band[buf][i];
        setPolyG4(q);
        setSemiTrans(q, 1);
        switch (i)
        {
            case 0: /* top: red along the top edge, black at the inner edge */
                setXY4(q, -halfW, -halfH, halfW, -halfH, -halfW, -halfH + dy, halfW, -halfH + dy);
                setRGB0(q, (u8)r, 0, 0); setRGB1(q, (u8)r, 0, 0); setRGB2(q, 0, 0, 0); setRGB3(q, 0, 0, 0);
                break;
            case 1: /* bottom */
                setXY4(q, -halfW, halfH - dy, halfW, halfH - dy, -halfW, halfH, halfW, halfH);
                setRGB0(q, 0, 0, 0); setRGB1(q, 0, 0, 0); setRGB2(q, (u8)r, 0, 0); setRGB3(q, (u8)r, 0, 0);
                break;
            case 2: /* left */
                setXY4(q, -halfW, -halfH, -halfW + dx, -halfH, -halfW, halfH, -halfW + dx, halfH);
                setRGB0(q, (u8)r, 0, 0); setRGB1(q, 0, 0, 0); setRGB2(q, (u8)r, 0, 0); setRGB3(q, 0, 0, 0);
                break;
            default: /* right */
                setXY4(q, halfW - dx, -halfH, halfW, -halfH, halfW - dx, halfH, halfW, halfH);
                setRGB0(q, 0, 0, 0); setRGB1(q, (u8)r, 0, 0); setRGB2(q, 0, 0, 0); setRGB3(q, (u8)r, 0, 0);
                break;
        }
        AddPrim(&g_OtTags0[buf][4], q);
    }
    /* Added last so it is drawn first: additive blend for the bands above. */
    setDrawTPage(&s_tp[buf], 0, 1, getTPageN(0, 1, 0, 0));
    AddPrim(&g_OtTags0[buf][4], &s_tp[buf]);

    #undef GLOW_HP_MAX
    #undef GLOW_PERIOD
    #undef GLOW_R_MIN
    #undef GLOW_R_MAX
}

/* Safe to swap weapon via right-click + mouse wheel: in gameplay, controllable,
 * no menu/overlay/debug/cutscene active, not burning a match, not grabbed/dying,
 * and not mid-attack swing / recoil / reload. */
static int Pc_AimSwapSafe(void)
{
    extern int g_PcQuickOptionsActive;
    extern int g_PcMapPromptActive;
    extern int g_PcConsoleInputActive;
    extern int Pc_ScriptOwnsScene(void);
    extern int Pc_DebugMenu_IsOpen(void);
    extern int Pc_DebugMenu_IsTunerMode(void);

    return (g_SavegamePtr != NULL &&
            g_GameWork.gameState == GameState_InGame &&
            g_SysWork.sysState   == SysState_Gameplay &&
            !g_Player_DisableControl &&
            !Pc_ScriptOwnsScene() &&
            !g_PcQuickOptionsActive &&
            !g_PcMapPromptActive &&
            !g_PcConsoleInputActive &&
            !Pc_DebugMenu_IsOpen() &&
            !Pc_DebugMenu_IsTunerMode() &&
            g_SysWork.enablePlayerMatchAnim == 0 &&
            g_SysWork.playerWork.player.health > Q12(0.0f) &&
            g_SysWork.playerWork.extra.state <= PlayerState_Idle &&
            g_SysWork.playerWork.extra.upperBodyState <= PlayerUpperBodyState_AimStop) ? 1 : 0;
}

static void Pc_AimWheelWeaponSwapUpdate(void)
{
    extern int g_PsyX_WheelAccum;
    extern int g_PcFpsCam;
    extern int g_PcHideHarryFpsBody;
    static int s_prevWheelAccum = 0;

    int delta = g_PsyX_WheelAccum - s_prevWheelAccum;
    s_prevWheelAccum = g_PsyX_WheelAccum;

    if (delta == 0 || !Pc_AimSwapSafe())
        return;

    if ((SDL_GetMouseState(NULL, NULL) & SDL_BUTTON(SDL_BUTTON_RIGHT)) == 0)
        return;

    {
        int steps      = -delta; /* wheel down (-delta > 0) = next weapon; wheel up = previous weapon */
        s32 pending    = Pc_FpsViewmodel_GetPendingSwapItem();
        u8  fromId     = (pending != NO_VALUE) ? (u8)pending : g_SavegamePtr->equippedWeapon;
        u8  targetId   = InvItemId_Unequipped;
        s32 targetSlot = NO_VALUE;

        if (!Pc_StepOwnedWeapon(fromId, steps, &targetId, &targetSlot))
            return;

        if (g_PcFpsCam && g_PcHideHarryFpsBody)
        {
            if (targetId == g_SavegamePtr->equippedWeapon)
            {
                if (pending != NO_VALUE)
                    Pc_FpsViewmodel_CancelWeaponSwap();
            }
            else
            {
                Pc_FpsViewmodel_RequestWeaponSwap((s32)targetId, targetSlot);
            }
        }
        else
        {
            if (targetId != g_SavegamePtr->equippedWeapon)
                Pc_CommitAimWeaponSwap(targetId, targetSlot);
        }
    }
}

int Pc_QuickSlots_CanActivateGameplay(void)
{
    return Pc_AimSwapSafe();
}

void Pc_QuickSlots_TriggerWeaponEquip(u8 itemId, s32 invSlot)
{
    extern int g_PcFpsCam;
    extern int g_PcHideHarryFpsBody;

    if (g_SavegamePtr == NULL || invSlot < 0 || !Pc_AimSwapSafe())
        return;

    if (g_PcFpsCam && g_PcHideHarryFpsBody)
    {
        s32 pending = Pc_FpsViewmodel_GetPendingSwapItem();
        if (itemId == g_SavegamePtr->equippedWeapon)
        {
            if (pending != NO_VALUE)
                Pc_FpsViewmodel_CancelWeaponSwap();
        }
        else if (itemId != pending)
        {
            Pc_FpsViewmodel_RequestWeaponSwap((s32)itemId, invSlot);
        }
    }
    else
    {
        if (itemId != g_SavegamePtr->equippedWeapon)
            Pc_CommitAimWeaponSwap(itemId, invSlot);
    }
}

int Pc_QuickSlots_TriggerHealItem(u8 itemId)
{
    q19_12 health;
    s32    hp;

    if (g_SavegamePtr == NULL || !Pc_AimSwapSafe())
        return 0;

    if (itemId != InvItemId_HealthDrink && itemId != InvItemId_FirstAidKit && itemId != InvItemId_Ampoule)
        return 0;

    health = g_SysWork.playerWork.player.health;
    hp     = health >> Q12_SHIFT;
    if (hp <= 0 || hp >= 100)
    {
        Sd_PlaySfx(Sfx_MenuError, 0, 48);
        return 0;
    }

    if (Pc_HealItemCount(itemId) <= 0 || !Player_ItemRemove(itemId, 1))
        return 0;

    switch (itemId)
    {
        case InvItemId_FirstAidKit: health += Q12(80.0f); break;
        case InvItemId_HealthDrink: health += Q12(40.0f); break;
        case InvItemId_Ampoule:     health += Q12(100.0f); g_SavegamePtr->healthSaturation = Q12(300.0f); break;
    }

    g_SysWork.playerWork.player.health = CLAMP(health, Q12(0.0f), Q12(100.0f));
    Sd_PlaySfx(Sfx_Unk1325, -0x40, 0x40);
    g_PcHealFlashTimer = Q12(0.35f);
    return 1;
}

static int s_interactClicked = 0;
static int s_interactHeld    = 0;

static int Pc_InteractMouseButton(const char* name)
{
    if (!name) return 0;
    if ((name[0] == 'M' || name[0] == 'm') && (name[1] == 'o' || name[1] == 'O') &&
        (name[2] == 'u' || name[2] == 'U') && (name[3] == 's' || name[3] == 'S') &&
        (name[4] == 'e' || name[4] == 'E'))
    {
        switch (atoi(name + 5))
        {
            case 1: return SDL_BUTTON_LEFT;
            case 2: return SDL_BUTTON_RIGHT;
            case 3: return SDL_BUTTON_MIDDLE;
            case 4: return SDL_BUTTON_X1;
            case 5: return SDL_BUTTON_X2;
        }
    }
    return 0;
}

static void Pc_InteractSample(void)
{
    extern int g_PcConsoleInputActive;
    extern int g_PcConsoleSwallowInput;
    extern int g_PcQuickOptionsActive;
    extern int g_PcMapPromptActive;
    extern int Pc_BindPanel_IsOpen(void);
    extern int Pc_DebugMenu_IsOpen(void);
    extern int Pc_DebugMenu_IsTunerMode(void);
    extern int Pc_ConfirmDialog_IsOpen(void);
    extern int g_PsyX_WheelUpFrames, g_PsyX_WheelDownFrames;

    static SDL_Scancode s_kbInteract    = SDL_SCANCODE_UNKNOWN;
    static int          s_mbInteract    = 0;
    static int          s_wheelInteract = 0; /* 1 = wheel up, 2 = wheel down */
    static int          s_padInteract   = SDL_CONTROLLER_BUTTON_INVALID;
    static int          s_interactGen   = -1;
    static int          s_prevRaw       = 0;

    int rawHeld = 0;
    int overlayBlocked;

    if (s_interactGen != g_PcBindsGen)
    {
        const char* kb  = g_PcConfig.altcam.keyInteract;
        const char* pad = g_PcConfig.altcam.padInteract;
        s_interactGen   = g_PcBindsGen;
        s_kbInteract    = SDL_SCANCODE_UNKNOWN;
        s_mbInteract    = 0;
        s_wheelInteract = 0;
        if (kb && kb[0] && SDL_strcasecmp(kb, "NONE") != 0)
        {
            if (SDL_strcasecmp(kb, "MouseWheelUp") == 0)
                s_wheelInteract = 1;
            else if (SDL_strcasecmp(kb, "MouseWheelDown") == 0)
                s_wheelInteract = 2;
            else
            {
                s_mbInteract = Pc_InteractMouseButton(kb);
                if (s_mbInteract == 0)
                    s_kbInteract = SDL_GetScancodeFromName(kb);
            }
        }
        s_padInteract = (pad && pad[0] != '\0')
                            ? (int)PsyX_LookupGameControllerMapping(pad, SDL_CONTROLLER_BUTTON_INVALID)
                            : SDL_CONTROLLER_BUTTON_INVALID;
    }

    if (s_kbInteract != SDL_SCANCODE_UNKNOWN)
    {
        const Uint8* ks = g_sdlKeyboardState ? g_sdlKeyboardState : SDL_GetKeyboardState(NULL);
        if (ks && ks[s_kbInteract])
            rawHeld = 1;
    }
    if (s_mbInteract > 0 && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON(s_mbInteract)) != 0)
        rawHeld = 1;
    if (s_wheelInteract == 1 && g_PsyX_WheelUpFrames > 0)
        rawHeld = 1;
    if (s_wheelInteract == 2 && g_PsyX_WheelDownFrames > 0)
        rawHeld = 1;
    if (s_padInteract >= 0 && PsyX_RawControllerBindHeld(s_padInteract))
        rawHeld = 1;

    overlayBlocked = (g_PcConsoleInputActive ||
                      g_PcConsoleSwallowInput ||
                      g_PcQuickOptionsActive ||
                      g_PcMapPromptActive ||
                      Pc_BindPanel_IsOpen() ||
                      Pc_DebugMenu_IsOpen() ||
                      Pc_DebugMenu_IsTunerMode() ||
                      Pc_ConfirmDialog_IsOpen());

    s_interactClicked = (rawHeld && !s_prevRaw && !overlayBlocked) ? 1 : 0;
    s_interactHeld    = (rawHeld && !overlayBlocked) ? 1 : 0;
    s_prevRaw         = rawHeld;
}

int Pc_InteractClicked(void)
{
    return s_interactClicked;
}

int Pc_InteractHeld(void)
{
    return s_interactHeld;
}

static int   s_crouchActive = 0;
static float s_crouchFrac   = 0.0f;

static void Pc_CrouchUpdate(void)
{
    extern int  g_PcConsoleInputActive;
    extern int  g_PcConsoleSwallowInput;
    extern int  g_PcQuickOptionsActive;
    extern int  g_PcMapPromptActive;
    extern int  g_DebugCamEnabled;
    extern int  Pc_BindPanel_IsOpen(void);
    extern int  Pc_DebugMenu_IsOpen(void);
    extern int  Pc_DebugMenu_IsTunerMode(void);
    extern int  Pc_ConfirmDialog_IsOpen(void);
    extern int  Pc_ScriptOwnsScene(void);
    extern int  g_PsyX_WheelUpFrames, g_PsyX_WheelDownFrames;

    static SDL_Scancode s_kbCrouch    = SDL_SCANCODE_UNKNOWN;
    static int          s_mbCrouch    = 0;
    static int          s_wheelCrouch = 0; /* 1 = wheel up, 2 = wheel down */
    static int          s_padCrouch   = SDL_CONTROLLER_BUTTON_INVALID;
    static int          s_crouchGen   = -1;
    static int          s_prevRaw     = 0;
    static int          s_crouchMenuLatch = 0;

    int rawHeld = 0;
    int overlayBlocked;
    int scriptOwned;
    int inGameplayNow;

    if (s_crouchGen != g_PcBindsGen)
    {
        const char* kb  = g_PcConfig.keyCrouch;
        const char* pad = g_PcConfig.padCrouch;
        s_crouchGen   = g_PcBindsGen;
        s_kbCrouch    = SDL_SCANCODE_UNKNOWN;
        s_mbCrouch    = 0;
        s_wheelCrouch = 0;
        if (kb && kb[0] && SDL_strcasecmp(kb, "NONE") != 0)
        {
            if (SDL_strcasecmp(kb, "MouseWheelUp") == 0)
                s_wheelCrouch = 1;
            else if (SDL_strcasecmp(kb, "MouseWheelDown") == 0)
                s_wheelCrouch = 2;
            else
            {
                s_mbCrouch = Pc_InteractMouseButton(kb);
                if (s_mbCrouch == 0)
                    s_kbCrouch = SDL_GetScancodeFromName(kb);
            }
        }
        s_padCrouch = (pad && pad[0] != '\0' && SDL_strcasecmp(pad, "NONE") != 0)
                          ? (int)PsyX_LookupGameControllerMapping(pad, SDL_CONTROLLER_BUTTON_INVALID)
                          : SDL_CONTROLLER_BUTTON_INVALID;
    }

    if (s_kbCrouch != SDL_SCANCODE_UNKNOWN)
    {
        const Uint8* ks = g_sdlKeyboardState ? g_sdlKeyboardState : SDL_GetKeyboardState(NULL);
        if (ks && ks[s_kbCrouch])
        {
            int isCtrlBind = (s_kbCrouch == SDL_SCANCODE_LCTRL || s_kbCrouch == SDL_SCANCODE_RCTRL);
            int ctrlHeld   = (ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL]);
            if (isCtrlBind || !ctrlHeld)
                rawHeld = 1;
        }
    }
    if (s_mbCrouch > 0 && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON(s_mbCrouch)) != 0)
        rawHeld = 1;
    if (s_wheelCrouch == 1 && g_PsyX_WheelUpFrames > 0)
        rawHeld = 1;
    if (s_wheelCrouch == 2 && g_PsyX_WheelDownFrames > 0)
        rawHeld = 1;
    if (s_padCrouch >= 0 && PsyX_RawControllerBindHeld(s_padCrouch))
        rawHeld = 1;

    overlayBlocked = (g_PcConsoleInputActive ||
                      g_PcConsoleSwallowInput ||
                      g_PcQuickOptionsActive ||
                      g_PcMapPromptActive ||
                      g_DebugCamEnabled ||
                      Pc_BindPanel_IsOpen() ||
                      Pc_DebugMenu_IsOpen() ||
                      Pc_DebugMenu_IsTunerMode() ||
                      Pc_ConfirmDialog_IsOpen());

    /* Hard-reset outside gameplay/menus or across room transitions / attract demos. */
    if ((g_GameWork.gameState != GameState_InGame &&
         g_GameWork.gameState != GameState_LoadStatusScreen &&
         g_GameWork.gameState != GameState_InventoryScreen) ||
        g_SysWork.sysState == SysState_LoadRoom ||
        g_SysWork.sysState == SysState_LoadOverlay ||
        (g_SysWork.sysFlags & SysFlag_DemoActive))
    {
        s_crouchActive = 0;
        s_crouchFrac   = 0.0f;
        s_prevRaw      = rawHeld;
        if (!rawHeld)
            s_crouchMenuLatch = 0;
        else
            s_crouchMenuLatch = 1;
        return;
    }

    scriptOwned   = Pc_ScriptOwnsScene();
    inGameplayNow = (g_GameWork.gameState == GameState_InGame &&
                     g_SysWork.sysState == SysState_Gameplay &&
                     !g_Player_DisableControl &&
                     !overlayBlocked);

    if (!rawHeld)
        s_crouchMenuLatch = 0;
    else if (!inGameplayNow)
        s_crouchMenuLatch = 1;

    /* Smoothly stand back up on cutscenes, death, or enemy grab/knockdown. */
    if (scriptOwned ||
        g_SysWork.playerWork.player.health <= Q12(0.0f) ||
        g_SysWork.playerWork.extra.state >= PlayerState_Unk7)
    {
        s_crouchActive = 0;
    }
    else if (rawHeld && !s_prevRaw && inGameplayNow && !s_crouchMenuLatch)
    {
        s_crouchActive = !s_crouchActive;
    }

    s_prevRaw = rawHeld;

    if (g_GameWork.gameState == GameState_InGame &&
        g_SysWork.sysState == SysState_Gameplay &&
        !overlayBlocked)
    {
        float target = s_crouchActive ? 1.0f : 0.0f;
        float dt     = (float)g_DeltaTime / 4096.0f;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.05f) dt = 0.05f;
        if (s_crouchFrac < target)
        {
            s_crouchFrac += dt / 0.18f;
            if (s_crouchFrac > target) s_crouchFrac = target;
        }
        else if (s_crouchFrac > target)
        {
            s_crouchFrac -= dt / 0.18f;
            if (s_crouchFrac < target) s_crouchFrac = target;
        }
    }
}

int Pc_CrouchIsActive(void)
{
    return s_crouchActive;
}

float Pc_CrouchFrac(void)
{
    return s_crouchFrac * s_crouchFrac * (3.0f - 2.0f * s_crouchFrac);
}

float Pc_CrouchSpeedScale(void)
{
    return 1.0f - 0.60f * s_crouchFrac;
}

s32 Pc_CrouchEyeDropY(s32 baseEyeY)
{
    float crouchT = Pc_CrouchFrac();
    if (crouchT <= 0.0f || baseEyeY >= 0)
        return 0;
    /* Lower eye 45% toward Harry's feet (55% of standing eye height; PSX +Y is down). */
    return (s32)((float)(-baseEyeY) * 0.45f * crouchT + 0.5f);
}

/* Per-frame dispatch for bound PC actions (Interact, Crouch, Reload, Aim-Wheel Swap,
 * Quick Turn). Keyboard + physical controller, edge-detected. Called from game_main.c. */
void Pc_ExtraActionsUpdate(void)
{
    static SDL_Scancode s_kbQt[2]  = { SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN };
    static int          s_padQt[2] = { -2, -2 };
    extern int          g_DebugThirdPersonCam;
    int qtClicked, sch;

    g_PcInputFrame++; /* frame identity for the edge caches — see g_PcInputFrame */

    static int          s_actGen = -1;
    if (s_padQt[0] == -2 || s_actGen != g_PcBindsGen) {
        const ControlScheme* sc[2];
        s_actGen = g_PcBindsGen;
        int i;
        sc[0] = &g_PcConfig.classic;
        sc[1] = &g_PcConfig.altcam;
        for (i = 0; i < 2; i++) {
            s_kbQt[i]  = SDL_GetScancodeFromName(sc[i]->keyQuickTurn);
            s_padQt[i] = (sc[i]->padQuickTurn[0] != '\0') ? (int)PsyX_LookupGameControllerMapping(sc[i]->padQuickTurn, SDL_CONTROLLER_BUTTON_INVALID) : SDL_CONTROLLER_BUTTON_INVALID;
        }
    }
    sch = g_DebugThirdPersonCam ? 1 : 0;

    /* Sample the edges every frame (keeps prev-state current), act only in gameplay. */
    qtClicked = (s_kbQt[sch] != SDL_SCANCODE_UNKNOWN && PC_KeyboardKeyClicked(s_kbQt[sch])) ||
                (s_padQt[sch] >= 0 && PC_RawControllerButtonClicked(s_padQt[sch]));

    Pc_InteractSample();
    Pc_CrouchUpdate();
    Pc_ManualReloadSample(sch);
    Pc_AimWheelWeaponSwapUpdate();

    /* Reload is an AIMING action, so it must NOT be subject to Pc_ActionSafe's
     * movement-state ceiling (Aim=19 outranks SidestepRightStumble=18, so that
     * gate is false the entire time a gun is raised — which is the only time you
     * can reload). Pc_ExtraActionsUpdate runs before the combat FSM each frame,
     * so clearing the request here (as the old gate did) wiped it before the FSM
     * could ever see it: manual reload never fired. Drop it only when gameplay
     * itself ends; its own Pc_ManualReloadConditions gates when it is set, the
     * FSM consumes it, and the 0.30s latch carries a press the FSM can't act on. */
    if (g_GameWork.gameState != GameState_InGame ||
        g_SysWork.sysState   != SysState_Gameplay ||
        g_Player_DisableControl)
    {
        g_PcReloadRequest = 0;
        s_reloadLatchT    = 0;
    }

    if (!Pc_ActionSafe())
    {
        g_PcQuickTurnRequest = 0; /* not safe gameplay -> drop any pending turn */
        return;
    }

    /* Quick Slots 1-4 handle keys 1..4 exclusively (see pc_quick_slots.c).
     * Direct weapon selection hotkeys remain on 5..-. */
    {
        static const struct {
            SDL_Scancode key;
            u8           itemId;
        } s_directWeapons[] = {
            { SDL_SCANCODE_5,     InvItemId_SteelPipe },
            { SDL_SCANCODE_6,     InvItemId_Hammer },
            { SDL_SCANCODE_7,     InvItemId_Axe },
            { SDL_SCANCODE_8,     InvItemId_Chainsaw },
            { SDL_SCANCODE_9,     InvItemId_RockDrill },
            { SDL_SCANCODE_0,     InvItemId_Katana },
            { SDL_SCANCODE_MINUS, InvItemId_HyperBlaster },
        };

        for (int w = 0; w < (int)(sizeof(s_directWeapons) / sizeof(s_directWeapons[0])); w++)
        {
            if (PC_KeyboardKeyClicked(s_directWeapons[w].key))
            {
                u8 targetId = s_directWeapons[w].itemId;
                if (g_SavegamePtr->equippedWeapon != targetId)
                {
                    s32 slot = Pc_FindItemSlot(targetId);
                    if (slot != NO_VALUE)
                    {
                        Pc_EquipWeapon(targetId, slot);
                        break;
                    }
                }
            }
        }
    }

    /* Quick Turn: (re)assign the one-frame request every safe frame — never latch —
     * so a press the current player sub-state ignores (e.g. the AFK look-around idle)
     * can't queue a delayed 180 on the next movement input. Consumed + cleared in
     * Player_LogicUpdate (native state entry or shim latch). */
    g_PcQuickTurnRequest = qtClicked ? 1 : 0;
}

/* Per-frame HELD read for Rear Look: sets g_PcRearLookActive while the bind is
 * held during TPS/OTS gameplay (never FPS or classic). Consumed by the camera
 * (orbit +180) and the head-look override. Called from game_main.c. */
void Pc_RearLookUpdate(void)
{
    static SDL_Scancode s_kb[2]  = { SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN };
    static int          s_pad[2] = { -2, -2 };
    extern int          g_DebugThirdPersonCam;
    extern int          g_PcFpsCam;
    extern int          g_PcConsoleInputActive;
    extern int          g_PcQuickOptionsActive;
    const Uint8*        keys;
    int                 sch, held;

    static int          s_rlGen = -1;
    if (s_pad[0] == -2 || s_rlGen != g_PcBindsGen) {
        const ControlScheme* sc[2];
        int i;
        s_rlGen = g_PcBindsGen;
        sc[0] = &g_PcConfig.classic;
        sc[1] = &g_PcConfig.altcam;
        for (i = 0; i < 2; i++) {
            s_kb[i]  = SDL_GetScancodeFromName(sc[i]->keyRearLook);
            s_pad[i] = (sc[i]->padRearLook[0] != '\0') ? (int)PsyX_LookupGameControllerMapping(sc[i]->padRearLook, SDL_CONTROLLER_BUTTON_INVALID) : SDL_CONTROLLER_BUTTON_INVALID;
        }
    }
    sch  = g_DebugThirdPersonCam ? 1 : 0;
    keys = SDL_GetKeyboardState(NULL);
    held = ((keys && s_kb[sch] != SDL_SCANCODE_UNKNOWN && keys[s_kb[sch]]) ||
            (s_pad[sch] >= 0 && PsyX_RawControllerButtonHeld(s_pad[sch])));

    extern int Pc_DebugMenu_IsOpen(void);
    extern int Pc_DebugMenu_IsTunerMode(void);
    extern int g_PcMapPromptActive;
    g_PcRearLookActive = (held && g_DebugThirdPersonCam && !g_PcFpsCam &&
                          g_GameWork.gameState == GameState_InGame &&
                          g_SysWork.sysState   == SysState_Gameplay &&
                          !g_PcConsoleInputActive && !g_PcQuickOptionsActive && !g_PcMapPromptActive &&
                          !Pc_DebugMenu_IsOpen() && !Pc_DebugMenu_IsTunerMode()) ? 1 : 0;
}

/* OTS/TPS free-aim aim assist.
 *
 * Free-aim casts a single screen-center bullet ray; an enemy only takes a hit
 * when that ray threads its tight char-collision cylinder AND the separate
 * hand->target damage ray (cast from Harry's hand, offset from the camera eye)
 * threads that same cylinder. The parallax between the two origins meant you had
 * to land the reticle on a narrow strip near the enemy's central axis to score a
 * hit — the "tiny hitbox" feel.
 *
 * Fix: when the reticle is over an enemy's body (mouse) or near it (controller
 * auto-aim), return a point ON the enemy's vertical axis at the aimed height.
 * Pointing the gun at the axis guarantees the hand->target damage ray threads
 * the cylinder, so a hit registers anywhere on the body. The body is modeled as
 * a vertical capsule [box.top..box.height] of radius cylinder.field_2 — the same
 * extents the engine's character trace (func_8006EE0C box path) uses for bullets.
 *
 * camFwd is the unit (Q12) view forward; the ray is camPos + camFwd*t. Returns
 * the chosen NPC index in g_SysWork.npcs[] (or NO_VALUE), writing the world-space
 * aim point to *outAimPoint on success. Nearest qualifying enemy wins.
 */
#define AA_MOUSE_RADIUS_MUL  Q12(2.5f)  /* mouse: hittable radius = 1.8x collision radius (covers visible body) */
#define AA_CTRL_RADIUS_MUL   Q12(5.0f)  /* controller: close-range floor radius */
#define AA_CTRL_CONE_TAN     Q12(0.20f) /* controller: ~9deg magnetic auto-aim cone, scaled by distance */
#define AA_VERT_REACH_MUL    Q12(8.0f)  /* vertical window reach = 4x radius (the box collision span is a narrow neck/torso band, far shorter than the visible body) */
/* Absolute floor on the mouse activation window: several enemies animate their
 * collision radius down to ~0.05m (bloodsucker, twinfeeler, larval stalker),
 * making 2.5x radius a few pixels wide — reticle visibly on the body but no
 * snap, and the unsnapped hand-ray misses the tight cylinder by OTS parallax
 * (the "crosshair on them but no hit" report). 0.35m of reticle slop cannot
 * create false hits: the snap aims at the collision axis, so the bullet still
 * has to thread the real (inflated) cylinder. */
#define AA_MOUSE_RADIUS_FLOOR Q12(0.35f)

s32 Pc_AimAssistFind(const VECTOR3* camPos, const VECTOR3* camFwd, s32 aimRange, VECTOR3* outAimPoint)
{
    s32     bestIdx  = NO_VALUE;
    s32     bestK    = 0x7FFFFFFF;
    s32     bestPerp = 0x7FFFFFFF;
    VECTOR3 bestPt   = { 0, 0, 0 };
    int     isPad    = (g_PcAimDevice == 1);
    s64     fxz2;
    s32     i;

    /* |camFwd_xz|^2 (Q24). Camera pitch is clamped well short of vertical, so
     * this is never near zero, but guard the actual divisor (fxz2 >> 12) so a
     * near-vertical chest-anchored forward can't trigger an integer div-by-zero
     * (x86 idiv SIGFPE) below. */
    fxz2 = (s64)camFwd->vx * camFwd->vx + (s64)camFwd->vz * camFwd->vz;
    if ((fxz2 >> 12) <= 0)
        return NO_VALUE;

    for (i = 0; i < (s32)ARRAY_SIZE(g_SysWork.npcs); i++)
    {
        s_SubCharacter* npc = &g_SysWork.npcs[i];
        s32 cx, cz, dx, dz, radius;
        s32 yA, yB, yLo, yHi, vSlack, rayY, bodyH;
        s32 kmult, qx, qz, perpH, maxPerp;

        if (npc->model.charaId < Chara_AirScreamer || npc->model.charaId >= Chara_LockerDeadBody)
            continue; /* only damageable enemies (mirrors func_8008A3E0) */
        if (npc->collision.state == CharaCollisionState_Ignore)
            continue; /* skip only state 0, like the bullet trace itself — downed-
                       * but-alive enemies (state 1) still deserve the snap */
        if (npc->health <= Q12(0.0f))
            continue;

        radius = npc->collision.cylinder.field_2;
        radius = (s32)(((s64)radius * Pc_Pick_CollScale(npc)) >> 12); /* console SCALE */
        if (radius <= 0)
            continue;

        cx = npc->position.vx + npc->collision.shapeOffsets.box.vx;
        cz = npc->position.vz + npc->collision.shapeOffsets.box.vz;

        dx = cx - camPos->vx;
        dz = cz - camPos->vz;

        /* kmult (Q12) = the multiplier on camFwd putting the ray at its closest
         * horizontal approach to the enemy axis. Since |camFwd| == Q12(1.0),
         * kmult is also the world distance along the ray to that point. */
        kmult = (s32)(((s64)dx * camFwd->vx + (s64)dz * camFwd->vz) / (fxz2 >> 12));
        if (kmult <= 0 || kmult > aimRange)
            continue; /* behind the camera or past aim range */

        qx = camPos->vx + (s32)(((s64)camFwd->vx * kmult) >> 12);
        qz = camPos->vz + (s32)(((s64)camFwd->vz * kmult) >> 12);
        perpH = Math_Vector2MagCalc(cx - qx, cz - qz);

        /* Vertical body span (sign-convention agnostic) — this is the actual
         * bullet collision cylinder, but it's only a narrow neck/upper-torso
         * band (so the engine's auto-aim, which always aimed at it, registered
         * hits while manual free-aim only hit near the neck). */
        yA = npc->position.vy + npc->collision.box.top;
        yB = npc->position.vy + npc->collision.box.height;
        {
            q19_12 cs = Pc_Pick_CollScale(npc); /* console SCALE */
            yA = Pc_Pick_ScaleAbout(npc->position.vy, yA, cs);
            yB = Pc_Pick_ScaleAbout(npc->position.vy, yB, cs);
        }
        yLo = (yA < yB) ? yA : yB;
        yHi = (yA < yB) ? yB : yA;
        bodyH  = yHi - yLo;
        /* ACTIVATION window: cover the full VISIBLE body (radius-based, since the
         * collision span underestimates it), so aiming at head/chest/legs all
         * trigger the assist. The aim point is then clamped back into the real
         * cylinder span [yLo,yHi] below, so the damage ray still threads it. */
        vSlack = (s32)(((s64)radius * AA_VERT_REACH_MUL) >> 12);
        if (bodyH > vSlack)
            vSlack = bodyH;

        rayY = camPos->vy + (s32)(((s64)camFwd->vy * kmult) >> 12);
        if (rayY < yLo - vSlack || rayY > yHi + vSlack)
            continue; /* reticle above / below the body */

        if (isPad)
        {
            s32 cone  = (s32)(((s64)kmult * AA_CTRL_CONE_TAN) >> 12);
            s32 floor = (s32)(((s64)radius * AA_CTRL_RADIUS_MUL) >> 12);
            maxPerp = (cone > floor) ? cone : floor;
        }
        else
        {
            maxPerp = (s32)(((s64)radius * AA_MOUSE_RADIUS_MUL) >> 12);
            if (maxPerp < AA_MOUSE_RADIUS_FLOOR)
                maxPerp = AA_MOUSE_RADIUS_FLOOR;
        }
        if (perpH > maxPerp)
            continue; /* reticle not over / near the body */

        /* Nearest qualifying enemy wins (tie-break: most on-target). */
        if (kmult < bestK || (kmult == bestK && perpH < bestPerp))
        {
            VECTOR3 aim;
            /* Clamp the aim point into the EXPANDED bullet cylinder span (the
             * same inflation func_8006EE0C applies during the player's bullet
             * trace) — not the narrow collision band — so a leg/torso shot aims
             * at that height and the impact (blood) lands where you aimed. */
            s32 ev  = (s32)(((s64)radius * g_PcBulletVertMul) >> 12);
            s32 eLo = yLo - ev;
            s32 eHi = yHi + ev;
            aim.vx = cx;
            aim.vy = (rayY < eLo) ? eLo : (rayY > eHi) ? eHi : rayY;
            aim.vz = cz;

            /* Don't aim through walls: reject if level geometry blocks the eye
             * from the aim point. (Char trace excluded — we want the enemy.) */
            if (dx != 0 || dz != 0)
            {
                s_RayTrace occ;
                s32        distToAim = Math_Vector2MagCalc(aim.vx - camPos->vx, aim.vz - camPos->vz);
                if (Ray_TraceQuery(&occ, camPos, &aim) &&
                    occ.hitDistance < distToAim - radius)
                    continue; /* occluded */
            }

            bestIdx  = i;
            bestK    = kmult;
            bestPerp = perpH;
            bestPt   = aim;
        }
    }

    if (bestIdx != NO_VALUE)
        *outAimPoint = bestPt;

    return bestIdx;
}

/* ------------------------------------------------------------------ */
/* Firearm-Only Dual-Layer 6-DOF Visual Recoil (Far Cry Sheesh! model) */
/* ------------------------------------------------------------------ */

typedef struct
{
    float x, y, z;
} PcVisRecVec3;

typedef struct
{
    float kickBack;  /* -Z Q8 viewmodel recoil toward camera */
    float kickUp;    /* -Y Q8 viewmodel climb (PSX +Y is down) */
    float kickSide;  /* +/-X Q8 lateral jitter */
    float pitchUp;   /* +deg muzzle climb up */
    float rollAmp;   /* +/-deg axial twist */
    float yawAmp;    /* +/-deg horizontal muzzle yaw */
    float mainOmega; /* main spring stiffness (rad/s) */
    float mainZeta;  /* main spring damping ratio */
    float boltOmega; /* fast mechanical slide/bolt kick (rad/s) */
    float boltFrac;  /* fraction routed to bolt/slide layer */
    float camPitch;  /* +deg pure-visual camera pitch kick */
    float camRoll;   /* +/-deg pure-visual camera roll kick */
} PcVisRecProfile;

static PcVisRecVec3 s_vrPos        = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrPosVel     = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrAng        = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrAngVel     = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrBoltPos    = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrBoltPosVel = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrBoltAng    = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrBoltAngVel = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrCamAng     = { 0.0f, 0.0f, 0.0f };
static PcVisRecVec3 s_vrCamAngVel  = { 0.0f, 0.0f, 0.0f };

static float        s_vrMainOmega  = 24.0f;
static float        s_vrMainZeta   = 0.78f;
static float        s_vrBoltOmega  = 48.0f;
static float        s_vrBoltZeta   = 0.72f;
static float        s_vrCamOmega   = 27.6f;
static float        s_vrCamZeta    = 0.85f;
static unsigned int s_vrRng        = 0x9E3779B9u;
static int          s_vrRollSign   = 1;
static int          s_vrYawSign    = 1;
static int          s_vrSideSign   = 1;

static float Pc_VrRand01(void)
{
    if (s_vrRng == 0)
        s_vrRng = 0x9E3779B9u;
    s_vrRng ^= (s_vrRng << 13);
    s_vrRng ^= (s_vrRng >> 17);
    s_vrRng ^= (s_vrRng << 5);
    return (float)(s_vrRng & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

static float Pc_VrRandRange(float lo, float hi)
{
    return lo + (hi - lo) * Pc_VrRand01();
}

static float Pc_VrSoftHeadroom(float curVal, float impulseMag, float softCap)
{
    if (softCap <= 1e-6f)
        return impulseMag;
    return impulseMag / (1.0f + fabsf(curVal) / softCap);
}

static void Pc_VrStepSpring(PcVisRecVec3* x, PcVisRecVec3* v, float omega, float zeta, float dt)
{
    float w2 = omega * omega;
    float c2 = 2.0f * zeta * omega;
    float ax = -w2 * x->x - c2 * v->x;
    float ay = -w2 * x->y - c2 * v->y;
    float az = -w2 * x->z - c2 * v->z;
    v->x += ax * dt; x->x += v->x * dt;
    v->y += ay * dt; x->y += v->y * dt;
    v->z += az * dt; x->z += v->z * dt;
}

static void Pc_VrCleanTiny(PcVisRecVec3* x, PcVisRecVec3* v)
{
    if (fabsf(x->x) < 1e-4f && fabsf(v->x) < 1e-3f) { x->x = 0.0f; v->x = 0.0f; }
    if (fabsf(x->y) < 1e-4f && fabsf(v->y) < 1e-3f) { x->y = 0.0f; v->y = 0.0f; }
    if (fabsf(x->z) < 1e-4f && fabsf(v->z) < 1e-3f) { x->z = 0.0f; v->z = 0.0f; }
}

static float Pc_VrClamp(float v, float lo, float hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

void Pc_VisualRecoil_Reset(void)
{
    s_vrPos        = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrPosVel     = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrAng        = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrAngVel     = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrBoltPos    = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrBoltPosVel = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrBoltAng    = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrBoltAngVel = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrCamAng     = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };
    s_vrCamAngVel  = (PcVisRecVec3){ 0.0f, 0.0f, 0.0f };

    s_vrMainOmega  = 24.0f;
    s_vrMainZeta   = 0.78f;
    s_vrBoltOmega  = 48.0f;
    s_vrBoltZeta   = 0.72f;
    s_vrCamOmega   = 27.6f;
    s_vrCamZeta    = 0.85f;
}

void Pc_VisualRecoil_TriggerFirearm(s32 weaponAttack)
{
    PcVisRecProfile p;

    switch (weaponAttack)
    {
        case WEAPON_ATTACK(EquippedWeaponId_Handgun, AttackInputType_Tap):
            p = (PcVisRecProfile){ 7.5f, 2.2f, 0.9f, 5.8f, 2.4f, 1.1f, 24.0f, 0.74f, 48.0f, 0.32f, 0.55f, 0.50f };
            break;

        case WEAPON_ATTACK(EquippedWeaponId_Shotgun, AttackInputType_Tap):
            p = (PcVisRecProfile){ 14.5f, 4.2f, 1.6f, 9.5f, 4.0f, 1.8f, 16.5f, 0.76f, 38.0f, 0.28f, 1.45f, 1.20f };
            break;

        case WEAPON_ATTACK(EquippedWeaponId_HuntingRifle, AttackInputType_Tap):
            p = (PcVisRecProfile){ 16.0f, 4.5f, 1.5f, 10.5f, 3.6f, 1.6f, 14.5f, 0.80f, 35.0f, 0.25f, 1.70f, 1.35f };
            break;

        case WEAPON_ATTACK(EquippedWeaponId_HyperBlaster, AttackInputType_Tap):
            p = (PcVisRecProfile){ 5.0f, 1.4f, 0.8f, 3.2f, 1.8f, 0.9f, 29.0f, 0.78f, 56.0f, 0.40f, 0.35f, 0.35f };
            break;

        default:
            return; /* Strictly firearms only — zero melee/other feedback. */
    }

    s_vrMainOmega = p.mainOmega;
    s_vrMainZeta  = p.mainZeta;
    s_vrBoltOmega = p.boltOmega;
    s_vrBoltZeta  = 0.72f;
    s_vrCamOmega  = p.mainOmega * 1.15f;
    s_vrCamZeta   = 0.85f;

    if (s_vrRollSign == 0) s_vrRollSign = 1;
    if (s_vrYawSign  == 0) s_vrYawSign  = 1;
    if (s_vrSideSign == 0) s_vrSideSign = 1;
    if (Pc_VrRand01() < 0.72f) s_vrRollSign = -s_vrRollSign;
    if (Pc_VrRand01() < 0.72f) s_vrYawSign  = -s_vrYawSign;
    if (Pc_VrRand01() < 0.72f) s_vrSideSign = -s_vrSideSign;

    {
        const float alpha = 0.36f;
        const float beta  = 1.90f;

        float jPrimary = Pc_VrRandRange(0.88f, 1.14f);
        float jBack    = Pc_VrRandRange(0.90f, 1.12f);
        float jRoll    = Pc_VrRandRange(0.65f, 1.35f);
        float jYaw     = Pc_VrRandRange(0.65f, 1.35f);
        float jSide    = Pc_VrRandRange(0.65f, 1.35f);

        float ampBack  = -p.kickBack * jBack;                        /* -Z toward camera */
        float ampUp    = -p.kickUp   * jPrimary;                     /* -Y upward in PSX view */
        float ampSide  =  p.kickSide * jSide * (float)s_vrSideSign;  /* +/-X */
        float ampPitch =  p.pitchUp  * jPrimary;                     /* +deg muzzle climb UP */
        float ampYaw   =  p.yawAmp   * jYaw  * (float)s_vrYawSign;
        float ampRoll  =  p.rollAmp  * jRoll * (float)s_vrRollSign;

        float boltFrac = Pc_VrClamp(p.boltFrac, 0.0f, 0.60f);
        float mainFrac = 1.0f - boltFrac;

        float mainSide  = Pc_VrSoftHeadroom(s_vrPos.x, ampSide  * mainFrac, fabsf(ampSide)  * 1.65f);
        float mainUp    = Pc_VrSoftHeadroom(s_vrPos.y, ampUp    * mainFrac, fabsf(ampUp)    * 1.65f);
        float mainBack  = Pc_VrSoftHeadroom(s_vrPos.z, ampBack  * mainFrac, fabsf(ampBack)  * 1.65f);
        float mainPitch = Pc_VrSoftHeadroom(s_vrAng.x, ampPitch * mainFrac, fabsf(ampPitch) * 1.65f);
        float mainYaw   = Pc_VrSoftHeadroom(s_vrAng.y, ampYaw   * mainFrac, fabsf(ampYaw)   * 1.65f);
        float mainRoll  = Pc_VrSoftHeadroom(s_vrAng.z, ampRoll  * mainFrac, fabsf(ampRoll)  * 1.65f);

        s_vrPos.x    += mainSide  * alpha; s_vrPosVel.x    += mainSide  * beta * p.mainOmega;
        s_vrPos.y    += mainUp    * alpha; s_vrPosVel.y    += mainUp    * beta * p.mainOmega;
        s_vrPos.z    += mainBack  * alpha; s_vrPosVel.z    += mainBack  * beta * p.mainOmega;
        s_vrAng.x    += mainPitch * alpha; s_vrAngVel.x    += mainPitch * beta * p.mainOmega;
        s_vrAng.y    += mainYaw   * alpha; s_vrAngVel.y    += mainYaw   * beta * p.mainOmega;
        s_vrAng.z    += mainRoll  * alpha; s_vrAngVel.z    += mainRoll  * beta * p.mainOmega;

        float boltSide  = ampSide  * boltFrac;
        float boltUp    = ampUp    * boltFrac;
        float boltBack  = ampBack  * boltFrac;
        float boltPitch = ampPitch * boltFrac;
        float boltYaw   = ampYaw   * boltFrac;
        float boltRoll  = ampRoll  * boltFrac;

        s_vrBoltPos.x += boltSide  * alpha; s_vrBoltPosVel.x += boltSide  * beta * p.boltOmega;
        s_vrBoltPos.y += boltUp    * alpha; s_vrBoltPosVel.y += boltUp    * beta * p.boltOmega;
        s_vrBoltPos.z += boltBack  * alpha; s_vrBoltPosVel.z += boltBack  * beta * p.boltOmega;
        s_vrBoltAng.x += boltPitch * alpha; s_vrBoltAngVel.x += boltPitch * beta * p.boltOmega;
        s_vrBoltAng.y += boltYaw   * alpha; s_vrBoltAngVel.y += boltYaw   * beta * p.boltOmega;
        s_vrBoltAng.z += boltRoll  * alpha; s_vrBoltAngVel.z += boltRoll  * beta * p.boltOmega;

        s_vrPos.x     = Pc_VrClamp(s_vrPos.x,     -14.0f, 14.0f);
        s_vrPos.y     = Pc_VrClamp(s_vrPos.y,     -14.0f, 14.0f);
        s_vrPos.z     = Pc_VrClamp(s_vrPos.z,     -28.0f, 10.0f);
        s_vrBoltPos.x = Pc_VrClamp(s_vrBoltPos.x, -14.0f, 14.0f);
        s_vrBoltPos.y = Pc_VrClamp(s_vrBoltPos.y, -14.0f, 14.0f);
        s_vrBoltPos.z = Pc_VrClamp(s_vrBoltPos.z, -28.0f, 10.0f);

        s_vrAng.x     = Pc_VrClamp(s_vrAng.x,     -8.0f,  20.0f);
        s_vrAng.y     = Pc_VrClamp(s_vrAng.y,     -8.0f,   8.0f);
        s_vrAng.z     = Pc_VrClamp(s_vrAng.z,    -12.0f,  12.0f);
        s_vrBoltAng.x = Pc_VrClamp(s_vrBoltAng.x, -8.0f,  20.0f);
        s_vrBoltAng.y = Pc_VrClamp(s_vrBoltAng.y, -8.0f,   8.0f);
        s_vrBoltAng.z = Pc_VrClamp(s_vrBoltAng.z,-12.0f,  12.0f);

        {
            float cPitch = p.camPitch * Pc_VrRandRange(0.85f, 1.15f);
            float cRoll  = p.camRoll  * Pc_VrRandRange(0.65f, 1.35f) * (float)s_vrRollSign;
            float cYaw   = p.camRoll  * 0.25f * Pc_VrRandRange(0.65f, 1.35f) * (float)s_vrYawSign;

            cPitch = Pc_VrSoftHeadroom(s_vrCamAng.x, cPitch, (p.camPitch * 1.5f > 0.10f) ? (p.camPitch * 1.5f) : 0.10f);
            cYaw   = Pc_VrSoftHeadroom(s_vrCamAng.y, cYaw,   (p.camRoll  * 0.5f > 0.10f) ? (p.camRoll  * 0.5f) : 0.10f);
            cRoll  = Pc_VrSoftHeadroom(s_vrCamAng.z, cRoll,  (p.camRoll  * 1.5f > 0.10f) ? (p.camRoll  * 1.5f) : 0.10f);

            s_vrCamAng.x += cPitch * alpha; s_vrCamAngVel.x += cPitch * beta * s_vrCamOmega;
            s_vrCamAng.y += cYaw   * alpha; s_vrCamAngVel.y += cYaw   * beta * s_vrCamOmega;
            s_vrCamAng.z += cRoll  * alpha; s_vrCamAngVel.z += cRoll  * beta * s_vrCamOmega;

            s_vrCamAng.x = Pc_VrClamp(s_vrCamAng.x, -1.0f, 3.2f);
            s_vrCamAng.y = Pc_VrClamp(s_vrCamAng.y, -1.5f, 1.5f);
            s_vrCamAng.z = Pc_VrClamp(s_vrCamAng.z, -3.0f, 3.0f);
        }
    }
}

void Pc_VisualRecoil_Update(float dt, int fastDamp, int hardReset)
{
    if (hardReset)
    {
        Pc_VisualRecoil_Reset();
        return;
    }
    if (dt <= 0.0f)
        return;
    if (dt > 0.05f)
        dt = 0.05f;

    {
        float dampMult  = fastDamp ? 2.2f : 1.0f;
        float mainZeta  = s_vrMainZeta * dampMult;
        float boltZeta  = s_vrBoltZeta * dampMult;
        float camZeta   = s_vrCamZeta  * dampMult;
        int   nSub      = (int)ceilf(dt * 240.0f);
        float sdt;
        int   i;

        if (nSub < 1)  nSub = 1;
        if (nSub > 16) nSub = 16;
        sdt = dt / (float)nSub;

        for (i = 0; i < nSub; i++)
        {
            Pc_VrStepSpring(&s_vrPos,     &s_vrPosVel,     s_vrMainOmega, mainZeta, sdt);
            Pc_VrStepSpring(&s_vrAng,     &s_vrAngVel,     s_vrMainOmega, mainZeta, sdt);
            Pc_VrStepSpring(&s_vrBoltPos, &s_vrBoltPosVel, s_vrBoltOmega, boltZeta, sdt);
            Pc_VrStepSpring(&s_vrBoltAng, &s_vrBoltAngVel, s_vrBoltOmega, boltZeta, sdt);
            Pc_VrStepSpring(&s_vrCamAng,  &s_vrCamAngVel,  s_vrCamOmega,  camZeta,  sdt);
        }

        Pc_VrCleanTiny(&s_vrPos,     &s_vrPosVel);
        Pc_VrCleanTiny(&s_vrAng,     &s_vrAngVel);
        Pc_VrCleanTiny(&s_vrBoltPos, &s_vrBoltPosVel);
        Pc_VrCleanTiny(&s_vrBoltAng, &s_vrBoltAngVel);
        Pc_VrCleanTiny(&s_vrCamAng,  &s_vrCamAngVel);
    }
}

void Pc_VisualRecoil_GetViewmodel(float* outPosX, float* outPosY, float* outPosZ,
                                  float* outPitchDeg, float* outYawDeg, float* outRollDeg)
{
    if (outPosX)     *outPosX     = s_vrPos.x + s_vrBoltPos.x;
    if (outPosY)     *outPosY     = s_vrPos.y + s_vrBoltPos.y;
    if (outPosZ)     *outPosZ     = s_vrPos.z + s_vrBoltPos.z;
    if (outPitchDeg) *outPitchDeg = s_vrAng.x + s_vrBoltAng.x;
    if (outYawDeg)   *outYawDeg   = s_vrAng.y + s_vrBoltAng.y;
    if (outRollDeg)  *outRollDeg  = s_vrAng.z + s_vrBoltAng.z;
}

void Pc_VisualRecoil_GetCamera(float* outPitchDeg, float* outYawDeg, float* outRollDeg)
{
    if (outPitchDeg) *outPitchDeg = s_vrCamAng.x;
    if (outYawDeg)   *outYawDeg   = s_vrCamAng.y;
    if (outRollDeg)  *outRollDeg  = s_vrCamAng.z;
}
