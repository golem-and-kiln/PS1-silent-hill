/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PC_WEAPONS_POPUP_H
#define PC_WEAPONS_POPUP_H

/*
 * Diegetic Silent Hill 1 clickable Weapons popup opened from the "Weapons"
 * action button inside the Inventory screen (replaces the in-inventory Options
 * shortcut). Lists every owned melee and ranged weapon in Harry's inventory,
 * highlights the currently equipped weapon, lets players equip/unequip with a
 * click or Enter, and assign/unassign Quick Slots 1-4 right from the list.
 */

void Pc_WeaponsPopup_Preload(void);
int  Pc_WeaponsPopup_IsOpen(void);
int  Pc_WeaponsPopup_ConsumedEscape(void);
void Pc_WeaponsPopup_Open(void);
void Pc_WeaponsPopup_Close(void);
void Pc_WeaponsPopup_Update(void);
void Pc_WeaponsPopup_Draw(void);

#endif /* PC_WEAPONS_POPUP_H */
