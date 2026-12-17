/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * pc_quick_slots.c - King's Field 4-inspired 4-slot Quick Slots (keys 1-4)
 * styled diegetically for Silent Hill 1:
 *   - Fixed slots 1..4 holding any mix of owned weapons and healing items.
 *   - Auto-reconciles spent/unowned items, auto-populates new pickups, and
 *     persists slot assignments cleanly under User Data/Save/quick_slots.txt.
 *   - Renders a compact bottom-left corner-bracket + CRT scanline 4-socket HUD,
 *     an Inventory carousel quick-slot star pill (for healing items), and a
 *     centered SH1-styled 4-slot assignment picker popup.
 */

#include "game.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/item_screens.h"
#include "bodyprog/player.h"
#include "bodyprog/screen/screen_fade.h"
#include "bodyprog/sound/sound_system.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#include <SDL.h>
#include <PsyX/common/glad.h>
#include <PsyX/PsyX_backend.h>
#include <PsyX/PsyX_public.h>

extern int PsyX_RawControllerButtonHeld(int sdlGameControllerButton);

#include "stb_truetype.h"

#include "bodyprog/text/text_draw.h"
#include "font_region.h"
#include "main/fileinfo.h"
#include "pc_combat.h"
#include "pc_config.h"
#include "pc_item_unq.h"
#include "pc_mouse_cursor.h"
#include "pc_quick_slots.h"
#include "pc_weapons_popup.h"
#include "sh_log.h"

extern unsigned char* Pc_LangReadDiscFile(unsigned int sector, unsigned int size);
extern const char*    PcPort_GetGameDiscPath(void);
extern FILE*          Pc_LooseFOpen(const char* path, const char* mode);

#define QS_PI             3.14159265358979323846f
#define QS_SAVE_PATH      "User Data/Save/quick_slots.txt"
#define QS_ELIGIBLE_COUNT 14
#define QS_ICON_SIZE      128
#define QS_PIX_ICON_SIZE  48
#define QS_HUD_SOCK_SZ    28
#define QS_HUD_ICON_SZ    26
#define QS_HUD_GAP         4
#define QS_HUD_PAD_X       6
#define QS_HUD_PAD_Y       6
#define QS_HUD_W          (QS_HUD_PAD_X * 2 + PC_QUICK_SLOTS_COUNT * QS_HUD_SOCK_SZ + (PC_QUICK_SLOTS_COUNT - 1) * QS_HUD_GAP)
#define QS_HUD_H          (QS_HUD_PAD_Y * 2 + QS_HUD_SOCK_SZ)
#define QS_RAST_SIZE      256
#define QS_STAR_SIZE      48

static const u8 s_eligibleIds[QS_ELIGIBLE_COUNT] = {
    InvItemId_KitchenKnife,
    InvItemId_SteelPipe,
    InvItemId_Hammer,
    InvItemId_Axe,
    InvItemId_Katana,
    InvItemId_Chainsaw,
    InvItemId_RockDrill,
    InvItemId_Handgun,
    InvItemId_Shotgun,
    InvItemId_HuntingRifle,
    InvItemId_HyperBlaster,
    InvItemId_HealthDrink,
    InvItemId_FirstAidKit,
    InvItemId_Ampoule,
};

/* Core fixed-slot state (0 = empty) */
static u8    s_slots[PC_QUICK_SLOTS_COUNT] = { 0, 0, 0, 0 };
static u8    s_prevOwned[QS_ELIGIBLE_COUNT];
static int   s_loaded        = 0;
static int   s_prevValid     = 0;
static s32   s_lastTimer     = -1;
static float s_useFlash[PC_QUICK_SLOTS_COUNT];
static float s_pickupFlash[PC_QUICK_SLOTS_COUNT];
static Uint32 s_lastTickMs   = 0;
static int    s_tickInited   = 0;

/* Picker modal & Inventory star-pill state */
static int    s_pickerOpen        = 0;
static Uint32 s_pickerOpenMs      = 0;
static u8     s_pickerItem        = 0;
static int    s_pickerHoverSlot   = 0;
static int    s_pickerHoverClose  = 0;
static Uint32 s_escClosedMs       = 0;
static float  s_vpW               = 1920.0f;
static float  s_vpH               = 1080.0f;
static float  s_pkL, s_pkR, s_pkT, s_pkB;
static float  s_pkCloseL, s_pkCloseR, s_pkCloseT, s_pkCloseB;
static float  s_pkSlotL[PC_QUICK_SLOTS_COUNT], s_pkSlotR[PC_QUICK_SLOTS_COUNT];
static float  s_pkSlotT, s_pkSlotB;
static int    s_pkGeoValid        = 0;

/* Input edge tracking */
static int s_prevNumKey[PC_QUICK_SLOTS_COUNT];
static int s_prevQKey     = 0;
static int s_prevLeft     = 0;
static int s_prevRight    = 0;
static int s_prevEnter    = 0;
static int s_prevEsc      = 0;
static int s_prevDel      = 0;

/* Font (preloaded on game thread) */
static stbtt_fontinfo s_font;
static unsigned char* s_fontData   = NULL;
static int            s_fontOk     = 0;
static int            s_fontsTried = 0;

/* GL resources */
static GLuint s_prog        = 0;
static GLuint s_vao         = 0;
static GLuint s_vbo         = 0;
static GLint  s_locTex      = -1;
static GLint  s_locColor    = -1;
static int    s_glReady     = 0;

static GLuint s_texWhite     = 0;
static GLuint s_texHudCanvas = 0;
static GLuint s_texPsxBar    = 0;
static GLuint s_texStar[2]   = { 0, 0 };
static GLuint s_texClose     = 0;
static GLuint s_texClosePix  = 0;
static GLuint s_texCursor    = 0;
static GLuint s_texFont16    = 0;
static int    s_font16Tried  = 0;
static GLuint s_texIcon[QS_ELIGIBLE_COUNT];
static GLuint s_texIconPix[QS_ELIGIBLE_COUNT];
static unsigned char s_iconHudRgba[QS_ELIGIBLE_COUNT][QS_HUD_ICON_SZ * QS_HUD_ICON_SZ * 4];
static int    s_sharedBuilt   = 0;
static int    s_iconsFromDisc = 0;

/* Baked font textures keyed to vpH */
typedef struct
{
    GLuint tex;
    int    w;
    int    h;
} s_QsTex;

static int     s_bakedVpH = 0;
static s_QsTex s_texDigitsSm[11]; /* '0'..'9', '/' for compact counters */
static s_QsTex s_texDigitsMd[11]; /* '0'..'9', '/' for socket numerals & picker */
static s_QsTex s_texEmptyLbl;
static u8      s_bakedPickerItem = 0;
static s_QsTex s_texPickerTitle;
static u8      s_bakedSlotNameItem[PC_QUICK_SLOTS_COUNT];
static s_QsTex s_texSlotName[PC_QUICK_SLOTS_COUNT];

/* ------------------------------------------------------------------ */
/* Math / Utility Helpers                                             */
/* ------------------------------------------------------------------ */

static float qs_clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float qs_smoothstep(float e0, float e1, float x)
{
    float t = qs_clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static int qs_eligible_index(u8 itemId)
{
    int i;
    for (i = 0; i < QS_ELIGIBLE_COUNT; i++)
    {
        if (s_eligibleIds[i] == itemId)
            return i;
    }
    return -1;
}

static int qs_is_weapon(u8 itemId)
{
    s32 grp = INV_ITEM_GROUP(itemId);
    return (grp == InvItemGroup_MeleeWeapons || grp == InvItemGroup_GunWeapons) ? 1 : 0;
}

static s32 qs_find_save_slot(u8 itemId)
{
    s32 i, limit;
    if (g_SavegamePtr == NULL || qs_eligible_index(itemId) < 0)
        return NO_VALUE;

    limit = g_SavegamePtr->inventorySlotCount;
    if (limit > INV_ITEM_COUNT_MAX)
        limit = INV_ITEM_COUNT_MAX;

    for (i = 0; i < limit; i++)
    {
        if (g_SavegamePtr->items[i].id_0 == itemId)
        {
            if (INV_ITEM_GROUP(itemId) == InvItemGroup_HealthItems &&
                g_SavegamePtr->items[i].count_1 == 0)
            {
                return NO_VALUE;
            }
            return i;
        }
    }
    return NO_VALUE;
}

/* Display badge quantity for a slotted item:
 *   - Healing items: total count (>=1)
 *   - Firearms (except HyperBlaster): magazine ammo (>=0; return outHasCount=1)
 *   - Melee / HyperBlaster: outHasCount=0 */
static int qs_item_display_count(u8 itemId, int* outHasCount, int* outEmptyWarn)
{
    s32 slot = qs_find_save_slot(itemId);
    if (outHasCount)  *outHasCount  = 0;
    if (outEmptyWarn) *outEmptyWarn = 0;
    if (slot == NO_VALUE)
        return 0;

    if (INV_ITEM_GROUP(itemId) == InvItemGroup_HealthItems)
    {
        if (outHasCount) *outHasCount = 1;
        return (int)g_SavegamePtr->items[slot].count_1;
    }
    if (INV_ITEM_GROUP(itemId) == InvItemGroup_GunWeapons && itemId != InvItemId_HyperBlaster)
    {
        int mag = (int)g_SavegamePtr->items[slot].count_1;
        if (outHasCount)  *outHasCount  = 1;
        if (outEmptyWarn) *outEmptyWarn = (mag == 0) ? 1 : 0;
        return mag;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Persistence & State Machine (User Data/Save/quick_slots.txt)       */
/* ------------------------------------------------------------------ */

static void qs_ensure_save_dir(void)
{
#if defined(_WIN32)
    _mkdir("User Data");
    _mkdir("User Data/Save");
#else
    mkdir("User Data", 0755);
    mkdir("User Data/Save", 0755);
#endif
}

static void qs_save_file(void)
{
    FILE* f;
    int   i;

    qs_ensure_save_dir();
    f = fopen(QS_SAVE_PATH, "w");
    if (!f)
        return;

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        fprintf(f, "slot%d=%u\n", i, (unsigned)s_slots[i]);

    fclose(f);
}

static int qs_load_file(void)
{
    FILE* f;
    char  line[128];
    u8    loaded[PC_QUICK_SLOTS_COUNT];
    int   saw = 0, i, j;

    memset(loaded, 0, sizeof(loaded));
    f = fopen(QS_SAVE_PATH, "r");
    if (!f)
        return 0;

    while (fgets(line, sizeof(line), f))
    {
        if (strncmp(line, "slot", 4) == 0 && line[4] >= '0' && line[4] <= '3' && line[5] == '=')
        {
            int  idx = line[4] - '0';
            long val = strtol(line + 6, NULL, 10);
            if (val > 0 && val < 256 && qs_eligible_index((u8)val) >= 0)
                loaded[idx] = (u8)val;
            else
                loaded[idx] = 0;
            saw = 1;
        }
    }
    fclose(f);
    if (!saw)
        return 0;

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        if (loaded[i] == 0)
            continue;
        for (j = 0; j < i; j++)
        {
            if (loaded[j] == loaded[i])
            {
                loaded[i] = 0;
                break;
            }
        }
    }

    memcpy(s_slots, loaded, sizeof(s_slots));
    return 1;
}

static void qs_seed_initial_from_inventory(void)
{
    int i, next = 0;

    memset(s_slots, 0, sizeof(s_slots));
    if (g_SavegamePtr == NULL)
        return;

    /* Put equipped weapon in Slot 1 if owned and eligible */
    if (g_SavegamePtr->equippedWeapon != InvItemId_Unequipped &&
        qs_find_save_slot(g_SavegamePtr->equippedWeapon) != NO_VALUE)
    {
        s_slots[next++] = g_SavegamePtr->equippedWeapon;
    }

    for (i = 0; i < QS_ELIGIBLE_COUNT && next < PC_QUICK_SLOTS_COUNT; i++)
    {
        u8 id = s_eligibleIds[i];
        if (Pc_QuickSlots_Find(id) >= 0)
            continue;
        if (qs_find_save_slot(id) != NO_VALUE)
            s_slots[next++] = id;
    }
}

int Pc_QuickSlots_IsEligible(u8 itemId)
{
    return (qs_eligible_index(itemId) >= 0) ? 1 : 0;
}

int Pc_QuickSlots_Find(u8 itemId)
{
    int i;
    if (itemId == 0)
        return -1;
    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        if (s_slots[i] == itemId)
            return i;
    }
    return -1;
}

int Pc_QuickSlots_Count(void)
{
    int i, n = 0;
    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        if (s_slots[i] != 0)
            n++;
    }
    return n;
}

u8 Pc_QuickSlots_GetSlot(int slotIdx)
{
    if (slotIdx < 0 || slotIdx >= PC_QUICK_SLOTS_COUNT)
        return 0;
    return s_slots[slotIdx];
}

int Pc_QuickSlots_Set(int slotIdx, u8 itemId)
{
    int i;
    if (slotIdx < 0 || slotIdx >= PC_QUICK_SLOTS_COUNT)
        return 0;

    if (itemId == 0)
    {
        if (s_slots[slotIdx] == 0)
            return 0;
        s_slots[slotIdx] = 0;
        qs_save_file();
        return 1;
    }

    if (qs_eligible_index(itemId) < 0 || qs_find_save_slot(itemId) == NO_VALUE)
        return 0;

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        if (i != slotIdx && s_slots[i] == itemId)
            s_slots[i] = 0;
    }
    s_slots[slotIdx]          = itemId;
    s_pickupFlash[slotIdx]    = 0.65f;
    qs_save_file();
    return 1;
}

int Pc_QuickSlots_Remove(u8 itemId)
{
    int idx = Pc_QuickSlots_Find(itemId);
    if (idx < 0)
        return 0;
    s_slots[idx] = 0;
    qs_save_file();
    return 1;
}

static int qs_reconcile_internal(void)
{
    int i, j, changed = 0;
    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        u8 id = s_slots[i];
        if (id == 0)
            continue;
        if (qs_find_save_slot(id) == NO_VALUE)
        {
            s_slots[i] = 0;
            changed    = 1;
            continue;
        }
        for (j = 0; j < i; j++)
        {
            if (s_slots[j] == id)
            {
                s_slots[i] = 0;
                changed    = 1;
                break;
            }
        }
    }
    return changed;
}

void Pc_QuickSlots_ReconcileNow(void)
{
    if (qs_reconcile_internal())
        qs_save_file();
}

void Pc_QuickSlots_OnSaveLoaded(void)
{
    s_loaded    = 0;
    s_prevValid = 0;
    s_pickerOpen = 0;
    memset(s_useFlash, 0, sizeof(s_useFlash));
    memset(s_pickupFlash, 0, sizeof(s_pickupFlash));
}

static void qs_sync_inventory(int allowPickup)
{
    u8  curOwned[QS_ELIGIBLE_COUNT];
    int i, changed = 0;

    if (g_SavegamePtr == NULL)
        return;

    for (i = 0; i < QS_ELIGIBLE_COUNT; i++)
        curOwned[i] = (qs_find_save_slot(s_eligibleIds[i]) != NO_VALUE) ? 1 : 0;

    if (!s_loaded)
    {
        s_loaded = 1;
        if (!qs_load_file())
        {
            qs_seed_initial_from_inventory();
            changed = 1;
        }
        if (qs_reconcile_internal())
            changed = 1;
        memcpy(s_prevOwned, curOwned, sizeof(s_prevOwned));
        s_prevValid = 1;
        if (changed)
            qs_save_file();
        return;
    }

    if (qs_reconcile_internal())
        changed = 1;

    if (!s_prevValid)
    {
        memcpy(s_prevOwned, curOwned, sizeof(s_prevOwned));
        s_prevValid = 1;
    }
    else if (allowPickup)
    {
        for (i = 0; i < QS_ELIGIBLE_COUNT; i++)
        {
            if (curOwned[i] && !s_prevOwned[i])
            {
                u8 id = s_eligibleIds[i];
                if (Pc_QuickSlots_Find(id) < 0)
                {
                    int s;
                    for (s = 0; s < PC_QUICK_SLOTS_COUNT; s++)
                    {
                        if (s_slots[s] == 0)
                        {
                            s_slots[s]       = id;
                            s_pickupFlash[s] = 0.90f;
                            changed          = 1;
                            break;
                        }
                    }
                }
            }
        }
    }

    memcpy(s_prevOwned, curOwned, sizeof(s_prevOwned));
    if (changed)
        qs_save_file();
}

/* ------------------------------------------------------------------ */
/* Fonts & Procedural Diegetic Assets                                 */
/* ------------------------------------------------------------------ */

static unsigned char* qs_read_file(const char* path)
{
    FILE*          f = fopen(path, "rb");
    long           n;
    unsigned char* buf;

    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0)
    {
        fclose(f);
        return NULL;
    }
    buf = (unsigned char*)malloc((size_t)n);
    if (!buf)
    {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n)
    {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    return buf;
}

void Pc_QuickSlots_Preload(void)
{
    static const char* paths[] = {
        "<path/to/georgia.ttf>",
        "<path/to/times.ttf>",
        "<path/to/pala.ttf>",
        "gamedata/font/Oswald-Regular.ttf",
        "<path/to/segoeui.ttf>",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
    };
    int i;

    if (s_fontsTried)
        return;
    s_fontsTried = 1;

    for (i = 0; i < (int)(sizeof(paths) / sizeof(paths[0])); i++)
    {
        unsigned char* data = qs_read_file(paths[i]);
        if (!data)
            continue;
        if (stbtt_InitFont(&s_font, data, stbtt_GetFontOffsetForIndex(data, 0)))
        {
            s_fontData = data;
            s_fontOk   = 1;
            SH_DBG("[QUICK_SLOTS] font: %s", paths[i]);
            return;
        }
        free(data);
    }
}

static GLuint qs_make_shader(GLenum type, const char* src, const char* what)
{
    GLuint      sh       = glCreateShader(type);
    GLint       ok       = 0;
    const char* parts[2] = { PsyX_Shader_Preamble(type == GL_FRAGMENT_SHADER, PSYX_GLSL_LEGACY), src };

    glShaderSource(sh, 2, parts, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512];
        glGetShaderInfoLog(sh, (GLsizei)sizeof(log), NULL, log);
        SH_DBG("[QUICK_SLOTS] %s shader failed: %s", what, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint qs_upload_rgba(const unsigned char* rgba, int w, int h, GLint filterMode)
{
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filterMode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filterMode);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return t;
}

/* ---- 2D SDF Helpers (shared by star / close textures) & 3D TMD+TIM Item Renderer ---- */

static float qs_sd_seg(float px, float py, float ax, float ay, float bx, float by, float r)
{
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float den = bax * bax + bay * bay;
    float h   = (den > 1e-6f) ? qs_clampf((pax * bax + pay * bay) / den, 0.0f, 1.0f) : 0.0f;
    float dx  = pax - bax * h;
    float dy  = pay - bay * h;
    return sqrtf(dx * dx + dy * dy) - r;
}

static float qs_sd_tri(float px, float py, float x0, float y0, float x1, float y1, float x2, float y2)
{
    float e0x = x1 - x0, e0y = y1 - y0, v0x = px - x0, v0y = py - y0;
    float e1x = x2 - x1, e1y = y2 - y1, v1x = px - x1, v1y = py - y1;
    float e2x = x0 - x2, e2y = y0 - y2, v2x = px - x2, v2y = py - y2;
    float c0  = v0x - e0x * qs_clampf((v0x * e0x + v0y * e0y) / fmaxf(1e-6f, e0x * e0x + e0y * e0y), 0.0f, 1.0f);
    float c0y = v0y - e0y * qs_clampf((v0x * e0x + v0y * e0y) / fmaxf(1e-6f, e0x * e0x + e0y * e0y), 0.0f, 1.0f);
    float c1  = v1x - e1x * qs_clampf((v1x * e1x + v1y * e1y) / fmaxf(1e-6f, e1x * e1x + e1y * e1y), 0.0f, 1.0f);
    float c1y = v1y - e1y * qs_clampf((v1x * e1x + v1y * e1y) / fmaxf(1e-6f, e1x * e1x + e1y * e1y), 0.0f, 1.0f);
    float c2  = v2x - e2x * qs_clampf((v2x * e2x + v2y * e2y) / fmaxf(1e-6f, e2x * e2x + e2y * e2y), 0.0f, 1.0f);
    float c2y = v2y - e2y * qs_clampf((v2x * e2x + v2y * e2y) / fmaxf(1e-6f, e2x * e2x + e2y * e2y), 0.0f, 1.0f);
    float s   = ((e0x * e2y - e0y * e2x) >= 0.0f) ? 1.0f : -1.0f;
    float d0  = c0 * c0 + c0y * c0y;
    float d1  = c1 * c1 + c1y * c1y;
    float d2  = c2 * c2 + c2y * c2y;
    float md  = fminf(d0, fminf(d1, d2));
    float k0  = s * (v0x * e0y - v0y * e0x);
    float k1  = s * (v1x * e1y - v1y * e1x);
    float k2  = s * (v2x * e2y - v2y * e2x);
    float mk  = fmaxf(k0, fmaxf(k1, k2));
    float sd  = sqrtf(md);
    return (mk <= 0.0f) ? -sd : sd;
}

static float qs_op_union(float d1, float d2) { return (d1 < d2) ? d1 : d2; }

static u16 qs_rd16(const u8* p)
{
    return (u16)p[0] | ((u16)p[1] << 8);
}

static s16 qs_rd16s(const u8* p)
{
    return (s16)qs_rd16(p);
}

static u32 qs_rd32(const u8* p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static unsigned char* qs_read_file_bytes(s32 fileIdx, size_t* outSize)
{
    const s_FileInfo* file;
    unsigned int      size;

    if (outSize)
        *outSize = 0;
    if (fileIdx < 0 || fileIdx >= FS_FILE_COUNT)
        return NULL;

    file = &g_FileTable[fileIdx];

    if (g_PcConfig.allowLooseFiles)
    {
        const char* folder = g_FilePaths[file->pathIdx];
        char        strippedFolder[16];
        char        nameBuf[32];
        char        loosePath[128];
        size_t      fi, fl;
        FILE*       f;

        if (folder[0] == '\\')
            folder++;
        fl = strlen(folder);
        while (fl > 0 && folder[fl - 1] == '\\')
            fl--;
        if (fl >= sizeof(strippedFolder))
            fl = sizeof(strippedFolder) - 1;
        for (fi = 0; fi < fl; fi++)
            strippedFolder[fi] = folder[fi];
        strippedFolder[fl] = '\0';

        Fs_GetFileName(nameBuf, fileIdx);
        snprintf(loosePath, sizeof(loosePath), "gamedata/load/%s/%s", strippedFolder, nameBuf);

        f = Pc_LooseFOpen(loosePath, "rb");
        if (f != NULL)
        {
            long           fsz = 0;
            unsigned char* buf = NULL;
            if (fseek(f, 0, SEEK_END) == 0)
                fsz = ftell(f);
            if (fseek(f, 0, SEEK_SET) == 0 && fsz > 0 && fsz <= 16L * 1024L * 1024L)
            {
                buf = (unsigned char*)malloc((size_t)fsz);
                if (buf != NULL)
                {
                    if (fread(buf, 1, (size_t)fsz, f) == (size_t)fsz)
                    {
                        fclose(f);
                        if (outSize)
                            *outSize = (size_t)fsz;
                        return buf;
                    }
                    free(buf);
                }
            }
            fclose(f);
        }
    }

    {
        const char* disc = PcPort_GetGameDiscPath();
        unsigned char* buf;
        if (disc == NULL || disc[0] == '\0')
            return NULL;
        size = (unsigned int)file->blockCount << 8;
        if (size == 0)
            return NULL;
        buf = Pc_LangReadDiscFile(file->startSector, size);
        if (buf != NULL && outSize)
            *outSize = (size_t)size;
        return buf;
    }
}

typedef struct
{
    const u8* clut;
    int       clutX, clutY, clutW, clutH;
    const u8* pix;
    int       pixW, pixH;
    int       valid;
} s_QsTim4;

static int qs_parse_tim4(const u8* buf, size_t sz, s_QsTim4* out)
{
    u32    flags;
    size_t off = 8;

    memset(out, 0, sizeof(*out));
    if (!buf || sz < 20)
        return 0;
    if (qs_rd32(buf) != 0x10u)
        return 0;

    flags = qs_rd32(buf + 4);
    if ((flags & 7u) != 0u)
        return 0; /* expect 4-bpp TIM */

    if (flags & 8u)
    {
        u32 clen;
        u16 cx, cy, cw, ch;
        if (off + 12u > sz)
            return 0;
        clen = qs_rd32(buf + off);
        cx   = qs_rd16(buf + off + 4);
        cy   = qs_rd16(buf + off + 6);
        cw   = qs_rd16(buf + off + 8);
        ch   = qs_rd16(buf + off + 10);
        if (clen < 12u || off + clen > sz || cw == 0 || ch == 0 ||
            12u + (size_t)cw * (size_t)ch * 2u > (size_t)clen)
            return 0;
        out->clut  = buf + off + 12u;
        out->clutX = (int)cx;
        out->clutY = (int)cy;
        out->clutW = (int)cw;
        out->clutH = (int)ch;
        off += clen;
    }

    {
        u32 plen;
        u16 pw, ph;
        if (off + 12u > sz)
            return 0;
        plen = qs_rd32(buf + off);
        pw   = qs_rd16(buf + off + 8);
        ph   = qs_rd16(buf + off + 10);
        if (plen < 12u || off + plen > sz || pw == 0 || ph == 0 ||
            12u + (size_t)pw * 2u * (size_t)ph > (size_t)plen)
            return 0;
        out->pix  = buf + off + 12u;
        out->pixW = (int)pw * 4;
        out->pixH = (int)ph;
    }

    out->valid = (out->clut != NULL && out->pix != NULL) ? 1 : 0;
    return out->valid;
}

static int qs_sample_tim4(const s_QsTim4* tim, int uOff, u16 clutWord, int u, int v,
                          int transparentZero, int* outR, int* outG, int* outB)
{
    int clutRow, clutColBase, lu, lv, stride, ci;
    u8  packed;
    u16 raw16;

    if (!tim || !tim->valid)
        return 0;

    clutRow     = ((int)(clutWord >> 6) & 0x1FF) - tim->clutY;
    clutColBase = ((int)(clutWord & 0x3Fu) * 16) - tim->clutX;
    if (clutRow < 0) clutRow = 0;
    if (clutRow >= tim->clutH) clutRow = tim->clutH - 1;
    if (clutColBase < 0 || clutColBase + 16 > tim->clutW)
        clutColBase = 0;

    lu = u - uOff;
    lv = v;
    if (lu < 0) lu = 0;
    if (lu >= tim->pixW) lu = tim->pixW - 1;
    if (lv < 0) lv = 0;
    if (lv >= tim->pixH) lv = tim->pixH - 1;

    stride = tim->pixW >> 1;
    packed = tim->pix[lv * stride + (lu >> 1)];
    ci     = (lu & 1) ? ((packed >> 4) & 0xF) : (packed & 0xF);
    raw16  = qs_rd16(&tim->clut[(size_t)(clutRow * tim->clutW + clutColBase + ci) * 2u]);

    /* Exact PSX TIM alpha cutout: 0x0000 is transparent for sprites/fonts, while solid
     * opaque 3D item meshes (e.g. Axe TIM00 row 7 index 15) map 0x0000 to deep black. */
    if (raw16 == 0x0000u)
    {
        if (transparentZero)
            return 0;
        *outR = 8;
        *outG = 8;
        *outB = 8;
        return 1;
    }

    *outR = ((int)(raw16 & 0x1Fu) * 255) / 31;
    *outG = ((int)((raw16 >> 5) & 0x1Fu) * 255) / 31;
    *outB = ((int)((raw16 >> 10) & 0x1Fu) * 255) / 31;
    return 1;
}

static void qs_item_pose(u8 itemId, float* yawDeg, float* pitchDeg, float* rollDeg)
{
    switch (itemId)
    {
        case InvItemId_FirstAidKit:  *yawDeg = -22.0f; *pitchDeg =  18.0f; *rollDeg = 180.0f; break;
        case InvItemId_HealthDrink:  *yawDeg = -20.0f; *pitchDeg =  16.0f; *rollDeg =   0.0f; break;
        case InvItemId_Ampoule:      *yawDeg = -18.0f; *pitchDeg =  14.0f; *rollDeg = -24.0f; break;
        case InvItemId_KitchenKnife: *yawDeg =  22.0f; *pitchDeg =  12.0f; *rollDeg = -42.0f; break;
        case InvItemId_SteelPipe:    *yawDeg =  25.0f; *pitchDeg =  14.0f; *rollDeg = -44.0f; break;
        case InvItemId_Hammer:       *yawDeg = -24.0f; *pitchDeg =  14.0f; *rollDeg = -40.0f; break;
        case InvItemId_Axe:          *yawDeg = -22.0f; *pitchDeg =  14.0f; *rollDeg = -38.0f; break;
        case InvItemId_RockDrill:    *yawDeg = -22.0f; *pitchDeg =  16.0f; *rollDeg = -44.0f; break;
        case InvItemId_Katana:       *yawDeg = -20.0f; *pitchDeg =  12.0f; *rollDeg = -45.0f; break;
        case InvItemId_Chainsaw:     *yawDeg = -22.0f; *pitchDeg = -76.0f; *rollDeg =  18.0f; break;
        case InvItemId_Handgun:      *yawDeg = -22.0f; *pitchDeg = 194.0f; *rollDeg =  10.0f; break;
        case InvItemId_HyperBlaster: *yawDeg = -22.0f; *pitchDeg = 194.0f; *rollDeg =  10.0f; break;
        case InvItemId_HuntingRifle: *yawDeg = -20.0f; *pitchDeg =  14.0f; *rollDeg = -52.0f; break;
        case InvItemId_Shotgun:      *yawDeg = -20.0f; *pitchDeg =  14.0f; *rollDeg = -50.0f; break;
        default:                     *yawDeg = -20.0f; *pitchDeg =  14.0f; *rollDeg =   0.0f; break;
    }
}

static void qs_rotate_vec(float x0, float y0, float z0,
                          float cy, float sy, float cp, float sp, float cr, float sr,
                          float* ox, float* oy, float* oz)
{
    /* Base map: TMD (x, y, z) -> right-handed camera view (+X right, +Y up, +Z toward viewer = -y) */
    float bx = x0;
    float by = z0;
    float bz = -y0;
    /* Yaw around Y */
    float x1 = bx * cy + bz * sy;
    float y1 = by;
    float z1 = -bx * sy + bz * cy;
    /* Pitch around X */
    float x2 = x1;
    float y2 = y1 * cp - z1 * sp;
    float z2 = y1 * sp + z1 * cp;
    /* Roll around Z */
    *ox = x2 * cr - y2 * sr;
    *oy = x2 * sr + y2 * cr;
    *oz = z2;
}

static int qs_clamp_i(int v, int lo, int hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void qs_downsample_pix_from_hi(const unsigned char* src, int srcSz,
                                      unsigned char* dst, int dstSz)
{
    int ox, oy;
    for (oy = 0; oy < dstSz; oy++)
    {
        int y0 = (oy * srcSz) / dstSz;
        int y1 = ((oy + 1) * srcSz) / dstSz;
        if (y1 <= y0) y1 = y0 + 1;
        for (ox = 0; ox < dstSz; ox++)
        {
            int x0 = (ox * srcSz) / dstSz;
            int x1 = ((ox + 1) * srcSz) / dstSz;
            int sx, sy, cov = 0, tot = 0, sumR = 0, sumG = 0, sumB = 0;
            int di = (oy * dstSz + ox) * 4;
            if (x1 <= x0) x1 = x0 + 1;
            for (sy = y0; sy < y1; sy++)
            {
                for (sx = x0; sx < x1; sx++)
                {
                    int si = (sy * srcSz + sx) * 4;
                    tot++;
                    if (src[si + 3] >= 128)
                    {
                        sumR += src[si + 0];
                        sumG += src[si + 1];
                        sumB += src[si + 2];
                        cov++;
                    }
                }
            }
            if (cov > 0 && cov * 100 >= tot * 28)
            {
                int r5 = ((sumR / cov) * 31 + 127) / 255;
                int g5 = ((sumG / cov) * 31 + 127) / 255;
                int b5 = ((sumB / cov) * 31 + 127) / 255;
                if (r5 > 31) r5 = 31;
                if (g5 > 31) g5 = 31;
                if (b5 > 31) b5 = 31;
                dst[di + 0] = (unsigned char)((r5 * 255) / 31);
                dst[di + 1] = (unsigned char)((g5 * 255) / 31);
                dst[di + 2] = (unsigned char)((b5 * 255) / 31);
                dst[di + 3] = 255;
            }
            else
            {
                dst[di + 0] = 0;
                dst[di + 1] = 0;
                dst[di + 2] = 0;
                dst[di + 3] = 0;
            }
        }
    }
}

static int qs_render_tmd_icon(u8 itemId, const s_QsTim4* tim00, const s_QsTim4* tim07,
                              unsigned char outRgba[QS_ICON_SIZE * QS_ICON_SIZE * 4],
                              unsigned char outPix48[QS_PIX_ICON_SIZE * QS_PIX_ICON_SIZE * 4],
                              unsigned char outHud26[QS_HUD_ICON_SZ * QS_HUD_ICON_SZ * 4])
{
    s32            fileIdx = Pc_ItemUnq_FromItemId(itemId);
    size_t         tmdSz   = 0;
    unsigned char* raw     = qs_read_file_bytes(fileIdx, &tmdSz);
    u32            tid, nobj, vertop, vern, nortop, norn, primtop, primn;
    u32            i, p;
    float         *vx = NULL, *vy = NULL, *vz = NULL, *sx = NULL, *sy = NULL, *iw = NULL;
    float         *rnx = NULL, *rny = NULL, *rnz = NULL;
    unsigned char *hi  = NULL, *tmp = NULL;
    float         *zbuf = NULL;
    int            ok  = 0;

    if (!raw || tmdSz < 40u)
        goto cleanup;

    tid  = qs_rd32(raw + 0);
    nobj = qs_rd32(raw + 8);
    if ((tid != 0x41u && tid != 0x40u) || nobj == 0u)
        goto cleanup;

    vertop  = qs_rd32(raw + 12);
    vern    = qs_rd32(raw + 16);
    nortop  = qs_rd32(raw + 20);
    norn    = qs_rd32(raw + 24);
    primtop = qs_rd32(raw + 28);
    primn   = qs_rd32(raw + 32);

    if (vern == 0u || vern > 8192u || primn == 0u || primn > 16384u || norn > 8192u)
        goto cleanup;
    if ((size_t)12u + (size_t)vertop + (size_t)vern * 8u > tmdSz ||
        (size_t)12u + (size_t)nortop + (size_t)norn * 8u > tmdSz ||
        (size_t)12u + (size_t)primtop > tmdSz)
        goto cleanup;

    vx   = (float*)malloc((size_t)vern * sizeof(float));
    vy   = (float*)malloc((size_t)vern * sizeof(float));
    vz   = (float*)malloc((size_t)vern * sizeof(float));
    sx   = (float*)malloc((size_t)vern * sizeof(float));
    sy   = (float*)malloc((size_t)vern * sizeof(float));
    iw   = (float*)malloc((size_t)vern * sizeof(float));
    rnx  = (norn > 0u) ? (float*)malloc((size_t)norn * sizeof(float)) : NULL;
    rny  = (norn > 0u) ? (float*)malloc((size_t)norn * sizeof(float)) : NULL;
    rnz  = (norn > 0u) ? (float*)malloc((size_t)norn * sizeof(float)) : NULL;
    hi   = (unsigned char*)calloc((size_t)QS_RAST_SIZE * QS_RAST_SIZE, 4u);
    tmp  = (unsigned char*)calloc((size_t)QS_ICON_SIZE * QS_ICON_SIZE, 4u);
    zbuf = (float*)calloc((size_t)QS_RAST_SIZE * QS_RAST_SIZE, sizeof(float));
    if (!vx || !vy || !vz || !sx || !sy || !iw || !hi || !tmp || !zbuf ||
        (norn > 0u && (!rnx || !rny || !rnz)))
        goto cleanup;

    {
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f;
        float cx, cy, cz, maxR2 = 1.0f, camDist;
        float yawD, pitchD, rollD, cyaw, syaw, cpitch, spitch, croll, sroll;
        float minPx = 1e9f, maxPx = -1e9f, minPy = 1e9f, maxPy = -1e9f;
        float spanX, spanY, fitScale, midPx, midPy;

        for (i = 0; i < vern; i++)
        {
            const u8* vp = raw + 12u + vertop + (size_t)i * 8u;
            float x = (float)qs_rd16s(vp + 0);
            float y = (float)qs_rd16s(vp + 2);
            float z = (float)qs_rd16s(vp + 4);
            if (x < minX) minX = x;
            if (x > maxX) maxX = x;
            if (y < minY) minY = y;
            if (y > maxY) maxY = y;
            if (z < minZ) minZ = z;
            if (z > maxZ) maxZ = z;
        }
        cx = 0.5f * (minX + maxX);
        cy = 0.5f * (minY + maxY);
        cz = 0.5f * (minZ + maxZ);

        qs_item_pose(itemId, &yawD, &pitchD, &rollD);
        cyaw   = cosf(yawD   * (QS_PI / 180.0f));
        syaw   = sinf(yawD   * (QS_PI / 180.0f));
        cpitch = cosf(pitchD * (QS_PI / 180.0f));
        spitch = sinf(pitchD * (QS_PI / 180.0f));
        croll  = cosf(rollD  * (QS_PI / 180.0f));
        sroll  = sinf(rollD  * (QS_PI / 180.0f));

        for (i = 0; i < vern; i++)
        {
            const u8* vp = raw + 12u + vertop + (size_t)i * 8u;
            float dx = (float)qs_rd16s(vp + 0) - cx;
            float dy = (float)qs_rd16s(vp + 2) - cy;
            float dz = (float)qs_rd16s(vp + 4) - cz;
            float rx, ry, rz, r2;
            qs_rotate_vec(dx, dy, dz, cyaw, syaw, cpitch, spitch, croll, sroll, &rx, &ry, &rz);
            vx[i] = rx; vy[i] = ry; vz[i] = rz;
            r2 = rx * rx + ry * ry + rz * rz;
            if (r2 > maxR2)
                maxR2 = r2;
        }

        for (i = 0; i < norn; i++)
        {
            const u8* np = raw + 12u + nortop + (size_t)i * 8u;
            float nx0 = (float)qs_rd16s(np + 0) / 4096.0f;
            float ny0 = (float)qs_rd16s(np + 2) / 4096.0f;
            float nz0 = (float)qs_rd16s(np + 4) / 4096.0f;
            float rx, ry, rz, nlen;
            qs_rotate_vec(nx0, ny0, nz0, cyaw, syaw, cpitch, spitch, croll, sroll, &rx, &ry, &rz);
            nlen = sqrtf(rx * rx + ry * ry + rz * rz);
            if (nlen > 1e-5f)
            {
                rx /= nlen; ry /= nlen; rz /= nlen;
            }
            rnx[i] = rx; rny[i] = ry; rnz[i] = rz;
        }

        camDist = 3.2f * sqrtf(maxR2);
        if (camDist < 100.0f)
            camDist = 100.0f;

        for (i = 0; i < vern; i++)
        {
            float w  = fmaxf(1.0f, camDist - vz[i]);
            float inv = 1.0f / w;
            float px = vx[i] * inv;
            float py = -vy[i] * inv;
            iw[i] = inv;
            sx[i] = px;
            sy[i] = py;
            if (px < minPx) minPx = px;
            if (px > maxPx) maxPx = px;
            if (py < minPy) minPy = py;
            if (py > maxPy) maxPy = py;
        }

        spanX    = fmaxf(1e-6f, maxPx - minPx);
        spanY    = fmaxf(1e-6f, maxPy - minPy);
        fitScale = (0.84f * (float)QS_RAST_SIZE) / fmaxf(spanX, spanY);
        midPx    = 0.5f * (minPx + maxPx);
        midPy    = 0.5f * (minPy + maxPy);

        for (i = 0; i < vern; i++)
        {
            sx[i] = (sx[i] - midPx) * fitScale + 0.5f * (float)QS_RAST_SIZE;
            sy[i] = (sy[i] - midPy) * fitScale + 0.5f * (float)QS_RAST_SIZE;
        }
    }

    p = 12u + primtop;
    for (i = 0; i < primn; i++)
    {
        u8  ilen, flag, mode;
        u32 total;

        if ((size_t)p + 4u > tmdSz)
            break;
        ilen  = raw[p + 1];
        flag  = raw[p + 2];
        mode  = raw[p + 3];
        total = 4u + (u32)ilen * 4u;
        if (ilen == 0u || (size_t)p + (size_t)total > tmdSz)
            break;

        if ((mode == 0x34u || mode == 0x36u) && ilen == 6u)
        {
            int tu0 = raw[p + 4],  tv0 = raw[p + 5];
            u16 clut = qs_rd16(raw + p + 6);
            int tu1 = raw[p + 8],  tv1 = raw[p + 9];
            u16 tpage = qs_rd16(raw + p + 10);
            int tu2 = raw[p + 12], tv2 = raw[p + 13];
            u16 n0  = qs_rd16(raw + p + 16), v0 = qs_rd16(raw + p + 18);
            u16 n1  = qs_rd16(raw + p + 20), v1 = qs_rd16(raw + p + 22);
            u16 n2  = qs_rd16(raw + p + 24), v2 = qs_rd16(raw + p + 26);

            if (v0 < vern && v1 < vern && v2 < vern)
            {
                float sx0 = sx[v0], sy0 = sy[v0], iw0 = iw[v0];
                float sx1 = sx[v1], sy1 = sy[v1], iw1 = iw[v1];
                float sx2 = sx[v2], sy2 = sy[v2], iw2 = iw[v2];
                float area = (sx1 - sx0) * (sy2 - sy0) - (sy1 - sy0) * (sx2 - sx0);

                if (((flag & 2u) != 0u || area > 0.0f) && fabsf(area) > 1e-4f)
                {
                    const s_QsTim4* tim = (((tpage & 0x0Fu) == 13u) && tim07 && tim07->valid) ? tim07 : tim00;
                    int   uOff    = (tim == tim07) ? 128 : 0;
                    float invArea = 1.0f / area;
                    int   minU    = qs_clamp_i(tu0 < tu1 ? (tu0 < tu2 ? tu0 : tu2) : (tu1 < tu2 ? tu1 : tu2), 0, 255);
                    int   maxU    = qs_clamp_i(tu0 > tu1 ? (tu0 > tu2 ? tu0 : tu2) : (tu1 > tu2 ? tu1 : tu2), 0, 255);
                    int   minV    = qs_clamp_i(tv0 < tv1 ? (tv0 < tv2 ? tv0 : tv2) : (tv1 < tv2 ? tv1 : tv2), 0, 255);
                    int   maxV    = qs_clamp_i(tv0 > tv1 ? (tv0 > tv2 ? tv0 : tv2) : (tv1 > tv2 ? tv1 : tv2), 0, 255);
                    int   x0i     = qs_clamp_i((int)floorf(fminf(sx0, fminf(sx1, sx2))), 0, QS_RAST_SIZE - 1);
                    int   x1i     = qs_clamp_i((int)ceilf (fmaxf(sx0, fmaxf(sx1, sx2))), 0, QS_RAST_SIZE - 1);
                    int   y0i     = qs_clamp_i((int)floorf(fminf(sy0, fminf(sy1, sy2))), 0, QS_RAST_SIZE - 1);
                    int   y1i     = qs_clamp_i((int)ceilf (fmaxf(sy0, fmaxf(sy1, sy2))), 0, QS_RAST_SIZE - 1);
                    float n0x = (n0 < norn) ? rnx[n0] : 0.0f, n0y = (n0 < norn) ? rny[n0] : 0.0f, n0z = (n0 < norn) ? rnz[n0] : 1.0f;
                    float n1x = (n1 < norn) ? rnx[n1] : n0x,  n1y = (n1 < norn) ? rny[n1] : n0y,  n1z = (n1 < norn) ? rnz[n1] : n0z;
                    float n2x = (n2 < norn) ? rnx[n2] : n0x,  n2y = (n2 < norn) ? rny[n2] : n0y,  n2z = (n2 < norn) ? rnz[n2] : n0z;
                    int   py, px;

                    for (py = y0i; py <= y1i; py++)
                    {
                        float fy = (float)py + 0.5f;
                        for (px = x0i; px <= x1i; px++)
                        {
                            float fx = (float)px + 0.5f;
                            float w0 = ((sx1 - fx) * (sy2 - fy) - (sy1 - fy) * (sx2 - fx)) * invArea;
                            float w1 = ((sx2 - fx) * (sy0 - fy) - (sy2 - fy) * (sx0 - fx)) * invArea;
                            float w2 = 1.0f - w0 - w1;
                            float zval, w, b0, b1, b2, uf, vf, nx, ny, nz, nlen, ndlKey, ndlRim, shade;
                            int   iu, iv, tr, tg, tb, pidx;

                            if (w0 < -0.002f || w1 < -0.002f || w2 < -0.002f)
                                continue;

                            zval = w0 * iw0 + w1 * iw1 + w2 * iw2;
                            pidx = py * QS_RAST_SIZE + px;
                            if (zval <= zbuf[pidx])
                                continue;

                            w  = 1.0f / fmaxf(1e-7f, zval);
                            b0 = (w0 * iw0) * w;
                            b1 = (w1 * iw1) * w;
                            b2 = (w2 * iw2) * w;

                            uf = b0 * (float)tu0 + b1 * (float)tu1 + b2 * (float)tu2;
                            vf = b0 * (float)tv0 + b1 * (float)tv1 + b2 * (float)tv2;
                            iu = qs_clamp_i((int)floorf(uf + 0.5f), minU, maxU);
                            iv = qs_clamp_i((int)floorf(vf + 0.5f), minV, maxV);

                            if (!qs_sample_tim4(tim, uOff, clut, iu, iv, 0, &tr, &tg, &tb))
                                continue;

                            zbuf[pidx] = zval;

                            nx = b0 * n0x + b1 * n1x + b2 * n2x;
                            ny = b0 * n0y + b1 * n1y + b2 * n2y;
                            nz = b0 * n0z + b1 * n1z + b2 * n2z;
                            if ((flag & 2u) != 0u && area < 0.0f)
                            {
                                nx = -nx; ny = -ny; nz = -nz;
                            }
                            nlen = sqrtf(nx * nx + ny * ny + nz * nz);
                            if (nlen > 1e-5f)
                            {
                                nx /= nlen; ny /= nlen; nz /= nlen;
                            }
                            ndlKey = fmaxf(0.0f, nx * (-0.32f) + ny * 0.52f + nz * 0.79f);
                            ndlRim = fmaxf(0.0f, nx * 0.45f + ny * (-0.25f) + nz * 0.86f);
                            shade  = 0.56f + 0.62f * ndlKey + 0.20f * ndlRim;

                            hi[pidx * 4 + 0] = (unsigned char)qs_clamp_i((int)((float)tr * shade + 0.5f), 0, 255);
                            hi[pidx * 4 + 1] = (unsigned char)qs_clamp_i((int)((float)tg * shade + 0.5f), 0, 255);
                            hi[pidx * 4 + 2] = (unsigned char)qs_clamp_i((int)((float)tb * shade + 0.5f), 0, 255);
                            hi[pidx * 4 + 3] = 255;
                            ok = 1;
                        }
                    }
                }
            }
        }
        p += total;
    }

    if (!ok)
        goto cleanup;

    if (outPix48 != NULL)
        qs_downsample_pix_from_hi(hi, QS_RAST_SIZE, outPix48, QS_PIX_ICON_SIZE);
    if (outHud26 != NULL)
        qs_downsample_pix_from_hi(hi, QS_RAST_SIZE, outHud26, QS_HUD_ICON_SZ);

    /* 2x2 coverage-averaged downsample 256x256 -> 128x128 (straight alpha, zero fringe) */
    {
        int x, y, dx, dy;
        for (y = 0; y < QS_ICON_SIZE; y++)
        {
            for (x = 0; x < QS_ICON_SIZE; x++)
            {
                int sr = 0, sg = 0, sb = 0, cov = 0, didx;
                for (dy = 0; dy < 2; dy++)
                {
                    for (dx = 0; dx < 2; dx++)
                    {
                        int si = ((y * 2 + dy) * QS_RAST_SIZE + (x * 2 + dx)) * 4;
                        if (hi[si + 3] > 0)
                        {
                            sr += hi[si + 0];
                            sg += hi[si + 1];
                            sb += hi[si + 2];
                            cov++;
                        }
                    }
                }
                didx = (y * QS_ICON_SIZE + x) * 4;
                if (cov > 0)
                {
                    tmp[didx + 0] = (unsigned char)(sr / cov);
                    tmp[didx + 1] = (unsigned char)(sg / cov);
                    tmp[didx + 2] = (unsigned char)(sb / cov);
                    tmp[didx + 3] = (unsigned char)((cov * 255) / 4);
                }
            }
        }

        /* Subtle soft drop shadow pass (+2,+2 offset) using straight-alpha Porter-Duff over */
        for (y = 0; y < QS_ICON_SIZE; y++)
        {
            for (x = 0; x < QS_ICON_SIZE; x++)
            {
                int   di   = (y * QS_ICON_SIZE + x) * 4;
                float fgA  = (float)tmp[di + 3] / 255.0f;
                float shA  = 0.0f;
                float outA;

                if (x >= 2 && y >= 2)
                    shA = ((float)tmp[((y - 2) * QS_ICON_SIZE + (x - 2)) * 4 + 3] / 255.0f) * 0.56f;
                else if (x >= 1 && y >= 1)
                    shA = ((float)tmp[((y - 1) * QS_ICON_SIZE + (x - 1)) * 4 + 3] / 255.0f) * 0.30f;

                outA = fgA + shA * (1.0f - fgA);
                if (outA > 0.002f)
                {
                    float invA = 1.0f / outA;
                    float bgTerm = shA * (1.0f - fgA);
                    outRgba[di + 0] = (unsigned char)qs_clamp_i((int)((((float)tmp[di + 0] * fgA) +  6.0f * bgTerm) * invA + 0.5f), 0, 255);
                    outRgba[di + 1] = (unsigned char)qs_clamp_i((int)((((float)tmp[di + 1] * fgA) +  8.0f * bgTerm) * invA + 0.5f), 0, 255);
                    outRgba[di + 2] = (unsigned char)qs_clamp_i((int)((((float)tmp[di + 2] * fgA) + 12.0f * bgTerm) * invA + 0.5f), 0, 255);
                    outRgba[di + 3] = (unsigned char)qs_clamp_i((int)(outA * 255.0f + 0.5f), 0, 255);
                }
                else
                {
                    outRgba[di + 0] = 0;
                    outRgba[di + 1] = 0;
                    outRgba[di + 2] = 0;
                    outRgba[di + 3] = 0;
                }
            }
        }
    }

cleanup:
    free(zbuf);
    free(tmp);
    free(hi);
    free(rnz);
    free(rny);
    free(rnx);
    free(iw);
    free(sy);
    free(sx);
    free(vz);
    free(vy);
    free(vx);
    free(raw);
    return ok;
}

static void qs_render_fallback_icon(unsigned char outRgba[QS_ICON_SIZE * QS_ICON_SIZE * 4])
{
    int x, y;
    for (y = 0; y < QS_ICON_SIZE; y++)
    {
        float fy = ((float)y + 0.5f) / (float)QS_ICON_SIZE - 0.5f;
        for (x = 0; x < QS_ICON_SIZE; x++)
        {
            float fx  = ((float)x + 0.5f) / (float)QS_ICON_SIZE - 0.5f;
            float r   = sqrtf(fx * fx + fy * fy);
            float a   = 1.0f - qs_smoothstep(0.18f, 0.28f, r);
            int   idx = (y * QS_ICON_SIZE + x) * 4;
            outRgba[idx + 0] = 180;
            outRgba[idx + 1] = 190;
            outRgba[idx + 2] = 205;
            outRgba[idx + 3] = (unsigned char)(a * 190.0f + 0.5f);
        }
    }
}

static void qs_build_shared_textures(void)
{
    GLint prevTex = 0, prevAlign = 4;
    int   i;

    if (s_sharedBuilt && s_iconsFromDisc && s_font16Tried)
        return;

    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);

    if (!s_texWhite)
    {
        const unsigned char one[4] = { 255, 255, 255, 255 };
        s_texWhite = qs_upload_rgba(one, 1, 1, GL_NEAREST);
    }

    if (!s_texPsxBar)
    {
        unsigned char bar[16 * 4];
        int           y;
        for (y = 0; y < 16; y++)
        {
            int a = (y < 8) ? ((y * 255) / 7) : (((15 - y) * 255) / 7);
            bar[y * 4 + 0] = 255;
            bar[y * 4 + 1] = 255;
            bar[y * 4 + 2] = 255;
            bar[y * 4 + 3] = (unsigned char)a;
        }
        s_texPsxBar = qs_upload_rgba(bar, 1, 16, GL_NEAREST);
    }

    if (!s_texHudCanvas)
    {
        unsigned char* zero = (unsigned char*)calloc((size_t)QS_HUD_W * QS_HUD_H, 4u);
        if (zero)
        {
            s_texHudCanvas = qs_upload_rgba(zero, QS_HUD_W, QS_HUD_H, GL_NEAREST);
            free(zero);
        }
    }

    /* Etched 5-point Silent Hill talisman stars (0 = hollow etched outline, 1 = filled). */
    for (i = 0; i < 2; i++)
    {
        if (!s_texStar[i])
        {
            unsigned char buf[QS_STAR_SIZE * QS_STAR_SIZE * 4];
            float         vx[10], vy[10];
            int           k, x, y;

            for (k = 0; k < 10; k++)
            {
                float ang = -QS_PI * 0.5f + (float)k * (QS_PI / 5.0f);
                float rad = (k & 1) ? 0.175f : 0.42f;
                vx[k] = 0.5f + cosf(ang) * rad;
                vy[k] = 0.52f + sinf(ang) * rad;
            }

            for (y = 0; y < QS_STAR_SIZE; y++)
            {
                float fy = ((float)y + 0.5f) / (float)QS_STAR_SIZE;
                for (x = 0; x < QS_STAR_SIZE; x++)
                {
                    float fx  = ((float)x + 0.5f) / (float)QS_STAR_SIZE;
                    float sd  = 1.0f;
                    int   idx = (y * QS_STAR_SIZE + x) * 4;

                    for (k = 0; k < 5; k++)
                    {
                        float d0 = qs_sd_tri(fx, fy, 0.5f, 0.52f, vx[k * 2], vy[k * 2],
                                             vx[(k * 2 + 1) % 10], vy[(k * 2 + 1) % 10]);
                        float d1 = qs_sd_tri(fx, fy, 0.5f, 0.52f,
                                             vx[(k * 2 + 9) % 10], vy[(k * 2 + 9) % 10],
                                             vx[k * 2], vy[k * 2]);
                        sd = qs_op_union(sd, qs_op_union(d0, d1));
                    }

                    if (i == 0)
                        sd = fabsf(sd) - 0.022f;

                    {
                        float cov = qs_clampf((0.022f - sd) / 0.044f, 0.0f, 1.0f);
                        float glow = qs_clampf((0.075f - fabsf(sd)) / 0.075f, 0.0f, 1.0f);
                        float a    = fmaxf(cov, 0.25f * glow * glow);
                        buf[idx + 0] = 255;
                        buf[idx + 1] = 255;
                        buf[idx + 2] = 255;
                        buf[idx + 3] = (unsigned char)(a * 255.0f + 0.5f);
                    }
                }
            }
            s_texStar[i] = qs_upload_rgba(buf, QS_STAR_SIZE, QS_STAR_SIZE, GL_LINEAR);
        }
    }

    if (!s_texClose)
    {
        unsigned char buf[32 * 32 * 4];
        int x, y;
        for (y = 0; y < 32; y++)
        {
            float fy = ((float)y + 0.5f) / 32.0f;
            for (x = 0; x < 32; x++)
            {
                float fx  = ((float)x + 0.5f) / 32.0f;
                float d   = qs_op_union(qs_sd_seg(fx, fy, 0.24f, 0.24f, 0.76f, 0.76f, 0.055f),
                                        qs_sd_seg(fx, fy, 0.76f, 0.24f, 0.24f, 0.76f, 0.055f));
                float a   = qs_clampf((0.025f - d) / 0.055f, 0.0f, 1.0f);
                int   idx = (y * 32 + x) * 4;
                buf[idx + 0] = 255;
                buf[idx + 1] = 255;
                buf[idx + 2] = 255;
                buf[idx + 3] = (unsigned char)(a * 255.0f + 0.5f);
            }
        }
        s_texClose = qs_upload_rgba(buf, 32, 32, GL_LINEAR);
    }

    if (!s_texClosePix)
    {
        unsigned char buf[11 * 11 * 4];
        int           x, y;
        memset(buf, 0, sizeof(buf));
        for (y = 0; y < 11; y++)
        {
            for (x = 0; x < 11; x++)
            {
                int idx = (y * 11 + x) * 4;
                int fg  = (x >= 1 && x <= 9 && y >= 1 && y <= 9 && (x == y || x + y == 10));
                int sh  = (!fg && x >= 2 && x <= 10 && y >= 2 && y <= 10 &&
                           ((x - 1) == (y - 1) || (x - 1) + (y - 1) == 10));
                if (fg)
                {
                    buf[idx + 0] = 255;
                    buf[idx + 1] = 255;
                    buf[idx + 2] = 255;
                    buf[idx + 3] = 255;
                }
                else if (sh)
                {
                    buf[idx + 0] = 0;
                    buf[idx + 1] = 0;
                    buf[idx + 2] = 0;
                    buf[idx + 3] = 255;
                }
            }
        }
        s_texClosePix = qs_upload_rgba(buf, 11, 11, GL_NEAREST);
    }

    if (!s_font16Tried)
    {
        const char* disc = PcPort_GetGameDiscPath();
        if (disc != NULL && disc[0] != '\0')
        {
            size_t         fSz   = 0;
            unsigned char* fData = qs_read_file_bytes(FILE_1ST_FONT16_TIM, &fSz);
            s_font16Tried = 1;
            if (fData != NULL)
            {
                s_QsTim4 fontTim;
                if (qs_parse_tim4(fData, fSz, &fontTim))
                {
                    unsigned char* atlas = (unsigned char*)calloc(252u * 64u * 4u, 1);
                    if (atlas != NULL)
                    {
                        u16 clut    = (g_FontLayout != NULL) ? (u16)g_FontLayout->packedClut : 0u;
                        int isStrip = (fontTim.pixW >= 1024 && fontTim.pixH == 16);
                        int cell;
                        for (cell = 0; cell < FONT_12X16_GLYPH_COUNT; cell++)
                        {
                            int dstCol = cell % 21;
                            int dstRow = cell / 21;
                            int srcX   = isStrip ? (dstRow * 256 + dstCol * 12) : (dstCol * 12);
                            int srcY   = isStrip ? 0 : (dstRow * 16);
                            int gx, gy;
                            for (gy = 0; gy < 16; gy++)
                            {
                                for (gx = 0; gx < 12; gx++)
                                {
                                    int r = 0, g = 0, b = 0;
                                    if (qs_sample_tim4(&fontTim, 0, clut, srcX + gx, srcY + gy, 1, &r, &g, &b))
                                    {
                                        int di = ((dstRow * 16 + gy) * 252 + (dstCol * 12 + gx)) * 4;
                                        atlas[di + 0] = (unsigned char)r;
                                        atlas[di + 1] = (unsigned char)g;
                                        atlas[di + 2] = (unsigned char)b;
                                        atlas[di + 3] = 255;
                                    }
                                }
                            }
                        }
                        s_texFont16 = qs_upload_rgba(atlas, 252, 64, GL_NEAREST);
                        free(atlas);
                    }
                }
                free(fData);
            }
        }
    }

    /* Render genuine in-game 3D .TMD item models textured with TIM00/TIM07. */
    if (!s_iconsFromDisc)
    {
        const char*    disc     = PcPort_GetGameDiscPath();
        unsigned char* iconRgba = (unsigned char*)malloc((size_t)QS_ICON_SIZE * QS_ICON_SIZE * 4u);
        unsigned char* pixRgba  = (unsigned char*)malloc((size_t)QS_PIX_ICON_SIZE * QS_PIX_ICON_SIZE * 4u);

        if (iconRgba != NULL && pixRgba != NULL && (disc != NULL && disc[0] != '\0'))
        {
            size_t         t00Sz = 0, t07Sz = 0;
            unsigned char* t00Data = qs_read_file_bytes(FILE_ITEM_TIM00_TIM, &t00Sz);
            unsigned char* t07Data = qs_read_file_bytes(FILE_ITEM_TIM07_TIM, &t07Sz);
            s_QsTim4       tim00, tim07;
            int            allOk = 1;

            qs_parse_tim4(t00Data, t00Sz, &tim00);
            qs_parse_tim4(t07Data, t07Sz, &tim07);

            if (tim00.valid)
            {
                for (i = 0; i < QS_ELIGIBLE_COUNT; i++)
                {
                    memset(iconRgba, 0, (size_t)QS_ICON_SIZE * QS_ICON_SIZE * 4u);
                    memset(pixRgba, 0, (size_t)QS_PIX_ICON_SIZE * QS_PIX_ICON_SIZE * 4u);
                    if (qs_render_tmd_icon(s_eligibleIds[i], &tim00, &tim07, iconRgba, pixRgba, s_iconHudRgba[i]))
                    {
                        if (s_texIcon[i])
                        {
                            glDeleteTextures(1, &s_texIcon[i]);
                            s_texIcon[i] = 0;
                        }
                        if (s_texIconPix[i])
                        {
                            glDeleteTextures(1, &s_texIconPix[i]);
                            s_texIconPix[i] = 0;
                        }
                        s_texIcon[i]    = qs_upload_rgba(iconRgba, QS_ICON_SIZE, QS_ICON_SIZE, GL_LINEAR);
                        s_texIconPix[i] = qs_upload_rgba(pixRgba, QS_PIX_ICON_SIZE, QS_PIX_ICON_SIZE, GL_NEAREST);
                    }
                    else
                    {
                        allOk = 0;
                        if (!s_texIcon[i])
                        {
                            qs_render_fallback_icon(iconRgba);
                            qs_downsample_pix_from_hi(iconRgba, QS_ICON_SIZE, pixRgba, QS_PIX_ICON_SIZE);
                            qs_downsample_pix_from_hi(iconRgba, QS_ICON_SIZE, s_iconHudRgba[i], QS_HUD_ICON_SZ);
                            s_texIcon[i]    = qs_upload_rgba(iconRgba, QS_ICON_SIZE, QS_ICON_SIZE, GL_LINEAR);
                            s_texIconPix[i] = qs_upload_rgba(pixRgba, QS_PIX_ICON_SIZE, QS_PIX_ICON_SIZE, GL_NEAREST);
                        }
                    }
                }
                s_iconsFromDisc = allOk;
            }
            else
            {
                for (i = 0; i < QS_ELIGIBLE_COUNT; i++)
                {
                    if (!s_texIcon[i])
                    {
                        qs_render_fallback_icon(iconRgba);
                        qs_downsample_pix_from_hi(iconRgba, QS_ICON_SIZE, pixRgba, QS_PIX_ICON_SIZE);
                        qs_downsample_pix_from_hi(iconRgba, QS_ICON_SIZE, s_iconHudRgba[i], QS_HUD_ICON_SZ);
                        s_texIcon[i]    = qs_upload_rgba(iconRgba, QS_ICON_SIZE, QS_ICON_SIZE, GL_LINEAR);
                        s_texIconPix[i] = qs_upload_rgba(pixRgba, QS_PIX_ICON_SIZE, QS_PIX_ICON_SIZE, GL_NEAREST);
                    }
                }
            }

            free(t07Data);
            free(t00Data);
        }
        else if (iconRgba != NULL && pixRgba != NULL)
        {
            for (i = 0; i < QS_ELIGIBLE_COUNT; i++)
            {
                if (!s_texIcon[i])
                {
                    qs_render_fallback_icon(iconRgba);
                    qs_downsample_pix_from_hi(iconRgba, QS_ICON_SIZE, pixRgba, QS_PIX_ICON_SIZE);
                    qs_downsample_pix_from_hi(iconRgba, QS_ICON_SIZE, s_iconHudRgba[i], QS_HUD_ICON_SZ);
                    s_texIcon[i]    = qs_upload_rgba(iconRgba, QS_ICON_SIZE, QS_ICON_SIZE, GL_LINEAR);
                    s_texIconPix[i] = qs_upload_rgba(pixRgba, QS_PIX_ICON_SIZE, QS_PIX_ICON_SIZE, GL_NEAREST);
                }
            }
        }
        free(pixRgba);
        free(iconRgba);
    }

    s_sharedBuilt = 1;
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
}

unsigned int Pc_QuickSlots_GetIconTex(u8 itemId)
{
    int idx = qs_eligible_index(itemId);
    if (idx < 0)
        return 0;
    qs_build_shared_textures();
    return (unsigned int)s_texIcon[idx];
}

unsigned int Pc_QuickSlots_GetStarTex(int filled)
{
    qs_build_shared_textures();
    return (unsigned int)s_texStar[filled ? 1 : 0];
}

unsigned int Pc_QuickSlots_GetCloseTex(void)
{
    qs_build_shared_textures();
    return (unsigned int)s_texClose;
}

static void qs_gl_init(void)
{
    static const char* vs_src =
        "attribute vec2 a_pos;\n"
        "attribute vec2 a_uv;\n"
        "varying vec2 v_uv;\n"
        "void main() {\n"
        "    v_uv = a_uv;\n"
        "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
        "}\n";
    static const char* fs_src =
        "#ifdef GL_ES\n"
        "precision mediump float;\n"
        "#endif\n"
        "varying vec2 v_uv;\n"
        "uniform sampler2D u_tex;\n"
        "uniform vec4 u_color;\n"
        "void main() {\n"
        "    gl_FragColor = texture2D(u_tex, v_uv) * u_color;\n"
        "}\n";

    GLuint vs, fs;
    GLint  ok = 0, prevProg = 0, prevVao = 0, prevBuf = 0;

    s_glReady = -1;
    vs = qs_make_shader(GL_VERTEX_SHADER, vs_src, "vertex");
    fs = qs_make_shader(GL_FRAGMENT_SHADER, fs_src, "fragment");
    if (!vs || !fs)
    {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return;
    }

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
        glDeleteProgram(s_prog);
        s_prog = 0;
        return;
    }

    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glUseProgram(s_prog);
    s_locTex   = glGetUniformLocation(s_prog, "u_tex");
    s_locColor = glGetUniformLocation(s_prog, "u_color");
    glUniform1i(s_locTex, 0);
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

static s_QsTex qs_bake_text(const char* text, float px)
{
    s_QsTex        res = { 0, 0, 0 };
    const char*    p;
    float          scale, penX, baseY, measuredW = 0.0f;
    int            asc, desc, gap, W, H, i, pad = 2, prev = 0;
    unsigned char *cov, *rgba, *scratch;

    if (!s_fontOk || !text || !text[0] || px < 4.0f)
        return res;

    scale = stbtt_ScaleForPixelHeight(&s_font, px);
    stbtt_GetFontVMetrics(&s_font, &asc, &desc, &gap);

    p = text;
    while (*p)
    {
        int cp = (unsigned char)*p++;
        int adv, lsb;
        if (prev)
            measuredW += stbtt_GetCodepointKernAdvance(&s_font, prev, cp) * scale;
        stbtt_GetCodepointHMetrics(&s_font, cp, &adv, &lsb);
        measuredW += adv * scale;
        prev = cp;
    }

    W = (int)ceilf(measuredW) + 6 * pad;
    H = (int)ceilf((float)(asc - desc) * scale) + 2 * pad;
    if (W <= 0 || H <= 0 || W > 2048 || H > 512)
        return res;

    cov     = (unsigned char*)calloc((size_t)W * H, 1);
    rgba    = (unsigned char*)calloc((size_t)W * H, 4);
    scratch = (unsigned char*)malloc((size_t)W * H);
    if (!cov || !rgba || !scratch)
    {
        free(cov);
        free(rgba);
        free(scratch);
        return res;
    }

    penX  = (float)pad;
    baseY = (float)pad + (float)asc * scale;
    prev  = 0;
    p     = text;
    while (*p)
    {
        int   cp = (unsigned char)*p++;
        int   gx0, gy0, gx1, gy1, gw, gh, adv, lsb, sx, sy;
        float shiftX;

        if (prev)
            penX += stbtt_GetCodepointKernAdvance(&s_font, prev, cp) * scale;
        shiftX = penX - floorf(penX);
        stbtt_GetCodepointBitmapBoxSubpixel(&s_font, cp, scale, scale, shiftX, 0.0f, &gx0, &gy0, &gx1, &gy1);
        gw = gx1 - gx0;
        gh = gy1 - gy0;
        if (gw > 0 && gh > 0 && gw <= W && gh <= H)
        {
            memset(scratch, 0, (size_t)gw * gh);
            stbtt_MakeCodepointBitmapSubpixel(&s_font, scratch, gw, gh, gw, scale, scale, shiftX, 0.0f, cp);
            for (sy = 0; sy < gh; sy++)
            {
                int dy = (int)baseY + gy0 + sy;
                if (dy < 0 || dy >= H) continue;
                for (sx = 0; sx < gw; sx++)
                {
                    int dx = (int)penX + gx0 + sx;
                    unsigned char v;
                    if (dx < 0 || dx >= W) continue;
                    v = scratch[sy * gw + sx];
                    if (v > cov[dy * W + dx])
                        cov[dy * W + dx] = v;
                }
            }
        }
        stbtt_GetCodepointHMetrics(&s_font, cp, &adv, &lsb);
        penX += adv * scale;
        prev = cp;
        if (penX > (float)(W - pad))
            break;
    }

    {
        int stride = W;
        int inkW   = (int)ceilf(penX) + pad;
        if (inkW > 0 && inkW < W)
            W = inkW;
        for (i = 0; i < W * H; i++)
        {
            rgba[i * 4 + 0] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = cov[(i / W) * stride + (i % W)];
        }
    }

    res.tex = qs_upload_rgba(rgba, W, H, GL_LINEAR);
    res.w   = W;
    res.h   = H;
    free(cov);
    free(rgba);
    free(scratch);
    return res;
}

static void qs_del_tex(s_QsTex* t)
{
    if (t->tex)
    {
        glDeleteTextures(1, &t->tex);
        t->tex = 0;
    }
    t->w = 0;
    t->h = 0;
}

static void qs_ensure_baked_texts(int vpH)
{
    int   i;
    float smPx, mdPx, hintPx;

    if (!s_fontOk)
        return;

    if (s_bakedVpH != vpH)
    {
        smPx   = 0.0175f * (float)vpH;
        mdPx   = 0.0205f * (float)vpH;
        hintPx = 0.0155f * (float)vpH;
        if (smPx < 11.0f)   smPx   = 11.0f;
        if (mdPx < 13.0f)   mdPx   = 13.0f;
        if (hintPx < 10.0f) hintPx = 10.0f;

        for (i = 0; i < 11; i++)
        {
            char ch[2];
            qs_del_tex(&s_texDigitsSm[i]);
            qs_del_tex(&s_texDigitsMd[i]);
            ch[0] = (i < 10) ? (char)('0' + i) : '/';
            ch[1] = '\0';
            s_texDigitsSm[i] = qs_bake_text(ch, smPx);
            s_texDigitsMd[i] = qs_bake_text(ch, mdPx);
        }

        qs_del_tex(&s_texEmptyLbl);
        qs_del_tex(&s_texPickerTitle);
        s_bakedPickerItem = 0;

        s_texEmptyLbl   = qs_bake_text("Empty", hintPx);

        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        {
            qs_del_tex(&s_texSlotName[i]);
            s_bakedSlotNameItem[i] = 0;
        }
        s_bakedVpH = vpH;
    }

    if (s_pickerOpen && s_bakedPickerItem != s_pickerItem)
    {
        char title[96];
        qs_del_tex(&s_texPickerTitle);
        snprintf(title, sizeof(title), "Assign %s", Pc_InvItemDisplayName(s_pickerItem));
        s_texPickerTitle  = qs_bake_text(title, fmaxf(14.0f, 0.022f * (float)vpH));
        s_bakedPickerItem = s_pickerItem;
    }

    if (s_pickerOpen)
    {
        float namePx = fmaxf(10.0f, 0.0155f * (float)vpH);
        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        {
            u8 item = s_slots[i];
            if (item != 0 && s_bakedSlotNameItem[i] != item)
            {
                qs_del_tex(&s_texSlotName[i]);
                s_texSlotName[i]       = qs_bake_text(Pc_InvItemDisplayName(item), namePx);
                s_bakedSlotNameItem[i] = item;
            }
            else if (item == 0 && s_bakedSlotNameItem[i] != 0)
            {
                qs_del_tex(&s_texSlotName[i]);
                s_bakedSlotNameItem[i] = 0;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* GL Quad & Silent Hill Diegetic Corner-Bracket Helpers              */
/* ------------------------------------------------------------------ */

static void qs_draw_quad_uv(GLuint tex, float vpW, float vpH,
                            float x0, float yTop, float x1, float yBot,
                            float u0, float v0, float u1, float v1,
                            float r, float g, float b, float a)
{
    float nx0 = -1.0f + 2.0f * (x0 / vpW);
    float nx1 = -1.0f + 2.0f * (x1 / vpW);
    float ny0 = -1.0f + 2.0f * (yTop / vpH);
    float ny1 = -1.0f + 2.0f * (yBot / vpH);
    float v[6][4];

    if (!tex || a <= 0.001f || x1 <= x0 || yTop <= yBot)
        return;

    v[0][0] = nx0; v[0][1] = ny0; v[0][2] = u0; v[0][3] = v0;
    v[1][0] = nx0; v[1][1] = ny1; v[1][2] = u0; v[1][3] = v1;
    v[2][0] = nx1; v[2][1] = ny0; v[2][2] = u1; v[2][3] = v0;
    v[3][0] = nx1; v[3][1] = ny0; v[3][2] = u1; v[3][3] = v0;
    v[4][0] = nx0; v[4][1] = ny1; v[4][2] = u0; v[4][3] = v1;
    v[5][0] = nx1; v[5][1] = ny1; v[5][2] = u1; v[5][3] = v1;

    glUniform4f(s_locColor, r, g, b, a);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(v), v);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

static void qs_draw_quad(GLuint tex, float vpW, float vpH,
                         float x0, float yTop, float x1, float yBot,
                         float r, float g, float b, float a)
{
    qs_draw_quad_uv(tex, vpW, vpH, x0, yTop, x1, yBot, 0.0f, 0.0f, 1.0f, 1.0f, r, g, b, a);
}

static int qs_psx_glyph_cell(unsigned char ch, int* outAdv)
{
    int cell;

    if (ch == ' ' || ch == '_')
    {
        *outAdv = FONT_12X16_SPACE_SIZE;
        return -1;
    }
    if (ch == '!')
        ch = '\\';
    else if (ch == '&')
        ch = '^';

    if (ch >= GLYPH_TABLE_ASCII_OFFSET)
    {
        cell = (int)ch - GLYPH_TABLE_ASCII_OFFSET;
        if (cell >= 0 && cell < FONT_12X16_GLYPH_COUNT)
        {
            if (g_FontLayout != NULL && g_FontLayout->glyphWidths != NULL && cell < g_FontLayout->glyphCount)
                *outAdv = (int)g_FontLayout->glyphWidths[cell];
            else
                *outAdv = 10;
            return cell;
        }
    }

    *outAdv = 0;
    return -1;
}

static float qs_measure_psx_text(const char* text, float scaleX)
{
    const char* p;
    float       w = 0.0f;

    if (!text)
        return 0.0f;
    for (p = text; *p; p++)
    {
        int adv = 0;
        qs_psx_glyph_cell((unsigned char)*p, &adv);
        w += (float)adv * scaleX;
    }
    return w;
}

static void qs_draw_psx_text(const char* text, float vpW, float vpH,
                             float x, float yTop, float scaleX, float scaleY,
                             float r, float g, float b, float a)
{
    const char* p;
    float       penX = floorf(x);
    float       py   = floorf(yTop);
    float       gw   = 12.0f * scaleX;
    float       gh   = 16.0f * scaleY;

    if (!s_texFont16 || !text || a <= 0.001f)
        return;

    for (p = text; *p; p++)
    {
        int adv  = 0;
        int cell = qs_psx_glyph_cell((unsigned char)*p, &adv);
        if (cell >= 0)
        {
            int   col = cell % 21;
            int   row = cell / 21;
            float u0  = (float)(col * 12) / 252.0f;
            float u1  = (float)((col + 1) * 12) / 252.0f;
            float v0  = (float)(row * 16) / 64.0f;
            float v1  = (float)((row + 1) * 16) / 64.0f;
            qs_draw_quad_uv(s_texFont16, vpW, vpH,
                            penX, py, penX + gw, py - gh,
                            u0, v0, u1, v1, r, g, b, a);
        }
        penX += (float)adv * scaleX;
    }
}

/* Native Silent Hill 1 periwinkle-cobalt bordered box + offset outer double-corner L-brackets. */
static void qs_draw_psx_frame(float vpW, float vpH, float l, float t, float r, float b, float px)
{
    float bt   = 2.0f * px;
    float gap  = 2.0f * px;
    float armX = floorf((r - l) * 0.46f / px) * px;
    float armY = floorf((t - b) * 0.44f / px) * px;
    const float cr = 0.376f, cg = 0.376f, cb = 1.0f;

    /* Solid black PS1 box interior */
    qs_draw_quad(s_texWhite, vpW, vpH, l, t, r, b, 0.0f, 0.0f, 0.0f, 0.96f);

    /* Closed inner cobalt frame */
    qs_draw_quad(s_texWhite, vpW, vpH, l, t, r, t - bt, cr, cg, cb, 1.0f);
    qs_draw_quad(s_texWhite, vpW, vpH, l, b + bt, r, b, cr, cg, cb, 1.0f);
    qs_draw_quad(s_texWhite, vpW, vpH, l, t, l + bt, b, cr, cg, cb, 1.0f);
    qs_draw_quad(s_texWhite, vpW, vpH, r - bt, t, r, b, cr, cg, cb, 1.0f);

    /* Outer offset top-left L-bracket */
    {
        float ol = l - gap - bt;
        float ot = t + gap + bt;
        qs_draw_quad(s_texWhite, vpW, vpH, ol, ot, ol + armX, ot - bt, cr, cg, cb, 1.0f);
        qs_draw_quad(s_texWhite, vpW, vpH, ol, ot, ol + bt, ot - armY, cr, cg, cb, 1.0f);
    }
    /* Outer offset bottom-right L-bracket */
    {
        float or = r + gap + bt;
        float ob = b - gap - bt;
        qs_draw_quad(s_texWhite, vpW, vpH, or - armX, ob + bt, or, ob, cr, cg, cb, 1.0f);
        qs_draw_quad(s_texWhite, vpW, vpH, or - bt, ob + armY, or, ob, cr, cg, cb, 1.0f);
    }
}

static void qs_draw_text_shadow(const s_QsTex* t, float vpW, float vpH,
                                float x, float yTop, float shOfs,
                                float r, float g, float b, float a)
{
    if (!t || !t->tex || a <= 0.001f)
        return;
    qs_draw_quad(t->tex, vpW, vpH, x + shOfs, yTop - shOfs,
                 x + (float)t->w + shOfs, yTop - (float)t->h - shOfs,
                 0.0f, 0.0f, 0.0f, 0.88f * a);
    qs_draw_quad(t->tex, vpW, vpH, x, yTop, x + (float)t->w, yTop - (float)t->h, r, g, b, a);
}

static void qs_draw_number(int val, int useMed, float vpW, float vpH,
                           float rightX, float yTop, float r, float g, float b, float a)
{
    char           buf[16];
    const s_QsTex* tbl = useMed ? s_texDigitsMd : s_texDigitsSm;
    float          totalW = 0.0f, penX;
    int            i, len;

    snprintf(buf, sizeof(buf), "%d", val);
    len = (int)strlen(buf);
    for (i = 0; i < len; i++)
    {
        int d = buf[i] - '0';
        if (d < 0 || d > 9 || !tbl[d].tex)
            return;
        totalW += (float)tbl[d].w - 2.0f;
    }
    penX = rightX - totalW;
    for (i = 0; i < len; i++)
    {
        int d = buf[i] - '0';
        qs_draw_text_shadow(&tbl[d], vpW, vpH, penX, yTop, 1.3f, r, g, b, a);
        penX += (float)tbl[d].w - 2.0f;
    }
}

/* Signature Silent Hill 1 four corner L-brackets (mirrors SelectionOuline_ConerLines). */
static void qs_draw_brackets(float vpW, float vpH, float l, float t, float r, float b,
                             float arm, float thick, float cr, float cg, float cb, float a)
{
    if (!s_texWhite || a <= 0.001f)
        return;
    /* Top-left */
    qs_draw_quad(s_texWhite, vpW, vpH, l, t, l + arm, t - thick, cr, cg, cb, a);
    qs_draw_quad(s_texWhite, vpW, vpH, l, t, l + thick, t - arm, cr, cg, cb, a);
    /* Top-right */
    qs_draw_quad(s_texWhite, vpW, vpH, r - arm, t, r, t - thick, cr, cg, cb, a);
    qs_draw_quad(s_texWhite, vpW, vpH, r - thick, t, r, t - arm, cr, cg, cb, a);
    /* Bottom-left */
    qs_draw_quad(s_texWhite, vpW, vpH, l, b + thick, l + arm, b, cr, cg, cb, a);
    qs_draw_quad(s_texWhite, vpW, vpH, l, b + arm, l + thick, b, cr, cg, cb, a);
    /* Bottom-right */
    qs_draw_quad(s_texWhite, vpW, vpH, r - arm, b + thick, r, b, cr, cg, cb, a);
    qs_draw_quad(s_texWhite, vpW, vpH, r - thick, b + arm, r, b, cr, cg, cb, a);
}

/* Standard PS1 4x4 ordered Bayer matrix in [-0.5 .. +0.4375]. */
static float qs_bayer(int x, int y)
{
    static const unsigned char bayer[4][4] = {
        {  0,  8,  2, 10 },
        { 12,  4, 14,  6 },
        {  3, 11,  1,  9 },
        { 15,  7, 13,  5 }
    };
    return ((float)bayer[y & 3][x & 3] / 16.0f) - 0.5f;
}

/* Quantize [0..1] color channel to PS1 5-bit RGB555 with ordered Bayer dither. */
static float qs_quant5(float c, float dither)
{
    float q = floorf(qs_clampf(c, 0.0f, 1.0f) * 31.0f + 0.5f + dither);
    return qs_clampf(q, 0.0f, 31.0f) / 31.0f;
}

static void qs_alpha_over(unsigned char* pix, float sr, float sg, float sb, float sa)
{
    float dr, dg, db, da, outA, invSa;

    if (sa <= 0.001f)
        return;

    sr = qs_clampf(sr, 0.0f, 1.0f);
    sg = qs_clampf(sg, 0.0f, 1.0f);
    sb = qs_clampf(sb, 0.0f, 1.0f);
    sa = qs_clampf(sa, 0.0f, 1.0f);

    da = (float)pix[3] / 255.0f;
    if (da <= 0.001f || sa >= 0.999f)
    {
        pix[0] = (unsigned char)(sr * 255.0f + 0.5f);
        pix[1] = (unsigned char)(sg * 255.0f + 0.5f);
        pix[2] = (unsigned char)(sb * 255.0f + 0.5f);
        pix[3] = (unsigned char)(sa * 255.0f + 0.5f);
        return;
    }

    dr    = (float)pix[0] / 255.0f;
    dg    = (float)pix[1] / 255.0f;
    db    = (float)pix[2] / 255.0f;
    invSa = 1.0f - sa;
    outA  = sa + da * invSa;
    if (outA <= 1e-5f)
    {
        pix[0] = pix[1] = pix[2] = pix[3] = 0;
        return;
    }

    pix[0] = (unsigned char)(qs_clampf((sr * sa + dr * da * invSa) / outA, 0.0f, 1.0f) * 255.0f + 0.5f);
    pix[1] = (unsigned char)(qs_clampf((sg * sa + dg * da * invSa) / outA, 0.0f, 1.0f) * 255.0f + 0.5f);
    pix[2] = (unsigned char)(qs_clampf((sb * sa + db * da * invSa) / outA, 0.0f, 1.0f) * 255.0f + 0.5f);
    pix[3] = (unsigned char)(qs_clampf(outA, 0.0f, 1.0f) * 255.0f + 0.5f);
}

static void qs_blit_digit5x7(unsigned char* canvas, int cw, int ch,
                             int x0, int y0, int digit,
                             float r, float g, float b, float a)
{
    static const unsigned char glyphs[10][7] = {
        { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E }, /* 0 */
        { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E }, /* 1 */
        { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F }, /* 2 */
        { 0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E }, /* 3 */
        { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, /* 4 */
        { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E }, /* 5 */
        { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, /* 6 */
        { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 }, /* 7 */
        { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, /* 8 */
        { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C }, /* 9 */
    };
    int   pass, gy, gx;
    float qr = qs_quant5(r, 0.0f);
    float qg = qs_quant5(g, 0.0f);
    float qb = qs_quant5(b, 0.0f);

    if (digit < 0 || digit > 9 || a <= 0.001f)
        return;

    for (pass = 0; pass < 2; pass++)
    {
        int ofs = (pass == 0) ? 1 : 0;
        for (gy = 0; gy < 7; gy++)
        {
            unsigned char row = glyphs[digit][gy];
            int dy = y0 + gy + ofs;
            if (dy < 0 || dy >= ch)
                continue;
            for (gx = 0; gx < 5; gx++)
            {
                int dx;
                if ((row & (16 >> gx)) == 0)
                    continue;
                dx = x0 + gx + ofs;
                if (dx < 0 || dx >= cw)
                    continue;
                if (pass == 0)
                    qs_alpha_over(&canvas[(dy * cw + dx) * 4], 0.0f, 0.0f, 0.0f, 0.88f * a);
                else
                    qs_alpha_over(&canvas[(dy * cw + dx) * 4], qr, qg, qb, a);
            }
        }
    }
}

static void qs_blit_number5x7(unsigned char* canvas, int cw, int ch,
                              int rightX, int y0, int val,
                              float r, float g, float b, float a)
{
    char buf[16];
    int  len, totalW, penX, i;

    if (val < 0)
        val = 0;
    snprintf(buf, sizeof(buf), "%d", val);
    len    = (int)strlen(buf);
    totalW = len * 5 + (len > 1 ? (len - 1) : 0) + 1; /* +1 for 1-px shadow column */
    penX   = rightX - totalW;

    for (i = 0; i < len; i++)
    {
        int d = buf[i] - '0';
        if (d >= 0 && d <= 9)
            qs_blit_digit5x7(canvas, cw, ch, penX, y0, d, r, g, b, a);
        penX += 6;
    }
}

static void qs_render_hud_canvas(void)
{
    unsigned char pixels[QS_HUD_W * QS_HUD_H * 4];
    float         pulse = 0.5f + 0.5f * sinf((float)SDL_GetTicks() * 0.0038f);
    int           slotIdx, x, y;

    if (!s_texHudCanvas)
        return;

    memset(pixels, 0, sizeof(pixels));

    /* 1. Bayer-dithered dark atmospheric mist behind the 4-socket strip. */
    for (y = 0; y < QS_HUD_H; y++)
    {
        float ny = (((float)y + 0.5f) / (float)QS_HUD_H) * 2.0f - 1.0f;
        for (x = 0; x < QS_HUD_W; x++)
        {
            float nx   = (((float)x + 0.5f) / (float)QS_HUD_W) * 2.0f - 1.0f;
            float ax   = fmaxf(0.0f, (fabsf(nx) - 0.72f) / 0.28f);
            float dist = sqrtf(ax * ax + ny * ny * 1.05f);
            float a    = 1.0f - qs_smoothstep(0.18f, 1.00f, dist);
            float d    = qs_bayer(x, y);
            float qA   = qs_clampf(floorf((a * a * 0.72f) * 6.0f + 0.5f + d) / 6.0f, 0.0f, 1.0f);

            if (qA > 0.01f)
                qs_alpha_over(&pixels[(y * QS_HUD_W + x) * 4], 0.015f, 0.020f, 0.030f, qA);
        }
    }

    /* 2. Crisp PS1 CRT phosphor sockets, scanlines, 26x26 pixelated icons, and bitmap numerals. */
    for (slotIdx = 0; slotIdx < PC_QUICK_SLOTS_COUNT; slotIdx++)
    {
        u8    item       = s_slots[slotIdx];
        s32   saveSlot   = qs_find_save_slot(item);
        int   elIdx      = qs_eligible_index(item);
        int   occupied   = (item != 0 && saveSlot != NO_VALUE && elIdx >= 0);
        int   isEquipped = (occupied && qs_is_weapon(item) && g_SavegamePtr != NULL &&
                            g_SavegamePtr->equippedWeapon == item);
        float uFlash     = qs_clampf(s_useFlash[slotIdx] / 0.42f, 0.0f, 1.0f);
        float pFlash     = qs_clampf(s_pickupFlash[slotIdx] / 0.90f, 0.0f, 1.0f);
        int   sx0        = QS_HUD_PAD_X + slotIdx * (QS_HUD_SOCK_SZ + QS_HUD_GAP);
        int   sy0        = QS_HUD_PAD_Y;
        int   lx, ly;

        for (ly = 0; ly < QS_HUD_SOCK_SZ; ly++)
        {
            int   py   = sy0 + ly;
            float v    = ((float)ly + 0.5f) / (float)QS_HUD_SOCK_SZ;
            float vert = powf(sinf(QS_PI * v), 1.45f);
            float scan = (py & 1) ? 0.54f : 1.0f;

            for (lx = 0; lx < QS_HUD_SOCK_SZ; lx++)
            {
                int   px    = sx0 + lx;
                float u     = ((float)lx + 0.5f) / (float)QS_HUD_SOCK_SZ;
                float horiz = qs_smoothstep(0.0f, 0.18f, u) * qs_smoothstep(0.0f, 0.18f, 1.0f - u);
                float d     = qs_bayer(px, py);

                if (isEquipped)
                {
                    float gA = qs_clampf(floorf((vert * horiz * (0.68f + 0.12f * pulse)) * 10.0f + 0.5f + d) / 10.0f, 0.0f, 1.0f);
                    if (gA > 0.01f)
                    {
                        qs_alpha_over(&pixels[(py * QS_HUD_W + px) * 4],
                                      qs_quant5(0.00f * scan, d * 0.70f),
                                      qs_quant5(0.48f * scan, d * 0.70f),
                                      qs_quant5(0.84f * scan, d * 0.70f), gA);
                    }
                }
                else if (occupied)
                {
                    float gA = qs_clampf(floorf((vert * horiz * 0.34f) * 8.0f + 0.5f + d) / 8.0f, 0.0f, 1.0f);
                    if (gA > 0.01f)
                    {
                        qs_alpha_over(&pixels[(py * QS_HUD_W + px) * 4],
                                      qs_quant5(0.06f * scan, d * 0.70f),
                                      qs_quant5(0.18f * scan, d * 0.70f),
                                      qs_quant5(0.32f * scan, d * 0.70f), gA);
                    }
                }
                else
                {
                    float gA = qs_clampf(floorf((vert * horiz * 0.24f) * 6.0f + 0.5f + d) / 6.0f, 0.0f, 1.0f);
                    if (gA > 0.01f)
                        qs_alpha_over(&pixels[(py * QS_HUD_W + px) * 4], 0.02f, 0.025f, 0.035f, gA);
                }

                if (uFlash > 0.01f)
                {
                    float fA = qs_clampf(floorf((vert * horiz * 0.56f * uFlash) * 8.0f + 0.5f + d) / 8.0f, 0.0f, 1.0f);
                    if (fA > 0.01f)
                    {
                        qs_alpha_over(&pixels[(py * QS_HUD_W + px) * 4],
                                      qs_quant5(0.90f * scan, d), qs_quant5(0.74f * scan, d), qs_quant5(0.42f * scan, d), fA);
                    }
                }
                if (pFlash > 0.01f)
                {
                    float fA = qs_clampf(floorf((vert * horiz * 0.50f * pFlash) * 8.0f + 0.5f + d) / 8.0f, 0.0f, 1.0f);
                    if (fA > 0.01f)
                    {
                        qs_alpha_over(&pixels[(py * QS_HUD_W + px) * 4],
                                      qs_quant5(0.38f * scan, d), qs_quant5(0.76f * scan, d), qs_quant5(0.94f * scan, d), fA);
                    }
                }
            }
        }

        /* Subtle 1-px Bayer-tapered framing hairlines on inactive sockets. */
        if (occupied && !isEquipped)
        {
            for (lx = 2; lx <= QS_HUD_SOCK_SZ - 3; lx++)
            {
                float u    = ((float)(lx - 2) + 0.5f) / (float)(QS_HUD_SOCK_SZ - 4);
                float edge = qs_smoothstep(0.0f, 0.22f, u) * qs_smoothstep(0.0f, 0.22f, 1.0f - u);
                int   px   = sx0 + lx;
                if (edge * 0.60f + qs_bayer(px, sy0) * 0.35f > 0.24f)
                    qs_alpha_over(&pixels[(sy0 * QS_HUD_W + px) * 4], 0.42f, 0.52f, 0.64f, 0.36f * edge + 0.12f);
                if (edge * 0.60f + qs_bayer(px, sy0 + QS_HUD_SOCK_SZ - 1) * 0.35f > 0.24f)
                    qs_alpha_over(&pixels[((sy0 + QS_HUD_SOCK_SZ - 1) * QS_HUD_W + px) * 4], 0.42f, 0.52f, 0.64f, 0.36f * edge + 0.12f);
            }
        }
        else if (!occupied)
        {
            for (lx = 4; lx <= QS_HUD_SOCK_SZ - 5; lx++)
            {
                float u    = ((float)(lx - 4) + 0.5f) / (float)(QS_HUD_SOCK_SZ - 8);
                float edge = qs_smoothstep(0.0f, 0.24f, u) * qs_smoothstep(0.0f, 0.24f, 1.0f - u);
                int   px   = sx0 + lx;
                if (edge * 0.55f + qs_bayer(px, sy0 + QS_HUD_SOCK_SZ - 1) * 0.35f > 0.26f)
                    qs_alpha_over(&pixels[((sy0 + QS_HUD_SOCK_SZ - 1) * QS_HUD_W + px) * 4], 0.38f, 0.42f, 0.48f, 0.26f * edge + 0.08f);
            }
        }

        /* 1:1 pixelated 26x26 item icon + 1-px hard pixel drop shadow */
        if (occupied)
        {
            const unsigned char* ic  = s_iconHudRgba[elIdx];
            int                  icX = sx0 + 1;
            int                  icY = sy0 + 1;
            int                  pass, iy, ix;

            for (pass = 0; pass < 2; pass++)
            {
                int ofs = (pass == 0) ? 1 : 0;
                for (iy = 0; iy < QS_HUD_ICON_SZ; iy++)
                {
                    int dy = icY + iy + ofs;
                    if (dy < 0 || dy >= QS_HUD_H)
                        continue;
                    for (ix = 0; ix < QS_HUD_ICON_SZ; ix++)
                    {
                        int si = (iy * QS_HUD_ICON_SZ + ix) * 4;
                        int dx;
                        if (ic[si + 3] < 128)
                            continue;
                        dx = icX + ix + ofs;
                        if (dx < 0 || dx >= QS_HUD_W)
                            continue;
                        if (pass == 0)
                            qs_alpha_over(&pixels[(dy * QS_HUD_W + dx) * 4], 0.0f, 0.0f, 0.0f, 0.78f);
                        else
                            qs_alpha_over(&pixels[(dy * QS_HUD_W + dx) * 4],
                                          (float)ic[si + 0] / 255.0f,
                                          (float)ic[si + 1] / 255.0f,
                                          (float)ic[si + 2] / 255.0f, 0.98f);
                    }
                }
            }
        }

        /* Crisp 1-px stepped SH1 cobalt-periwinkle corner L-brackets ONLY on active/flashing socket */
        if (isEquipped || uFlash > 0.25f)
        {
            float brR = qs_quant5((uFlash > 0.25f) ? 0.90f : (0.58f + 0.16f * pulse), 0.0f);
            float brG = qs_quant5((uFlash > 0.25f) ? 0.78f : (0.66f + 0.14f * pulse), 0.0f);
            float brB = qs_quant5((uFlash > 0.25f) ? 0.52f : 1.00f, 0.0f);
            int   arm = 5;
            int   sx1 = sx0 + QS_HUD_SOCK_SZ - 1;
            int   sy1 = sy0 + QS_HUD_SOCK_SZ - 1;
            int   pass, k;

            for (pass = 0; pass < 2; pass++)
            {
                int   ofs = (pass == 0) ? 1 : 0;
                float sr  = (pass == 0) ? 0.0f : brR;
                float sg  = (pass == 0) ? 0.0f : brG;
                float sb  = (pass == 0) ? 0.0f : brB;
                float sa  = (pass == 0) ? 0.75f : 0.94f;

                for (k = 0; k < arm; k++)
                {
                    /* Top-left */
                    qs_alpha_over(&pixels[((sy0 + ofs) * QS_HUD_W + (sx0 + k + ofs)) * 4], sr, sg, sb, sa);
                    if (k > 0)
                        qs_alpha_over(&pixels[((sy0 + k + ofs) * QS_HUD_W + (sx0 + ofs)) * 4], sr, sg, sb, sa);
                    /* Top-right */
                    qs_alpha_over(&pixels[((sy0 + ofs) * QS_HUD_W + (sx1 - k + ofs)) * 4], sr, sg, sb, sa);
                    if (k > 0)
                        qs_alpha_over(&pixels[((sy0 + k + ofs) * QS_HUD_W + (sx1 + ofs)) * 4], sr, sg, sb, sa);
                    /* Bottom-left */
                    qs_alpha_over(&pixels[((sy1 + ofs) * QS_HUD_W + (sx0 + k + ofs)) * 4], sr, sg, sb, sa);
                    if (k > 0)
                        qs_alpha_over(&pixels[((sy1 - k + ofs) * QS_HUD_W + (sx0 + ofs)) * 4], sr, sg, sb, sa);
                    /* Bottom-right */
                    qs_alpha_over(&pixels[((sy1 + ofs) * QS_HUD_W + (sx1 - k + ofs)) * 4], sr, sg, sb, sa);
                    if (k > 0)
                        qs_alpha_over(&pixels[((sy1 - k + ofs) * QS_HUD_W + (sx1 + ofs)) * 4], sr, sg, sb, sa);
                }
            }
        }

        /* Bottom-left pixel key numeral (1..4) */
        {
            float nr = isEquipped ? 0.80f : (occupied ? 0.90f : 0.50f);
            float ng = isEquipped ? 0.92f : (occupied ? 0.87f : 0.49f);
            float nb = isEquipped ? 1.00f : (occupied ? 0.80f : 0.46f);
            float na = (!occupied) ? 0.68f : 1.0f;
            qs_blit_digit5x7(pixels, QS_HUD_W, QS_HUD_H,
                             sx0 + 2, sy0 + QS_HUD_SOCK_SZ - 2 - 7,
                             slotIdx + 1, nr, ng, nb, na);
        }

        /* Top-right ammo / healing stock counter */
        if (occupied)
        {
            int hasCount = 0, emptyWarn = 0;
            int qty = qs_item_display_count(item, &hasCount, &emptyWarn);
            if (hasCount)
            {
                float cr = emptyWarn ? 0.94f : (isEquipped ? 0.96f : 0.90f);
                float cg = emptyWarn ? 0.26f : (isEquipped ? 0.95f : 0.87f);
                float cb = emptyWarn ? 0.22f : (isEquipped ? 0.90f : 0.80f);
                qs_blit_number5x7(pixels, QS_HUD_W, QS_HUD_H,
                                  sx0 + QS_HUD_SOCK_SZ - 2, sy0 + 2,
                                  qty, cr, cg, cb, 1.0f);
            }
        }
    }

    glBindTexture(GL_TEXTURE_2D, s_texHudCanvas);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, QS_HUD_W, QS_HUD_H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* ------------------------------------------------------------------ */
/* Gameplay Polling & Actions                                         */
/* ------------------------------------------------------------------ */

static int qs_gameplay_hud_visible(void)
{
    extern int g_PsxCutsceneActive;
    extern int g_PsxPresentLastFrame;
    extern int g_PcQuickOptionsActive;
    extern int g_PcConsoleInputActive;
    extern int Pc_ScriptOwnsScene(void);
    extern int Pc_DebugMenu_IsOpen(void);
    extern int Pc_ConfirmDialog_IsOpen(void);
    extern int Pc_BindPanel_IsOpen(void);

    if (g_GameWork.gameState != GameState_InGame ||
        g_SavegamePtr == NULL ||
        (g_SysWork.sysFlags & SysFlag_DemoActive) ||
        g_SysWork.sysState != SysState_Gameplay ||
        g_SysWork.playerWork.player.health <= Q12(0.0f) ||
        g_PsxCutsceneActive ||
        g_PsxPresentLastFrame ||
        Pc_ScriptOwnsScene() ||
        (g_Screen_FadeStatus & 0x7) != ScreenFadeState_None ||
        g_PcQuickOptionsActive ||
        g_PcConsoleInputActive ||
        Pc_DebugMenu_IsOpen() ||
        Pc_ConfirmDialog_IsOpen() ||
        Pc_BindPanel_IsOpen() ||
        Pc_WeaponsPopup_IsOpen() ||
        s_pickerOpen)
    {
        return 0;
    }
    return 1;
}

void Pc_QuickSlots_Update(void)
{
    static const int s_scancodes[PC_QUICK_SLOTS_COUNT] = {
        SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4
    };
    static const int s_dpadButtons[PC_QUICK_SLOTS_COUNT] = {
        SDL_CONTROLLER_BUTTON_DPAD_UP,    /* Slot 1 */
        SDL_CONTROLLER_BUTTON_DPAD_RIGHT, /* Slot 2 */
        SDL_CONTROLLER_BUTTON_DPAD_DOWN,  /* Slot 3 */
        SDL_CONTROLLER_BUTTON_DPAD_LEFT   /* Slot 4 */
    };
    static int s_prevDpad[PC_QUICK_SLOTS_COUNT] = { 0, 0, 0, 0 };
    int    dpadEdge[PC_QUICK_SLOTS_COUNT];
    Uint32 now = SDL_GetTicks();
    float  dt  = 0.0f;
    int    i;

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        int curDpad = PsyX_RawControllerButtonHeld(s_dpadButtons[i]) ? 1 : 0;
        dpadEdge[i]   = (curDpad && !s_prevDpad[i]) ? 1 : 0;
        s_prevDpad[i] = curDpad;
    }

    if (!s_tickInited)
    {
        s_lastTickMs = now;
        s_tickInited = 1;
    }
    else
    {
        dt           = (float)(now - s_lastTickMs) * 0.001f;
        s_lastTickMs = now;
        if (dt < 0.0f)  dt = 0.0f;
        if (dt > 0.05f) dt = 0.05f;
    }

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        if (s_useFlash[i] > 0.0f)
            s_useFlash[i] = qs_clampf(s_useFlash[i] - dt, 0.0f, 1.0f);
        if (s_pickupFlash[i] > 0.0f)
            s_pickupFlash[i] = qs_clampf(s_pickupFlash[i] - dt, 0.0f, 1.0f);
    }

    /* Detect return to Main Menu / Boot or timer jump backwards (reload/new game) */
    if (g_SavegamePtr == NULL ||
        g_GameWork.gameState <= GameState_MainMenu ||
        (g_SysWork.sysFlags & SysFlag_DemoActive))
    {
        s_loaded     = 0;
        s_prevValid  = 0;
        s_lastTimer  = -1;
        s_pickerOpen = 0;
        return;
    }

    if (g_GameWork.gameState == GameState_InGame ||
        g_GameWork.gameState == GameState_InventoryScreen)
    {
        s32 curTimer = g_SavegamePtr->gameplayTimer;
        if (s_lastTimer >= 0 && curTimer + Q12(1.0f) < s_lastTimer)
        {
            s_loaded    = 0;
            s_prevValid = 0;
        }
        s_lastTimer = curTimer;

        qs_sync_inventory(g_GameWork.gameState == GameState_InGame &&
                          g_SysWork.sysState == SysState_Gameplay);
    }

    if (!qs_gameplay_hud_visible() || !Pc_QuickSlots_CanActivateGameplay())
        return;

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        if (PC_KeyboardKeyClicked(s_scancodes[i]) || dpadEdge[i])
        {
            u8  itemId   = s_slots[i];
            s32 saveSlot = qs_find_save_slot(itemId);
            if (itemId == 0 || saveSlot == NO_VALUE)
                break;

            if (qs_is_weapon(itemId))
            {
                Pc_QuickSlots_TriggerWeaponEquip(itemId, saveSlot);
                s_useFlash[i] = 0.42f;
            }
            else if (INV_ITEM_GROUP(itemId) == InvItemGroup_HealthItems)
            {
                if (Pc_QuickSlots_TriggerHealItem(itemId))
                {
                    s_useFlash[i] = 0.42f;
                    qs_sync_inventory(0);
                }
            }
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Inventory Integration (Carousel Star Pill & Centered 4-Slot Picker)*/
/* ------------------------------------------------------------------ */

int Pc_QuickSlots_IsPickerOpen(void)
{
    return s_pickerOpen;
}

int Pc_QuickSlots_ConsumedEscape(void)
{
    return (s_escClosedMs != 0 && (SDL_GetTicks() - s_escClosedMs) < 120u) ? 1 : 0;
}

void Pc_QuickSlots_OpenPicker(u8 itemId)
{
    const Uint8* ks = SDL_GetKeyboardState(NULL);
    int curSlot;

    if (qs_eligible_index(itemId) < 0)
        return;

    s_pickerOpen       = 1;
    s_pickerOpenMs     = SDL_GetTicks();
    s_escClosedMs      = 0;
    s_pickerItem       = itemId;
    curSlot            = Pc_QuickSlots_Find(itemId);
    s_pickerHoverSlot  = (curSlot >= 0) ? curSlot : 0;
    s_pickerHoverClose = 0;
    s_pkGeoValid       = 0;

    Pc_MouseCursor_ConsumeClicks();
    if (ks)
    {
        s_prevLeft   = ks[SDL_SCANCODE_LEFT]   || ks[SDL_SCANCODE_A];
        s_prevRight  = ks[SDL_SCANCODE_RIGHT]  || ks[SDL_SCANCODE_D];
        s_prevEnter  = ks[SDL_SCANCODE_RETURN] || ks[SDL_SCANCODE_SPACE];
        s_prevEsc    = ks[SDL_SCANCODE_ESCAPE] || ks[SDL_SCANCODE_BACKSPACE];
        s_prevQKey   = ks[SDL_SCANCODE_Q];
        s_prevDel    = ks[SDL_SCANCODE_DELETE];
    }
}

void Pc_QuickSlots_ClosePicker(void)
{
    s_pickerOpen = 0;
    s_pkGeoValid = 0;
}

static void qs_close_picker_modal(int fromEsc)
{
    s_pickerOpen = 0;
    s_pkGeoValid = 0;
    if (fromEsc)
        s_escClosedMs = SDL_GetTicks();
    Pc_MouseCursor_ConsumeClicks();
    if (g_Controller0 != NULL)
        g_Controller0->clickedBtnFlags = 0;
}

int Pc_QuickSlots_UpdateInventory(void)
{
    static const int s_numKeys[PC_QUICK_SLOTS_COUNT] = {
        SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4
    };
    const Uint8*              ks = SDL_GetKeyboardState(NULL);
    const s_ControllerConfig* cc = &g_GameWorkPtr->config.controllerConfig;
    u32 mouseBits = Pc_MouseCursor_BoundPadBits();
    u32 clicked   = (g_Controller0 != NULL) ? (g_Controller0->clickedBtnFlags & ~mouseBits) : 0u;
    u32 pulsed    = (g_Controller0 != NULL) ? (g_Controller0->pulsedBtnFlags  & ~mouseBits) : 0u;

    int kLeft  = ks ? (ks[SDL_SCANCODE_LEFT]   || ks[SDL_SCANCODE_A]) : 0;
    int kRight = ks ? (ks[SDL_SCANCODE_RIGHT]  || ks[SDL_SCANCODE_D]) : 0;
    int kEnter = ks ? (ks[SDL_SCANCODE_RETURN] || ks[SDL_SCANCODE_SPACE]) : 0;
    int kEsc   = ks ? (ks[SDL_SCANCODE_ESCAPE] || ks[SDL_SCANCODE_BACKSPACE]) : 0;
    int kQ     = ks ? ks[SDL_SCANCODE_Q] : 0;
    int kDel   = ks ? ks[SDL_SCANCODE_DELETE] : 0;
    int eNum[PC_QUICK_SLOTS_COUNT];
    int i;

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        int down = ks ? ks[s_numKeys[i]] : 0;
        eNum[i]         = (down && !s_prevNumKey[i]);
        s_prevNumKey[i] = down;
    }

    if (s_pickerOpen)
    {
        int eLeft  = (kLeft  && !s_prevLeft)  || ((pulsed  & (ControllerFlag_DpadLeft  | ControllerFlag_LStickLeft))  != 0);
        int eRight = (kRight && !s_prevRight) || ((pulsed  & (ControllerFlag_DpadRight | ControllerFlag_LStickRight)) != 0);
        int eEnter = (kEnter && !s_prevEnter) || ((clicked & (cc->enter | cc->action)) != 0);
        int eEsc   = (kEsc   && !s_prevEsc)   || ((clicked & cc->cancel) != 0);
        int eDel   = (kDel   && !s_prevDel);
        int settle = (SDL_GetTicks() - s_pickerOpenMs) < 90u;

        s_prevLeft  = kLeft;
        s_prevRight = kRight;
        s_prevEnter = kEnter;
        s_prevEsc   = kEsc;
        s_prevQKey  = kQ;
        s_prevDel   = kDel;

        if (qs_find_save_slot(s_pickerItem) == NO_VALUE)
        {
            qs_close_picker_modal(0);
            return 1;
        }

        if (settle)
        {
            Pc_MouseCursor_ConsumeClicks();
            return 1;
        }

        if (Pc_MouseCursor_RightClicked() || eEsc)
        {
            Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
            qs_close_picker_modal(kEsc);
            return 1;
        }

        if (eDel && s_pickerHoverSlot >= 0 && s_pickerHoverSlot < PC_QUICK_SLOTS_COUNT &&
            s_slots[s_pickerHoverSlot] != 0)
        {
            Pc_QuickSlots_Remove(s_slots[s_pickerHoverSlot]);
            Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
            return 1;
        }

        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        {
            if (eNum[i])
            {
                if (s_slots[i] == s_pickerItem)
                {
                    Pc_QuickSlots_Remove(s_pickerItem);
                    Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                }
                else
                {
                    Pc_QuickSlots_Set(i, s_pickerItem);
                    Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                }
                qs_close_picker_modal(0);
                return 1;
            }
        }

        if (eLeft)
        {
            s_pickerHoverSlot = (s_pickerHoverSlot + PC_QUICK_SLOTS_COUNT - 1) % PC_QUICK_SLOTS_COUNT;
            Sd_PlaySfx(Sfx_MenuMove, -64, 64);
        }
        else if (eRight)
        {
            s_pickerHoverSlot = (s_pickerHoverSlot + 1) % PC_QUICK_SLOTS_COUNT;
            Sd_PlaySfx(Sfx_MenuMove, 64, 64);
        }

        if (s_pkGeoValid)
        {
            float mx, my;
            int   mMoved = Pc_MouseCursor_Moved();
            int   mClick = Pc_MouseCursor_LeftClicked();

            if ((mMoved || mClick) && Pc_MouseCursor_ViewportPos(&mx, &my))
            {
                float mpx = mx * s_vpW;
                float mpy = (1.0f - my) * s_vpH;
                int   inPanel = (mpx >= s_pkL && mpx <= s_pkR && mpy <= s_pkT && mpy >= s_pkB);

                s_pickerHoverClose = (mpx >= s_pkCloseL && mpx <= s_pkCloseR &&
                                      mpy <= s_pkCloseT && mpy >= s_pkCloseB) ? 1 : 0;

                if (mClick && (!inPanel || s_pickerHoverClose))
                {
                    Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                    qs_close_picker_modal(0);
                    return 1;
                }

                for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
                {
                    if (mpx >= s_pkSlotL[i] && mpx <= s_pkSlotR[i] &&
                        mpy <= s_pkSlotT && mpy >= s_pkSlotB)
                    {
                        if (mMoved && s_pickerHoverSlot != i)
                        {
                            s_pickerHoverSlot = i;
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                        }
                        if (mClick)
                        {
                            if (s_slots[i] == s_pickerItem)
                            {
                                Pc_QuickSlots_Remove(s_pickerItem);
                                Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                            }
                            else
                            {
                                Pc_QuickSlots_Set(i, s_pickerItem);
                                Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                            }
                            qs_close_picker_modal(0);
                            return 1;
                        }
                    }
                }
            }
        }

        if (eEnter && s_pickerHoverSlot >= 0 && s_pickerHoverSlot < PC_QUICK_SLOTS_COUNT)
        {
            if (s_slots[s_pickerHoverSlot] == s_pickerItem)
            {
                Pc_QuickSlots_Remove(s_pickerItem);
                Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
            }
            else
            {
                Pc_QuickSlots_Set(s_pickerHoverSlot, s_pickerItem);
                Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
            }
            qs_close_picker_modal(0);
            return 1;
        }

        return 1;
    }

    s_prevLeft  = kLeft;
    s_prevRight = kRight;
    s_prevEnter = kEnter;
    s_prevEsc   = kEsc;
    s_prevDel   = kDel;

    if (Pc_QuickSlots_ConsumedEscape())
    {
        Pc_MouseCursor_ConsumeClicks();
        if (g_Controller0 != NULL)
            g_Controller0->clickedBtnFlags &= ~cc->cancel;
        return 1;
    }

    /* When WeaponsPopup is closed and an eligible item is focused on the carousel,
     * allow Q/Triangle or pressing 1-4 directly. */
    if (!Pc_WeaponsPopup_IsOpen() &&
        g_GameWork.gameStateSteps[1] == 1 &&
        g_Inventory_SelectionId == InventorySelectionId_Item &&
        Pc_InvCarousel_Count() > 0)
    {
        u8 curId = g_SavegamePtr->items[g_SysWork.invItemSelectedIdx].id_0;
        if (qs_find_save_slot(curId) != NO_VALUE && qs_eligible_index(curId) >= 0)
        {
            int eQ = (kQ && !s_prevQKey) || ((clicked & cc->view) != 0);
            s_prevQKey = kQ;

            for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
            {
                if (eNum[i])
                {
                    Pc_QuickSlots_Set(i, curId);
                    Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                    return 1;
                }
            }

            if (eQ)
            {
                if (Pc_QuickSlots_Find(curId) >= 0)
                {
                    Pc_QuickSlots_Remove(curId);
                    Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                }
                else
                {
                    Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                    Pc_QuickSlots_OpenPicker(curId);
                }
                return 1;
            }
        }
        else
        {
            s_prevQKey = kQ;
        }
    }
    else
    {
        s_prevQKey = kQ;
    }

    return 0;
}

/* ------------------------------------------------------------------ */
/* GL State Save / Restore Drawing Helpers                            */
/* ------------------------------------------------------------------ */

typedef struct
{
    GLint     prevFb, prevProg, prevVao, prevBuf, prevTex, prevUnit, prevAlign;
    GLint     prevSrcRgb, prevDstRgb, prevSrcA, prevDstA, prevEqRgb, prevEqA;
    GLboolean prevBlend, prevDepth, prevCull, prevScissor;
    float     vpW, vpH;
} s_QsGlSave;

static int qs_gl_begin(s_QsGlSave* sv)
{
    extern GLuint GR_ScreenFBO(void);
    GLint vp[4];

    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0)
        return 0;
    sv->vpW = (float)vp[2];
    sv->vpH = (float)vp[3];

    if (!s_glReady)
        qs_gl_init();
    if (s_glReady != 1)
        return 0;

    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sv->prevFb);
    glGetIntegerv(GL_CURRENT_PROGRAM, &sv->prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv->prevVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &sv->prevBuf);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &sv->prevUnit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &sv->prevTex);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &sv->prevAlign);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sv->prevSrcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &sv->prevDstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sv->prevSrcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &sv->prevDstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &sv->prevEqRgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &sv->prevEqA);
    sv->prevBlend   = glIsEnabled(GL_BLEND);
    sv->prevDepth   = glIsEnabled(GL_DEPTH_TEST);
    sv->prevCull    = glIsEnabled(GL_CULL_FACE);
    sv->prevScissor = glIsEnabled(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_FRAMEBUFFER, GR_ScreenFBO());
    qs_build_shared_textures();
    qs_ensure_baked_texts(vp[3]);

    glUseProgram(s_prog);
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glUniform1i(s_locTex, 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    return 1;
}

static void qs_gl_end(const s_QsGlSave* sv)
{
    extern unsigned int g_lastBoundTexture;

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)sv->prevFb);
    glUseProgram((GLuint)sv->prevProg);
    glBindVertexArray((GLuint)sv->prevVao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)sv->prevBuf);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)sv->prevTex);
    glActiveTexture((GLenum)sv->prevUnit);
    glPixelStorei(GL_UNPACK_ALIGNMENT, sv->prevAlign);
    glBlendFuncSeparate((GLenum)sv->prevSrcRgb, (GLenum)sv->prevDstRgb, (GLenum)sv->prevSrcA, (GLenum)sv->prevDstA);
    glBlendEquationSeparate((GLenum)sv->prevEqRgb, (GLenum)sv->prevEqA);
    if (!sv->prevBlend)  glDisable(GL_BLEND);      else glEnable(GL_BLEND);
    if (sv->prevDepth)   glEnable(GL_DEPTH_TEST);  else glDisable(GL_DEPTH_TEST);
    if (sv->prevCull)    glEnable(GL_CULL_FACE);   else glDisable(GL_CULL_FACE);
    if (sv->prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);

    g_lastBoundTexture = (unsigned int)-1;
}

/* ------------------------------------------------------------------ */
/* Bottom-Left Gameplay Quick Slots HUD                               */
/* ------------------------------------------------------------------ */

void Pc_QuickSlots_DrawHud(void)
{
    s_QsGlSave sv;
    int        pxScale;
    float      hudW, hudH, bx, by;

    if (!qs_gameplay_hud_visible())
        return;

    if (!qs_gl_begin(&sv))
        return;

    /* Integer PS1 pixel scale locked 1:1 with pc_health_hud.c so both HUDs share the same pixel density. */
    pxScale = (int)roundf((0.122f * sv.vpH) / 44.0f);
    if (pxScale < 1)
        pxScale = 1;

    hudW = (float)(QS_HUD_W * pxScale);
    hudH = (float)(QS_HUD_H * pxScale);
    bx   = floorf(0.026f * sv.vpH);
    by   = floorf(0.026f * sv.vpH);

    qs_render_hud_canvas();
    qs_draw_quad(s_texHudCanvas, sv.vpW, sv.vpH, bx, by + hudH, bx + hudW, by, 1.0f, 1.0f, 1.0f, 1.0f);

    qs_gl_end(&sv);
}

/* ------------------------------------------------------------------ */
/* Inventory Overlay: Star Pill + Centered 4-Slot Assignment Picker   */
/* ------------------------------------------------------------------ */

static void qs_draw_cursor(float vpW, float vpH)
{
    if (!s_texCursor)
    {
        unsigned char rgba[32 * 32 * 4];
        if (Pc_MouseCursor_SpriteRgba(rgba))
            s_texCursor = qs_upload_rgba(rgba, 32, 32, GL_NEAREST);
    }
    if (s_texCursor)
    {
        float cx, cy, cw, ch;
        if (Pc_MouseCursor_GlRect(vpW, vpH, &cx, &cy, &cw, &ch))
            qs_draw_quad(s_texCursor, vpW, vpH, cx, cy, cx + cw, cy - ch, 1.0f, 1.0f, 1.0f, 1.0f);
    }
}

void Pc_QuickSlots_DrawOverlay(void)
{
    extern int Pc_ConfirmDialog_IsOpen(void);
    s_QsGlSave sv;

    if (g_GameWork.gameState != GameState_InventoryScreen || g_SavegamePtr == NULL ||
        Pc_ConfirmDialog_IsOpen())
    {
        s_pkGeoValid = 0;
        return;
    }

    /* Centered native-style pixelated PS1 4-slot assignment picker */
    if (s_pickerOpen)
    {
        int   py, i;
        float px, pw, ph, hdrT, hdrB, sq, gap, rowW, startX, sockT, sockB, barT, barB;

        if (!qs_gl_begin(&sv))
            return;

        s_vpW = sv.vpW;
        s_vpH = sv.vpH;

        /* Dim veil over underlying inventory or weapons list */
        qs_draw_quad(s_texWhite, sv.vpW, sv.vpH, 0.0f, sv.vpH, sv.vpW, 0.0f, 0.0f, 0.0f, 0.0f, 0.62f);

        /* Integer PSX pixel scale matching ~240p crispness across 720p/1080p/1440p+ */
        py = (int)floorf(sv.vpH / 450.0f + 0.5f);
        if (py < 1) py = 1;
        while (py > 1 && ((float)(344 * py) > sv.vpW * 0.92f || (float)(166 * py) > sv.vpH * 0.88f))
            py--;
        px = (float)py;

        pw = 344.0f * px;
        ph = 166.0f * px;

        s_pkL = floorf((sv.vpW - pw) * 0.5f);
        s_pkR = s_pkL + pw;
        s_pkB = floorf((sv.vpH - ph) * 0.5f);
        s_pkT = s_pkB + ph;

        /* Pure black box + native SH1 #6060FF border & offset outer L-brackets */
        qs_draw_psx_frame(sv.vpW, sv.vpH, s_pkL, s_pkT, s_pkR, s_pkB, px);

        /* Native SH1 cyan-blue Gouraud header bar ("Command" / "Status" style) */
        hdrT = s_pkT - 10.0f * px;
        hdrB = hdrT  - 24.0f * px;
        qs_draw_quad(s_texPsxBar, sv.vpW, sv.vpH,
                     s_pkL + 8.0f * px, hdrT, s_pkR - 8.0f * px, hdrB,
                     0.0f, 0.58f, 0.88f, 0.96f);

        /* Small pixelated target item icon + FONT16 title inside header bar */
        {
            int    tIdx  = qs_eligible_index(s_pickerItem);
            GLuint itTex = (tIdx >= 0 && s_texIconPix[tIdx]) ? s_texIconPix[tIdx] : (GLuint)Pc_QuickSlots_GetIconTex(s_pickerItem);
            float  icSz  = 20.0f * px;
            float  icL   = s_pkL + 12.0f * px;
            float  icT   = hdrT  - 2.0f * px;
            char   title[96];

            qs_draw_quad(itTex, sv.vpW, sv.vpH, icL, icT, icL + icSz, icT - icSz, 1.0f, 1.0f, 1.0f, 1.0f);
            snprintf(title, sizeof(title), "Quick Slot - %s", Pc_InvItemDisplayName(s_pickerItem));
            if (s_texFont16)
            {
                qs_draw_psx_text(title, sv.vpW, sv.vpH,
                                 icL + icSz + 6.0f * px, hdrT - 4.0f * px,
                                 px, px, 0.96f, 0.96f, 0.96f, 1.0f);
            }
            else if (s_texPickerTitle.tex)
            {
                float ty = hdrT - (24.0f * px - (float)s_texPickerTitle.h) * 0.5f;
                qs_draw_text_shadow(&s_texPickerTitle, sv.vpW, sv.vpH,
                                    icL + icSz + 6.0f * px, ty, 1.0f, 0.96f, 0.96f, 0.96f, 1.0f);
            }
        }

        /* Crisp pixel X close button (with generous hit rectangle) */
        {
            float clSz = 11.0f * px;
            float clR  = s_pkR - 14.0f * px;
            float clL  = clR - clSz;
            float clT  = hdrT - 6.0f * px;
            float clB  = clT - clSz;
            s_pkCloseL = clL - 3.0f * px;
            s_pkCloseR = clR + 3.0f * px;
            s_pkCloseT = hdrT;
            s_pkCloseB = hdrB;
            qs_draw_quad(s_texClosePix ? s_texClosePix : s_texClose, sv.vpW, sv.vpH,
                         clL, clT, clR, clB,
                         s_pickerHoverClose ? 1.00f : 0.88f,
                         s_pickerHoverClose ? 0.36f : 0.88f,
                         s_pickerHoverClose ? 0.32f : 0.92f,
                         1.0f);
        }

        /* 4 horizontal pixel-snapped sockets */
        sq     = 68.0f * px;
        gap    = 12.0f * px;
        rowW   = (float)PC_QUICK_SLOTS_COUNT * sq + (float)(PC_QUICK_SLOTS_COUNT - 1) * gap;
        startX = s_pkL + floorf(((pw - rowW) * 0.5f) / px) * px;
        sockT  = hdrB - 14.0f * px;
        sockB  = sockT - sq;
        s_pkSlotT = sockT;
        s_pkSlotB = sockB;

        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        {
            float sl         = startX + (float)i * (sq + gap);
            float sr         = sl + sq;
            u8    item       = s_slots[i];
            int   elIdx      = qs_eligible_index(item);
            int   occupied   = (item != 0 && qs_find_save_slot(item) != NO_VALUE && elIdx >= 0);
            int   hov        = (s_pickerHoverSlot == i);
            int   isCurItem  = (item == s_pickerItem);
            float brThick    = (hov || isCurItem) ? (2.0f * px) : (1.0f * px);
            float brR        = hov ? 0.42f : (isCurItem ? 0.34f : 0.22f);
            float brG        = hov ? 0.44f : (isCurItem ? 0.36f : 0.24f);
            float brB        = hov ? 1.00f : (isCurItem ? 0.85f : 0.48f);

            s_pkSlotL[i] = sl;
            s_pkSlotR[i] = sr;

            /* Pure black socket background */
            qs_draw_quad(s_texWhite, sv.vpW, sv.vpH, sl, sockT, sr, sockB, 0.0f, 0.0f, 0.0f, 1.0f);

            if (hov)
            {
                qs_draw_quad(s_texPsxBar, sv.vpW, sv.vpH, sl, sockT, sr, sockB, 0.0f, 0.55f, 0.20f, 0.45f);
            }
            else if (isCurItem)
            {
                qs_draw_quad(s_texPsxBar, sv.vpW, sv.vpH, sl, sockT, sr, sockB, 0.0f, 0.45f, 0.72f, 0.32f);
            }

            /* Pixel-snapped socket border */
            qs_draw_quad(s_texWhite, sv.vpW, sv.vpH, sl, sockT, sr, sockT - brThick, brR, brG, brB, 1.0f);
            qs_draw_quad(s_texWhite, sv.vpW, sv.vpH, sl, sockB + brThick, sr, sockB, brR, brG, brB, 1.0f);
            qs_draw_quad(s_texWhite, sv.vpW, sv.vpH, sl, sockT, sl + brThick, sockB, brR, brG, brB, 1.0f);
            qs_draw_quad(s_texWhite, sv.vpW, sv.vpH, sr - brThick, sockT, sr, sockB, brR, brG, brB, 1.0f);

            if (hov)
            {
                qs_draw_brackets(sv.vpW, sv.vpH, sl + 3.0f * px, sockT - 3.0f * px,
                                 sr - 3.0f * px, sockB + 3.0f * px,
                                 8.0f * px, px, 0.12f, 0.92f, 0.38f, 0.95f);
            }

            /* 1:1 pixelated 48x48 PS1 item icon */
            if (occupied)
            {
                GLuint icTex = s_texIconPix[elIdx] ? s_texIconPix[elIdx] : (GLuint)Pc_QuickSlots_GetIconTex(item);
                float  icL   = sl + 10.0f * px;
                float  icR   = icL + (float)QS_PIX_ICON_SIZE * px;
                float  icT   = sockT - 10.0f * px;
                float  icB   = icT - (float)QS_PIX_ICON_SIZE * px;
                qs_draw_quad(icTex, sv.vpW, sv.vpH, icL, icT, icR, icB, 1.0f, 1.0f, 1.0f, 1.0f);
            }

            /* Bottom-left key numeral (1..4) */
            {
                char nbuf[4];
                float nr = hov ? 0.80f : (occupied ? 0.92f : 0.50f);
                float ng = hov ? 1.00f : (occupied ? 0.92f : 0.50f);
                float nb = hov ? 0.84f : (occupied ? 0.92f : 0.56f);
                snprintf(nbuf, sizeof(nbuf), "%d", i + 1);
                if (s_texFont16)
                {
                    qs_draw_psx_text(nbuf, sv.vpW, sv.vpH,
                                     sl + 5.0f * px, sockB + 20.0f * px,
                                     px, px, nr, ng, nb, 1.0f);
                }
                else if (s_texDigitsMd[i + 1].tex)
                {
                    qs_draw_text_shadow(&s_texDigitsMd[i + 1], sv.vpW, sv.vpH,
                                        sl + 5.0f * px, sockB + 5.0f * px + (float)s_texDigitsMd[i + 1].h,
                                        1.0f, nr, ng, nb, 1.0f);
                }
            }

            /* Top-right ammo / quantity counter */
            if (occupied)
            {
                int hasCount = 0, emptyWarn = 0;
                int qty = qs_item_display_count(item, &hasCount, &emptyWarn);
                if (hasCount)
                {
                    char  qbuf[16];
                    float cr = 0.94f;
                    float cg = emptyWarn ? 0.24f : 0.94f;
                    float cb = emptyWarn ? 0.22f : 0.94f;
                    snprintf(qbuf, sizeof(qbuf), "%d", qty);
                    if (s_texFont16)
                    {
                        float qw = qs_measure_psx_text(qbuf, px);
                        qs_draw_psx_text(qbuf, sv.vpW, sv.vpH,
                                         sr - 5.0f * px - qw, sockT - 4.0f * px,
                                         px, px, cr, cg, cb, 1.0f);
                    }
                    else
                    {
                        qs_draw_number(qty, 0, sv.vpW, sv.vpH, sr - 5.0f * px, sockT - 4.0f * px, cr, cg, cb, 1.0f);
                    }
                }
            }
        }

        /* Emerald hovered-slot status bar (matches SH1 Command selection highlight) */
        barT = sockB - 14.0f * px;
        barB = barT  - 22.0f * px;
        qs_draw_quad(s_texPsxBar, sv.vpW, sv.vpH,
                     s_pkL + 14.0f * px, barT, s_pkR - 14.0f * px, barB,
                     0.0f, 0.75f, 0.25f, 0.92f);

        {
            int  h      = (s_pickerHoverSlot >= 0 && s_pickerHoverSlot < PC_QUICK_SLOTS_COUNT) ? s_pickerHoverSlot : 0;
            u8   slItem = s_slots[h];
            int  slOcc  = (slItem != 0 && qs_find_save_slot(slItem) != NO_VALUE);
            char status[128];

            if (slOcc && slItem == s_pickerItem)
                snprintf(status, sizeof(status), "Slot %d: %s [Remove]", h + 1, Pc_InvItemDisplayName(slItem));
            else if (slOcc)
                snprintf(status, sizeof(status), "Slot %d: %s [Replace]", h + 1, Pc_InvItemDisplayName(slItem));
            else
                snprintf(status, sizeof(status), "Slot %d: Empty [Assign]", h + 1);

            if (s_texFont16)
            {
                float sw = qs_measure_psx_text(status, px);
                float sx = s_pkL + floorf(((pw - sw) * 0.5f) / px) * px;
                qs_draw_psx_text(status, sv.vpW, sv.vpH, sx, barT - 3.0f * px,
                                 px, px, 0.96f, 0.96f, 0.96f, 1.0f);
            }
            else
            {
                const s_QsTex* nt = (slOcc && s_texSlotName[h].tex) ? &s_texSlotName[h] : &s_texEmptyLbl;
                if (nt->tex)
                {
                    float sx = s_pkL + (pw - (float)nt->w) * 0.5f;
                    float sy = barT - (22.0f * px - (float)nt->h) * 0.5f;
                    qs_draw_text_shadow(nt, sv.vpW, sv.vpH, sx, sy, 1.0f, 0.96f, 0.96f, 0.96f, 1.0f);
                }
            }
        }

        s_pkGeoValid = 1;
        qs_draw_cursor(sv.vpW, sv.vpH);
        qs_gl_end(&sv);
        return;
    }

    s_pkGeoValid = 0;
}
