/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#ifdef SH_PC_PORT

bool PC_PlayerManualReloadRequested(void);

/* Latched manual-reload request. Set on the bind's rising edge (sampled every
 * frame in Pc_ExtraActionsUpdate, weapon/ammo conditions checked at press time)
 * and cleared by whoever ACTS on it — clearing it in the query instead would
 * drop presses, since the free-aim FSM queries it every frame including on
 * frames it cannot start a reload. Self-expires after ~0.30s. */
extern int g_PcReloadRequest;

/* Rising-edge detection for a raw keyboard scancode. Returns true on the
 * frame the key transitions 0→1. Each scancode tracked separately. Used
 * for PC convenience hotkeys (M=map, I=inventory, R=reload) that live
 * outside the PSX controller mapping. */
bool PC_KeyboardKeyClicked(int sdlScancode);

/* OTS/TPS free-aim aim assist: snap the bullet aim point onto a nearby enemy's
 * body axis so a hit registers anywhere on the body (mouse) or with a magnetic
 * auto-aim window (controller). Returns the chosen g_SysWork.npcs[] index or
 * NO_VALUE, writing the aim point to *outAimPoint. See pc_combat.c. */
s32 Pc_AimAssistFind(const VECTOR3* camPos, const VECTOR3* camFwd, s32 aimRange, VECTOR3* outAimPoint);

/* Right-click aim + mouse-wheel weapon cycling & lower-then-raise viewmodel swap. */
s32  Pc_FindOwnedWeaponSlot(u8 invItemId);
void Pc_CommitAimWeaponSwap(u8 invItemId, s32 slot);
void Pc_FpsViewmodel_RequestWeaponSwap(s32 itemId, s32 slot);
void Pc_FpsViewmodel_CancelWeaponSwap(void);
int  Pc_FpsViewmodel_IsSwapping(void);
s32  Pc_FpsViewmodel_GetPendingSwapItem(void);

/* Quick Slots 1-4 gameplay triggers (implemented in pc_combat.c). */
int  Pc_QuickSlots_CanActivateGameplay(void);
void Pc_QuickSlots_TriggerWeaponEquip(u8 itemId, s32 invSlot);
int  Pc_QuickSlots_TriggerHealItem(u8 itemId);

/* Frame-stable Interact bind sampling (world examines, doors, pickups, text advance). */
int  Pc_InteractClicked(void);
int  Pc_InteractHeld(void);

/* Cosmetic FPS crouch toggle state, smooth eye-drop fraction [0..1], and speed multiplier. */
int   Pc_CrouchIsActive(void);
float Pc_CrouchFrac(void);
float Pc_CrouchSpeedScale(void);
s32   Pc_CrouchEyeDropY(s32 baseEyeY);

/* Pure-visual firearm firing feedback (MW2019 / Far Cry Sheesh! dual-layer 6-DOF springs).
 * Strictly firearms only (Handgun, Shotgun, Hunting Rifle, Hyper Blaster) — never melee. */
void Pc_VisualRecoil_TriggerFirearm(s32 weaponAttack);
void Pc_VisualRecoil_Update(float dt, int fastDamp, int hardReset);
void Pc_VisualRecoil_Reset(void);
void Pc_VisualRecoil_GetViewmodel(float* outPosX, float* outPosY, float* outPosZ,
                                  float* outPitchDeg, float* outYawDeg, float* outRollDeg);
void Pc_VisualRecoil_GetCamera(float* outPitchDeg, float* outYawDeg, float* outRollDeg);

#endif /* SH_PC_PORT */
