#include "game.h"
#include "inline_no_dmpsx.h"
#ifdef SH_PC_PORT
#include <math.h>
#endif

#include "bodyprog/bodyprog.h"
#include "bodyprog/player.h"
#include "bodyprog/math/math.h"
#include "bodyprog/screen/screen_data.h"
#include "bodyprog/screen/screen_draw.h"
#include "main/fsqueue.h"

s8* D_800C15B0;

// ========================================
// BONES AND SKELETONS
// ========================================

void func_80044F14(GsCOORDINATE2* coord, q3_12 rotZ, q3_12 rotX, q19_12 rotY) // 0x80044F14
{
    SVECTOR* rot; // Q3.12
    MATRIX*  rotMat;
    
    rot    = PSX_SCRATCH;
    rotMat = PSX_SCRATCH_ADDR(sizeof(SVECTOR));
    
    rot->vz = rotZ;
    rot->vy = rotY;
    rot->vx = rotX;

    Math_RotMatrixZxyNegGte(rot, rotMat);
    MulMatrix(&coord->coord, rotMat);
}

s8 Bone_ModelIdxGet(s8* ptr, bool reset) // 0x80044F6C
{
    // TODO: These two are probably part of a bigger struct.
    // `boneMeshIdx` is not referenced directly anywhere else.
    // It must be reset somewhere at some point.
    #define boneIdxs    D_800C15B0
    #define boneMeshIdx D_800C15B4

    if (reset)
    {
        boneIdxs = ptr;
    }

    // LM has <= 1 model.
    if (boneIdxs[0] != -3)
    {
        // -2 for 0 models, 0 for 1 model.
        boneMeshIdx = boneIdxs[0];
        boneIdxs++;
    }
    // Increment `boneMeshIdx` and break loop when equal to number of models.
    else if (++boneMeshIdx >= (boneIdxs[1] - 1))
    {
        boneIdxs++;
    }

    return boneMeshIdx;
}

void Skeleton_Init(s_Skeleton* skel, s_LinkedBone* bones, u8 boneCount) // 0x80044FE0
{
    skel->bones_8 = bones;
    skel->boneCount = boneCount;
    skel->boneIdx = 0;
    skel->field_2 = 1;
    skel->bones_4 = NULL;

    func_80045014(skel);
}

void func_80045014(s_Skeleton* skel) // 0x80045014
{
    s_LinkedBone* curBone;

    // Traverse bone hierarchy and clear flags.
    for (curBone = &skel->bones_8[0]; curBone < &skel->bones_8[skel->boneCount]; curBone++)
    {
        curBone->bone.modelInfo.field_0 = 0;
    }
}

void func_8004506C(s_Skeleton* skel, s_LmHeader* lmHdr) // 0x8004506C
{
    u8  sp10[4]; // Size unsure, this could be larger.
    s32 modelCount;

    modelCount = LmHeader_ModelCountGet(lmHdr);
    sp10[0]    = 0;

    switch (modelCount)
    {
        case 0:
            sp10[0] = BoneHierarchy_End;
            break;

        case 1:
            sp10[0] = 0;
            sp10[1] = BoneHierarchy_End;
            break;

        default:
            sp10[1] = BoneHierarchy_MultiModel;
            sp10[2] = LmHeader_ModelCountGet(lmHdr) - 1;
            sp10[3] = BoneHierarchy_End;
            break;
    }

    func_80045108(skel, lmHdr, (s8*)sp10, 0);
}

void func_80045108(s_Skeleton* skel, s_LmHeader* lmHdr, s8* arg2, s32 arg3) // 0x80045108
{
    s_LinkedBone*  curBone;
    s_LinkedBone** curBoneOrd;
    s32            boneIdx;

    if (arg3 == 0)
    {
        skel->boneIdx = 0;
        skel->bones_4   = NULL;
    }

    boneIdx = skel->boneIdx;
    Skeleton_BoneModelAssign(skel, lmHdr, arg2);

    curBoneOrd = &skel->bones_4;
    while (*curBoneOrd != NULL)
    {
        curBone    = *curBoneOrd;
        curBoneOrd = &curBone->next;
    }

    // `Skeleton_BoneModelAssign` increments `boneIdx`.
    func_80045258(curBoneOrd, &skel->bones_8[boneIdx], skel->boneIdx - boneIdx, lmHdr);
    func_800453E8(skel, false);
}

void Skeleton_BoneModelAssign(s_Skeleton* skel, s_LmHeader* lmHdr, s8* arg2) // 0x800451B0
{
    s32 modelIdx;

    modelIdx = Bone_ModelIdxGet(arg2, true);
    while (modelIdx != BoneHierarchy_End)
    {
        Bone_ModelAssign(&skel->bones_8[skel->boneIdx].bone, lmHdr, modelIdx);

        skel->boneIdx++;
        modelIdx = Bone_ModelIdxGet(arg2, false);
    }
}

void func_80045258(s_LinkedBone** boneOrd, s_LinkedBone* bones, s32 boneIdx, s_LmHeader* lmHdr) // 0x80045258
{
    s_LinkedBone* curBone;
    u8*           curObjOrd;

    for (curObjOrd = lmHdr->modelOrder; curObjOrd < &lmHdr->modelOrder[lmHdr->modelCount]; curObjOrd++)
    {
        for (curBone = bones; curBone < &bones[boneIdx]; curBone++)
        {
            if (curBone->bone.modelInfo.modelIdx == *curObjOrd)
            {
                *boneOrd = curBone;
                boneOrd  = &curBone->next;
            }
        }
    }

    *boneOrd = NULL;
}

void func_800452EC(s_Skeleton* skel) // 0x800452EC
{
    s32            boneIdxTens;
    s32            boneIdx;
    u32            boneIdxOnes;
    s_LinkedBone*  curBone;
    s_ModelHeader* modelHdr;

    curBone = skel->bones_4;
    while (curBone != NULL)
    {
        modelHdr    = curBone->bone.modelInfo.modelHdr;
        boneIdxOnes = modelHdr->name.str[1] - '0';
        boneIdxTens = modelHdr->name.str[0] - '0';

        if (boneIdxOnes < 10 && boneIdxTens >= 0 && boneIdxTens < 10)
        {
            boneIdx = (boneIdxTens * 10) + boneIdxOnes;
        }
        else
        {
            boneIdx = 0;
        }

        curBone->bone.idx = boneIdx;
        curBone           = curBone->next;
    }
}

void func_80045360(s_Skeleton* skel, s8* arg1) // 0x80045360
{
    s32 i;
    s32 boneIdx;

    for (boneIdx = Bone_ModelIdxGet(arg1, true), i = 0; boneIdx != -2; i++)
    {
        skel->bones_8[i].bone.idx = boneIdx;
        boneIdx = Bone_ModelIdxGet(arg1, false);
    }
}

void func_800453E8(s_Skeleton* skel, bool cond) // 0x800453E8
{
    s_LinkedBone* curBone;

    // Traverse bone hierarchy and set flags according to `cond`.
    for (curBone = &skel->bones_8[0]; curBone < &skel->bones_8[skel->boneCount]; curBone++)
    {
        if (cond)
        {
            curBone->bone.modelInfo.field_0 &= ~(1 << 31);
        }
        else
        {
            curBone->bone.modelInfo.field_0 |= 1 << 31;
        }
    }
}

void func_80045468(s_Skeleton* skel, s32* arg1, bool cond) // 0x80045468
{
    s_LinkedBone* bones;
    s32           modelIdx;

    bones = skel->bones_8;

    // Traverse bone hierarchy and set flag 31 according to some condition.
    modelIdx = Bone_ModelIdxGet(arg1, true);
    while (modelIdx != -2)
    {
        if (cond)
        {
            bones[modelIdx].bone.modelInfo.field_0 &= ~(1 << 31);
        }
        else
        {
            bones[modelIdx].bone.modelInfo.field_0 |= 1 << 31;
        }

        modelIdx = Bone_ModelIdxGet(arg1, false);
    }
}

extern s_WorldEnvWork const g_WorldEnvWork;

#ifdef SH_PC_PORT
static int g_BoneLogFrames = 0;
/* Set by func_8003DA9C only while drawing Harry with the first-person camera on,
 * so the per-bone loop below skips his upper-body models (torso/head/shoulders/
 * upper-arms) that would clip into the eye. Scoped to that one draw — NPC
 * skeletons (different bone indices) are untouched. */
int g_PcHideHarryFpsBody = 0;
#endif

#ifdef SH_PC_PORT
extern s32 g_PcCharaDrawScale; /* world_draw.c */

/* Scale one bone drawn matrix about `root` in the same space. */
static void Pc_BoneMatrixScale(MATRIX* m, const MATRIX* root, s32 scaleQ12)
{
    s32 i;
    s32 j;

    for (i = 0; i < 3; i++)
    {
        for (j = 0; j < 3; j++)
        {
            s32 v = (s32)(((s64)m->m[i][j] * scaleQ12) >> 12);
            if (v >  32767) v =  32767;
            if (v < -32768) v = -32768;
            m->m[i][j] = (s16)v;
        }
        m->t[i] = root->t[i] + (s32)(((s64)(m->t[i] - root->t[i]) * scaleQ12) >> 12);
    }
}

/* Compute one bone's transformed FPS view-space matrix + unquantized double twin. */
static void Pc_ComputeFpsBoneViewMat(GsCOORDINATE2* boneCoord, const MATRIX* rootView, s32 drawScale,
                                     MATRIX* outView, double outExR[9], double outExT[3])
{
    MATRIX worldMat;
    extern void Pc_ApplyFpsViewmodelTransform(MATRIX* viewMat);
    extern int  Pc_BuildFpsViewmodelViewMatFull(const GsCOORDINATE2* boneCoord, s32 drawScale, s32 heldItemId,
                                                float extraShiftX, MATRIX* outViewMat,
                                                double outExR[9], double outExT[3]);
    if (!Pc_BuildFpsViewmodelViewMatFull(boneCoord, drawScale, NO_VALUE, 0.0f, outView, outExR, outExT))
    {
        Vw_CoordToWorldAndViewMatrices(boneCoord, &worldMat, outView);
        if (drawScale != Q12(1.0f))
            Pc_BoneMatrixScale(outView, rootView, drawScale);
        Pc_ApplyFpsViewmodelTransform(outView);
        if (outExR)
        {
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    outExR[i * 3 + j] = (double)outView->m[i][j] / 4096.0;
        }
        if (outExT)
        {
            outExT[0] = (double)outView->t[0];
            outExT[1] = (double)outView->t[1];
            outExT[2] = (double)outView->t[2];
        }
    }
}
#endif

void func_80045534(s_Skeleton* skel, GsOT* ot, s32 arg2, GsCOORDINATE2* boneCoords, q3_12 arg4, u16 arg5, s_FsImageDesc* images) // 0x80045534
{
    MATRIX         viewMat;
    MATRIX         worldMat;
    DVECTOR        sp60;
    s32            temp_a1;
    s16            var_fp;
    s16            var_s3;
    s16            var_s4;
    s16            var_s5;
    s16            var_s6;
    s16            var_s7;
    s32            temp_a0;
    s32            temp_s0;
    s32            temp_s1_2;
    s32            temp_s1_3;
    s32            temp_s1_4;
    s32            temp_v1;
    s32            clutY;
    s32            var_s2;
    s32            var_s3_2;
    s32            var_v0_2;
    s32            var_v0_4;
    s32            var_v0_5;
    s_FsImageDesc* curImage;
    s_LinkedBone*  curBone;

#ifdef SH_PC_PORT
    /* Validate skeleton data before rendering. On PC, LM data is reformatted
     * from PSX binary format -- skip if skeleton has no bones set up. */
    if (skel->bones_4 == NULL) {
        return;
    }
#endif

    var_s5 = SHRT_MAX;
    var_s6 = SHRT_MAX;
    var_s4 = SHRT_MAX;
    var_s7 = -SHRT_MAX;
    var_fp = -SHRT_MAX;
    var_s3 = -SHRT_MAX;

    if (skel->field_2 == 0)
    {
        return;
    }

    clutY = NO_VALUE;

    if (images != NULL)
    {
        for (curImage = images; curImage->clutY != NO_VALUE; curImage++)
        {
            if (clutY != curImage->clutY)
            {
                clutY = curImage->clutY;
                Vw_CoordToViewSpaceMatrix(&boneCoords[clutY], &viewMat);
                SetRotMatrix(&viewMat);
                SetTransMatrix(&viewMat);
            }

            gte_ldv0(curImage);
            gte_rtps();
            gte_stsxy(&sp60);
            temp_a1 = gte_stSZ3();

            if (sp60.vx < var_s5)
            {
                var_s5 = sp60.vx;
            }

            if (var_s7 < sp60.vx)
            {
                var_s7 = sp60.vx;
            }

            if (sp60.vy < var_s6)
            {
                var_s6 = sp60.vy;
            }

            if (var_fp < sp60.vy)
            {
                var_fp = sp60.vy;
            }

            if (temp_a1 < var_s4)
            {
                var_s4 = temp_a1;
            }

            if (var_s3 < temp_a1)
            {
                var_s3 = temp_a1;
            }
        }
    }

#ifdef SH_PC_PORT
    /* Console SCALE. Applied to each bone FINAL matrices rather than to bone 0,
     * because bone 0 only reaches what the ANM parented: Anim_BoneInit parents
     * indices 1..boneCount-1, while this skeleton comes from the LM and may
     * carry more models than that. Those parts keep super == NULL, sit outside
     * bone 0 chain, and a bone-0 scale left them untouched -- the Incubator
     * scaling only from the waist down. Scaling here is parenting-agnostic: it
     * reaches every part the skeleton actually draws.
     *
     * Each bone is scaled about the ROOT position in the same space, so the
     * character grows in place instead of drifting. The 3x3 is Q3.12 in a
     * short, so entries are clamped: past roughly 8x the matrix saturates,
     * which is the same ceiling Chara_ModelBoneScaleSet has always had. */
    MATRIX rootWorld;
    MATRIX rootView;
    s32    drawScale = g_PcCharaDrawScale;

    if (drawScale != Q12(1.0f))
        Vw_CoordToWorldAndViewMatrices(&boneCoords[0], &rootWorld, &rootView);

    extern int g_PcFpsCam;
    extern int g_PcHideHarryFpsBody;
    extern int Pc_ScriptOwnsScene(void);
    extern void Pc_ApplyFpsViewmodelTransformShift(MATRIX* viewMat, float extraShiftX);
    extern int Pc_BuildFpsViewmodelViewMatShift(const GsCOORDINATE2* boneCoord, s32 drawScale,
                                                float extraShiftX, MATRIX* outViewMat);
    extern int Pc_FpsViewmodel_IsVisible(void);
    extern int Pc_FpsViewmodel_IsWantRaised(void);
    extern s32 ReadGeomScreen(void);
    extern s32 Pc_FpsViewmodel_GeomScreen(void);

    int isScriptActive = Pc_ScriptOwnsScene();
    int fpsHideBody    = g_PcHideHarryFpsBody && g_PcFpsCam && !isScriptActive;
    int showFpsArms    = fpsHideBody && Pc_FpsViewmodel_IsVisible();
    int wantRaised     = Pc_FpsViewmodel_IsWantRaised();

    static s16   s_cachedRfCuffZCap    = 0;
    static s16   s_cachedLfCuffZCap    = 0;
    static float s_cachedLeftArmShiftX = 0.0f;

    s16   rfCuffZCap    = 0;
    s16   lfCuffZCap    = 0;
    float leftArmShiftX = 0.0f;

    if (showFpsArms && wantRaised)
    {
        int rightHandUnstitched = 0;
        int leftHandUnstitched  = 0;
        s_LinkedBone* b;

        for (b = skel->bones_4; b != NULL; b = b->next)
        {
            if (b->bone.modelInfo.field_0 >= 0 &&
                b->bone.modelInfo.modelHdr != NULL &&
                b->bone.modelInfo.modelHdr->vertexOffset == 0)
            {
                if ((u8)b->bone.idx == HarryBone_RightHand)
                    rightHandUnstitched = 1;
                else if ((u8)b->bone.idx == HarryBone_LeftHand)
                    leftHandUnstitched = 1;
            }
        }

        if (rightHandUnstitched)
        {
            s32 handZ = boneCoords[HarryBone_RightHand].coord.t[2];
            rfCuffZCap = (handZ >= 40 && handZ <= 96) ? (s16)handZ : 64;
        }
        if (leftHandUnstitched)
        {
            s32 handZ = boneCoords[HarryBone_LeftHand].coord.t[2];
            lfCuffZCap = (handZ >= 40 && handZ <= 96) ? (s16)handZ : 64;
        }

        /* Ranged-weapon two-handed aim (Handgun / Shotgun): Konami's 3rd-person pose
         * jams 06LHAND2 completely through 10RHAND3/09RZEN so a skin lump pokes out the
         * right side of Harry's right jacket sleeve. Slide the left arm strictly LEFT
         * (-X only, zero Y/Z shift) only when overlapping and crossed past right-hand X,
         * so it naturally cups the left side of the grip without breaking reload/melee. */
        if (g_SysWork.playerCombat.weaponAttack != NO_VALUE &&
            g_SysWork.playerCombat.weaponAttack >= WEAPON_ATTACK(EquippedWeaponId_Handgun, AttackInputType_Tap))
        {
            MATRIX lhView, rhView;
            double lhR[9], lhT[3], rhR[9], rhT[3];
            double lc[3], rc[3];
            int i;
            Pc_ComputeFpsBoneViewMat(&boneCoords[HarryBone_LeftHand],  &rootView, drawScale, &lhView, lhR, lhT);
            Pc_ComputeFpsBoneViewMat(&boneCoords[HarryBone_RightHand], &rootView, drawScale, &rhView, rhR, rhT);
            for (i = 0; i < 3; i++)
            {
                lc[i] = lhT[i] + lhR[i * 3 + 2] * 18.0;
                rc[i] = rhT[i] + rhR[i * 3 + 2] * 18.0;
            }
            {
                double dx = lc[0] - rc[0];
                double dy = lc[1] - rc[1];
                double dz = lc[2] - rc[2];
                double dist = sqrt(dx * dx + dy * dy + dz * dz);
                double excessX = lc[0] - (rc[0] - 4.0);
                if (dist < 32.0 && excessX > 0.0)
                {
                    double frac = (32.0 - dist) / 10.0;
                    if (frac > 1.0) frac = 1.0;
                    leftArmShiftX = (float)(-excessX * frac);
                }
            }
        }

        s_cachedRfCuffZCap    = rfCuffZCap;
        s_cachedLfCuffZCap    = lfCuffZCap;
        s_cachedLeftArmShiftX = leftArmShiftX;
    }
    else if (showFpsArms)
    {
        /* Lowering: keep last raised cuff cap and left-hand separation so
         * hands do not snap back together while gliding out of view. */
        rfCuffZCap    = s_cachedRfCuffZCap;
        lfCuffZCap    = s_cachedLfCuffZCap;
        leftArmShiftX = s_cachedLeftArmShiftX;
    }
    else
    {
        s_cachedRfCuffZCap    = 0;
        s_cachedLfCuffZCap    = 0;
        s_cachedLeftArmShiftX = 0.0f;
    }
#endif

    for (curBone = skel->bones_4; curBone != NULL; curBone = curBone->next)
    {
        if (curBone->bone.modelInfo.field_0 >= 0)
        {
            Vw_CoordToWorldAndViewMatrices(&boneCoords[(u8)curBone->bone.idx], &worldMat, &viewMat);
#ifdef SH_PC_PORT
            if (drawScale != Q12(1.0f))
            {
                Pc_BoneMatrixScale(&worldMat, &rootWorld, drawScale);
                Pc_BoneMatrixScale(&viewMat,  &rootView,  drawScale);
            }
#endif

            if (curBone->bone.modelInfo.field_0 & (1 << 0))
            {
                viewMat.m[2][2]         = 0;
                *(s32*)&viewMat.m[2][0] = 0;
                *(s32*)&viewMat.m[1][1] = 0;
                *(s32*)&viewMat.m[0][2] = 0;
                *(s32*)&viewMat.m[0][0] = 0;
            }

            int skipped = 0;
#ifdef SH_PC_PORT
            if (fpsHideBody)
            {
                if (!showFpsArms)
                {
                    /* In first person when not aiming, attacking, holding lighter, or grabbed: Harry's body is 100% invisible */
                    skipped = 1;
                }
                else
                {
                    /* In first person when aiming:
                     * Only show Harry's forearms and hands (Left forearm/hand bones 5..6,
                     * Right forearm/hand bones 9..10).
                     * Shoulders (3, 7) and upper arms (4, 8) are transformed with ot = NULL
                     * to populate scratchpad boundary vertices (preventing geometry tears/stretching)
                     * without drawing their polygons, hiding them from the view.
                     * All other bones (torso, head, hips, legs, feet, hair) are skipped. */
                    int _hb = (u8)curBone->bone.idx;
                    int isForearm = (_hb == HarryBone_LeftForearm || _hb == HarryBone_RightForearm);
                    int isHand = (_hb == HarryBone_LeftHand || _hb == HarryBone_RightHand);
                    int isShoulderOrUpper = (_hb == HarryBone_LeftShoulder  || _hb == HarryBone_LeftUpperArm ||
                                             _hb == HarryBone_RightShoulder || _hb == HarryBone_RightUpperArm);

                    if (isForearm || isHand || isShoulderOrUpper)
                    {
                        extern int g_PcFpsViewmodelPart;
                        extern int g_PsyX_ViewmodelActive;
                        extern s16 g_PcFpsCuffZCap;
                        s32 savedGeomScreen = ReadGeomScreen();
                        int isLeftArm = (_hb == HarryBone_LeftHand     || _hb == HarryBone_LeftForearm ||
                                         _hb == HarryBone_LeftUpperArm || _hb == HarryBone_LeftShoulder);
                        float shiftX  = isLeftArm ? leftArmShiftX : 0.0f;

                        if (!(curBone->bone.modelInfo.field_0 & (1 << 0)))
                        {
                            if (!Pc_BuildFpsViewmodelViewMatShift(&boneCoords[_hb], drawScale, shiftX, &viewMat))
                            {
                                Pc_ApplyFpsViewmodelTransformShift(&viewMat, shiftX);
                            }
                        }
                        else
                        {
                            Pc_ApplyFpsViewmodelTransformShift(&viewMat, shiftX);
                        }

                        SetGeomScreen(Pc_FpsViewmodel_GeomScreen());
                        if (isForearm)
                        {
                            g_PcFpsViewmodelPart = 1;
                            g_PsyX_ViewmodelActive = 1;
                            g_PcFpsCuffZCap = (_hb == HarryBone_RightForearm) ? rfCuffZCap : lfCuffZCap;
                            func_80057090(&curBone->bone.modelInfo, ot, arg2, &viewMat, &worldMat, arg5);
                            g_PcFpsCuffZCap = 0;
                            g_PsyX_ViewmodelActive = 0;
                            g_PcFpsViewmodelPart = 0;
                        }
                        else if (isHand)
                        {
                            g_PcFpsViewmodelPart = 2;
                            g_PsyX_ViewmodelActive = 1;
                            func_80057090(&curBone->bone.modelInfo, ot, arg2, &viewMat, &worldMat, arg5);
                            g_PsyX_ViewmodelActive = 0;
                            g_PcFpsViewmodelPart = 0;
                        }
                        else
                        {
                            g_PcFpsViewmodelPart = 4;
                            g_PsyX_ViewmodelActive = 1;
                            func_80057090(&curBone->bone.modelInfo, NULL, arg2, &viewMat, &worldMat, arg5);
                            g_PsyX_ViewmodelActive = 0;
                            g_PcFpsViewmodelPart = 0;
                            skipped = 1;
                        }
                        SetGeomScreen(savedGeomScreen);
                    }
                    else
                    {
                        skipped = 1;
                    }
                }
            }
            else
            {
                func_80057090(&curBone->bone.modelInfo, ot, arg2, &viewMat, &worldMat, arg5);
            }
#else
            func_80057090(&curBone->bone.modelInfo, ot, arg2, &viewMat, &worldMat, arg5);
#endif

            if (g_WorldEnvWork.isFogEnabled && !skipped)
            {
                gte_SetRotMatrix(&viewMat);
                gte_SetTransMatrix(&viewMat);
                gte_ldvxy0_Zero();
                gte_ldvz0();
                gte_rtps();
                gte_stsxy(&sp60);
                temp_a1 = gte_stSZ3();

                if (sp60.vx < var_s5)
                {
                    var_s5 = sp60.vx;
                }

                if (var_s7 < sp60.vx)
                {
                    var_s7 = sp60.vx;
                }

                if (sp60.vy < var_s6)
                {
                    var_s6 = sp60.vy;
                }

                if (var_fp < sp60.vy)
                {
                    var_fp = sp60.vy;
                }

                if (temp_a1 < var_s4)
                {
                    var_s4 = temp_a1;
                }

                if (var_s3 < temp_a1)
                {
                    var_s3 = temp_a1;
                }
            }
        }
    }

    if (g_WorldEnvWork.isFogEnabled)
    {
        temp_s1_2 = g_SysWork.playerBoneCoords[1].coord.t[1];
        temp_s1_2 = CLAMP(temp_s1_2, Q8(-2.0f), Q8(0.0f));

        temp_s1_2 += Q12_TO_Q8(g_SysWork.playerWork.player.position.vy);
        temp_s1_3  = Math_MulFixed(Q12_TO_Q8(g_SysWork.playerWork.player.position.vx), GsWSMATRIX.m[2][0], Q12_SHIFT);
        temp_s0    = Math_MulFixed(temp_s1_2, GsWSMATRIX.m[2][1], Q12_SHIFT);
        temp_s1_4  = ((temp_s1_3 + temp_s0) + Math_MulFixed(Q12_TO_Q8(g_SysWork.playerWork.player.position.vz), GsWSMATRIX.m[2][2], Q12_SHIFT)) + GsWSMATRIX.t[2];

        var_s3_2 = (var_s4 + var_s3) >> 1;
        temp_v1  = var_s3_2 - ((var_s3 - var_s4) >> 1);

        temp_a0 = temp_v1 - 0x33;

        if (temp_s1_4 >= (temp_v1 - 0x41A))
        {
            if (temp_s1_4 < (temp_v1 - 0x1A))
            {
                var_v0_2  = temp_s1_4 + 0x3E7;
                var_v0_2 -= temp_a0;
                var_v0_2  = Q12(var_v0_2);

                if (var_v0_2 < 0)
                {
                    var_v0_2 += 0x3FF;
                }

                var_s3_2 += Math_MulFixed(temp_a0 - var_s3_2, var_v0_2 >> 10, Q12_SHIFT);
            }
            else if (temp_s1_4 < temp_a0)
            {
                var_s3_2 = temp_a0;
            }
            else if (temp_s1_4 < var_s3_2)
            {
                var_s3_2 = temp_s1_4;
            }
        }

        var_s3_2 = MAX(var_s3_2, 4);

        var_s2 = Q8_TO_Q12(var_s4) - arg4;
        var_s2 = MAX(var_s2, 0);

        clutY   = ReadGeomScreen();
        var_v0_4 = Q12_TO_Q8(arg4) * clutY;

        if (var_s4 >= 5)
        {
            var_v0_5 = (var_v0_4 / var_s4) + 2;
        }
        else
        {
            var_v0_5 = (var_v0_4 / 4) + 2;
        }

        Gfx_FogOverlayQuadDraw(var_s5 - var_v0_5, var_s6 - var_v0_5, var_s7 + var_v0_5, var_fp + var_v0_5, var_s3_2 * 16, var_s2, ot, arg2);
    }

#ifdef SH_PC_PORT
    g_BoneLogFrames++;
#endif
}
