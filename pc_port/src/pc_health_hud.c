/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * pc_health_hud.c - diegetic Silent Hill 1 HUD overlays:
 *   1) Top-right Alchemilla Hospital CRT ECG / Status vital-signs indicator
 *      (feathered fog, CRT scanline phosphor glow, live sweeping PQRST beat,
 *      classic serif "Good" / "Medium" / "Bad", fade in -> 2s linger -> fade out).
 *   2) Lower-center enemy grab / pin "Wiggle Out" escape struggle meter driven
 *      by player_control.c telemetry (keyboard wiggle, mouse click, stick spin).
 *
 * Self-contained GL overlay with full state save/restore; fonts preload on the
 * game loop via Pc_HealthHud_Preload() so GL draw never touches disk I/O.
 */

#include "game.h"
#include "bodyprog/bodyprog.h"
#include "bodyprog/player.h"
#include "bodyprog/screen/screen_fade.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <PsyX/common/glad.h>
#include <PsyX/PsyX_backend.h>

#include "stb_truetype.h"

#include "bodyprog/text/text_draw.h"
#include "font_region.h"
#include "pc_config.h"
#include "pc_health_hud.h"
#include "sh_log.h"

extern void GR_ReadVRAM(unsigned short* dst, int x, int y, int dst_w, int dst_h);

#define HH_PI            3.14159265358979323846f
#define HH_FADE_IN_SEC   0.25f
#define HH_LINGER_SEC    2.00f
#define HH_FADE_OUT_SEC  0.60f
#define HH_FLASH_SEC     0.32f
#define HH_DELTA_THRESH  Q12(0.5f)

#define HH_MON_W         92
#define HH_MON_H         42
#define HH_ECG_X0        8
#define HH_ECG_COLS      76
#define HH_ECG_Y_TOP     5
#define HH_ECG_Y_BOT     21

#define HH_GRAB_W        132
#define HH_GRAB_H        48

#define GRAB_FADE_IN     0.12f
#define GRAB_FADE_OUT    0.22f

enum
{
    HH_TIER_GOOD = 0,
    HH_TIER_MEDIUM,
    HH_TIER_BAD,
    HH_TIER_COUNT
};

enum
{
    HH_IDLE = 0,
    HH_FADE_IN,
    HH_LINGER,
    HH_FADE_OUT
};

typedef struct
{
    const char* label;
    float       glowR, glowG, glowB;
    float       traceR, traceG, traceB;
    float       bpmHz;
} s_HealthTierInfo;

/* Thresholds mirror src/bodyprog/items/item_screens_3.c (39 and 0x41 = 65). */
static const s_HealthTierInfo s_tiers[HH_TIER_COUNT] = {
    /* GOOD   (hp >= 65) */ { "Good",   0.10f, 0.56f, 0.22f,  0.48f, 0.94f, 0.54f,  1.10f },
    /* MEDIUM (39..64)   */ { "Medium", 0.74f, 0.54f, 0.08f,  0.98f, 0.84f, 0.34f,  1.72f },
    /* BAD    (hp < 39)  */ { "Bad",    0.68f, 0.06f, 0.06f,  0.98f, 0.28f, 0.24f,  2.60f },
};

/* Health monitor state */
static int    s_phase       = HH_IDLE;
static int    s_tier        = HH_TIER_GOOD;
static int    s_hasBaseline = 0;
static int    s_drawVisible = 0;
static s32    s_prevHealth  = 0;
static float  s_alpha       = 0.0f;
static float  s_lingerRem   = 0.0f;
static float  s_flash       = 0.0f;
static float  s_ecgSweep    = 0.0f;
static float  s_ecgClock    = 0.0f;
static Uint32 s_lastTickMs  = 0;
static int    s_tickInited  = 0;

/* Grab struggle state */
static float s_grabAlpha    = 0.0f;
static float s_grabDispProg = 0.0f;
static float s_grabFlash    = 0.0f;
static float s_grabShake    = 0.0f;
static float s_grabCueClock = 0.0f;
static int   s_grabDir      = 1;
static int   s_grabLastSeq  = 0;
static int   s_grabGamepad  = 0;
static int   s_grabVisible  = 0;

/* Fallback TTF fonts (only used if PSX VRAM FONT16 has not been uploaded yet). */
enum
{
    HH_FONT_SERIF = 0,
    HH_FONT_PROMPT,
    HH_FONT_COUNT
};

static stbtt_fontinfo s_font[HH_FONT_COUNT];
static unsigned char* s_fontData[HH_FONT_COUNT];
static int            s_fontOk[HH_FONT_COUNT];
static int            s_fontsTried = 0;

/* Self-contained GL state */
static GLuint s_prog     = 0;
static GLuint s_vao      = 0;
static GLuint s_vbo      = 0;
static GLint  s_locTex   = -1;
static GLint  s_locColor = -1;
static int    s_glReady  = 0;

static GLuint s_texMonitor = 0;
static GLuint s_texGrab    = 0;

/* ------------------------------------------------------------------ */
/* Helpers & state tracking                                           */
/* ------------------------------------------------------------------ */

static float hh_clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float hh_smoothstep(float edge0, float edge1, float x)
{
    float t = hh_clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static int hh_tier_from_health(s32 health)
{
    int hp = FP_FROM(health, Q12_SHIFT);
    if (hp < 39)
        return HH_TIER_BAD;
    if (hp < 65)
        return HH_TIER_MEDIUM;
    return HH_TIER_GOOD;
}

static unsigned char* hh_read_file(const char* path)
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

static void hh_load_font(int idx, const char* const* paths, int pathCount)
{
    int i;
    for (i = 0; i < pathCount; i++)
    {
        unsigned char* data = hh_read_file(paths[i]);
        if (!data)
            continue;
        /* stbtt keeps pointers into this buffer for process lifetime. */
        if (stbtt_InitFont(&s_font[idx], data, stbtt_GetFontOffsetForIndex(data, 0)))
        {
            s_fontData[idx] = data;
            s_fontOk[idx]   = 1;
            SH_DBG("[HEALTH_HUD] font %d: %s", idx, paths[i]);
            return;
        }
        free(data);
    }
    SH_DBG("[HEALTH_HUD] font %d: no usable TTF found - text disabled", idx);
}

void Pc_HealthHud_Preload(void)
{
    static const char* serifPaths[] = {
        "C:/Windows/Fonts/georgia.ttf",
        "C:/Windows/Fonts/times.ttf",
        "C:/Windows/Fonts/pala.ttf",
        "gamedata/font/Oswald-Regular.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
    };
    static const char* promptPaths[] = {
        "C:/Windows/Fonts/georgia.ttf",
        "C:/Windows/Fonts/times.ttf",
        "gamedata/font/BarlowSemiCondensed-Regular.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
    };

    if (s_fontsTried)
        return;
    s_fontsTried = 1;
    hh_load_font(HH_FONT_SERIF,  serifPaths,  (int)(sizeof(serifPaths) / sizeof(serifPaths[0])));
    hh_load_font(HH_FONT_PROMPT, promptPaths, (int)(sizeof(promptPaths) / sizeof(promptPaths[0])));
}

void Pc_HealthHud_Update(void)
{
    extern int   g_PsxCutsceneActive;
    extern int   g_PsxPresentLastFrame;
    extern int   g_PcQuickOptionsActive;
    extern int   Pc_ScriptOwnsScene(void);
    extern int   Pc_DebugMenu_IsOpen(void);
    extern int   Pc_ConfirmDialog_IsOpen(void);
    extern int   Pc_BindPanel_IsOpen(void);
    extern int   Pc_WeaponsPopup_IsOpen(void);
    extern int   Pc_QuickSlots_IsPickerOpen(void);

    extern int   g_PcGrabActive;
    extern float g_PcGrabProgress;
    extern int   g_PcGrabPulseSeq;
    extern int   g_PcGrabUsingGamepad;

    Uint32 now = SDL_GetTicks();
    float  dt  = 0.0f;

    if (!s_tickInited)
    {
        s_lastTickMs = now;
        s_tickInited = 1;
    }
    else
    {
        dt = (float)(now - s_lastTickMs) * 0.001f;
        s_lastTickMs = now;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.05f) dt = 0.05f;
    }

    /* Hard reset outside active save/run (title, boot, demos, game over). */
    if (g_GameWork.gameState != GameState_InGame ||
        g_SavegamePtr == NULL ||
        (g_SysWork.sysFlags & SysFlag_DemoActive) ||
        g_SysWork.sysState == SysState_GameOver)
    {
        s_phase        = HH_IDLE;
        s_alpha        = 0.0f;
        s_lingerRem    = 0.0f;
        s_flash        = 0.0f;
        s_hasBaseline  = 0;
        s_drawVisible  = 0;
        s_grabAlpha    = 0.0f;
        s_grabDispProg = 0.0f;
        s_grabFlash    = 0.0f;
        s_grabShake    = 0.0f;
        s_grabVisible  = 0;
        return;
    }

    /* Temporary suppression while in menus, paper map, cutscenes, fades, or PC panels.
     * Preserve health baseline so healing inside Inventory triggers upon return. */
    if (g_SysWork.sysState != SysState_Gameplay ||
        g_PsxCutsceneActive ||
        g_PsxPresentLastFrame ||
        Pc_ScriptOwnsScene() ||
        (g_Screen_FadeStatus & 0x7) != ScreenFadeState_None ||
        g_PcQuickOptionsActive ||
        Pc_DebugMenu_IsOpen() ||
        Pc_ConfirmDialog_IsOpen() ||
        Pc_BindPanel_IsOpen() ||
        Pc_WeaponsPopup_IsOpen() ||
        Pc_QuickSlots_IsPickerOpen())
    {
        s_drawVisible = 0;
        s_grabVisible = 0;
        return;
    }

    /* 1. Health transition tracking */
    {
        s32 curHealth = g_SysWork.playerWork.player.health;
        if (curHealth <= 0)
        {
            s_hasBaseline = 0;
            if (s_phase == HH_FADE_IN || s_phase == HH_LINGER)
                s_phase = HH_FADE_OUT;
        }
        else if (!s_hasBaseline)
        {
            s_prevHealth  = curHealth;
            s_tier        = hh_tier_from_health(curHealth);
            s_hasBaseline = 1;
        }
        else
        {
            s32 delta   = curHealth - s_prevHealth;
            int newTier = hh_tier_from_health(curHealth);

            if (delta <= -HH_DELTA_THRESH || delta >= HH_DELTA_THRESH || newTier != s_tier)
            {
                s_prevHealth = curHealth;
                s_tier       = newTier;
                s_flash      = 1.0f;

                if (s_phase == HH_IDLE || s_phase == HH_FADE_OUT)
                    s_phase = HH_FADE_IN;
                else if (s_phase == HH_LINGER)
                    s_lingerRem = HH_LINGER_SEC;
            }
        }
    }

    switch (s_phase)
    {
        case HH_FADE_IN:
            s_alpha += dt / HH_FADE_IN_SEC;
            if (s_alpha >= 1.0f)
            {
                s_alpha     = 1.0f;
                s_phase     = HH_LINGER;
                s_lingerRem = HH_LINGER_SEC;
            }
            break;

        case HH_LINGER:
            s_lingerRem -= dt;
            if (s_lingerRem <= 0.0f)
            {
                s_lingerRem = 0.0f;
                s_phase     = HH_FADE_OUT;
            }
            break;

        case HH_FADE_OUT:
            s_alpha -= dt / HH_FADE_OUT_SEC;
            if (s_alpha <= 0.0f)
            {
                s_alpha = 0.0f;
                s_phase = HH_IDLE;
            }
            break;

        default:
            break;
    }

    if (s_flash > 0.0f)
    {
        s_flash -= dt / HH_FLASH_SEC;
        if (s_flash < 0.0f)
            s_flash = 0.0f;
    }

    if (s_phase != HH_IDLE)
    {
        s_ecgClock += dt;
        s_ecgSweep += dt * 0.42f;
        while (s_ecgSweep >= 1.0f)
            s_ecgSweep -= 1.0f;
    }
    s_drawVisible = (s_alpha > 0.001f);

    /* 2. Enemy grab / squeeze struggle tracking */
    if (g_PcGrabActive && g_SysWork.playerWork.player.health > Q12(0.0f))
    {
        float tgt = hh_clampf(g_PcGrabProgress, 0.0f, 1.0f);
        s_grabGamepad = g_PcGrabUsingGamepad;
        s_grabAlpha   = hh_clampf(s_grabAlpha + dt / GRAB_FADE_IN, 0.0f, 1.0f);
        s_grabDispProg += (tgt - s_grabDispProg) * hh_clampf(dt * 16.0f, 0.0f, 1.0f);
        if (s_grabDispProg < tgt && (tgt - s_grabDispProg) < 0.002f)
            s_grabDispProg = tgt;

        if (g_PcGrabPulseSeq != s_grabLastSeq)
        {
            s_grabLastSeq = g_PcGrabPulseSeq;
            s_grabDir     = -s_grabDir;
            s_grabShake   = 1.0f;
            s_grabFlash   = 1.0f;
        }
    }
    else
    {
        if (s_grabAlpha > 0.0f)
        {
            /* Let bar visibly hit full if just escaped before fading out. */
            if (g_PcGrabProgress >= 0.99f)
                s_grabDispProg = 1.0f;
            s_grabAlpha = hh_clampf(s_grabAlpha - dt / GRAB_FADE_OUT, 0.0f, 1.0f);
            if (s_grabAlpha <= 0.001f)
                s_grabDispProg = 0.0f;
        }
    }

    if (s_grabFlash > 0.0f)
    {
        s_grabFlash -= dt / 0.22f;
        if (s_grabFlash < 0.0f)
            s_grabFlash = 0.0f;
    }
    if (s_grabShake > 0.0f)
    {
        s_grabShake -= dt / 0.16f;
        if (s_grabShake < 0.0f)
            s_grabShake = 0.0f;
    }
    s_grabCueClock += dt;
    s_grabVisible   = (s_grabAlpha > 0.001f);
}

/* ------------------------------------------------------------------ */
/* OpenGL primitives, ECG synthesizer & texture baking                */
/* ------------------------------------------------------------------ */

static GLuint hh_make_shader(GLenum type, const char* src, const char* what)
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
        SH_DBG("[HEALTH_HUD] %s shader failed: %s", what, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static void hh_gl_init(void)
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
    vs = hh_make_shader(GL_VERTEX_SHADER, vs_src, "vertex");
    fs = hh_make_shader(GL_FRAGMENT_SHADER, fs_src, "fragment");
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
        char log[512];
        glGetProgramInfoLog(s_prog, (GLsizei)sizeof(log), NULL, log);
        SH_DBG("[HEALTH_HUD] link failed: %s", log);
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

static GLuint hh_upload_rgba_nearest(const unsigned char* rgba, int w, int h)
{
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return t;
}

static void hh_build_textures(void)
{
    if (!s_texMonitor)
    {
        unsigned char* zero = (unsigned char*)calloc((size_t)HH_MON_W * HH_MON_H, 4);
        if (zero)
        {
            s_texMonitor = hh_upload_rgba_nearest(zero, HH_MON_W, HH_MON_H);
            free(zero);
        }
    }

    if (!s_texGrab)
    {
        unsigned char* zero = (unsigned char*)calloc((size_t)HH_GRAB_W * HH_GRAB_H, 4);
        if (zero)
        {
            s_texGrab = hh_upload_rgba_nearest(zero, HH_GRAB_W, HH_GRAB_H);
            free(zero);
        }
    }
}

/* Standard PS1 4x4 ordered Bayer matrix in [-0.5 .. +0.4375]. */
static float hh_bayer(int x, int y)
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
static float hh_quant5(float c, float dither)
{
    float q = floorf(hh_clampf(c, 0.0f, 1.0f) * 31.0f + 0.5f + dither);
    return hh_clampf(q, 0.0f, 31.0f) / 31.0f;
}

static void hh_alpha_over(unsigned char* pix, float sr, float sg, float sb, float sa)
{
    float dr, dg, db, da, outA, invSa;

    if (sa <= 0.001f)
        return;

    sr = hh_clampf(sr, 0.0f, 1.0f);
    sg = hh_clampf(sg, 0.0f, 1.0f);
    sb = hh_clampf(sb, 0.0f, 1.0f);
    sa = hh_clampf(sa, 0.0f, 1.0f);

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

    pix[0] = (unsigned char)(hh_clampf((sr * sa + dr * da * invSa) / outA, 0.0f, 1.0f) * 255.0f + 0.5f);
    pix[1] = (unsigned char)(hh_clampf((sg * sa + dg * da * invSa) / outA, 0.0f, 1.0f) * 255.0f + 0.5f);
    pix[2] = (unsigned char)(hh_clampf((sb * sa + db * da * invSa) / outA, 0.0f, 1.0f) * 255.0f + 0.5f);
    pix[3] = (unsigned char)(hh_clampf(outA, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* Measure pixel width in SH1 native FONT16 (12x16) pixels. */
static int hh_measure_font16(const char* text)
{
    const s_FontLayout*  layout = g_FontLayout;
    const unsigned char* p      = (const unsigned char*)text;
    int                  totalW = 0;

    if (!layout || !text)
        return 0;

    while (*p)
    {
        unsigned int ch = *p++;
        if (ch == ' ' || ch == '_')
        {
            totalW += FONT_12X16_SPACE_SIZE;
            continue;
        }
        if (ch == '!')      ch = '\\';
        else if (ch == '&') ch = '^';

        {
            s_GlyphEmit emits[2];
            int         cnt = Font_MapChar(ch, emits);
            int         i;
            for (i = 0; i < cnt; i++)
                totalW += emits[i].advance;
        }
    }
    return totalW;
}

/* Blit crisp native PS1 SH1 FONT16 glyphs straight from VRAM onto an RGBA pixel canvas.
 * Preserves 0x0000 transparency while treating all non-zero CLUT entries (including 0x8000
 * opaque black drop shadows) as opaque, plus a 1-px shadow pass behind bright ink texels. */
static int hh_blit_font16(unsigned char* canvas, int cw, int ch,
                          int xStart, int yStart, const char* text,
                          float tintR, float tintG, float tintB, float alpha)
{
    const s_FontLayout*  layout      = g_FontLayout;
    const unsigned char* p           = (const unsigned char*)text;
    unsigned short       clut[16];
    int                  clutX, clutY, i, nonZero = 0;
    int                  penX        = xStart;
    int                  drawnPixels = 0;

    if (!layout || !canvas || !text || !text[0])
        return 0;

    clutX = (int)(layout->packedClut & 0x3Fu) << 4;
    clutY = (int)((layout->packedClut >> 6) & 0x1FFu);
    if (clutX < 0 || clutX + 16 > 1024 || clutY < 0 || clutY >= 512)
        return 0;

    GR_ReadVRAM(clut, clutX, clutY, 16, 1);
    for (i = 0; i < 16; i++)
    {
        if (clut[i] != 0)
        {
            nonZero = 1;
            break;
        }
    }
    if (!nonZero)
        return 0;

    while (*p)
    {
        unsigned int code = *p++;
        s_GlyphEmit  emits[2];
        int          emitCnt, e;

        if (code == ' ' || code == '_')
        {
            penX += FONT_12X16_SPACE_SIZE;
            continue;
        }
        if (code == '!')      code = '\\';
        else if (code == '&') code = '^';

        emitCnt = Font_MapChar(code, emits);
        for (e = 0; e < emitCnt; e++)
        {
            int            cell  = emits[e].cell;
            int            row   = cell / FONT_12X16_ATLAS_COLUMN_COUNT;
            int            col   = cell % FONT_12X16_ATLAS_COLUMN_COUNT;
            int            page  = layout->tpageBase + (row / layout->rowsPerPage);
            int            vTop  = layout->vBase + ((row % layout->rowsPerPage) * FONT_12X16_GLYPH_SIZE_Y);
            int            tpX   = (page & 0xF) * 64;
            int            tpY   = ((page >> 4) & 1) * 256;
            int            vramX = tpX + col * 3;
            int            vramY = tpY + vTop;
            unsigned short cellWords[3 * FONT_12X16_GLYPH_SIZE_Y];
            int            pass, gy, gx;

            if (vramX < 0 || vramX + 3 > 1024 || vramY < 0 || vramY + FONT_12X16_GLYPH_SIZE_Y > 512)
            {
                penX += emits[e].advance;
                continue;
            }

            GR_ReadVRAM(cellWords, vramX, vramY, 3, FONT_12X16_GLYPH_SIZE_Y);

            for (pass = 0; pass < 2; pass++)
            {
                for (gy = 0; gy < FONT_12X16_GLYPH_SIZE_Y; gy++)
                {
                    for (gx = 0; gx < FONT_12X16_GLYPH_SIZE_X; gx++)
                    {
                        unsigned int   nibble = (cellWords[gy * 3 + (gx >> 2)] >> ((gx & 3) * 4)) & 0xFu;
                        unsigned short c15    = clut[nibble];
                        int            r5, g5, b5;

                        if (c15 == 0x0000)
                            continue;

                        r5 = c15 & 31;
                        g5 = (c15 >> 5) & 31;
                        b5 = (c15 >> 10) & 31;

                        if (pass == 0)
                        {
                            int max5 = (r5 > g5) ? r5 : g5;
                            if (b5 > max5) max5 = b5;
                            if (max5 >= 12)
                            {
                                int dx = penX + gx + 1;
                                int dy = yStart + emits[e].dy + gy + 1;
                                if (dx >= 0 && dx < cw && dy >= 0 && dy < ch)
                                    hh_alpha_over(&canvas[(dy * cw + dx) * 4], 0.0f, 0.0f, 0.0f, 0.85f * alpha);
                            }
                        }
                        else
                        {
                            int dx = penX + gx;
                            int dy = yStart + emits[e].dy + gy;
                            if (dx >= 0 && dx < cw && dy >= 0 && dy < ch)
                            {
                                float fr = ((float)r5 / 31.0f) * tintR;
                                float fg = ((float)g5 / 31.0f) * tintG;
                                float fb = ((float)b5 / 31.0f) * tintB;
                                hh_alpha_over(&canvas[(dy * cw + dx) * 4], fr, fg, fb, alpha);
                                drawnPixels++;
                            }
                        }
                    }
                }
            }
            penX += emits[e].advance;
        }
    }

    return (drawnPixels > 0) ? 1 : 0;
}

static float hh_measure_text_fallback(int fontIdx, const char* text, float px)
{
    const char* p     = text;
    float       scale = stbtt_ScaleForPixelHeight(&s_font[fontIdx], px);
    float       w     = 0.0f;
    int         prev  = 0;

    while (*p)
    {
        int cp = (unsigned char)*p++;
        int adv, lsb;
        if (prev)
            w += stbtt_GetCodepointKernAdvance(&s_font[fontIdx], prev, cp) * scale;
        stbtt_GetCodepointHMetrics(&s_font[fontIdx], cp, &adv, &lsb);
        w += adv * scale;
        prev = cp;
    }
    return w;
}

/* Pixel-snapped bitmap fallback if PSX VRAM FONT16 has not been uploaded yet. */
static void hh_blit_text_fallback(unsigned char* canvas, int cw, int ch,
                                  int fontIdx, float px, int yStart, const char* text,
                                  float tintR, float tintG, float tintB, float alpha)
{
    const char*   p;
    float         scale, penX, baseY, measuredW;
    int           asc, desc, gap, pass, prev;
    unsigned char scratch[48 * 48];

    if (!s_fontOk[fontIdx] || !canvas || !text || !text[0])
        return;

    scale     = stbtt_ScaleForPixelHeight(&s_font[fontIdx], px);
    stbtt_GetFontVMetrics(&s_font[fontIdx], &asc, &desc, &gap);
    measuredW = hh_measure_text_fallback(fontIdx, text, px);
    baseY     = (float)yStart + (float)asc * scale;

    for (pass = 0; pass < 2; pass++)
    {
        penX = floorf(((float)cw - measuredW) * 0.5f);
        prev = 0;
        p    = text;

        while (*p)
        {
            int cp = (unsigned char)*p++;
            int gx0, gy0, gx1, gy1, gw, gh, adv, lsb, sx, sy;

            if (prev)
                penX += stbtt_GetCodepointKernAdvance(&s_font[fontIdx], prev, cp) * scale;
            stbtt_GetCodepointBitmapBoxSubpixel(&s_font[fontIdx], cp, scale, scale, 0.0f, 0.0f, &gx0, &gy0, &gx1, &gy1);
            gw = gx1 - gx0;
            gh = gy1 - gy0;
            if (gw > 0 && gh > 0 && gw <= 48 && gh <= 48)
            {
                memset(scratch, 0, (size_t)gw * gh);
                stbtt_MakeCodepointBitmapSubpixel(&s_font[fontIdx], scratch, gw, gh, gw, scale, scale, 0.0f, 0.0f, cp);
                for (sy = 0; sy < gh; sy++)
                {
                    int dy = (int)floorf(baseY + 0.5f) + gy0 + sy + ((pass == 0) ? 1 : 0);
                    if (dy < 0 || dy >= ch) continue;
                    for (sx = 0; sx < gw; sx++)
                    {
                        int dx = (int)floorf(penX + 0.5f) + gx0 + sx + ((pass == 0) ? 1 : 0);
                        if (dx < 0 || dx >= cw) continue;
                        if (scratch[sy * gw + sx] >= 96)
                        {
                            if (pass == 0)
                                hh_alpha_over(&canvas[(dy * cw + dx) * 4], 0.0f, 0.0f, 0.0f, 0.85f * alpha);
                            else
                                hh_alpha_over(&canvas[(dy * cw + dx) * 4], tintR, tintG, tintB, alpha);
                        }
                    }
                }
            }
            stbtt_GetCodepointHMetrics(&s_font[fontIdx], cp, &adv, &lsb);
            penX += adv * scale;
            prev  = cp;
        }
    }
}

/* Normalized [-1..+1] PQRST vital waveform at beat cycle fraction p in [0..1). */
static float hh_ecg_wave(float p, int tierIdx)
{
    float w = 0.0f;
    float pPhase = p - floorf(p);

    if (tierIdx == HH_TIER_GOOD)
    {
        float dP = (pPhase - 0.16f) / 0.042f;
        float dQ = (pPhase - 0.25f) / 0.015f;
        float dR = (pPhase - 0.28f) / 0.016f;
        float dS = (pPhase - 0.31f) / 0.017f;
        float dT = (pPhase - 0.46f) / 0.055f;
        w =  0.12f * expf(-dP * dP)
          -  0.14f * expf(-dQ * dQ)
          +  0.82f * expf(-dR * dR)
          -  0.32f * expf(-dS * dS)
          +  0.20f * expf(-dT * dT);
    }
    else if (tierIdx == HH_TIER_MEDIUM)
    {
        float dP = (pPhase - 0.14f) / 0.036f;
        float dQ = (pPhase - 0.22f) / 0.014f;
        float dR = (pPhase - 0.25f) / 0.015f;
        float dS = (pPhase - 0.28f) / 0.016f;
        float dT = (pPhase - 0.42f) / 0.045f;
        float dN = (pPhase - 0.62f) / 0.018f;
        w =  0.14f * expf(-dP * dP)
          -  0.18f * expf(-dQ * dQ)
          +  0.86f * expf(-dR * dR)
          -  0.38f * expf(-dS * dS)
          +  0.22f * expf(-dT * dT)
          +  0.22f * expf(-dN * dN)
          +  0.025f * sinf(pPhase * 31.4f);
    }
    else
    {
        float dR1 = (pPhase - 0.19f) / 0.015f;
        float dS1 = (pPhase - 0.22f) / 0.015f;
        float dR2 = (pPhase - 0.56f) / 0.017f;
        float dS2 = (pPhase - 0.59f) / 0.017f;
        w =  0.90f * expf(-dR1 * dR1)
          -  0.46f * expf(-dS1 * dS1)
          +  0.66f * expf(-dR2 * dR2)
          -  0.34f * expf(-dS2 * dS2)
          +  0.06f * sinf(pPhase * 43.9f)
          +  0.04f * cosf(pPhase * 71.1f);
    }
    return hh_clampf(w, -0.95f, 0.95f);
}

static void hh_render_health_canvas(int tierIdx, float sweepFrac, float clockSec, float flash)
{
    const s_HealthTierInfo* tier = &s_tiers[tierIdx];
    unsigned char           pixels[HH_MON_W * HH_MON_H * 4];
    int                     rowY[HH_ECG_COLS + 1];
    float                   bpm           = tier->bpmHz;
    float                   screenSpanSec = 2.38f;
    float                   boost         = 0.88f + 0.24f * flash;
    int                     headCol, i, x, y;

    if (!s_texMonitor)
        return;

    memset(pixels, 0, sizeof(pixels));

    /* 1. Bayer-dithered dark shadow mist behind the CRT monitor. */
    for (y = 0; y < HH_MON_H; y++)
    {
        float ny = (((float)y + 0.5f) / (float)HH_MON_H) * 2.0f - 1.0f;
        for (x = 0; x < HH_MON_W; x++)
        {
            float nx   = (((float)x + 0.5f) / (float)HH_MON_W) * 2.0f - 1.0f;
            float dist = sqrtf(nx * nx * 0.90f + ny * ny * 1.06f);
            float a    = 1.0f - hh_smoothstep(0.22f, 1.00f, dist);
            float d    = hh_bayer(x, y);
            float qA   = hh_clampf(floorf((a * a * 0.80f) * 6.0f + 0.5f + d) / 6.0f, 0.0f, 1.0f);

            if (qA > 0.01f)
                hh_alpha_over(&pixels[(y * HH_MON_W + x) * 4], 0.02f, 0.02f, 0.03f, qA);
        }
    }

    /* 2. Authentic SH1 Status phosphor gradient band + crisp CRT scanlines (15-bit dithered). */
    for (y = 4; y <= 38; y++)
    {
        float v    = ((float)(y - 4) + 0.5f) / 35.0f;
        float vert = powf(sinf(HH_PI * v), 1.55f);
        float scan = (y & 1) ? 0.54f : 1.0f;
        for (x = 4; x <= 87; x++)
        {
            float u     = ((float)(x - 4) + 0.5f) / 84.0f;
            float horiz = hh_smoothstep(0.0f, 0.20f, u) * hh_smoothstep(0.0f, 0.20f, 1.0f - u);
            float d     = hh_bayer(x, y);
            float gA    = hh_clampf(floorf((vert * horiz * 0.88f) * 10.0f + 0.5f + d) / 10.0f, 0.0f, 1.0f);

            if (gA > 0.01f)
            {
                float gr = hh_quant5(tier->glowR * boost * scan, d * 0.70f);
                float gg = hh_quant5(tier->glowG * boost * scan, d * 0.70f);
                float gb = hh_quant5(tier->glowB * boost * scan, d * 0.70f);
                hh_alpha_over(&pixels[(y * HH_MON_W + x) * 4], gr, gg, gb, gA);
            }
        }
    }

    /* 3. Crisp 1-px top/bottom framing hairlines tapered with Bayer dither. */
    for (x = 9; x <= 82; x++)
    {
        float u    = ((float)(x - 9) + 0.5f) / 74.0f;
        float edge = hh_smoothstep(0.0f, 0.22f, u) * hh_smoothstep(0.0f, 0.22f, 1.0f - u);
        float tr   = hh_quant5(tier->traceR, 0.0f);
        float tg   = hh_quant5(tier->traceG, 0.0f);
        float tb   = hh_quant5(tier->traceB, 0.0f);

        if (edge * 0.62f + hh_bayer(x, 4) * 0.35f > 0.25f)
            hh_alpha_over(&pixels[(4 * HH_MON_W + x) * 4], tr, tg, tb, 0.42f * edge + 0.14f);
        if (edge * 0.62f + hh_bayer(x, 38) * 0.35f > 0.25f)
            hh_alpha_over(&pixels[(38 * HH_MON_W + x) * 4], tr, tg, tb, 0.42f * edge + 0.14f);
    }

    /* 4. Crisp 1-px pixel-stepped Alchemilla CRT vital-signs ECG waveform. */
    for (i = 0; i <= HH_ECG_COLS; i++)
    {
        float u   = (float)i / (float)HH_ECG_COLS;
        float age = sweepFrac - u;
        float tSample, amp, fy;
        int   ry;

        if (age < 0.0f)
            age += 1.0f;
        tSample = clockSec - age * screenSpanSec;
        amp     = hh_ecg_wave(tSample * bpm, tierIdx);
        fy      = 14.5f - 8.5f * amp;
        ry      = (int)floorf(fy + 0.5f);
        if (ry < HH_ECG_Y_TOP) ry = HH_ECG_Y_TOP;
        if (ry > HH_ECG_Y_BOT) ry = HH_ECG_Y_BOT;
        rowY[i] = ry;
    }

    for (i = 0; i < HH_ECG_COLS; i++)
    {
        int   cx   = HH_ECG_X0 + i;
        float uCol = ((float)i + 0.5f) / (float)HH_ECG_COLS;
        float lag  = sweepFrac - uCol;
        float trail;
        int   yMin, yMax, cy;

        if (lag < 0.0f)
            lag += 1.0f;
        trail = (lag > 0.86f) ? 0.0f : powf(1.0f - (lag / 0.86f), 1.45f);
        if (trail <= 0.03f)
            continue;

        yMin = (rowY[i] < rowY[i + 1]) ? rowY[i] : rowY[i + 1];
        yMax = (rowY[i] > rowY[i + 1]) ? rowY[i] : rowY[i + 1];

        /* Subtle 1-px vertical phosphor neighbor bloom above/below crisp core. */
        if (yMin - 1 >= HH_ECG_Y_TOP)
        {
            float d = hh_bayer(cx, yMin - 1);
            float a = hh_clampf(0.32f * trail + d * 0.12f, 0.0f, 1.0f);
            hh_alpha_over(&pixels[((yMin - 1) * HH_MON_W + cx) * 4],
                          hh_quant5(tier->traceR, d), hh_quant5(tier->traceG, d), hh_quant5(tier->traceB, d), a);
        }
        if (yMax + 1 <= HH_ECG_Y_BOT)
        {
            float d = hh_bayer(cx, yMax + 1);
            float a = hh_clampf(0.32f * trail + d * 0.12f, 0.0f, 1.0f);
            hh_alpha_over(&pixels[((yMax + 1) * HH_MON_W + cx) * 4],
                          hh_quant5(tier->traceR, d), hh_quant5(tier->traceG, d), hh_quant5(tier->traceB, d), a);
        }

        for (cy = yMin; cy <= yMax; cy++)
        {
            float tr = hh_quant5(tier->traceR, 0.0f);
            float tg = hh_quant5(tier->traceG, 0.0f);
            float tb = hh_quant5(tier->traceB, 0.0f);
            hh_alpha_over(&pixels[(cy * HH_MON_W + cx) * 4], tr, tg, tb, hh_clampf(0.96f * trail, 0.0f, 1.0f));
        }
    }

    headCol = (int)(sweepFrac * (float)HH_ECG_COLS);
    if (headCol < 0) headCol = 0;
    if (headCol >= HH_ECG_COLS) headCol = HH_ECG_COLS - 1;
    {
        int hx = HH_ECG_X0 + headCol;
        int hy = rowY[headCol];
        int ox, oy;
        float hotR = 0.65f + 0.35f * tier->traceR;
        float hotG = 0.65f + 0.35f * tier->traceG;
        float hotB = 0.65f + 0.35f * tier->traceB;

        for (oy = -1; oy <= 1; oy++)
        {
            int py = hy + oy;
            if (py < HH_ECG_Y_TOP || py > HH_ECG_Y_BOT) continue;
            for (ox = -1; ox <= 1; ox++)
            {
                int px = hx + ox;
                if (px < HH_ECG_X0 || px >= HH_ECG_X0 + HH_ECG_COLS) continue;
                if (ox == 0 && oy == 0)
                    hh_alpha_over(&pixels[(py * HH_MON_W + px) * 4], hotR, hotG, hotB, 0.98f);
                else if (abs(ox) + abs(oy) == 1)
                    hh_alpha_over(&pixels[(py * HH_MON_W + px) * 4], hotR, hotG, hotB, 0.58f);
            }
        }
    }

    /* 5. Native SH1 FONT16 status label ("Good" / "Medium" / "Bad") centered below wave. */
    {
        int tw = hh_measure_font16(tier->label);
        int tx = (tw > 0) ? ((HH_MON_W - tw) / 2) : 0;
        if (!hh_blit_font16(pixels, HH_MON_W, HH_MON_H, tx, 22, tier->label, 0.95f, 0.92f, 0.85f, 1.0f))
        {
            hh_blit_text_fallback(pixels, HH_MON_W, HH_MON_H, HH_FONT_SERIF, 14.0f, 22,
                                  tier->label, 0.95f, 0.92f, 0.85f, 1.0f);
        }
    }

    glBindTexture(GL_TEXTURE_2D, s_texMonitor);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, HH_MON_W, HH_MON_H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

static void hh_render_grab_canvas(float prog, float flash, float cueClock, int gamepad)
{
    unsigned char pixels[HH_GRAB_W * HH_GRAB_H * 4];
    const char*   hint    = gamepad ? "Rotate Stick" : "A / D - Space";
    float         pulse   = 0.5f + 0.5f * sinf(cueClock * 5.2f);
    int           bandX0  = 12;
    int           bandX1  = 119;
    int           bandW   = bandX1 - bandX0 + 1; /* 108 */
    int           fillW   = (int)floorf((float)bandW * hh_clampf(prog, 0.0f, 1.0f) + 0.5f);
    int           x, y;

    if (!s_texGrab)
        return;

    memset(pixels, 0, sizeof(pixels));

    /* 1. Bayer-dithered dark panic mist. */
    for (y = 0; y < HH_GRAB_H; y++)
    {
        float ny = (((float)y + 0.5f) / (float)HH_GRAB_H) * 2.0f - 1.0f;
        for (x = 0; x < HH_GRAB_W; x++)
        {
            float nx   = (((float)x + 0.5f) / (float)HH_GRAB_W) * 2.0f - 1.0f;
            float dist = sqrtf(nx * nx * 0.92f + ny * ny * 1.06f);
            float a    = 1.0f - hh_smoothstep(0.20f, 1.00f, dist);
            float d    = hh_bayer(x, y);
            float qA   = hh_clampf(floorf((a * a * (0.76f + 0.12f * flash)) * 6.0f + 0.5f + d) / 6.0f, 0.0f, 1.0f);

            if (qA > 0.01f)
            {
                float mr = 0.04f + 0.14f * flash;
                hh_alpha_over(&pixels[(y * HH_GRAB_W + x) * 4], mr, 0.008f, 0.008f, qA);
            }
        }
    }

    /* 2. Framing hairlines around CRT struggle band. */
    for (x = bandX0; x <= bandX1; x++)
    {
        float u    = ((float)(x - bandX0) + 0.5f) / (float)bandW;
        float edge = hh_smoothstep(0.0f, 0.18f, u) * hh_smoothstep(0.0f, 0.18f, 1.0f - u);
        hh_alpha_over(&pixels[(20 * HH_GRAB_W + x) * 4], 0.72f, 0.42f, 0.36f, 0.45f * edge);
        hh_alpha_over(&pixels[(27 * HH_GRAB_W + x) * 4], 0.72f, 0.42f, 0.36f, 0.45f * edge);
    }

    /* 3. Background + filled CRT scanline struggle bar. */
    for (y = 21; y <= 26; y++)
    {
        float v    = ((float)(y - 21) + 0.5f) / 6.0f;
        float vert = 0.75f + 0.25f * sinf(HH_PI * v);
        float scan = (y & 1) ? 0.56f : 1.0f;

        for (x = bandX0; x <= bandX1; x++)
        {
            float d      = hh_bayer(x, y);
            int   filled = (fillW > 0 && (x - bandX0) < fillW);

            if (filled)
            {
                float fr = hh_quant5((0.76f + 0.22f * prog) * vert * scan, d * 0.65f);
                float fg = hh_quant5((0.14f + 0.68f * (prog * prog)) * vert * scan, d * 0.65f);
                float fb = hh_quant5((0.10f + 0.62f * (prog * prog * prog)) * vert * scan, d * 0.65f);
                hh_alpha_over(&pixels[(y * HH_GRAB_W + x) * 4], fr, fg, fb, 0.96f);
            }
            else
            {
                hh_alpha_over(&pixels[(y * HH_GRAB_W + x) * 4],
                              hh_quant5(0.24f * scan, d), hh_quant5(0.04f * scan, d), hh_quant5(0.04f * scan, d), 0.70f);
            }
        }
    }

    if (fillW > 0 && fillW <= bandW)
    {
        int tipX = bandX0 + fillW - 1;
        for (y = 20; y <= 27; y++)
            hh_alpha_over(&pixels[(y * HH_GRAB_W + tipX) * 4], 0.98f, 0.85f, 0.68f, 0.75f + 0.25f * flash);
    }

    /* 4. Native SH1 FONT16 "Break Free" & input hint. */
    {
        int tw = hh_measure_font16("Break Free");
        int tx = (tw > 0) ? ((HH_GRAB_W - tw) / 2) : 0;
        if (!hh_blit_font16(pixels, HH_GRAB_W, HH_GRAB_H, tx, 2, "Break Free", 0.94f, 0.89f, 0.80f, 0.88f + 0.12f * flash))
        {
            hh_blit_text_fallback(pixels, HH_GRAB_W, HH_GRAB_H, HH_FONT_SERIF, 14.0f, 2,
                                  "Break Free", 0.94f, 0.89f, 0.80f, 0.88f + 0.12f * flash);
        }
    }
    {
        int hw = hh_measure_font16(hint);
        int hx = (hw > 0) ? ((HH_GRAB_W - hw) / 2) : 0;
        float ha = 0.62f + 0.22f * pulse + 0.16f * flash;
        if (!hh_blit_font16(pixels, HH_GRAB_W, HH_GRAB_H, hx, 30, hint, 0.78f, 0.73f, 0.65f, ha))
        {
            hh_blit_text_fallback(pixels, HH_GRAB_W, HH_GRAB_H, HH_FONT_PROMPT, 11.5f, 31,
                                  hint, 0.78f, 0.73f, 0.65f, ha);
        }
    }

    glBindTexture(GL_TEXTURE_2D, s_texGrab);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, HH_GRAB_W, HH_GRAB_H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

static void hh_draw_quad(GLuint tex, float vpW, float vpH,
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

static void hh_draw_health_monitor(float vpW, float vpH)
{
    float visA, margin, topY, cardW, cardH, cardR, cardL, cardT, cardB;
    int   pxScale;

    {
        float a = hh_clampf(s_alpha, 0.0f, 1.0f);
        if (s_phase == HH_FADE_IN)
        {
            float inv = 1.0f - a;
            visA = 1.0f - inv * inv * inv;
        }
        else if (s_phase == HH_FADE_OUT)
        {
            visA = a * a * (3.0f - 2.0f * a);
        }
        else
        {
            visA = 1.0f;
        }
    }

    margin  = 0.042f * vpH;
    topY    = vpH - margin;

    /* Stack cleanly beneath minimap if user placed minimap in top-right corner. */
    if (g_PcConfig.minimap && g_PcConfig.minimapCorner == 1)
    {
        extern int Pc_Minimap_HasAreaMap(void);
        if (Pc_Minimap_HasAreaMap())
        {
            float mmScale = hh_clampf(g_PcConfig.minimapScale, MINIMAP_SCALE_MIN, MINIMAP_SCALE_MAX);
            float mmH     = (72.0f / 240.0f) * (mmScale / 100.0f) * vpH;
            topY -= mmH + 0.018f * vpH;
        }
    }

    pxScale = (int)roundf((0.122f * vpH) / (float)HH_MON_H);
    if (pxScale < 1) pxScale = 1;

    cardW = (float)(HH_MON_W * pxScale);
    cardH = (float)(HH_MON_H * pxScale);
    cardR = floorf(vpW - margin);
    cardL = cardR - cardW;
    cardT = floorf(topY);
    cardB = cardT - cardH;

    hh_render_health_canvas(s_tier, s_ecgSweep, s_ecgClock, s_flash);
    hh_draw_quad(s_texMonitor, vpW, vpH, cardL, cardT, cardR, cardB, 1.0f, 1.0f, 1.0f, visA);
}

static void hh_draw_grab_meter(float vpW, float vpH)
{
    float visA   = s_grabAlpha * s_grabAlpha * (3.0f - 2.0f * s_grabAlpha);
    float shakeX = sinf(s_grabShake * 3.5f * HH_PI) * (float)s_grabDir * s_grabShake * (0.0055f * vpH);
    int   pxScale;
    float cardW, cardH, cardL, cardR, cardT, cardB, cy;

    pxScale = (int)roundf((0.122f * vpH) / (float)HH_MON_H);
    if (pxScale < 1) pxScale = 1;

    cardW = (float)(HH_GRAB_W * pxScale);
    cardH = (float)(HH_GRAB_H * pxScale);
    cy    = floorf(0.185f * vpH);
    cardL = floorf(vpW * 0.5f + shakeX - cardW * 0.5f);
    cardR = cardL + cardW;
    cardT = cy + floorf(cardH * 0.5f);
    cardB = cardT - cardH;

    hh_render_grab_canvas(s_grabDispProg, s_grabFlash, s_grabCueClock, s_grabGamepad);
    hh_draw_quad(s_texGrab, vpW, vpH, cardL, cardT, cardR, cardB, 1.0f, 1.0f, 1.0f, visA);
}

/* ------------------------------------------------------------------ */
/* Draw                                                               */
/* ------------------------------------------------------------------ */

void Pc_HealthHud_Draw(void)
{
    extern GLuint       GR_ScreenFBO(void);
    extern unsigned int g_lastBoundTexture;

    GLint     vp[4];
    GLint     prevFb = 0, prevProg = 0, prevVao = 0, prevBuf = 0, prevTex = 0, prevUnit = GL_TEXTURE0, prevAlign = 4;
    GLint     prevSrcRgb = GL_ONE, prevDstRgb = GL_ZERO, prevSrcA = GL_ONE, prevDstA = GL_ZERO;
    GLint     prevEqRgb = GL_FUNC_ADD, prevEqA = GL_FUNC_ADD;
    GLboolean prevBlend, prevDepth, prevCull, prevScissor;

    float vpW, vpH;

    if (!s_drawVisible && !s_grabVisible)
        return;

    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0)
        return;
    vpW = (float)vp[2];
    vpH = (float)vp[3];

    if (!s_glReady)
        hh_gl_init();
    if (s_glReady != 1)
        return;

    /* Save full GL state before creating/updating textures or drawing. */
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

    hh_build_textures();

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

    if (s_drawVisible)
        hh_draw_health_monitor(vpW, vpH);

    if (s_grabVisible)
        hh_draw_grab_meter(vpW, vpH);

    /* Restore ALL GL state and invalidate PsyCross's texture bind cache. */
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
