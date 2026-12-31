#include "ft/fighter.h"

#include "ft_07C1.h"
#include "ft_07C6.h"
#include "ft_0819.h"
#include "ft_081B.h"
#include "ft_0852.h"
#include "ft_0877.h"
#include "ft_0899.h"
#include "ft_0D31.h"
#include "ftaction.h"
#include "ftanim.h"
#include "ftcamera.h"
#include "ftcoll.h"
#include "ftcommon.h"
#include "ftdrawcommon.h"
#include "ftdynamics.h"
#include "ftdevice.h"
#include <baselib/gobjplink.h>
#include "runtime/secondary.h"
#if defined(__AVX2__) || defined(__AVX512F__)
#include <immintrin.h>
#endif
#include "ftlib.h"
#include "ftparts.h"
#include "placeholder.h"

#include <platform.h>
#ifdef MSL_CORE_HOSTED
#include "platform/slippi.h"
#include "runtime/context.h"
#include "runtime/fighter_pose.h"
#include "runtime/match.h"
#include "runtime/source_state.h"
#include "runtime/subsystem_profile.h"
#include "inlines.h"
#include "ftwalkcommon.h"
#include "ftwaitanim.h"
#include "ftCommon/ftCo_DownSpot.h"
#include "ftCommon/ftCo_AirCatch.h"
#include "ftCommon/ftCo_AttackAir.h"
#include "ftCommon/ftCo_EscapeAir.h"
#include "ftCommon/ftCo_Fall.h"
#include "ftCommon/ftCo_FallAerial.h"
#include "ftCommon/ftCo_ItemParasolOpen.h"
#include "ftCommon/ftCo_JumpAerial.h"
#include "ftCommon/ftCo_SpecialAir.h"
#include "ftPeach/ftPe_Float.h"
#endif

#include "cm/camera.h"
#include "db/db.h"
#include "ef/efasync.h"
#include "ft/ft_0881.h"
#include "ft/ft_0892.h"
#include "ft/ft_0C31.h"
#include "ft/ft_0C88.h"
#include "ft/ft_0C8C.h"
#include "ft/ft_0DF0.h"
#include "ft/ftafterimage.h"
#include "ft/ftchangeparam.h"
#include "ft/ftCo_800C7CA0.h"
#include "ft/ftcolanim.h"
#include "ft/ftdata.h"
#include "ft/ftdevice.h"
#include "ft/ftmaterial.h"
#include "ft/ftmetal.h"
#include "ft/types.h"

#include "ftCommon/forward.h"

#include "ftCommon/ftCo_09F4.h"
#include "ftCommon/ftCo_0A01.h"
#include "ftCommon/ftCo_0C35.h"
#include "ftCommon/ftCo_Attack100.h"
#include "ftCommon/ftCo_Bury.h"
#include "ftCommon/ftCo_Damage.h"
#include "ftCommon/ftCo_DamageFall.h"
#include "ftCommon/ftCo_FallSpecial.h"
#include "ftCommon/ftCo_HammerWait.h"
#include "ftCommon/ftCo_ItemThrow.h"
#include "ftCommon/ftCo_Jump.h"
#include "ftCommon/ftCo_KinokoGiantEnd.h"
#include "ftCommon/ftCo_KinokoGiantStart.h"
#include "ftCommon/ftCo_KinokoSmallEnd.h"
#include "ftCommon/ftCo_KinokoSmallStart.h"
#include "ftCommon/ftCo_Rebound.h"
#include "ftCommon/ftCo_ShieldBreakFly.h"
#include "ftCommon/ftCo_SpecialS.h"
#include "ftCrazyHand/ftCh_Init.h"
#include "ftCrazyHand/ftCh_Wait1_0.h"
#include "ftKirby/ftkirby.h"
#include "ftMasterHand/ftMh_Wait1_0.h"
#include "ftPeach/types.h"
#include "gm/gm_unsplit.h"
#include "gr/ground.h"
#include "gr/stage.h"
#include "if/ifmagnify.h"
#include "it/it_26B1.h"
#include "it/it_279C.h"
#include "it/item.h"
#include "lb/lb_00B0.h"
#include "lb/lb_00CE.h"
#include "lb/lbanim.h"
#include "lb/lbarchive.h"
#include "lb/lbshadow.h"
#include "lb/types.h"
#include "mp/mpcoll.h"
#include "mp/mplib.h"
#include "pl/pl_040D.h"
#include "pl/player.h"
#include "pl/plbonuslib.h"
#include "pl/pltrick.h"
#include "sfx/crowdsfx.h"

#include <common_structs.h>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>
#include <dolphin/os/OSError.h>
#include <baselib/controller.h>
#include <baselib/debug.h>
#include <baselib/gobj.h>
#include <baselib/gobjgxlink.h>
#include <baselib/gobjobject.h>
#include <baselib/gobjproc.h>
#include <baselib/gobjuserdata.h>
#include <baselib/jobj.h>
#include <baselib/lobj.h>

#ifdef MSL_CORE_HOSTED
#include "runtime/match.h"
#endif
#include <baselib/mtx.h>
#include <baselib/random.h>
#include <MetroTRK/intrinsics.h>
#include <MSL/math.h>
#include <MSL/math_ppc.h>
#include <MSL/trigf.h>

#if defined(MSL_NATIVE_INLINE_FMADDS) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("O2")
#endif

#ifndef MSL_CORE_HOSTED
extern struct UnkCostumeList CostumeListsForeachCharacter[FTKIND_MAX];
#endif

extern MotionState ftData_MotionStateList[ftCo_MS_Count];
extern MotionState* ftData_CharacterStateTables[FTKIND_MAX];

/// ==== fighter.c variables ====
/// =============================

const Vec3 Fighter_803B7488 = { 0.0f, 0.0f, 0.0f };
const Vec3 vec3_803B7494 = { 0.0f, 0.0f, 0.0f };

HSD_ObjAllocData fighter_alloc_data;
HSD_ObjAllocData fighter_dat_attrs_alloc_data;
HSD_ObjAllocData fighter_parts_alloc_data;
HSD_ObjAllocData fighter_dobj_list_alloc_data;
HSD_ObjAllocData fighter_x2040_alloc_data;
HSD_ObjAllocData fighter_x59C_alloc_data;

/// @todo verify that this is really a spawn number counter, then rename this
/// var globally
#ifndef MSL_CORE_HOSTED
u32 Fighter_804D64F8 = 0;
#else
#define Fighter_804D64F8 (msl_core_source_match_state()->fighter_spawn_counter)
#endif
#define g_spawnNumCounter Fighter_804D64F8

/// the following seems to be an array, initialized in reverse in
#ifndef MSL_CORE_HOSTED
struct Fighter_804D64FC_t* Fighter_804D64FC = NULL;
CrowdConfig* gCrowdConfig = NULL;
HSD_Joint* Fighter_804D6504 = NULL;
u8* Fighter_804D6508 = NULL;
u8* Fighter_804D650C = NULL;
UNK_T Fighter_804D6510 = NULL;
HSD_Joint* Fighter_804D6514 = NULL;
struct Fighter_804D6518_t* Fighter_804D6518 = NULL;
struct Fighter_804D651C_t* Fighter_804D651C = NULL;
struct Fighter_804D6520_t* Fighter_804D6520 = NULL;
struct Fighter_804D6524_t* Fighter_804D6524 = NULL;
struct Fighter_804D6528_t* Fighter_804D6528 = NULL;
struct Fighter_804D652C_t* Fighter_804D652C = NULL;
Vec2** Fighter_804D6530 = NULL;
struct Fighter_804D6534_t* Fighter_804D6534 = NULL;
struct Fighter_804D653C_t* Fighter_804D6538 = NULL;
struct Fighter_804D653C_t* Fighter_804D653C = NULL;
struct Fighter_804D6540_t** Fighter_804D6540 = NULL;
FighterPartsTable** ftPartsTable = NULL;
float* Fighter_804D6548 = NULL;
float (*Fighter_804D654C)[5] = NULL;
int** Fighter_804D6550 = NULL;
ftCommonData* p_ftCommonData;
#endif

void Fighter_800679B0(void)
{
    s32 i;

    /// @warning don't hardcode the allocation sizes
    HSD_ObjAllocInit(&fighter_alloc_data, sizeof(Fighter), /*align*/ 4);
    HSD_ObjAllocInit(&fighter_dat_attrs_alloc_data, /*size*/ 0x424,
                     /*align*/ 4);
    ft_800852B0();
#ifndef MSL_CORE_NATIVE
    Fighter_LoadCommonData();
#endif
    ft_8008549C();
#ifndef MSL_CORE_HOSTED
    // This owner initializes the scene light rig; the headless port has no
    // LObj graph and none of its writes are consumed by locomotion.
    ftCo_8009F4A4();
#endif
#ifndef MSL_CORE_HOSTED
    // This model supplies only the metal-fighter renderer's material.
    ftCo_800C8064();
    // This source owner only installs the alternate renderer material used by
    // ftMaterial_800BF2B8. The headless runtime has no fighter draw traversal.
    // refs/melee/src/melee/ft/ft_0C8C.c::ftCo_800C8F6C
    ftCo_800C8F6C(); ///< @todo &fighter_alloc_data+2, +3, +4 are not defined
                     ///< in the fighter.s
    // data section, how does this work?
#endif
#ifdef MSL_CORE_NATIVE
    // The source byte counts encode fixed arrays of 32-bit pointer-bearing
    // records. Preserve their element counts when native pointers widen.
    // refs/melee/src/melee/ft/{fighter.c::Fighter_800679B0,
    //   ftparts.c::ftParts_80074E58}
    HSD_ObjAllocInit(&fighter_parts_alloc_data,
                     FIGHTER_PARTS_ALLOC_COUNT * sizeof(FighterBone), 4);
    HSD_ObjAllocInit(&fighter_dobj_list_alloc_data,
                     FIGHTER_DOBJ_ALLOC_COUNT * sizeof(void*), 4);
    HSD_ObjAllocInit(&fighter_x2040_alloc_data,
                     FIGHTER_X2040_ALLOC_COUNT * sizeof(void*), 4);
#else
    HSD_ObjAllocInit(&fighter_parts_alloc_data, /*size*/ 0x8c0, /*align*/ 4);
    HSD_ObjAllocInit(&fighter_dobj_list_alloc_data, /*size*/ 0x1f0,
                     /*align*/ 4);
    HSD_ObjAllocInit(&fighter_x2040_alloc_data, /*size*/ 0x80, /*align*/ 4);
#endif

    g_spawnNumCounter = 1;

    for (i = 0; i < FTKIND_MAX; i++) {
        if (ftData_Table_Unk1[i]) {
            ftData_Table_Unk1[i]();
        }
    }
}

void Fighter_FirstInitialize_80067A84(void)
{
    Fighter_800679B0();
#ifndef MSL_CORE_NATIVE
    HSD_ObjAllocInit(&fighter_x59C_alloc_data, 0x8000, 0x20);
#endif
}

void Fighter_LoadCommonData(void)
{
    void** pData;
    lbArchive_LoadSymbols("PlCo.dat", (void**) &pData, "ftLoadCommonData",
                          MSL_LBARCHIVE_END);

    // copy 23 4-byte chunks from pData to p_ftCommonData in reverse order,
    // equivalent to this: for(i=0; i<23; i++)
    //   (&Fighter_804D64FC)[23-1-i] = pData[i];
    // loop unrolling doesn't work (only up to 8 elements)
#ifdef MSL_CORE_HOSTED
    memcpy(msl_core_fighter_common_data(), pData, sizeof(void*) * 23);
#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
    {
        MslSourceGameData* source = msl_bound.source_game_data;
        int kind;

        for (kind = 0; kind < FTKIND_MAX; ++kind) {
            struct Fighter_804D6540_t* desc = Fighter_804D6540[kind];
            int i;

            if (desc == NULL) {
                continue;
            }
            for (i = 0; i < desc->x4; ++i) {
                source->fighter.part_flags[kind][desc->x0[i].x0] = 1U << i;
            }
        }
    }
#endif
#else
    p_ftCommonData = pData[0]; // p_ftCommonData
    Fighter_804D6550 = pData[1];
    Fighter_804D654C = pData[2];
    Fighter_804D6548 = pData[3];
    ftPartsTable = pData[4];
    Fighter_804D6540 = pData[5];
    Fighter_804D653C = pData[6];
    Fighter_804D6538 = pData[7];
    Fighter_804D6534 = pData[8];
    Fighter_804D6530 = pData[9];
    Fighter_804D652C = pData[10];
    Fighter_804D6528 = pData[11];
    Fighter_804D6524 = pData[12];
    Fighter_804D6520 = pData[13];
    Fighter_804D651C = pData[14];
    Fighter_804D6518 = pData[15];
    Fighter_804D6514 = pData[16];
    Fighter_804D6510 = pData[17];
    Fighter_804D650C = pData[18];
    Fighter_804D6508 = pData[19];
    Fighter_804D6504 = pData[20];
    gCrowdConfig = pData[21];
    Fighter_804D64FC = pData[22];
#endif
}

void Fighter_UpdateModelScale(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    HSD_JObj* jobj = GET_JOBJ(gobj);
    Vec3 scale;
    float modelScale = ftCommon_GetModelScale(fp);

    if (fp->x34_scale.z != 1.0f) {
        scale.x = fp->x34_scale.z;
    } else {
        scale.x = modelScale;
    }

    scale.y = modelScale;
    scale.z = modelScale;

    HSD_JObjSetScale(jobj, &scale);
}

void Fighter_UnkInitReset_80067C98(Fighter* fp)
{
    Vec3 player_coords;
    float x, y, z;

    fp->x8_spawnNum = Fighter_NewSpawn_80068E40();
    Player_LoadPlayerCoords(fp->player_id, &player_coords);
    fp->facing_dir = Player_GetFacingDirection(fp->player_id);

    player_coords.x = fp->facing_dir * ftCommon_800804EC(fp) + player_coords.x;
    x = player_coords.x;
    fp->cur_pos.x = x;
    fp->prev_pos.x = x;

    y = player_coords.y;
    fp->cur_pos.y = y;
    fp->prev_pos.y = y;

    z = player_coords.z;
    fp->cur_pos.z = z;
    fp->prev_pos.z = z;

    fp->facing_dir1 = fp->facing_dir;
    fp->x34_scale.y = fp->x34_scale.x;

    fp->x2220_b5 = 0;
    fp->x2220_b6 = 0;

    fp->x200C = 0;
    fp->x2010 = 0;
    fp->x2008 = 0;

    fp->x2219_b1 = 0;
    fp->x2219_b2 = 0;
    fp->x2219_b3 = 0;
    fp->x2219_b4 = 0;
    fp->x221A_b5 = 0;
    fp->x221A_b6 = 0;
    fp->x221D_b2 = 0;
    fp->x221E_b7 = 0;
    fp->x2220_b7 = 0;
    fp->x2221_b4 = false;
    fp->x2221_b5 = false;
    fp->x2221_b6 = true;
    fp->x2221_b7 = false;

    fp->x61D = 255;

    fp->pos_delta.z = 0;
    fp->pos_delta.y = 0;
    fp->pos_delta.x = 0;
    fp->cur_anim_frame = 0;
    fp->x898_unk = 0;

    fp->frame_speed_mul = 1;
    fp->x8A0_unk = 1;
    fp->dmg.kb_applied = 0;
    fp->dmg.x18A4_knockbackMagnitude = 0;
    fp->dmg.x18A8 = 0;
    fp->dmg.x18ac_time_since_hit = -1;
    fp->dmg.armor0 = 0;
    fp->dmg.armor1 = 0;
    fp->x1828 = 0;

    fp->x221C_b6 = 0;

    fp->dmg.x18a0 = 0;
    fp->x1968_jumpsUsed = 0;
    fp->x1969_walljumpUsed = 0;
    fp->hitlag_mul = 0;
    fp->x2064_ledgeCooldown = 0;

    fp->dmg.x1830_percent = Player_GetDamage(fp->player_id);

    fp->dmg.x1838_percentTemp = 0;

    fp->dmg.x183C_applied = 0;
    fp->dmg.x18C0 = 0;

    fp->dmg.x18c4_source_ply = 6;
    fp->dmg.x18C8 = -1;
    fp->dmg.x18F0 = 0;
    fp->dmg.x18CC = 0;
    fp->dmg.x18D0 = -10;

    fp->x221F_b5 = 0;
    fp->x2221_b1 = 0;

    fp->dmg.x18F4 = 0;
    fp->dmg.x18F8 = 1;
    fp->dmg.x18fa_model_shift_frames = 0;
    fp->dmg.x18FD = 0;
    fp->dmg.x18FC = 0;
    fp->dmg.x1834 = 0;

    fp->x2222_b2 = 0;

    fp->dmg.x1840 = 0;

    fp->x2219_b5 = 0;
    fp->x2219_b6 = 0;
    fp->x2219_b7 = 0;
    fp->x221A_b0 = 0;
    fp->x221A_b1 = 0;

    fp->dmg.x1954 = 0;
    fp->dmg.x1958 = 0;

    fp->allow_sdi = 0;

    fp->dmg.x195c_hitlag_frames = 0;

    fp->x221A_b3 = 0;
    fp->x1960_vibrateMult = 1;
    fp->x1964 = 0;
    fp->dmg.x189C_unk_num_frames = 0;

    fp->x2220_b3 = 0;
    fp->x2220_b4 = 0;

    fp->dmg.x1914 = 0;
    fp->dmg.int_value = 0;
    fp->dmg.x191C = 0;
    fp->dmg.x1924 = 0;
    fp->dmg.x1928 = 0;

    fp->x2223_b5 = 0;

    fp->dmg.x1950 = 0;
    fp->dmg.x1948 = 0;

    fp->x2223_b4 = 0;

    fp->xF8_playerNudgeVel.y = 0;
    fp->xF8_playerNudgeVel.x = 0;
    fp->x100 = -1;

    fp->x2222_b7 = 0;
    fp->x2223_b0 = 0;
    fp->fall_fast = 0;
    fp->x2219_b0 = 0;

    fp->x20A0_accessory = 0;
    fp->throw_flags = 0;
    fp->cmd_timer = 0;
    fp->item_gobj = 0;
    fp->x1978 = 0;

    fp->x221E_b3 = 1;

    fp->x1984_heldItemSpec = 0;
    fp->x1988 = 0;
    fp->x198C = 0;

    fp->x2221_b0 = 0;

    fp->x1990 = 0;
    fp->x1994 = 0;

    fp->x221D_b6 = 0;
    fp->x221B_b5 = 0;

    fp->victim_gobj = 0;
    fp->x1A5C = 0;

    fp->x221B_b6 = 0;

    fp->target_item_gobj = 0;
    fp->x1A64 = 0;

    fp->x221B_b7 = 0;
    fp->x221C_b0 = 0;

    fp->x1064_thrownHitbox.owner = NULL;
    fp->x221C_u16_y = 0;
    fp->unk_gobj = NULL;
    fp->x221C_b5 = 0;

    fp->x2150 = fp->x2154 = fp->x2158 = fp->x215C = fp->x2160 = fp->x2144 =
        fp->x2148 = fp->x214C = -1;

    fp->x2168 = 0;
    fp->x2164 = 0;
    fp->x208C = 0;
    fp->x2090 = 0;
    fp->x2098 = 0;
    fp->x2092 = 0;
    fp->x2094 = 0;
    fp->shield_health = p_ftCommonData->x260_startShieldHealth;

    fp->x221A_b7 = 0;
    fp->x221B_b0 = 0;
    fp->x221B_b1 = 0;
    fp->x221B_b3 = 0;
    fp->x221B_b4 = 0;
    fp->x221C_b3 = 0;
    fp->x221C_b1 = 0;
    fp->x221C_b2 = 0;

    fp->x19A0_shieldDamageTaken = 0;
    fp->x19A4 = 0;
    fp->lightshield_amount = 0;
    fp->x19A8 = 0;
    fp->shield_unk0 = 0;
    fp->shield_unk1 = 0;
    fp->x19BC_shieldDamageTaken3 = 6;

    fp->x221F_b6 = false;
    fp->reflecting = false;
    fp->x2218_b4 = false;
    fp->ReflectAttr.x1A3C_damageOver = 0;
    fp->ReflectAttr.x1A2C_reflectHitDirection = 0;
    fp->x2218_b6 = false;
    fp->x2218_b7 = false;

    fp->AbsorbAttr.x1A40_absorbHitDirection = 0;

    fp->AbsorbAttr.x1A44_damageTaken = 0;
    fp->AbsorbAttr.x1A48_hitsTaken = 0;

    fp->x68C_transNPos.x = fp->x68C_transNPos.y = fp->x68C_transNPos.z = 0;
    fp->x6A4_transNOffset.x = fp->x6A4_transNOffset.y =
        fp->x6A4_transNOffset.z = 0;
    fp->lstick_angle = 0;

    fp->x6C0.x = fp->x6C0.y = fp->x6C0.z = 0;
    fp->x6D8.x = fp->x6D8.y = fp->x6D8.z = 0;

    fp->x209C = 0;
    fp->x2224_b1 = false;
    fp->death2_cb = NULL;
    fp->x2100 = -1;
    fp->x2101_bits_0to6 = 0;
    fp->accessory2_cb = NULL;
    fp->accessory3_cb = NULL;
    fp->death1_cb = NULL;
    fp->death3_cb = NULL;
    fp->x221E_b4 = true;
    fp->x197C = 0;

    fp->is_metal = false;
    fp->metal_timer = 0;
    fp->metal_health = 0;

    ftCo_800C88A0(fp);

    fp->x2227_b3 = false;
    fp->x2034 = 0;
    fp->x2038 = 0;
    fp->x1980 = 0;

    fp->x2224_b2 = fp->x2224_b3 = false;

    fp->x2224_b4 = false;
    fp->capture_timer = 0;
    fp->x2224_b5 = false;
    fp->x1A53 = 0;
    fp->x1A52 = 0;
    fp->wall_jump_input_timer = 254;
    fp->dmg.x1910 = 0;
    fp->x2225_b0 = false;
    fp->x2225_b2 = true;
    fp->x2225_b4 = false;
    ftCo_800DEEA8(fp->gobj);
    fp->dmg.x18BC = 0;
    fp->dmg.x18B8 = 0;
    fp->x2226_b2 = false;
    fp->x2170 = 0;
    fp->x2225_b6 = fp->x2225_b5;
    fp->dmg.x1908 = -1;
    fp->dmg.x190C = 0;
    fp->x2227_b4 = false;
    fp->smash_attrs.x2138_smashSinceHitbox = -1;
    fp->x213C = -1;
    fp->x2227_b5 = false;
    fp->x2228_b1 = false;
    fp->x2140 = 0.0f;
    fp->x2227_b6 = false;
    fp->x2180 = 6;
    fp->x2229_b4 = true;
}

void Fighter_UnkProcessDeath_80068354(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    Fighter_UnkInitReset_80067C98(fp);
    HSD_JObjSetTranslate(GET_JOBJ(gobj), &fp->cur_pos);

    ftCo_800D105C(gobj);
    ftCo_800C09B4(gobj);
    ftCommon_8007E2FC(gobj);
    ft_80088A50(fp);
    ft_800890BC(fp);
    ft_800892D4(fp);
    ft_80081B38(gobj);
    ft_80081938(gobj);

    if (fp->smash_attrs.x2135 == -1) {
        if (ft_80082A68(gobj) && !fp->x2229_b6) {
            ftCommon_8007D6A4(fp);
        } else {
            ftCommon_8007D5D4(fp);
        }
    } else {
        ftCommon_8007D5D4(fp);
    }
    ftCamera_80076064(fp);

    HSD_JObjSetTranslate(GET_JOBJ(gobj), &fp->cur_pos);
    Fighter_UnkApplyTransformation_8006C0F0(gobj);
    Fighter_UpdateModelScale(gobj);

    ftCo_800BFFAC(fp);
    ftCo_800C0074(fp);
    ftCo_800C8438(gobj);
    ftCo_800C89A0(gobj);
    ftCo_800C8FC4(gobj);
    ftColl_8007AFF8(gobj);
    ftColl_8007B0C0(gobj, 0);

    if (ftData_OnDeath[fp->kind]) {
        ftData_OnDeath[fp->kind](gobj);
    }

    ftCo_800A101C(fp, Player_GetCpuType(fp->player_id),
                  Player_GetCpuLevel(fp->player_id), 0);

    efAsync_QueueClear(&fp->x60C);
    ft_8007C17C(gobj);
    ft_8007C630(gobj);
}

void Fighter_UnkUpdateCostumeJoint_800686E4(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    HSD_JObj* jobj;

    fp->x108_costume_joint = CostumeListsForeachCharacter[fp->kind]
                                 .costume_list[fp->x619_costume_id]
                                 .joint;
    ftPartsPObjSetDefaultClass();
#ifdef MSL_CORE_NATIVE
    jobj = ftParts_HeadlessLoadMain(fp, fp->x108_costume_joint);
#else
    jobj = HSD_JObjLoadJoint(fp->x108_costume_joint);
#endif
    ftPartsPObjClearDefaultClass();
    ftParts_80073758(jobj);

    HSD_GObjObject_80390A70(gobj, HSD_GObj_804D7849, jobj);
}

void Fighter_UnkUpdateVecFromBones_8006876C(Fighter* fp)
{
    Vec3 vec;
    Vec3 vec2;
    HSD_JObj* jobj = fp->parts[ftParts_GetBoneIndex(fp, 2)].joint;

    HSD_JObjGetTranslation(jobj, &vec);

    fp->x1A6C = (vec.y / 8.55f);

    lb_8000B1CC(jobj, 0, &vec);
    lb_8000B1CC(fp->parts[ftParts_GetBoneIndex(fp, 1)].joint, 0, &vec2);
    fp->x1A70.x = vec2.x - vec.x;
    fp->x1A70.y = vec2.y - vec.y;
    fp->x1A70.z = vec2.z - vec.z;
}

void Fighter_ResetInputData_80068854(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    fp->input.lstick.x = fp->input.lstick.y = fp->input.lstick1.x =
        fp->input.lstick1.y = 0.0f;

    fp->input.cstick1.y = 0.0f;
    fp->input.cstick1.x = 0.0f;
    fp->input.cstick.y = 0.0f;
    fp->input.cstick.x = 0.0f;

    fp->input.x654 = 0.0f;
    fp->input.x650 = 0.0f;

    fp->input.x660 = 0;
    fp->input.x66C = 0;
    fp->input.x668 = 0;
    fp->input.held_inputs = 0;

    fp->x672_input_timer_counter = 0xFE;
    fp->x671_timer_lstick_tilt_y = 0xFE;
    fp->x670_timer_lstick_tilt_x = 0xFE;

    fp->x675 = 0xFE;
    fp->x674 = 0xFE;
    fp->x673 = 0xFE;

    fp->x678 = 0xFE;
    fp->x677_y = 0xFE;
    fp->x676_x = 0xFE;

    fp->x67B = 0xFE;
    fp->x67A_y = 0xFE;
    fp->x679_x = 0xFE;

    fp->x68B = 0xFF;
    fp->x68A = 0xFF;
    fp->x689 = 0xFF;
    fp->x688 = 0xFF;
    fp->x687 = 0xFF;
    fp->x686 = 0xFF;
    fp->x685 = 0xFF;
    fp->x684 = 0xFF;
    fp->x683 = 0xFF;

    fp->x680 = 0xFF;
    fp->x67F = 0xFF;

    fp->x682 = 0xFF;
    fp->x681 = 0xFF;

    fp->x67E = 0xFF;
    fp->x67D = 0xFF;
    fp->x67C = 0xFF;
}

static void Fighter_UnkInitLoad_80068914_Inner1(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    fp->input.x650 = fp->input.x654 = fp->input.cstick.x = fp->input.cstick.y =
        fp->input.cstick1.x = fp->input.cstick1.y = fp->input.lstick.x =
            fp->input.lstick.y = fp->input.lstick1.x = fp->input.lstick1.y =
                0.0f;

    fp->input.x660 = 0;
    fp->input.x66C = 0;
    fp->input.x668 = 0;
    fp->input.held_inputs = 0;

    fp->x679_x = fp->x67A_y = fp->x67B =

        fp->x676_x = fp->x677_y = fp->x678 =

            fp->x673 = fp->x674 = fp->x675 =

                fp->x670_timer_lstick_tilt_x = fp->x671_timer_lstick_tilt_y =
                    fp->x672_input_timer_counter = 0xFE;

    fp->x67C = fp->x67D = fp->x67E = fp->x681 = fp->x682 = fp->x67F =
        fp->x680 = fp->x683 = fp->x684 = fp->x685 = fp->x686 = fp->x687 =
            fp->x688 = fp->x689 = fp->x68A = fp->x68B = 0xFF;
}

void Fighter_UnkInitLoad_80068914(Fighter_GObj* gobj,
                                  struct plAllocInfo* argdata)
{
    Fighter* fp = GET_FIGHTER(gobj);
    s32 costume_id;
    fp->kind = argdata->internal_id;
    fp->player_id = argdata->slot;

    fp->x221F_b4 = argdata->b0;

    fp->x34_scale.x = Player_GetModelScale(fp->player_id);
    fp->x61C = argdata->x5;
    fp->x618_player_id = Player_GetPlayerId(fp->player_id);
    fp->x61A_controller_index = Player_GetControllerIndex(fp->player_id);
    fp->is_always_metal = Player_GetFlagsBit5(fp->player_id);
    fp->x2226_b3 = Player_GetFlagsBit6(fp->player_id);
    fp->x2226_b6 = Player_GetFlagsBit7(fp->player_id);
    fp->x2225_b5 = Player_GetMoreFlagsBit1(fp->player_id);
    fp->x2225_b7 = Player_GetMoreFlagsBit2(fp->player_id);
    fp->x2228_b3 = Player_GetMoreFlagsBit6(fp->player_id);
    fp->x2229_b1 = Player_GetFlagsAEBit0(fp->player_id);

    if (fp->x61A_controller_index > 4) {
        HSD_ASSERTREPORT(0x33C, 0, "fighter sub color num over!\n");
    }

    if (fp->x61A_controller_index != 0) {
        GXColor* color =
            &p_ftCommonData
                 ->x6DC_colorsByPlayer[fp->x61A_controller_index - 1];
        fp->x610_color_rgba[0].r = (color->r * color->a) / 0xff;
        fp->x610_color_rgba[0].g = (color->g * color->a) / 0xff;
        fp->x610_color_rgba[0].b = (color->b * color->a) / 0xff;
        fp->x610_color_rgba[0].a = color->a;
    }

    costume_id = Player_GetCostumeId(fp->player_id);
    if (costume_id >= CostumeListsForeachCharacter[fp->kind].numCostumes) {
        costume_id = 0;
    }

    fp->x619_costume_id = costume_id;
    fp->team = Player_GetTeam(fp->player_id);
    fp->gobj = gobj;
    fp->ft_data = gFtDataList[fp->kind];
    ftCo_800D0FA0(gobj);
    fp->x2CC = 0;
    fp->x2D0 = 0;
    fp->x18 = 0x155;
    fp->x1C_actionStateList = ftData_MotionStateList;
    fp->x20_actionStateList = ftData_CharacterStateTables[fp->kind];
    fp->x24 = fp->ft_data->xC;
    fp->x28 = fp->ft_data->x10;

    fp->input.x634 = 0.0f;
    fp->input.x630 = 0.0f;
    fp->input.x64C = 0.0f;
    fp->input.x648 = 0.0f;
    fp->input.x658 = 0.0f;
    fp->input.x664 = 0;

    Fighter_UnkInitLoad_80068914_Inner1(gobj);

    fp->x594_s32 = 0;
    fp->x21FC_flag.u8 = 1;

    fp->invisible = false;
    fp->x221E_b1 = 0;
    fp->x221E_b2 = 0;
    fp->x221F_b1 = 0;
    fp->x221F_b2 = 0;

    fp->x209A = 0;
    fp->x221E_b5 = 0;
    fp->x221F_b0 = 0;
    fp->x21EC = 0;

    fp->x221D_b3 = 0;
    fp->x221D_b4 = 0;

    fp->x221F_b3 = 0;

    fp->x2220_b0 = 0;

    fp->x2221_b2 = 0;

    fp->no_normal_motion = false;
    fp->x2229_b6 = 0;
    fp->no_kb = 0;

    fp->x222A_b0 = 0;
    fp->x222A_b1 = 0;

    fp->x2228_b5 = 0;
    fp->used_tether = false;

    fp->x2221_b3 = 0;

    fp->x2222_b0 = false;
    fp->can_multijump = false;
    fp->x2222_b4 = 0;
    fp->x2222_b5 = 0;
    fp->x2222_b6 = 0;

    fp->x2223_b1 = 0;

    fp->x40 = 0.0f;

    fp->can_walljump = false;

    fp->x60C = 0;

    fp->x2225_b3 = 0;
    fp->x2228_b2 = 0;

    fp->x2226_b0 = 0;
    fp->x2226_b1 = 0;

    fp->x2227_b0 = 0;
    fp->x2224_b0 = 0;

    fp->smash_attrs.x2135 = -1;
    fp->x2184 = NULL;

    fp->x2229_b3 = 0;
}

/// increments the spawn number, returns the spawn number value before
/// incrementing
u32 Fighter_NewSpawn_80068E40(void)
{
    u32 spawnNum = g_spawnNumCounter++;
    if (g_spawnNumCounter == 0) {
        g_spawnNumCounter = 1;
    }
    return spawnNum;
}

void Fighter_80068E64(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (stage_info.internal_stage_id == 0x1B) {
        fp->x34_scale.z = p_ftCommonData->x7E4_scaleZ;
    } else {
        fp->x34_scale.z = 1.0f;
    }
}

static void Fighter_Create_Inline2(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    if (!fp->no_normal_motion) {
        fp->x2EC = lbAnim_8001E8F8(ftData_80085E50(fp, 0x23));
        if (!fp->x2228_b2) {
            fp->x2DC = lbAnim_8001E8F8(ftData_80085E50(fp, 7));
            fp->x2E0 = lbAnim_8001E8F8(ftData_80085E50(fp, 8));
            fp->x2E4 = lbAnim_8001E8F8(ftData_80085E50(fp, 9));
            fp->x2E8 = lbAnim_8001E8F8(ftData_80085E50(fp, 0x25));
        }
    }
}

#ifdef MSL_CORE_NATIVE
static void Fighter_HeadlessMarkPoseCold(HSD_JObj* jobj)
{
    HSD_JObj* child;

    if (jobj == NULL) {
        return;
    }
    jobj->flags |= JOBJ_MSL_GAMEPLAY_COLD;
    if (!(jobj->flags & JOBJ_INSTANCE)) {
        for (child = jobj->child; child != NULL; child = child->next) {
            Fighter_HeadlessMarkPoseCold(child);
        }
    }
}

static void Fighter_HeadlessRemoveColdPoseAnim(HSD_JObj* jobj)
{
    HSD_JObj* child;

    if (jobj == NULL) {
        return;
    }
    if (jobj->flags & JOBJ_MSL_GAMEPLAY_COLD) {
        HSD_JObjRemoveAnimAll(jobj);
        return;
    }
    if (!(jobj->flags & JOBJ_INSTANCE)) {
        for (child = jobj->child; child != NULL; child = child->next) {
            Fighter_HeadlessRemoveColdPoseAnim(child);
        }
    }
}

static void Fighter_HeadlessPrunePose(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    const u8* live_parts = ftParts_HeadlessGameplayMask(fp->kind);
    HSD_JObj* roots[] = { GET_JOBJ(gobj), fp->x8AC_animSkeleton };
    int part_count;
    int root;
    int part;

    for (root = 0; root < ARRAY_SIZE(roots); ++root) {
        Fighter_HeadlessMarkPoseCold(roots[root]);
    }
    part_count = ftPartsTable[fp->kind]->parts_num;
    // ftParts_SetupParts enforces the source MAX_FT_PARTS=140 bound; the
    // admission table has one byte for every source-supported part id.
    for (part = 0; part < part_count; ++part) {
        if (!live_parts[part]) {
            continue;
        }
        if (fp->parts[part].joint != NULL) {
            fp->parts[part].joint->flags &= ~JOBJ_MSL_GAMEPLAY_COLD;
        }
        if (fp->parts[part].x4_jobj2 != NULL) {
            fp->parts[part].x4_jobj2->flags &= ~JOBJ_MSL_GAMEPLAY_COLD;
        }
    }
    for (root = 0; root < ARRAY_SIZE(roots); ++root) {
        Fighter_HeadlessRemoveColdPoseAnim(roots[root]);
    }
}
#endif

Fighter_GObj* Fighter_Create(struct plAllocInfo* input)
{
    Fighter_GObj* gobj;
    Fighter* fp;
#ifndef MSL_CORE_HOSTED
    HSD_JObj* jobj;
#endif

    gobj = GObj_Create(HSD_GOBJ_CLASS_FIGHTER, 8, 0);
#ifndef MSL_CORE_HOSTED
    GObj_SetupGXLink(gobj, &ftDrawCommon_80080E18, 5U, 0U);
#endif
    fp = HSD_ObjAlloc(&fighter_alloc_data);
    fp->dat_attrs_backup = HSD_ObjAlloc(&fighter_dat_attrs_alloc_data);
#ifdef MSL_CORE_HOSTED
    GObj_InitUserData(gobj, 4U, NULL, fp);
#else
    GObj_InitUserData(gobj, 4U, &Fighter_Unload_8006DABC, fp);
#endif
    ftData_8008572C(input->internal_id);
    Fighter_UnkInitLoad_80068914(gobj, input);
#ifndef MSL_CORE_HOSTED
    efAsync_LoadSync(ftData_UnkBytePerCharacter[fp->kind]);
#endif
    ftData_80085820(fp->kind, fp->x619_costume_id);

#ifdef MSL_CORE_NATIVE
    // Allocate the source FighterBone table before the compact loader so it
    // can preserve original part ids while omitting cold descriptor subtrees.
    // refs/melee/src/melee/ft/ftparts.c::{ftParts_80074E58,
    //   ftParts_SetupParts}
    ftParts_80074E58(fp);
#endif
    Fighter_UnkUpdateCostumeJoint_800686E4(gobj);

    ftData_80085B10(fp);
#ifndef MSL_CORE_NATIVE
    ftParts_80074E58(fp);
#endif
    ftParts_SetupParts(gobj);
#ifndef MSL_CORE_HOSTED
    // Costume MObj/TObj animation is renderer-only. The gameplay skeleton and
    // Figa animation owners are initialized by the surrounding calls.
    // refs/melee/src/melee/ft/ftanim.c::ftAnim_80070308
    ftAnim_80070308(gobj);
#endif
    ftCo_800C884C(gobj);

    Fighter_80068E64(gobj);

    ftParts_800749CC(gobj);
    ftAnim_8007077C(gobj);
    ftCo_8009CF84(fp);
    ftAnim_8006FE48(gobj);

    Fighter_UnkUpdateVecFromBones_8006876C(fp);

#ifndef MSL_CORE_HOSTED
    ftCo_8009F578(fp);
#endif

    if (ftData_OnLoad[fp->kind]) {
        ftData_OnLoad[fp->kind](gobj);
    }

    Fighter_Create_Inline2(gobj);

    ftColl_8007B320(gobj);
#ifdef MSL_CORE_NATIVE
    // The immutable ftParts admission table closes every gameplay consumer
    // over its skeleton ancestors. Make the remaining presentation-only
    // subtrees cold after source initialization.
    Fighter_HeadlessPrunePose(gobj);
#endif
#ifdef MSL_CORE_HOSTED
    ftCo_HeadlessPruneDynamics(fp);
    // Retain the source camera subject and callback slot: the renderer itself
    // is headless, but ftLib_80086A8C publishes gameplay-visible x221F_b0 from
    // the updated subject. See runtime/camera.c.
    fp->x890_cameraBox = Camera_80029020();
    ftCamera_80076064(fp);
    // The roster runs as a unit at the fighter link in each HSD phase.
    Fighter_UnkProcessDeath_80068354(gobj);
    // Preserve the retail inactive half of a Sheik/Zelda pair. Presentation
    // setup remains omitted above, but transformation ownership is gameplay:
    // the secondary entity must enter Sleep rather than the versus Entry
    // state or it remains scheduled/collidable beside the active fighter.
    // refs/melee/src/melee/ft/fighter.c::Fighter_Create
    if (input->has_transformation) {
        ftCo_800BFD04(gobj);
    } else if (Player_GetFlagsBit3(fp->player_id) != 0) {
        ftCo_800C61B0(gobj);
    } else {
        ftCommon_8007D92C(gobj);
    }
#else
    fp->x890_cameraBox = Camera_80029020();

    jobj = GET_JOBJ(gobj);
    lbShadow_8000ED54(&fp->x20A4, jobj);
    HSD_GObj_SetupProc(gobj, &Fighter_8006A1BC, 0);
    HSD_GObj_SetupProc(gobj, &Fighter_8006A360, 1);
    HSD_GObj_SetupProc(gobj, &Fighter_8006ABA0, 2);
    HSD_GObj_SetupProc(gobj, &Fighter_Spaghetti_8006AD10, 3);
    HSD_GObj_SetupProc(gobj, &Fighter_procUpdate, 4);
    HSD_GObj_SetupProc(gobj, &Fighter_procMap, 6);
    HSD_GObj_SetupProc(gobj, &Fighter_8006C5F4, 7);
    HSD_GObj_SetupProc(gobj, &Fighter_CallAcessoryCallbacks_8006C624, 8);
    HSD_GObj_SetupProc(gobj, &Fighter_8006C80C, 9);
    HSD_GObj_SetupProc(gobj, &Fighter_UnkProcessGrab_8006CA5C, 0xC);
    HSD_GObj_SetupProc(gobj, &Fighter_8006CB94, 0xD);
    HSD_GObj_SetupProc(gobj, &Fighter_ProcessHit_8006D1EC, 0xE);
    HSD_GObj_SetupProc(gobj, &Fighter_8006D9AC, 0x10);
    HSD_GObj_SetupProc(gobj, &Fighter_UnkCallCameraCallback_8006D9EC, 0x12);
    HSD_GObj_SetupProc(gobj, &Fighter_8006DA4C, 0x16);
    Fighter_UnkProcessDeath_80068354(gobj);

    if (fp->kind == FTKIND_MASTERH) {
        ftMh_MS_341_8014FE10(gobj);
    } else if (fp->kind == FTKIND_CREZYH) {
        ftCh_Init_80155FCC(gobj);
    } else if (input->has_transformation) {
        ftCo_800BFD04(gobj);
    } else if (Player_GetFlagsBit3(fp->player_id) != 0) {
        ftCo_800C61B0(gobj);
    } else {
        if (!fp->no_normal_motion) {
            ftCommon_8007D92C(gobj);
        } else {
            HSD_ASSERTREPORT(1065, 0, "ellegal flag fp->no_normal_motion\n");
        }
    }
#endif
    // Source Fighter_Create freezes physical input until the VS countdown's
    // completion callback releases every fighter. Keep this outside the
    // hosted presentation split: x221D_b4 is gameplay state consumed by
    // Fighter_Spaghetti_8006AD10.
    ftLib_800867E8(gobj);
    return gobj;
}

void Fighter_ChangeMotionState(Fighter_GObj* gobj, FtMotionId msid,
                               MotionFlags flags, f32 anim_start,
                               f32 anim_speed, f32 anim_blend,
                               Fighter_GObj* arg3)
{
    HSD_JObj* jobj = GET_JOBJ(gobj);
    Fighter* fp = GET_FIGHTER(gobj);
    MotionState* new_motion_state;
    struct Fighter_WaitAnimData* unk_struct_x18;
    s32 bone_index;
    u8(*unk_byte_ptr)[2];
    bool animflags_bool;
    union Struct2070 x2070;

    fp->motion_id = msid;
    fp->facing_dir1 = fp->facing_dir;

    HSD_JObjSetTranslate(jobj, &fp->cur_pos);
    efAsync_QueueFlush(gobj, &fp->x60C);

    if ((flags & Ft_MF_SkipHit) == 0) {
        if (fp->x2219_b3 != 0) {
            ftColl_8007AFF8(gobj);
        }
        if (fp->x2219_b4 != 0) {
            ft_8007C114(gobj);
        }
    }

    if ((flags & Ft_MF_SkipThrowException) == 0) {
        fp->x1064_thrownHitbox.owner = NULL;
    }

    if ((flags & Ft_MF_KeepColAnimHitStatus) == 0) {
        if (fp->x1988 != 0) {
            ftColl_8007B62C(gobj, 0);
        }
        if (fp->x221A_b5 != 0) {
            ftColl_8007B0C0(gobj, 0);
        }
    }

    if (fp->x221A_b6 != 0) {
        ftColl_8007B4E0(gobj);
    }

    if (((flags & Ft_MF_SkipModel) == 0) && (fp->x221D_b2 != 0U)) {
        ftParts_80074A8C(gobj);
    }

    if (((flags & Ft_MF_SkipMatAnim) == 0) && ((fp->x221E_b7) != 0)) {
        ftAnim_80070654(gobj);
    }

    if (!(flags & Ft_MF_SkipParasol)) {
        fp->x2221_b4 = false;
        if ((ftGetParasolStatus(gobj) != -1) &&
            (ftGetParasolStatus(gobj) != 6))
        {
            ftCommon_8007E83C(gobj, 6, 0.0f);
        }
    }

    ftAnim_80070F28(gobj);
    ftAnim_80070E74(gobj);
    ftCommon_8007ECD4(fp, 7);
    ftCommon_8007ECD4(fp, 8);
    ftCommon_8007ECD4(fp, 0x24);

    if ((flags & Ft_MF_SkipRumble) == 0) {
        ftCommon_8007ECD4(fp, 1);
        ftCommon_8007ECD4(fp, 0x19);
    }

    if (((flags & Ft_MF_KeepColAnimPartHitStatus) == 0) &&
        (fp->x2221_b1 != 0U))
    {
        ftColl_8007B6EC(gobj);
        ftColl_8007B760(gobj, p_ftCommonData->x134);
        fp->x2221_b1 = 0;
    }
    ftCommon_8007E2F4(fp, 0);

    if (fp->dmg.x18F4 != 0) {
        fp->dmg.x18F4 = 0;
        fp->x2220_b4 = 0;
    }

    if ((flags & Ft_MF_Unk19) == 0) {
        fp->x2222_b2 = 0;
    }

    if ((flags & Ft_MF_SkipMetalB) == 0) {
        fp->x2223_b4 = 0;
    }

    if ((flags & Ft_MF_Unk27) == 0) {
        fp->x2227_b2 = 0;
    }

    if (((flags & Ft_MF_SkipHitStun) == 0) && (fp->x221C_b6 != 0U)) {
        fp->x221C_b6 = 0;
        fp->x2098 = p_ftCommonData->x4CC;
    }

    fp->x221F_b3 = 0;
    fp->x2219_b1 = 0;
    fp->x2219_b2 = 0;

    fp->dmg.x182c_behavior = 1.0f;
    fp->dmg.kb_applied = 0.0f;
    fp->dmg.x18A8 = 0.0f;
    fp->dmg.armor1 = 0.0f;
    fp->dmg.x18a0 = 0.0f;

    fp->x221A_b7 = 0;
    fp->x221B_b0 = 0;
    fp->x221C_b3 = 0;

    fp->shield_unk0 = 0.0f;
    fp->shield_unk1 = 0.0f;

    fp->x221D_b5 = 0;
    fp->reflecting = false;
    fp->x2218_b6 = 0;
#ifdef MSL_CORE_HOSTED
    // Recorded Gecko hook at GALE01 0x80069774 clears the interrupt bit.
    if (fp->allow_interrupt && msl_slippi_patch(MSL_PATCH_RESET_INTERRUPT)) {
        fp->allow_interrupt = false;
    }
#endif
    fp->x221C_b4 = 0;

    fp->x1A6A = 0;

    fp->x221D_b7 = 0;
    fp->invisible = false;
    fp->x221E_b1 = 0;
    fp->x221E_b2 = 0;
    fp->x221F_b1 = 0;
    fp->x221E_b5 = 0;
    fp->x221E_b6 = 0;
    fp->x2220_b3 = 0;
    fp->x2220_b7 = 0;

    fp->x209C = 0;

    fp->x2223_b0 = 0;
    fp->x2222_b3 = 0;
    fp->x2224_b5 = 0;
    fp->x2225_b1 = 0;
    fp->x2225_b4 = 0;

    mpClearFloorSkip(&fp->coll_data);

    ftCo_800DEEA8(gobj);

    fp->smash_attrs.x2138_smashSinceHitbox = -1.0f;
    fp->x2224_b4 = false;

    if ((flags & Ft_MF_SkipItemVis) == 0) {
        fp->x221E_b3 = 1;
    } else if (fp->x221E_b3 == 0U) {
        ftCommon_8007F578(gobj);
    }

    if ((flags & Ft_MF_SkipModelPartVis) == 0) {
        fp->x221E_b4 = 1;
    }

    if ((flags & Ft_MF_SkipModelFlags) == 0) {
        fp->x2225_b2 = 1;
    }

    if ((flags & Ft_MF_KeepFastFall) == 0) {
        fp->fall_fast = 0;
    }

    if ((flags & Ft_MF_SkipColAnim) == 0) {
        ftCo_800C0134(fp);
    }

    if (((flags & Ft_MF_KeepGfx) == 0) && (fp->x2219_b0 != 0U)) {
        ftCommon_8007DB24(gobj);
    }

    if (((flags & Ft_MF_KeepAccessory) == 0) &&
        ((u32) fp->x20A0_accessory != 0U))
    {
        HSD_JObjRemoveAll(fp->x20A0_accessory);
        fp->x20A0_accessory = 0U;
    }

    if (fp->ground_or_air == GA_Ground) {
        if (fp->kind == FTKIND_PEACH) {
            fp->fv.pe.has_float = true;
        }
        fp->x2221_b5 = false;
        fp->x2221_b7 = true;
        fp->x2221_b6 = true;
        fp->x2224_b1 = false;
        fp->x2227_b1 = false;
        fp->x213C = -1;

        if (fp->x2227_b4 != 0U) {
            pl_8003FE1C(fp->player_id, fp->x221F_b4);
            fp->x2227_b4 = false;
        }
        fp->x2227_b5 = false;
        pl_80040330(fp->player_id, fp->x221F_b4, fp->x2140);
        fp->x2140 = 0;
        fp->used_tether = false;
        fp->x2180 = 6;
    }

    if ((msid != 0xE) && (msid != 0xF) && (msid != 0x10) && (msid != 0x11)) {
        fp->hitlag_mul = 0.0f;
    }

    if ((flags & Ft_MF_KeepSfx) == 0) {
        ft_80088884(fp);
        ft_800888E0(fp);
        ft_800887CC(fp);
    }

    if ((flags & Ft_MF_KeepSwordTrail) == 0) {
        fp->x2100 = -1;
    }
    if ((flags & Ft_MF_SkipNametagVis) == 0) {
        fp->x209A = 0;
    }

    fp->x2222_b7 = 0;

    if ((flags & Ft_MF_UnkUpdatePhys) != 0) {
        fp->x100 = 0.0f;
    } else {
        fp->x100 = -1.0f;
    }

    if ((flags & Ft_MF_Unk24) == 0) {
        fp->x221C_u16_y = 0;
    }

    fp->lstick_angle = 0.0f;

    ftPartSetRotX(fp, 0, 0.0F);
    ftPartSetRotY(fp, 0, (M_PI_2 * fp->facing_dir));
    ftPartSetRotZ(fp, 0, 0.0F);

    if (msid >= fp->x18) {
        new_motion_state = &fp->x20_actionStateList[(msid - fp->x18)];
    } else {
        new_motion_state = &fp->x1C_actionStateList[msid];
    }

    if (fp->ground_or_air == GA_Ground) {
        if ((flags & 0x40) == 0) {
            if (MotionState_Flag(new_motion_state, 1) &&
                fp->dmg.x18C8 == -1)
            {
                if (p_ftCommonData->x814 > 0) {
                    fp->dmg.x18C8 = p_ftCommonData->x814;
                } else {
                    fp->dmg.x18C8 = 1;
                }
            }
        }
    }

    {
        // load in the union.
        x2070 = fp->x2070;
        ft_800890D0(fp, MotionState_MoveId(new_motion_state));
        ft_800895E0(fp, new_motion_state->x4_flags);
        fp->x2225_b3 = MotionState_Flag(new_motion_state, 0);

        if (fp->x2226_b4) {
            if (fp->x2070.x2071_b5) {
                ftCo_800C8B2C(fp, 0x7E, 0);
            }
            if (fp->x2070.x2071_b6) {
                ftCo_800C8B2C(fp, 0x7F, 0);
            }
        }

        if (fp->x21EC != NULL) {
            fp->x21EC(gobj);
            fp->x21EC = NULL;
        }

        if (!(flags & Ft_MF_SkipAttackCount)) {
            pl_80037C60(gobj, x2070.x2070_int);
        }

        fp->anim_id = new_motion_state->anim_id;
        fp->frame_speed_mul = anim_speed;
        fp->x8A0_unk = anim_speed;

        fp->cur_anim_frame = (anim_start - fp->frame_speed_mul);
        fp->x898_unk = 0.0f;

        if (Fighter_AnimFlag(fp, 0) || Fighter_AnimFlag(fp, 5)) {
            animflags_bool = true;
        } else {
            animflags_bool = false;
        }

        if (fp->anim_id != -1) {
            Vec3 translation;
            Quaternion quat;

            bone_index = Fighter_AnimBoneIndex(fp);

            if ((flags & Ft_MF_FreezeState) != 0) {
                fp->x2223_b0 = 1;
                fp->x104 = 0x14;
                fp->frame_speed_mul = 0.0f;
                anim_speed = 0.0f;
            }

            if (arg3 != NULL) {
                unk_struct_x18 =
                    &((Fighter*) arg3->user_data)->x24[fp->anim_id];
                unk_byte_ptr = &((Fighter*) arg3->user_data)->x28[fp->anim_id];
            } else {
                unk_struct_x18 = &fp->x24[fp->anim_id];
                unk_byte_ptr = &fp->x28[fp->anim_id];
            }
            fp->x594_s32 = unk_struct_x18->x10_animCurrFlags;
            ftCo_8009E7B4(fp, unk_byte_ptr);
            if ((flags & Ft_MF_SkipAnim) == 0) {
                if (arg3 != 0U) {
                    ftData_80085CD8(fp, GET_FIGHTER(arg3), fp->anim_id);
                    ftColl_8007B8CC(fp, arg3);
                } else {
                    ftData_80085CD8(fp, fp, fp->anim_id);
                }
                fp->x3E4_fighterCmdScript.u =
                    (union CmdUnion*) unk_struct_x18->xC;
                fp->x3E4_fighterCmdScript.loop_count = 0;

#if defined(MSL_NATIVE_POSE) && defined(__AVX512F__)
                if (!anim_start && anim_speed == 1 && fp->x590 &&
                    (anim_blend == -1 ||
                     (!anim_blend && !(*unk_byte_ptr)[0])) &&
                    msl_enter_pose(fp, gobj))
                    goto msl_entered;
#endif
                if (anim_start) {
                    if (fp->x590 != 0U) {
                        ftAnim_8006EBE8(gobj, anim_start - anim_speed,
                                        anim_speed,
                                        (anim_blend == -1.0f) ? 0.0f
                                        : (anim_blend) ? anim_blend
                                                       : (*unk_byte_ptr)[0]);
                    }
                    ftAnim_8006E9B4(gobj);
                    if (Fighter_AnimFlag(fp, 0)) {
                        fp->x6B0.x = fp->x6B0.y = fp->x6B0.z = 0.0F;
                        fp->x6A4_transNOffset.x = fp->x6A4_transNOffset.y =
                            fp->x6A4_transNOffset.z = 0.0F;
                        fp->x698 = fp->x68C_transNPos;
                    }

                    if (Fighter_AnimFlag(fp, 5)) {
                        fp->x6E4.x = fp->x6E4.y = fp->x6E4.z = 0.0F;
                        fp->x6D8.x = fp->x6D8.y = fp->x6D8.z = 0.0F;
                        fp->x6CC = fp->x6C0;
                    }
                    fp->x3E4_fighterCmdScript.timer = -anim_start;
                } else {
                    if (fp->x590 != 0U) {
                        ftAnim_8006EBE8(gobj, anim_start, anim_speed,
                                        (anim_blend == -1.0f) ? 0.0f
                                        : (anim_blend) ? anim_blend
                                                       : (*unk_byte_ptr)[0]);
                    }
                    fp->x3E4_fighterCmdScript.timer = 0.0f;
                }

                ftAnim_8006E9B4(gobj);
#if defined(MSL_NATIVE_POSE) && defined(__AVX512F__)
            msl_entered:
#endif
                if ((bone_index != 0) && (*unk_byte_ptr)[0] != 0U) {
                    HSD_JObj* temp_joint = fp->parts[bone_index].x4_jobj2;

                    HSD_JObjGetTranslation(temp_joint, &translation);
                    HSD_JObjSetTranslate(fp->parts[bone_index].joint,
                                         &translation);
                    HSD_JObjGetRotation(temp_joint, &quat);
                    ftParts_JObjSetRotation(fp->parts[bone_index].joint,
                                            &quat);
                }

                if (Fighter_AnimFlag(fp, 0)) {
                    if (!anim_start) {
                        float c = 0.0f;
                        fp->x6B0.x = fp->x6B0.y = fp->x6B0.z = c;
                        fp->x6A4_transNOffset.x = fp->x6A4_transNOffset.y =
                            fp->x6A4_transNOffset.z = c;
                        fp->x698 = fp->x68C_transNPos;
                    } else if (((flags & Ft_MF_SkipAnimVel) == 0) &&
                               (fp->ground_or_air == GA_Ground))
                    {
                        float temp_vel =
                            fp->x6A4_transNOffset.z * fp->facing_dir;
                        fp->self_vel.x = temp_vel;
                        fp->gr_vel = temp_vel;
                    }
                }

                if (Fighter_AnimFlag(fp, 5)) {
                    if (!anim_start) {
                        float c = 0.0f;
                        fp->x6E4.x = fp->x6E4.y = fp->x6E4.z = c;
                        fp->x6D8.x = fp->x6D8.y = fp->x6D8.z = c;
                        fp->x6CC = fp->x6C0;
                    } else if (((flags & Ft_MF_SkipAnimVel) == 0) &&
                               (fp->ground_or_air == GA_Ground))
                    {
                        float temp_vel = fp->x6D8.z * fp->facing_dir;
                        fp->self_vel.x = temp_vel;
                        fp->gr_vel = temp_vel;
                    }
                }
                if ((flags & Ft_MF_UpdateCmd) != 0) {
                    ftAction_8007349C(gobj);
                } else if (anim_start) {
                    ftAction_80073354(gobj);
                } else {
                    ftCo_800C0408(gobj);
                    ftAction_80073240(gobj);
                }
            } else {
                fp->anim_id = -1;
            }
        }

        if (fp->anim_id == -1) {
            fp->x594_s32 = 0;
            ftAnim_80070758(jobj);
            ftAnim_80070758(fp->x8AC_animSkeleton);
            fp->x3E4_fighterCmdScript.u = NULL;
            fp->x8A4_animBlendFrames = 0;
            fp->x8A8_anim_frame = 0;
        }

        if (animflags_bool) {
            if (!Fighter_AnimFlag(fp, 0) && !Fighter_AnimFlag(fp, 0)) {
                !fp;
                ftCommon_ClampGrVel(fp,
                                    fp->co_attrs.dash_run_terminal_velocity);
            }
        }

        fp->anim_cb = new_motion_state->anim_cb;
#ifdef MSL_CORE_HOSTED
        fp->msl_action = new_motion_state;
#else
        fp->input_cb = new_motion_state->input_cb;
        fp->cam_cb = new_motion_state->cam_cb;
#endif
        fp->phys_cb = new_motion_state->phys_cb;
        fp->coll_cb = new_motion_state->coll_cb;

        fp->accessory1_cb = NULL;
        fp->accessory4_cb = NULL;
        fp->deal_dmg_cb = NULL;
        fp->shield_hit_cb = NULL;
        fp->reflect_hit_cb = NULL;
        fp->hitlag_cb = NULL;
        fp->x21CC = NULL;
        fp->post_hitlag_cb = NULL;
        fp->pre_hitlag_cb = NULL;
        fp->take_dmg_cb = NULL;
        fp->take_dmg_2_cb = NULL;
        fp->hurtbox_detect_cb = NULL;
        fp->x21F8 = NULL;
        fp->death2_cb = NULL;
    }
}

static __attribute__((noinline)) void msl_expire(Fighter* fp)
{
    HSD_GObj* gobj = fp->gobj;
    if (fp->dmg.x1954 > 0.0f) {
        fp->dmg.x1954 -= 1.0f;
        if (fp->dmg.x1954 <= 0.0f) {
            fp->dmg.x1954 = 0.0f;
            if (!fp->allow_sdi && !fp->x2219_b7) {
                Fighter_8006D10C(gobj);
            }
        }
    }

    if (fp->x221A_b1) {
        Fighter_8006CFE0(gobj);
        fp->x221A_b1 = 0;
    }

    if (fp->dmg.x195c_hitlag_frames > 0.0f) {
        fp->dmg.x195c_hitlag_frames -= 1.0f;
        if (fp->dmg.x195c_hitlag_frames <= 0.0f) {
            fp->dmg.x195c_hitlag_frames = 0.0f;
            if (fp->x221A_b3) {
                ftCo_80090718(fp);
                fp->x221A_b3 = 0;
            }
            if ((!fp->dmg.x1954) && !fp->x2219_b7) {
                Fighter_8006D10C(gobj);
            }
            fp->allow_sdi = 0;
        }
    }
    ftCo_800C37A0(gobj);

    while (fp->x200C != 0) {
        Fighter_SuperMushroomApply(gobj);
        fp->x200C--;
    }

    while (fp->x2010 != 0) {
        Fighter_PoisonMushroomApply(gobj);
        fp->x2010--;
    }
}

// Fighter_8006A1BC
static inline void msl_tick_hitlag(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (fp->x221F_b3)
        return;
    if (__builtin_expect((fp->dmg.x1954 > 0.0f) |
                         (fp->dmg.x195c_hitlag_frames > 0.0f) |
                         fp->x221A_b1 | fp->dmg.x18F4 | fp->x200C | fp->x2010, 0))
        msl_expire(fp);
    ft_800819A8(gobj);
    fp->x2219_b6 = fp->x2219_b5;
}

static __attribute__((noinline)) void msl_tick_status(Fighter* fp)
{
    HSD_GObj* gobj = fp->gobj;
    if (fp->x1990) {
        fp->x1990--;
        if (fp->x1990 == 0 && !fp->x2221_b0) {
            fp->x198C = fp->x1994 != 0 ? 1 : 0;

            if (ftCo_800C0694(fp) == 9) {
                ftCo_800C0200(fp, 9);
            }
        }
    }

    if (fp->x1994) {
        fp->x1994--;
        if (fp->x1994 == 0) {
            fp->x198C = (fp->x2221_b0 || fp->x1990 != 0) ? 2 : 0;

            if (ftCo_800C0694(fp) == 9) {
                ftCo_800C0200(fp, 9);
            }
        }
    }

    if (fp->x221D_b6) {
        if (fp->x2004) {
            fp->x2004--;
            if (fp->x2004 == 0) {
                fp->x221D_b6 = 0;
                if (ftCo_800C0694(fp) == 0x6B) {
                    ftCo_800C0200(fp, 0x6B);
                }
            } else if (fp->x2004 == it_8026B588()) {
                ft_800880D8(fp);
            }
        }
    }

    if (fp->x2220_b5 || fp->x2220_b6) {
        if (fp->x2008) {
            fp->x2008--;
        }

        if (fp->x2008 == 0) {
            if (fp->x2220_b5) {
                Fighter_SuperMushroomEnd(gobj);
            } else if (fp->x2220_b6) {
                Fighter_PoisonMushroomEnd(gobj);
            }
        }
    }

    if (fp->x197C) {
        if (fp->x2014) {
            fp->x2014--;
            if (fp->x2014 == 0) {
                ftCommon_8007F8E8(gobj);
                Item_8026A8EC(fp->x197C);
                ftCommon_8007F9B4(gobj);
            }
        }
    }

    if (fp->is_metal && fp->metal_timer != 0) {
        fp->metal_timer--;
        if (fp->metal_timer == 0 || fp->metal_health <= 0) {
            // Exit fighter metal mode
            ftCo_800C8540(gobj);
        }
    }

    if (fp->x2227_b3) {
        if (fp->x2034) {
            fp->x2034--;
            if (!fp->x2034 || fp->x2038 <= 0) {
                ftCo_800C9034(gobj);
                return;
            }
        }
    }

    if (fp->x1980) {
        fp->x2018--;
        fp->x201C--;

        if (fp->x201C == 0) {
            Fighter_TakeDamage_8006CC7C(fp,
                                        p_ftCommonData->x6F4_unkDamage);
            fp->x201C = p_ftCommonData->x6F8;
        }

        if (fp->x2018 <= 0) {
            Vec3 vec = Fighter_803B7488;

            ftCommon_8007F8E8(gobj);
            Item_8026ABD8(fp->x1980, &vec, 0.0f);
            ftCommon_8007FF74(gobj);
        }
    }

    if (fp->x2226_b4) {
        if (fp->x2030) {
            fp->x2030--;
            if (fp->x2030 == 0) {
                ftCo_800C8A64(gobj);
                return;
            }
            if (!fp->x2226_b3 && fp->x2030 == p_ftCommonData->x7D0 &&
                ftCo_800C8B2C(fp, 0x7D, 0))
            {
                fp->x2226_b7 = 1;
            }
        }
    }

    if (fp->x2221_b4) {
        if (fp->x2104) {
            fp->x2104--;
            if (fp->x2104 == 0) {
                fp->x2221_b4 = false;

                if (fp->item_gobj &&
                    itGetKind(fp->item_gobj) == It_Kind_Peach_Parasol)
                {
                    fp->x2221_b5 = true;
                    ftCo_800968C8(gobj);
                } else {
                    ftCo_80095744(gobj, 0);
                }
            }
        }
    }
}

#ifdef MSL_CORE_HOSTED
static inline void msl_tick_action(Fighter* fp)
{
    Fighter_GObj* g = fp->gobj;
    // A character callback installed after the transition takes precedence
    // over the motion's ordinary completion rule (Yoshi jump, Link dair).
    if (fp->anim_cb) {
        fp->anim_cb(g);
        return;
    }
    switch (fp->msl_action->msl_time) {
    case MSL_TIME_WAIT:
        if (fp->x2224_b2)
            ftCo_DownSpot_Enter(g);
        else
            ftCo_8008A7A8(g, fp->ft_data->x24);
        return;
    case MSL_TIME_SQUAT:
        ftCo_8008A7A8(g, fp->ft_data->x28);
        return;
    case MSL_TIME_WALK:
        ftWalkCommon_800DFDDC(g);
        return;
    case MSL_TIME_IDLE:
        if (!ftAnim_IsFramesRemaining(g))
            ft_8008A2BC(g);
        return;
    case MSL_TIME_STRIKE:
        if (ftCheckThrowB3(fp))
            fp->facing_dir = -fp->facing_dir;
        // fall through
    case MSL_TIME_JUMP:
        if (!ftAnim_IsFramesRemaining(g))
            ftCo_Fall_Enter(g);
        return;
    case MSL_TIME_DOUBLE:
        if (!ftAnim_IsFramesRemaining(g))
            ftCo_FallAerial_Enter(g);
        return;
    case MSL_TIME_FALL:
        if (!fp->x2228_b2) {
            ftCo_Fall_Anim_Inner(g, &fp->mv.co.fall.x4, ftCo_SM_Fall,
                                 ftCo_SM_FallF, ftCo_SM_FallB);
            if (fp->mv.co.fall.x4)
                msl_fall_pose(fp, fp->mv.co.fall.x4);
        }
        return;
    case MSL_TIME_DRIFT:
        ftCo_Fall_Anim_Inner(g, &fp->mv.co.fallaerial.x4, ftCo_SM_FallAerial,
                             ftCo_SM_FallAerialF, ftCo_SM_FallAerialB);
        if (fp->mv.co.fallaerial.x4)
            msl_fall_pose(fp, fp->mv.co.fallaerial.x4);
        return;
    default:
        return;
    }
}
// The common prefix is shared by ftCo_Jump, JumpAerial, Fall,
// FallAerial and interruptible AttackAir. The order of parasol, float
// and aerial jump differs between the first and later jumps.
static inline void msl_air_intent(Fighter* fp, unsigned mode)
{
    Fighter_GObj* g = fp->gobj;
    unsigned pressed = fp->input.x668;
    bool strike = mode == MSL_CONTROL_STRIKE;
    if (strike && !fp->allow_interrupt)
        return;
    if (!strike && (pressed & HSD_PAD_B) && ftCo_SpecialAir_CheckInput(g))
        return;
    if (fp->item_gobj && ftCo_80095328(g, NULL))
        return;
    if ((pressed & HSD_PAD_A) && ftCo_800D7100(g))
        return;
    if ((fp->kind == FTKIND_LINK || fp->kind == FTKIND_CLINK ||
         fp->kind == FTKIND_SAMUS) &&
        ftCo_800C3B10(g))
        return;
    if (!strike && (pressed & (HSD_PAD_L | HSD_PAD_R)) && ftCo_80099A58(g))
        return;
    if (ftCo_AttackAir_CheckItemThrowInput(g))
        return;
    if ((pressed & HSD_PAD_A) && ftCo_800D705C(g))
        return;
    if (strike) {
        ftCo_800CB870(g);
        return;
    }
    if (mode == MSL_CONTROL_JUMP && !fp->mv.co.jump.x4) {
        ftCo_800CB870(g);
        return;
    }
    if (mode != MSL_CONTROL_DOUBLE && ftCo_800CEE70(g))
        return;
    if (fp->kind == FTKIND_PEACH && ftPe_8011BA54(g))
        return;
    if (ftCo_800CB870(g))
        return;
    if (mode == MSL_CONTROL_DOUBLE && !fp->cmd_vars[0])
        return;
    if (fp->kind == FTKIND_PEACH && ftPe_8011BAD8(g))
        return;
    if (mode == MSL_CONTROL_DOUBLE)
        ftCo_800CEE70(g);
}
#endif
// Throw callbacks can advance and dispatch the current action between ticks.
void msl_fighter_action(Fighter* fp)
{
#ifdef MSL_CORE_HOSTED
    msl_tick_action(fp);
#else
    if (fp->anim_cb)
        fp->anim_cb(fp->gobj);
#endif
}

// Fighter_8006A360
static inline void msl_tick_time(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (!fp->x221F_b3) {
        fp->pos_delta.x = fp->cur_pos.x - fp->prev_pos.x;
        fp->pos_delta.y = fp->cur_pos.y - fp->prev_pos.y;
        fp->pos_delta.z = fp->cur_pos.z - fp->prev_pos.z;

        fp->prev_pos = fp->cur_pos;

        if (fp->dmg.x18C8 != -1 && fp->dmg.x18C8 > 0) {
            fp->dmg.x18C8--;
            if (fp->dmg.x18C8 == 0) {
                fp->dmg.x18c4_source_ply = 6;
                fp->dmg.x18C8 = -1;
                fp->dmg.x18D0 = -0xA;
            }
        }

        if (__builtin_expect(fp->x1990 | fp->x1994 | fp->x221D_b6 |
                             fp->x2220_b5 | fp->x2220_b6 | !!fp->x197C |
                             fp->is_metal | fp->x2227_b3 | !!fp->x1980 |
                             fp->x2226_b4 | fp->x2221_b4, 0))
            msl_tick_status(fp);

        if (!fp->x221F_b4 && Camera_80031144() == 1.0f) {
            if (fp->dmg.x1830_percent < p_ftCommonData->x7B0) {
                if (ifMagnify_802FC998(fp->player_id) &&
                    (Player_GetMoreFlagsBit3(fp->player_id) != 0))
                {
                    fp->dmg.x1910++;
                } else {
                    fp->dmg.x1910 = 0;
                }

                if (fp->dmg.x1910 >= p_ftCommonData->x7AC) {
                    Fighter_TakeDamage_8006CC7C(
                        fp, p_ftCommonData->x7B4_unkDamage);
                    fp->dmg.x1910 = 0;
                }
            }
        }

        if (fp->dmg.x18F0) {
            fp->dmg.x18F0--;
            if (fp->dmg.x1830_percent > 0.0f) {
                fp->dmg.x1830_percent--;
                ft_80088640(fp, 0x7D, 0x7F, 0x40);
                Player_SetHPByIndex(fp->player_id, fp->x221F_b4,
                                    fp->dmg.x1830_percent);
                pl_80040B8C(fp->player_id, fp->x221F_b4, 1);
            }

            if (fp->dmg.x1830_percent <= 0.0f) {
                fp->dmg.x1830_percent = 0.0f;
                fp->dmg.x18F0 = 0;
            }

            if (fp->dmg.x18F0 == 0) {
                if (ftCo_800C0694(fp) == 8) {
                    ftCo_800C0200(fp, 8);
                }
                ftCommon_8007ECD4(fp, 2);
            }
        }

        if (fp->item_gobj) {
            if (itGetKind(fp->item_gobj) != It_Kind_Hammer) {
                !fp;
            } else {
                ftCo_800C511C(gobj);
            }
        }

        if (fp->dmg.x18fa_model_shift_frames) {
            fp->dmg.x18fa_model_shift_frames--;
            fp->dmg.x18FC++;
            if (fp->dmg.x18FC >= fp->dmg.x18FD) {
                fp->dmg.x18FC = 0;
            }
        }

        if (ftData_UnkMotionStates3[fp->kind]) {
            ftData_UnkMotionStates3[fp->kind](gobj);
        }

        if (fp->x21CC) {
            fp->x21CC(gobj);
        }

        if (!fp->x2219_b5) {
            if (fp->x209A > 1 && !fp->x221D_b4) {
                fp->x209A--;
            }
            if (fp->x2223_b0) {
                if (fp->x104 == 0x14U) {
                    ftAnim_8006F0FC(gobj, 0.0f);
                } else {
                    fp->frame_speed_mul += fp->x8A0_unk;
                }
                fp->x104--;
                if (fp->x104 == 0) {
                    ftAnim_8006F0FC(gobj, fp->frame_speed_mul);
                    fp->x104 = 0x14U;
                }
            }

            if (fp->smash_attrs.x2138_smashSinceHitbox != -1.0f) {
                fp->smash_attrs.x2138_smashSinceHitbox++;
            }

            if (fp->dmg.x18ac_time_since_hit != -1) {
                fp->dmg.x18ac_time_since_hit++;
            }
#ifdef MSL_SUBSYSTEM_PROFILE
            {
                uint64_t started = msl_profile_cycles();
#endif
                ftAnim_8006EBA4(gobj);
#ifdef MSL_SUBSYSTEM_PROFILE
                msl_profile_add(MSL_PROFILE_FIGHTER_ANIMATION,
                                     msl_profile_cycles() - started);
            }
#endif
            if (fp->x209C) ftCo_800D71D8(gobj);
            ftColl_800764DC(gobj);

            if (!fp->x221C_b6) {
                pl_800411C4(fp->player_id, fp->x221F_b4);
            }
            if (fp->smash_attrs.state == SmashState_Charging || fp->smash_attrs.state == 4)
                ftCo_800DEF38(gobj);

#ifdef MSL_SUBSYSTEM_PROFILE
            {
                uint64_t started = msl_profile_cycles();
#endif
            msl_fighter_action(fp);
#ifdef MSL_SUBSYSTEM_PROFILE
                msl_profile_add(MSL_PROFILE_ACTION_ANIM_CALLBACK,
                                     msl_profile_cycles() - started);
            }
#endif
        }

        ftCommon_8007E0E4(gobj);
        ftCo_800C0408(gobj);
    }
}

// Fighter_8006ABA0
static inline void msl_tick_cpu(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    if (!fp->x221F_b3 && ftCo_800A2040(fp)) {
        ftCo_800B3900(gobj);
    }
}

#ifdef MSL_CORE_HOSTED
static bool msl_fighter_cpu_input_live(void)
{
    HSD_GObj* cur;
    for (cur = HSD_GObj_Entities->fighters; cur != NULL; cur = cur->next) {
        Fighter* fp = GET_FIGHTER(cur);
        if (!fp->x221F_b3 && ftCo_800A2040(fp)) {
            return true;
        }
    }
    return false;
}
#endif

// Live groups of controller counters in Fighter. Each group consumes the
// state at a different boundary. Hitlag latches edges but freezes commands.
static inline void msl_count_inputs(u8* age, unsigned n, unsigned pressed)
{
#if defined(__AVX512BW__) && defined(__AVX512VL__)
    unsigned mask = (1u << n) - 1;
    __m128i old = _mm_maskz_loadu_epi8(mask, age);
    __m128i next = _mm_maskz_adds_epu8(~pressed, old, _mm_set1_epi8(1));
    _mm_mask_storeu_epi8(age, mask, next);
#else
    for (unsigned i = 0; i < n; ++i)
        age[i] = pressed & (1u << i) ? 0 : age[i] + (age[i] != 255);
#endif
}

void Fighter_UnkIncrementCounters_8006ABEC(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    // ftCo_Attack100.c::ftCo_800D6928, ftCo_800D688C, ftCo_800D67C4
    // and ftCo_SpecialS.c::ftCo_SpecialS_HasInput. Diagonals can set
    // multiple commands. The up and down tests differ at equality.
    unsigned command = !!ftCo_Jump_GetInput(gobj);
    if (command)
        fp->x68A = fp->x685;
    if (fp->input.x668 & HSD_PAD_B) {
        float x = ABS(fp->input.lstick.x);
        float y = fp->input.lstick.y;
        if (y >= p_ftCommonData->x21C) {
            fp->x68B = fp->x686;
            command |= 2;
        }
        command |= (y < -p_ftCommonData->x21C) << 2;
        command |= (x >= p_ftCommonData->x218) << 3;
        command |= ((x < p_ftCommonData->x218) &
                    (ABS(y) < p_ftCommonData->x21C)) << 4;
    }
    msl_count_inputs(fp->msl_commands, 5, command);
}

static inline u8 msl_age(u8 v)
{
    return (u8)(v + 1) == 255 ? 254 : (u8)(v + 1);
}

static inline void msl_axis(u8* age, int current, int prior, bool trigger)
{
    if (current && current != prior) {
        age[0] = age[1] = age[2] = 0;
        if (trigger)
            age[3] = 0;
    } else {
        age[2] = msl_age(age[2]);
        age[0] = current ? msl_age(age[0]) : 254;
        age[1] = current ? msl_age(age[1]) : 254;
        age[3] = current ? msl_age(age[3]) : 254;
    }
}

static inline int msl_direction(float x, float threshold)
{
    return x >= threshold ? 1 : x <= -threshold ? -1 : 0;
}

static inline void msl_pad_edges(Fighter* fp)
{
    const ftCommonData* c = p_ftCommonData;
    int x = msl_direction(fp->input.lstick.x, c->x8_someStickThreshold);
    int y = msl_direction(fp->input.lstick.y, c->xC);
    int px = msl_direction(fp->input.lstick1.x, c->x8_someStickThreshold);
    int py = msl_direction(fp->input.lstick1.y, c->xC);
    if (x && x != px)
        fp->x2228_b7 = x > 0;
    if (y && y != py)
        fp->x2229_b0 = y < 0;
#if defined(__AVX512BW__) && defined(__AVX512VL__)
    // X, Y and trigger are four-byte groups. The third timer in each
    // group always advances. Crossing a stick threshold preserves the
    // fourth until the radial test below, but a trigger resets all four.
    bool trigger = fp->input.x650 >= c->x18;
    unsigned active =
        0x444u | (x ? 0x00f : 0) | (y ? 0x0f0 : 0) | (trigger ? 0xf00 : 0);
    unsigned reset = (x && x != px ? 7 : 0) | (y && y != py ? 0x70 : 0) |
                     (trigger && fp->input.x654 < c->x18 ? 0xf00 : 0);
    __m128i old = _mm_maskz_loadu_epi8(0xfff, fp->msl_axes);
    __m128i step = _mm_add_epi8(old, _mm_set1_epi8(1));
    __m128i cap = _mm_set1_epi8(-2);
    step = _mm_mask_min_epu8(cap, active, step, cap);
    step = _mm_mask_mov_epi8(step, 0x88 & (reset << 1), old);
    _mm_mask_storeu_epi8(fp->msl_axes, 0xfff, _mm_maskz_mov_epi8(~reset, step));
#else
    msl_axis(fp->msl_axes, x, px, false);
    msl_axis(fp->msl_axes + 4, y, py, false);
#endif
    if (lb_8000D148(fp->input.lstick1.x, fp->input.lstick1.y,
                    fp->input.lstick.x, fp->input.lstick.y,
                    0.0f, 0.0f, c->x8_someStickThreshold))
        fp->x67A_y = fp->x679_x = 0;
    // UCF uses the unsnapped stick timers before it publishes cardinals.
#ifdef MSL_CORE_HOSTED
    msl_ucf_apply_pad_buffer(fp);
#endif
#if !defined(__AVX512BW__) || !defined(__AVX512VL__)
    msl_axis(fp->msl_axes + 8, fp->input.x650 >= c->x18,
             fp->input.x654 >= c->x18, true);
#endif
    u32 b = fp->input.x668;
    unsigned edge = ((b & HSD_PAD_AB) >> 8) | (!!(b & HSD_PAD_XY) << 2) |
                    ((b >> 31) << 3) | (!!(b & (HSD_PAD_L | HSD_PAD_R)) << 4) |
                    (!!(b & HSD_PAD_DPADUP) << 5) |
                    (!!(b & HSD_PAD_DPADDOWN) << 6);
    if (edge & 1)
        fp->x683 = fp->x67C;
    if (edge & 16)
        fp->x684 = fp->x680;
    msl_count_inputs(fp->msl_edges, 7, edge);
}

#define SET_STICKS(stick_x, stick_y, x, y)                                    \
    do {                                                                     \
        (stick_x) = (x);                                                     \
        (stick_y) = (y);                                                     \
    } while (0)

static void Fighter_Spaghetti_8006AD10_Inner1(Fighter* fp)
{
    s32 temp0_loc_1;
    s32 temp0_loc_0;

    temp0_loc_0 =
        (fp->input.held_inputs & (fp->input.x660 ^ fp->input.held_inputs));
    temp0_loc_1 = (fp->input.x660 & (fp->input.x660 ^ fp->input.held_inputs));

    if (fp->x2219_b5) {
        fp->input.x668 |= temp0_loc_0;
        fp->input.x66C |= temp0_loc_1;
    } else {
        fp->input.x668 = temp0_loc_0;
        fp->input.x66C = temp0_loc_1;
    }
}

static inline void msl_finish_control(Fighter* fp)
{
    HSD_GObj* gobj = fp->gobj;
    if (fp->x221D_b4 || fp->x2224_b2 || gm_801A45E8(2)) {
        fp->input.x630 = fp->input.lstick.x;
        fp->input.x634 = fp->input.lstick.y;
        fp->input.x648 = fp->input.cstick.x;
        fp->input.x64C = fp->input.cstick.y;
        fp->input.x658 = fp->input.x650;
        fp->input.x664 = fp->input.held_inputs;
        fp->x221D_b3 = 0;

        Fighter_UnkInitLoad_80068914_Inner1(gobj);
    }

    if (!fp->x2219_b5) {
        if (fp->x1980) {
            ftCommon_8007FFD8(fp, p_ftCommonData->x6FC);
        }
        if (fp->smash_attrs.state == SmashState_PreCharge || fp->smash_attrs.state == SmashState_Charging)
            ftCo_800DF0D0(gobj);
        ftCommon_8008031C(gobj);
        Fighter_UnkIncrementCounters_8006ABEC(gobj);

#ifdef MSL_CORE_HOSTED
        if (fp->msl_action->msl_control) {
            msl_air_intent(fp, fp->msl_action->msl_control);
            return;
        }
#endif
        HSD_GObjEvent callback =
#ifdef MSL_CORE_HOSTED
            fp->msl_action->input_cb;
#else
            fp->input_cb;
#endif
        if (callback) {
#ifdef MSL_SUBSYSTEM_PROFILE
            uint64_t started = msl_profile_cycles();
#endif
            callback(gobj);
#ifdef MSL_SUBSYSTEM_PROFILE
            msl_profile_add(MSL_PROFILE_INPUT_ACTION_CALLBACK,
                                 msl_profile_cycles() - started);
#endif
        }
    }

}

// Fighter_Spaghetti_8006AD10
static inline void msl_tick_control(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    bool cpu_input;
    float tempf1;
    float tempf0;

#ifdef MSL_CORE_HOSTED
    {
        extern void msl_slippi_apply_fighter_pre_random_seed(void);
        msl_slippi_apply_fighter_pre_random_seed();
    }
#endif

    if (!fp->x221F_b3) {
        if (!fp->x2224_b2) {
            cpu_input = ftCo_800A2040(fp);
            if (!fp->x221D_b3) {
                SET_STICKS(fp->input.lstick1.x, fp->input.lstick1.y,
                           fp->input.x630, fp->input.x634);
                SET_STICKS(fp->input.cstick1.x, fp->input.cstick1.y,
                           fp->input.x648, fp->input.x64C);
                fp->input.x654 = fp->input.x658;
                fp->input.x660 = fp->input.x664;
                fp->x221D_b3 = 1;
            } else {
                SET_STICKS(fp->input.lstick1.x, fp->input.lstick1.y,
                           fp->input.lstick.x, fp->input.lstick.y);
                SET_STICKS(fp->input.cstick1.x, fp->input.cstick1.y,
                           fp->input.cstick.x, fp->input.cstick.y);
                fp->input.x654 = fp->input.x650;
                fp->input.x660 = fp->input.held_inputs;
            }

            const HSD_PadStatus* pad =
                cpu_input ? NULL : HSD_PadGameStatus + fp->x618_player_id;
            float x, y, cx, cy;
            if (cpu_input) {
                x = ftCo_800A17E4(fp);
                y = ftCo_800A1874(fp);
                cx = DbLevel < 3 && !gm_8016B41C() ? ftCo_800A1994(fp) : 0;
                cy = DbLevel < 3 && !gm_8016B41C() ? ftCo_800A1A24(fp) : 0;
                tempf0 = ftCo_800A1904(fp);
                tempf1 = ftCo_800A1948(fp);
            } else {
                x = pad->nml_stickX;
                y = pad->nml_stickY;
                cx = DbLevel < 3 && !gm_8016B41C() ? pad->nml_subStickX : 0;
                cy = DbLevel < 3 && !gm_8016B41C() ? pad->nml_subStickY : 0;
                tempf0 = pad->nml_analogL;
                tempf1 = pad->nml_analogR;
            }
            const ftCommonData* c = p_ftCommonData;
#if defined(__AVX2__)
            __m128 xy = _mm_setr_ps(x, y, cx, cy);
            __m128 threshold = _mm_setr_ps(c->x0, c->x4, c->x0, c->x4);
            __m128 live =
                _mm_and_ps(xy, _mm_cmp_ps(_mm_andnot_ps(_mm_set1_ps(-0.f), xy),
                                          threshold, _CMP_NLE_UQ));
            _mm_storel_pi((__m64*)&fp->input.lstick, live);
            _mm_storeh_pi((__m64*)&fp->input.cstick, live);
#else
            fp->input.lstick =
                (Vec2){ABS(x) <= c->x0 ? 0 : x, ABS(y) <= c->x4 ? 0 : y};
            fp->input.cstick =
                (Vec2){ABS(cx) <= c->x0 ? 0 : cx, ABS(cy) <= c->x4 ? 0 : cy};
#endif
            float analog = tempf0 > tempf1 ? tempf0 : tempf1;
            fp->input.x650 = analog <= c->x10 ? 0 : analog;
            fp->input.held_inputs = cpu_input ? ftCo_800A198C(fp) : pad->button;
            if (gm_8016B0FC()) {
                fp->input.x650 = 0.0f;
                if (cpu_input) {
                    fp->input.held_inputs &= HSD_PAD_A | HSD_PAD_XY;
                } else {
                    fp->input.held_inputs &= HSD_PAD_A;
                }
            } else {
                if (fp->input.held_inputs & (HSD_PAD_L | HSD_PAD_R)) {
                    fp->input.held_inputs |= HSD_PAD_LR;
                    fp->input.x650 = 1.0f;
                } else if (fp->input.x650) {
                    fp->input.held_inputs |= HSD_PAD_LR;
                }
                if (!gm_801A45E8(0)) {
                    if (fp->input.held_inputs & HSD_PAD_Z) {
                        fp->input.held_inputs |= HSD_PAD_LR | HSD_PAD_A;
                        fp->input.x650 = p_ftCommonData->x14;
                    }
                }
            }

#ifdef MSL_CORE_HOSTED
            {
                extern void msl_slippi_apply_fighter_input(Fighter*);
                msl_slippi_apply_fighter_input(fp);
            }
#endif
            Fighter_Spaghetti_8006AD10_Inner1(fp);

            msl_pad_edges(fp);
        }

        msl_finish_control(fp);
    }
}

//// https://decomp.me/scratch/oFu1o
#define VEC_CLEAR(vec)                                                        \
    do {                                                                      \
        Vec3* vecLocal = (void*) &vec;                                        \
        float c = 0;                                                          \
        vecLocal->x = vecLocal->y = vecLocal->z = c;                          \
    } while (0)

#ifdef MSL_CORE_HOSTED
// The common movement programs are selected by ftData_MotionStateList.
// Their input is the current fighter, including any transition taken by
// this frame's animation or interrupt callback.
static inline void msl_move_fighter(Fighter* fp, enum MslDrive drive)
{
    const ftCo_DatAttrs* a = &fp->co_attrs;
    switch (drive) {
    case MSL_DRIVE_JUMP:
        if (!fp->mv.co.jump.x4) {
            fp->mv.co.jump.x4 = true;
            return;
        }
        // fall through
    case MSL_DRIVE_AIR:
        ftCommon_CheckFallFast(fp);
        if (fp->fall_fast) {
            fp->self_vel.y = -a->fast_fall_velocity;
        } else {
            fp->self_vel.y -= a->grav;
            if (fp->self_vel.y < -a->terminal_vel)
                fp->self_vel.y = -a->terminal_vel;
        }
        ftCommon_8007D268(fp);
        return;
    case MSL_DRIVE_WALK:
        ftWalkCommon_800E0060(fp->gobj);
        return;
    case MSL_DRIVE_REST:
    case MSL_DRIVE_BRAKE: {
        float decel = a->gr_friction;
        if (ABS(fp->gr_vel) > a->walk_max_vel)
            decel *= p_ftCommonData->x6C;
        if (ABS(decel) > ABS(fp->gr_vel))
            decel = -fp->gr_vel;
        else if (fp->gr_vel > 0)
            decel = -decel;
        fp->xE4_ground_accel_1 = decel;
        break;
    }
    case MSL_DRIVE_DASH:
    case MSL_DRIVE_RUN: {
        if (drive == MSL_DRIVE_DASH && fp->mv.co.dash.x0) {
            fp->mv.co.dash.x0 = 0;
            break;
        }
        float accel, target;
        getAccelAndTarget(fp, &accel, &target);
        if (drive == MSL_DRIVE_RUN) {
            if (target) {
                float ratio = fp->gr_vel / target;
                if (ratio > 0 && ratio < 1)
                    accel *= (1.0f - ratio) * p_ftCommonData->x5C;
            }
            fp->mv.co.run.x4 = target * p_ftCommonData->x440;
        }
        ftCommon_8007C98C(fp, accel, target,
                          a->gr_friction * p_ftCommonData->x60_someFrictionMul);
        break;
    }
    default:
        return;
    }
    // The two tangent products round independently before integration.
    const Vec3* n = &fp->coll_data.floor.normal;
    float multiplier = ft_GetGroundFrictionMultiplier(fp);
    if (multiplier < 1)
        fp->xE4_ground_accel_1 *= multiplier;
    fp->x74_anim_vel = (Vec3) { n->y * fp->xE4_ground_accel_1,
                                 -n->x * fp->xE4_ground_accel_1, 0 };
    fp->self_vel = (Vec3) { n->y * fp->gr_vel, -n->x * fp->gr_vel, 0 };
    if (drive == MSL_DRIVE_REST)
        ftColl_8007AEE0(fp->gobj);
}
#endif

static __attribute__((noinline)) void msl_tick_impulse(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    float kb_vel_x, kb_vel_y, atkShieldKB_X;
    Vec3* p_kb_vel = &fp->x8c_kb_vel;
    if ((kb_vel_x = p_kb_vel->x) != 0 || p_kb_vel->y != 0) {
        if (fp->ground_or_air == GA_Air) {
            kb_vel_x = p_kb_vel->x;
            kb_vel_y = p_kb_vel->y;

            if (fp->x2228_b2) {
                p_kb_vel->x =
                    ftCommon_8007CD6C(p_kb_vel->x, ftCommon_8007CDA4(fp));
                ;
                p_kb_vel->y =
                    ftCommon_8007CD6C(p_kb_vel->y, ftCommon_8007CDF8(fp));
                ;
            } else {
                float kb_angle = atan2f(kb_vel_y, kb_vel_x);

#ifdef MSL_CORE_HOSTED
                // GALE01 0x8006B938 fuses X² into the rounded Y² before
                // the Gekko square root and the final zero clamp.
                if (msl_gekko_sqrtf(__fmadds(kb_vel_x, kb_vel_x,
                                            kb_vel_y * kb_vel_y)) <
                    p_ftCommonData->x204_knockbackFrameDecay)
#else
                if (sqrtf(kb_vel_x * kb_vel_x + kb_vel_y * kb_vel_y) <
                    p_ftCommonData->x204_knockbackFrameDecay)
#endif
                {
                    p_kb_vel->x = p_kb_vel->y = 0;
                } else {
#ifdef MSL_CORE_HOSTED
                    // Original DOL 0x8006B9C8/0x8006B9E4 uses fnmsubs;
                    // the hosted GCC build otherwise rounds the
                    // multiply before the subtract.
                    p_kb_vel->x = msl_dolphin_fnmsubs(
                        p_ftCommonData->x204_knockbackFrameDecay,
                        cosf(kb_angle), p_kb_vel->x);
                    p_kb_vel->y = msl_dolphin_fnmsubs(
                        p_ftCommonData->x204_knockbackFrameDecay,
                        sinf(kb_angle), p_kb_vel->y);
#else
                    p_kb_vel->x -=
                        p_ftCommonData->x204_knockbackFrameDecay *
                        cosf(kb_angle);
                    p_kb_vel->y -=
                        p_ftCommonData->x204_knockbackFrameDecay *
                        sinf(kb_angle);
#endif
                }
            }

            fp->xF0_ground_kb_vel = 0;
        } else {
            Vec3* pNormal = &fp->coll_data.floor.normal;
            struct ftCo_DatAttrs* pAttr;

            if (fp->xF0_ground_kb_vel == 0) {
                fp->xF0_ground_kb_vel = kb_vel_x;
            }

            pAttr = &fp->co_attrs;
            ftCommon_8007CCA0(
                fp,
                /*effective friction - ground multiplier is
                   usually 1. last factor was 1 when I looked*/
                /*effective friction - ground multiplier is
                   usually 1. last factor was 1 when I looked*/
                ft_GetGroundFrictionMultiplier(fp) * pAttr->gr_friction *
                    p_ftCommonData->x200);

            // set knockback velocity to ground_kb_vel * surfaceTangent
            p_kb_vel->x = pNormal->y * fp->xF0_ground_kb_vel;
            p_kb_vel->y = -pNormal->x * fp->xF0_ground_kb_vel;
        }
    }
    // Now handle the attacker's shield knockback in a similar way
    Vec3* pAtkShieldKB = &fp->x98_atk_shield_kb;
    if ((atkShieldKB_X = pAtkShieldKB->x) != 0 || pAtkShieldKB->y != 0) {
        if (fp->ground_or_air == GA_Air) {
            float kb_x = pAtkShieldKB->x;
            float kb_y = pAtkShieldKB->y;
            float atkShieldKBAngle = atan2f(kb_y, kb_x);

#ifdef MSL_CORE_HOSTED
            // GALE01 0x8006BAA8 uses the same fused squared length.
            if (msl_gekko_sqrtf(__fmadds(kb_x, kb_x, kb_y * kb_y)) <
                p_ftCommonData->x3E8_shieldKnockbackFrameDecay)
#else
            if (sqrtf(kb_x * kb_x + kb_y * kb_y) <
                p_ftCommonData->x3E8_shieldKnockbackFrameDecay)
#endif
            {
                /// @bug IN THE MELEE CODE THAT CAUSES THE INVISIBLE
                /// CEILING GLITCH The next line should be 'pAtkShieldKB->y
                /// = 0', but instead it is:
                pAtkShieldKB->x = p_kb_vel->y = 0;
            } else {
                // again, the better implementation would be:
                // *pAtkShieldKB *= (atkShieldKB_len -
                // p_stc_ftcommon->x3e8_shield_kb_frameDecay)/atkShieldKB_len
                // float atkShieldKBAngle = atan2_80022C30(pAtkShieldKB->y,
                // pAtkShieldKB->x);
#ifdef MSL_CORE_HOSTED
                // Original DOL 0x8006BB34/0x8006BB50, same fused owner as
                // ordinary knockback decay above.
                pAtkShieldKB->x = msl_dolphin_fnmsubs(
                    p_ftCommonData->x3E8_shieldKnockbackFrameDecay,
                    cosf(atkShieldKBAngle), pAtkShieldKB->x);
                pAtkShieldKB->y = msl_dolphin_fnmsubs(
                    p_ftCommonData->x3E8_shieldKnockbackFrameDecay,
                    sinf(atkShieldKBAngle), pAtkShieldKB->y);
#else
                pAtkShieldKB->x -=
                    p_ftCommonData->x3E8_shieldKnockbackFrameDecay *
                    cosf(atkShieldKBAngle);
                pAtkShieldKB->y -=
                    p_ftCommonData->x3E8_shieldKnockbackFrameDecay *
                    sinf(atkShieldKBAngle);
#endif
            }
            fp->xF4_ground_attacker_shield_kb_vel = 0;
        } else {
            Vec3* pNormal =
                &fp->coll_data.floor
                     .normal; // ground_normal offset inside fp is 0x844,
                              // surface normal points out of the surface.
            struct ftCo_DatAttrs* pAttr;

            if (fp->xF4_ground_attacker_shield_kb_vel == 0) {
                fp->xF4_ground_attacker_shield_kb_vel = atkShieldKB_X;
            }

            pAttr = &fp->co_attrs;

            ftCommon_8007CE4C(
                fp,
                /* effectiveFriction - the last constant variable differs
                   from the one for the knockback friction above*/
                ft_GetGroundFrictionMultiplier(fp) * pAttr->gr_friction *
                    p_ftCommonData->x3EC_shieldGroundFrictionMultiplier);

            /* effectiveFriction - the last constant variable differs from
             * the one for the knockback friction above*/
            pAtkShieldKB->x =
                pNormal->y * fp->xF4_ground_attacker_shield_kb_vel;
            pAtkShieldKB->y =
                -pNormal->x * fp->xF4_ground_attacker_shield_kb_vel;
        }
    }

}

static inline void msl_integrate_actor(Fighter* fp)
{
    Vec3* p_kb_vel = &fp->x8c_kb_vel;
    Vec3* pAtkShieldKB = &fp->x98_atk_shield_kb;
    Vec3 selfVel;
#if defined(__AVX512F__)
    if (!fp->dmg.x1948 && !(fp->x2222_b6 && !fp->x2222_b7)) {
        __m512 a = _mm512_loadu_ps(fp->msl_motion);
        __m512 b = _mm512_loadu_ps(fp->msl_motion + 4);
        // Lanes 0-3 hold position and ground speed. Lanes 4-7 hold
        // velocity and ground acceleration. Lanes 8-11 hold animation
        // velocity and the second ground acceleration.
        // Before integration the nudge is (dx, +0, dz), the last two
        // impulses are (kb.x, kb.y, +0) and shield.xyz, in that order.
        __m512 plus = _mm512_maskz_permutexvar_ps(
            0xf5,
            _mm512_setr_epi32(12, 0, 13, 0, 8, 9, 10, 11, 0, 0, 0, 0, 0, 0, 0,
                              0),
            a);
        __m512 x = _mm512_mask_add_ps(a, 0xf7, a, plus);
        __m512 vel = _mm512_shuffle_f32x4(x, x, 0x55);
        x = _mm512_mask_add_ps(x, 0x0f, x, vel);
        __m512 kb = _mm512_maskz_permutexvar_ps(
            3,
            _mm512_setr_epi32(14, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
            a);
        x = _mm512_mask_add_ps(x, 7, x, kb);
        __m512 shield =
            _mm512_permutexvar_ps(_mm512_setr_epi32(13, 14, 15, 0, 0, 0, 0, 0,
                                                    0, 0, 0, 0, 0, 0, 0, 0),
                                  b);
        x = _mm512_mask_add_ps(x, 7, x, shield);
        _mm512_mask_storeu_ps(fp->msl_motion, 0xfff,
                              _mm512_maskz_mov_ps(127, x));
        return;
    }
#endif
    fp->gr_vel += fp->xE4_ground_accel_1 + fp->xE8_ground_accel_2;
    fp->xE4_ground_accel_1 = fp->xE8_ground_accel_2 = 0;

    // self_vel += anim_vel
    PSVECAdd(&fp->self_vel, &fp->x74_anim_vel, &fp->self_vel);
    VEC_CLEAR(fp->x74_anim_vel);

    // copy selfVel into a stack storage variable
    selfVel = fp->self_vel; ///< @todo these double_lower_32bit variables
                            ///< are probably integer
    // counters that get decremented each frame, but I was not able to
    // trigger the following condition. The double value construction then
    // is only used as an interpolation tool between selfVel and some
    // UnkVel2.
    if (fp->dmg.x1948 != 0) {
        // The compiler casts an u32 integer 'val' to a double type using
        // double v = *(double*)&(0x43300000_00000000 | val ^ 0x80000000) -
        // *(double*)&43300000_80000000 which is all that happens in the
        // lengthy assembly generated by this
        float C1 = 1.0f;
        float C2 = C1 - (float) fp->dmg.x194C / (float) fp->dmg.x1948;

        // GALE01 0x8006BC7C/0x8006BC90 fuse the blend product onto the
        // xA4 base (fmadds f0, f2, f0, f5) for both lanes.
        selfVel.x = __fmadds(C2, fp->self_vel.x - fp->xA4_unk_vel.x,
                             fp->xA4_unk_vel.x);
        selfVel.y = __fmadds(C2, fp->self_vel.y - fp->xA4_unk_vel.y,
                             fp->xA4_unk_vel.y);

        fp->dmg.x194C--;
        if (fp->dmg.x194C == 0) {
            fp->dmg.x1948 = 0;
        }
    }

    // add some horizontal+depth offset to the position? Why is there no
    // vertical component?
    fp->cur_pos.x += fp->xF8_playerNudgeVel.x;
    fp->cur_pos.y += 0;
    fp->cur_pos.z += fp->xF8_playerNudgeVel.y;

    if (fp->x2222_b6 && !fp->x2222_b7) {
        s32 bit;

        // fp->xD4_unk_vel += selfVel
        PSVECAdd(&fp->xD4_unk_vel, &selfVel, &fp->xD4_unk_vel);

        fp->xD4_unk_vel.x += p_kb_vel->x;
        fp->xD4_unk_vel.y += p_kb_vel->y;
        fp->xD4_unk_vel.z += 0.0f;

        if (fp->throw_flags_b2) {
            fp->throw_flags_b2 = 0;
            bit = 1;
        } else {
            bit = 0;
        }

        /// @todo @c incompatible-pointer-types because bad headers
        if (bit || ftAnim_80070FD0(fp) || Fighter_AnimFlag(fp, 7)) {
            // fp->xB0_position += fp->xD4_unk_vel
            PSVECAdd(&fp->cur_pos, &fp->xD4_unk_vel, &fp->cur_pos);
            /// @todo We set this velocity to 0 after applying it.
            ///       Is this SDI or ASDI?
            VEC_CLEAR(fp->xD4_unk_vel);
        }
        // fp->xB0_position += *pAtkShieldKB
        PSVECAdd(&fp->cur_pos, (Vec3*) pAtkShieldKB, &fp->cur_pos);
    } else {
        // fp@r31.position@0xB0.xyz += selfVel + pAtkShieldKB
        PSVECAdd(&fp->cur_pos, &selfVel, &fp->cur_pos);
        fp->cur_pos.x += p_kb_vel->x;
        fp->cur_pos.y += p_kb_vel->y;
        fp->cur_pos.z += 0;

        PSVECAdd(&fp->cur_pos, (Vec3*) pAtkShieldKB, &fp->cur_pos);
    }
}

// Fighter_procUpdate
static inline void msl_tick_motion(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    Vec3 windOffset;

    if (fp->x221F_b3) {
        return;
    }

    if (!fp->x2219_b5) {

        if (fp->x2064_ledgeCooldown) {
            fp->x2064_ledgeCooldown -= 1;
        }

        if (fp->capture_timer != 0) {
            --fp->capture_timer;
        }

        ftCo_800C0A98(gobj);

        if (fp->phys_cb
#ifdef MSL_CORE_HOSTED
            || fp->msl_action->msl_drive
#endif
        ) {
#ifdef MSL_SUBSYSTEM_PROFILE
            uint64_t started = msl_profile_cycles();
#endif
#ifdef MSL_CORE_HOSTED
            if (!fp->phys_cb)
                msl_move_fighter(fp, fp->msl_action->msl_drive);
            else
#endif
                fp->phys_cb(gobj);
#ifdef MSL_SUBSYSTEM_PROFILE
            msl_profile_add(MSL_PROFILE_PHYSICS_CALLBACK,
                                 msl_profile_cycles() - started);
#endif
        }

        if (fp->x8c_kb_vel.x != 0 || fp->x8c_kb_vel.y != 0 ||
            fp->x98_atk_shield_kb.x != 0 || fp->x98_atk_shield_kb.y != 0)
            msl_tick_impulse(fp);
        msl_integrate_actor(fp);

        // accumulate wind hazards into the windOffset vector
        if (ft_804D6578.x0)
            ftColl_GetWindOffsetVec(gobj, &windOffset);
        else
            VEC_CLEAR(windOffset);
    } else {
        VEC_CLEAR(windOffset);
    }

    if (fp->x2092)
        ftColl_80076528(gobj);

    if (fp->hitlag_cb) {
        fp->hitlag_cb(gobj);
    }

    if (fp->ground_or_air == GA_Ground) {
        Vec3 difference;
        // I think this function always returns r3=1, but it contains two
        // __assert functions. But I guess these just stop or reset the game.
        // result is written to where r5 points to, which is 'difference' in
        // this case
        if (mpGetSpeed(fp->coll_data.floor.index, &fp->cur_pos, &difference)) {
            // fp->position += difference
            PSVECAdd(&fp->cur_pos, &difference, &fp->cur_pos);
        }
    }

    fp->cur_pos.x += windOffset.x;
    fp->cur_pos.y += windOffset.y;
    fp->cur_pos.z += windOffset.z; ///< @todo do the bitflag tests here tell us
                                   ///< if the player is dead?
    ftCo_800D3158(gobj);

    if (fp->x2225_b0) {
        // if position.y crossed
        // (0.25*stage.blastBottom+0.75*stage.cameraBottom) +
        // stage.crowdReactStart from below...
        if (fp->prev_pos.y <= Stage_CalcUnkCamYBounds() &&
            fp->cur_pos.y > Stage_CalcUnkCamYBounds())
        {
            fp->x2225_b0 = 0;
        }
    } else {
        if (!fp->x222A_b1 && !fp->x2228_b5) {
            // if position.y crossed 0.5*(stage.blastBottom+stage.cameraBottom)
            // + stage.crowdReactStart from above...
            if (fp->prev_pos.y >= Stage_CalcUnkCamY() &&
                fp->cur_pos.y < Stage_CalcUnkCamY())
            {
                // plays this sound you always hear when you get close to the
                // bottom blast zone
                ft_PlaySFX(fp, 96, 127, 64);
                fp->x2225_b0 = 1;
            }
        }
    }

    if (fp->dmg.x18A4_knockbackMagnitude && !fp->x221C_b6 &&
        !un_80322258(fp->cur_pos.x))
    {
        fp->dmg.x18A4_knockbackMagnitude = 0.0f;
    }

    ftColl_8007AF28(gobj);

    if (DbLevel >= 3 && (fpclassify(fp->cur_pos.x) == FP_NAN ||
                         fpclassify(fp->cur_pos.y) == FP_NAN ||
                         fpclassify(fp->cur_pos.z) == FP_NAN))
    {
        HSD_ASSERTREPORT(/*line*/ 2517, 0,
                         "fighter procUpdate pos error.\tpos.x=%f\tpos.y=%f\n",
                         fp->cur_pos.x, fp->cur_pos.y);
    }
}

void Fighter_UnkApplyTransformation_8006C0F0(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->x34_scale.z != 1.0f) {
        HSD_JObj* jobj = GET_JOBJ(gobj);
        Mtx mtx1;
        Mtx mtx2;
        Vec3 scale;
        Vec3 translation;
        Quaternion rotation;

        HSD_JObjSetupMatrix(jobj);
        HSD_MtxInverse(HSD_JObjGetMtxPtr(jobj), mtx1);
        HSD_JObjGetScale(jobj, &scale);

        scale.x = ftCommon_GetModelScale(fp);

        HSD_JObjGetRotation(jobj, &rotation);
        HSD_JObjGetTranslation(jobj, &translation);

        HSD_MtxSRT(mtx2, &scale, (Vec3*) &rotation, &translation, 0);
        PSMTXConcat(mtx2, mtx1, fp->x44_mtx);
    }
}

static inline void Fighter_SetRootPosition(HSD_JObj* root, const Vec3* pos)
{
#ifdef MSL_CORE_NATIVE
    msl_fighter_pose_set_root_position(root, pos);
#else
    HSD_JObjSetTranslate(root, (Vec3*) pos);
#endif
}

static inline float Fighter_GetPosX(Fighter* fp)
{
    return fp->cur_pos.x;
}

static inline float Fighter_GetPosY(Fighter* fp)
{
    return fp->cur_pos.y;
}

static inline void msl_map_open(Fighter* fp)
{
    HSD_GObj* gobj = fp->gobj;
    if (fp->ecb_lock) {
        fp->ecb_lock--;
        if (!fp->ecb_lock) {
            ftCommon_UnlockECB(fp);
        }
    }

    fp->x2223_b5 = 0;

#ifdef MSL_CORE_HOSTED
    // Slippi Recording/GetLCancelStatus/ResetLCancelStatus.asm hooks this
    // exact map-pass seam before the collision callback.
    msl_slippi_lcancel_set(fp, 0);
#endif
    // The collision callback reads ECB joint matrices from this pose.
    // Invalidate them through HSD before the callback can resolve them.
    HSD_JObjSetTranslate(gobj->hsd_obj, &fp->cur_pos);
}

static inline void msl_map_close(Fighter* fp)
{
    HSD_GObj* gobj = fp->gobj;
    if (fp->ground_or_air == GA_Ground) {
        pl_80041280(fp->player_id, fp->x221F_b4);
    }

    if (DbLevel >= 3) {
        if (fpclassify(fp->cur_pos.x) == FP_NAN ||
            fpclassify(fp->cur_pos.y) == FP_NAN ||
            fpclassify(fp->cur_pos.z) == FP_NAN) {
            float x = Fighter_GetPosX(fp);
            float y = Fighter_GetPosY(fp);
            HSD_ASSERTREPORT(2590, 0,
                             "fighter procMap pos error.\tpos.x=%f\tpos.y=%f\n",
                             x, y);
        }
    }

    Fighter_SetRootPosition(gobj->hsd_obj, &fp->cur_pos);
}

// Fighter_procMap
static inline void msl_tick_map(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (!fp->x221F_b3) {
        msl_map_open(fp);
        if (fp->coll_cb
#ifdef MSL_CORE_HOSTED
            || fp->msl_action->msl_contact
#endif
        ) {
#ifdef MSL_SUBSYSTEM_PROFILE
            uint64_t started = msl_profile_cycles();
#endif
#ifdef MSL_CORE_HOSTED
            if (!fp->coll_cb)
                msl_fighter_contact(fp, fp->msl_action->msl_contact);
            else
#endif
                fp->coll_cb(gobj);
#ifdef MSL_SUBSYSTEM_PROFILE
            msl_profile_add(MSL_PROFILE_STAGE_COLLISION_CALLBACK,
                                 msl_profile_cycles() - started);
#endif
            ftKb_SpecialN_800F1D24(gobj);
        }

        msl_map_close(fp);
    }
}

// Fighter_8006C5F4
static inline void msl_tick_foot(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    if (!fp->x221F_b3) {
        if (fp->ground_or_air == GA_Ground && !fp->x2219_b5) ft_80089B08(gobj);
    }
}

// Fighter_CallAcessoryCallbacks_8006C624
static inline void msl_tick_attachment(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    u8 _[4];

    if (!fp->x221F_b3) {
        if (fp->x2219_b5) {
            if (fp->accessory3_cb) {
                fp->accessory3_cb(gobj);
            }
            return;
        }

        // Ground IK runs before this phase. It restores the authored local
        // rotations but leaves the solved matrices cached. The source setter
        // invalidates those matrices before collision uses the pose.
        if (fp->accessory2_cb) {
            fp->accessory2_cb(gobj);
            HSD_JObjSetTranslate(gobj->hsd_obj, &fp->cur_pos);
        }

        if (fp->accessory1_cb) {
            fp->accessory1_cb(gobj);
            HSD_JObjSetTranslate(gobj->hsd_obj, &fp->cur_pos);
        }
    }
}

// Fighter_8006C80C
static inline void msl_tick_contact(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (!fp->x221F_b3) {
        efAsync_QueueFlush(gobj, &fp->x60C);
        Fighter_UnkApplyTransformation_8006C0F0(gobj);

        if (!fp->x2219_b5) {
            if (fp->accessory4_cb) {
                fp->accessory4_cb(gobj);
            }
        }

#ifdef MSL_SUBSYSTEM_PROFILE
        {
            uint64_t started = msl_profile_cycles();
#endif
            ftColl_8007AE80(gobj);
            ft_8007C224(gobj);
            ft_8007C6DC(gobj);
#ifdef MSL_SUBSYSTEM_PROFILE
            msl_profile_add(MSL_PROFILE_CONTACT_PUBLICATION,
                                 msl_profile_cycles() - started);
        }
#endif

        if (fp->x20A0_accessory) {
            HSD_JObjAnimAll(fp->x20A0_accessory);
        }

        if (fp->ground_or_air == GA_Air &&
            fp->cur_pos.y < Stage_GetCamBoundsBottomOffset())
        {
            if (ifMagnify_802FB6E8(fp->player_id) == 3) {
                Vec3 cam_offset;
                Stage_UnkSetVec3TCam_Offset(&cam_offset);

                if (fp->cur_pos.y + cam_offset.y < fp->x2140) {
                    fp->x2140 = fp->cur_pos.y + cam_offset.y;
                }
            }
        }
    }
}

// Fighter_UnkProcessGrab_8006CA5C
static inline void msl_tick_grab(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (!fp->x221F_b3 && !gm_8016B1C4()) {
        if (ftDevice_BuryThingCount) ftColl_8007BA0C(gobj);
        if (fp->x221E_b6) {
            ftColl_80078A2C(gobj);
            if (fp->victim_gobj) {
                if (!fp->x2225_b1) {
                    ft_PlaySFX(fp, fp->ft_data->x4C_sfx->x30, 0x7F, 0x40);
                }
                ftColl_80078754(gobj, fp->victim_gobj, 0);
                fp->grab_cb(gobj);
                fp->grabbed_cb(fp->victim_gobj, gobj);
                return;
            }
            ftColl_8007BC90(gobj);

            if (fp->target_item_gobj) {
                if (!fp->x2225_b1) {
                    ft_PlaySFX(fp, fp->ft_data->x4C_sfx->x30, 0x7F, 0x40);
                }
                it_8027B4A4(gobj, fp->target_item_gobj);
                if (fp->x2194) {
                    fp->x2194(gobj);
                }
            }
        }
    }
}

// Fighter_8006CB94
static inline void msl_tick_interact(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    float func_8007BBCC_float_output;

    if (!fp->x221F_b3 && !fp->x2219_b1) {
        ftColl_800765E0();
        ftColl_80078C70(gobj);
        ft_8007C77C(gobj);
        ftColl_8007925C(gobj);
        if (ft_804D6570 || stage_info.x178) ftColl_8007BAC0(gobj);
        ft_8007C4BC(gobj);
        MslFtCollState* events = msl_core_ft_coll_state();
        if (events->damage_log0_count) ftColl_8007AB48(gobj);
        if (events->damage_log1_count)
            ftColl_8007AB80(gobj);
        else
            fp->dmg.x187c = fp->dmg.x18a0 = 0;
        if (!events->damage_log0_count) return;
        func_8007BBCC_float_output = ftColl_8007BBCC(gobj);
        if (func_8007BBCC_float_output > 0.0f) {
            ftCommon_8007FC7C(gobj, func_8007BBCC_float_output);
        }
    }
}

void Fighter_UnkTakeDamage_8006CC30(Fighter* fp, float arg0)
{
    Fighter_TakeDamage_8006CC7C(fp, arg0);
    ftCommon_8007EA90(fp, arg0);
}

void Fighter_TakeDamage_8006CC7C(Fighter* fp, float damage_amount)
{
    if (!fp->x2226_b4 || fp->x2226_b3) {
        fp->dmg.x1830_percent += damage_amount;
        if (fp->metal_timer != 0) {
            fp->metal_health -= damage_amount;
        }

        if (fp->x2034) {
            fp->x2038 -= damage_amount;
        }

        if (fp->dmg.x1830_percent > 999.0f) {
            fp->dmg.x1830_percent = 999.0f;
        }
        Player_SetHPByIndex(fp->player_id, fp->x221F_b4,
                            fp->dmg.x1830_percent);
        pl_8003EC9C(fp->player_id, fp->x221F_b4, fp->dmg.x1830_percent,
                    damage_amount);
        ftCo_800C8C84(fp->gobj);
    }
}

void Fighter_8006CDA4(Fighter* fp, s32 arg1)
{
    bool temp_bool;
    bool hold_item_bool = false;
    Vec3 vec;
    PAD_STACK(8);

    if (fp->item_gobj && !it_8026B2B4(fp->item_gobj)) {
        hold_item_bool = true;
    }

    temp_bool = !((fp->x2220_b3 || fp->x2220_b4 || ftCo_8008E984(fp)));
    vec = vec3_803B7494;

    if (fp->motion_id != 0x145 && (unsigned) fp->motion_id - 0x122 > 1 &&
        fp->dmg.x1860_element != 0xAU && !fp->x2226_b2)
    {
        if ( ///// giant if condition
            hold_item_bool && temp_bool &&
            ((HSD_Randi(p_ftCommonData->x418) < arg1) ||
             ((((it_8026B30C(fp->item_gobj) == 3) &&
                it_8026B594(fp->item_gobj))) &&
              !HSD_Randi(p_ftCommonData->x41C))))
        {
            if (fp->x1978) {
                Item_8026ABD8(fp->x1978, &vec, 1.0f);
            }
            Item_8026ABD8(fp->item_gobj, &vec, 1.0f);
        }
        if (fp->x197C) {
            if (HSD_Randi(p_ftCommonData->x418) < arg1) {
                ftCommon_8007F8E8(fp->gobj);
                Item_8026ABD8(fp->x197C, &vec, 1.0f);
                ftCommon_8007F9B4(fp->gobj);
            }
        }
    }
}

void Fighter_8006CF5C(Fighter* fp, s32 arg1)
{
    if (!fp->x2224_b2) {
        fp->dmg.x18F0 += arg1;
        ftCo_800BFFD0(fp, 8, 0);
        ftCommon_8007EBAC(fp, 2, 0);
    }
}

void Fighter_UnkSetFlag_8006CFBC(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->x2219_b7) {
        fp->x221A_b1 = 1;
    }
}

void Fighter_8006CFE0(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->x2219_b7) {
        if (!fp->allow_sdi) {
            if (!fp->dmg.x1954) {
                Fighter_8006D10C(gobj);
            }
        }
        fp->x2219_b7 = 0;
    }
}

inline void setBit(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    fp->x2219_b7 = 1;
}

void Fighter_UnkRecursiveFunc_8006D044(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->pre_hitlag_cb) {
        fp->pre_hitlag_cb(gobj);
    }

    fp->x2219_b5 = 1;

    if (fp->x1A5C && !fp->x2219_b7) {
        Fighter_GObj* new_gobj = gobj; ///< @todo What is going on here?
        setBit(new_gobj = fp->x1A5C);

        Fighter_UnkRecursiveFunc_8006D044(new_gobj);
    }
}

static void Fighter_8006D10C_Inline2(Fighter* fp)
{
    Fighter_GObj* gobj = fp->x1A5C;

    if (fp->x1A5C != NULL && !fp->x2219_b7) {
        Fighter_8006CFE0(gobj);
    }
}

static void Fighter_8006D10C_Inline1(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->x2219_b7) {
        if (!fp->allow_sdi && !fp->dmg.x1954) {
            if (fp->post_hitlag_cb) {
                fp->post_hitlag_cb(gobj);
            }
            fp->x2219_b5 = 0;
            Fighter_8006D10C_Inline2(fp);
        }
        fp->x2219_b7 = 0;
    }
}

void Fighter_8006D10C(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->post_hitlag_cb) {
        fp->post_hitlag_cb(gobj);
    }

    fp->x2219_b5 = 0;

    if (fp->x1A5C != NULL && !fp->x2219_b7) {
        Fighter_8006D10C_Inline1(fp->x1A5C);
    }
}

// Fighter_ProcessHit_8006D1EC
static inline void msl_tick_resolve(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;
    bool bool1 = 0;
    s32 motion_state_index = fp->motion_id;
    bool bool2 = 0;
    bool bool3 = 0;
    bool bool4 = 0;
    float forceAppliedOnHit;

    if (!fp->x221F_b3) {
        if (!fp->x221A_b7) {
            if (fp->shield_health < p_ftCommonData->x260_startShieldHealth) {
                fp->shield_health += p_ftCommonData->x27C;
                if (fp->shield_health > p_ftCommonData->x260_startShieldHealth)
                {
                    fp->shield_health = p_ftCommonData->x260_startShieldHealth;
                }
            }
        }

        if (fp->x221A_b7) {
            // GALE01 0x8006D2AC/0x8006D2CC: MWCC contracts both steps of the
            // shield-damage scale -- the light-shield lerp between x2DC and
            // x2E0, and the x284 scale over the x288 floor. Only the trailing
            // subtraction from shield_health stays a plain fsubs.
            fp->shield_health -= __fmadds(
                p_ftCommonData->x284,
                fp->x19A0_shieldDamageTaken *
                    (1.0f -
                     __fmadds(fp->lightshield_amount,
                              p_ftCommonData->x2E0 - p_ftCommonData->x2DC,
                              p_ftCommonData->x2DC)),
                p_ftCommonData->x288);
            if (fp->shield_health < 0.0f) {
                bool3 = 1;
                fp->shield_health = p_ftCommonData->x280_unkShieldHealth;
                /// this function is called when shield is broken
                pl_8003E058(fp->x19BC_shieldDamageTaken3, fp->x221F_b6,
                            fp->player_id, fp->x221F_b4);
            }
        }

        if (fp->dmg.x189C_unk_num_frames > 0.0f) {
            fp->dmg.x189C_unk_num_frames--;
            if (fp->dmg.x189C_unk_num_frames <= 0.0f && !fp->dmg.kb_applied) {
                fp->dmg.x189C_unk_num_frames = 0.0f;
                ftColl_8007BE3C(gobj);
            }
        }

        forceAppliedOnHit = fp->dmg.kb_applied;
        if (forceAppliedOnHit) {
            s32 ground_or_air = fp->ground_or_air;
            bool damage_bool;
            fp->dmg.x189C_unk_num_frames = 0.0f;
            Fighter_UnkTakeDamage_8006CC30(fp, fp->dmg.x1838_percentTemp);
            ftCo_Damage_CalcKnockback(fp);
            ftKb_SpecialN_800F5BA4(fp);

            if (fp->take_dmg_2_cb) {
                fp->take_dmg_2_cb(gobj);
            }

            if (!fp->no_kb) {
                switch (fp->x1828) {
                case 0:
                    ftCo_8008EC90(gobj);
                    break;
                case 1:
                    ftCommon_8007DB58(gobj);
                    ftCo_8008E908(gobj, 0.0f);
                    break;
                case 2:
                    ftCommon_8007DB58(gobj);
                    ftCo_8008E9D0(gobj);
                    break;
                case 3:
                    ftCommon_8007DB58(gobj);
                    ftCo_8008EB58(gobj);
                    break;
                }

                damage_bool = fp->dmg.x183C_applied;
                bool2 = 1;
                ftCo_80090594(fp, fp->dmg.x1860_element, damage_bool,
                              motion_state_index, ground_or_air,
                              fp->x1960_vibrateMult);
                ftCommon_8007ED50(fp, fp->dmg.x1838_percentTemp);
                bool1 = damage_bool;

            } else {
                switch (fp->kind) {
                case 0x1B:
                    ftMh_MS_341_8014FE58(gobj);
                    break;
                case 0x1C:
                    ftCh_Init_80156014(gobj);
                    break;
                default:
                    HSD_ASSERTREPORT(3085, 0,
                                     "ellegal flag fp->no_reaction_always\n");
                }
                ftCo_8008E9D0(gobj);
            }
        } else if (fp->dmg.x18a0) {
            bool1 = fp->dmg.x1840;
            bool4 = 1;
        } else if (fp->x19A4) {
            if (bool3) {
                ftCo_80098B20(gobj);
                ft_PlaySFX(fp, 0x82, 0x7F, 0x40);
            } else {
                if (fp->shield_hit_cb) {
                    fp->shield_hit_cb(gobj);
                }
            }
            bool1 = fp->x19A4;
        } else if (fp->dmg.int_value) {
            if ((fp->dmg.x191C) && (!fp->victim_gobj) &&
                (!fp->target_item_gobj))
            {
                ftCommon_8007DB58(gobj);
                ftCo_80099D9C(gobj);
            }
            bool1 = fp->dmg.int_value;
        } else if (fp->dmg.x1914) {
            if (fp->deal_dmg_cb) {
                fp->deal_dmg_cb(gobj);
            }
            bool1 = fp->dmg.x1914;
            if (fp->x2070.x2073 == 0x46U) {
                ftCommon_8007EBAC(fp, 0xE, 0);
            } else {
                ftCommon_8007EE0C(fp, fp->dmg.x1914);
            }
        } else {
            if (fp->dmg.x1924) {
                bool1 = fp->dmg.x1924;
            } else if (fp->ReflectAttr.x1A3C_damageOver) {
                ftCo_80098C9C(gobj);
            } else if (fp->ReflectAttr.x1A2C_reflectHitDirection) {
                if (fp->reflect_hit_cb) {
                    fp->reflect_hit_cb(gobj);
                }
            } else if (fp->AbsorbAttr.x1A40_absorbHitDirection) {
                if (ftData_OnAbsorb[fp->kind]) {
                    ftData_OnAbsorb[fp->kind](gobj);
                }
            } else if (fp->unk_gobj != NULL) {
                if (fp->hurtbox_detect_cb) {
                    fp->hurtbox_detect_cb(gobj);
                }
            }
        }

        if (!forceAppliedOnHit && fp->dmg.x1838_percentTemp) {
            Fighter_UnkTakeDamage_8006CC30(fp, fp->dmg.x1838_percentTemp);
            ftKb_SpecialN_800F5C34(fp);
            ftCommon_800804FC(fp);
        }
        ftCo_800C8D00(gobj);

        if (bool1) {
            fp->dmg.x195c_hitlag_frames = ftCommon_CalcHitlag(
                bool1, motion_state_index, fp->x1960_vibrateMult);
            if (fp->dmg.x195c_hitlag_frames < fp->x1964) {
                fp->dmg.x195c_hitlag_frames = fp->x1964;
            }
            if (fp->dmg.x195c_hitlag_frames > 0.0f) {
                if (fp->dmg.x195c_hitlag_frames >
                    p_ftCommonData->x194_unkHitLagFrames)
                {
                    fp->dmg.x195c_hitlag_frames =
                        p_ftCommonData->x194_unkHitLagFrames;
                }
                fp->allow_sdi = 1;
                if (bool2) {
                    fp->x221A_b3 = 1;
                }
                if (bool4) {
                    fp->dmg.x189C_unk_num_frames = fp->dmg.x195c_hitlag_frames;
                }
                if (!fp->x2219_b5) {
                    Fighter_UnkRecursiveFunc_8006D044(gobj);
                }
            }
        } else {
            ftCo_80090718(fp);
        }

        if (fp->x221A_b0 || fp->dmg.x1958) {
            if (!fp->x2219_b5) {
                Fighter_UnkRecursiveFunc_8006D044(gobj);
            }

            if (fp->x221A_b0) {
                fp->x2219_b7 = 1;
                fp->x221A_b0 = 0;
            } else {
                if (fp->dmg.x1958 > fp->dmg.x1954) {
                    fp->dmg.x1954 = fp->dmg.x1958;
                }
                fp->dmg.x1958 = 0.0f;
            }
        }

        if (fp->dmg.x1928) {
#ifdef MSL_CORE_HOSTED
            // Retail DOL 0x8006D8D8 initializes grounded attacker shield
            // knockback with one scalar-single fmadds.
            float eval = __fmadds(fp->dmg.x1928, p_ftCommonData->x3E0,
                                  p_ftCommonData->x3E4);
#else
            float eval =
                (fp->dmg.x1928 * p_ftCommonData->x3E0) + p_ftCommonData->x3E4;
#endif
            fp->xF4_ground_attacker_shield_kb_vel =
                (fp->dmg.x192c < 0.0f) ? eval : -eval;
            ftCommon_8007E2A4(gobj);
        }

        memset(fp->dmg.msl_damage, 0, sizeof(fp->dmg.msl_damage));
        fp->x1828 = 0;
        fp->unk_gobj = NULL;
        fp->x221C_b5 = 0;
        fp->x19A0_shieldDamageTaken = 0;
        fp->x19A4 = 0;
        fp->x19A8 = 0;
        fp->ReflectAttr.x1A3C_damageOver = 0;
        fp->ReflectAttr.x1A2C_reflectHitDirection = 0.0f;
        fp->AbsorbAttr.x1A40_absorbHitDirection = 0.0f;
        fp->AbsorbAttr.x1A44_damageTaken = 0;
        fp->AbsorbAttr.x1A48_hitsTaken = 0;
        fp->x1960_vibrateMult = 1.0f;
        fp->x1964 = 0.0f;

        if (fp->x2100 != -1 && (!fp->x2219_b6 || fp->dmg.x18F4)) {
            ftCo_800C2FD8(gobj);
        }
#ifndef MSL_CORE_HOSTED
        ftCo_800A0DA4(fp);
#else
        // The CPU input tree reads every fighter's hurt-capsule extents
        // (x1A88.x55C/x560/x564/x568): the follower think consumes the
        // leader's x564 approach radius and ftcpuattack range checks consume
        // any target's spans. Ordinary contacts read on demand before
        // this phase. ftColl_8007AF28 invalidates them before the next
        // contact pass. The dynamics solver reads its own link positions
        // and the parent joint. The draw boundary publishes the matrices
        // for ftCo_8009CB40 independently of these capsule endpoints.
        if (msl_fighter_cpu_input_live()) {
            ftCo_800A0DA4(fp);
        }
#endif
    }
}

void Fighter_8006D9AC(Fighter_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);

    if (fp->x221F_b3 || fp->x2219_b5) {
        return;
    }

    ftCo_8009E0A8(gobj);
}

// Fighter_UnkCallCameraCallback_8006D9EC
static inline void msl_tick_camera(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (!fp->x221F_b3) {
#ifndef MSL_CORE_HOSTED
        ftCommon_8008021C(gobj);
#endif
        HSD_GObjEvent callback =
#ifdef MSL_CORE_HOSTED
            fp->msl_action->cam_cb;
#else
            fp->cam_cb;
#endif
        if (callback) {
            callback(gobj);
        }
    }
}

// Fighter_8006DA4C
static inline void msl_tick_finish(Fighter* fp)
{
    Fighter_GObj* gobj = fp->gobj;

    if (!fp->x221F_b3) {
        Player_80032828(fp->player_id, fp->x221F_b4, &fp->cur_pos);
        Player_SetFacingDirectionConditional(fp->player_id, fp->x221F_b4,
                                             fp->facing_dir);
#ifndef MSL_CORE_HOSTED
        // Per-frame bonus/result-screen statistics have no gameplay consumer
        // in the headless versus runtime. Position and facing publication
        // above remain live source state.
        // refs/melee/src/melee/pl/plbonuslib.c::pl_8003FAA8
        pl_8003FAA8(fp->player_id, fp->x221F_b4, &fp->cur_pos, &fp->prev_pos);
#endif
    }
}

// The source Fighter_Create installs fifteen phases on link 8 and
// Item_8026862C installs ten on link 9. Both use entity order. Read
// the item head after the fighters, since fighters can create and
// destroy items at the current priority.
static inline __attribute__((always_inline)) void
msl_item_phase(HSD_GObjContext* context, u64 mask, int priority)
{
    if ((unsigned)priority <= 16 && ((1u << priority) & MSL_ITEM_PHASES) &&
        context->init_data.p_link_max >= MSL_ITEM_LINK &&
        !(mask & (1u << MSL_ITEM_LINK)) && context->entities->items)
        msl_items(context, context->entities->items, priority);
}

static inline __attribute__((always_inline)) void
msl_run_priority(HSD_GObjContext* context, u64 mask, int priority,
                 void (*phase)(Fighter*))
{
    context->current_proc_priority = priority;
    HSD_GObjProc** heads = &context->proc_heads[2 * priority];
    if (heads[0])
        msl_run_events(context, mask, heads[0]);
    if (phase && !(mask & (UINT64_C(1) << MSL_FIGHTER_LINK)) &&
        context->init_data.p_link_max >= MSL_FIGHTER_LINK)
    {
        HSD_GObj* member = context->entities->fighters;
        // The action, item and effect interpreters observe the current
        // s_link. No process record is stored in the match for a fighter.
        HSD_GObjProc active;
        active.s_link = priority;
        context->current_proc = &active;
        while (member) {
            if (member->classifier == HSD_GOBJ_CLASS_FIGHTER) {
                context->current_proc_gobj = member;
#ifdef MSL_SUBSYSTEM_PROFILE
                uint64_t started = msl_profile_cycles();
#endif
                phase(GET_FIGHTER(member));
#ifdef MSL_SUBSYSTEM_PROFILE
                msl_profile_add_owner((uintptr_t) phase,
                                      msl_profile_cycles() - started);
#endif
                if (__builtin_expect(context->pending.b1, 0)) {
                    HSD_GObj* next = member->next;
                    context->pending.b0 = 1;
                    HSD_GObjPLink_80390228(member);
                    context->pending.flags = 0;
                    member = next;
                    continue;
                }
            }
            member = member->next;
        }
        context->current_proc_gobj = NULL;
        context->current_proc = NULL;
    }
    msl_item_phase(context, mask, priority);
    if (priority == 15 && context->init_data.p_link_max >= MSL_EFFECT_LINK &&
        !(mask & (1u << MSL_EFFECT_LINK)) && context->entities->x2C)
        msl_age_effects(context->entities->x2C);
    if (heads[1])
        msl_run_events(context, mask, heads[1]);
}

__attribute__((hot, optimize("O3"))) void
msl_run_gameplay(HSD_GObjContext* context, u64 proc_link_mask)
{
    context->proc_epoch += 1;
    if (context->proc_epoch > 2) {
        context->proc_epoch = 0;
    }
#define MSL_PRIORITY(n, fn)                                                    \
    do {                                                                       \
        if ((n) > context->init_data.gproc_pri_max)                            \
            return;                                                            \
        msl_run_priority(context, proc_link_mask, (n), (fn));                  \
    } while (0)
    MSL_PRIORITY(0, msl_tick_hitlag);
    MSL_PRIORITY(1, msl_tick_time);
    MSL_PRIORITY(2, msl_tick_cpu);
    MSL_PRIORITY(3, msl_tick_control);
    MSL_PRIORITY(4, msl_tick_motion);
    MSL_PRIORITY(5, NULL);
    MSL_PRIORITY(6, msl_tick_map);
    MSL_PRIORITY(7, msl_tick_foot);
    MSL_PRIORITY(8, msl_tick_attachment);
    MSL_PRIORITY(9, msl_tick_contact);
    MSL_PRIORITY(10, NULL);
    MSL_PRIORITY(11, NULL);
    MSL_PRIORITY(12, msl_tick_grab);
    MSL_PRIORITY(13, msl_tick_interact);
    MSL_PRIORITY(14, msl_tick_resolve);
    MSL_PRIORITY(15, NULL);
}

__attribute__((hot, optimize("O3"))) void
msl_run_secondary(HSD_GObjContext* context, u64 proc_link_mask)
{
    int priority;
    // The fighter half of phase 16 is complete.
    if (context->init_data.gproc_pri_max < 16)
        return;
    context->current_proc_priority = 16;
    msl_item_phase(context, proc_link_mask, 16);
    if (context->proc_heads[33])
        msl_run_events(context, proc_link_mask, context->proc_heads[33]);
    MSL_PRIORITY(17, NULL);
    MSL_PRIORITY(18, msl_tick_camera);
    MSL_PRIORITY(19, NULL);
    MSL_PRIORITY(20, NULL);
    MSL_PRIORITY(21, NULL);
    MSL_PRIORITY(22, msl_tick_finish);
#undef MSL_PRIORITY
    for (priority = 23; priority <= context->init_data.gproc_pri_max;
         ++priority) {
        msl_run_priority(context, proc_link_mask, priority, NULL);
    }
}

void Fighter_Unload_8006DABC(void* user_data)
{
    /// @remarks This doesn't use #GET_FIGHTER, but since it appears to pass it
    ///          directly it's probably just written directly.
    Fighter* fp = (Fighter*) (user_data);
    int kind = fp->kind;

    if (ftData_OnUserDataRemove[kind]) {
        ftData_OnUserDataRemove[kind](fp->gobj);
    }

    ftColl_8007B8E8(fp->gobj);
    efAsync_QueueClear(&fp->x60C);
    it_8026B7F8(fp->gobj);
    Camera_800290D4(fp->x890_cameraBox);
    ftCo_UnloadDynamicBones(fp);
    ftColl_800765AC(fp->gobj);
    ft_80088C5C(fp->gobj);
    lbShadow_8000EE8C(&fp->x20A4);

    if (fp->x20A0_accessory) {
        HSD_JObjRemoveAll(fp->x20A0_accessory);
    }

    HSD_JObjRemoveAll(fp->x8AC_animSkeleton);
    HSD_JObjUnref(fp->x2184);
    ftData_800859A8(fp);
    HSD_LObjRemoveAll(fp->x588);
    Player_80031FB0(fp->player_id, fp->x221F_b4);

#ifndef MSL_CORE_NATIVE
    HSD_ObjFree(&fighter_x59C_alloc_data, fp->x59C);
    HSD_ObjFree(&fighter_x59C_alloc_data, fp->x5A0);
#endif
    HSD_ObjFree(&fighter_parts_alloc_data, fp->parts);
    HSD_ObjFree(&fighter_dobj_list_alloc_data, fp->dobj_list.data);
    HSD_ObjFree(&fighter_x2040_alloc_data, fp->x203C.data);
    HSD_ObjFree(&fighter_dat_attrs_alloc_data, fp->dat_attrs_backup);
    HSD_ObjFree(&fighter_alloc_data, fp);
}
