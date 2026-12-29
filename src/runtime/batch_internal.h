#ifndef MSL_BATCH_INTERNAL_H
#define MSL_BATCH_INTERNAL_H

#include "runtime/batch.h"
typedef struct MslCoreMatch MslCoreMatch;

struct MslBatch {
  MslCoreGameData* game_data;
  MslCoreBatch* runtime;
  MslCoreMatchConfig* configs;
  MslCoreInput* inputs;
  uint8_t* viewpoint_players;
  uint8_t* step_mask;
  uint32_t size;
};

struct MslCoreBatch {
    const MslCoreGameData* game_data;
    MslCoreMatch* matches;
    uint8_t* match_arenas;
    struct MslMatchScratch* scratch;
    uint32_t* reset_index;
    uint8_t* initialized;
    uint32_t match_count;
    uint32_t reset_index_capacity;
    uint64_t* checkpoint_generations;
    uint32_t checkpoint_id;
};

int msl_translate_config(const MslMatchConfig* source, MslCoreMatchConfig* target);

#endif
