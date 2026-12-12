/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PC_DEBUG_MENU_H
#define PC_DEBUG_MENU_H

#ifdef __cplusplus
extern "C" {
#endif

int  Pc_DebugMenu_IsOpen(void);
int  Pc_DebugMenu_IsTunerMode(void);
void Pc_DebugMenu_Open(void);
void Pc_DebugMenu_OpenTuner(void);
void Pc_DebugMenu_Close(void);
void Pc_DebugMenu_Toggle(void);
void Pc_DebugMenu_ToggleTuner(void);
void Pc_DebugMenu_Update(void);
void Pc_DebugMenu_Draw(void);

void Pc_DebugMenu_OpenOptions(void);
void Pc_ReturnToMainMenu(void);

extern int g_PcReturnToPauseMenu;

/* Pause Menu aliases */
#define Pc_PauseMenu_IsOpen  Pc_DebugMenu_IsOpen
#define Pc_PauseMenu_Open    Pc_DebugMenu_Open
#define Pc_PauseMenu_Close   Pc_DebugMenu_Close
#define Pc_PauseMenu_Toggle  Pc_DebugMenu_Toggle

void Pc_Debug_ApplyLoadout(void);
void Pc_Debug_SpawnSession(void);
void Pc_Debug_ResetZone(void);

#ifdef __cplusplus
}
#endif

#endif /* PC_DEBUG_MENU_H */
