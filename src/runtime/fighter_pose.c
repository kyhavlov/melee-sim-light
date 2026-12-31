#include "runtime/fighter_pose.h"

#include "platform/memory.h"
#ifdef MSL_CORE_NATIVE
#include "platform/native_dat.h"
#endif
#include "runtime/context.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <MetroTRK/intrinsics.h>
#include <baselib/aobj.h>
#include <baselib/debug.h>
#include <baselib/fobj.h>
#include <baselib/id.h>
#include <baselib/jobj.h>
#include <baselib/mtx.h>
#include <baselib/robj.h>
#include <baselib/spline.h>
#include <melee/ft/types.h>
#include <melee/ft/fighter.h>
#ifdef MSL_NATIVE_POSE
#include <melee/ft/ft_0852.h>
#include <melee/ft/ftdata.h>
#include <melee/ft/ftanim.h>
#include <melee/ft/ftcommon.h>
#include <melee/ft/chara/ftCommon/forward.h>
#endif
#include <melee/ft/ftparts.h>
#include <melee/lb/lb_00B0.h>
#include <melee/lb/lbanim.h>
#include <MSL/trigf.h>
#if defined(__AVX512F__)
#include <immintrin.h>
#endif

static MslFighterPose* active_pose(void)
{
    return msl_fighter_pose();
}

static bool is_figa(const MslFighterPoseJoint* node)
{
    return node->program_is_figa;
}

#ifdef MSL_NATIVE_POSE
static inline bool msl_bound_track(const MslFighterPoseJoint*);
#endif
static bool is_attached(const MslFighterPoseJoint* node)
{
#ifdef MSL_NATIVE_POSE
    if (node->msl_span && msl_bound_track(node))
        return true;
#endif
    return is_figa(node) || node->track_count != 0;
}

#ifdef MSL_CORE_NATIVE
static const MslFighterPosePrograms* active_programs(void)
{
    return msl_bound.fighter_pose_programs;
}

static uint16_t find_program(const FigaTree* tree)
{
    const MslFighterPosePrograms* programs = active_programs();
    uintptr_t target = (uintptr_t) tree;
    uint32_t slot =
        (uint32_t) ((target >> 3) * UINT32_C(2654435761)) &
        programs->program_hash_mask;
    for (;;) {
        uint16_t index = programs->program_hash[slot];
        HSD_ASSERT(51, index != UINT16_MAX);
        if (programs->programs[index].tree == tree) {
            return index;
        }
        slot = (slot + 1) & programs->program_hash_mask;
    }
}
#else
static uint16_t find_program(const FigaTree* tree)
{
    (void) tree;
    return MSL_FIGHTER_POSE_PROGRAM_NONE;
}
#endif

#ifdef MSL_CORE_NATIVE
uint16_t msl_fighter_pose_program_token(const FigaTree* tree)
{
    return (uint16_t) (find_program(tree) + 1);
}

FigaTree* msl_fighter_pose_program_tree(uint16_t token)
{
    const MslFighterPosePrograms* programs = active_programs();
    HSD_ASSERT(72, token != 0 && token <= programs->program_count);
    return programs->programs[token - 1].tree;
}
#endif

static MslFighterPoseJoint* pose_joint(const HSD_JObj* joint)
{
    MslFighterPoseJoint* node;
    if (joint == NULL || joint->aobj == NULL) {
        return NULL;
    }
    node = (MslFighterPoseJoint*) joint->aobj;
    return msl_fighter_pose_owns_animation(joint->aobj) ? node : NULL;
}

#ifdef MSL_NATIVE_POSE
// The first command holds the counts for the entire body. Moving an
// operation within its group must leave these counts in place.
typedef struct MslPoseCommand {
    int32_t delta;
    uint32_t start;
    uint16_t stride;
    uint16_t mask;
    uint8_t rotations;
    uint8_t writes;
    uint8_t hot;
    uint8_t passive;
} MslPoseCommand;

_Static_assert(sizeof(HSD_JObj) == 192 && offsetof(HSD_JObj, msl_local) == 20 &&
                   offsetof(HSD_JObj, rotate) == 24,
               "native pose command layout");

// Use match-relative slots, so a snapshot or a lane copy can resume directly.
static inline uint32_t msl_deferred_sample(unsigned root, unsigned i)
{
    return MSL_POSE_DEFERRED | (root << 8) | i;
}
static inline void msl_move_entry(MslPoseCommand* a, const MslPoseCommand* b)
{
    a->delta = b->delta;
    a->start = b->start;
    a->stride = b->stride;
    a->mask = b->mask;
}
// A body is a single running motion. Parts name channels in the immutable
// Figa stream. No per-part playback controller is attached in this form.
// The cursor lives on the root, the binding occupies the same arena as the
// commands for independently animated trees. Negative spans name the owner.
// Removing a motion leaves the part-to-channel mapping in place.
// MSL_IDLE_BODY owns no clocks. A partial edit releases the binding.
enum {
    MSL_MOTION_BODY = INT16_MAX,
    MSL_IDLE_BODY = INT16_MAX - 1,
    MSL_SILENT = UINT8_MAX
};
// Indexed by physical joint, not source preorder. Offsets are in floats.
// The high bit marks constant tracks, which have no per-frame stride.
// The store mask names words within the first cache line of the joint.
typedef struct MslBodySlot {
    uint32_t offset;
    uint16_t fields;
    uint8_t source, requested;
} MslBodySlot;
enum MslPlayback {
    MSL_PLAY_SAMPLES,
    MSL_PLAY_SEEK,
    MSL_PLAY_CURVES,
};
// A speed-adjusted action keeps each curve's segment and
// relative time. The exact sequence of subtractions at the segment
// boundaries is observable when the control script changes the rate.
enum { MSL_AXES_PER_JOINT = 4 };
typedef struct MslPhaseKey {
    uint32_t at;
    float t;
} MslPhaseKey;
// The held mask records channels controlled by gameplay. selected contains
// exceptions to the collision prefix and previously dormant joints requested
// by a consumer. Each admission fits in the original command arena.
typedef struct MslCursor {
    uint16_t stride;
    uint8_t count, active, width, playback;
    uint64_t held[3];
    uint8_t selected[];
} MslCursor;
_Static_assert(sizeof(MslCursor) + 4 <= 4 * sizeof(MslPoseCommand),
               "four-joint minimum");
static inline MslCursor* msl_cursor(const MslFighterPoseJoint* r)
{
    MslFighterPose* p = active_pose();
    return (MslCursor*)(p->msl_stream + (r - p->joints));
}
static inline const MslBodySlot* msl_slots(const MslFighterPoseJoint* root)
{
    return active_programs()->motion + root->program_node_index;
}
static inline bool msl_held(const MslCursor* c, unsigned k)
{
    return (c->held[k / 64] >> (k % 64)) & 1;
}

static inline const MslFighterPoseJoint*
msl_owner(const MslFighterPoseJoint* n)
{
    return n->msl_span < 0 ? n + n->msl_span : n;
}

static inline bool msl_bound_track(const MslFighterPoseJoint* n)
{
    const MslFighterPoseJoint* r = msl_owner(n);
    return r->msl_span == MSL_MOTION_BODY &&
           !msl_held(msl_cursor(r), n->joint - r->joint) &&
           msl_slots(r)[n->joint - r->joint].source != MSL_SILENT;
}

static inline unsigned msl_body_sample(const MslFighterPoseJoint* r,
                                       const MslBodySlot* s)
{
    if (!s->fields)
        return 0;
    unsigned off = s->offset;
    unsigned index = r->program_node_index + s->source;
    unsigned stride = active_programs()->nodes[index].sample_stride;
    return (off & 0x7fffffffu) + 1 + r->last_table_frame * stride;
}

// If a part is requested outside the usual geometry walk, refresh it from
// the current cursor and include it in subsequent publications.
static void msl_request_part(MslFighterPoseJoint* first, HSD_JObj* joint,
                             unsigned part)
{
    const MslBodySlot* s = msl_slots(first);
    MslCursor* c = msl_cursor(first);
    joint->msl_local = msl_body_sample(first, s + part);
    c->selected[c->count++] = part;
}

// Materialize independent clocks only at a track-edit boundary. No transforms
// are computed here. Last samples can retain immutable table references.
static void msl_resume_seek(MslFighterPoseJoint*);
static void msl_extract_curve(MslFighterPoseJoint*, unsigned);
static bool msl_continuous(MslFighterPoseJoint*, bool, Fighter*);
static inline bool msl_can_stream(const MslFighterPoseProgram*, float);
static void msl_split_body(MslFighterPoseJoint* r)
{
    const MslBodySlot* s = msl_slots(r);
    MslFighterPoseJoint clock = *r;
    unsigned playback = msl_cursor(r)->playback;
    r->track_start = 0;
    for (unsigned i = 0; i < r->tree_count; i++) {
        MslFighterPoseJoint* n = r + i;
        HSD_JObj* j = n->joint;
        unsigned k = j - r->joint;
        if (j->msl_local & MSL_POSE_DEFERRED)
            j->msl_local = msl_body_sample(&clock, s + k);
        n->msl_span = 0;
        bool attached =
            s[k].source != MSL_SILENT && !msl_held(msl_cursor(r), k);
        if (attached) {
            n->flags = clock.flags;
            n->program_is_figa = 1;
            n->program_node_index = clock.program_node_index + s[k].source;
            n->curr_frame = clock.curr_frame;
            n->end_frame = clock.end_frame;
            n->framerate = clock.framerate;
            n->last_table_frame = clock.last_table_frame;
            if (playback == MSL_PLAY_SEEK)
                msl_resume_seek(n);
        } else if (!i) {
            n->flags = AOBJ_NO_ANIM;
            n->curr_frame = n->end_frame = 0;
            n->framerate = 1;
            n->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
            n->program_node_index = MSL_FIGHTER_POSE_PROGRAM_NODE_NONE;
        }
    }
    if (playback == MSL_PLAY_CURVES)
        msl_extract_curve(r, clock.program_node_index);
}

// One real demand promotes a dormant joint for the rest of this segment.
// Clocks remain authoritative in the same node even as commands move.
void msl_pose_demand(HSD_JObj* joint)
{
    unsigned tag = joint->msl_local;
    MslFighterPose* p = active_pose();
    unsigned root = (tag & ~MSL_POSE_DEFERRED) >> 8, i = tag & 255;
    MslFighterPoseJoint* first = p->joints + root;
    if (first->msl_span == MSL_MOTION_BODY) {
        msl_request_part(first, joint, i);
        return;
    }
    MslPoseCommand* ops = p->msl_stream + root;
    unsigned current = (first + first->msl_span - 1)->last_table_frame;
    unsigned dst;
    if (i < ops->rotations) {
        joint->msl_local = ops[i].start + current * ops[i].stride;
        dst = ops->hot++;
    } else {
        joint->msl_local = 0;
        dst = ops->rotations + ops->writes + ops->passive++;
    }
    if (dst != i) {
        MslPoseCommand tmp = ops[dst];
        msl_move_entry(ops + dst, ops + i);
        msl_move_entry(ops + i, &tmp);
        HSD_JObj* other = (HSD_JObj*)((uintptr_t)first->joint + tmp.delta);
        other->msl_local = tag;
    }
}
// End of a span only freezes outstanding sample indices. No matrix or
// local hierarchy reconstruction. Only XYZ consumers actually unpack.
static void msl_pose_freeze(MslFighterPoseJoint* first)
{
    MslFighterPose* p = active_pose();
    MslPoseCommand* ops = p->msl_stream + (first - p->joints);
    if ((first + first->msl_span - 1)->flags & AOBJ_FIRST_PLAY)
        return;
    unsigned current = (first + first->msl_span - 1)->last_table_frame;
    for (unsigned i = ops->hot; i < ops->rotations; i++) {
        HSD_JObj* q = (HSD_JObj*)((uintptr_t)first->joint + ops[i].delta);
        q->msl_local = ops[i].start + current * ops[i].stride;
    }
    for (unsigned i = ops->rotations + ops->writes + ops->passive;
         i < first->tree_count; i++) {
        HSD_JObj* q = (HSD_JObj*)((uintptr_t)first->joint + ops[i].delta);
        q->msl_local = 0;
    }
}
static inline const float* msl_angles(const HSD_JObj* j, const float* v)
{
    return j->msl_local ? v + (j->msl_local - 1) : &j->rotate.x;
}
void msl_pose_resolve(HSD_JObj* j)
{
    if (j->msl_local & MSL_POSE_DEFERRED)
        msl_pose_demand(j);
    if (!j->msl_local)
        return;
    const float* a = active_programs()->values + j->msl_local - 1;
    memcpy(&j->rotate, a, sizeof(Vec3));
    j->msl_local = 0;
}
bool msl_pose_matrix(HSD_JObj* j)
{
    if (j->msl_local & MSL_POSE_DEFERRED)
        msl_pose_demand(j);
    HSD_JObj* p = j->parent;
    if (!p ||
        (j->flags & (JOBJ_CLASSICAL_SCALE | JOBJ_USE_QUATERNION)) !=
            JOBJ_CLASSICAL_SCALE ||
        !msl_fighter_pose_owns_animation(j->aobj) ||
        ((MslFighterPoseJoint*)j->aobj)->path != NULL) {
        msl_pose_resolve(j);
        return false;
    }
    if (p->scl) {
        if (!j->scl)
            j->scl = HSD_VecAlloc();
        *j->scl = *p->scl;
    } else if (j->scl) {
        HSD_VecFree(j->scl);
        j->scl = NULL;
    }
    Vec3 rot;
    memcpy(&rot, msl_angles(j, active_programs()->values), sizeof(rot));
    HSD_MtxSRTConcat(j->mtx, p->mtx, &j->scale, &rot, &j->translate, p->scl);
    return true;
}
typedef struct MslPoseTopology {
    int32_t delta;
    uint16_t width;
    uint16_t parent;
} MslPoseTopology;
static inline MslPoseTopology* msl_topology(MslFighterPose* pose)
{
    return (MslPoseTopology*)(pose->msl_stream + pose->joint_capacity);
}

// Parent indices of the six ECB joints and their ancestors in retained
// preorder, derived from ftData.x44 and the costume skeleton. Select by
// exact topology, so a changed costume can run any compatible program.
// Regenerate with tools/build/derive_gameplay_parts_mask.py --rigs.
#define MSL_RIG_PROGRAMS(X) \
    X(1, 0, 1, 2, 3, 4, 5, 6, 7, 5, 9, 10, 5, 12, 13, 4, 15, 16, 4, 18, 19) \
    X(2, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 4, 11, 12, 13, 14, 12, 16, 12, 18, 19) \
    X(3, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 4, 11, 12, 13, 14, 15, 16, 12, 18, 12, 20, 21, 22, 23) \
    X(4, 0, 1, 2, 3, 4, 5, 5, 7, 8, 9, 10, 4, 12, 13, 14, 15, 16, 4, 18, 19, 20, 21, 22) \
    X(5, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 4, 11, 12, 13, 14, 12, 16, 17, 12, 19, 20) \
    X(6, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 4, 11, 12, 13, 12, 15, 16) \
    X(7, 0, 1, 2, 3, 4, 5, 6, 7, 5, 9, 5, 11, 12, 4, 14, 15, 4, 17, 18) \
    X(8, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 4, 4, 12, 13, 14, 15, 13, 17, 13, 19, 20) \
    X(9, 0, 1, 2, 3, 4, 5, 5, 7, 8, 9, 5, 11, 12, 13, 14, 4, 16, 17, 18, 19, 20, 4, 22, 23, 24, 25, 26) \
    X(10, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 4, 11, 12, 13, 14, 15, 16, 17, 12, 19, 20, 12, 22, 23, 24, 25, 26)

#define MSL_RIG_TOPOLOGY(id, ...) \
    static const u8 msl_parents_##id[] = { __VA_ARGS__ };
MSL_RIG_PROGRAMS(MSL_RIG_TOPOLOGY)
#undef MSL_RIG_TOPOLOGY

static unsigned msl_bind_rig(unsigned n, const uint8_t* pred)
{
#define MSL_RIG_CHECK(id, ...) \
    if (n == sizeof(msl_parents_##id) && !memcmp(pred, msl_parents_##id, n)) \
        return id;
    MSL_RIG_PROGRAMS(MSL_RIG_CHECK)
#undef MSL_RIG_CHECK
    return 0;
}

static void msl_reindex(MslFighterPose* pose)
{
    MslPoseTopology* plan = msl_topology(pose);
    for (unsigned i = 0; i < pose->joint_count; i++) {
        MslFighterPoseJoint* n = pose->joints + i;
        plan[i].width = n->tree_count;
        plan[i].parent = n->parent_index;
        plan[i].delta = (uintptr_t)n->joint - (uintptr_t)pose->joints;
        if ((uintptr_t)pose->joints + plan[i].delta != (uintptr_t)n->joint)
            plan[i].delta = INT32_MIN;
    }
    for (unsigned b = 0; b < pose->ecb_count; b++) {
        unsigned n = pose->ecb[b].joint_count;
        uint8_t parent[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY];
        unsigned first = pose->ecb[b].joints[0] & 0x7fff;
        uintptr_t root = (uintptr_t) pose->joints[first].joint;
        bool can = n > 1 && plan[first].parent == UINT16_MAX &&
                   plan[first].delta != INT32_MIN;
        for (unsigned k = 0; k < n; ++k) {
            unsigned index = pose->ecb[b].joints[k], i = index & 0x7fff;
            if (plan[i].parent != UINT16_MAX)
                plan[i].parent |= 0x8000;
            if (pose->joints[i].path)
                can = false;
            if (!k)
                continue;
            // A changed attachment or non-contiguous allocation follows
            // the general path. Test addresses before using array indices.
            HSD_JObj* j = pose->joints[i].joint;
            uintptr_t offset = (uintptr_t) j->parent - root;
            if (!(index & 0x8000) ||
                (uintptr_t) j - root != k * sizeof(*j) ||
                offset >= k * sizeof(*j) || offset % sizeof(*j))
                can = false;
            parent[k - 1] = offset / sizeof(*j);
        }
        unsigned code = can ? msl_bind_rig(n - 1, parent) : 0;
        pose->ecb[b].first = plan[first].delta;
        pose->ecb[b].program = code;
        pose->ecb[b].width = code ? n - 1 : 0;
        pose->joints[first].joint->msl_width = code ? n : 0;
    }
}

static inline HSD_JObj* msl_at(const MslFighterPose* pose,
                               const MslPoseTopology* op)
{
    // Standalone JObj trees may live outside the match arena.
    if (__builtin_expect(op->delta == INT32_MIN, 0)) {
        const MslPoseTopology* base =
            (const MslPoseTopology*)(pose->msl_stream + pose->joint_capacity);
        return pose->joints[op - base].joint;
    }
    return (HSD_JObj*)((uintptr_t)pose->joints + op->delta);
}
// Positive on the root denotes 1 + the clock index. Negative offsets
// point back to that root. Individual clocks resume on invalidation.

static MslFighterPoseJoint* msl_clock(MslFighterPoseJoint* n)
{
    if (n && n->msl_span && msl_owner(n)->msl_span == MSL_MOTION_BODY)
        return msl_bound_track(n) ? (MslFighterPoseJoint*)msl_owner(n) : n;
    if (!n || !n->msl_span || (n->flags & AOBJ_NO_ANIM))
        return n;
    MslFighterPoseJoint* r = n->msl_span > 0 ? n : n + n->msl_span;
    if (r->msl_span <= 0)
        return n;
    return r + r->msl_span - 1;
}

static void msl_resume_tracks(MslFighterPoseJoint* node);

static void msl_expand(MslFighterPoseJoint* first)
{
    if (first->msl_span == MSL_IDLE_BODY) {
        first->track_start = 0;
        for (unsigned i = 0; i < first->tree_count; i++)
            first[i].msl_span = 0;
        return;
    }
    if (first->msl_span == MSL_MOTION_BODY) {
        msl_split_body(first);
        return;
    }
    msl_pose_freeze(first);
    MslFighterPoseJoint* head = first + first->msl_span - 1;
    unsigned tick = head->last_table_frame;
    bool synced = head->decoder_synced;
    if (head->flags & AOBJ_NO_ANIM)
        tick = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
    for (MslFighterPoseJoint* n = first; n < first + first->tree_count; n++) {
        n->msl_span = 0;
        if (n == head || !(n->flags & AOBJ_NO_ANIM)) {
            n->flags = head->flags;
            n->curr_frame = head->curr_frame;
            n->decoder_synced = synced;
            n->last_table_frame = tick;
            if (n->framerate != 1 && tick != MSL_FIGHTER_POSE_TABLE_FRAME_NONE)
                msl_resume_tracks(n);
        }
    }
}

static void msl_cancel(MslFighterPoseJoint* n)
{
    if (n && n->msl_span) {
        if (n->msl_span < 0)
            n += n->msl_span;
        if (n->msl_span > 0)
            msl_expand(n);
    }
}

// Compile only ordinary, phase-aligned samples. Partial writes
// and local translations stay ordered within their own command group.
// Separation is valid only when the source tree has no joint constraints.
void msl_pose_compile_body(HSD_JObj* root)
{
    MslFighterPoseJoint* first = pose_joint(root);
    if (!first || first->msl_span == MSL_IDLE_BODY ||
        first->parent_index != UINT16_MAX)
        return;
    MslFighterPoseJoint* end = first + first->tree_count;
    MslFighterPoseJoint* sample = NULL;
    const MslFighterPosePrograms* programs = active_programs();
    if (first->tree_count > UINT8_MAX)
        return;
    MslFighterPose* pose = active_pose();
    MslPoseCommand* dst = pose->msl_stream + (first - pose->joints);
    unsigned nr = 0, nw = 0;
    for (MslFighterPoseJoint* n = first; n < end; n++) {
        intptr_t offset = (intptr_t)n->joint - (intptr_t)root;
        if (offset < INT32_MIN || offset > INT32_MAX)
            return;
        if ((n->joint->flags & (JOBJ_CLASSICAL_SCALE | JOBJ_USER_DEF_MTX |
                                JOBJ_JOINT | JOBJ_MTX_INDEP_SRT)) !=
                JOBJ_CLASSICAL_SCALE ||
            n->joint->robj || n->path)
            return;
        if (n->flags & AOBJ_NO_ANIM)
            continue;
        if (!n->program_is_figa || n->part_anim_flags ||
            (n->flags & AOBJ_NO_UPDATE) ||
            !(n->end_frame > 0 &&
              n->end_frame < MSL_FIGHTER_POSE_TABLE_FRAME_NONE) ||
            !(n->curr_frame >= 0 && n->curr_frame == truncf(n->curr_frame)))
            return;
        const MslFighterPoseProgramNode* b =
            programs->nodes + n->program_node_index;
        if (n->end_frame > b->sample_count)
            return;
        if (!sample)
            sample = n;
        else if (sample->flags != n->flags ||
                 memcmp(&sample->curr_frame, &n->curr_frame, 4 * sizeof(float)) ||
                 n->decoder_synced != sample->decoder_synced ||
                 n->last_table_frame != sample->last_table_frame)
            return;
        if ((b->field_mask & (n->program_filtered ? ~0x380u : ~0u)) == 7)
            nr++;
        else
            nw++;
    }
    if (!sample)
        return;
    // A landing sample starts at zero. Its tracks use a frame-major
    // layout with each joint's fields packed in the same order as usual.
    unsigned start = 0, stride = 0;
    if (sample->framerate != 1) {
        if (sample->curr_frame != 0 || sample->decoder_synced ||
            (!(sample->flags & AOBJ_FIRST_PLAY) && sample->last_table_frame != 0))
            return;
        unsigned id = programs->nodes[sample->program_node_index].program_index;
        const MslFighterPoseProgram* a = programs->programs + id;
        const MslPoseLanding* l = a->landing;
        if (l->rate != sample->framerate)
            ++l;
        if (!l->rate || l->rate != sample->framerate ||
            sample->end_frame != a->tree->frames)
            return;
        for (MslFighterPoseJoint* n = first; n < end; ++n) {
            if (!(n->flags & AOBJ_NO_ANIM) &&
                programs->nodes[n->program_node_index].program_index != id)
                return;
        }
        start = l->start;
        stride = a->track_count;
    } else if (!(sample->flags & AOBJ_FIRST_PLAY)) {
        return;
    }
    dst->rotations = nr;
    dst->writes = nw;
    unsigned hot = 0, passive = 0;
    MslPoseCommand* rot = dst + nr;
    MslPoseCommand* empty_end = dst + first->tree_count;
    MslPoseCommand* write = dst + nr;
    MslPoseCommand* empty = write + nw;
    for (MslFighterPoseJoint* n = first; n != end; ++n) {
        int32_t delta = (intptr_t)n->joint - (intptr_t)root;
        if (n != first)
            n->msl_span = first - n;
        bool needed =
            (msl_topology(pose)[n - pose->joints].parent & 0x8000) != 0;
        if (n->flags & AOBJ_NO_ANIM) {
            if (needed)
                empty[passive++].delta = delta;
            else
                (--empty_end)->delta = delta;
            continue;
        }
        const MslFighterPoseProgramNode* b =
            programs->nodes + n->program_node_index;
        unsigned mask = b->field_mask & (n->program_filtered ? ~0x380u : ~0u);
        unsigned offset = stride ? start + b->track_start : b->frame_value_offset;
        unsigned step = stride ? stride : b->sample_stride;
        if (mask == 7) {
            MslPoseCommand* e = needed ? dst + hot++ : --rot;
            e->delta = delta;
            e->start = offset + 1;
            e->stride = step;
        } else {
            write->delta = delta;
            write->start = offset;
            write->stride = step;
            write->mask = mask;
            ++write;
        }
    }
    // LandingAir sets the rate after frame zero. Its previous command stream
    // has already frozen deferred joints, so write every slot from now on.
    if (!(sample->flags & AOBJ_FIRST_PLAY)) {
        hot = nr;
        passive = first->tree_count - nr - nw;
    }
    dst->hot = hot;
    dst->passive = passive;
    first->msl_span = (sample - first) + 1;
}

#else
static inline MslFighterPoseJoint* msl_clock(MslFighterPoseJoint* n)
{
    return n;
}
static inline void msl_cancel(MslFighterPoseJoint* n) {}
#endif
bool msl_fighter_pose_path(const HSD_JObj* joint, HSD_JObj** path)
{
    MslFighterPoseJoint* node = pose_joint(joint);
    if (node == NULL) {
        return false;
    }
    *path = node->path;
    return true;
}

int msl_fighter_pose_init(MslFighterPose* pose, uint8_t player_count)
{
#ifdef MSL_CORE_NATIVE
    pose->joint_capacity =
        MSL_FIGHTER_POSE_JOINTS_PER_PLAYER * player_count;
    pose->joints = HSD_MemAllocReloc(
        sizeof(*pose->joints) * pose->joint_capacity,
        MSL_RELOC_FIGHTER_POSE_JOINT, pose->joint_capacity,
        sizeof(*pose->joints), 0);
    pose->track_capacity =
        MSL_FIGHTER_POSE_TRACKS_PER_PLAYER * player_count;
#ifdef MSL_NATIVE_POSE
    unsigned bytes = (sizeof(MslPoseCommand) + sizeof(MslPoseTopology) +
                      MSL_AXES_PER_JOINT * sizeof(MslPhaseKey)) *
                     pose->joint_capacity;
    pose->msl_stream = HSD_MemAllocReloc(bytes, MSL_RELOC_RAW, 1, bytes, 0);
    if (!pose->msl_stream)
        return -1;
    memset(pose->msl_stream, 0, bytes);
#endif
    pose->tracks = HSD_MemAllocReloc(
        sizeof(*pose->tracks) * pose->track_capacity,
        MSL_RELOC_FIGHTER_POSE_TRACK, pose->track_capacity,
        sizeof(*pose->tracks), 0);
    if (pose->joints == NULL || pose->tracks == NULL) {
        return -1;
    }
    pose->joint_count = 0;
    pose->track_used = 0;
    pose->ecb_count = 0;
    return 0;
#else
    (void) pose;
    (void) player_count;
    return 0;
#endif
}

static void register_joint(HSD_JObj* joint)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* node;
    MslFighterPoseJoint* parent;
    if (joint == NULL || (joint->flags & JOBJ_MSL_GAMEPLAY_COLD) ||
        pose_joint(joint) != NULL)
    {
        return;
    }
    HSD_ASSERT(70, joint->aobj == NULL);
    HSD_ASSERT(71, pose->joint_count < pose->joint_capacity);
#ifdef MSL_CORE_NATIVE
    HSD_ASSERT(72, !(joint->flags &
                     (JOBJ_JOINT1 | JOBJ_MTX_INDEP_SRT)));
#endif
    node = &pose->joints[pose->joint_count++];
    memset(node, 0, sizeof(*node));
    node->magic = MSL_FIGHTER_POSE_MAGIC;
    node->flags = AOBJ_NO_ANIM;
    node->joint = joint;
    node->framerate = 1.0F;
    node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
#ifdef MSL_CORE_WASM
    node->source_part_index = MSL_FIGHTER_POSE_PART_NONE;
#endif
    node->program_node_index = MSL_FIGHTER_POSE_PROGRAM_NODE_NONE;
    parent = pose_joint(joint->parent);
    node->parent_index = parent != NULL
                             ? (uint16_t) (parent - pose->joints)
                             : UINT16_MAX;
    joint->aobj = (HSD_AObj*) node;
}

static void register_tree(HSD_JObj* joint)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* node;
    HSD_JObj* child;
    uint16_t start;
    if (joint == NULL || (joint->flags & JOBJ_MSL_GAMEPLAY_COLD)) {
        return;
    }
    start = pose->joint_count;
    register_joint(joint);
    node = &pose->joints[start];
    if (joint->flags & JOBJ_INSTANCE) {
        node->tree_count = 1;
        return;
    }
    for (child = joint->child; child != NULL; child = child->next) {
        register_tree(child);
    }
    node->tree_count = pose->joint_count - start;
}

void msl_fighter_pose_register_tree(HSD_JObj* root)
{
    MslFighterPose* pose = active_pose();
    if (root == NULL || pose_joint(root) != NULL ||
        (root->flags & JOBJ_MSL_GAMEPLAY_COLD))
    {
        return;
    }
    register_tree(root);
#ifdef MSL_NATIVE_POSE
    msl_reindex(pose);
#endif
}

void msl_fighter_pose_insert_joint(HSD_JObj* joint)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* parent = pose_joint(joint->parent);
    MslFighterPoseJoint added;
    HSD_JObj* sibling;
    uint16_t index;
    uint16_t i;
    uint16_t count = pose->joint_count;

    // ftParts_800753D4 inserts a single accessory joint during OnLoad,
    // after the costume trees exist. Keep the final array in source preorder.
    HSD_ASSERT(145, parent != NULL && pose_joint(joint) == NULL);
    index = (uint16_t) (parent - pose->joints) + 1;
    for (sibling = joint->parent->child; sibling != joint;
         sibling = sibling->next)
    {
        MslFighterPoseJoint* node = pose_joint(sibling);
        HSD_ASSERT(146, sibling != NULL);
        if (node != NULL) {
            index += node->tree_count;
        }
    }
#ifdef MSL_NATIVE_POSE
    for (int k = 0; k < pose->joint_count; k++)
        if (pose->joints[k].msl_span > 0)
            msl_expand(pose->joints + k);
    msl_cancel(parent);
    memmove(pose->msl_stream + index + 1, pose->msl_stream + index,
            (count - index) * sizeof(MslPoseCommand));
#endif
    register_joint(joint);
    added = pose->joints[count];
    added.tree_count = 1;
    for (sibling = joint->child; sibling != NULL; sibling = sibling->next) {
        MslFighterPoseJoint* node = pose_joint(sibling);
        if (node != NULL) {
            added.tree_count += node->tree_count;
        }
    }
    memmove(&pose->joints[index + 1], &pose->joints[index],
            (count - index) * sizeof(*pose->joints));
    pose->joints[index] = added;
    for (i = index; i < pose->joint_count; ++i) {
        pose->joints[i].joint->aobj = (HSD_AObj*) &pose->joints[i];
    }
    for (i = 0; i < pose->joint_count; ++i) {
        MslFighterPoseJoint* node = &pose->joints[i];
        parent = pose_joint(node->joint->parent);
        node->parent_index = parent != NULL
                                 ? (uint16_t) (parent - pose->joints)
                                 : UINT16_MAX;
    }
    for (sibling = joint->parent; sibling != NULL; sibling = sibling->parent) {
        ++pose_joint(sibling)->tree_count;
    }
    for (i = 0; i < pose->ecb_count; ++i) {
        uint16_t j;
        if (pose->ecb[i].origin >= index) {
            ++pose->ecb[i].origin;
        }
        for (j = 0; j < pose->ecb[i].joint_count; ++j) {
            if ((pose->ecb[i].joints[j] & 0x7FFF) >= index) {
                ++pose->ecb[i].joints[j];
            }
        }
    }
#ifdef MSL_NATIVE_POSE
    msl_reindex(pose);
#endif
}

#ifdef MSL_CORE_WASM
void msl_fighter_pose_bind_part(HSD_JObj* joint, uint8_t part)
{
    MslFighterPoseJoint* node = pose_joint(joint);
    HSD_ASSERT(145, node != NULL);
    HSD_ASSERT(146, part < MSL_FIGHTER_POSE_PART_NONE);
    HSD_ASSERT(147, node->source_part_index == MSL_FIGHTER_POSE_PART_NONE ||
                        node->source_part_index == part);
    node->source_part_index = part;
}
#endif

bool msl_fighter_pose_set_mtx_dirty(HSD_JObj* root)
{
    MslFighterPoseJoint* node = pose_joint(root);
    MslFighterPoseJoint* end;
    if (node == NULL) {
        return false;
    }
    // refs/melee/src/sysdolphin/baselib/jobj.c::HSD_JObjSetMtxDirtySub.
    // An already-dirty child prunes its entire subtree, even if some of
    // its descendants have since rebuilt their matrices. The existing pose
    // arena excludes ftParts' presentation-only cold joints.
    root->flags |= JOBJ_MTX_DIRTY;
    if (root->flags & JOBJ_INSTANCE) {
        return true;
    }
#ifdef MSL_NATIVE_POSE
    MslFighterPose* pose = active_pose();
    MslPoseTopology* op = msl_topology(pose) + (node - pose->joints);
    MslPoseTopology* limit = op + op->width;
    for (++op; op < limit;) {
        HSD_JObj* j = msl_at(pose, op);
        unsigned f = j->flags;
        if ((f & JOBJ_MTX_INDEP_PARENT) ||
            ((f & (JOBJ_USER_DEF_MTX | JOBJ_MTX_DIRTY)) == JOBJ_MTX_DIRTY)) {
            op += op->width;
        } else {
            j->flags = f | JOBJ_MTX_DIRTY;
            op += (f & JOBJ_INSTANCE) ? op->width : 1;
        }
    }
#else
    end = node + node->tree_count;
    for (++node; node < end;) {
        HSD_JObj* joint = node->joint;
        if ((joint->flags & JOBJ_MTX_INDEP_PARENT) ||
            HSD_JObjMtxIsDirty(joint))
        {
            node += node->tree_count;
        } else {
            joint->flags |= JOBJ_MTX_DIRTY;
            node += joint->flags & JOBJ_INSTANCE ? node->tree_count : 1;
        }
    }
#endif
    return true;
}

void msl_fighter_pose_set_root_position(HSD_JObj* root, const Vec3* position)
{
    MslFighterPoseJoint* root_node = pose_joint(root);
#ifndef MSL_NATIVE_POSE
    MslFighterPoseJoint* node;
    MslFighterPoseJoint* end;
#endif
    bool unchanged = memcmp(&root->translate, position, sizeof(*position)) == 0;

    HSD_ASSERT(150, root_node != NULL);
    HSD_ASSERT(151, root_node->parent_index == UINT16_MAX);
    root->translate = *position;
    if (HSD_JObjMtxIsDirty(root)) {
        return;
    }
    root->mtx[0][3] = position->x;
    root->mtx[1][3] = position->y;
    root->mtx[2][3] = position->z;
#ifdef MSL_NATIVE_POSE
    if (unchanged && root_node->msl_span > 0 &&
        root_node->msl_span != MSL_IDLE_BODY) {
        return;
    }
    MslFighterPose* pose = active_pose();
    MslPoseTopology* op = msl_topology(pose) + (root_node - pose->joints);
    MslPoseTopology* limit = op + op->width;
    for (++op; op < limit;) {
        HSD_JObj* j = msl_at(pose, op);
        uint32_t f = j->flags;
        if ((f & (JOBJ_USER_DEF_MTX | JOBJ_MTX_INDEP_PARENT)) ||
            op->parent == UINT16_MAX ||
            pose->joints[op - msl_topology(pose)].path) {
            op += op->width;
            continue;
        }
        ++op;
        if (f & JOBJ_MTX_DIRTY)
            continue;
        if (j->robj || (f & (JOBJ_JOINT | JOBJ_MTX_INDEP_SRT))) {
            HSD_JObjSetMtxDirtySub(j);
            continue;
        }
        if (!unchanged) {
            HSD_JObj* parent = j->parent;
            for (int k = 0; k < 3; k++) {
                float* p = parent->mtx[k];
                float x = p[0] * j->translate.x;
                x = fmaf(j->translate.y, p[1], x);
                x = fmaf(j->translate.z, p[2], x);
                j->mtx[k][3] = fmaf(1.0f, p[3], x);
            }
        }
    }
#else
    end = root_node + root_node->tree_count;
    for (node = root_node + 1; node < end;) {
        HSD_JObj* joint = node->joint;
        int row;
        if (node->parent_index == UINT16_MAX ||
            (joint->flags & (JOBJ_USER_DEF_MTX | JOBJ_MTX_INDEP_PARENT)) ||
            node->path != NULL)
        {
            // Every descendant shares this barrier to root translation.
            node += node->tree_count;
            continue;
        }
        ++node;
        if (HSD_JObjMtxIsDirty(joint)) {
            continue;
        }
        if (joint->robj != NULL || (joint->flags & JOBJ_JOINT) != 0 ||
            (joint->flags & JOBJ_MTX_INDEP_SRT))
        {
            HSD_JObjSetMtxDirty(joint);
            continue;
        }
        // A stationary root still invalidates source constraints: a captured
        // fighter can stand still while the other fighter's target bone moves.
        // Only ordinary local matrix products are redundant in that case.
        if (unchanged) {
            continue;
        }
        for (row = 0; row != 3; ++row) {
            float value = joint->parent->mtx[row][0] * joint->translate.x;
            value = fmaf(joint->translate.y, joint->parent->mtx[row][1],
                         value);
            value = fmaf(joint->translate.z, joint->parent->mtx[row][2],
                         value);
            joint->mtx[row][3] =
                fmaf(1.0F, joint->parent->mtx[row][3], value);
        }
    }
#endif
}

bool msl_fighter_pose_transform_point(HSD_JObj* joint, const Vec3* local,
                                      Vec3* world)
{
    if (pose_joint(joint) == NULL) {
        return false;
    }
    HSD_JObjSetupMatrix(joint);
    if (local == NULL ||
        (local->x == 0.0F && local->y == 0.0F && local->z == 0.0F))
    {
        world->x = joint->mtx[0][3];
        world->y = joint->mtx[1][3];
        world->z = joint->mtx[2][3];
    } else {
        MTXMultVec(joint->mtx, (Vec3*) local, world);
    }
    return true;
}

bool msl_fighter_pose_transform_pair(HSD_JObj* joint, const Vec3* local_a,
                                     const Vec3* local_b, Vec3* world_a,
                                     Vec3* world_b)
{
    if (pose_joint(joint) == NULL) {
        return false;
    }
    HSD_JObjSetupMatrix(joint);
    MTXMultVec(joint->mtx, (Vec3*) local_a, world_a);
    MTXMultVec(joint->mtx, (Vec3*) local_b, world_b);
    return true;
}

void msl_fighter_pose_bind_origins(HSD_JObj* const joints[6])
{
    MslFighterPose* pose = active_pose();
    uint64_t needed[(MSL_FIGHTER_POSE_JOINT_CAPACITY + 63) / 64] = { 0 };
    uint16_t first = UINT16_MAX;
    uint16_t last = 0;
    uint16_t count = 0;
    uint16_t origin;
    uint16_t i;

    for (i = 0; i < 6; ++i) {
        MslFighterPoseJoint* node = pose_joint(joints[i]);
        if (node == NULL) {
            return;
        }
        for (;;) {
            uint16_t index = (uint16_t) (node - pose->joints);
            HSD_JObj* joint = node->joint;
            needed[index >> 6] |= UINT64_C(1) << (index & 63);
            if (index < first) {
                first = index;
            }
            if (index > last) {
                last = index;
            }
            if (node->parent_index == UINT16_MAX) {
                break;
            }
            node = &pose->joints[node->parent_index];
        }
    }

    origin = (uint16_t) (pose_joint(joints[0]) - pose->joints);
    for (i = 0; i < pose->ecb_count; ++i) {
        if (pose->ecb[i].origin == origin) {
            return;
        }
    }
    HSD_ASSERT(272, pose->ecb_count < MSL_FIGHTER_POSE_ECB_CAPACITY);
    pose->ecb[pose->ecb_count].origin = origin;
    for (i = first; i <= last; ++i) {
        if ((needed[i >> 6] & (UINT64_C(1) << (i & 63))) != 0) {
            MslFighterPoseJoint* node = &pose->joints[i];
            HSD_JObj* joint = node->joint;
            uint16_t encoded = i;
            HSD_ASSERT(273, count < MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY);
            if (joint->parent != NULL &&
                HSD_JOBJ_METHOD(joint)->make_mtx == HSD_JObjMakeMatrix &&
                joint->robj == NULL &&
                (joint->flags &
                 (JOBJ_JOINT | JOBJ_USER_DEF_MTX | JOBJ_MTX_INDEP_PARENT |
                  JOBJ_MTX_INDEP_SRT)) == 0)
            {
                encoded |= 0x8000;
            }
            pose->ecb[pose->ecb_count].joints[count++] = encoded;
        }
    }
    pose->ecb[pose->ecb_count].joint_count = count;
    pose->ecb_count += 1;
#ifdef MSL_NATIVE_POSE
    msl_reindex(pose);
#endif
}

static void setup_euler_matrix(HSD_JObj* joint, const float sin_xyz[3],
                               const float cos_xyz[3])
{
    Vec3* parent_scale = NULL;

    HSD_ASSERT(322, joint->parent != NULL);
    if (joint->flags & JOBJ_CLASSICAL_SCALE) {
        if (joint->parent->scl != NULL) {
            if (joint->scl == NULL) {
                joint->scl = HSD_VecAlloc();
            }
            *joint->scl = *joint->parent->scl;
        } else if (joint->scl != NULL) {
            HSD_VecFree(joint->scl);
            joint->scl = NULL;
        }
    } else {
        if (joint->scl == NULL) {
            joint->scl = HSD_VecAlloc();
        }
        if (joint->parent->scl != NULL) {
            joint->scl->x = joint->scale.x * joint->parent->scl->x;
            joint->scl->y = joint->scale.y * joint->parent->scl->y;
            joint->scl->z = joint->scale.z * joint->parent->scl->z;
        } else {
            *joint->scl = joint->scale;
        }
    }
    if (joint->parent->scl != NULL) {
        parent_scale = joint->parent->scl;
    }
    HSD_MtxSRTConcatTrig(joint->mtx, joint->parent->mtx, &joint->scale,
                         &joint->translate, parent_scale, sin_xyz, cos_xyz);
    joint->flags &= ~JOBJ_MTX_DIRTY;
}

#if defined(MSL_NATIVE_POSE) && defined(__AVX512VL__)
// One local matrix per 128-bit lane. These four Euler transforms do not
// depend on each other. World matrices still follow the exact parent order.
static inline __m512 msl_pack_xyz(const Vec3* a, const Vec3* b, const Vec3* c,
                                  const Vec3* d)
{
    __m512 v = _mm512_castps128_ps512(_mm_maskz_loadu_ps(7, a));
    v = _mm512_insertf32x4(v, _mm_maskz_loadu_ps(7, b), 1);
    v = _mm512_insertf32x4(v, _mm_maskz_loadu_ps(7, c), 2);
    return _mm512_insertf32x4(v, _mm_maskz_loadu_ps(7, d), 3);
}

static inline __m512 msl_pose_concat(__m512 parent, __m128 x, __m128 y,
                                    __m128 z)
{
    // PSMTXConcat rounds the X product, then fuses Y and Z. Translation
    // is the last multiply-add in column three only.
    __m512 m = _mm512_mul_ps(_mm512_permute_ps(parent, 0x00),
                             _mm512_broadcast_f32x4(x));
    m = _mm512_fmadd_ps(_mm512_permute_ps(parent, 0x55),
                        _mm512_broadcast_f32x4(y), m);
    m = _mm512_fmadd_ps(_mm512_permute_ps(parent, 0xaa),
                        _mm512_broadcast_f32x4(z), m);
    return _mm512_mask3_fmadd_ps(_mm512_set1_ps(1.0f), parent, m, 0x888);
}

static inline bool msl_direct_euler(const HSD_JObj* j, uint16_t slot)
{
    return slot != UINT16_MAX && (j->flags & JOBJ_CLASSICAL_SCALE) &&
           !j->scl && !j->parent->scl;
}

typedef struct MslLocalGroup {
    __m512 x, y, z;
} MslLocalGroup;

static inline __attribute__((always_inline)) MslLocalGroup msl_local_group(
    HSD_JObj* a, HSD_JObj* b, HSD_JObj* c, HSD_JObj* d, const float* sine,
    const float* cosine, unsigned start, bool unit)
{
    const __m512i xyz =
        _mm512_setr_epi32(0, 1, 2, 0, 3, 4, 5, 0, 6, 7, 8, 0, 9, 10, 11, 0);
    __m512 s =
        _mm512_permutexvar_ps(xyz, _mm512_maskz_loadu_ps(0xfff, sine + start));
    __m512 r = _mm512_permutexvar_ps(
        xyz, _mm512_maskz_loadu_ps(0xfff, cosine + start));
    __m512 t = msl_pack_xyz(&a->translate, &b->translate, &c->translate,
                            &d->translate);
    __m512 scale =
        unit ? _mm512_set1_ps(1.0f)
             : msl_pack_xyz(&a->scale, &b->scale, &c->scale, &d->scale);

    // HSD_MtxSRT: first two rows rotate (cy, sx*sy, cx*sy) and
    // (0, cx, -sx) about Z. X scale is applied before this rotation,
    // Y and Z scale after it. Row two scales before multiplying by cy.
#define MSL_SINCOS_LANES(x, y, z)                                              \
    _mm512_permutex2var_ps(s,                                                  \
                           _mm512_setr_epi32(x, y, z, 0, 4 + x, 4 + y, 4 + z,  \
                                             0, 8 + x, 8 + y, 8 + z, 0,        \
                                             12 + x, 12 + y, 12 + z, 0),       \
                           r)
    __m512 v = MSL_SINCOS_LANES(17, 0, 16);
    __m512 u = MSL_SINCOS_LANES(0, 16, 0);
    __m512 z = MSL_SINCOS_LANES(1, 0, 16);
#undef MSL_SINCOS_LANES
    __m512 sz = _mm512_permute_ps(s, 0xaa);
    __m512 cz = _mm512_permute_ps(r, 0xaa);
    __m512 neg_zero = _mm512_set1_ps(-0.0f);
    v = _mm512_mask_mul_ps(v, 0x6666, v, _mm512_permute_ps(s, 0x55));
    u = _mm512_mask_sub_ps(u, 0x4444, neg_zero, u);
    __m512 x = _mm512_fmsub_ps(v, cz, _mm512_mul_ps(sz, u));
    __m512 y = _mm512_fmadd_ps(v, sz, _mm512_mul_ps(cz, u));
    __m512 scaled = _mm512_mul_ps(v, scale);
    x = _mm512_mask_mul_ps(_mm512_mul_ps(x, scale), 0x1111, scaled, cz);
    y = _mm512_mask_mul_ps(_mm512_mul_ps(y, scale), 0x1111, scaled, sz);
    z = _mm512_mul_ps(_mm512_mask_sub_ps(z, 0x1111, neg_zero, z), scale);
    z = _mm512_mask_mul_ps(z, 0x6666, z, _mm512_permute_ps(r, 0x55));
    x = _mm512_mask_mov_ps(x, 0x8888, _mm512_permute_ps(t, 0x00));
    y = _mm512_mask_mov_ps(y, 0x8888, _mm512_permute_ps(t, 0x55));
    z = _mm512_mask_mov_ps(z, 0x8888, _mm512_permute_ps(t, 0xaa));

    return (MslLocalGroup){x, y, z};
}

static unsigned msl_pose_euler_groups(HSD_JObj* const* joints,
                                      const uint16_t* slots, const float* sine,
                                      const float* cosine, unsigned count)
{
    HSD_JObj* last = NULL;
    __m512 world = _mm512_setzero_ps();
    unsigned i;

    for (i = 0; i + 4 <= count; i += 4) {
        HSD_JObj* a = joints[i];
        HSD_JObj* b = joints[i + 1];
        HSD_JObj* c = joints[i + 2];
        HSD_JObj* d = joints[i + 3];
        if (!msl_direct_euler(a, slots[i]) ||
            !msl_direct_euler(b, slots[i + 1]) ||
            !msl_direct_euler(c, slots[i + 2]) ||
            !msl_direct_euler(d, slots[i + 3]))
            break;

        // Consecutive direct slots contain twelve floats without padding.
        unsigned start = slots[i] * 3;
        MslLocalGroup local =
            msl_local_group(a, b, c, d, sine, cosine, start, false);
        __m512 x = local.x, y = local.y, z = local.z;

        // The common case is a chain. Keep its latest matrix in a register
        // across group boundaries, loading the parent only at a branch.
#define MSL_APPLY_JOINT(j, k)                                                \
        do {                                                                 \
            if ((j)->parent != last)                                         \
                world = _mm512_maskz_loadu_ps(0xfff, (j)->parent->mtx);      \
            world = msl_pose_concat(world, _mm512_extractf32x4_ps(x, k),     \
                                    _mm512_extractf32x4_ps(y, k),            \
                                    _mm512_extractf32x4_ps(z, k));           \
            _mm512_mask_storeu_ps((j)->mtx, 0xfff, world);                   \
            (j)->flags &= ~JOBJ_MTX_DIRTY;                                   \
            last = (j);                                                      \
        } while (0)
        MSL_APPLY_JOINT(a, 0);
        MSL_APPLY_JOINT(b, 1);
        MSL_APPLY_JOINT(c, 2);
        MSL_APPLY_JOINT(d, 3);
#undef MSL_APPLY_JOINT
    }
    return i;
}

// The compiler sees constant group sizes and constant parents. The scratch
// matrices become registers across consecutive links and limb branches.
static inline __attribute__((always_inline)) void
msl_emit_pose(HSD_JObj* root, float* sine, float* cosine, const u8* parent,
              unsigned n)
{
    __m512 world[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY];
    world[0] = _mm512_maskz_loadu_ps(0xfff, root->mtx);
#pragma GCC unroll 8
    for (unsigned i = 0; i < n; i += 4) {
        HSD_JObj* a = root + i + 1;
        HSD_JObj* b = i + 2 <= n ? a + 1 : a;
        HSD_JObj* c = i + 3 <= n ? b + 1 : b;
        HSD_JObj* d = i + 4 <= n ? c + 1 : c;
        MslLocalGroup group =
            msl_local_group(a, b, c, d, sine, cosine, 3 * i, true);
#define MSL_LINK(k)                                                            \
    do {                                                                       \
        unsigned j = i + k;                                                    \
        if (j < n) {                                                           \
            world[j + 1] = msl_pose_concat(                                    \
                world[parent[j]], _mm512_extractf32x4_ps(group.x, k),          \
                _mm512_extractf32x4_ps(group.y, k),                            \
                _mm512_extractf32x4_ps(group.z, k));                           \
            _mm512_mask_storeu_ps(root[j + 1].mtx, 0xfff, world[j + 1]);       \
            root[j + 1].flags &= ~JOBJ_MTX_DIRTY;                              \
        }                                                                      \
    } while (0)
        MSL_LINK(0);
        MSL_LINK(1);
        MSL_LINK(2);
        MSL_LINK(3);
#undef MSL_LINK
    }
}
#define MSL_RIG_COMPILE(id, ...)                                               \
    static __attribute__((noinline)) void msl_rig_##id(                        \
        HSD_JObj* root, float* sine, float* cosine)                            \
    {                                                                          \
        msl_emit_pose(root, sine, cosine, msl_parents_##id,                    \
                      sizeof(msl_parents_##id));                               \
    }
MSL_RIG_PROGRAMS(MSL_RIG_COMPILE)
#undef MSL_RIG_COMPILE

static bool msl_rig_origins(MslFighterPose* p, unsigned bind, const float* v)
{
    unsigned n = p->ecb[bind].width;
    if (!n)
        return false;
    HSD_JObj* root = (HSD_JObj*)((uintptr_t)p->joints + p->ecb[bind].first);
    if (!HSD_JObjMtxIsDirty(root) || root->scl ||
        !(root->flags & JOBJ_CLASSICAL_SCALE))
        return false;
    enum { capacity = MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY };
    _Static_assert(capacity % 4 == 0, "full groups of four");
    float angles[3 * capacity], sine[3 * capacity], cosine[3 * capacity];
    unsigned bad = 0;
    __m128 scale = _mm_set1_ps(1);
    for (unsigned i = 0; i < n; i++) {
        HSD_JObj* j = root + i + 1;
        unsigned check = JOBJ_CLASSICAL_SCALE | JOBJ_MTX_DIRTY |
                         JOBJ_USE_QUATERNION | JOBJ_USER_DEF_MTX;
        unsigned f = j->flags;
        unsigned u = j->msl_local;
        if (u & MSL_POSE_DEFERRED)
            return false;
        bad |= (f & check) ^ (JOBJ_CLASSICAL_SCALE | JOBJ_MTX_DIRTY);
        bad |= !!j->scl;
        bad |= 7 &
               _mm_movemask_ps(_mm_cmpneq_ps(_mm_loadu_ps(&j->scale.x), scale));
        const float* source = u ? v + (u - 1) : &j->rotate.x;
        _mm_storeu_ps(angles + 3 * i, _mm_loadu_ps(source));
    }
    if (bad)
        return false;
    HSD_JObjSetupMatrixSub(root);
    // Pad the final four-lane input. The last group only commits live
    // joints. The root occupies one slot, leaving room for the extra
    // float in the final load of the loop above.
    for (unsigned k = n; k % 4; k++) {
        memcpy(angles + 3 * k, angles + 3 * (n - 1), sizeof(Vec3));
    }
    msl_sincosf_many(angles, sine, cosine, 3 * ((n + 3) & ~3u));
    switch (p->ecb[bind].program) {
#define MSL_RIG_RUN(id, ...) case id: msl_rig_##id(root, sine, cosine); break;
        MSL_RIG_PROGRAMS(MSL_RIG_RUN)
#undef MSL_RIG_RUN
    default: return false;
    }
    return true;
}
#endif

void msl_fighter_pose_transform_origins(HSD_JObj* const joints[6],
                                        Vec3 world[6])
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* origin = pose_joint(joints[0]);
    HSD_JObj* dirty[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY];
    float angles[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY * 3];
    float sin_values[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY * 3];
    float cos_values[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY * 3];
    uint16_t trig_slot[MSL_FIGHTER_POSE_ECB_JOINT_CAPACITY];
    uint16_t origin_index;
    uint16_t binding;
    uint16_t dirty_count = 0;
    uint16_t direct_count = 0;
    uint16_t i;

    HSD_ASSERT(367, origin != NULL);
    origin_index = (uint16_t) (origin - pose->joints);
    for (binding = 0; binding < pose->ecb_count; ++binding) {
        if (pose->ecb[binding].origin == origin_index) {
            break;
        }
    }
    HSD_ASSERT(374, binding < pose->ecb_count);
#ifdef MSL_NATIVE_POSE
    const float* values = active_programs()->values;
#if defined(__AVX512VL__)
    if (msl_rig_origins(pose, binding, values))
        goto emit;
#endif
#endif
    for (i = 0; i < pose->ecb[binding].joint_count; ++i) {
        uint16_t encoded = pose->ecb[binding].joints[i];
        MslFighterPoseJoint* node = &pose->joints[encoded & 0x7FFF];
        HSD_JObj* joint = node->joint;
        if (HSD_JObjMtxIsDirty(joint)) {
#ifdef MSL_NATIVE_POSE
            if (joint->msl_local & MSL_POSE_DEFERRED)
                msl_pose_demand(joint);
#endif
            dirty[dirty_count] = joint;
            if ((encoded & 0x8000) != 0 && node->path == NULL &&
                (joint->flags & JOBJ_USE_QUATERNION) == 0)
            {
                trig_slot[dirty_count] = direct_count;
#ifdef MSL_NATIVE_POSE
                memcpy(angles + direct_count * 3, msl_angles(joint, values),
                       sizeof(Vec3));
#else
                memcpy(&angles[direct_count * 3], &joint->rotate,
                       3 * sizeof(float));
#endif
                direct_count += 1;
            } else {
                trig_slot[dirty_count] = UINT16_MAX;
            }
            dirty_count += 1;
        }
    }
    msl_sincosf_many(angles, sin_values, cos_values, direct_count * 3);
    i = 0;
#if defined(MSL_NATIVE_POSE) && defined(__AVX512VL__)
    while (i < dirty_count && trig_slot[i] == UINT16_MAX)
        HSD_JObjSetupMatrixSub(dirty[i++]);
    i += msl_pose_euler_groups(dirty + i, trig_slot + i, sin_values,
                               cos_values, dirty_count - i);
#endif
    for (; i < dirty_count; ++i) {
        uint16_t slot = trig_slot[i];
        if (slot == UINT16_MAX) {
            HSD_JObjSetupMatrixSub(dirty[i]);
        } else {
            setup_euler_matrix(dirty[i], &sin_values[slot * 3],
                               &cos_values[slot * 3]);
        }
    }
#if defined(MSL_NATIVE_POSE) && defined(__AVX512VL__)
emit:
#endif
    for (i = 0; i < 6; ++i) {
        world[i].x = joints[i]->mtx[0][3];
        world[i].y = joints[i]->mtx[1][3];
        world[i].z = joints[i]->mtx[2][3];
    }
}

static void release_joint(MslFighterPoseJoint* node)
{
#ifdef MSL_NATIVE_POSE
    if (node->msl_span)
        msl_cancel(node);
#endif
    node->track_count = 0;
    node->track_start = 0;
    node->flags = AOBJ_NO_ANIM;
    node->curr_frame = 0.0F;
    node->rewind_frame = 0.0F;
    node->end_frame = 0.0F;
    node->framerate = 1.0F;
    node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
    node->program_node_index = MSL_FIGHTER_POSE_PROGRAM_NODE_NONE;
    node->program_is_figa = 0;
    node->program_filtered = 0;
    node->decoder_synced = 0;
    if (node->path != NULL) {
        HSD_JObjUnref(node->path);
        node->path = NULL;
    }
}

void msl_fighter_pose_remove_tree(HSD_JObj* root)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    if (root_node == NULL) {
        return;
    }
#ifdef MSL_NATIVE_POSE
    if (root_node->msl_span == MSL_IDLE_BODY)
        return;
    if (root_node->msl_span == MSL_MOTION_BODY) {
        const MslBodySlot* slots = msl_slots(root_node);
        for (unsigned i = 0; i < root_node->tree_count; i++) {
            HSD_JObj* j = root + i;
            if (j->msl_local & MSL_POSE_DEFERRED)
                j->msl_local = msl_body_sample(root_node, slots + i);
        }
        root_node->flags = AOBJ_NO_ANIM;
        root_node->curr_frame = root_node->end_frame = 0;
        root_node->framerate = 1;
        root_node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
        root_node->program_node_index = MSL_FIGHTER_POSE_PROGRAM_NODE_NONE;
        root_node->msl_span = MSL_IDLE_BODY;
        return;
    }
    if (root_node->msl_span > 0) {
        msl_pose_freeze(root_node);
        root_node->msl_span = 0;
    }
#endif
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        MslFighterPoseJoint* n = &pose->joints[i];
#ifdef MSL_NATIVE_POSE
        if (root_node->parent_index == UINT16_MAX)
            n->msl_span = 0;
#endif
        release_joint(n);
    }
}

void msl_fighter_pose_erase_joint(HSD_JObj* joint)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* node = pose_joint(joint);
    uint16_t index;
    uint16_t parent_index;
    uint16_t ancestor;
    uint16_t i;
    if (node == NULL) {
        return;
    }
    // Inverse of msl_fighter_pose_insert_joint for an accessory that
    // HSD_JObjRemove is about to unlink: the node leaves the preorder array
    // while its (single) child subtree stays in place and reparents to the
    // node's parent, exactly as HSD_JObjRemove reparents the JObj child.
    // refs/melee/src/melee/ft/ftparts.c::ftParts_800755E8
#ifdef MSL_NATIVE_POSE
    for (int k = 0; k < pose->joint_count; k++)
        if (pose->joints[k].msl_span > 0)
            msl_expand(pose->joints + k);
#endif
    index = (uint16_t) (node - pose->joints);
    parent_index = node->parent_index;
    release_joint(node);
    for (ancestor = parent_index; ancestor != UINT16_MAX;
         ancestor = pose->joints[ancestor].parent_index)
    {
        --pose->joints[ancestor].tree_count;
    }
    joint->aobj = NULL;
#ifdef MSL_NATIVE_POSE
    memmove(pose->msl_stream + index, pose->msl_stream + index + 1,
            (pose->joint_count - index - 1) * sizeof(MslPoseCommand));
#endif
    memmove(&pose->joints[index], &pose->joints[index + 1],
            (size_t) (pose->joint_count - index - 1) * sizeof(*pose->joints));
    --pose->joint_count;
    for (i = index; i < pose->joint_count; ++i) {
        pose->joints[i].joint->aobj = (HSD_AObj*) &pose->joints[i];
    }
    for (i = 0; i < pose->joint_count; ++i) {
        uint16_t parent = pose->joints[i].parent_index;
        if (parent == index) {
            pose->joints[i].parent_index = parent_index;
        } else if (parent != UINT16_MAX && parent > index) {
            pose->joints[i].parent_index = (uint16_t) (parent - 1);
        }
    }
    for (i = 0; i < pose->ecb_count; ++i) {
        uint16_t j;
        HSD_ASSERT(147, pose->ecb[i].origin != index);
        if (pose->ecb[i].origin > index) {
            --pose->ecb[i].origin;
        }
        for (j = 0; j < pose->ecb[i].joint_count; ++j) {
            HSD_ASSERT(148, (pose->ecb[i].joints[j] & 0x7FFF) != index);
            if ((pose->ecb[i].joints[j] & 0x7FFF) > index) {
                --pose->ecb[i].joints[j];
            }
        }
    }
#ifdef MSL_NATIVE_POSE
    msl_reindex(pose);
#endif
}

static void compact_tracks(MslFighterPose* pose)
{
    uint16_t order[MSL_FIGHTER_POSE_JOINT_CAPACITY];
    uint16_t count = 0;
    uint16_t cursor = 0;
    uint16_t i;

    for (i = 0; i < pose->joint_count; ++i) {
        MslFighterPoseJoint* node = &pose->joints[i];
        if (node->track_count == 0) {
            continue;
        }
        order[count++] = i;
    }
    for (i = 1; i < count; ++i) {
        uint16_t index = order[i];
        uint16_t j = i;
        while (j != 0 &&
               pose->joints[order[j - 1]].track_start >
                   pose->joints[index].track_start)
        {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = index;
    }
    for (i = 0; i < count; ++i) {
        MslFighterPoseJoint* node = &pose->joints[order[i]];
        if (node->track_start != cursor) {
            memmove(&pose->tracks[cursor], &pose->tracks[node->track_start],
                    (size_t) node->track_count * sizeof(*pose->tracks));
            node->track_start = cursor;
        }
        cursor += node->track_count;
    }
    pose->track_used = cursor;
}

static MslFighterPoseTrack* allocate_tracks(MslFighterPoseJoint* node,
                                            uint16_t count)
{
    MslFighterPose* pose = active_pose();
    HSD_ASSERT(162, count <= UINT8_MAX);
    if ((uint32_t) pose->track_used + count > pose->track_capacity) {
        compact_tracks(pose);
    }
    HSD_ASSERT(163,
               (uint32_t) pose->track_used + count <= pose->track_capacity);
    node->track_start = pose->track_used;
    node->track_count = count;
    pose->track_used += count;
    memset(&pose->tracks[node->track_start], 0,
           (size_t) count * sizeof(*pose->tracks));
    return &pose->tracks[node->track_start];
}

static void init_track(MslFighterPoseTrack* destination,
                       const FigaTrack* source)
{
#ifdef MSL_NATIVE_POSE
    destination->msl_curve = 0;
#endif
    destination->startframe = source->startframe;
    destination->obj_type = source->obj_type;
    destination->frac_value = source->frac_value;
    destination->frac_slope = source->frac_slope;
    destination->ad_head = source->ad_head;
    destination->length = source->length;
}

#ifdef MSL_CORE_NATIVE
static void materialize_figa_tracks(MslFighterPoseJoint* node)
{
    const MslFighterPosePrograms* programs = active_programs();
    const MslFighterPoseProgramNode* program_node =
        &programs->nodes[node->program_node_index];
    const MslFighterPoseProgram* program =
        &programs->programs[program_node->program_index];
    const FigaTrack* tracks =
        &program->tree->tracks[program_node->track_start];
    MslFighterPoseTrack* destination;
    uint16_t retained = 0;
    uint16_t i;

    HSD_ASSERT(350, is_figa(node));
    HSD_ASSERT(351, node->track_count == 0);
    for (i = 0; i < program_node->track_count; ++i) {
        if (!node->program_filtered ||
            (tracks[i].obj_type != 5 &&
             (uint8_t) (tracks[i].obj_type - 6) > 1))
        {
            ++retained;
        }
    }
    destination = allocate_tracks(node, retained);
    for (i = 0; i < program_node->track_count; ++i) {
        if ((!node->program_filtered ||
             (tracks[i].obj_type != 5 &&
              (uint8_t) (tracks[i].obj_type - 6) > 1)) &&
            tracks[i].obj_type == TYPE_JOBJ)
        {
            init_track(destination, &tracks[i]);
#ifdef MSL_NATIVE_POSE
            destination->msl_curve =
                programs->curve_offsets[program->track_map_start +
                                        program_node->track_start + i];
#endif
            destination++;
            break;
        }
    }
    for (i = 0; i < program_node->track_count; ++i) {
        if ((node->program_filtered &&
             (tracks[i].obj_type == 5 ||
              (uint8_t) (tracks[i].obj_type - 6) <= 1)) ||
            tracks[i].obj_type == TYPE_JOBJ)
        {
            continue;
        }
        init_track(destination, &tracks[i]);
#ifdef MSL_NATIVE_POSE
        destination->msl_curve =
            programs->curve_offsets[program->track_map_start +
                                    program_node->track_start + i];
#endif
        destination++;
    }
}
#endif

void msl_fighter_pose_attach_figa(HSD_JObj* joint, FigaTree* tree,
                                  FigaTrack* tracks, int track_count,
                                  bool filtered)
{
#ifdef MSL_CORE_NATIVE
    const MslFighterPosePrograms* programs = active_programs();
    const MslFighterPoseProgram* program;
    const MslFighterPoseProgramNode* program_node;
    uint16_t program_index;
#endif
    MslFighterPoseJoint* node = pose_joint(joint);
#ifndef MSL_CORE_NATIVE
    MslFighterPoseTrack* destination;
    int retained = 0;
    int i;
#endif
    if (node == NULL || track_count == 0) {
        return;
    }
    release_joint(node);
    node->program_is_figa = 1;
#ifdef MSL_CORE_NATIVE
    program_index = find_program(tree);
    program = &programs->programs[program_index];
    HSD_ASSERT(355, tracks >= tree->tracks);
    HSD_ASSERT(356, track_count > 0 && track_count <= UINT8_MAX);
    {
        uint32_t track_start = (uint32_t) (tracks - tree->tracks);
        uint16_t node_index;
        HSD_ASSERT(357, track_start < program->track_count);
        node_index = programs->track_nodes[program->track_map_start +
                                           track_start];
        program_node = &programs->nodes[program->node_start + node_index];
        HSD_ASSERT(357, node_index < program->node_count &&
                            program->node_start + node_index <
                                MSL_FIGHTER_POSE_PROGRAM_NODE_NONE &&
                            program_node->track_start == track_start &&
                            program_node->track_count == track_count);
        node->program_node_index = program->node_start + node_index;
    }
#endif
    node->program_filtered = filtered;
#ifndef MSL_CORE_NATIVE
    for (i = 0; i < track_count; ++i) {
        if (!filtered || (tracks[i].obj_type != 5 &&
                          (uint8_t) (tracks[i].obj_type - 6) > 1))
        {
            ++retained;
        }
    }
    destination = allocate_tracks(node, (uint16_t) retained);
    for (i = 0; i < track_count; ++i) {
        if ((!filtered ||
             (tracks[i].obj_type != 5 &&
              (uint8_t) (tracks[i].obj_type - 6) > 1)) &&
            tracks[i].obj_type == TYPE_JOBJ)
        {
            init_track(destination++, &tracks[i]);
            break;
        }
    }
    for (i = 0; i < track_count; ++i) {
        if (filtered &&
            (tracks[i].obj_type == 5 ||
             (uint8_t) (tracks[i].obj_type - 6) <= 1))
        {
            continue;
        }
        if (tracks[i].obj_type == TYPE_JOBJ) {
            continue;
        }
        init_track(destination++, &tracks[i]);
    }
#endif
    node->flags = AOBJ_NO_ANIM | (tree->flags & (AOBJ_LOOP | AOBJ_NO_UPDATE));
    node->end_frame = tree->frames;
    if (tree->type & 1) {
        HSD_JObjSetFlags(joint, JOBJ_CLASSICAL_SCALE);
    } else {
        HSD_JObjClearFlags(joint, JOBJ_CLASSICAL_SCALE);
    }
}

#ifdef MSL_NATIVE_POSE
void msl_pose_attach(HSD_JObj* j, FigaTree* tree, uint16_t id, uint16_t offset)
{
    MslFighterPoseJoint* n = pose_joint(j);
    if (!n)
        return;
    const MslFighterPosePrograms* p = active_programs();
    HSD_ASSERT(767, id < p->program_count);
    const MslFighterPoseProgram* a = p->programs + id;
    HSD_ASSERT(767, offset < a->node_count);
    uint32_t ix = a->node_start + offset;
    if (!p->nodes[ix].track_count)
        return;
    if (n->msl_span || is_attached(n) || n->path)
        release_joint(n);
    n->program_is_figa = 1;
    n->program_node_index = ix;
    n->flags = AOBJ_NO_ANIM | (tree->flags & (AOBJ_LOOP | AOBJ_NO_UPDATE));
    n->end_frame = tree->frames;
    if (tree->type & 1)
        HSD_JObjSetFlags(j, JOBJ_CLASSICAL_SCALE);
    else
        HSD_JObjClearFlags(j, JOBJ_CLASSICAL_SCALE);
}

// Reentry keeps the costume binding. Check every track before changing
// any of the current samples, since a partial motion or constraint must
// still see the outgoing segment. The ordinary SRT reset follows
// ftAnim_8006FA58/8006FB88. A protected rotation can retain a sample from
// the previous segment until it is read.
bool msl_body_start(Fighter* fp, HSD_JObj* root, FigaTree* tree, float start,
                    float rate, bool loop, bool reuse)
{
    bool blend = root == fp->x8AC_animSkeleton;
    MslFighterPoseJoint* r = pose_joint(root);
    if (!r || !tree || r->parent_index != UINT16_MAX ||
        root->msl_count != r->tree_count || Fighter_AnimSourceParts(fp))
        return false;
    if (reuse && r->msl_span < MSL_IDLE_BODY)
        return false;
    if (!(start >= 0 && start < tree->frames) ||
        (rate == 1 && start != truncf(start)) || !(tree->type & 1) ||
        (tree->flags & AOBJ_NO_UPDATE))
        return false;
    const MslFighterPosePrograms* p = active_programs();
    const MslFighterPoseProgram* a = p->programs + find_program(tree);
    if (rate != 1 && !msl_can_stream(a, rate))
        return false;
    if (tree->frames >= a->sample_count || a->node_count >= MSL_SILENT ||
        p->value_count > INT32_MAX || a->frame_value_count > UINT16_MAX)
        return false;
    unsigned n = r->tree_count;
    if (a->msl_rig_kind != fp->kind + 1 || a->msl_live != n || n < 4 || n > 192)
        return false;
    const MslBodySlot* program = p->motion + a->node_start;
    unsigned active = 0, bad = 0;
    uint64_t held[3] = {0};
    for (unsigned i = 0; i < n; i++) {
        HSD_JObj* j = root + i;
        bad |= (j->flags & (JOBJ_CLASSICAL_SCALE | JOBJ_USER_DEF_MTX |
                            JOBJ_JOINT | JOBJ_MTX_INDEP_SRT)) ^
               JOBJ_CLASSICAL_SCALE;
        bad |= j->robj != NULL;
        bad |= program[i].requested ^ j->msl_rank;
        bad |= ((MslFighterPoseJoint*)j->aobj)->path != NULL;
        if (!msl_fighter_part_can_animate(fp, j->msl_part))
            held[i / 64] |= UINT64_C(1) << (i % 64);
        else
            active += program[i].fields != 0;
    }
    if (bad || !active)
        return false;
    unsigned width = 0;
#ifdef __AVX512VL__
    width = blend ? 0 : root->msl_width;
#endif
    if (held[0] & ((1ull << width) - 1))
        width = 0;
    int scaled = fp->ft_data->x8->x10;
    if (reuse) {
        const MslBodySlot* old =
            r->msl_span == MSL_MOTION_BODY ? msl_slots(r) : NULL;
        for (unsigned i = 0; i < n; i++) {
            HSD_JObj* j = root + i;
            unsigned part = j->msl_part;
            bool preserve = msl_fighter_part_flag_b0(fp, part);
            bool fixed = msl_fighter_part_flag_b5(fp, part);
            if (i && (!fixed || preserve)) {
                HSD_Joint* rest = msl_hsd_native_dat_pointer_from_id(j->id);
                j->flags |= JOBJ_MTX_DIRTY;
                if (!preserve) {
                    j->msl_local = 0;
                    memcpy(&j->rotate, &rest->rotation, sizeof(Vec3));
                }
                if (blend || !preserve)
                    j->flags &= ~JOBJ_USE_QUATERNION;
                j->scale = rest->scale;
                j->translate = rest->position;
            }
            if (part == scaled && i)
                ftCommon_8007F6A4(fp, j);
            if (j->msl_local & MSL_POSE_DEFERRED)
                j->msl_local = msl_body_sample(r, old + i);
        }
    } else {
        for (unsigned i = 1; i < n; i++)
            r[i].msl_span = -(int)i;
    }
    // This is the only live clock, even for a program with an unkeyed root.
    r->curr_frame = start;
    r->end_frame = tree->frames;
    r->framerate = rate;
    r->flags =
        AOBJ_FIRST_PLAY | (tree->flags & AOBJ_LOOP) | (loop ? AOBJ_LOOP : 0);
    r->program_node_index = a->node_start;
    r->msl_span = MSL_MOTION_BODY;
    r->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
    MslCursor* c = msl_cursor(r);
    c->stride = a->frame_value_count;
    c->active = active;
    c->playback = MSL_PLAY_SAMPLES;
    c->count = 0;
    c->width = width;
    memcpy(c->held, held, sizeof(held));
    return true;
}

// At a fully weighted blend the destination takes the source
// sample, including a reference to any immutable XYZ vector.
static inline void msl_body_copy(HSD_JObj* src, HSD_JObj* dst)
{
    if (dst->msl_local & MSL_POSE_DEFERRED)
        msl_pose_demand(dst);
    dst->msl_local = src->msl_local;
    dst->rotate = src->rotate;
    dst->scale = src->scale;
    dst->translate = src->translate;
    if (!HSD_JObjMtxIsDirty(dst))
        HSD_JObjSetMtxDirtySub(dst);
    dst->flags = (dst->flags & ~JOBJ_USE_QUATERNION) |
                 (src->flags & JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
}

#ifdef __AVX512F__
// The first 64 bytes hold flags, rotation, scale and translation.
// Expand only the channels present in the motion. Each update clears
// the rotation reference since the value is now in the joint record.
static inline void msl_sample_rig(HSD_JObj* root, const MslBodySlot* lane,
                                  unsigned n, const float* samples,
                                  unsigned row)
{
    _Static_assert(offsetof(HSD_JObj, flags) == 16, "rig controls");
    for (unsigned i = 0; i < n; i++) {
        HSD_JObj* j = root + i;
        unsigned off = lane[i].offset;
        unsigned fields = lane[i].fields;
        unsigned at = (off & 0x7fffffff) + (off >> 31 ? 0 : row);
        __m512 local = _mm512_maskz_expandloadu_ps(fields, samples + at);
        unsigned flags = (j->flags & ~JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
        __m512 values = _mm512_mask_mov_ps(
            local, 0x10, _mm512_castsi512_ps(_mm512_set1_epi32(flags)));
        _mm512_mask_storeu_ps((float*)j, fields | 0x30, values);
    }
}
#endif

#if defined(__AVX512F__)
// A zero-start unit-rate move can replace the old cursor and publish its
// initial sample during the costume reset. Validate all protected channels
// first. The normal activation path still owns custom rates and transitions.
bool msl_open_action(Fighter* fp, HSD_JObj* root)
{
    MslFighterPoseJoint* r = pose_joint(root);
    if (!r || r->msl_span < MSL_IDLE_BODY || !root->msl_width ||
        Fighter_AnimSourceParts(fp))
        return false;
    FigaTree* tree = fp->x590;
    const MslFighterPosePrograms* p = active_programs();
    const MslFighterPoseProgram* a = p->programs + find_program(tree);
    unsigned n = r->tree_count;
    if (a->msl_live != n || a->msl_rig_kind != fp->kind + 1 || !a->msl_tracks ||
        !a->sample_count ||
        !(tree->frames > 0.f && tree->frames < a->sample_count) ||
        !(tree->type & 1) || (tree->flags & AOBJ_NO_UPDATE) ||
        a->frame_value_count > UINT16_MAX || a->node_count >= MSL_SILENT)
        return false;
    MslCursor* c = msl_cursor(r);
    if (!c->width || c->width != root->msl_width)
        return false;
    const MslBodySlot* program = p->motion + a->node_start;
    unsigned active = a->msl_tracks;
    for (unsigned b = 0; b < 3; b++) {
        uint64_t owned = c->held[b];
        while (owned) {
            unsigned i = 64 * b + __builtin_ctzll(owned);
            if (msl_fighter_part_flag_b5(fp, root[i].msl_part))
                return false;
            active -= !!program[i].fields;
            owned &= owned - 1;
        }
    }
    if (!active)
        return false;
    msl_fighter_pose_remove_tree(fp->x8AC_animSkeleton);
    fp->x8A4_animBlendFrames = 0;
    fp->x8A8_anim_frame = 0;
    fp->x3E4_fighterCmdScript.timer = 0;
    HSD_AObjInitEndCallBack();
    unsigned width = c->width;
    c->active = active;
    c->playback = MSL_PLAY_SAMPLES;
    c->stride = a->frame_value_count;
    c->count = 0;
    r->curr_frame = 0;
    r->end_frame = tree->frames;
    r->framerate = 1;
    r->flags =
        (tree->flags & AOBJ_LOOP) | (Fighter_AnimFlag(fp, 1) ? AOBJ_LOOP : 0);
    r->program_node_index = a->node_start;
    r->msl_span = MSL_MOTION_BODY;
    r->last_table_frame = 0;
    unsigned scaled = fp->ft_data->x8->x10;
    const float* values = p->values;
    unsigned base = r - active_pose()->joints;
    if (root->msl_local)
        msl_pose_resolve(root);
    msl_sample_rig(root, program, 1, values, 0);
    unsigned held = !!(c->held[0] | c->held[1] | c->held[2]);
    __m512 scale = _mm512_set1_ps(1.f / fp->ft_data->x0->model_scaling);
    for (unsigned i = 1; i < width; i++) {
        HSD_JObj* j = root + i;
        HSD_Joint* rest = msl_hsd_native_dat_pointer_from_id(j->id);
        unsigned off = program[i].offset & 0x7fffffff,
                 fields = program[i].fields;
        __m512 local = _mm512_maskz_expandloadu_ps(0xfdc0, &rest->rotation);
        if (j->msl_part == scaled)
            local = _mm512_mask_mov_ps(local, 0x1c00, scale);
        local = _mm512_mask_expandloadu_ps(local, fields, values + off);
        unsigned flags = (j->flags & ~JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
        local = _mm512_mask_mov_ps(
            local, 0x10, _mm512_castsi512_ps(_mm512_set1_epi32(flags)));
        _mm512_mask_storeu_ps(j, 0xfdf0, local);
    }
    for (unsigned i = width; i < n; i++) {
        HSD_JObj* j = root + i;
        HSD_Joint* rest = msl_hsd_native_dat_pointer_from_id(j->id);
        bool skip = held && msl_held(c, i);
        unsigned off = program[i].offset & 0x7fffffff,
                 fields = skip ? 0 : program[i].fields;
        __m512 local = _mm512_maskz_expandloadu_ps(0xfdc0, &rest->rotation);
        if (j->msl_part == scaled)
            local = _mm512_mask_mov_ps(local, 0x1c00, scale);
        local = _mm512_mask_expandloadu_ps(local, fields, values + off);
        unsigned flags = (j->flags & ~JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
        unsigned ref = 0;
        if (skip || (fields && fields != 0x1c0)) {
            c->selected[c->count++] = i;
            if (skip)
                ref = j->msl_local;
        } else
            ref = msl_deferred_sample(base, i);
        local = _mm512_mask_mov_ps(
            local, 0x10, _mm512_castsi512_ps(_mm512_set1_epi32(flags)));
        local = _mm512_mask_mov_ps(local, 0x20,
                                   _mm512_castsi512_ps(_mm512_set1_epi32(ref)));
        _mm512_mask_storeu_ps(j, skip ? 0xfc30 : 0xfdf0, local);
    }
    msl_core_aobj_context()->active_count = active;
    HSD_AObjInvokeCallBacks();
    return true;
}
#endif

static inline __attribute__((always_inline)) bool
msl_body_step(MslFighterPoseJoint* r, bool blend, Fighter* target)
{
    const MslBodySlot* s = msl_slots(r);
    if (r->framerate != 1 && msl_cursor(r)->playback != MSL_PLAY_SEEK)
        return msl_continuous(r, blend, target);
    if (msl_cursor(r)->playback != MSL_PLAY_SAMPLES) {
        msl_split_body(r);
        return false;
    }
    bool first = r->flags & AOBJ_FIRST_PLAY;
    float frame = first ? r->curr_frame : r->curr_frame + 1.0f;
    unsigned flags = r->flags & ~(AOBJ_FIRST_PLAY | AOBJ_REWINDED);
    if (r->flags & AOBJ_NO_ANIM)
        return false;
    if (frame >= r->end_frame) {
        if (!(flags & AOBJ_LOOP) && frame < MSL_FIGHTER_POSE_TABLE_FRAME_NONE) {
            flags |= AOBJ_NO_ANIM;
        } else if (frame != r->end_frame || !(flags & AOBJ_LOOP)) {
            msl_split_body(r);
            return false;
        } else {
            frame = 0;
            flags |= AOBJ_REWINDED;
        }
    }
    HSD_AObjInitEndCallBack();
    const MslFighterPosePrograms* p = active_programs();
    unsigned tick = (unsigned)frame;
    unsigned keep = blend ? ~0u : ~JOBJ_USE_QUATERNION;
    MslCursor* c = msl_cursor(r);
    if (first) {
        MslFighterPose* pose = active_pose();
        unsigned base = r - pose->joints;
        MslPoseTopology* t = msl_topology(pose);
#ifdef __AVX512F__
        if (blend)
            c->width = 0;
#endif
        for (unsigned i = 0; i < r->tree_count; i++) {
            HSD_JObj* j = r->joint + i;
            if (i < c->width) {
                if (j->msl_local)
                    msl_pose_resolve(j);
                continue;
            }
            unsigned mask = s[i].fields >> 6;
            if (msl_held(c, i) || blend ||
                (t[pose_joint(j) - pose->joints].parent & 0x8000) ||
                (mask && mask != 7)) {
                c->selected[c->count++] = i;
            } else {
                j->flags = (j->flags & keep) | JOBJ_MTX_DIRTY;
                if (j->msl_local)
                    msl_pose_resolve(j);
                j->msl_local = msl_deferred_sample(base, i);
            }
        }
    }
    unsigned row = tick * c->stride;
#ifdef __AVX512F__
    msl_sample_rig(r->joint, s, c->width, p->values, row);
#endif
    for (unsigned i = 0; i < c->count; i++) {
        unsigned k = c->selected[i];
        const MslBodySlot* op = s + k;
        HSD_JObj* j = r->joint + k;
        j->flags = (j->flags & keep) | JOBJ_MTX_DIRTY;
        unsigned mask = msl_held(c, k) ? 0 : op->fields >> 6;
        if (mask) {
            unsigned off = op->offset;
            unsigned sample = (off & 0x7fffffffu) + (off >> 31 ? 0 : row);
            if (mask == 7) {
                j->msl_local = sample + 1;
            } else {
                if ((mask & 7) == 7)
                    j->msl_local = 0;
                else if ((mask & 7) && j->msl_local)
                    msl_pose_resolve(j);
                const float* source = p->values + sample;
#ifdef __AVX512F__
                __m512 v = _mm512_maskz_expandloadu_ps(mask, source);
                _mm512_mask_storeu_ps(&j->rotate.x, mask, v);
#else
                while (mask) {
                    unsigned field = __builtin_ctz(mask);
                    memcpy((char*)&j->rotate + field * sizeof(float), source++,
                           4);
                    mask &= mask - 1;
                }
#endif
            }
        }
        if (target && k && msl_fighter_part_can_animate(target, j->msl_part))
            msl_body_copy(j, target->parts[j->msl_part].joint);
    }
    r->flags = flags;
    r->curr_frame = frame;
    r->last_table_frame = tick;
    if (flags & AOBJ_NO_ANIM)
        msl_core_aobj_context()->ended_count = c->active;
    else
        msl_core_aobj_context()->active_count = c->active;
    HSD_AObjInvokeCallBacks();
    return true;
}

bool msl_body_project(Fighter* fp, HSD_JObj* root)
{
    MslFighterPoseJoint* r = pose_joint(root);
    return r && r->msl_span == MSL_MOTION_BODY && msl_body_step(r, true, fp);
}

bool msl_body_blend(Fighter* fp, HSD_JObj* root, float t, float inverse)
{
    MslFighterPoseJoint* r = pose_joint(root);
    if (!r || r->msl_span != MSL_MOTION_BODY)
        return false;
    HSD_JObj* source[FIGHTER_PARTS_ALLOC_COUNT];
    HSD_JObj* target[FIGHTER_PARTS_ALLOC_COUNT];
    unsigned count = 0;
    for (unsigned i = 1; i < r->tree_count; i++) {
        unsigned part = r[i].joint->msl_part;
        FighterBone* b = &fp->parts[part];
        if (!msl_fighter_part_can_animate(fp, part))
            continue;
        HSD_JObj* src = r[i].joint;
        HSD_JObj* dst = b->joint;
        if (inverse && !b->flags_b4) {
            source[count] = src;
            target[count++] = dst;
        } else {
            msl_body_copy(src, dst);
        }
    }
    if (count)
        msl_lb_blend_jobj_batch(source, target, count, t, inverse);
    return true;
}

// Collapse the same-kind ftAnim_8006EBE8 attach, request and rate walks.
// The caller has already detached the old body and applied the costume SRT.
void msl_pose_begin(Fighter* fp, float start, float rate, bool loop)
{
    FigaTree* tree = fp->x590;
    unsigned id = find_program(tree);
    const MslFighterPosePrograms* p = active_programs();
    HSD_ASSERT(767, id < p->program_count);
    const MslFighterPoseProgram* a = p->programs + id;
    unsigned parts = Fighter_AnimSourceParts(fp), i = 0;
    uint32_t flags = (tree->flags & (AOBJ_LOOP | AOBJ_NO_UPDATE)) |
                     AOBJ_FIRST_PLAY | (loop ? AOBJ_LOOP : 0);
    for (unsigned lane = 0; lane < a->node_count; lane++, i++) {
        while (i < FIGHTER_PARTS_ALLOC_COUNT && !fp->parts[i].flags_b1)
            i++;
        while (i < FIGHTER_PARTS_ALLOC_COUNT && fp->parts[i].flags_b2) {
            u32 f = ftParts_8007506C(fp->kind, i);
            if (!f || (f & parts))
                break;
            i++;
        }
        HSD_ASSERT(767, i < FIGHTER_PARTS_ALLOC_COUNT);
        uint32_t ix = a->node_start + lane;
        if (!p->nodes[ix].track_count)
            continue;
        HSD_JObj* joint = fp->parts[i].joint;
        MslFighterPoseJoint* n = pose_joint(joint);
        if (!n || n->part_anim_flags)
            continue;
        if (is_attached(n) || n->path || n->msl_span)
            release_joint(n);
        n->program_is_figa = 1;
        n->program_node_index = ix;
        n->curr_frame = start;
        n->end_frame = tree->frames;
        n->framerate = rate;
        n->flags = flags;
        if (tree->type & 1) {
            if (!(joint->flags & JOBJ_CLASSICAL_SCALE))
                HSD_JObjSetFlags(joint, JOBJ_CLASSICAL_SCALE);
        } else
            HSD_JObjClearFlags(joint, JOBJ_CLASSICAL_SCALE);
    }
}
#endif
static void init_desc_track(MslFighterPoseTrack* destination,
                            const HSD_FObjDesc* source)
{
#ifdef MSL_NATIVE_POSE
    destination->msl_curve = 0;
#endif
    destination->startframe = source->startframe;
    destination->obj_type = source->type;
    destination->frac_value = source->frac_value;
    destination->frac_slope = source->frac_slope;
    destination->ad_head = source->ad;
    destination->length = source->length;
}

void msl_fighter_pose_attach_anim_joint(HSD_JObj* joint,
                                        HSD_AnimJoint* anim_joint)
{
    MslFighterPoseJoint* node = pose_joint(joint);
    HSD_AObjDesc* desc;
    HSD_FObjDesc* source;
    MslFighterPoseTrack* destination;
    uint16_t count = 0;
    if (node == NULL || anim_joint == NULL) {
        return;
    }
    desc = anim_joint->aobjdesc;
    release_joint(node);
    for (source = desc->fobjdesc; source != NULL; source = source->next) {
        ++count;
    }
    destination = allocate_tracks(node, count);
    for (source = desc->fobjdesc; source != NULL; source = source->next) {
        if (source->type == TYPE_JOBJ) {
            init_desc_track(destination++, source);
            break;
        }
    }
    for (source = desc->fobjdesc; source != NULL; source = source->next) {
        if (source->type == TYPE_JOBJ) {
            continue;
        }
        init_desc_track(destination++, source);
    }
    node->flags = AOBJ_NO_ANIM | (desc->flags & (AOBJ_LOOP | AOBJ_NO_UPDATE));
    node->end_frame = desc->end_frame;
    if (desc->obj_id != 0) {
        HSD_Obj* object = HSD_IDGetDataFromTable(0, desc->obj_id, 0);
        if (object != NULL) {
            ref_INC(object);
        } else {
            // Hosted obj_id carries the source-width HSD identity token for
            // this immutable native DAT joint.
            object = (HSD_Obj*) HSD_JObjLoadJoint(
                msl_hsd_native_dat_pointer_from_id(desc->obj_id));
        }
        node->path = (HSD_JObj*) object;
#ifdef MSL_NATIVE_POSE
        if (node->path)
            msl_reindex(active_pose());
#endif
    }
    HSD_RObjAddAnimAll(joint->robj, anim_joint->robj_anim);
    if (anim_joint->flags & 1) {
        HSD_JObjSetFlags(joint, JOBJ_CLASSICAL_SCALE);
    } else {
        HSD_JObjClearFlags(joint, JOBJ_CLASSICAL_SCALE);
    }
}

static void request_track(MslFighterPoseTrack* track, float frame)
{
    track->ad = track->ad_head;
    track->time = (float) track->startframe + frame;
    track->op = 0;
    track->op_intrp = 0;
    track->flags &= (uint8_t) ~0x40;
    track->nb_pack = 0;
    track->fterm = 0;
    track->p0 = 0.0F;
    track->p1 = 0.0F;
    track->d0 = 0.0F;
    track->d1 = 0.0F;
    track->flags = (track->flags & 0xF0) | FOBJ_LOAD_DATA0;
}

void msl_fighter_pose_request_joint(HSD_JObj* joint, float frame)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* node = pose_joint(joint);
    uint16_t i;
    if (node == NULL || !is_attached(node)) {
        return;
    }
    msl_cancel(node);
    node->curr_frame = frame;
    node->flags = (node->flags & ~AOBJ_NO_ANIM) | AOBJ_FIRST_PLAY;
    node->decoder_synced = !is_figa(node) || node->track_count != 0;
    node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
    for (i = 0; i < node->track_count; ++i) {
        request_track(&pose->tracks[node->track_start + i], frame);
    }
}

void msl_fighter_pose_request_tree(HSD_JObj* root, float frame)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    if (root_node == NULL) {
        return;
    }
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        if (is_attached(&pose->joints[i])) {
            msl_fighter_pose_request_joint(pose->joints[i].joint, frame);
        }
    }
}

void msl_fighter_pose_set_tree_flags(HSD_JObj* root, uint32_t flags)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    msl_cancel(root_node);
    if (root_node == NULL) {
        return;
    }
    flags &= AOBJ_LOOP | AOBJ_NO_UPDATE;
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        if (is_attached(&pose->joints[i])) {
            pose->joints[i].flags |= flags;
        }
    }
}

void msl_fighter_pose_set_tree_rate(HSD_JObj* root, float rate)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
#ifdef MSL_NATIVE_POSE
    if (root_node && root_node->msl_span == MSL_IDLE_BODY)
        return;
    if (root_node && root_node->msl_span == MSL_MOTION_BODY) {
        if (rate == root_node->framerate)
            return;
        const MslFighterPosePrograms* p = active_programs();
        const MslFighterPoseProgram* a =
            p->programs + p->nodes[root_node->program_node_index].program_index;
        if (rate != 1 && msl_can_stream(a, rate) &&
            msl_cursor(root_node)->playback != MSL_PLAY_SEEK) {
            root_node->framerate = rate;
            return;
        }
    }
    bool compiled = root_node && root_node->msl_span > 0;
#endif
    msl_cancel(root_node);
    if (root_node == NULL) {
        return;
    }
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        if (is_attached(&pose->joints[i])) {
            pose->joints[i].framerate = rate;
        }
    }
#ifdef MSL_NATIVE_POSE
    if (compiled && rate != 1)
        msl_pose_compile_body(root);
#endif
}

static float parse_float(uint8_t** position, uint8_t fraction)
{
    union {
        float f;
        uint32_t u;
    } value;
    float numerator;
    if (fraction == HSD_A_FRAC_FLOAT) {
        value.u = (uint32_t) (*position)[0] |
                  (uint32_t) (*position)[1] << 8 |
                  (uint32_t) (*position)[2] << 16 |
                  (uint32_t) (*position)[3] << 24;
        *position += 4;
        return value.f;
    }
    switch (fraction & 0xE0) {
    case HSD_A_FRAC_S8:
        numerator = (int8_t) (*position)[0];
        *position += 1;
        break;
    case HSD_A_FRAC_U8:
        numerator = (*position)[0];
        *position += 1;
        break;
    case HSD_A_FRAC_S16:
        numerator = ((int8_t) (*position)[1] << 8) | (*position)[0];
        *position += 2;
        break;
    case HSD_A_FRAC_U16:
        numerator = ((*position)[1] << 8) | (*position)[0];
        *position += 2;
        break;
    default:
        return 0.0F;
    }
    value.u = (uint32_t) (127 - (fraction & 0x1F)) << 23;
    return numerator * value.f;
}

static uint32_t parse_pack_info(uint8_t** position)
{
    uint8_t value = *(*position)++;
    uint32_t count = ((value >> 4) & 7) + 1;
    int shift = 3;
    if (!(value & 0x80)) {
        return count;
    }
    do {
        value = *(*position)++;
        count += (value & 0x7F) << shift;
        shift += 7;
    } while (value & 0x80);
    return count;
}

static int parse_wait(uint8_t** position)
{
    uint8_t value;
    int wait = 0;
    int shift = 0;
    do {
        value = *(*position)++;
        wait |= (value & 0x7F) << shift;
        shift += 7;
    } while (value & 0x80);
    return wait;
}

static uint32_t track_state(const MslFighterPoseTrack* track)
{
    return track->flags & 0xF;
}

static uint32_t set_track_state(MslFighterPoseTrack* track, uint32_t state)
{
    track->flags = (uint8_t) ((track->flags & 0xF0) | (state & 0xF));
    return state;
}

static void launch_key(MslFighterPoseTrack* track)
{
    if (track->flags & 0x40) {
        track->op_intrp = track->op;
        track->flags &= (uint8_t) ~0x40;
        track->flags |= 0x80;
        track->p0 = track->p1;
    }
}

static uint32_t load_wait(MslFighterPoseTrack* track)
{
    if ((uint32_t) (track->ad - track->ad_head) >= track->length) {
        return 6;
    }
    track->fterm = (uint16_t) parse_wait(&track->ad);
    track->flags |= 0x20;
    return set_track_state(track, FOBJ_LOAD_DATA);
}

static uint32_t load_data(MslFighterPoseTrack* track)
{
    uint32_t state = track_state(track);
    if ((uint32_t) (track->ad - track->ad_head) >= track->length) {
        return 6;
    }
    track->op_intrp = track->op;
    if (track->nb_pack == 0) {
        track->op = *track->ad & 0xF;
        track->nb_pack = (uint16_t) parse_pack_info(&track->ad);
    }
    --track->nb_pack;
    switch (track->op) {
    case HSD_A_OP_CON:
    case HSD_A_OP_LIN:
        track->p0 = track->p1;
        track->p1 = parse_float(&track->ad, track->frac_value);
        if (track->op_intrp != HSD_A_OP_SLP) {
            track->d0 = track->d1;
            track->d1 = 0.0F;
        }
        break;
    case HSD_A_OP_SPL0:
        track->p0 = track->p1;
        track->d0 = track->d1;
        track->p1 = parse_float(&track->ad, track->frac_value);
        track->d1 = 0.0F;
        break;
    case HSD_A_OP_SPL:
        track->p0 = track->p1;
        track->p1 = parse_float(&track->ad, track->frac_value);
        track->d0 = track->d1;
        track->d1 = parse_float(&track->ad, track->frac_slope);
        break;
    case HSD_A_OP_SLP:
        track->d0 = track->d1;
        track->d1 = parse_float(&track->ad, track->frac_slope);
        return track_state(track);
    case HSD_A_OP_KEY:
        launch_key(track);
        track->p1 = parse_float(&track->ad, track->frac_value);
        track->flags |= 0x40;
        break;
    default:
        return 0;
    }
    return set_track_state(track,
                           state == FOBJ_LOAD_DATA0 ? FOBJ_LOAD_WAIT : 4);
}

static void publish_value_type(MslFighterPoseJoint* node, uint8_t obj_type,
                               float value)
{
    HSD_ObjData data;
    HSD_JObj* joint = node->joint;
    data.fv = value;
    switch (obj_type) {
    case HSD_A_J_ROTX:
#ifndef MSL_CORE_NATIVE
        if (joint->flags & JOBJ_JOINT1) {
            HSD_RObj* robj =
                HSD_RObjGetByType(joint->robj, REFTYPE_IKHINT, 0);
            if (robj != NULL) {
                robj->u.ik_hint.rotate_x = value;
            }
        }
#endif
        msl_rotation_owner(joint)->rotate.x = value;
        break;
    case HSD_A_J_ROTY:
        msl_rotation_owner(joint)->rotate.y = value;
        break;
    case HSD_A_J_ROTZ:
        msl_rotation_owner(joint)->rotate.z = value;
        break;
    case HSD_A_J_TRAX:
        joint->translate.x = value;
        break;
    case HSD_A_J_TRAY:
        joint->translate.y = value;
        break;
    case HSD_A_J_TRAZ:
        joint->translate.z = value;
        break;
    case HSD_A_J_SCAX:
        if (fabsf_bitwise(value) < 1e-3F) {
            value = 1e-3F;
        }
        joint->scale.x = value;
        break;
    case HSD_A_J_SCAY:
        if (fabsf_bitwise(value) < 1e-3F) {
            value = 1e-3F;
        }
        joint->scale.y = value;
        break;
    case HSD_A_J_SCAZ:
        if (fabsf_bitwise(value) < 1e-3F) {
            value = 1e-3F;
        }
        joint->scale.z = value;
        break;
    default:
        HSD_JObjUpdateAnimValue(joint, obj_type, &data, node->path);
        return;
    }
#ifdef MSL_CORE_NATIVE
    joint->flags |= JOBJ_MTX_DIRTY;
#else
    if (!(joint->flags & JOBJ_MTX_INDEP_SRT)) {
        joint->flags |= JOBJ_MTX_DIRTY;
    }
#endif
}

static void publish_value(MslFighterPoseJoint* node,
                          MslFighterPoseTrack* track, float value)
{
    publish_value_type(node, track->obj_type, value);
}

static bool evaluate_track_value(MslFighterPoseTrack* track, float* value)
{
    switch (track->op_intrp) {
    case HSD_A_OP_KEY:
        if (!(track->flags & 0x80)) {
            return false;
        }
        *value = track->p0;
        track->flags &= (uint8_t) ~0x80;
        break;
    case HSD_A_OP_CON:
        *value = track->time >= track->fterm ? track->p1 : track->p0;
        break;
    case HSD_A_OP_LIN:
        if (track->flags & 0x20) {
            track->flags &= (uint8_t) ~0x20;
            if (track->fterm != 0) {
                track->d0 = (track->p1 - track->p0) / track->fterm;
            } else {
                track->d0 = 0.0F;
                track->p0 = track->p1;
            }
        }
        *value = __fmadds(track->d0, track->time, track->p0);
        break;
    case HSD_A_OP_SPL0:
    case HSD_A_OP_SPL:
    case HSD_A_OP_SLP:
        *value = track->fterm != 0
                     ? splGetHelmite(1.0 / track->fterm, track->time,
                                     track->p0, track->p1, track->d0,
                                     track->d1)
                     : track->p1;
        break;
    default:
        return false;
    }
    return true;
}

static bool update_track(MslFighterPoseJoint* node,
                         MslFighterPoseTrack* track, float* sampled_value)
{
    float value;
    if (!evaluate_track_value(track, &value)) {
        return false;
    }
    if (sampled_value != NULL) {
        *sampled_value = value;
    }
    if (node != NULL) {
        publish_value(node, track, value);
    }
    return true;
}

#ifdef MSL_NATIVE_POSE
// Fractional playback retains the source wait subtraction and interpolation
// order. Decode immutable runs once at preload. Unsupported operations
// (including event keys) retain the FObj state machine.
static unsigned msl_compile_curve(const FigaTrack* src, MslCurve* out)
{
    MslFighterPoseTrack t = {0};
    init_track(&t, src);
    request_track(&t, 0);
    unsigned n = 0;
    uint32_t st = FOBJ_LOAD_DATA0;
    while (1) {
        if (st == FOBJ_LOAD_DATA0 || st == FOBJ_LOAD_DATA) {
            st = load_data(&t);
            if (t.op == HSD_A_OP_KEY)
                return 0;
            continue;
        }
        if (st == FOBJ_LOAD_WAIT) {
            st = load_wait(&t);
            continue;
        }
        if (st != 4 && st != 6)
            return 0;
        MslCurve v = {t.p0, t.p1, t.d0, t.d1, t.fterm, t.op_intrp, st == 6};
        switch (t.op_intrp) {
        case HSD_A_OP_CON:
            break;
        case HSD_A_OP_LIN:
            if (t.fterm)
                v.d0 = (t.p1 - t.p0) / t.fterm;
            else {
                v.d0 = 0;
                v.p0 = t.p1;
            }
            break;
        case HSD_A_OP_SPL0:
        case HSD_A_OP_SPL:
        case HSD_A_OP_SLP:

            break;
        default:
            return 0;
        }
        if (n >= 65534)
            return 0;
        if (out)
            out[n] = v;
        n++;
        if (st == 6)
            return n;
        st = set_track_state(&t, FOBJ_LOAD_WAIT);
    }
}
static int msl_add_curves(MslFighterPosePrograms* pg)
{
    if (!pg->track_node_count)
        return 0;
    size_t total = 0;
    // First size all runs, then intern identical tracks by exact bytes.
    // A one-based offset leaves zero for the ordinary decoder.
    size_t capacity = 2;
    while (capacity < (size_t)pg->track_node_count * 2)
        capacity *= 2;
    uint32_t* slots = calloc(capacity, sizeof(*slots));
    if (!slots)
        return -1;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t* offsets = pg->curve_offsets;
        MslCurve* data = pg->curves;
        size_t pos = 0;
        for (unsigned i = 0; i < pg->program_count; i++) {
            MslFighterPoseProgram* p = pg->programs + i;
            for (unsigned j = 0; j < p->node_count; j++) {
                MslFighterPoseProgramNode* node = pg->nodes + p->node_start + j;
                if (!node->sample_count)
                    continue;
                for (unsigned k = 0; k < node->track_count; k++) {
                    unsigned ix = node->track_start + k;
                    unsigned start = pos;
                    unsigned count =
                        msl_compile_curve(&p->tree->tracks[ix], NULL);
                    if (count && pass) {
                        offsets[p->track_map_start + ix] = start + 1;
                        msl_compile_curve(&p->tree->tracks[ix], data + pos);
                        unsigned hash = 0x9e3779b9U;
                        for (size_t u = 0; u < count * sizeof(MslCurve); u++)
                            hash = (hash ^ ((unsigned char*)(data + pos))[u]) *
                                   0x85ebca6bU;
                        unsigned slot = (hash ^ (hash >> 16)) & (capacity - 1);
                        while (slots[slot]) {
                            unsigned before = slots[slot] - 1;
                            if (count <= pos - before &&
                                !memcmp(data + before, data + pos,
                                        count * sizeof(*data))) {
                                offsets[p->track_map_start + ix] = before + 1;
                                count = 0;
                                break;
                            }
                            slot = (slot + 1) & (capacity - 1);
                        }
                        if (count)
                            slots[slot] = start + 1;
                    }
                    pos += count;
                }
            }
        }
        if (!pass) {
            total = pos;
            if (total > UINT32_MAX) {
                free(slots);
                return -1;
            }
            pg->curve_offsets = calloc(pg->track_node_count, sizeof(uint32_t));
            pg->curves = malloc((total ? total : 1) * sizeof(MslCurve));
            if (!pg->curve_offsets || !pg->curves) {
                free(slots);
                return -1;
            }
        } else {
            pg->curve_count = pos;
            if (!pos)
                break;
            MslCurve* compact = realloc(pg->curves, pos * sizeof(MslCurve));
            if (compact)
                pg->curves = compact;
        }
    }
    free(slots);
    return 0;
}
// Use the joint's command slot as the independent curve cursor while its
// three Euler channels are running outside a body. Each channel can cross
// a key at a different tick. Preserve local time, including the exact
// subtraction order at the last key.
typedef struct MslCurveCursor {
    float t[3];
    u8 ix[3];
} MslCurveCursor;
_Static_assert(sizeof(MslCurveCursor) == sizeof(MslPoseCommand), "slot");

static int msl_compile_euler(MslFighterPosePrograms* pg)
{
    size_t bytes = (size_t)pg->node_count * sizeof(*pg->euler);
    if (!bytes)
        return 0;
    pg->euler = aligned_alloc(4096, (bytes + 4095) & ~(size_t)4095);
    if (!pg->euler)
        return -1;
    memset(pg->euler, 0, bytes);
    for (unsigned i = 0; i < pg->node_count; i++) {
        const MslFighterPoseProgramNode* n = pg->nodes + i;
        if (n->field_mask != 7 || !n->sample_count || n->track_count != 3)
            continue;
        const MslFighterPoseProgram* p = pg->programs + n->program_index;
        MslEulerRun e = {0};
        unsigned j;
        for (j = 0; j < 3; j++) {
            unsigned t = n->track_start + j;
            const FigaTrack* a = p->tree->tracks + t;
            unsigned k = a->obj_type - 1;
            unsigned curve = pg->curve_offsets[p->track_map_start + t];
            if (k >= 3 || !curve || e.curve[k] || a->startframe < -128 ||
                a->startframe > 127)
                break;
            int z = 0;
            while (!pg->curves[curve - 1 + z].last)
                z++;
            if (z > 255)
                break;
            e.start[k] = a->startframe;
            e.curve[k] = curve;
        }
        if (j == 3)
            pg->euler[i] = e;
    }
    return 0;
}

static inline const MslCurve* msl_find_key(const MslCurve* run, float* local,
                                           u8* key)
{
    float t = *local, terminal = 0;
    const MslCurve* v = run + *key;
    if (!v->last && t >= v->length) {
        do {
            terminal = v->length;
            t -= terminal;
            ++v;
        } while (!v->last && t >= v->length);
        *key = v - run;
        if (v->last)
            t += terminal;
    }
    *local = t;
    return v;
}

static inline float msl_interpolate(const MslCurve* v, float t)
{
    if (v->op == HSD_A_OP_CON)
        return t >= v->length ? v->p1 : v->p0;
    if (v->op == HSD_A_OP_LIN)
        return __fmadds(v->d0, t, v->p0);
    return v->length
               ? splGetHelmite(1.0 / v->length, t, v->p0, v->p1, v->d0, v->d1)
               : v->p1;
}
static inline bool msl_advance_euler(MslFighterPose* pose,
                                     MslFighterPoseJoint* n, float rate,
                                     bool publish)
{
    if (!is_figa(n) || n->track_count)
        return false;
    const MslFighterPosePrograms* pg = active_programs();
    if (!pg->euler)
        return false;
    const MslEulerRun* e = pg->euler + n->program_node_index;
    if (!e->curve[0])
        return false;
    MslCurveCursor* c = (void*)(pose->msl_stream + (n - pose->joints));
    if (!n->decoder_synced) {
        bool from_table =
            n->last_table_frame != MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
        float frame = from_table ? (float)n->last_table_frame : n->curr_frame;
        for (int k = 0; k < 3; k++) {
            c->ix[k] = 0;
            c->t[k] = frame + (float)e->start[k];
            if (from_table && c->t[k] >= 0)
                msl_find_key(pg->curves + e->curve[k] - 1, c->t + k, c->ix + k);
        }
        if (!from_table)
            rate = 0;
        n->decoder_synced = 1;
        n->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
    }
    HSD_JObj* j = n->joint;
    bool wrote = false;
    for (unsigned k = 0; k < 3; k++) {
        c->t[k] += rate;
        if (c->t[k] < 0)
            continue;
        const MslCurve* v =
            msl_find_key(pg->curves + e->curve[k] - 1, c->t + k, c->ix + k);
        if (publish) {
            if (!wrote && j->msl_local)
                msl_pose_resolve(j);
            float value = msl_interpolate(v, c->t[k]);
            memcpy((char*)&j->rotate + 4 * k, &value, 4);
            wrote = true;
        }
    }
    if (wrote)
        j->flags |= JOBJ_MTX_DIRTY;
    return true;
}

static inline bool
msl_advance_curve(MslFighterPoseJoint* n, MslFighterPoseTrack* t, bool publish)
{
    const MslFighterPosePrograms* pg = active_programs();
    const MslCurve* v = pg->curves + (t->msl_curve - 1) + t->nb_pack;
    float time = t->time;
    float terminal = 0;
    while (!v->last && time >= v->length) {
        terminal = v->length;
        time -= terminal;
        t->nb_pack++;
        v++;
    }
    // FOBJ end-of-data adds back the final wait on transition.
    if (v->last)
        time += terminal;
    t->time = time;
    if (!publish)
        return false;
    float value;
    switch (v->op) {
    case HSD_A_OP_CON:
        value = time >= v->length ? v->p1 : v->p0;
        break;
    case HSD_A_OP_LIN:
        value = __fmadds(v->d0, time, v->p0);
        break;
    default:
        value = v->length ? splGetHelmite(1.0 / v->length, time, v->p0, v->p1,
                                          v->d0, v->d1)
                          : v->p1;
        break;
    }
    HSD_JObj* j = n->joint;
    unsigned type = t->obj_type;
    if (type <= HSD_A_J_ROTZ) {
        if (j->msl_local)
            msl_pose_resolve(j);
    } else if (type >= HSD_A_J_SCAX && fabsf_bitwise(value) < 1e-3f)
        value = 1e-3f;
    unsigned ix = type <= HSD_A_J_ROTZ   ? type - 1
                  : type <= HSD_A_J_TRAZ ? type + 2
                                         : type - 4;
    memcpy((char*)j + offsetof(HSD_JObj, rotate) + 4 * ix, &value, 4);
    j->flags |= JOBJ_MTX_DIRTY;
    return true;
}

#endif
static bool interpret_track(MslFighterPoseJoint* node,
                            MslFighterPoseTrack* track, float rate,
                            bool publish, float* sampled_value)
{
    float terminal = 0.0F;
    uint32_t state = track_state(track);
    bool sampled = false;
    if (state == 0 || (track->time += rate, track->time < 0.0F)) {
        return false;
    }
#ifdef MSL_NATIVE_POSE
    if (track->msl_curve)
        return msl_advance_curve(node, track, publish);
#endif
    for (;;) {
        switch (state) {
        case 6:
            track->time += terminal;
            launch_key(track);
            if (publish) {
                sampled |= update_track(node, track, sampled_value);
            }
            return sampled;
        case FOBJ_LOAD_DATA0:
        case FOBJ_LOAD_DATA:
            state = load_data(track);
            break;
        case FOBJ_LOAD_WAIT:
            if ((track->flags & 0x80) && publish) {
                sampled |= update_track(node, track, sampled_value);
            }
            state = load_wait(track);
            break;
        case 4:
            if (track->fterm <= track->time) {
                state = FOBJ_LOAD_WAIT;
                terminal = track->fterm;
                track->time -= track->fterm;
                set_track_state(track, state);
                break;
            }
            if (publish) {
                sampled |= update_track(node, track, sampled_value);
            }
            set_track_state(track, 5);
            return sampled;
        case 5:
            state = 4;
            set_track_state(track, state);
            break;
        default:
            return sampled;
        }
    }
}

#ifdef MSL_CORE_NATIVE
typedef struct MslFigaCollect {
    FigaTree** trees;
    uint32_t count;
    uint32_t capacity;
} MslFigaCollect;

static void count_figa(FigaTree* tree, void* context)
{
    MslFigaCollect* collect = context;
    (void) tree;
    ++collect->count;
}

static void collect_figa(FigaTree* tree, void* context)
{
    MslFigaCollect* collect = context;
    HSD_ASSERT(439, collect->count < collect->capacity);
    collect->trees[collect->count++] = tree;
}

static int compare_figa_pointer(const void* lhs, const void* rhs)
{
    uintptr_t a = (uintptr_t) *(FigaTree* const*) lhs;
    uintptr_t b = (uintptr_t) *(FigaTree* const*) rhs;
    return a < b ? -1 : a > b;
}

static uint32_t figa_node_count(const FigaTree* tree)
{
    const s8* node = tree->nodes;
    uint32_t count = 0;
    while (*node != -1) {
        HSD_ASSERT(450, *node >= 0);
        ++count;
        ++node;
    }
    return count;
}

static uint32_t figa_track_count(const FigaTree* tree)
{
    const s8* node = tree->nodes;
    uint32_t count = 0;
    while (*node != -1) {
        HSD_ASSERT(451, *node >= 0);
        count += (uint8_t) *node++;
    }
    return count;
}

static bool direct_srt_type(uint8_t type)
{
    return type >= HSD_A_J_ROTX && type <= HSD_A_J_SCAZ &&
           type != HSD_A_J_PATH;
}

// Word offsets from HSD_JObj::rotate; used only while compiling source tracks.
static unsigned msl_srt_field(uint8_t type)
{
    return type <= HSD_A_J_ROTZ ? type - HSD_A_J_ROTX
           : type <= HSD_A_J_TRAZ ? type + 2 : type - 4;
}

_Static_assert(offsetof(HSD_JObj, scale) ==
                   offsetof(HSD_JObj, rotate) + 4 * sizeof(float) &&
               offsetof(HSD_JObj, translate) ==
                   offsetof(HSD_JObj, rotate) + 7 * sizeof(float),
               "sample fields follow canonical JObj SRT storage");

static uint32_t mask_count(uint16_t mask)
{
    return (uint32_t) __builtin_popcount((unsigned int) mask);
}

static bool program_node_is_constant(const MslFighterPosePrograms* programs,
                                     const MslFighterPoseProgram* program,
                                     const MslFighterPoseProgramNode* node)
{
    const float* first =
        &programs->values[program->value_start + node->frame_value_offset];
    uint16_t sample;

    for (sample = 1; sample < program->sample_count; ++sample) {
        const float* values =
            &programs->values[program->value_start +
                              sample * program->frame_value_count +
                              node->frame_value_offset];
        if (memcmp(first, values,
                   (size_t) node->value_count * sizeof(*values)) != 0)
        {
            return false;
        }
    }
    return true;
}

static int compact_program_values(MslFighterPosePrograms* programs)
{
    uint32_t* frame_counts;
    uint32_t* constant_counts;
    uint64_t value_count = 0;
    uint64_t constant_value_count = 0;
    uint64_t constant_value_start;
    float* values;
    uint32_t i;

    frame_counts = calloc(programs->program_count, sizeof(*frame_counts));
    constant_counts =
        calloc(programs->program_count, sizeof(*constant_counts));
    if (frame_counts == NULL || constant_counts == NULL) {
        free(frame_counts);
        free(constant_counts);
        return -1;
    }

    for (i = 0; i < programs->program_count; ++i) {
        MslFighterPoseProgram* program = &programs->programs[i];
        uint16_t node_index;

        for (node_index = 0; node_index < program->node_count; ++node_index) {
            MslFighterPoseProgramNode* node =
                &programs->nodes[program->node_start + node_index];
            if (node->sample_stride == 0) {
                node->value_count = 0;
                continue;
            }
            if (program_node_is_constant(programs, program, node)) {
                node->sample_stride = 0;
                constant_counts[i] += node->value_count;
            } else {
                frame_counts[i] += node->value_count;
            }
        }
        value_count +=
            (uint64_t) frame_counts[i] * program->sample_count;
        constant_value_count += constant_counts[i];
    }
    HSD_ASSERT(507, value_count + constant_value_count < (UINT32_C(1) << 31));
    HSD_ASSERT(508, constant_value_count <= UINT32_MAX);

    constant_value_start = value_count;
    values = malloc((size_t) (value_count + constant_value_count + 16) *
                    sizeof(*values));
    if (values == NULL) {
        free(values);
        free(frame_counts);
        free(constant_counts);
        return -1;
    }

    memset(values + value_count + constant_value_count, 0,
           16 * sizeof(*values));
    value_count = 0;
    constant_value_count = 0;
    for (i = 0; i < programs->program_count; ++i) {
        MslFighterPoseProgram* program = &programs->programs[i];
        uint32_t source_value_start = program->value_start;
        uint32_t source_frame_value_count = program->frame_value_count;
        uint32_t frame_offset = 0;
        uint32_t constant_offset = 0;
        uint16_t node_index;

        program->value_start = (uint32_t) value_count;
        for (node_index = 0; node_index < program->node_count; ++node_index) {
            MslFighterPoseProgramNode* node =
                &programs->nodes[program->node_start + node_index];
            uint32_t source_offset = node->frame_value_offset;
            if (node->value_count == 0) {
                // A node without compiled values has no valid sampled frame.
                node->sample_count = 0;
                continue;
            }
            if (node->sample_stride == 0) {
                memcpy(&values[constant_value_start + constant_value_count +
                               constant_offset],
                       &programs->values[source_value_start + source_offset],
                       (size_t) node->value_count * sizeof(*values));
                node->frame_value_offset =
                    (uint32_t) (constant_value_start +
                                constant_value_count + constant_offset);
                constant_offset += node->value_count;
            } else {
                uint16_t sample;
                for (sample = 0; sample < program->sample_count; ++sample) {
                    memcpy(&values[value_count +
                                   sample * frame_counts[i] + frame_offset],
                           &programs->values[source_value_start +
                                             sample *
                                                 source_frame_value_count +
                                             source_offset],
                           (size_t) node->value_count * sizeof(*values));
                }
                node->frame_value_offset =
                    (uint32_t) value_count + frame_offset;
                HSD_ASSERT(509, frame_counts[i] <= UINT16_MAX);
                node->sample_stride = (uint16_t) frame_counts[i];
                frame_offset += node->value_count;
            }
        }
        HSD_ASSERT(509, frame_offset == frame_counts[i]);
        HSD_ASSERT(510, constant_offset == constant_counts[i]);
        program->frame_value_count = frame_counts[i];
        value_count +=
            (uint64_t) frame_counts[i] * program->sample_count;
        constant_value_count += constant_counts[i];
    }

    free(programs->values);
    programs->values = values;
    programs->value_count =
        (uint32_t) (value_count + constant_value_count);
    free(frame_counts);
    free(constant_counts);
    return 0;
}

#endif

#ifdef MSL_CORE_NATIVE
static bool msl_sample_node(const MslFighterPoseProgram* a,
                            const MslFighterPoseProgramNode* n, float* dst,
                            unsigned stride, unsigned count, float rate)
{
    for (unsigned i = 0; i < n->track_count; ++i) {
        const FigaTrack* source = a->tree->tracks + n->track_start + i;
        MslFighterPoseTrack track = { 0 };
        unsigned field = msl_srt_field(source->obj_type);
        unsigned slot = mask_count(n->field_mask & ((1U << field) - 1));
        init_track(&track, source);
        request_track(&track, 0.0F);
        for (unsigned k = 0; k < count; ++k) {
            float v;
            if (!interpret_track(NULL, &track, k ? rate : 0.0F, true, &v))
                return false;
            // Unit-rate values are clamped after constant-track compaction.
            if (rate != 1 && field >= 4 && field < 7 && fabsf_bitwise(v) < 1e-3f)
                v = 1e-3f;
            dst[k * stride + slot] = v;
        }
    }
    return true;
}

#ifdef MSL_NATIVE_POSE
// Restoring the decoder from curr_frame loses the rounding of each track's
// relative time across knots. Replay its additions only when a body splits.
static void msl_resume_tracks(MslFighterPoseJoint* node)
{
    MslFighterPose* pose = active_pose();
    if (!node->track_count)
        materialize_figa_tracks(node);
    for (unsigned i = 0; i < node->track_count; ++i) {
        MslFighterPoseTrack* t = pose->tracks + node->track_start + i;
        request_track(t, 0);
        interpret_track(node, t, 0, false, NULL);
        for (unsigned k = 0; k < node->last_table_frame; ++k)
            interpret_track(node, t, node->framerate, false, NULL);
    }
    node->decoder_synced = 1;
    node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
}

// Record the rates supplied by ftCo_LandingFallSpecial_Enter and
// ftCo_LandingAir_EnterWithMsidLag. Scaled attributes or other callers
// can supply different rates. Only an exact match uses a compiled sample.
static void msl_add_landing(MslFighterPosePrograms* p, uint16_t token,
                            float lag)
{
    if (!token || token > p->program_count ||
        !(lag >= 1 && lag < MSL_FIGHTER_POSE_TABLE_FRAME_NONE))
        return;
    MslFighterPoseProgram* a = p->programs + token - 1;
    if (!a->track_count || a->track_count > UINT16_MAX)
        return;
    // No key callbacks or terminal KEY writes are allowed in a shared clock.
    for (unsigned t = 0; t < a->track_count; ++t)
        if (!p->curve_offsets[a->track_map_start + t])
            return;
    float rate = (a->tree->frames + 0.1F) / lag;
    if (!(rate > 0) || rate == 1)
        return;
    for (unsigned i = 0; i < ARRAY_SIZE(a->landing); ++i) {
        if (!a->landing[i].rate || a->landing[i].rate == rate) {
            a->landing[i].rate = rate;
            return;
        }
    }
}

// A rate change after a fractional seek must continue from the decoded
// track time, including the final wait adjustment, before adding the rate.
static void msl_resume_seek(MslFighterPoseJoint* n)
{
    MslFighterPose* pose = active_pose();
    materialize_figa_tracks(n);
    for (unsigned i = 0; i < n->track_count; i++) {
        MslFighterPoseTrack* t = pose->tracks + n->track_start + i;
        request_track(t, n->curr_frame);
        interpret_track(n, t, 0, false, NULL);
    }
    n->decoder_synced = 1;
}

// The command and topology arrays cover the whole roster. Each body
// owns the following section at its own first node, including on split.
static inline MslPhaseKey* msl_phase_keys(MslFighterPoseJoint* r)
{
    MslFighterPose* p = active_pose();
    return (MslPhaseKey*)(msl_topology(p) + p->joint_capacity) +
           MSL_AXES_PER_JOINT * (r - p->joints);
}
// The outgoing program index is retained even for an unkeyed root.
// Curve commands are already in source track order within each joint.
static void msl_extract_curve(MslFighterPoseJoint* r, unsigned index)
{
    const MslFighterPosePrograms* p = active_programs();
    const MslFighterPoseProgram* a =
        p->programs + p->nodes[index].program_index;
    MslPhaseKey* keys = msl_phase_keys(r);
    MslFighterPose* pose = active_pose();
    for (unsigned i = 0; i < a->axes;) {
        MslPoseAxis op = a->channels[i];
        unsigned k = op.dst / sizeof(HSD_JObj);
        MslFighterPoseJoint* n = pose_joint(r->joint + k);
        if (msl_held(msl_cursor(r), k)) {
            do {
                i++;
            } while (i < a->axes && a->channels[i].dst / sizeof(HSD_JObj) == k);
            continue;
        }
        materialize_figa_tracks(n);
        n->decoder_synced = 1;
        HSD_ASSERT(1996, n->track_count && i + n->track_count <= a->axes);
        for (unsigned j = 0; j < n->track_count; j++, i++) {
            MslFighterPoseTrack* t = pose->tracks + n->track_start + j;
            request_track(t, 0);
            HSD_ASSERT(1998, t->msl_curve == a->channels[i].offset + 1);
            t->nb_pack = keys[i].at - a->channels[i].offset;
            t->time = keys[i].t;
        }
    }
}
static inline bool msl_can_stream(const MslFighterPoseProgram* a, float rate)
{
    // Dedicated landing samples already include the exact fractional steps.
    return a->axes && a->axes <= MSL_AXES_PER_JOINT * a->msl_live && rate > 0 &&
           rate != a->landing[0].rate && rate != a->landing[1].rate;
}
static inline const MslCurve* msl_cross_key(const MslCurve* v, float* t)
{
    float last = 0;
    while (!v->last && *t >= v->length) {
        last = v->length;
        *t -= last;
        v++;
    }
    if (v->last)
        *t += last;
    return v;
}
static void msl_init_phase(MslFighterPoseJoint* r,
                           const MslFighterPoseProgram* a, bool from_table)
{
    const MslFighterPosePrograms* p = active_programs();
    MslPhaseKey* keys = msl_phase_keys(r);
    // Settle outstanding samples before moving off the integer clock.
    for (unsigned k = 0; k < r->tree_count; k++) {
        HSD_JObj* j = r->joint + k;
        if (j->msl_local)
            msl_pose_resolve(j);
    }
    for (unsigned i = 0; i < a->axes; i++) {
        const MslPoseAxis op = a->channels[i];
        float t = (float)op.origin + r->curr_frame;
        const MslCurve* v = p->curves + op.offset;
        if (from_table)
            v = msl_cross_key(v, &t);
        keys[i] = (MslPhaseKey){v - p->curves, t};
    }
    msl_cursor(r)->playback = MSL_PLAY_CURVES;
    r->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
}
static bool msl_continuous(MslFighterPoseJoint* r, bool blend, Fighter* target)
{
    const MslFighterPosePrograms* p = active_programs();
    const MslFighterPoseProgram* a =
        p->programs + p->nodes[r->program_node_index].program_index;
    float delta = (r->flags & AOBJ_FIRST_PLAY) ? 0.0f : r->framerate;
    float now = r->curr_frame + delta;
    if (!(now < r->end_frame) || (r->flags & AOBJ_NO_ANIM)) {
        msl_split_body(r);
        return false;
    }
    MslCursor* c = msl_cursor(r);
    if (c->playback != MSL_PLAY_CURVES)
        msl_init_phase(r, a, !(r->flags & AOBJ_FIRST_PLAY));
    HSD_AObjInitEndCallBack();
    MslPhaseKey* keys = msl_phase_keys(r);
    HSD_JObj* root = r->joint;
    unsigned keep = blend ? ~0u : ~JOBJ_USE_QUATERNION;
    for (unsigned i = 0; i < r->tree_count; i++) {
        HSD_JObj* j = root + i;
        if (j->msl_local)
            msl_pose_resolve(j);
        j->flags = (j->flags & keep) | JOBJ_MTX_DIRTY;
    }
    unsigned held = !!(c->held[0] | c->held[1] | c->held[2]);
    for (unsigned i = 0; i < a->axes; i++) {
        MslPoseAxis op = a->channels[i];
        if (held && msl_held(c, op.dst / sizeof(*root)))
            continue;
        float t = keys[i].t + delta;
        keys[i].t = t;
        if (t < 0)
            continue;
        const MslCurve* v = p->curves + keys[i].at;
        if (!v->last && t >= v->length) {
            v = msl_cross_key(v, &t);
            keys[i].at = v - p->curves;
            keys[i].t = t;
        }
        float value = msl_interpolate(v, t);
        unsigned field = op.dst % sizeof(*root);
        if (field >= offsetof(HSD_JObj, scale) &&
            field < offsetof(HSD_JObj, translate) &&
            fabsf_bitwise(value) < 1e-3f)
            value = 1e-3f;
        memcpy((char*)root + op.dst, &value, 4);
    }
    if (target)
        for (unsigned k = 1; k < r->tree_count; k++) {
            HSD_JObj* j = root + k;
            if (msl_fighter_part_can_animate(target, j->msl_part))
                msl_body_copy(j, target->parts[j->msl_part].joint);
        }
    r->curr_frame = now;
    r->flags &= ~(AOBJ_FIRST_PLAY | AOBJ_REWINDED);
    msl_core_aobj_context()->active_count = c->active;
    HSD_AObjInvokeCallBacks();
    return true;
}
static void msl_compile_channels(MslFighterPosePrograms* p,
                                 MslFighterPoseProgram* a)
{
    if (!a->msl_live || a->channels || !a->track_count ||
        a->track_count > UINT16_MAX)
        return;
    MslPoseAxis* axes = p->channels + a->track_map_start;
    unsigned count = 0;
    for (unsigned i = 0; i < a->msl_live; i++) {
        const MslBodySlot* op = p->motion + a->node_start + i;
        if (!op->fields)
            continue;
        const MslFighterPoseProgramNode* k =
            p->nodes + a->node_start + op->source;
        for (unsigned j = 0; j < k->track_count; j++) {
            unsigned ix = k->track_start + j;
            const FigaTrack* src = a->tree->tracks + ix;
            unsigned list = p->curve_offsets[a->track_map_start + ix];
            if (!list)
                return;
            unsigned dst = i * sizeof(HSD_JObj) + offsetof(HSD_JObj, rotate) +
                           4 * msl_srt_field(src->obj_type);
            axes[count++] = (MslPoseAxis){list - 1, dst, src->startframe};
        }
    }
    a->channels = axes;
    a->axes = count;
}

// ftCo_80091E78 seeks the second tree directly from stick direction.
// Consume one key per live channel and keep one seek position. A preexisting
// partial binding may include untouched channels, so leave that case alone.
bool msl_seek_layer(Fighter* fp, FigaTree* t, float frame)
{
    HSD_JObj* root = fp->x8AC_animSkeleton;
    MslFighterPoseJoint* r = pose_joint(root);
    if (!r || !t || fp->kind == FTKIND_KIRBY || Fighter_AnimSourceParts(fp) ||
        !(frame >= 0 && frame < t->frames) || frame == truncf(frame))
        return false;
    const MslFighterPosePrograms* p = active_programs();
    const MslFighterPoseProgram* a = p->programs + find_program(t);
    if (!a->channels || a->msl_rig_kind != fp->kind + 1 ||
        r->tree_count != a->msl_live)
        return false;
    if (root->msl_count != a->msl_live)
        return false;
    for (unsigned i = 0; i < r->tree_count; i++) {
        unsigned part = root[i].msl_part;
        if (msl_fighter_part_flag_b5(fp, part))
            return false;
        if (r->msl_span == MSL_MOTION_BODY &&
            msl_held(msl_cursor(r), i) != msl_fighter_part_flag_b0(fp, part))
            return false;
    }
    if (r->msl_span != MSL_MOTION_BODY) {
        if (!r->msl_span) {
            for (unsigned i = 0; i < r->tree_count; i++)
                if (is_attached(r + i) || r[i].path)
                    return false;
        } else if (r->msl_span != MSL_IDLE_BODY)
            return false;
        if (!msl_body_start(fp, root, t, 0, 1, false, false))
            return false;
    } else if (r->program_node_index != a->node_start ||
               r->flags & AOBJ_FIRST_PLAY)
        return false;
    MslCursor* c = msl_cursor(r);
    ftAnim_8006FB88(fp, FtPart_TransN, fp->x108_costume_joint->child);
    HSD_AObjInitEndCallBack();
    unsigned any = !!(c->held[0] | c->held[1] | c->held[2]);
    for (unsigned i = 0; i < a->axes; i++) {
        MslPoseAxis op = a->channels[i];
        unsigned k = op.dst / sizeof(*root);
        if (any && msl_held(c, k))
            continue;
        float time = (float)op.origin + frame;
        if (time < 0)
            continue;
        const MslCurve* v = p->curves + op.offset;
        v=msl_cross_key(v,&time);
        float value = msl_interpolate(v, time);
        unsigned field = op.dst % sizeof(*root);
        if (field >= offsetof(HSD_JObj, scale) &&
            field < offsetof(HSD_JObj, translate) &&
            fabsf_bitwise(value) < 1e-3f)
            value = 1e-3f;
        if (!k) {
            if (root->msl_local)
                msl_pose_resolve(root);
            root->flags |= JOBJ_MTX_DIRTY;
        }
        memcpy((char*)root + op.dst, &value, 4);
    }
    r->flags = t->flags & AOBJ_LOOP;
    r->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
    r->curr_frame = frame;
    c->playback = MSL_PLAY_SEEK;
    msl_core_aobj_context()->active_count = c->active;
    HSD_AObjInvokeCallBacks();
    return true;
}
// Binding is determined by the Figa channel rank in the source costume.
// Verify the actual ranks at activation. Non-contiguous or changed costumes
// retain individual clocks.
static int msl_compile_motion_set(MslFighterPosePrograms* p)
{
    size_t bytes = (sizeof(*p->motion) * p->node_count + 4095) & ~(size_t)4095;
    p->motion = aligned_alloc(4096, bytes);
    if (!p->motion)
        return -1;
    memset(p->motion, 0, bytes);
    size_t channel_bytes =
        (p->track_node_count * sizeof(*p->channels) + 4095) & ~(size_t)4095;
    if (channel_bytes) {
        p->channels = aligned_alloc(4096, channel_bytes);
        if (!p->channels)
            return -1;
    }
    for (unsigned kind = 0; kind < FTKIND_MAX; kind++) {
        ftData* data = gFtDataList[kind];
        if (!data || !data->x44 || !ftData_Table_Unk0[kind].data)
            continue;
        struct UnkCostumeList* c = CostumeListsForeachCharacter + kind;
        if (!c->numCostumes || !c->costume_list || !c->costume_list[0].joint)
            continue;
        uint8_t channel[256];
        unsigned count = msl_rig_map(kind, c->costume_list[0].joint, channel);
        if (!count || count > 192)
            continue;
        for (unsigned i = 0; i < ftData_Table_Unk0[kind].count; i++) {
            unsigned token = (uint16_t)data->xC[i].x14;
            if (!token || token > p->program_count)
                continue;
            MslFighterPoseProgram* a = p->programs + token - 1;
            if (a->msl_rig_kind || count > a->node_count ||
                a->node_count >= MSL_SILENT)
                continue;
            unsigned j;
            unsigned tracks = 0;
            for (j = 0; j < count; j++) {
                unsigned lane = channel[j];
                MslBodySlot* k = p->motion + a->node_start + j;
                k->fields = 0;
                k->offset = 0x80000000u;
                k->source = MSL_SILENT;
                k->requested = lane;
                if (lane >= a->node_count)
                    continue;
                const MslFighterPoseProgramNode* key =
                    p->nodes + a->node_start + lane;
                if (!key->track_count)
                    continue;
                if (key->sample_count <= a->tree->frames)
                    break;
                tracks++;
                k->source = lane;
                k->fields = key->field_mask << 6;
                k->offset = key->frame_value_offset |
                            (key->sample_stride ? 0u : 0x80000000u);
            }
            if (j == count) {
                a->msl_rig_kind = kind + 1;
                a->msl_live = count;
                a->msl_tracks = tracks;
                msl_compile_channels(p, a);
            }
        }
    }
    return 0;
}
int msl_pose_compile_landings(MslFighterPosePrograms* p)
{
    if (msl_compile_motion_set(p))
        return -1;
    for (int kind = 0; kind < FTKIND_MAX; ++kind) {
        ftData* data = gFtDataList[kind];
        if (!data || !data->x0 || !ftData_Table_Unk0[kind].data ||
            ftData_Table_Unk0[kind].count <= ftCo_SM_LandingAirLw)
            continue;
        // After msl_ft_data_bind_motion_programs the low half of x14
        // contains the one-based token. EscapeAir uses the common lag.
        // refs/melee/src/melee/ft/kinds/ftCommon/ftCo_EscapeAir.c
        msl_add_landing(p, (uint16_t) data->xC[ftCo_SM_LandingFallSpecial].x14,
                        p_ftCommonData->x344);
        ftCo_DatAttrs* attr = data->x0;
        float lags[] = { attr->landingairn_lag, attr->landingairf_lag,
                         attr->landingairb_lag, attr->landingairhi_lag,
                         attr->landingairlw_lag };
        for (unsigned i = 0; i < ARRAY_SIZE(lags); ++i) {
            uint16_t token = (uint16_t) data->xC[ftCo_SM_LandingAirN + i].x14;
            int cancel = lags[i] / p_ftCommonData->xE8;
            msl_add_landing(p, token, lags[i]);
            msl_add_landing(p, token, cancel ? cancel : 1);
        }
    }

    size_t total = p->value_count;
    for (unsigned i = 0; i < p->program_count; ++i) {
        MslFighterPoseProgram* a = p->programs + i;
        for (unsigned j = 0; j < ARRAY_SIZE(a->landing); ++j) {
            if (!a->landing[j].rate)
                continue;
            MslPoseLanding* l = &a->landing[j];
            l->start = total;
            for (float f = 0; f < a->tree->frames; f += l->rate)
                ++l->count;
            ++l->count; // The final non-looping tick publishes before stopping.
            total += l->count * a->track_count;
        }
    }
    if (total >= MSL_POSE_DEFERRED)
        return -1;
    float* values = realloc(p->values, (total + 16) * sizeof(float));
    if (!values)
        return -1;
    p->values = values;
    p->value_count = total;
    memset(values + total, 0, 16 * sizeof(float));
    for (unsigned i = 0; i < p->program_count; ++i) {
        MslFighterPoseProgram* a = p->programs + i;
        for (unsigned j = 0; j < ARRAY_SIZE(a->landing); ++j) {
            if (!a->landing[j].rate)
                continue;
            MslPoseLanding* l = &a->landing[j];
            for (unsigned k = 0; k < a->node_count; ++k) {
                const MslFighterPoseProgramNode* n = p->nodes + a->node_start + k;
                if (!n->track_count)
                    continue;
                if (!n->sample_count || n->value_count != n->track_count ||
                    !msl_sample_node(a, n, values + l->start + n->track_start,
                                     a->track_count, l->count, l->rate)) {
                    l->rate = 0;
                    break;
                }
            }
        }
    }
    return 0;
}
#endif
#endif

int msl_fighter_pose_programs_init(MslFighterPosePrograms* programs)
{
#ifdef MSL_CORE_NATIVE
    MslFigaCollect collect = { 0 };
    uint64_t value_count = 0;
    uint64_t track_node_count = 0;
    uint32_t hash_capacity = 1;
    uint32_t node_count = 0;
    uint32_t unique_count;
    uint32_t i;

    memset(programs, 0, sizeof(*programs));
    msl_native_dat_for_each_figa(count_figa, &collect);
    collect.capacity = collect.count;
    collect.count = 0;
    collect.trees = malloc((size_t) collect.capacity * sizeof(*collect.trees));
    if (collect.trees == NULL) {
        return -1;
    }
    msl_native_dat_for_each_figa(collect_figa, &collect);
    qsort(collect.trees, collect.count, sizeof(*collect.trees),
          compare_figa_pointer);
    unique_count = 0;
    for (i = 0; i < collect.count; ++i) {
        if (unique_count == 0 ||
            collect.trees[i] != collect.trees[unique_count - 1])
        {
            collect.trees[unique_count++] = collect.trees[i];
        }
    }
    HSD_ASSERT(491, unique_count < MSL_FIGHTER_POSE_PROGRAM_NONE);
#ifdef MSL_NATIVE_POSE
    size_t pbytes = (size_t)unique_count * sizeof(*programs->programs);
    programs->programs = aligned_alloc(4096, (pbytes + 4095) & ~(size_t)4095);
    if (programs->programs)
        memset(programs->programs, 0, pbytes);
#else
    programs->programs = calloc(unique_count, sizeof(*programs->programs));
#endif
    while (hash_capacity < unique_count * 2) {
        hash_capacity <<= 1;
    }
#ifdef MSL_NATIVE_POSE
    size_t bytes = (size_t)hash_capacity * sizeof(*programs->program_hash);
    programs->program_hash =
        aligned_alloc(4096, (bytes + 4095) & ~(size_t)4095);
#else
    programs->program_hash = malloc(
        (size_t) hash_capacity * sizeof(*programs->program_hash));
#endif
    for (i = 0; i < unique_count; ++i) {
        node_count += figa_node_count(collect.trees[i]);
        track_node_count += figa_track_count(collect.trees[i]);
    }
    programs->nodes = calloc(node_count, sizeof(*programs->nodes));
    HSD_ASSERT(492, track_node_count <= UINT32_MAX);
    programs->track_nodes = calloc((size_t) track_node_count,
                                   sizeof(*programs->track_nodes));
    if (programs->programs == NULL || programs->program_hash == NULL ||
        programs->nodes == NULL || programs->track_nodes == NULL)
    {
        free(collect.trees);
        msl_fighter_pose_programs_deinit(programs);
        return -1;
    }
    programs->program_count = unique_count;
    programs->program_hash_mask = hash_capacity - 1;
    memset(programs->program_hash, 0xFF,
           (size_t) hash_capacity * sizeof(*programs->program_hash));
    programs->node_count = node_count;
    programs->track_node_count = (uint32_t) track_node_count;
    node_count = 0;
    track_node_count = 0;
    for (i = 0; i < unique_count; ++i) {
        MslFighterPoseProgram* program = &programs->programs[i];
        const s8* source_node = collect.trees[i]->nodes;
        uint32_t track_start = 0;
        uint16_t node_index;
        uint32_t sample_count =
            collect.trees[i]->frames > 0.0F
                ? (uint32_t) ceilf(collect.trees[i]->frames) + 1
                : 1;
        program->tree = collect.trees[i];
        program->node_start = node_count;
        program->track_map_start = (uint32_t) track_node_count;
        program->track_count = figa_track_count(program->tree);
        program->value_start = (uint32_t) value_count;
        program->frame_value_count = 0;
        track_node_count += program->track_count;
        HSD_ASSERT(495, figa_node_count(program->tree) <= UINT16_MAX);
        program->node_count = (uint16_t) figa_node_count(program->tree);
        HSD_ASSERT(495, sample_count <= UINT16_MAX);
        program->sample_count = (uint16_t) sample_count;
        for (node_index = 0; node_index < program->node_count; ++node_index) {
            MslFighterPoseProgramNode* node = &programs->nodes[node_count++];
            uint32_t track_count;
            uint32_t track;
            HSD_ASSERT(500, *source_node >= 0);
            track_count = (uint8_t) *source_node++;
            HSD_ASSERT(501, track_start <= UINT16_MAX);
            HSD_ASSERT(502, track_count <= UINT8_MAX);
            node->track_start = (uint16_t) track_start;
            node->track_count = (uint8_t) track_count;
            node->program_index = (uint16_t) i;
            node->sample_count = program->sample_count;
            // Only a tracked node owns a track_nodes map slot: request_figa
            // looks nodes up by their first track index and returns early for
            // trackless nodes. A trailing zero-track node (first hit by
            // Ganondorf's animation bank) would otherwise write one entry
            // past the final program's map region.
            if (track_count != 0) {
                programs->track_nodes[program->track_map_start + track_start] =
                    node_index;
            }
            node->sample_stride = track_count != 0;
            for (track = 0; track < track_count; ++track) {
                uint8_t type =
                    program->tree->tracks[track_start + track].obj_type;
                if (!direct_srt_type(type)) {
                    node->sample_stride = 0;
                } else {
                    uint16_t field = (uint16_t) (1U << msl_srt_field(type));
                    if (node->field_mask & field) {
                        node->sample_stride = 0;
                    }
                    node->field_mask |= field;
                }
            }
            if (node->sample_stride != 0) {
                node->value_count = (uint8_t) mask_count(node->field_mask);
                node->frame_value_offset = program->frame_value_count;
                program->frame_value_count += node->value_count;
            }
            track_start += track_count;
        }
        value_count +=
            (uint64_t) program->frame_value_count * program->sample_count;
        HSD_ASSERT(503, value_count <= UINT32_MAX);
        HSD_ASSERT(505, *source_node == -1);
        HSD_ASSERT(506, track_start == program->track_count);
    }
    free(collect.trees);
    programs->value_count = (uint32_t) value_count;
    programs->values = malloc((size_t) programs->value_count *
                              sizeof(*programs->values));
    if (programs->values == NULL) {
        msl_fighter_pose_programs_deinit(programs);
        return -1;
    }
    for (i = 0; i < programs->program_count; ++i) {
        MslFighterPoseProgram* program = &programs->programs[i];
        uint16_t node_index;
        for (node_index = 0; node_index < program->node_count; ++node_index) {
            MslFighterPoseProgramNode* node =
                &programs->nodes[program->node_start + node_index];
            if (node->sample_stride &&
                !msl_sample_node(program, node,
                                 programs->values + program->value_start +
                                     node->frame_value_offset,
                                 program->frame_value_count,
                                 program->sample_count, 1.0F))
                node->sample_stride = 0;
        }
    }
    if (compact_program_values(programs) != 0) {
        msl_fighter_pose_programs_deinit(programs);
        return -1;
    }
#ifdef MSL_NATIVE_POSE
    for (i = 0; i < programs->node_count; ++i) {
        MslFighterPoseProgramNode* n = programs->nodes + i;
        if (!n->sample_count || !(n->field_mask & 112))
            continue;
        unsigned offset = __builtin_popcount(n->field_mask & 15);
        unsigned number = __builtin_popcount(n->field_mask & 112);
        for (unsigned f = 0; f < (n->sample_stride ? n->sample_count : 1);
             ++f) {
            float* v = programs->values + n->frame_value_offset +
                       f * n->sample_stride + offset;
            for (unsigned k = 0; k < number; k++)
                if (fabsf_bitwise(v[k]) < 1e-3f)
                    v[k] = 1e-3f;
        }
    }
    if (msl_add_curves(programs) || msl_compile_euler(programs)) {
        msl_fighter_pose_programs_deinit(programs);
        return -1;
    }
#endif
    for (i = 0; i < programs->program_count; ++i) {
        uintptr_t tree = (uintptr_t) programs->programs[i].tree;
        uint32_t slot =
            (uint32_t) ((tree >> 3) * UINT32_C(2654435761)) &
            programs->program_hash_mask;
        while (programs->program_hash[slot] != UINT16_MAX)
        {
            slot = (slot + 1) & programs->program_hash_mask;
        }
        programs->program_hash[slot] = (uint16_t) i;
    }
    return 0;
#else
    memset(programs, 0, sizeof(*programs));
    return 0;
#endif
}

void msl_fighter_pose_programs_deinit(MslFighterPosePrograms* programs)
{
#ifdef MSL_CORE_NATIVE
#ifdef MSL_NATIVE_POSE
    free(programs->channels);
    free(programs->motion);
    free(programs->euler);
    free(programs->curve_offsets);
    free(programs->curves);
#endif
    free(programs->program_hash);
    free(programs->track_nodes);
    free(programs->values);
    free(programs->nodes);
    free(programs->programs);
#endif
    memset(programs, 0, sizeof(*programs));
}

static void stop_tracks(MslFighterPoseJoint* node, float rate, bool publish)
{
    MslFighterPose* pose = active_pose();
    uint16_t i;
    for (i = 0; i < node->track_count; ++i) {
        MslFighterPoseTrack* track =
            &pose->tracks[node->track_start + i];
        if (track->op_intrp == HSD_A_OP_KEY) {
            interpret_track(node, track, rate, publish, NULL);
        }
        set_track_state(track, 0);
    }
}

#ifdef MSL_CORE_NATIVE
static bool publish_program_sample(const MslFighterPosePrograms* programs,
                                   MslFighterPoseJoint* node,
                                   uint32_t sample, bool publish)
{
    const MslFighterPoseProgramNode* program_node =
        &programs->nodes[node->program_node_index];
    HSD_JObj* joint = node->joint;
    const float* values;
    uint16_t mask;
    uint16_t field_mask;
    bool wrote = false;

    if (sample >= program_node->sample_count) {
        return false;
    }
    if (!publish) {
        return true;
    }
    mask = program_node->field_mask;
    field_mask = program_node->field_mask;
    if (node->program_filtered) {
        mask &= (uint16_t) ~0x380;
    }
#ifdef MSL_NATIVE_POSE
    if ((mask & 7) == 7) {
        joint->msl_local = 0;
    } else if ((mask & 7) && joint->msl_local) {
        msl_pose_resolve(joint);
    }
#endif
    values = &programs->values[program_node->frame_value_offset +
                               sample * program_node->sample_stride];
#if defined(__AVX512F__)
    {
        // Immutable samples already follow canonical JObj field order.
        __m512 sampled = _mm512_maskz_expandloadu_ps(field_mask, values);
        // Standalone channel programs can contain raw, unclamped scales.
        if (mask & 0x70) {
            __m512 mag = _mm512_abs_ps(sampled);
            __m512 minimum = _mm512_set1_ps(1e-3F);
            __mmask16 clamp =
                _mm512_mask_cmp_ps_mask(mask & 0x070, mag, minimum, _CMP_LT_OQ);
            sampled = _mm512_mask_mov_ps(sampled, clamp, minimum);
        }
        _mm512_mask_storeu_ps(&joint->rotate.x, mask, sampled);
        wrote = mask != 0;
    }
#else
#define PUBLISH_ROTX(value) (joint->rotate.x = (value))
    switch (field_mask) {
    case 0x007:
        memcpy(&joint->rotate.x, values, sizeof(Vec3));
        wrote = true;
        goto published;
    case 0x002:
        joint->rotate.y = values[0];
        wrote = true;
        goto published;
    case 0x006:
        memcpy(&joint->rotate.y, values, 2 * sizeof(float));
        wrote = true;
        goto published;
    case 0x001:
        PUBLISH_ROTX(values[0]);
        wrote = true;
        goto published;
    case 0x387:
        memcpy(&joint->rotate.x, values, sizeof(Vec3));
        if (!node->program_filtered) {
            memcpy(&joint->translate, &values[3], sizeof(Vec3));
        }
        wrote = true;
        goto published;
    case 0x047:
        memcpy(&joint->rotate.x, values, sizeof(Vec3));
        joint->scale.z =
            fabsf_bitwise(values[3]) < 1e-3F ? 1e-3F : values[3];
        wrote = true;
        goto published;
    case 0x003:
        memcpy(&joint->rotate.x, values, 2 * sizeof(float));
        wrote = true;
        goto published;
    case 0x004:
        joint->rotate.z = values[0];
        wrote = true;
        goto published;
    case 0x380:
        if (!node->program_filtered) {
            memcpy(&joint->translate, &values[0], sizeof(Vec3));
            wrote = true;
        }
        goto published;
    case 0x005:
        PUBLISH_ROTX(values[0]);
        joint->rotate.z = values[1];
        wrote = true;
        goto published;
    }
#define PUBLISH_SRT(type, target)                                             \
    if (field_mask & (1U << (type))) {                                        \
        float value = *values++;                                             \
        if (mask & (1U << (type))) {                                         \
            target = value;                                                  \
            wrote = true;                                                    \
        }                                                                    \
    }
    if (field_mask & (1U << 0)) {
        float value = *values++;
        if (mask & (1U << 0)) {
            PUBLISH_ROTX(value);
            wrote = true;
        }
    }
    PUBLISH_SRT(1, joint->rotate.y);
    PUBLISH_SRT(2, joint->rotate.z);
    if (field_mask & (1U << 4)) {
        float value = *values++;
        if (mask & (1U << 4)) {
            joint->scale.x = fabsf_bitwise(value) < 1e-3F ? 1e-3F : value;
            wrote = true;
        }
    }
    if (field_mask & (1U << 5)) {
        float value = *values++;
        if (mask & (1U << 5)) {
            joint->scale.y = fabsf_bitwise(value) < 1e-3F ? 1e-3F : value;
            wrote = true;
        }
    }
    if (field_mask & (1U << 6)) {
        float value = *values++;
        if (mask & (1U << 6)) {
            joint->scale.z = fabsf_bitwise(value) < 1e-3F ? 1e-3F : value;
            wrote = true;
        }
    }
    PUBLISH_SRT(7, joint->translate.x);
    PUBLISH_SRT(8, joint->translate.y);
    PUBLISH_SRT(9, joint->translate.z);
#undef PUBLISH_SRT
published:
#undef PUBLISH_ROTX
#endif
    if (wrote) {
        joint->flags |= JOBJ_MTX_DIRTY;
    }
    return true;
}

#endif

static void interpret_joint(MslFighterPoseJoint* node)
{
    MslFighterPose* pose = active_pose();
    float rate;
    uint16_t i;
    bool publish;
    bool used_table = false;
    if (node->flags & AOBJ_FIRST_PLAY) {
        node->flags &= ~AOBJ_FIRST_PLAY;
        rate = 0.0F;
    } else {
        rate = node->framerate;
        node->curr_frame += node->framerate;
    }
    if ((node->flags & AOBJ_LOOP) && node->end_frame <= node->curr_frame) {
        if (node->rewind_frame < node->end_frame) {
            float period = node->end_frame - node->rewind_frame;
            float value = node->curr_frame - node->rewind_frame;
            if (node->decoder_synced) {
                stop_tracks(node, rate, true);
            }
            node->curr_frame = HSD_FMod(value, period) + node->rewind_frame;
            if (is_figa(node)) {
                node->decoder_synced = 0;
                node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
            } else {
                for (i = 0; i < node->track_count; ++i) {
                    request_track(&pose->tracks[node->track_start + i],
                                  node->curr_frame);
                }
            }
        } else {
            node->curr_frame = node->end_frame;
        }
        rate = 0.0F;
        node->flags |= AOBJ_REWINDED;
    } else {
        node->flags &= ~AOBJ_REWINDED;
    }
#ifdef MSL_CORE_NATIVE
    publish = !(node->flags & AOBJ_NO_UPDATE);
    if (is_figa(node) && node->framerate == 1.0F &&
        node->curr_frame >= 0.0F &&
        node->curr_frame == truncf(node->curr_frame))
    {
        used_table = publish_program_sample(
            active_programs(), node, (uint32_t) node->curr_frame, publish);
        if (used_table) {
            node->decoder_synced = 0;
            node->last_table_frame =
                (uint32_t) node->curr_frame <
                        MSL_FIGHTER_POSE_TABLE_FRAME_NONE
                    ? (uint32_t) node->curr_frame
                    : MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
        }
    }
#endif
#ifndef MSL_CORE_NATIVE
    publish = !(node->flags & AOBJ_NO_UPDATE);
#endif
#ifdef MSL_NATIVE_POSE
    if (!used_table)
        used_table = msl_advance_euler(pose, node, rate, publish);
#endif
    if (!used_table) {
        if (is_figa(node) && !node->decoder_synced) {
            if (node->track_count == 0) {
                materialize_figa_tracks(node);
            }
            if (node->last_table_frame !=
                MSL_FIGHTER_POSE_TABLE_FRAME_NONE)
            {
                // The table sampled this node at an exact integer frame.
                // Rebuild the decoder there (integer wait subtraction is
                // exact) and dry-walk without publishing; the ordinary
                // rate step below then reproduces the source engine's
                // incremental `time += rate` rounding bit-exactly instead
                // of re-deriving the time from a fractional absolute
                // frame.
                float base = (float) node->last_table_frame;
                for (i = 0; i < node->track_count; ++i) {
                    request_track(&pose->tracks[node->track_start + i],
                                  base);
                }
                for (i = 0; i < node->track_count; ++i) {
                    interpret_track(node,
                                    &pose->tracks[node->track_start + i],
                                    0.0F, false, NULL);
                }
            } else {
                for (i = 0; i < node->track_count; ++i) {
                    request_track(&pose->tracks[node->track_start + i],
                                  node->curr_frame);
                }
                rate = 0.0F;
            }
            node->decoder_synced = 1;
            node->last_table_frame = MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
        }
        for (i = 0; i < node->track_count; ++i) {
            interpret_track(node, &pose->tracks[node->track_start + i], rate,
                            publish, NULL);
        }
    }
    if (!(node->flags & AOBJ_LOOP) && node->end_frame <= node->curr_frame) {
        if (node->decoder_synced) {
            stop_tracks(node, node->framerate, publish);
        }
        node->flags |= AOBJ_NO_ANIM;
    }
    if (node->flags & AOBJ_NO_ANIM) {
        ++msl_core_aobj_context()->ended_count;
    } else {
        ++msl_core_aobj_context()->active_count;
    }
}

static void animate_node(MslFighterPoseJoint* node)
{
    HSD_JObj* joint = node->joint;
#ifdef MSL_CORE_NATIVE
    msl_jobj_check_depend(joint);
#else
    HSD_JObjCheckDepend(joint);
#endif
    if (!(node->flags & AOBJ_NO_ANIM)) {
        interpret_joint(node);
    }
    if (joint->robj != NULL) {
        HSD_RObjAnimAll(joint->robj);
    }
}

void msl_fighter_pose_animate_joint(HSD_JObj* joint)
{
    MslFighterPoseJoint* node = pose_joint(joint);
    msl_cancel(node);
    if (node != NULL) {
        animate_node(node);
#ifdef MSL_NATIVE_POSE
        // The explicit single-joint API publishes the local channels.
        if (joint->msl_local)
            msl_pose_resolve(joint);
#endif
    }
}

void msl_fighter_pose_animate_tree(HSD_JObj* root)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    msl_cancel(root_node);
    if (root_node == NULL) {
        return;
    }
    HSD_AObjInitEndCallBack();
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        animate_node(&pose->joints[i]);
    }
    HSD_AObjInvokeCallBacks();
}

#ifdef MSL_CORE_WASM
void msl_fighter_pose_animate_parts(HSD_JObj* root,
                                    const FighterBone* parts)
#else
void msl_fighter_pose_animate_parts(HSD_JObj* root)
#endif
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;

    msl_cancel(root_node);
    HSD_AObjInitEndCallBack();
    if (root_node != NULL) {
        i = (uint16_t) (root_node - pose->joints);
        end = i + root_node->tree_count;
        for (; i < end; ++i) {
            MslFighterPoseJoint* node = &pose->joints[i];
#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
            if ((node->part_anim_flags &
                 (MSL_FIGHTER_POSE_PART_FLAG_B0 |
                  MSL_FIGHTER_POSE_PART_FLAG_B5)) == 0)
            {
                animate_node(node);
            }
#elif defined(MSL_CORE_WASM)
            uint8_t part = node->source_part_index;
            HSD_ASSERT(1588, part != MSL_FIGHTER_POSE_PART_NONE);
            if (!parts[part].flags_b0 && !parts[part].flags_b5) {
                animate_node(node);
            }
#else
            animate_node(node);
#endif
        }
    }
    HSD_AObjInvokeCallBacks();
}

bool msl_fighter_pose_is_animating(HSD_JObj* joint)
{
    MslFighterPoseJoint* node = pose_joint(joint);
    return node != NULL && is_attached(node) &&
           !(msl_clock(node)->flags & AOBJ_NO_ANIM);
}

bool msl_fighter_pose_has_animation(const HSD_JObj* joint)
{
    MslFighterPoseJoint* node = pose_joint(joint);
    return node != NULL && is_attached(node);
}

#ifdef MSL_NATIVE_POSE
int msl_body_active(HSD_JObj* root)
{
    MslFighterPoseJoint* r = pose_joint(root);
    if (!r || r->msl_span < MSL_IDLE_BODY)
        return -1;
    return !(r->flags & AOBJ_NO_ANIM);
}
#endif
bool msl_fighter_pose_tree_is_animating(HSD_JObj* root)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    if (root_node == NULL) {
        return false;
    }
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        if (is_attached(&pose->joints[i]) &&
            !(msl_clock(&pose->joints[i])->flags & AOBJ_NO_ANIM))
        {
            return true;
        }
    }
    return false;
}

bool msl_fighter_pose_tree_rewound(HSD_JObj* root)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    if (root_node == NULL) {
        return false;
    }
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        if (is_attached(&pose->joints[i]) &&
            (msl_clock(&pose->joints[i])->flags & AOBJ_REWINDED)) {
            return true;
        }
    }
    return false;
}

static MslFighterPoseJoint* first_animated(HSD_JObj* root)
{
    MslFighterPose* pose = active_pose();
    MslFighterPoseJoint* root_node = pose_joint(root);
    uint16_t end;
    uint16_t i;
    if (root_node == NULL) {
        return NULL;
    }
#ifdef MSL_NATIVE_POSE
    if (root_node->msl_span == MSL_IDLE_BODY)
        return NULL;
    if (root_node->msl_span == MSL_MOTION_BODY)
        return root_node;
#endif
    i = (uint16_t) (root_node - pose->joints);
    end = i + root_node->tree_count;
    for (; i < end; ++i) {
        if (is_attached(&pose->joints[i])) {
            return &pose->joints[i];
        }
    }
    return NULL;
}

float msl_fighter_pose_tree_rate(HSD_JObj* root)
{
    MslFighterPoseJoint* node = first_animated(root);
    node = msl_clock(node);
    return node != NULL ? node->framerate : 0.0F;
}

float msl_fighter_pose_tree_frame(HSD_JObj* root)
{
    MslFighterPoseJoint* node = first_animated(root);
    node = msl_clock(node);
    return node != NULL ? node->curr_frame : 0.0F;
}

int msl_fighter_pose_tree_has_animation(HSD_JObj* root)
{
    return first_animated(root) != NULL;
}

float msl_fighter_pose_tree_end(HSD_JObj* root)
{
    MslFighterPoseJoint* node = first_animated(root);
    node = msl_clock(node);
    return node != NULL ? node->end_frame : 0.0F;
}
#ifdef MSL_NATIVE_POSE

// ftAnim_8006E9B4 owns the advance. Use the original AObj callback boundary.
// A landing includes the last, possibly overshooting, non-looping sample.
// Other nontrivial ends and rewinds still use the individual clocks.
bool msl_pose_tick_body(HSD_JObj* root, bool blend)
{
    MslFighterPoseJoint* first = pose_joint(root);
    if (!first || first->msl_span <= 0 || first->msl_span == MSL_IDLE_BODY)
        return false;
    if (first->msl_span == MSL_MOTION_BODY)
        return msl_body_step(first,blend,NULL);
    if (blend && !(root->flags & JOBJ_MTX_DIRTY))
        return false;
    MslFighterPoseJoint* sample = first + first->msl_span - 1;
    u32 flags = sample->flags;
    float next = sample->curr_frame;
    if (!(flags & AOBJ_FIRST_PLAY))
        next += sample->framerate;
    flags &= ~(AOBJ_FIRST_PLAY | AOBJ_REWINDED);
    if (next >= sample->end_frame) {
        if (sample->framerate != 1 && !(flags & AOBJ_LOOP)) {
            flags |= AOBJ_NO_ANIM;
        } else if (sample->framerate == 1 && (flags & AOBJ_LOOP) &&
                   next == sample->end_frame && sample->rewind_frame == 0.0f &&
                   !sample->decoder_synced) {
            next = 0.0f;
            flags |= AOBJ_REWINDED;
        } else {
            msl_expand(first);
            return false;
        }
    }
    unsigned keep = blend ? ~0u : ~JOBJ_USE_QUATERNION;
    const MslFighterPosePrograms* programs = active_programs();
    unsigned tick = next, active = 0;
    // The command index counts steps, while curr_frame still follows the
    // source float additions. Loop and end events go through msl_expand.
    if (sample->framerate != 1)
        tick = sample->flags & AOBJ_FIRST_PLAY ? 0 : sample->last_table_frame + 1;
    HSD_AObjInitEndCallBack();
    MslFighterPose* pose = active_pose();
    const MslPoseCommand* op = pose->msl_stream + (first - pose->joints);
    MslPoseCommand* hdr = pose->msl_stream + (first - pose->joints);
    unsigned nr = op->rotations;
    active = nr + op->writes;
    const MslPoseCommand *end_rot = op + nr, *end_write = op + active;
    if (sample->flags & AOBJ_FIRST_PLAY) {
        if (blend) {
            hdr->hot = nr;
            hdr->passive = first->tree_count - active;
        }
        for (unsigned k = hdr->hot; k < nr; k++) {
            HSD_JObj* j = (HSD_JObj*)((uintptr_t)root + op[k].delta);
            j->flags = (j->flags & ~JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
            j->msl_local = msl_deferred_sample(first - pose->joints, k);
        }
        for (unsigned k = active + hdr->passive; k < first->tree_count; k++) {
            HSD_JObj* j = (HSD_JObj*)((uintptr_t)root + op[k].delta);
            j->flags = (j->flags & ~JOBJ_USE_QUATERNION) | JOBJ_MTX_DIRTY;
            if (j->msl_local)
                msl_pose_resolve(j);
            j->msl_local = msl_deferred_sample(first - pose->joints, k);
        }
    }
    for (; op != hdr + hdr->hot; ++op) {
        HSD_JObj* j = (HSD_JObj*)((uintptr_t)root + op->delta);
        j->flags = (j->flags & keep) | JOBJ_MTX_DIRTY;
        memcpy(&j->rotate,
               programs->values + (op->start - 1) + tick * op->stride,
               sizeof(Vec3));
        j->msl_local = 0;
    }
    op = end_rot;
    for (; op != end_write; ++op) {
        HSD_JObj* j = (HSD_JObj*)((uintptr_t)root + op->delta);
        j->flags = (j->flags & keep) | JOBJ_MTX_DIRTY;
        unsigned mask = op->mask;
        uint32_t offset = op->start + tick * op->stride;
        if ((mask & 7) == 7) {
            j->msl_local = 0;
        } else if ((mask & 7) && j->msl_local)
            msl_pose_resolve(j);
#ifdef __AVX512F__
        __m512 v = _mm512_maskz_expandloadu_ps(mask, programs->values + offset);
        _mm512_mask_storeu_ps(&j->rotate.x, mask, v);
#else
        // Samples are packed in field order with translation last.
        // Filtering translation only drops a suffix of the packed values.
        while (mask) {
            unsigned field = __builtin_ctz(mask);
            memcpy((char*)j + offsetof(HSD_JObj, rotate) +
                       field * sizeof(float),
                   programs->values + offset++, sizeof(float));
            mask &= mask - 1;
        }
#endif
    }
    for (; op != end_write + hdr->passive; ++op) {
        HSD_JObj* j = (HSD_JObj*)((uintptr_t)root + op->delta);
        j->flags = (j->flags & keep) | JOBJ_MTX_DIRTY;
    }
    sample->curr_frame = next;
    sample->flags = flags;
    sample->decoder_synced = 0;
    sample->last_table_frame = tick;
    if (flags & AOBJ_NO_ANIM) {
        msl_expand(first);
        msl_core_aobj_context()->ended_count = active;
    } else {
        msl_core_aobj_context()->active_count = active;
    }
    HSD_AObjInvokeCallBacks();
    return true;
}

void msl_pose_invalidate_body(HSD_JObj* j)
{
    msl_cancel(pose_joint(j));
}
#endif
