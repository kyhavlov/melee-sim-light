#pragma once

#include "runtime/context.h"
#include <dolphin/mtx.h>

typedef struct MslChainQueue MslChainQueue;

enum { MSL_ITEM_LINK = 9, MSL_EFFECT_LINK = 11 };
// Item_8026862C, in source priority order.
#define MSL_ITEM_PHASES ((1u << 0) | (1u << 1) | (1u << 4) | (1u << 5) |   \
                         (1u << 9) | (1u << 11) | (1u << 12) | (1u << 13) |  \
                         (1u << 14) | (1u << 16))
void msl_age_effects(HSD_GObj*);
void msl_items(HSD_GObjContext*, HSD_GObj*, unsigned);
void msl_run_events(HSD_GObjContext*, u64, HSD_GObjProc*);
void msl_run_gameplay(HSD_GObjContext*, u64);
void msl_run_secondary(HSD_GObjContext*, u64);
void msl_chain_stage(HSD_GObjContext*, uint64_t, MslChainQueue*);

#if defined(MSL_CONTEXT_REGISTER) && defined(__AVX512DQ__) && !MSL_REPLAY_ARITHMETIC
#define MSL_CHAIN_SIMD
#include <immintrin.h>

__m512 msl_fres_vector(__m512);
__m512 msl_acosf_unit_vector(__m512);
__m512 msl_packet_atan(__m512);
void msl_sincosf_vector(__m512, __m512*, __m512*);

struct DynamicsData;
struct lb_Collider;

typedef struct MslChain {
    MslBindings* owner;
    struct DynamicsData* first;
    struct lb_Collider* colliders;
    int ncol, ground, use_floor;
    float y;
    Mtx parent;
} MslChain;
struct MslChainQueue {
    int count;
    MslChain jobs[16];
};
void msl_chain_actor(HSD_GObj*, MslChainQueue*);
void msl_chain_solve(MslChainQueue*);

// Each suspended match retains its own bindings on the window stack.
// The tile restores the enclosing public call's register on every exit.
static inline void msl_switch_to(MslBindings* owner)
{
    __asm__ volatile("movq %0, %%r15" : : "r"(owner) : "memory");
}
#endif
