#ifndef MSL_CORE_PLATFORM_MEMORY_H
#define MSL_CORE_PLATFORM_MEMORY_H

#include <stddef.h>
#include <stdint.h>

#include "runtime/relocation.h"

enum {
    MSL_MEMORY_ALLOCATION_CAPACITY = 8192,
    MSL_MEMORY_ARENA_ALIGNMENT = 32,
};

typedef enum MslMemoryOwner {
    MSL_MEMORY_GAME_DATA,
    MSL_MEMORY_MATCH,
} MslMemoryOwner;

typedef struct MslMemoryAllocation {
    uint8_t* address;
    size_t size;
    uint8_t protected;
} MslMemoryAllocation;

// Only one lane is constructed at a time. Batches share this workspace
// across lanes, while a standalone match owns its own workspace.
typedef struct MslMatchScratch {
    MslMemoryAllocation allocations[MSL_MEMORY_ALLOCATION_CAPACITY];
    MslRelocRegistry registry;
} MslMatchScratch;

typedef struct MslMemoryContext {
    uint8_t* arena;
    MslMemoryAllocation* allocations;
    size_t capacity;
    size_t used;
    size_t allocation_count;
    MslMatchScratch* scratch;
    uint8_t owner;
    uint8_t sealed;
    uint8_t arena_owned;
} MslMemoryContext;

int msl_memory_context_init(MslMemoryContext* context, MslMemoryOwner owner);
void msl_memory_context_reset(MslMemoryContext* context);
void msl_memory_context_bind_match(MslMemoryContext* context, uint8_t* arena,
                                   size_t capacity, MslMatchScratch* scratch);
void msl_memory_context_destroy(MslMemoryContext* context);
size_t msl_memory_match_capacity(void);
void* msl_memory_map_match_arenas(size_t count);
void msl_memory_unmap_match_arenas(void* mapping, size_t count);
void* msl_memory_alloc(MslMemoryContext* context, size_t size);
#ifdef MSL_CORE_NATIVE
void* HSD_MemAllocReloc(size_t size, MslRelocType type, uint32_t count,
                        uint32_t stride, uint32_t flags);
#endif
int msl_memory_context_owns(const MslMemoryContext* context,
                            const void* pointer);

#ifdef MSL_CORE_NATIVE
// Source-width file addresses are one-based byte offsets in their owning
// GameData arena. Zero remains the retail null value. Both operations abort
// when the pointer/token is outside the arena's initialized bytes.
uint32_t msl_memory_token(const MslMemoryContext* context,
                          const void* pointer);
void* msl_memory_from_token(const MslMemoryContext* context, uint32_t token);
#endif

// Seal hosted HSD allocation after the match bootstrap, and make a raw
// game-file allocation inaccessible once its native DAT graph is complete.
void msl_memory_finish_initialization(void);
void msl_memory_protect_allocation(const void* pointer);

#endif
