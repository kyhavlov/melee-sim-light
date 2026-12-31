#pragma once

#include "runtime/context.h"
#include <dolphin/mtx.h>

typedef struct MslChainQueue MslChainQueue;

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
