/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Bullet-hole decals — see pc_decals.h for the system overview.
 *
 * Render path mirrors the blood-splat drawer (func_80062708): world-space
 * corners as Q8 offsets from a Vw_WorldScreenMatrixAtPositionGet matrix,
 * RotTransPers per corner, POLY_FT4 from the GsOUT_PACKET_P arena (the OT0
 * sanitizer in game_main.c only accepts prims inside that packet buffer),
 * addPrim into the world OT at the SZ>>5 bucket world geometry uses. */
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bodyprog/collision/collision.h"
#include "bodyprog/collision/ray.h"
#include "bodyprog/math/math.h"
#include "bodyprog/screen/screen_data.h"
#include "bodyprog/gfx/world.h"
#include "bodyprog/view/vw_calc.h"

#include "hires_override.h"
#include "pc_config.h"
#include "pc_decals.h"
#include "sh_log.h"
#include "stb_image.h"

#define DECAL_MAX       64
#define DECAL_HALF      Q12(0.018f) /* quad half-extent (~1.8cm, ~4 texture pixels) */
#define DECAL_OFFSET    Q12(0.02f) /* lift along the normal against z-fighting */
#define DECAL_FLOOR_TOL Q12(0.15f) /* |impactY - floorY| for the FLOOR case (blood splats use the same) */

/* Hires-override virtual pool slot reserved for the decal (Ipd_TexturesInit
 * excludes it from the chunk pool). UVs are TIM-native space: the override
 * shader maps 0..nativeW over the GL texture, so any decal.png size works. */
#define DECAL_POOL_SLOT HIRES_POOL_DECAL_SLOT
#define DECAL_NATIVE    32
#define DECAL_UV_MAX    (DECAL_NATIVE - 1)
/* Prim clut word for the slot — canonical encoding in hires_override.h:
 * clutY = 512 + (slot/64)*16 in bits 6..15 (bit 15 set), slot%64 in bits 0..5. */
#define DECAL_CLUT                                                             \
    (u16)((((HIRES_POOL_CLUT_ROW_BASE + (DECAL_POOL_SLOT / 64) * HIRES_POOL_MAX_ROWS)) << 6) | \
          (DECAL_POOL_SLOT % 64))

/* Depth handling is in two halves, and BOTH are needed:
 *
 *   1. SEMI-TRANSPARENT, like the blood splats (setSemiTrans in func_80062708),
 *      so the quad never wins the depth buffer against a character in front of
 *      the wall.
 *   2. Bucketed on OT0's own scale (DECAL_OT_SHIFT), so it never wins PAINTER
 *      order against him either.
 *
 * Getting only (1) is what shipped first and it was not enough: the quad was
 * also copying blood's >>3 bucketing, which is a different scale from the rest
 * of OT0, and a semi-transparent prim in a nearer bucket still paints last. */
/* OT0 bucket scale. func_80057090's shift argument is 1 at every character and
 * held-item call site (world_draw.c:746, :1034), and Ipd_ChunkDraw passes a
 * bool, so nothing in this table is coarser than >>1. The decal has to use the
 * same scale as the characters it must lose to — blood's >>3 does not, which is
 * why bullet holes drew over Harry's head while blood on the floor looks fine
 * (blood is only ever compared against things standing ON it). */
#define DECAL_OT_SHIFT 1

/* One bucket NEARER than the surface it sits on, so it still beats its own host
 * wall in painter order. DECAL_OFFSET already lifts it along the normal, but at
 * this shift the lift can round into the same bucket as the wall, and within a
 * bucket the draw order is list order, not depth. */
#define DECAL_OT_LIFT 1

typedef struct {
    VECTOR3 center; /* Q19.12 world, already offset along the normal */
    VECTOR3 axisU;  /* Q12 half-extent tangent */
    VECTOR3 axisV;  /* Q12 half-extent bitangent */
    u32     spawnTimeMs;
} s_PcDecal;

static s_PcDecal s_decals[DECAL_MAX];
extern s_WorldEnvWork g_WorldEnvWork;

static int       s_decalCount = 0;
static int       s_decalHead  = 0; /* FIFO write index (oldest overwritten) */

static unsigned char* s_rgba          = NULL; /* decoded PNG, cached for re-registration after pool resets */
static int            s_rgbaW         = 0;
static int            s_rgbaH         = 0;
static int            s_texRegistered = 0;
static int            s_texMissing    = 0; /* decal.png absent/broken — logged once, feature off */

void Pc_DecalAddBulletImpact(const VECTOR3* pos, const VECTOR3* dir, const VECTOR3* origin)
{
    s_CollisionSurface surf;
    s_PcDecal          d;

    if (!g_PcConfig.bulletDecals || s_texMissing)
    {
        return;
    }

    d.center = *pos;

    Collision_SurfaceGet(&surf, d.center.vx, d.center.vz);
    if (ABS(d.center.vy - surf.groundHeight) < DECAL_FLOOR_TOL)
    {
        /* FLOOR: quad flat in the XZ plane, lifted slightly (PSX -Y = up). */
        d.center.vy = surf.groundHeight - DECAL_OFFSET;
        d.axisU.vx  = DECAL_HALF;
        d.axisU.vy  = 0;
        d.axisU.vz  = 0;
        d.axisV.vx  = 0;
        d.axisV.vy  = 0;
        d.axisV.vz  = DECAL_HALF;
    }
    else
    {
        /* WALL: SH1 collision carries no surface normals, so sample the wall
         * plane with two parallel rays offset sideways from the shot — their
         * clipped hit points span the wall's XZ heading, so the decal lies
         * flat ON the wall instead of tilting to face the shooter (which read
         * wrong on angled shots). Falls back to shooter-facing when a sample
         * ray misses or lands on a different surface. */
        float fx  = (float)dir->vx;
        float fz  = (float)dir->vz;
        float mag = sqrtf(fx * fx + fz * fz);
        s32   nx;
        s32   nz;
        s32   planeOk = 0;

        if (mag < 1.0f)
        {
            return; /* near-vertical shot; no wall heading to face */
        }

        /* Unit shot heading (XZ) and its perpendicular, Q12. */
        nx = (s32)(-fx * 4096.0f / mag);
        nz = (s32)(-fz * 4096.0f / mag);

        {
            s32        px = Q12_MULT(-nz, Q12(0.25f)); /* sideways sample offset */
            s32        pz = Q12_MULT(nx, Q12(0.25f));
            s_RayTrace tr[2];
            VECTOR3    h[2];
            int        s;

            for (s = 0; s < 2; s++)
            {
                s32     sgn = s ? -1 : 1;
                VECTOR3 from;
                VECTOR3 to;

                from.vx = origin->vx + sgn * px;
                from.vy = origin->vy;
                from.vz = origin->vz + sgn * pz;
                /* Aim past the wall so the sample definitely reaches it. */
                to.vx = pos->vx + sgn * px - Q12_MULT(nx, Q12(0.5f));
                to.vy = pos->vy;
                to.vz = pos->vz + sgn * pz - Q12_MULT(nz, Q12(0.5f));

                if (!Ray_TraceQuery(&tr[s], &from, &to) || tr[s].character != NULL)
                {
                    break;
                }
                h[s] = tr[s].target;
            }

            if (s == 2)
            {
                float wx = (float)(h[1].vx - h[0].vx);
                float wz = (float)(h[1].vz - h[0].vz);
                float wm = sqrtf(wx * wx + wz * wz);

                /* Degenerate span (corner/edge hit) -> keep the fallback. */
                if (wm > 512.0f)
                {
                    s32 wnx = (s32)(-wz * 4096.0f / wm);
                    s32 wnz = (s32)(wx * 4096.0f / wm);

                    /* Orient the wall normal back toward the shooter. */
                    if (Q12_MULT(wnx, nx) + Q12_MULT(wnz, nz) < 0)
                    {
                        wnx = -wnx;
                        wnz = -wnz;
                    }
                    nx      = wnx;
                    nz      = wnz;
                    planeOk = 1;
                }
            }
        }
        (void)planeOk;

        d.center.vx += Q12_MULT(nx, DECAL_OFFSET);
        d.center.vz += Q12_MULT(nz, DECAL_OFFSET);

        d.axisU.vx = Q12_MULT(nz, DECAL_HALF); /* horizontal, along the wall */
        d.axisU.vy = 0;
        d.axisU.vz = Q12_MULT(-nx, DECAL_HALF);
        d.axisV.vx = 0;
        d.axisV.vy = DECAL_HALF; /* vertical */
        d.axisV.vz = 0;
    }

    {
        extern u32 SDL_GetTicks(void);
        d.spawnTimeMs = SDL_GetTicks();
    }

    s_decals[s_decalHead] = d;
    s_decalHead           = (s_decalHead + 1) % DECAL_MAX;
    if (s_decalCount < DECAL_MAX)
    {
        s_decalCount++;
    }
}

static unsigned char* Pc_CreateFallbackDecal(int* outW, int* outH)
{
    int w = 32, h = 32;
    unsigned char* rgba = (unsigned char*)malloc(w * h * 4);
    if (!rgba) return NULL;
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            float dx = (float)x - 15.5f;
            float dy = (float)y - 15.5f;
            float dist = sqrtf(dx * dx + dy * dy);
            int idx = (y * w + x) * 4;
            rgba[idx + 0] = 0;
            rgba[idx + 1] = 0;
            rgba[idx + 2] = 0;
            if (dist < 4.0f)
            {
                rgba[idx + 3] = 255;
            }
            else if (dist < 15.0f)
            {
                float a = (15.0f - dist) / 11.0f;
                rgba[idx + 3] = (unsigned char)(a * a * 255.0f);
            }
            else
            {
                rgba[idx + 3] = 0;
            }
        }
    }
    *outW = w;
    *outH = h;
    return rgba;
}

/* Register the PNG into the reserved pool slot. Called from the draw path so
 * a GL context exists; re-registers after every Pc_DecalsReset because
 * HiresOverride_PoolSlotsReset frees the slot's GL texture on map init. */
static int Pc_DecalEnsureTexture(void)
{
    if (s_texRegistered)
    {
        return 1;
    }
    if (s_texMissing)
    {
        return 0;
    }

    if (s_rgba == NULL)
    {
        FILE*          f;
        long           size;
        unsigned char* buf;
        int            comp = 0;

        f = fopen("gamedata/decal.png", "rb");
        if (f == NULL)
        {
            SH_DBG("[DECAL] gamedata/decal.png not found — using procedural fallback decal");
            s_rgba = Pc_CreateFallbackDecal(&s_rgbaW, &s_rgbaH);
            if (!s_rgba)
            {
                s_texMissing = 1;
                return 0;
            }
        }
        else
        {
            fseek(f, 0, SEEK_END);
            size = ftell(f);
            fseek(f, 0, SEEK_SET);
            buf = (size > 0) ? (unsigned char*)malloc((size_t)size) : NULL;
            if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size)
            {
                fclose(f);
                free(buf);
                SH_DBG("[DECAL] gamedata/decal.png unreadable — using procedural fallback decal");
                s_rgba = Pc_CreateFallbackDecal(&s_rgbaW, &s_rgbaH);
                if (!s_rgba)
                {
                    s_texMissing = 1;
                    return 0;
                }
            }
            else
            {
                fclose(f);
                s_rgba = stbi_load_from_memory(buf, (int)size, &s_rgbaW, &s_rgbaH, &comp, 4);
                free(buf);
                if (s_rgba == NULL || s_rgbaW <= 0 || s_rgbaH <= 0)
                {
                    SH_DBG("[DECAL] gamedata/decal.png decode failed — using procedural fallback decal");
                    s_rgba = Pc_CreateFallbackDecal(&s_rgbaW, &s_rgbaH);
                    if (!s_rgba)
                    {
                        s_texMissing = 1;
                        return 0;
                    }
                }
            }
        }
    }

    if (HiresOverride_PoolSlotRegisterRGBA(DECAL_POOL_SLOT, 0, s_rgba, s_rgbaW, s_rgbaH,
                                           DECAL_NATIVE, DECAL_NATIVE) != 0)
    {
        return 0;
    }

    SH_DBG("[DECAL] decal %dx%d registered in pool slot %d (clut=0x%04X)",
           s_rgbaW, s_rgbaH, DECAL_POOL_SLOT, (unsigned)DECAL_CLUT);
    s_texRegistered = 1;
    return 1;
}

void Pc_DecalsDraw(GsOT* ot)
{
    POLY_FT4* poly;
    int       i;

    if (!g_PcConfig.bulletDecals || s_decalCount == 0)
    {
        return;
    }
    if (!Pc_DecalEnsureTexture())
    {
        return;
    }

    poly = (POLY_FT4*)GsOUT_PACKET_P;

    {
        extern u32 SDL_GetTicks(void);
        u32 now = SDL_GetTicks();

        for (i = 0; i < s_decalCount; i++)
        {
            const s_PcDecal* d = &s_decals[i];
            u32 elapsed = now - d->spawnTimeMs;
            if (elapsed >= 5000)
            {
                continue; /* Expired after 5.0 seconds */
            }
            float life = (float)elapsed / 5000.0f;
            /* Stay 50% dark for first 3 seconds, then smoothly fade back to normal by 5.0s */
            float fade = (life < 0.6f) ? 1.0f : ((1.0f - life) / 0.4f);
            MATRIX           mat;
            SVECTOR          v;
            s16              sx[4];
            s16              sy[4];
            s32              bucketSum = 0;
            s32              bucket;
            int              k;
            int              ok = 1;
            int              decalKeep = 256;

            Vw_WorldScreenMatrixAtPositionGet(&mat, d->center.vx, d->center.vy, d->center.vz);
            SetRotMatrix(&mat);
            SetTransMatrix(&mat);

            for (k = 0; k < 4; k++)
            {
                /* PSX quad Z-order: 0=TL 1=TR 2=BL 3=BR -> center -/+tan -/+bitan.
                 * Corner offsets in Q8 world units — the space the WS matrix
                 * translation lives in (see func_8005E89C / blood splats). */
                s32  st  = (k & 1) ? 1 : -1;
                s32  sb  = (k & 2) ? 1 : -1;
                s32  otz;
                s32  sxy;
                long p;
                long flag;

                v.vx  = (s16)Q12_TO_Q8(st * d->axisU.vx + sb * d->axisV.vx);
                v.vy  = (s16)Q12_TO_Q8(st * d->axisU.vy + sb * d->axisV.vy);
                v.vz  = (s16)Q12_TO_Q8(st * d->axisU.vz + sb * d->axisV.vz);
                v.pad = 0;

                otz = RotTransPers(&v, (int*)&sxy, &p, &flag);
                if (otz <= 8) /* behind/at the near plane */
                {
                    ok = 0;
                    break;
                }

                sx[k] = (s16)(sxy & 0xFFFF);
                sy[k] = (s16)((u32)sxy >> 16);
                if (ABS(sx[k]) > 2048 || ABS(sy[k]) > 2048)
                {
                    ok = 0;
                    break;
                }

                /* Blood-splat bucket source: RAW RotTransPers SZ (func_80062708
                 * field_20C = average of the 4 corner SZ; no <<2 inflation). */
                bucketSum += otz;
            }

            if (!ok)
            {
                continue;
            }

            /* Bucket on the SAME scale as everything else in OT0, which is what the
             * blood-splat copy got wrong: blood's >>3 produced an index ~4x too
             * SMALL, and a smaller index is NEARER, so the decal sorted in front of
             * a character standing between the camera and the wall and painted over
             * him. Semi-transparency stops it winning the depth test; it does not
             * stop it winning painter order. */
            bucket = (bucketSum >> 2) >> DECAL_OT_SHIFT;
            bucket -= DECAL_OT_LIFT;
            if (bucket < 1)
            {
                /* The game's own sorters drop otz <= 0 outright, so never hand
                 * DrawOTag bucket 0. */
                bucket = 1;
            }
            if (bucket >= ORDERING_TABLE_SIZE)
            {
                bucket = ORDERING_TABLE_SIZE - 1;
            }

            /* Fully fogged: stop drawing entirely, the way PSX drops world polys
             * past the fog far plane. The bullet-hole texture is DARK, and an
             * average-blended dark texture darkens the frame no matter what the
             * vertex colour is mixed toward -- (fog + 0.2*fog)/2 is still below the
             * fog -- so past the point where fog should have swallowed the hole,
             * colour maths cannot hide it. Skipping is the only correct occlusion. */
            {
                extern int   Pc_BloodFogKeep(s32 z);
                extern float g_PsyX_FogStrength;
                float t = (g_PsyX_FogStrength - 0.25f) / 0.75f;
                float effScale;
                int fadeFog = 256 - Pc_BloodFogKeep(bucketSum);

                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;
                effScale = 0.50f + 0.50f * t;

                fadeFog = (int)(fadeFog * effScale);
                if (fadeFog > 256) fadeFog = 256;
                decalKeep = 256 - fadeFog;

                if (decalKeep < 32)
                    continue;
            }

            setPolyFT4(poly);
            /* Semi-transparent: blend over surface */
            setSemiTrans(poly, true);
            {
                extern void PsyX_SetNextPrimAlpha(int a);
                int baseAlpha = (int)(128.0f * fade);
                int finalAlpha = (baseAlpha * decalKeep) >> 8;
                if (finalAlpha <= 0)
                {
                    continue;
                }
                PsyX_SetNextPrimAlpha(finalAlpha);

                /* Darken 50%: pure black (0,0,0) at base alpha 128 (0.5) */
                setRGB0(poly, 0, 0, 0);
            }
        /* tpage is irrelevant: the bit-15 clut alone keys the GL override
         * (ApplyHiresOverride pool-slot fast path); page bits never sample VRAM. */
        poly->tpage = 0;
        poly->clut  = DECAL_CLUT;
        poly->u0    = 0;
        poly->v0    = 0;
        poly->u1    = DECAL_UV_MAX;
        poly->v1    = 0;
        poly->u2    = 0;
        poly->v2    = DECAL_UV_MAX;
        poly->u3    = DECAL_UV_MAX;
        poly->v3    = DECAL_UV_MAX;
        setXY4(poly, sx[0], sy[0], sx[1], sy[1], sx[2], sy[2], sx[3], sy[3]);

        addPrim(&ot->org[bucket], poly);
        poly++;
    }
    }

    GsOUT_PACKET_P = (PACKET*)poly;
}

void Pc_DecalsReset(void)
{
    s_decalCount    = 0;
    s_decalHead     = 0;
    s_texRegistered = 0; /* HiresOverride_PoolSlotsReset freed the slot texture */
}
