/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * pc_weapons_popup.c - Diegetic Silent Hill 1 clickable Weapons selector popup.
 * Replaces the old "Option" slot in the Inventory action bar with "Weapons",
 * opening an Alchemilla CRT / feathered-fog popup listing every owned weapon,
 * equipped status, ammo, and King's Field 4-style Quick Slot 1-4 stars.
 */

#include "game.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/item_screens.h"
#include "bodyprog/player.h"
#include "bodyprog/sound/sound_system.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <PsyX/common/glad.h>
#include <PsyX/PsyX_backend.h>

#include "stb_truetype.h"

#include "pc_mouse_cursor.h"
#include "pc_quick_slots.h"
#include "pc_weapons_popup.h"
#include "sh_log.h"

#define WP_PI      3.14159265358979323846f
#define WP_MAX_ROWS 11

static const u8 s_weaponOrder[WP_MAX_ROWS] = {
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
};

typedef struct
{
    u8   itemId;
    s32  saveSlot;
    int  isEquipped;
    int  quickSlot;
    char name[48];
    char meta[32];
} s_WpRow;

typedef struct
{
    GLuint tex;
    int    w;
    int    h;
} s_WpTex;

/* Popup runtime state */
static int     s_open        = 0;
static Uint32  s_openMs      = 0;
static int     s_selRow      = 0;
static int     s_hoverStar   = 0;
static int     s_hoverClose  = 0;
static Uint32  s_escClosedMs = 0;

static s_WpRow s_rows[WP_MAX_ROWS];
static int     s_rowCount    = 0;

/* Layout hitboxes published from Draw for Update */
static float s_vpW = 1920.0f, s_vpH = 1080.0f;
static float s_panL, s_panR, s_panT, s_panB;
static float s_closeL, s_closeR, s_closeT, s_closeB;
static float s_rowL[WP_MAX_ROWS], s_rowR[WP_MAX_ROWS], s_rowT[WP_MAX_ROWS], s_rowB[WP_MAX_ROWS];
static float s_starL[WP_MAX_ROWS], s_starR[WP_MAX_ROWS];
static int   s_geoValid = 0;

/* Input edge trackers */
static int s_prevUp    = 0;
static int s_prevDown  = 0;
static int s_prevEnter = 0;
static int s_prevEsc   = 0;
static int s_prevQ     = 0;
static int s_prevNum[PC_QUICK_SLOTS_COUNT];

/* Font (preloaded on game loop) */
static stbtt_fontinfo s_font;
static unsigned char* s_fontData   = NULL;
static int            s_fontOk     = 0;
static int            s_fontsTried = 0;

/* Self-contained GL objects */
static GLuint s_prog      = 0;
static GLuint s_vao       = 0;
static GLuint s_vbo       = 0;
static GLint  s_locTex    = -1;
static GLint  s_locColor  = -1;
static int    s_glReady   = 0;
static GLuint s_texWhite  = 0;
static GLuint s_texSmoke  = 0;
static GLuint s_texGrad   = 0;
static GLuint s_texCursor = 0;

/* Text cache keyed to vpH + row contents */
static int     s_bakedVpH = 0;
static s_WpTex s_texTitle;
static s_WpTex s_texEquipped;
static s_WpTex s_texEmpty;
static s_WpTex s_texHint;
static s_WpTex s_texCount[PC_QUICK_SLOTS_COUNT + 1]; /* "0/4".."4/4" */
static s_WpTex s_texSlotNum[PC_QUICK_SLOTS_COUNT];  /* "1".."4" */
static s_WpTex s_texRowName[WP_MAX_ROWS];
static s_WpTex s_texRowMeta[WP_MAX_ROWS];
static u8      s_cachedNameId[WP_MAX_ROWS];
static char    s_cachedMetaStr[WP_MAX_ROWS][32];

/* ------------------------------------------------------------------ */
/* Helpers & Data Refresh                                             */
/* ------------------------------------------------------------------ */

static float wp_clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float wp_smoothstep(float e0, float e1, float x)
{
    float t = wp_clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static s32 wp_find_item_slot(u8 itemId)
{
    s32 i, limit;
    if (g_SavegamePtr == NULL)
        return NO_VALUE;
    limit = g_SavegamePtr->inventorySlotCount;
    if (limit > INV_ITEM_COUNT_MAX)
        limit = INV_ITEM_COUNT_MAX;
    for (i = 0; i < limit; i++)
    {
        if (g_SavegamePtr->items[i].id_0 == itemId)
            return i;
    }
    return NO_VALUE;
}

static void wp_refresh_rows(int focusEquipped)
{
    int i;
    int prevItem = (s_selRow >= 0 && s_selRow < s_rowCount) ? (int)s_rows[s_selRow].itemId : 0;

    s_rowCount = 0;
    if (g_SavegamePtr == NULL)
        return;

    for (i = 0; i < WP_MAX_ROWS; i++)
    {
        u8  id   = s_weaponOrder[i];
        s32 slot = wp_find_item_slot(id);
        s_WpRow* row;

        if (slot == NO_VALUE)
            continue;

        row             = &s_rows[s_rowCount++];
        row->itemId     = id;
        row->saveSlot   = slot;
        row->isEquipped = (g_SavegamePtr->equippedWeapon == id) ? 1 : 0;
        row->quickSlot  = Pc_QuickSlots_Find(id);
        snprintf(row->name, sizeof(row->name), "%s", Pc_InvItemDisplayName(id));

        if (INV_ITEM_GROUP(id) == InvItemGroup_GunWeapons && id != InvItemId_HyperBlaster)
        {
            s32 ammoSlot = wp_find_item_slot(INV_WEAPON_AMMO_ID(id));
            int mag      = (int)g_SavegamePtr->items[slot].count_1;
            int reserve  = (ammoSlot != NO_VALUE) ? (int)g_SavegamePtr->items[ammoSlot].count_1 : 0;
            snprintf(row->meta, sizeof(row->meta), "%d / %d", mag, reserve);
        }
        else if (id == InvItemId_HyperBlaster)
        {
            snprintf(row->meta, sizeof(row->meta), "%s",
                     (Inventory_HyperBlasterFunctionalTest() > 0) ? "Ready" : "Locked");
        }
        else
        {
            snprintf(row->meta, sizeof(row->meta), "Melee");
        }
    }

    if (s_rowCount == 0)
    {
        s_selRow = 0;
        return;
    }

    if (focusEquipped)
    {
        for (i = 0; i < s_rowCount; i++)
        {
            if (s_rows[i].isEquipped)
            {
                s_selRow = i;
                return;
            }
        }
    }
    else if (prevItem > 0)
    {
        for (i = 0; i < s_rowCount; i++)
        {
            if ((int)s_rows[i].itemId == prevItem)
            {
                s_selRow = i;
                return;
            }
        }
    }

    if (s_selRow < 0 || s_selRow >= s_rowCount)
        s_selRow = 0;
}

/* ------------------------------------------------------------------ */
/* Fonts & GL Resources                                               */
/* ------------------------------------------------------------------ */

static unsigned char* wp_read_file(const char* path)
{
    FILE*          f = fopen(path, "rb");
    long           n;
    unsigned char* buf;

    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return NULL; }
    buf = (unsigned char*)malloc((size_t)n);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n)
    {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    return buf;
}

void Pc_WeaponsPopup_Preload(void)
{
    static const char* paths[] = {
        "C:/Windows/Fonts/georgia.ttf",
        "C:/Windows/Fonts/times.ttf",
        "C:/Windows/Fonts/pala.ttf",
        "gamedata/font/Oswald-Regular.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
    };
    int i;

    if (s_fontsTried)
        return;
    s_fontsTried = 1;

    for (i = 0; i < (int)(sizeof(paths) / sizeof(paths[0])); i++)
    {
        unsigned char* data = wp_read_file(paths[i]);
        if (!data)
            continue;
        if (stbtt_InitFont(&s_font, data, stbtt_GetFontOffsetForIndex(data, 0)))
        {
            s_fontData = data;
            s_fontOk   = 1;
            SH_DBG("[WEAPONS_POPUP] font: %s", paths[i]);
            return;
        }
        free(data);
    }
}

static GLuint wp_make_shader(GLenum type, const char* src, const char* what)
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
        SH_DBG("[WEAPONS_POPUP] %s shader failed: %s", what, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static GLuint wp_upload_rgba(const unsigned char* rgba, int w, int h, GLint filterMode)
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

static void wp_gl_init(void)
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
    vs = wp_make_shader(GL_VERTEX_SHADER, vs_src, "vertex");
    fs = wp_make_shader(GL_FRAGMENT_SHADER, fs_src, "fragment");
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

static void wp_build_textures(void)
{
    if (!s_texWhite)
    {
        const unsigned char one[4] = { 255, 255, 255, 255 };
        s_texWhite = wp_upload_rgba(one, 1, 1, GL_NEAREST);
    }

    if (!s_texSmoke)
    {
        unsigned char* buf = (unsigned char*)malloc(128u * 64u * 4u);
        if (buf)
        {
            int x, y;
            for (y = 0; y < 64; y++)
            {
                float ny = (((float)y + 0.5f) / 64.0f) * 2.0f - 1.0f;
                for (x = 0; x < 128; x++)
                {
                    float nx   = (((float)x + 0.5f) / 128.0f) * 2.0f - 1.0f;
                    float dist = sqrtf(nx * nx * 0.92f + ny * ny * 1.08f);
                    float a    = 1.0f - wp_smoothstep(0.18f, 1.02f, dist);
                    int   idx  = (y * 128 + x) * 4;
                    buf[idx + 0] = 255;
                    buf[idx + 1] = 255;
                    buf[idx + 2] = 255;
                    buf[idx + 3] = (unsigned char)(255.0f * a * a + 0.5f);
                }
            }
            s_texSmoke = wp_upload_rgba(buf, 128, 64, GL_LINEAR);
            free(buf);
        }
    }

    if (!s_texGrad)
    {
        unsigned char* buf = (unsigned char*)malloc(128u * 64u * 4u);
        if (buf)
        {
            int x, y;
            for (y = 0; y < 64; y++)
            {
                float v    = ((float)y + 0.5f) / 64.0f;
                float vert = powf(sinf(WP_PI * v), 1.65f);
                float scan = (y & 1) ? 0.84f : 1.0f;
                for (x = 0; x < 128; x++)
                {
                    float u     = ((float)x + 0.5f) / 128.0f;
                    float horiz = wp_smoothstep(0.0f, 0.14f, u) * wp_smoothstep(0.0f, 0.14f, 1.0f - u);
                    int   idx   = (y * 128 + x) * 4;
                    buf[idx + 0] = 255;
                    buf[idx + 1] = 255;
                    buf[idx + 2] = 255;
                    buf[idx + 3] = (unsigned char)(255.0f * vert * horiz * scan + 0.5f);
                }
            }
            s_texGrad = wp_upload_rgba(buf, 128, 64, GL_LINEAR);
            free(buf);
        }
    }
}

static s_WpTex wp_bake_text(const char* text, float px)
{
    s_WpTex        res = { 0, 0, 0 };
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

    res.tex = wp_upload_rgba(rgba, W, H, GL_LINEAR);
    res.w   = W;
    res.h   = H;
    free(cov);
    free(rgba);
    free(scratch);
    return res;
}

static void wp_del_tex(s_WpTex* t)
{
    if (t->tex)
    {
        glDeleteTextures(1, &t->tex);
        t->tex = 0;
    }
    t->w = 0;
    t->h = 0;
}

static void wp_ensure_baked_texts(int vpH)
{
    float titlePx, namePx, metaPx, hintPx;
    int   i;

    if (!s_fontOk)
        return;

    titlePx = fmaxf(15.0f, 0.024f * (float)vpH);
    namePx  = fmaxf(13.0f, 0.020f * (float)vpH);
    metaPx  = fmaxf(11.0f, 0.0165f * (float)vpH);
    hintPx  = fmaxf(10.0f, 0.015f * (float)vpH);

    if (s_bakedVpH != vpH)
    {
        wp_del_tex(&s_texTitle);
        wp_del_tex(&s_texEquipped);
        wp_del_tex(&s_texEmpty);
        wp_del_tex(&s_texHint);

        s_texTitle    = wp_bake_text("Weapons", titlePx);
        s_texEquipped = wp_bake_text("Equipped", metaPx);
        s_texEmpty    = wp_bake_text("No weapons carried", namePx);
        s_texHint     = wp_bake_text("Click weapon to equip  -  Star or 1-4: Quick Slot  -  Esc / Right-click: Close", hintPx);

        for (i = 0; i <= PC_QUICK_SLOTS_COUNT; i++)
        {
            char buf[8];
            wp_del_tex(&s_texCount[i]);
            snprintf(buf, sizeof(buf), "%d/4", i);
            s_texCount[i] = wp_bake_text(buf, metaPx);
        }
        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        {
            char buf[4];
            wp_del_tex(&s_texSlotNum[i]);
            snprintf(buf, sizeof(buf), "%d", i + 1);
            s_texSlotNum[i] = wp_bake_text(buf, metaPx);
        }
        for (i = 0; i < WP_MAX_ROWS; i++)
        {
            wp_del_tex(&s_texRowName[i]);
            wp_del_tex(&s_texRowMeta[i]);
            s_cachedNameId[i]     = 0;
            s_cachedMetaStr[i][0] = '\0';
        }
        s_bakedVpH = vpH;
    }

    for (i = 0; i < s_rowCount && i < WP_MAX_ROWS; i++)
    {
        const s_WpRow* row = &s_rows[i];
        if (s_cachedNameId[i] != row->itemId)
        {
            wp_del_tex(&s_texRowName[i]);
            s_texRowName[i]   = wp_bake_text(row->name, namePx);
            s_cachedNameId[i] = row->itemId;
        }
        if (strcmp(s_cachedMetaStr[i], row->meta) != 0)
        {
            wp_del_tex(&s_texRowMeta[i]);
            s_texRowMeta[i] = wp_bake_text(row->meta, metaPx);
            snprintf(s_cachedMetaStr[i], sizeof(s_cachedMetaStr[i]), "%s", row->meta);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Open / Close / Update                                              */
/* ------------------------------------------------------------------ */

int Pc_WeaponsPopup_IsOpen(void)
{
    return s_open;
}

int Pc_WeaponsPopup_ConsumedEscape(void)
{
    return (s_escClosedMs != 0 && (SDL_GetTicks() - s_escClosedMs) < 120u) ? 1 : 0;
}

void Pc_WeaponsPopup_Open(void)
{
    const Uint8* ks = SDL_GetKeyboardState(NULL);

    s_open        = 1;
    s_openMs      = SDL_GetTicks();
    s_hoverStar   = 0;
    s_hoverClose  = 0;
    s_geoValid    = 0;
    s_escClosedMs = 0;

    wp_refresh_rows(1);
    Pc_MouseCursor_ConsumeClicks();
    if (g_Controller0 != NULL)
        g_Controller0->clickedBtnFlags = 0;

    if (ks)
    {
        int i;
        static const int s_numSc[PC_QUICK_SLOTS_COUNT] = {
            SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4
        };
        s_prevUp    = ks[SDL_SCANCODE_UP]     || ks[SDL_SCANCODE_W];
        s_prevDown  = ks[SDL_SCANCODE_DOWN]   || ks[SDL_SCANCODE_S];
        s_prevEnter = ks[SDL_SCANCODE_RETURN] || ks[SDL_SCANCODE_SPACE];
        s_prevEsc   = ks[SDL_SCANCODE_ESCAPE] || ks[SDL_SCANCODE_BACKSPACE];
        s_prevQ     = ks[SDL_SCANCODE_Q];
        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
            s_prevNum[i] = ks[s_numSc[i]];
    }
}

void Pc_WeaponsPopup_Close(void)
{
    s_open     = 0;
    s_geoValid = 0;
}

static void wp_close_modal(int fromEsc)
{
    s_open     = 0;
    s_geoValid = 0;
    if (fromEsc)
        s_escClosedMs = SDL_GetTicks();
    Pc_MouseCursor_ConsumeClicks();
    if (g_Controller0 != NULL)
        g_Controller0->clickedBtnFlags = 0;
}

void Pc_WeaponsPopup_Update(void)
{
    static const int s_numSc[PC_QUICK_SLOTS_COUNT] = {
        SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4
    };
    const Uint8*              ks;
    const s_ControllerConfig* cc;
    u32 mouseBits, clicked, pulsed;
    int kUp, kDown, kEnter, kEsc, kQ;
    int eUp, eDown, eEnter, eEsc, eQ;
    int eNum[PC_QUICK_SLOTS_COUNT];
    int i, settle;

    if (!s_open)
        return;

    wp_refresh_rows(0);

    if (Pc_QuickSlots_IsPickerOpen())
    {
        Pc_QuickSlots_UpdateInventory();
        return;
    }

    ks        = SDL_GetKeyboardState(NULL);
    cc        = &g_GameWorkPtr->config.controllerConfig;
    mouseBits = Pc_MouseCursor_BoundPadBits();
    clicked   = (g_Controller0 != NULL) ? (g_Controller0->clickedBtnFlags & ~mouseBits) : 0u;
    pulsed    = (g_Controller0 != NULL) ? (g_Controller0->pulsedBtnFlags  & ~mouseBits) : 0u;

    kUp    = ks ? (ks[SDL_SCANCODE_UP]     || ks[SDL_SCANCODE_W]) : 0;
    kDown  = ks ? (ks[SDL_SCANCODE_DOWN]   || ks[SDL_SCANCODE_S]) : 0;
    kEnter = ks ? (ks[SDL_SCANCODE_RETURN] || ks[SDL_SCANCODE_SPACE]) : 0;
    kEsc   = ks ? (ks[SDL_SCANCODE_ESCAPE] || ks[SDL_SCANCODE_BACKSPACE]) : 0;
    kQ     = ks ? ks[SDL_SCANCODE_Q] : 0;

    eUp    = (kUp    && !s_prevUp)    || ((pulsed  & (ControllerFlag_DpadUp   | ControllerFlag_LStickUp))   != 0);
    eDown  = (kDown  && !s_prevDown)  || ((pulsed  & (ControllerFlag_DpadDown | ControllerFlag_LStickDown)) != 0);
    eEnter = (kEnter && !s_prevEnter) || ((clicked & (cc->enter | cc->action)) != 0);
    eEsc   = (kEsc   && !s_prevEsc)   || ((clicked & cc->cancel) != 0);
    eQ     = (kQ     && !s_prevQ)     || ((clicked & cc->view) != 0);

    for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
    {
        int down = ks ? ks[s_numSc[i]] : 0;
        eNum[i]      = (down && !s_prevNum[i]);
        s_prevNum[i] = down;
    }

    s_prevUp    = kUp;
    s_prevDown  = kDown;
    s_prevEnter = kEnter;
    s_prevEsc   = kEsc;
    s_prevQ     = kQ;

    settle = (SDL_GetTicks() - s_openMs) < 90u;
    if (settle || Pc_QuickSlots_ConsumedEscape())
    {
        Pc_MouseCursor_ConsumeClicks();
        return;
    }

    if (Pc_MouseCursor_RightClicked() || eEsc)
    {
        Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
        wp_close_modal(kEsc);
        return;
    }

    if (s_rowCount > 1)
    {
        if (eUp)
        {
            s_selRow = (s_selRow + s_rowCount - 1) % s_rowCount;
            s_hoverStar = 0;
            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
        }
        else if (eDown)
        {
            s_selRow = (s_selRow + 1) % s_rowCount;
            s_hoverStar = 0;
            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
        }
    }

    /* Quick-slot assignment keys 1..4 & Star toggle (Q / Triangle) */
    if (s_rowCount > 0 && s_selRow >= 0 && s_selRow < s_rowCount)
    {
        u8 curId = s_rows[s_selRow].itemId;
        for (i = 0; i < PC_QUICK_SLOTS_COUNT; i++)
        {
            if (eNum[i])
            {
                Pc_QuickSlots_Set(i, curId);
                Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                return;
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
            return;
        }
    }

    /* Mouse wheel navigation */
    {
        int wheel = Pc_MouseCursor_WheelStep();
        if (wheel != 0 && s_rowCount > 1)
        {
            s_selRow = (wheel > 0) ? ((s_selRow + s_rowCount - 1) % s_rowCount)
                                   : ((s_selRow + 1) % s_rowCount);
            s_hoverStar = 0;
            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
        }
    }

    /* Mouse hover / click hit-testing */
    if (s_geoValid)
    {
        float mx, my;
        int   mMoved = Pc_MouseCursor_Moved();
        int   mClick = Pc_MouseCursor_LeftClicked();

        if ((mMoved || mClick) && Pc_MouseCursor_ViewportPos(&mx, &my))
        {
            float mpx = mx * s_vpW;
            float mpy = (1.0f - my) * s_vpH;
            int   inPanel = (mpx >= s_panL && mpx <= s_panR && mpy <= s_panT && mpy >= s_panB);

            s_hoverClose = (mpx >= s_closeL && mpx <= s_closeR &&
                            mpy <= s_closeT && mpy >= s_closeB) ? 1 : 0;

            if (mClick && (!inPanel || s_hoverClose))
            {
                Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                wp_close_modal(0);
                return;
            }

            if (mMoved)
                s_hoverStar = 0;

            for (i = 0; i < s_rowCount; i++)
            {
                if (mpx >= s_rowL[i] && mpx <= s_rowR[i] &&
                    mpy <= s_rowT[i] && mpy >= s_rowB[i])
                {
                    int overStar = (mpx >= s_starL[i] && mpx <= s_starR[i]);
                    if (mMoved)
                    {
                        if (s_selRow != i)
                        {
                            s_selRow = i;
                            Sd_PlaySfx(Sfx_MenuMove, 0, 64);
                        }
                        s_hoverStar = overStar ? 1 : 0;
                    }
                    if (mClick)
                    {
                        s_selRow    = i;
                        s_hoverStar = overStar ? 1 : 0;
                        Pc_MouseCursor_ConsumeClicks();
                        if (overStar)
                        {
                            u8 id = s_rows[i].itemId;
                            if (Pc_QuickSlots_Find(id) >= 0)
                            {
                                Pc_QuickSlots_Remove(id);
                                Sd_PlaySfx(Sfx_MenuCancel, 0, 64);
                            }
                            else
                            {
                                Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                                Pc_QuickSlots_OpenPicker(id);
                            }
                            return;
                        }
                        else
                        {
                            Pc_Inventory_EquipWeaponSlot(s_rows[i].isEquipped ? NO_VALUE : s_rows[i].saveSlot);
                            Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
                            wp_close_modal(0);
                            return;
                        }
                    }
                    break;
                }
            }
        }
    }

    if (eEnter && s_rowCount > 0 && s_selRow >= 0 && s_selRow < s_rowCount)
    {
        Pc_Inventory_EquipWeaponSlot(s_rows[s_selRow].isEquipped ? NO_VALUE : s_rows[s_selRow].saveSlot);
        Sd_PlaySfx(Sfx_MenuConfirm, 0, 64);
        wp_close_modal(0);
    }
}

/* ------------------------------------------------------------------ */
/* Draw                                                               */
/* ------------------------------------------------------------------ */

static void wp_draw_quad(GLuint tex, float vpW, float vpH,
                         float x0, float yTop, float x1, float yBot,
                         float r, float g, float b, float a)
{
    float nx0 = -1.0f + 2.0f * (x0 / vpW);
    float nx1 = -1.0f + 2.0f * (x1 / vpW);
    float ny0 = -1.0f + 2.0f * (yTop / vpH);
    float ny1 = -1.0f + 2.0f * (yBot / vpH);
    float v[6][4];

    if (!tex || a <= 0.001f || x1 <= x0 || yTop <= yBot)
        return;

    v[0][0] = nx0; v[0][1] = ny0; v[0][2] = 0.0f; v[0][3] = 0.0f;
    v[1][0] = nx0; v[1][1] = ny1; v[1][2] = 0.0f; v[1][3] = 1.0f;
    v[2][0] = nx1; v[2][1] = ny0; v[2][2] = 1.0f; v[2][3] = 0.0f;
    v[3][0] = nx1; v[3][1] = ny0; v[3][2] = 1.0f; v[3][3] = 0.0f;
    v[4][0] = nx0; v[4][1] = ny1; v[4][2] = 0.0f; v[4][3] = 1.0f;
    v[5][0] = nx1; v[5][1] = ny1; v[5][2] = 1.0f; v[5][3] = 1.0f;

    glUniform4f(s_locColor, r, g, b, a);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(v), v);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

static void wp_draw_text_shadow(const s_WpTex* t, float vpW, float vpH,
                                float x, float yTop, float shOfs,
                                float r, float g, float b, float a)
{
    if (!t || !t->tex || a <= 0.001f)
        return;
    wp_draw_quad(t->tex, vpW, vpH, x + shOfs, yTop - shOfs,
                 x + (float)t->w + shOfs, yTop - (float)t->h - shOfs,
                 0.0f, 0.0f, 0.0f, 0.88f * a);
    wp_draw_quad(t->tex, vpW, vpH, x, yTop, x + (float)t->w, yTop - (float)t->h, r, g, b, a);
}

static void wp_draw_brackets(float vpW, float vpH, float l, float t, float r, float b,
                             float arm, float thick, float cr, float cg, float cb, float a)
{
    if (!s_texWhite || a <= 0.001f)
        return;
    wp_draw_quad(s_texWhite, vpW, vpH, l, t, l + arm, t - thick, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, l, t, l + thick, t - arm, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, r - arm, t, r, t - thick, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, r - thick, t, r, t - arm, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, l, b + thick, l + arm, b, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, l, b + arm, l + thick, b, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, r - arm, b + thick, r, b, cr, cg, cb, a);
    wp_draw_quad(s_texWhite, vpW, vpH, r - thick, b + arm, r, b, cr, cg, cb, a);
}

void Pc_WeaponsPopup_Draw(void)
{
    extern GLuint       GR_ScreenFBO(void);
    extern unsigned int g_lastBoundTexture;

    GLint     vp[4];
    GLint     prevFb = 0, prevProg = 0, prevVao = 0, prevBuf = 0, prevTex = 0, prevUnit = GL_TEXTURE0, prevAlign = 4;
    GLint     prevSrcRgb = GL_ONE, prevDstRgb = GL_ZERO, prevSrcA = GL_ONE, prevDstA = GL_ZERO;
    GLint     prevEqRgb = GL_FUNC_ADD, prevEqA = GL_FUNC_ADD;
    GLboolean prevBlend, prevDepth, prevCull, prevScissor;

    float vpW, vpH, pw, ph, pad, hdrH, rowH, rowGap, hintH, listT, closeSz;
    int   visRows, i, qsCount;

    if (!s_open || g_GameWork.gameState != GameState_InventoryScreen || g_SavegamePtr == NULL)
    {
        s_geoValid = 0;
        return;
    }

    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0)
        return;
    vpW = (float)vp[2];
    vpH = (float)vp[3];

    if (!s_glReady)
        wp_gl_init();
    if (s_glReady != 1)
        return;

    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFb);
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
    prevBlend   = glIsEnabled(GL_BLEND);
    prevDepth   = glIsEnabled(GL_DEPTH_TEST);
    prevCull    = glIsEnabled(GL_CULL_FACE);
    prevScissor = glIsEnabled(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_FRAMEBUFFER, GR_ScreenFBO());

    wp_refresh_rows(0);
    wp_build_textures();
    wp_ensure_baked_texts(vp[3]);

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

    s_vpW = vpW;
    s_vpH = vpH;

    /* Subtle dark veil over the Inventory background */
    wp_draw_quad(s_texWhite, vpW, vpH, 0.0f, vpH, vpW, 0.0f, 0.01f, 0.01f, 0.015f, 0.56f);

    visRows = (s_rowCount > 0) ? s_rowCount : 1;
    pad     = 0.020f * vpH;
    hdrH    = 0.046f * vpH;
    rowH    = 0.044f * vpH;
    rowGap  = 0.005f * vpH;
    hintH   = 0.032f * vpH;

    pw = fminf(0.88f * vpW, 0.62f * vpH);
    if (pw < 340.0f && vpW > 380.0f)
        pw = 340.0f;
    ph = pad * 1.4f + hdrH + 0.014f * vpH + (float)visRows * rowH +
         (float)(visRows - 1) * rowGap + 0.012f * vpH + hintH;

    s_panL = (vpW - pw) * 0.5f;
    s_panR = s_panL + pw;
    s_panB = (vpH - ph) * 0.5f;
    s_panT = s_panB + ph;

    /* Feathered ambient mist + obsidian panel body */
    wp_draw_quad(s_texSmoke, vpW, vpH,
                 s_panL - pw * 0.10f, s_panT + ph * 0.14f,
                 s_panR + pw * 0.10f, s_panB - ph * 0.14f,
                 0.01f, 0.012f, 0.018f, 0.88f);
    wp_draw_quad(s_texWhite, vpW, vpH, s_panL, s_panT, s_panR, s_panB, 0.028f, 0.030f, 0.038f, 0.88f);

    /* Feathered perimeter hairlines + whisper-thin SH1 cobalt-blue corner hairlines */
    wp_draw_quad(s_texGrad, vpW, vpH, s_panL, s_panT, s_panR, s_panT - 1.0f, 0.42f, 0.50f, 0.62f, 0.28f);
    wp_draw_quad(s_texGrad, vpW, vpH, s_panL, s_panB + 1.0f, s_panR, s_panB, 0.42f, 0.50f, 0.62f, 0.28f);
    wp_draw_brackets(vpW, vpH, s_panL, s_panT, s_panR, s_panB,
                     0.022f * vpH, fmaxf(1.0f, 0.0014f * vpH), 0.56f, 0.66f, 0.96f, 0.78f);

    /* Classic SH1 steel-blue CRT scanline header bar */
    wp_draw_quad(s_texGrad, vpW, vpH,
                 s_panL + pad * 0.35f, s_panT - pad * 0.3f,
                 s_panR - pad * 0.35f, s_panT - pad * 0.3f - hdrH,
                 0.04f, 0.34f, 0.66f, 0.88f);

    if (s_texTitle.tex)
    {
        float ty = s_panT - pad * 0.3f - (hdrH - (float)s_texTitle.h) * 0.5f;
        wp_draw_text_shadow(&s_texTitle, vpW, vpH, s_panL + pad * 1.1f, ty, 1.5f,
                            0.94f, 0.92f, 0.86f, 1.0f);
    }

    /* Unboxed X close button */
    closeSz  = hdrH * 0.52f;
    s_closeR = s_panR - pad * 0.9f;
    s_closeL = s_closeR - closeSz;
    s_closeT = s_panT - pad * 0.3f - (hdrH - closeSz) * 0.5f;
    s_closeB = s_closeT - closeSz;
    wp_draw_quad((GLuint)Pc_QuickSlots_GetCloseTex(), vpW, vpH,
                 s_closeL, s_closeT, s_closeR, s_closeB,
                 s_hoverClose ? 0.96f : 0.78f,
                 s_hoverClose ? 0.52f : 0.74f,
                 s_hoverClose ? 0.44f : 0.68f,
                 s_hoverClose ? 1.0f  : 0.84f);

    /* Quick-slot counter ("N/4") with etched star in header (KF4 marginalia style) */
    qsCount = Pc_QuickSlots_Count();
    if (qsCount < 0) qsCount = 0;
    if (qsCount > PC_QUICK_SLOTS_COUNT) qsCount = PC_QUICK_SLOTS_COUNT;
    {
        float starSz = hdrH * 0.42f;
        const s_WpTex* ct = &s_texCount[qsCount];
        float rightAnchor = s_closeL - 0.018f * vpH;
        if (ct->tex)
        {
            float cx = rightAnchor - (float)ct->w;
            float cy = s_panT - pad * 0.3f - (hdrH - (float)ct->h) * 0.5f;
            float sx = cx - starSz - 0.006f * vpH;
            float st = s_panT - pad * 0.3f - (hdrH - starSz) * 0.5f;
            wp_draw_text_shadow(ct, vpW, vpH, cx, cy, 1.2f, 0.90f, 0.86f, 0.74f, 0.95f);
            wp_draw_quad((GLuint)Pc_QuickSlots_GetStarTex(qsCount >= PC_QUICK_SLOTS_COUNT),
                         vpW, vpH, sx, st, sx + starSz, st - starSz,
                         0.90f, 0.84f, 0.62f, 0.95f);
        }
    }

    listT = s_panT - pad * 0.3f - hdrH - 0.014f * vpH;

    if (s_rowCount == 0)
    {
        if (s_texEmpty.tex)
        {
            float ex = s_panL + (pw - (float)s_texEmpty.w) * 0.5f;
            float ey = listT - (rowH - (float)s_texEmpty.h) * 0.5f;
            wp_draw_text_shadow(&s_texEmpty, vpW, vpH, ex, ey, 1.2f, 0.72f, 0.69f, 0.62f, 0.95f);
        }
    }
    else
    {
        for (i = 0; i < s_rowCount && i < WP_MAX_ROWS; i++)
        {
            const s_WpRow* row = &s_rows[i];
            float rl = s_panL + pad * 0.85f;
            float rr = s_panR - pad * 0.85f;
            float rt = listT - (float)i * (rowH + rowGap);
            float rb = rt - rowH;
            int   sel = (s_selRow == i);
            float icSz = rowH * 0.88f;
            float starColW = rowH * 1.15f;
            float icL = rl + 0.008f * vpH;
            float icT = rb + (rowH + icSz) * 0.5f;

            s_rowL[i]  = rl;
            s_rowR[i]  = rr;
            s_rowT[i]  = rt;
            s_rowB[i]  = rb;
            s_starL[i] = rr - starColW;
            s_starR[i] = rr;

            /* Subtle recessed row backing */
            wp_draw_quad(s_texWhite, vpW, vpH, rl, rt, rr, rb,
                         0.028f, 0.030f, 0.038f, sel ? 0.68f : 0.42f);

            /* Classic SH1 steel-blue CRT highlight band when hovered/selected */
            if (sel && !s_hoverStar)
            {
                wp_draw_quad(s_texGrad, vpW, vpH, rl, rt, rr - starColW, rb,
                             0.02f, 0.46f, 0.78f, 0.62f);
            }
            else if (row->isEquipped)
            {
                wp_draw_quad(s_texGrad, vpW, vpH, rl, rt, rr - starColW, rb,
                             0.04f, 0.24f, 0.44f, 0.38f);
            }

            if (sel)
            {
                wp_draw_brackets(vpW, vpH, rl, rt, rr, rb,
                                 0.010f * vpH, fmaxf(1.0f, 0.0014f * vpH),
                                 0.56f, 0.66f, 1.00f, 0.88f);
            }

            /* Genuine 3D in-game weapon render (.TMD + TIM00/TIM07) */
            {
                GLuint icTex = (GLuint)Pc_QuickSlots_GetIconTex(row->itemId);
                wp_draw_quad(icTex, vpW, vpH, icL, icT, icL + icSz, icT - icSz,
                             1.0f, 1.0f, 1.0f, sel ? 1.0f : 0.90f);
            }

            /* Weapon name */
            if (s_texRowName[i].tex)
            {
                float nx = icL + icSz + 0.012f * vpH;
                float ny = rb + (rowH + (float)s_texRowName[i].h) * 0.5f;
                wp_draw_text_shadow(&s_texRowName[i], vpW, vpH, nx, ny, 1.3f,
                                    sel ? 0.98f : 0.90f,
                                    sel ? 0.96f : 0.87f,
                                    sel ? 0.90f : 0.80f, 1.0f);
            }

            /* Right metadata: Equipped badge + ammo / type */
            {
                float rightX = s_starL[i] - 0.016f * vpH;
                if (s_texRowMeta[i].tex)
                {
                    float mx = rightX - (float)s_texRowMeta[i].w;
                    float my = rb + (rowH + (float)s_texRowMeta[i].h) * 0.5f;
                    wp_draw_text_shadow(&s_texRowMeta[i], vpW, vpH, mx, my, 1.1f,
                                        0.76f, 0.74f, 0.68f, 0.95f);
                    rightX = mx - 0.018f * vpH;
                }
                if (row->isEquipped && s_texEquipped.tex)
                {
                    float eqx = rightX - (float)s_texEquipped.w;
                    float eqy = rb + (rowH + (float)s_texEquipped.h) * 0.5f;
                    wp_draw_text_shadow(&s_texEquipped, vpW, vpH, eqx, eqy, 1.2f,
                                        0.68f, 0.88f, 1.00f, 1.0f);
                }
            }

            /* Rightmost King's Field 4-style etched Star column (+ slot numeral) */
            {
                int   starred = (row->quickSlot >= 0);
                int   starHov = (sel && s_hoverStar);
                float stSz    = rowH * 0.50f;
                float stX     = rr - stSz - 0.010f * vpH;
                float stTop   = rb + (rowH + stSz) * 0.5f;
                GLuint stTex  = (GLuint)Pc_QuickSlots_GetStarTex(starred);

                if (starHov)
                {
                    wp_draw_quad(s_texGrad, vpW, vpH, s_starL[i], rt, s_starR[i], rb,
                                 0.06f, 0.42f, 0.72f, 0.48f);
                }

                wp_draw_quad(stTex, vpW, vpH, stX, stTop, stX + stSz, stTop - stSz,
                             starred ? 0.90f : (starHov ? 0.84f : 0.64f),
                             starred ? 0.84f : (starHov ? 0.88f : 0.62f),
                             starred ? 0.62f : (starHov ? 0.96f : 0.58f),
                             (starred || starHov) ? 0.98f : 0.65f);

                if (starred && row->quickSlot < PC_QUICK_SLOTS_COUNT && s_texSlotNum[row->quickSlot].tex)
                {
                    const s_WpTex* nt = &s_texSlotNum[row->quickSlot];
                    float nx = stX - (float)nt->w - 0.005f * vpH;
                    float ny = rb + (rowH + (float)nt->h) * 0.5f;
                    wp_draw_text_shadow(nt, vpW, vpH, nx, ny, 1.1f, 0.90f, 0.84f, 0.62f, 1.0f);
                }
            }
        }
    }

    /* Footer hint */
    if (s_texHint.tex)
    {
        float hx = s_panL + (pw - (float)s_texHint.w) * 0.5f;
        float hy = s_panB + 0.012f * vpH + (float)s_texHint.h;
        wp_draw_text_shadow(&s_texHint, vpW, vpH, hx, hy, 1.0f, 0.70f, 0.67f, 0.61f, 0.90f);
    }

    s_geoValid = 1;

    /* Draw cursor on top unless the 4-slot picker sits above us and owns the top cursor */
    if (!Pc_QuickSlots_IsPickerOpen())
    {
        if (!s_texCursor)
        {
            unsigned char rgba[32 * 32 * 4];
            if (Pc_MouseCursor_SpriteRgba(rgba))
                s_texCursor = wp_upload_rgba(rgba, 32, 32, GL_NEAREST);
        }
        if (s_texCursor)
        {
            float cx, cy, cw, ch;
            if (Pc_MouseCursor_GlRect(vpW, vpH, &cx, &cy, &cw, &ch))
                wp_draw_quad(s_texCursor, vpW, vpH, cx, cy, cx + cw, cy - ch, 1.0f, 1.0f, 1.0f, 1.0f);
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFb);
    glUseProgram((GLuint)prevProg);
    glBindVertexArray((GLuint)prevVao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prevBuf);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    glActiveTexture((GLenum)prevUnit);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    glBlendFuncSeparate((GLenum)prevSrcRgb, (GLenum)prevDstRgb, (GLenum)prevSrcA, (GLenum)prevDstA);
    glBlendEquationSeparate((GLenum)prevEqRgb, (GLenum)prevEqA);
    if (!prevBlend)  glDisable(GL_BLEND);      else glEnable(GL_BLEND);
    if (prevDepth)   glEnable(GL_DEPTH_TEST);  else glDisable(GL_DEPTH_TEST);
    if (prevCull)    glEnable(GL_CULL_FACE);   else glDisable(GL_CULL_FACE);
    if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);

    g_lastBoundTexture = (unsigned int)-1;
}
