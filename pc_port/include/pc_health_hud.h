/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PC_HEALTH_HUD_H
#define PC_HEALTH_HUD_H

/*
 * Top-right Resident Evil-style transient Health Status HUD indicator
 * styled after Silent Hill 1's Status screen gradient (Good / Medium / Bad).
 *
 * Preload runs on the game loop before gameplay so TTF font disk reads never
 * contend with PsyCross's Fs queue inside the GL draw hook.
 * Update tracks player health transitions during live gameplay.
 * Draw runs from DbgOverlay_Render() with a self-contained GL state block.
 */
void Pc_HealthHud_Preload(void);
void Pc_HealthHud_Update(void);
void Pc_HealthHud_Draw(void);

#endif /* PC_HEALTH_HUD_H */
