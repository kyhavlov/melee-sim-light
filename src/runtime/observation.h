#ifndef MSL_CORE_RUNTIME_OBSERVATION_H
#define MSL_CORE_RUNTIME_OBSERVATION_H

#include "runtime/wire.h"

typedef struct MslCoreMatch MslCoreMatch;

void msl_core_match_write_stored(const MslCoreMatch* match,
                                 MslCoreStoredFrame* output);
int msl_core_match_write_observation(const MslCoreMatch* match,
                                     uint8_t viewpoint_player,
                                     MslCoreObservation* output);
int msl_core_match_write_observation_from_compare(
    const MslCoreMatch* match, uint8_t viewpoint_player,
    MslCoreObservation* output);
int msl_match_randall_position(const MslCoreMatch* match, float* x, float* y,
                               uint16_t* phase_offset);
void msl_core_canonicalize_production_items(
    MslCoreItem items[MSL_CORE_MAX_ITEMS]);
void msl_core_match_write_terminal(const MslCoreMatch* match,
                                   int32_t max_frame_id,
                                   MslCoreTerminal* output);

#endif
