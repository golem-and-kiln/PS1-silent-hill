/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PC_QUICK_SLOTS_H
#define PC_QUICK_SLOTS_H

#include "common.h"

/*
 * King's Field 4-inspired 4-slot Quick Slots (keys 1-4) styled diegetically
 * for Silent Hill 1:
 *   - Fixed slots 1..4 holding any mix of owned weapons and healing items.
 *   - Automatically reconciles unowned/spent items out, auto-populates new
 *     pickups into empty slots, and persists assignments under User Data/Save.
 *   - Centered 4-slot assignment picker popup opened from the Inventory
 *     carousel (healing items) or the Weapons popup (weapons).
 *   - Bottom-left SH1 corner-bracket + CRT scanline 4-socket gameplay HUD.
 */

#define PC_QUICK_SLOTS_COUNT 4

void         Pc_QuickSlots_Preload(void);
void         Pc_QuickSlots_Update(void);
int          Pc_QuickSlots_UpdateInventory(void);
void         Pc_QuickSlots_DrawHud(void);
void         Pc_QuickSlots_DrawOverlay(void);

void         Pc_QuickSlots_OnSaveLoaded(void);
int          Pc_QuickSlots_IsEligible(u8 itemId);
int          Pc_QuickSlots_Find(u8 itemId);
int          Pc_QuickSlots_Count(void);
u8           Pc_QuickSlots_GetSlot(int slotIdx);
int          Pc_QuickSlots_Set(int slotIdx, u8 itemId);
int          Pc_QuickSlots_Remove(u8 itemId);
void         Pc_QuickSlots_ReconcileNow(void);

int          Pc_QuickSlots_IsPickerOpen(void);
int          Pc_QuickSlots_ConsumedEscape(void);
void         Pc_QuickSlots_OpenPicker(u8 itemId);
void         Pc_QuickSlots_ClosePicker(void);

unsigned int Pc_QuickSlots_GetIconTex(u8 itemId);
unsigned int Pc_QuickSlots_GetStarTex(int filled);
unsigned int Pc_QuickSlots_GetCloseTex(void);

#endif /* PC_QUICK_SLOTS_H */
