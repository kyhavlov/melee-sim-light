#ifndef MSL_TEST_EXTENSION_H
#define MSL_TEST_EXTENSION_H

#include <stdbool.h>
#include <stdint.h>

typedef struct MslExtensionState {
    uint32_t episode_ticks;
    uint32_t total_ticks;
} MslExtensionState;

typedef struct MslResetState {
    uint32_t total_ticks;
} MslResetState;

typedef struct MslTestRow {
    MslExtensionState counts;
    bool stepped;
} MslTestRow;

#endif
