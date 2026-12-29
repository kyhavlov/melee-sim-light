#ifndef MSL_CORE_RUNTIME_CONTEXT_H
#define MSL_CORE_RUNTIME_CONTEXT_H

typedef struct MslCoreMatch MslCoreMatch;
typedef struct MslCoreGameData MslCoreGameData;
typedef struct MslMemoryContext MslMemoryContext;
typedef struct MslFileContext MslFileContext;
typedef struct MslSourceGameData MslSourceGameData;
typedef struct MslSourceMatchState MslSourceMatchState;
typedef struct HSD_ClassContext HSD_ClassContext;
typedef struct HSD_IDContext HSD_IDContext;
typedef struct MslFtDeviceState MslFtDeviceState;
typedef struct HSD_AObjContext HSD_AObjContext;
typedef struct MslFtCollState MslFtCollState;
typedef struct MslFtAnimScratch MslFtAnimScratch;
typedef struct MslFighterPose MslFighterPose;
typedef struct MslFighterPosePrograms MslFighterPosePrograms;
typedef struct MslGroundState MslGroundState;
typedef struct mpCollisionBox mpCollisionBox;
typedef struct HSD_RandomContext HSD_RandomContext;
typedef struct HSD_ObjAllocContext HSD_ObjAllocContext;
typedef struct HSD_GObjContext HSD_GObjContext;
typedef struct StageInfo StageInfo;
typedef struct MslItemGameData MslItemGameData;
typedef struct MslItemState MslItemState;
typedef struct HSD_PadStatus HSD_PadStatus;
struct mpIsland_80458E88_t;
#ifdef MSL_CORE_NATIVE
typedef struct MslNativeDatContext MslNativeDatContext;
typedef struct Item Item;
typedef struct HSD_GObj HSD_GObj;
#endif

void msl_core_bind_game_data(MslCoreGameData* game_data);
void msl_core_bind_match(MslCoreMatch* match);

// Source callbacks access the current match through retail globals. Keep
// their bindings together. The pointers change on a match switch, but the
// address of this thread's binding table stays fixed throughout a batch.
typedef struct MslBindings {
    MslCoreMatch* match;
    const MslCoreGameData* game_data;
    HSD_RandomContext* random;
    HSD_ObjAllocContext* objalloc;
    HSD_GObjContext* gobj;
    HSD_ClassContext* class_state;
    HSD_IDContext* id;
    HSD_AObjContext* aobj;
    MslMemoryContext* memory;
    MslMemoryContext* game_memory;
    MslFileContext* files;
    MslSourceGameData* source_game_data;
    MslSourceMatchState* source_match_state;
    StageInfo* stage;
    int* mp_collision_epoch;
    mpCollisionBox* mp_collision_boxes;
    struct mpIsland_80458E88_t* mp_island_root;
    void** fighter_common_data;
    MslItemGameData* item_game_data;
    MslItemState* item_state;
    HSD_PadStatus* pad_master;
    HSD_PadStatus* pad_game;
    HSD_PadStatus* pad_copy;
    MslFtDeviceState* ft_device;
    MslFtCollState* ft_coll;
    MslFtAnimScratch* ft_anim;
    MslFighterPose* fighter_pose;
    const MslFighterPosePrograms* fighter_pose_programs;
    MslGroundState* ground;
    void* ground_stage_positions;
    void* player_common_ref;
    void* fighter_data_list;
    void* fighter_state;
    int* fighter_reference_counts;
    void* fighter_costume_lists;
    void* fighter_animation_data;
    void* kirby_copy;
    void* kirby_costume_hat_table;
    struct MslCoreMatchRules* rules;
    struct MslCoreCameraState* camera;
    struct MslCoreSlippiState* slippi;
    const struct MslCoreEffectData* effect_data;
    struct MslCoreEffectState* effect_state;
#ifdef MSL_CORE_NATIVE
    MslNativeDatContext* native_dat;
#endif
} MslBindings;

extern _Thread_local MslBindings msl_thread_bindings;

#ifdef MSL_CONTEXT_REGISTER
#include <stdint.h>

// Shared ELF builds reserve r15 in every simulator and extension unit.
// Resolve dynamic TLS once on entry instead of calling __tls_get_addr at
// every use. r15 is callee-saved under SysV. Restore the caller's value on
// every return path, including nested public calls and validation failures.
static inline MslBindings* msl_current_bindings(void)
{
    register MslBindings* bindings __asm__("r15");
    __asm__ volatile("" : "=r"(bindings));
    return bindings;
}

static inline void msl_context_leave(uintptr_t* previous)
{
    __asm__ volatile("movq %0, %%r15" : : "r"(*previous) : "memory");
}

static inline uintptr_t msl_context_enter(void)
{
    uintptr_t previous;
    __asm__ volatile("movq %%r15, %0\n\tmovq %1, %%r15"
                     : "=&r"(previous) : "r"(&msl_thread_bindings) : "memory");
    return previous;
}

#define MSL_RUNTIME_ENTRY()                                                   \
    uintptr_t msl_saved_register __attribute__((cleanup(msl_context_leave))) = \
        msl_context_enter()
#define msl_bound (*msl_current_bindings())
#else
#define MSL_RUNTIME_ENTRY() ((void) 0)
#define msl_bound msl_thread_bindings
#endif

MslCoreMatch* msl_core_active_match(void);
MslCoreMatch* msl_core_try_active_match(void);
MslMemoryContext* msl_core_memory_context(void);
MslMemoryContext* msl_core_game_memory_context(void);
MslFileContext* msl_core_file_context(void);
MslSourceGameData* msl_core_source_game_data(void);
MslSourceMatchState* msl_core_source_match_state(void);
HSD_ClassContext* msl_core_class_context(void);
HSD_IDContext* msl_core_id_context(void);
MslFtDeviceState* msl_core_ft_device_state(void);
HSD_AObjContext* msl_core_aobj_context(void);
MslFtCollState* msl_core_ft_coll_state(void);
MslFtAnimScratch* msl_core_ft_anim_scratch(void);
MslFighterPose* msl_fighter_pose(void);
MslGroundState* msl_core_ground_state(void);
void* msl_core_ground_stage_positions(void);
void** msl_core_stage_pointer_ref(int slot);
int* msl_core_mp_collision_epoch_ref(void);
mpCollisionBox* msl_core_mp_collision_boxes(void);
struct mpIsland_80458E88_t* msl_core_mp_island_root(void);
#ifdef MSL_CORE_NATIVE
MslNativeDatContext* msl_core_native_dat_context(void);
HSD_GObj* msl_core_peach_turnip_owner_get(const Item* item);
void msl_core_peach_turnip_owner_set(Item* item, HSD_GObj* owner);
#endif

#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_CONTEXT_IMPLEMENTATION)
#define msl_core_active_match() (msl_bound.match)
#define msl_core_try_active_match() (msl_bound.match)
#define msl_core_memory_context() (msl_bound.memory)
#define msl_core_game_memory_context() (msl_bound.game_memory)
#define msl_core_file_context() (msl_bound.files)
#define msl_core_source_game_data() (msl_bound.source_game_data)
#define msl_core_source_match_state() (msl_bound.source_match_state)
#define msl_core_native_dat_context() (msl_bound.native_dat)
#define msl_core_ft_coll_state() (msl_bound.ft_coll)
#define msl_core_ft_anim_scratch() (msl_bound.ft_anim)
#define msl_fighter_pose() (msl_bound.fighter_pose)
#define msl_core_ground_state() (msl_bound.ground)
#define msl_core_ground_stage_positions()                                      \
    (msl_bound.ground_stage_positions)
#endif

#endif
