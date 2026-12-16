#ifndef MSL_VALIDATION_REGENERATE_H
#define MSL_VALIDATION_REGENERATE_H

#include <Python.h>
#include <stdbool.h>
#include <stdint.h>

#include "runtime/wire.h"

enum {
  MSL_REGEN_FIGHTERS = 8,
  MSL_REGEN_FIGHTER_BYTES = 20, // Hitlag, animation index, two instance IDs and stored state.
  MSL_REGEN_FRAME_BYTES = 1 + MSL_REGEN_FIGHTERS * MSL_REGEN_FIGHTER_BYTES,
  MSL_REGEN_ITEM_BYTES = 6,
};

typedef struct MslRegenFrame {
  uint8_t fighters[MSL_REGEN_FRAME_BYTES];
  MslCoreReplayState replay;
  uint8_t stadium_state;
  uint8_t stadium_type;
  uint8_t item_count;
} MslRegenFrame;

uint16_t msl_slp_payload_size(const uint8_t* raw, Py_ssize_t size, uint8_t command);

PyObject* msl_regenerate_slp(const uint8_t* raw, Py_ssize_t raw_size,
                            const MslRegenFrame* frames, const uint8_t* items,
                            int32_t first_frame, size_t frame_count, bool trim_provisional);

#endif
