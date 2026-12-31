#include "runtime/fighter_pose.h"
#include "ftdynamics.h"

#include <placeholder.h>
#include <platform.h>

#include "ft/forward.h"

#include "ft/ft_0877.h"
#include "ft/ftcoll.h"
#include "ft/fighter.h"
#include "ft/inlines.h"
#include "ft/types.h"
#include "gr/ground.h"
#include "lb/lb_00B0.h"
#include "lb/lbcollision.h"
#include "lb/lbspdisplay.h"

#include <stddef.h>
#include <baselib/debug.h>
#include <baselib/jobj.h>

#pragma force_active on

void ftCo_8009CB40(Fighter* fp, ssize_t bone_idx, bool arg2, s32 count)
{
    ftDynamics* dyn = fp->ft_data->x2C;
    PAD_STACK(8);
    if (dyn->dynamicsNum != 0) {
        s32 bone_id;
        s32 flag;
        HSD_JObj* var_r30;
        s32 var_r29;
        struct DynamicsData* data;
        s32 inverse_flag;
        HSD_JObj* temp_jobj;
        bone_id = dyn->ftDynamicBones->array[bone_idx].bone_id;
        if (arg2 == 0) {
            flag = 0;
        } else {
            flag = 1;
        }
        var_r30 = fp->parts[bone_id].joint;
        var_r29 = 0;
        if (arg2 == 1) {
            fp->dynamic_bone_sets[bone_idx].bone_id = count;
        } else {
            fp->dynamic_bone_sets[bone_idx].bone_id = 0x100;
        }
        data = fp->dynamic_bone_sets[bone_idx].dyn_desc.data;
        {
            s32 tmp = 1 - flag;
            inverse_flag = tmp;
        }
        while (data != NULL) {
            if (var_r29 < count) {
                if (inverse_flag != 0 &&
                    !msl_fighter_part_flag_b0(fp, bone_id))
                {
                    data->desc.lb_unk0.unk_2C.x =
                        data->desc.lb_unk0.jobj->mtx[0][3];
                    data->desc.lb_unk0.unk_2C.y =
                        data->desc.lb_unk0.jobj->mtx[1][3];
                    data->desc.lb_unk0.unk_2C.z =
                        data->desc.lb_unk0.jobj->mtx[2][3];
                    data->desc.lb_unk0.unk_44 = 0.0f;
                    {
                        HSD_JObj* tmp_jobj = data->desc.lb_unk0.jobj;
                        temp_jobj = tmp_jobj;
                    }
                    HSD_JObjSetTranslate(temp_jobj,
                                         &data->desc.lb_unk0.translate);
                    temp_jobj = data->desc.lb_unk0.jobj;
                    HSD_JObjSetScale(temp_jobj, &data->desc.lb_unk0.scale);
                }
                if (msl_fighter_part_flag_b0(fp, bone_id) != inverse_flag) {
                    msl_pose_invalidate_body(fp->parts[bone_id].joint);
                    msl_fighter_set_part_flag_b0(fp, bone_id, inverse_flag);
                }
            } else {
                if (flag != 0 && !msl_fighter_part_flag_b0(fp, bone_id)) {
                    data->desc.lb_unk0.unk_2C.x =
                        data->desc.lb_unk0.jobj->mtx[0][3];
                    data->desc.lb_unk0.unk_2C.y =
                        data->desc.lb_unk0.jobj->mtx[1][3];
                    data->desc.lb_unk0.unk_2C.z =
                        data->desc.lb_unk0.jobj->mtx[2][3];
                    data->desc.lb_unk0.unk_44 = 0.0f;
                    temp_jobj = data->desc.lb_unk0.jobj;
                    HSD_JObjSetTranslate(temp_jobj,
                                         &data->desc.lb_unk0.translate);
                    temp_jobj = data->desc.lb_unk0.jobj;
                    HSD_JObjSetScale(temp_jobj, &data->desc.lb_unk0.scale);
                }
                if (msl_fighter_part_flag_b0(fp, bone_id) != flag) {
                    msl_pose_invalidate_body(fp->parts[bone_id].joint);
                    msl_fighter_set_part_flag_b0(fp, bone_id, flag);
                }
            }
            if (msl_fighter_part_flag_b0(fp, bone_id)) {
                HSD_JObjClearFlags(var_r30, 0x20000U);
            }
            var_r30 = HSD_JObjGetChild(var_r30);
            data = data->next;
            var_r29++;
            bone_id++;
        }
    }
}

void ftCo_8009CF84(Fighter* fp)
{
    ftData* data = fp->ft_data;
    fp->dynamics_num = data->x2C->dynamicsNum;
    if (fp->dynamics_num >= Ft_Dynamics_NumMax) {
        HSD_ASSERTREPORT(109, 0, "fighter dynamics num over!\n");
    }
    {
        ssize_t i;
        for (i = 0; i < data->x2C->dynamicsNum; i++) {
            BoneDynamicsDesc* bones = &data->x2C->ftDynamicBones->array[i];
            DynamicsDesc init = bones->dyn_desc;
#ifdef MSL_CORE_HOSTED
            // PlFx.dat x2C, x30 and attack scripts. Only tail parts 17
            // and 18 carry gameplay geometry. lb_8001044C reads the old
            // position of the next link and writes its new position from
            // the parent. Keep 19 as that endpoint. Its rotation and the
            // tip at 20 have no upstream effect or gameplay reader.
            if (fp->kind == FTKIND_FOX && bones->bone_id == 17 &&
                init.count == 4)
                init.count = 3;
#endif
            lb_8000FD48(fp->parts[bones->bone_id].joint,
                        &fp->dynamic_bone_sets[i].dyn_desc,
                        init.count);
            fp->dynamic_bone_sets[i].bone_id = 0;
            ftCo_8009CB40(fp, i, 1, 0);
            lb_80011710(&init, &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

#ifdef MSL_CORE_HOSTED
static bool ftCo_DynamicsOwnsHurtCapsule(Fighter* fp, DynamicsDesc* desc)
{
    struct DynamicsData* dynamics;
    u32 hurt_index;
    bool retained = false;

    for (dynamics = desc->data; dynamics != NULL; dynamics = dynamics->next) {
        HSD_JObj* joint = dynamics->desc.lb_unk0.jobj;
        for (hurt_index = 0; hurt_index < fp->hurt_capsules_len;
             ++hurt_index)
        {
            if (fp->hurt_capsules[hurt_index].capsule.bone == joint) {
                fp->msl_dynamic_hurt |= 1u << hurt_index;
                retained = true;
            }
        }
    }
    return retained;
}

void ftCo_HeadlessPruneDynamics(Fighter* fp)
{
    ssize_t i;

    fp->msl_dynamic_hurt = 0;

    // Fighter dynamics only mutate their secondary JObj chains. In the
    // headless gameplay graph, a chain remains live when a source hurt
    // capsule reads one of those JObjs through lb_8000B1CC. The supported
    // source-data audit also covers move hitbox, shield, reflector, absorber,
    // item-attachment, and character callback bone owners; none references a
    // chain rejected by this predicate. This retains Fox's tail and Puff's
    // body chains while removing hair, cloth, and cape solvers whose only
    // consumers are ftDraw/lbColl debug presentation.
    // refs/melee/src/melee/ft/{ftdynamics.c,ftcoll.c}
    // refs/melee/src/melee/lb/{lb_00B0.c,lbspdisplay.c,lbcollision.c}
    // extracted data/anims/*.dyn.bin, data/hurtcaps/*.bin, MSLFTSC1
    for (i = 0; i < fp->dynamics_num; ++i) {
        DynamicsDesc* desc = &fp->dynamic_bone_sets[i].dyn_desc;
        if (desc->data != NULL &&
            !ftCo_DynamicsOwnsHurtCapsule(fp, desc))
        {
            lb_8000FD18(desc);
        }
    }
}

void msl_fighter_refresh_dynamics_matrices(Fighter* fp)
{
    ssize_t i;

    // ftCo_8009CB40 reads the previous draw's matrices to reanchor a chain
    // when animation hands it back to dynamics. Hitlag pauses the solve,
    // but the draw still updates the joints moved by hitlag callbacks.
    // refs/melee/src/melee/ft/ftdrawcommon.c::ftDrawCommon_80080E18
    for (i = 0; i < fp->dynamics_num; ++i) {
        struct DynamicsData* link = fp->dynamic_bone_sets[i].dyn_desc.data;
        for (; link != NULL; link = link->next) {
            HSD_JObj* jobj = link->desc.lb_unk0.jobj;
            if (jobj != NULL) {
                HSD_JObjSetupMatrix(jobj);
            }
        }
    }
}

#if defined(MSL_NATIVE_INLINE_FMADDS) && defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
void ftCo_HeadlessPublishDynamicHurtCapsules(Fighter* fp)
{
    for (u32 active = fp->msl_dynamic_hurt; active; active &= active - 1) {
        unsigned i = __builtin_ctz(active);
        lbColl_800083C4(&fp->hurt_capsules[i].capsule);
    }
}
#endif

void ftCo_8009D074(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_KOOPA];
    fp->dynamics_num = hat->hat_dynamics[2]->dynamicsNum;
    HSD_ASSERTREPORT(135, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[2]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = 0;
            lb_80011710(
                &hat->hat_dynamics[2]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D18C(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_ZELDA];
    fp->dynamics_num = hat->hat_dynamics[2]->dynamicsNum;
    HSD_ASSERTREPORT(167, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[2]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = 0;
            lb_80011710(
                &hat->hat_dynamics[2]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D2A4(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_NANA];
    fp->dynamics_num = hat->hat_dynamics[2]->dynamicsNum;
    HSD_ASSERTREPORT(199, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[2]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = 0;
            lb_80011710(
                &hat->hat_dynamics[2]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D3BC(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_FALCO];
    fp->dynamics_num = hat->hat_dynamics[2]->dynamicsNum;
    HSD_ASSERTREPORT(232, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[2]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = 0;
            lb_80011710(
                &hat->hat_dynamics[2]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D4D4(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_KIRBY];
    fp->dynamics_num = hat->hat_dynamics[1]->dynamicsNum;
    HSD_ASSERTREPORT(265, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[1]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = 0;
            lb_80011710(
                &hat->hat_dynamics[1]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D5EC(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_MARS];
    fp->dynamics_num = hat->hat_dynamics[0]->dynamicsNum;
    HSD_ASSERTREPORT(298, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[0]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = FtPart_TopN;
            lb_80011710(
                &hat->hat_dynamics[0]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D704(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_LINK];
    fp->dynamics_num = hat->hat_dynamics[2]->dynamicsNum;
    HSD_ASSERTREPORT(331, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[2]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = 0; j < (signed) article->bone_id; j++) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = FtPart_TopN;
            lb_80011710(
                &hat->hat_dynamics[2]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009D81C(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_YOSHI];
    ftDynamics* dynamics = hat->hat_dynamics[3];
    PAD_STACK(2 * 4);
    HSD_ASSERTREPORT(364, dynamics->dynamicsNum < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    fp->dynamics_num = 0;
    for (ssize_t i = 0; i < dynamics->dynamicsNum; i++) {
        BoneDynamicsDesc* source = &dynamics->ftDynamicBones->array[i];
        s32 bone_id = source->bone_id;
        HSD_JObj* joint = fp->parts[bone_id].joint;
#ifdef MSL_CORE_NATIVE
        // ftParts_800753D4 marks the visual copy-hat accessory cold.
        if (joint->flags & JOBJ_MSL_GAMEPLAY_COLD) {
            continue;
        }
#endif
        BoneDynamicsDesc* target = &fp->dynamic_bone_sets[fp->dynamics_num++];
        msl_pose_invalidate_body(fp->parts[bone_id].joint);
        msl_fighter_set_part_flag_b0(fp, bone_id, true);
        lb_8000FD48(joint, &target->dyn_desc, source->dyn_desc.count);
        target->bone_id = FtPart_TopN;
        lb_80011710(&source->dyn_desc, &target->dyn_desc);
    }
}

void ftCo_8009D920(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_LUIGI];
    fp->dynamics_num = hat->hat_dynamics[1]->dynamicsNum;
    HSD_ASSERTREPORT(388, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[1]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            {
                ssize_t j;
                for (j = article->bone_id; j > 0; j--) {
                    if (cur->child != NULL) {
                        cur = cur->child;
                        continue;
                    }
                    while (cur->next == NULL) {
                        cur = cur->parent;
                    }
                    cur = cur->next;
                }
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = FtPart_TopN;
            lb_80011710(
                &hat->hat_dynamics[1]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009DA38(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_GANON];
    fp->dynamics_num = hat->hat_dynamics[1]->dynamicsNum;
    HSD_ASSERTREPORT(421, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            BoneDynamicsDesc* article =
                &hat->hat_dynamics[1]->ftDynamicBones->array[i];
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ssize_t j;
            for (j = article->bone_id; j > 0; j--) {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            lb_8000FD48(cur, &fp->dynamic_bone_sets[i].dyn_desc,
                        article->dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = FtPart_TopN;
            lb_80011710(
                &hat->hat_dynamics[1]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

/// #ftCo_8009DB50

static inline bool inlineA0(Fighter* fp)
{
    u32 temp_r0 = fp->x619_costume_id;
    if (temp_r0 == 2) {
        return 0;
    }
    if (temp_r0 == 3) {
        return 1;
    }
    return 3;
}

void ftCo_8009DC54(Fighter* fp)
{
    ssize_t idx;
    ftData* data = fp->ft_data;
    if (fp->x619_costume_id == 2) {
        idx = 0;
    } else if (fp->x619_costume_id == 3) {
        idx = 1;
    } else {
        return;
    }
    fp->dynamics_num = 3;
    HSD_ASSERTREPORT(490, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t bone_idx = idx * 2 + 1;
        BoneDynamicsDesc* dyn = fp->dynamic_bone_sets;
        ssize_t i = 0;
        do {
            HSD_JObj* cur = fp->fv.kb.hat.jobj;
            ftDynamics* dynamics = data->x2C;
            ssize_t j;
            for (j = 0;
                 j <
                 (signed) dynamics->ftDynamicBones->array[bone_idx].bone_id;
                 j++)
            {
                if (cur->child != NULL) {
                    cur = cur->child;
                    continue;
                }
                while (cur->next == NULL) {
                    cur = cur->parent;
                }
                cur = cur->next;
            }
            {
                DynamicsDesc* desc = &fp->dynamic_bone_sets[i + 1].dyn_desc;
                lb_8000FD48(
                    cur, desc,
                    data->x2C->ftDynamicBones->array[bone_idx].dyn_desc.count);
                dyn[1].bone_id = FtPart_TopN;
                lb_80011710(
                    &data->x2C->ftDynamicBones->array[bone_idx].dyn_desc,
                    desc);
            }
            i++;
            bone_idx++;
            dyn++;
        } while (i < 2);
    }
}

void ftCo_8009DB50(Fighter* fp)
{
    KirbyHatStruct* hat = ft_80459B88.hats[FTKIND_PURIN];
    PAD_STACK(2 * 4);
    fp->dynamics_num = hat->hat_dynamics[4]->dynamicsNum;
    HSD_ASSERTREPORT(455, fp->dynamics_num < Ft_Dynamics_NumMax,
                     "fighter dynamics num over!\n");
    {
        ssize_t i;
        for (i = 0; i < fp->dynamics_num; i++) {
            s32 bone_id =
                hat->hat_dynamics[4]->ftDynamicBones->array[i].bone_id;
            msl_pose_invalidate_body(fp->parts[bone_id].joint);
            msl_fighter_set_part_flag_b0(fp, bone_id, true);
            lb_8000FD48(
                fp->parts[bone_id].joint, &fp->dynamic_bone_sets[i].dyn_desc,
                hat->hat_dynamics[4]->ftDynamicBones->array[i].dyn_desc.count);
            fp->dynamic_bone_sets[i].bone_id = FtPart_TopN;
            lb_80011710(
                &hat->hat_dynamics[4]->ftDynamicBones->array[i].dyn_desc,
                &fp->dynamic_bone_sets[i].dyn_desc);
        }
    }
}

void ftCo_8009DD94(Fighter_GObj* gobj, bool arg1)
{
    Fighter* fp = GET_FIGHTER(gobj);
    ssize_t dynamics_num = fp->dynamics_num;
    HSD_JObj* cur;
    ssize_t i;
    BoneDynamicsDesc* dyn = fp->dynamic_bone_sets;
    bool ret_B0;
    f32 scale_x;
    PAD_STACK(8);

    if (dynamics_num != 0 && stage_info.internal_stage_id == FLATZONE) {
        HSD_JObj* jobj = GET_JOBJ(gobj);
        scale_x = jobj->scale.x;
        jobj->scale.x = fp->x34_scale.y;
        HSD_JObjSetMtxDirty(jobj);
    }
    {
        FighterKind kind;
        if (fp->x34_scale.y < 1.0f || fp->x34_scale.y > 1.0f) {
            ret_B0 = false;
        } else {
            kind = fp->kind;
            if (kind == FTKIND_MEWTWO && fp->motion_id >= 0xDF &&
                fp->motion_id <= 0xE8)
            {
                ret_B0 = true;
            } else if (fp->ground_or_air == GA_Air || kind == FTKIND_KOOPA ||
                       kind == FTKIND_GKOOPS)
            {
                ret_B0 = false;
            } else {
                ret_B0 = true;
            }
        }
        ftColl_8007AF60(gobj);
        ftCo_8009E614(fp);
        if (fp->kind == FTKIND_PEACH) {
            for (i = 0; i < dynamics_num - 1; i++, dyn++) {
                lb_8001044C(&dyn->dyn_desc, &fp->x1670, fp->x166C,
                            fp->cur_pos.y, arg1, dyn->bone_id, 3, ret_B0);
            }
            lb_8001044C(&dyn->dyn_desc, &fp->x1670, fp->x166C, fp->cur_pos.y,
                        arg1, dyn->bone_id, 0, ret_B0);
        } else if (fp->kind == FTKIND_MEWTWO) {
            for (i = 0; i < dynamics_num; i++, dyn++) {
                lb_8001044C(&dyn->dyn_desc, &fp->x1670, fp->x166C,
                            fp->cur_pos.y, arg1, dyn->bone_id, 8, ret_B0);
            }
        } else {
            for (i = 0; i < dynamics_num; i++, dyn++) {
                lb_8001044C(&dyn->dyn_desc, &fp->x1670, fp->x166C,
                            fp->cur_pos.y, arg1, dyn->bone_id, 0, ret_B0);
            }
        }
    }
    if (dynamics_num != 0 && stage_info.internal_stage_id == FLATZONE) {
        HSD_JObj* jobj = GET_JOBJ(gobj);
        jobj->scale.x = scale_x;
        HSD_JObjSetMtxDirty(jobj);
        dyn = fp->dynamic_bone_sets;
        i = 0;
        while (i < dynamics_num) {
            cur = dyn->dyn_desc.data->desc.lb_unk0.jobj;
            while (cur->child != NULL) {
                cur = cur->child;
            }
            HSD_JObjSetupMatrix(cur);
            i++;
            dyn++;
        }
    }
}

void ftCo_8009E0A8(Fighter_GObj* gobj)
{
    ftCo_8009DD94(gobj, GET_FIGHTER(gobj)->x2228_b1);
}

void ftCo_UnloadDynamicBones(Fighter* fp)
{
    ssize_t i;
    for (i = 0; i < fp->dynamics_num; i++) {
        lb_8000FD18(&fp->dynamic_bone_sets[i].dyn_desc);
    }
    fp->dynamics_num = 0;
}

void ftCo_8009E140(Fighter* fp, bool arg1)
{
    ssize_t i;
    PAD_STACK(2 * 4);
    if (fp->kind == FTKIND_KIRBY) {
        return;
    }
    if (fp->kind == FTKIND_PURIN) {
        ftCo_8009CB40(fp, 0, arg1, 0);
        return;
    }
    for (i = 0; i < fp->dynamics_num; i++) {
        ftCo_8009CB40(fp, i, arg1, 0);
    }
}

HSD_JObj* ftCo_8009E1D4(HSD_JObj* arg0, HSD_JObj* arg1, HSD_JObj* arg2)
{
    HSD_JObj* temp;
    if (arg0 == arg2) {
        return arg1;
    }
    if (arg0->child != NULL) {
        temp = ftCo_8009E1D4(arg0->child, arg1->child, arg2);
        if (temp != NULL) {
            return temp;
        }
    }
    if (arg0->next != NULL) {
        temp = ftCo_8009E1D4(arg0->next, arg1->next, arg2);
        if (temp != NULL) {
            return temp;
        }
    }
    return NULL;
}

enum_t ftCo_8009E318(Fighter_GObj* gobj, enum Fighter_Part arg1, f32 arg2)
{
    Fighter* fp = GET_FIGHTER(gobj);
    HSD_JObj* part_jobj = fp->parts[arg1].joint;
    ssize_t i;
    for (i = 0; i < fp->dynamics_num; i++) {
        ssize_t j;
        struct DynamicsData* cur;
        for (cur = fp->dynamic_bone_sets[i].dyn_desc.data, j = 0; cur != NULL;
             cur = cur->next, j++)
        {
            if (cur->desc.lb_unk0.jobj == part_jobj) {
                if (msl_fighter_part_flag_b0(fp, arg1)) {
                    msl_pose_invalidate_body(fp->parts[arg1].joint);
                    msl_fighter_set_part_flag_b0(fp, arg1, false);
                    fp->dynamic_bone_sets[i].bone_id = j + 1;
                    goto exit_true;
                } else {
                    msl_pose_invalidate_body(fp->parts[arg1].joint);
                    msl_fighter_set_part_flag_b0(fp, arg1, true);
                    fp->dynamic_bone_sets[i].bone_id = j;
                    goto exit_false;
                }
            }
        }
    }
    return -1;
exit_true: {
    if (fp->x590 != 0) {
        ftAnim_8006EED4(fp, arg1, fp->x590, arg2, fp->frame_speed_mul);
    }
    return 0;
}
exit_false: {
    HSD_JObj* walk_jobj =
        ftCo_8009E1D4(GET_JOBJ(gobj), fp->x8AC_animSkeleton, part_jobj);
    ftAnim_80070758(part_jobj);
    ftAnim_80070758(walk_jobj);
    return 0;
}
}

void ftCo_8009E4A8(Fighter* fp)
{
    float frame = fp->cur_anim_frame;
    float speed = fp->frame_speed_mul;
    int i;

    if (Fighter_AnimFlag(fp, 4)) {
        s32* tree = fp->ft_data->x2C->x10[fp->x28[fp->anim_id][1]];
        if (tree != NULL) {
            for (i = 0; i < fp->dynamics_num; i++) {
                ftCo_8009CB40(fp, i, 1, tree[i]);
                if (fp->x590 != NULL) {
                    ftAnim_8006EED4(
                        fp, fp->ft_data->x2C->ftDynamicBones->array[i].bone_id,
                        fp->x590, frame, speed);
                }
            }
        }
    } else if (Fighter_AnimFlag(fp, 3)) {
        for (i = 0; i < fp->dynamics_num; i++) {
            ftCo_8009CB40(fp, i, 0, 0);
            if (fp->x590 != NULL) {
                ftAnim_8006EED4(
                    fp, fp->ft_data->x2C->ftDynamicBones->array[i].bone_id,
                    fp->x590, frame, speed);
            }
        }
    }
}

void ftCo_8009E614(Fighter* fp)
{
    if ((fp->kind == FTKIND_MARS || fp->kind == FTKIND_EMBLEM) &&
        !fp->x2227_b6)
    {
        int x = lb_80011ABC();
        if (x == -1) {
            ftCo_8009E4A8(fp);
            return;
        }
        if (x == +1) {
            ssize_t i;
            ftData* data = fp->ft_data;
            float frame_speed_mul, cur_anim_frame;
            cur_anim_frame = fp->cur_anim_frame;
            frame_speed_mul = fp->frame_speed_mul;
            if (Fighter_AnimFlag(fp, 4) || Fighter_AnimFlag(fp, 3)) {
                for (i = 0; i < data->x2C->dynamicsNum; i++) {
                    ftCo_8009CB40(fp, i, 1, 0);
                }
                if (fp->x590 != 0) {
                    ftAnim_8006EBE8(fp->gobj, cur_anim_frame, frame_speed_mul,
                                    0.0f);
                    ftAnim_8006E9B4(fp->gobj);
                }
            }
        }
    }
}

bool ftCo_8009E714(Fighter_GObj* gobj, Fighter_Part bone_id, int arg2, float x,
                   float y, float arg5, float arg6, float arg7)
{
    Fighter* fp = GET_FIGHTER(gobj);
    HSD_JObj* jobj = fp->parts[bone_id].joint;
    int var_r31 = arg2;
    Vec3 out_vec;
    Vec3 in_vec;
    in_vec.x = x;
    in_vec.y = y;
    in_vec.z = 0.0f;
    lb_8000B1CC(jobj, &in_vec, &out_vec);
    if (var_r31 < 0) {
        var_r31 = 120;
    }
    lb_800119DC(&out_vec, var_r31, arg5, arg6, arg7);
    return 0;
}

void ftCo_8009E7B4(Fighter* fp, u8 (*arg1)[2])
{
    if (fp->anim_id != -1) {
        if (fp->x2227_b6) {
            if (fp->kind != FTKIND_KIRBY) {
                if (fp->kind == FTKIND_PURIN) {
                    ftCo_8009CB40(fp, 0, 0, 0);
                    return;
                }
                {
                    s32 i;
                    for (i = 0; i < fp->dynamics_num; i++) {
                        ftCo_8009CB40(fp, i, 0, 0);
                    }
                }
            }
        } else {
            s32 var_r3;
            if (fp->kind != FTKIND_MARS && fp->kind != FTKIND_EMBLEM) {
                var_r3 = 0;
            } else if (fp->x2227_b6 || lb_80011ABC() > 0) {
                var_r3 = 1;
            } else {
                var_r3 = 0;
            }
            if (var_r3) {
                if (fp->kind != FTKIND_KIRBY) {
                    if (fp->kind == FTKIND_PURIN) {
                        ftCo_8009CB40(fp, 0, 1, 0);
                        return;
                    }
                    {
                        s32 i;
                        for (i = 0; i < fp->dynamics_num; i++) {
                            ftCo_8009CB40(fp, i, 1, 0);
                        }
                    }
                }
            } else if (Fighter_AnimFlag(fp, 4)) {
                s32** dyn;
                s32* tree;
                u8 blend_slot = arg1[0][1];
                dyn = fp->ft_data->x2C->x10;
                if (dyn == NULL) {
                    s32 i;
                    for (i = 0; i < fp->dynamics_num; i++) {
                        ftCo_8009CB40(fp, i, 0, 0);
                    }
                    return;
                }
                tree = dyn[blend_slot];
                if (tree == NULL) {
                    s32 i;
                    for (i = 0; i < fp->dynamics_num; i++) {
                        ftCo_8009CB40(fp, i, 0, 0);
                    }
                    return;
                }
                {
                    s32 i;
                    for (i = 0; i < fp->dynamics_num; i++) {
                        ftCo_8009CB40(fp, i, 1, tree[i]);
                    }
                }
                return;
            } else {
                s32 i;
                if (Fighter_AnimFlag(fp, 3)) {
                    if (fp->kind != FTKIND_KIRBY) {
                        if (fp->kind == FTKIND_PURIN) {
                            ftCo_8009CB40(fp, 0, 0, 0);
                            return;
                        }
                        for (i = 0; i < fp->dynamics_num; i++) {
                            ftCo_8009CB40(fp, i, 0, 0);
                        }
                    }
                } else {
                    if (fp->kind != FTKIND_KIRBY) {
                        if (fp->kind == FTKIND_PURIN) {
                            ftCo_8009CB40(fp, 0, 1, 0);
                            return;
                        }
                        for (i = 0; i < fp->dynamics_num; i++) {
                            ftCo_8009CB40(fp, i, 1, 0);
                        }
                    }
                }
            }
        }
    } else if (fp->x2227_b6 && fp->kind != FTKIND_KIRBY) {
        if (fp->kind == FTKIND_PURIN) {
            ftCo_8009CB40(fp, 0, 0, 0);
            return;
        }
        {
            s32 i;
            for (i = 0; i < fp->dynamics_num; i++) {
                ftCo_8009CB40(fp, i, 0, 0);
            }
        }
    }
}

void ftCo_8009EAF8(Fighter_GObj* gobj)
{
    Ground_801C4E20();
}
