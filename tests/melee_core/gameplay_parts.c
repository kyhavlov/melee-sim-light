#include "runtime/scalar.h"

#include "ft/fighter.h"
#include "ft/ftparts.h"
#include "ft/ftanim.h"
#include "ft/ftdata.h"
#include "ftCommon/forward.h"
#include "ft/inlines.h"

#include <baselib/aobj.h>
#include <baselib/jobj.h>
#include <baselib/mtx.h>
#include <lb/lbanim.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct FighterSpec {
    FighterKind kind;
    uint8_t external_id;
    const char* name;
} FighterSpec;

typedef struct TopologyCheck {
    const FighterSpec* fighter;
    int costume;
    const uint8_t* mask;
    const uint8_t* part_by_node;
    HSD_Joint** joint_by_node;
    int node_capacity;
    int node_count;
    uint64_t hash;
} TopologyCheck;

static MslCoreGameData game_data;
static MslCoreMatch match;

#ifdef MSL_NATIVE_POSE
typedef struct MslLocalPose {
    Quaternion rotate;
    Vec3 scale;
    Vec3 translate;
} MslLocalPose;

// Compare a normal and a consecutive activation against individual tracks.
// Read every retained joint in between so the next tick also exercises
// promotion of channels outside the stage-collision rig.
static unsigned msl_clock_checks;
static unsigned msl_entry_checks;
static int msl_test_entry(Fighter* fp)
{
    const int motions[] = {ftCo_SM_Fall, ftCo_SM_Wait1_0, ftCo_SM_JumpF,
                           ftCo_SM_Dash, ftCo_SM_AttackAirN};
    HSD_JObj* root = fp->parts[FtPart_TopN].joint;
    MslLocalPose expected[2][FIGHTER_PARTS_ALLOC_COUNT];
    if (!root->msl_count || fp->kind == FTKIND_KIRBY)
        return 0;
    for (unsigned m = 0; m < ARRAY_SIZE(motions); m++) {
        fp->x594_s32 = fp->x24[motions[m]].x10_animCurrFlags;
        if (Fighter_AnimSourceKind(fp) != fp->kind ||
            Fighter_AnimSourceParts(fp))
            continue;
        ftData_80085CD8(fp, fp, motions[m]);
        if (!fp->x590 || fp->x590->frames < 2)
            continue;
        for (unsigned run = 0; run < 3; run++) {
            if (run == 2) {
#ifdef __AVX512VL__
                if (!msl_open_action(fp, root))
                    break;
                ++msl_entry_checks;
#else
                break;
#endif
            } else {
                ftAnim_80070758(root);
                ftAnim_8006FA58(fp, FtPart_TransN,
                                fp->x108_costume_joint->child);
                if (run == 0) {
                    ftAnim_8006FE08(fp, false);
                    ftAnim_80070710(root, 0);
                } else {
                    if (!msl_body_start(fp, root, fp->x590, 0, 1, false, false))
                        break;
                    ++msl_clock_checks;
                }
            }
            for (unsigned tick = 0; tick < 2; tick++) {
                if (!run) {
                    HSD_JObjClearFlagsAll(root, JOBJ_USE_QUATERNION);
                    ftAnim_8006E7B8(fp, FtPart_TopN);
                } else if ((tick || run == 1) &&
                           !msl_pose_tick_body(root, false))
                    return -1;
                for (unsigned i = 0; i < root->msl_count; ++i) {
                    HSD_JObj* bone = msl_rotation_owner(root + i);
                    MslLocalPose v = {bone->rotate, bone->scale,
                                      bone->translate};
                    if (!run) {
                        expected[tick][i] = v;
                    } else if (memcmp(&v, &expected[tick][i], sizeof(v))) {
                        fprintf(
                            stderr,
                            "activation %d motion %d part %u run %u tick %u\n",
                            fp->kind, motions[m], bone->msl_part, run, tick);
                        return -1;
                    }
                }
            }
        }
    }
    return 0;
}

// Change rates across segment boundaries, then interrupt at tick six.
// Both the first fractional request and the change after an integer tick
// must leave individual decoders at exactly the same relative time.
static unsigned msl_rate_checks;

static int msl_test_rate(Fighter* fp)
{
    const int motions[] = {ftCo_SM_Fall, ftCo_SM_Wait1_0, ftCo_SM_JumpF,
                           ftCo_SM_Dash, ftCo_SM_AttackAirN};
    const float speeds[] = {.375f, .375f, .8125f, .98765f, 1.675f,
                            .45f,  .51f,  1.01f,  .127f,   1.245f};
    HSD_JObj* root = fp->parts[FtPart_TopN].joint;
    MslLocalPose expected[ARRAY_SIZE(speeds)][FIGHTER_PARTS_ALLOC_COUNT];
    if (!root->msl_count || fp->kind == FTKIND_KIRBY)
        return 0;
    for (unsigned m = 0; m < ARRAY_SIZE(motions); m++) {
        fp->x594_s32 = fp->x24[motions[m]].x10_animCurrFlags;
        if (Fighter_AnimSourceKind(fp) != fp->kind ||
            Fighter_AnimSourceParts(fp))
            continue;
        ftData_80085CD8(fp, fp, motions[m]);
        if (!fp->x590 || fp->x590->frames < 10)
            continue;
        unsigned before = msl_rate_checks;
        for (unsigned option = 0; option < 2; option++) {
            if (option && before == msl_rate_checks)
                break;
            for (unsigned use = 0; use < 2; use++) {
                float rate = option ? 1 : speeds[0];
                float start = option ? 0 : .875f;
                ftAnim_80070758(root);
                ftAnim_8006FA58(fp, FtPart_TransN,
                                fp->x108_costume_joint->child);
                if (use) {
                    if (!msl_body_start(fp, root, fp->x590, start, rate, false,
                                        false))
                        break;
                } else {
                    ftAnim_8006FE08(fp, false);
                    ftAnim_80070710(root, start);
                    msl_fighter_pose_set_tree_rate(root, rate);
                }
                for (unsigned tick = 0; tick < ARRAY_SIZE(speeds); tick++) {
                    if (tick)
                        msl_fighter_pose_set_tree_rate(root, speeds[tick]);
                    if (use && tick == 6)
                        msl_pose_invalidate_body(root);
                    if (!use || tick >= 6) {
                        HSD_JObjClearFlagsAll(root, JOBJ_USE_QUATERNION);
                        ftAnim_8006E7B8(fp, FtPart_TopN);
                    } else if (!msl_pose_tick_body(root, false)) {
                        fprintf(stderr, "clock failed %d %d %d %d\n", fp->kind,
                                motions[m], option, tick);
                        return -1;
                    }
                    for (unsigned k = 0; k < root->msl_count; k++) {
                        HSD_JObj* j = msl_rotation_owner(root + k);
                        MslLocalPose v = {j->rotate, j->scale, j->translate};
                        if (!use)
                            expected[tick][k] = v;
                        else if (memcmp(&v, &expected[tick][k], sizeof(v))) {
                            fprintf(stderr,
                                    "rate mismatch kind %d motion %d option %u "
                                    "tick %u joint %d\n",
                                    fp->kind, motions[m], option, tick,
                                    j->msl_part);
                            return -1;
                        }
                    }
                    if (use && tick + 1 == ARRAY_SIZE(speeds))
                        msl_rate_checks++;
                }
            }
        }
    }
    return 0;
}

// ftCo_80091E78 requests Guard at 10 + the smoothed shield angle. Compare
// every retained joint with the individual decoder, then interrupt the
// layer and let the next tick cross a key at a different rate.
static unsigned msl_seek_checks;

static int msl_test_seek(Fighter* fp)
{
    HSD_JObj* root = fp->x8AC_animSkeleton;
    FigaTree* tree = ftData_80085E50(fp, ftCo_SM_Guard);
    if (!tree || !root || !root->msl_count || fp->kind == FTKIND_YOSHI)
        return 0;
    MslLocalPose expected[2][FIGHTER_PARTS_ALLOC_COUNT];
    static const float times[] = {10.125f,  45.625f, 97.9375f, 155.75f,
                                  235.375f, 272.5f,  324.625f, 369.75f};
    for (unsigned j = 0; j < ARRAY_SIZE(times); ++j) {
        float frame = times[j];
        if (frame + 1.0f >= tree->frames)
            continue;
        for (int direct = 0; direct < 2; ++direct) {
            ftAnim_80070758(root);
            if (direct) {
                if (!msl_seek_layer(fp, tree, frame))
                    break;
                ++msl_seek_checks;
            } else {
                ftAnim_8006F4C8(fp, true, tree);
                ftAnim_80070710(root, frame);
                ftAnim_8006FB88(fp, FtPart_TransN,
                                fp->x108_costume_joint->child);
                HSD_JObjAnimAll(root);
            }
            for (unsigned tick = 0; tick < 2; ++tick) {
                if (tick) {
                    msl_fighter_pose_set_tree_rate(root, 0.875f);
                    HSD_JObjAnimAll(root);
                }
                for (unsigned i = 0; i < root->msl_count; ++i) {
                    HSD_JObj* bone = msl_rotation_owner(root + i);
                    MslLocalPose v = {bone->rotate, bone->scale,
                                      bone->translate};
                    if (!direct) {
                        expected[tick][i] = v;
                    } else if (memcmp(&v, &expected[tick][i], sizeof(v))) {
                        fprintf(stderr, "shield %d part %u frame %a tick %u\n",
                                fp->kind, bone->msl_part, frame, tick);
                        return -1;
                    }
                }
            }
        }
    }
    return 0;
}

// Drive the same joint through a shared clock and the ordinary track
// decoder. Also exercise LandingAir's rate change just after frame zero
// and the return to incremental decoding halfway through a motion.
static int msl_test_landing_pair(MslFighterPoseJoint* n, unsigned index,
                                 const MslPoseLanding* l, bool split)
{
    const MslFighterPosePrograms* p = msl_bound.fighter_pose_programs;
    HSD_JObj* body = n[0].joint;
    HSD_JObj* reference = n[1].joint;
    for (unsigned i = 0; i < 2; ++i) {
        n[i].flags = AOBJ_FIRST_PLAY;
        n[i].program_is_figa = 1;
        n[i].program_node_index = index;
        n[i].framerate = split ? 1 : l->rate;
        n[i].end_frame = p->programs[p->nodes[index].program_index].tree->frames;
    }
    msl_pose_compile_body(body);
    unsigned cut = split ? l->count / 2 + 1 : l->count;
    for (unsigned tick = 0; tick < l->count; ++tick) {
        if (split && tick == 1) {
            msl_fighter_pose_set_tree_rate(body, l->rate);
            msl_fighter_pose_set_tree_rate(reference, l->rate);
        }
        if (tick == cut)
            msl_pose_invalidate_body(body);
        if (tick >= cut) {
            msl_fighter_pose_animate_joint(body);
        } else if (!msl_pose_tick_body(body, false)) {
            fprintf(stderr, "landing %u missed tick %u\n", index, tick);
            return -1;
        }
        msl_rotation_owner(body);
        msl_fighter_pose_animate_joint(reference);
        if (memcmp(&body->rotate, &reference->rotate, sizeof(body->rotate)) ||
            memcmp(&body->translate, &reference->translate, sizeof(Vec3)) ||
            memcmp(&body->scale, &reference->scale, sizeof(Vec3)) ||
            n[0].flags != n[1].flags || n[0].curr_frame != n[1].curr_frame ||
            !!(n[0].flags & AOBJ_NO_ANIM) != (tick + 1 == l->count))
        {
            fprintf(stderr, "landing %u rate %g tick %u split %u\n",
                    index, l->rate, tick, split);
            return -1;
        }
    }
    msl_fighter_pose_remove_tree(body);
    msl_fighter_pose_remove_tree(reference);
    return 0;
}

static int msl_test_landings(MslFighterPose* pose)
{
    const MslFighterPosePrograms* p = msl_bound.fighter_pose_programs;
    uint16_t base = pose->joint_count;
    HSD_JObj body = { .flags = JOBJ_CLASSICAL_SCALE };
    HSD_JObj reference = { .flags = JOBJ_CLASSICAL_SCALE };
    unsigned tested = 0;
    msl_fighter_pose_register_tree(&body);
    msl_fighter_pose_register_tree(&reference);
    for (unsigned i = 0; i < p->program_count; ++i) {
        const MslFighterPoseProgram* a = p->programs + i;
        for (unsigned j = 0; j < ARRAY_SIZE(a->landing); ++j) {
            const MslPoseLanding* l = &a->landing[j];
            if (!l->rate)
                continue;
            for (unsigned k = 0; k < a->node_count; ++k) {
                unsigned index = a->node_start + k;
                MslFighterPoseJoint* n = pose->joints + base;
                if (!p->nodes[index].track_count)
                    continue;
                if (msl_test_landing_pair(n, index, l, false) ||
                    msl_test_landing_pair(n, index, l, true))
                    return -1;
                tested += l->count;
            }
        }
    }
    pose->joint_count = base;
    printf("gameplay-parts: %u landing joint samples, full and interrupted\n",
           tested);
    return tested ? 0 : -1;
}
#endif

#ifdef MSL_NATIVE_POSE
// Check every intermediate matrix, including siblings and the scalar tail.
// Exercise both the complete unit-scale calculation and a general walk.
static int msl_test_ecb_matrices(Fighter* fp, bool unit)
{
    MslFighterPose* pose = &match.fighter_pose;
    HSD_JObj** joints = fp->coll_data.ecb_source.x10C_joint;
    Vec3 origins[6];
    unsigned binding = 0;
    while (binding < pose->ecb_count &&
           pose->joints[pose->ecb[binding].origin].joint != joints[0])
        ++binding;
    if (binding == pose->ecb_count || pose->ecb[binding].joint_count < 9)
        return -1;
    if (!pose->ecb[binding].program) {
        fprintf(stderr, "Unbound collision rig for kind %d\n", fp->kind);
        return -1;
    }
    uint16_t* ids = pose->ecb[binding].joints;
    HSD_JObj* root = pose->joints[ids[0]].joint;
    root->flags |= JOBJ_MTX_DIRTY | JOBJ_CLASSICAL_SCALE;
    for (unsigned k = 1; k < pose->ecb[binding].joint_count; k++) {
        HSD_JObj* j = pose->joints[ids[k] & 0x7fff].joint;
        msl_rotation_owner(j)->rotate =
            (Quaternion) { 0.17f * k, -0.25f * k, k % 2 ? -0.f : 1.25f, 0.f };
        j->flags = (j->flags & ~JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
        j->flags |= JOBJ_CLASSICAL_SCALE;
        j->scale = unit ? (Vec3) { 1.0f, 1.0f, 1.0f }
                        : (Vec3) { 1.125f, 0.53f, 1.875f };
    }
    msl_fighter_pose_transform_origins(joints, origins);
    for (unsigned k = 1; k < pose->ecb[binding].joint_count; k++) {
        HSD_JObj* j = pose->joints[ids[k] & 0x7fff].joint;
        Mtx expected;
        HSD_MtxSRTConcat(expected, j->parent->mtx, &j->scale,
                         (Vec3*) &j->rotate, &j->translate, j->parent->scl);
        if (HSD_JObjMtxIsDirty(j) || memcmp(j->mtx, expected, sizeof(Mtx))) {
            fprintf(stderr, "ECB transform mismatch at joint %u\n", k);
            return -1;
        }
    }
    return 0;
}
#endif

static int msl_test_accessory_removal(void)
{
    MslFighterPose* pose = &match.fighter_pose;
    HSD_JObj root = { 0 }, accessory = { 0 }, child = { 0 };
    uint16_t base = pose->joint_count;
    root.child = &child;
    child.parent = &root;
    msl_fighter_pose_register_tree(&root);
    root.child = &accessory;
    accessory.parent = &root;
    accessory.child = &child;
    child.parent = &accessory;
    msl_fighter_pose_insert_joint(&accessory);
    msl_fighter_pose_erase_joint(&accessory);
    if (pose->joint_count != base + 2 || pose->joints[base].tree_count != 2 ||
        pose->joints[base + 1].parent_index != base ||
        child.aobj != (HSD_AObj*) &pose->joints[base + 1] || accessory.aobj != NULL)
    {
        fprintf(stderr, "accessory removal did not preserve its child subtree\n");
        return -1;
    }
    pose->joint_count = base;
    return 0;
}

static uint64_t hash_byte(uint64_t hash, uint8_t value)
{
    return (hash ^ value) * UINT64_C(1099511628211);
}

static int inspect_joint_list(TopologyCheck* check, HSD_Joint* joint,
                              int parent_live, uint8_t depth)
{
    while (joint != NULL) {
        int node = check->node_count++;
        int part;
        int live;
        int has_child;

        if (node >= check->node_capacity) {
            fprintf(stderr, "%s costume %d has too many source joints\n",
                    check->fighter->name, check->costume);
            return -1;
        }
        part = check->part_by_node[node];
        live = check->mask[part] != 0;
        if (live && !parent_live) {
            fprintf(stderr,
                    "%s costume %d part %d has a cold source ancestor\n",
                    check->fighter->name, check->costume, part);
            return -1;
        }
        check->joint_by_node[node] = joint;
        has_child = !(joint->flags & JOBJ_INSTANCE) && joint->child != NULL;
        check->hash = hash_byte(check->hash, depth);
        check->hash = hash_byte(check->hash,
                                (joint->flags & JOBJ_INSTANCE) != 0);
        check->hash = hash_byte(check->hash, has_child);
        if (has_child &&
            inspect_joint_list(check, joint->child, live, depth + 1) != 0)
        {
            return -1;
        }
        joint = joint->next;
    }
    return 0;
}

static int verify_instance_references(const TopologyCheck* check)
{
    int node;

    for (node = 0; node < check->node_count; ++node) {
        HSD_Joint* joint = check->joint_by_node[node];
        int target;

        if (!(joint->flags & JOBJ_INSTANCE) ||
            !check->mask[check->part_by_node[node]])
        {
            continue;
        }
        for (target = 0; target < check->node_count; ++target) {
            if (check->joint_by_node[target] == joint->child) {
                break;
            }
        }
        if (target == check->node_count ||
            !check->mask[check->part_by_node[target]])
        {
            fprintf(stderr,
                    "%s costume %d live instance part %d targets a cold or "
                    "unknown joint\n",
                    check->fighter->name, check->costume,
                    check->part_by_node[node]);
            return -1;
        }
    }
    return 0;
}

static void init_config(MslCoreMatchConfig* config, const FighterSpec* fighter,
                        uint8_t costume)
{
    memset(config, 0, sizeof(*config));
    config->stage_id = 32;
    config->frame_id = -123;
    config->frame_pre_random_seed = 1;
    config->initial_random_seed = 1;
    config->match_damage_ratio = 1.0F;
    config->num_players = 2;
    config->stock_count = 4;
    config->players[0].char_id = fighter->external_id;
    config->players[0].costume_id = costume;
    config->players[1] = config->players[0];
}

static int verify_constructed_match(const FighterSpec* fighter, int part_count,
                                    const uint8_t* mask)
{
    Fighter* fp = GET_FIGHTER(match.fighters[0]);
    int owner;
    int part;

    if (fp->kind != fighter->kind) {
        fprintf(stderr, "%s constructed as kind %d\n", fighter->name,
                fp->kind);
        return -1;
    }
    for (part = 0; part < part_count; ++part) {
        HSD_JObj* joint = fp->parts[part].joint;
        int physical = ftParts_8007506C(fighter->kind, part) == 0;

        if (!physical) {
            // ftParts_SetupParts skips accessory parts, but a character
            // OnLoad may then bind its loaded accessory JObj there: Link and
            // Young Link store the sword accessory at the Fighter_804D6540
            // entry's x0 slot through ftParts_800753D4/ftParts_80074194, so
            // no skeleton-admission invariant applies to these slots.
            // refs/melee/src/melee/ft/ftparts.c::{ftParts_SetupParts,
            //   ftParts_800753D4}
            continue;
        }
        if (joint == NULL ||
            ((joint->flags & JOBJ_MSL_GAMEPLAY_COLD) != 0) ==
                (mask[part] != 0))
        {
            fprintf(stderr,
                    "%s part %d does not match its live/cold admission\n",
                    fighter->name, part);
            return -1;
        }
    }
    for (owner = 0; owner < fp->hurt_capsules_len; ++owner) {
        HSD_JObj* joint = fp->hurt_capsules[owner].capsule.bone;
        if (joint == NULL || (joint->flags & JOBJ_MSL_GAMEPLAY_COLD)) {
            fprintf(stderr, "%s hurt capsule %d has a cold bone\n",
                    fighter->name, owner);
            return -1;
        }
    }
    for (owner = 0; owner < fp->x166C; ++owner) {
        HSD_JObj* joint = fp->x1670[owner].jobj;
        if (joint == NULL || (joint->flags & JOBJ_MSL_GAMEPLAY_COLD)) {
            fprintf(stderr, "%s collision owner %d has a cold bone\n",
                    fighter->name, owner);
            return -1;
        }
    }
    if (fp->kind == FTKIND_FOX) {
        DynamicsDesc* tail = &fp->dynamic_bone_sets[0].dyn_desc;
        struct DynamicsData* link = tail->data;
        for (int i = 17; i <= 19; ++i) {
            if (!link || link->desc.lb_unk0.jobj != fp->parts[i].joint) {
                fprintf(stderr, "Fox tail missing part %d\n", i);
                return -1;
            }
            link = link->next;
        }
        if (tail->count != 3 || link || mask[20]) {
            fprintf(stderr, "Fox tail must end at part 19\n");
            return -1;
        }
    }
    for (owner = 0; owner < fp->dynamics_num; ++owner) {
        struct DynamicsData* dynamic =
            fp->dynamic_bone_sets[owner].dyn_desc.data;
        for (; dynamic != NULL; dynamic = dynamic->next) {
            HSD_JObj* joint = dynamic->desc.lb_unk0.jobj;
            if (joint == NULL || (joint->flags & JOBJ_MSL_GAMEPLAY_COLD)) {
                fprintf(stderr, "%s retained dynamics owner %d is cold\n",
                        fighter->name, owner);
                return -1;
            }
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    static const FighterSpec fighters[] = {
        { FTKIND_FOX, 1, "Fox" },       { FTKIND_CAPTAIN, 2, "Falcon" },
        { FTKIND_SEAK, 7, "Sheik" },    { FTKIND_PEACH, 9, "Peach" },
        { FTKIND_PURIN, 15, "Puff" },   { FTKIND_LUIGI, 17, "Luigi" },
    { FTKIND_MARIO, 0, "Mario" },
    { FTKIND_DRMARIO, 21, "Dr. Mario" },
    { FTKIND_SAMUS, 13, "Samus" },
    { FTKIND_POPO, 10, "Popo" },
    { FTKIND_DONKEY, 3, "Donkey Kong" },
    { FTKIND_GANON, 25, "Ganondorf" },
    { FTKIND_KOOPA, 5, "Bowser" },
    { FTKIND_PIKACHU, 12, "Pikachu" },
    { FTKIND_PICHU, 23, "Pichu" },
    { FTKIND_KIRBY, 4, "Kirby" },
    { FTKIND_YOSHI, 14, "Yoshi" },
    { FTKIND_MEWTWO, 16, "Mewtwo" },
    { FTKIND_GAMEWATCH, 24, "Game & Watch" },
    { FTKIND_NESS, 8, "Ness" },
    { FTKIND_LINK, 6, "Link" },
    { FTKIND_CLINK, 20, "Young Link" },
        { FTKIND_MARS, 18, "Marth" },   { FTKIND_EMBLEM, 26, "Roy" },
        { FTKIND_ZELDA, 19, "Zelda" },
        { FTKIND_FALCO, 22, "Falco" },
    };
    MslCoreInput previous_input = { 0 };
    int match_initialized = 0;
    size_t fighter_index;

    if (argc != 2) {
        fprintf(stderr, "usage: %s GAME_DATA\n", argv[0]);
        return 2;
    }
    if (msl_core_game_data_init(&game_data, argv[1]) != 0) {
        return 1;
    }

    for (fighter_index = 0;
         fighter_index < sizeof(fighters) / sizeof(fighters[0]);
         ++fighter_index)
    {
        const FighterSpec* fighter = &fighters[fighter_index];
        const struct UnkCostumeList* costumes =
            &game_data.source.fighter.costume_lists[fighter->kind];
        const uint8_t* mask = ftParts_HeadlessGameplayMask(fighter->kind);
        uint8_t part_by_node[FIGHTER_PARTS_ALLOC_COUNT];
        HSD_Joint* joint_by_node[FIGHTER_PARTS_ALLOC_COUNT];
        uint64_t expected_topology = 0;
        int part_count = ftPartsTable[fighter->kind]->parts_num;
        int physical_count = 0;
        int live_count = 0;
        int part;
        int costume;

        if (part_count <= 0 || part_count > FIGHTER_PARTS_ALLOC_COUNT ||
            costumes->numCostumes == 0)
        {
            fprintf(stderr, "%s has invalid source part/costume counts\n",
                    fighter->name);
            return 1;
        }
        for (part = 0; part < part_count; ++part) {
            if (ftParts_8007506C(fighter->kind, part) != 0) {
                continue;
            }
            part_by_node[physical_count++] = part;
            live_count += mask[part] != 0;
        }
        for (part = part_count; part < FIGHTER_PARTS_ALLOC_COUNT; ++part) {
            if (mask[part] != 0) {
                fprintf(stderr, "%s admits out-of-range part %d\n",
                        fighter->name, part);
                return 1;
            }
        }
        if (live_count == 0 || live_count >= physical_count) {
            fprintf(stderr, "%s does not remove a meaningful cold set\n",
                    fighter->name);
            return 1;
        }

        for (costume = 0; costume < costumes->numCostumes; ++costume) {
            MslCoreMatchConfig config;
            TopologyCheck topology = {
                .fighter = fighter,
                .costume = costume,
                .mask = mask,
                .part_by_node = part_by_node,
                .joint_by_node = joint_by_node,
                .node_capacity = physical_count,
                .hash = UINT64_C(1469598103934665603),
            };
            HSD_Joint* joint = costumes->costume_list[costume].joint;
            int result;

            if (joint == NULL ||
                inspect_joint_list(&topology, joint, 1, 0) != 0 ||
                topology.node_count != physical_count ||
                verify_instance_references(&topology) != 0)
            {
                fprintf(stderr, "%s costume %d topology is invalid\n",
                        fighter->name, costume);
                return 1;
            }
            if (costume == 0) {
                expected_topology = topology.hash;
            } else if (topology.hash != expected_topology) {
                fprintf(stderr,
                        "%s costume %d topology differs from costume 0\n",
                        fighter->name, costume);
                return 1;
            }

            init_config(&config, fighter, costume);
            result = match_initialized
                         ? msl_core_match_reset(&match, &game_data, &config,
                                                &previous_input)
                         : msl_core_match_init(&match, &game_data, &config,
                                               &previous_input);
            if (result != 0) {
                fprintf(stderr, "%s costume %d construction failed\n",
                        fighter->name, costume);
                return 1;
            }
            match_initialized = 1;
            if (verify_constructed_match(fighter, part_count, mask) != 0) {
                fprintf(stderr, "%s costume %d construction is invalid\n",
                        fighter->name, costume);
                return 1;
            }
#ifdef MSL_NATIVE_POSE
            Fighter* fp = GET_FIGHTER(match.fighters[0]);
            if (msl_test_ecb_matrices(fp, true) != 0 ||
                msl_test_ecb_matrices(fp, false) != 0)
                return 1;
            if (msl_test_seek(fp) || msl_test_entry(fp) || msl_test_rate(fp))
                return 1;
            if (match.follower_fighters[0]) {
                fp = GET_FIGHTER(match.follower_fighters[0]);
                if (msl_test_ecb_matrices(fp, true) != 0 ||
                    msl_test_ecb_matrices(fp, false) != 0)
                    return 1;
            }
#endif
        }
        printf("gameplay-parts: %-6s costumes=%u parts=%d live=%d cold=%d\n",
               fighter->name, costumes->numCostumes, physical_count,
               live_count, physical_count - live_count);
    }

    if (match_initialized) {
        if (msl_test_accessory_removal() != 0) {
            return 1;
        }
#ifdef MSL_NATIVE_POSE
        printf("gameplay-parts: %u fractional shield seeks\n", msl_seek_checks);
        printf("gameplay-parts: %u body starts, %u fused entries\n",
               msl_clock_checks, msl_entry_checks);
        printf("gameplay-parts: %u variable-rate segments\n", msl_rate_checks);
        if (!msl_rate_checks)
            return 1;
        if (!msl_clock_checks)
            return 1;
#ifdef __AVX512VL__
        if (!msl_entry_checks)
            return 1;
#endif
        if (!msl_seek_checks)
            return 1;
        if (msl_test_landings(&match.fighter_pose) != 0)
            return 1;
#endif
        msl_core_match_destroy(&match);
    }
    msl_core_game_data_deinit(&game_data);
    return 0;
}
