#ifndef MSL_PYTHON_API_H
#define MSL_PYTHON_API_H

#include "api.h"

#include <stddef.h>
#include <stdint.h>

#if defined(MSL_CORE_SHARED) && defined(__GNUC__)
#define MSL_PYTHON_API __attribute__((visibility("default")))
#else
#define MSL_PYTHON_API
#endif

#pragma pack(push, 1)
typedef struct MslPythonControllerPlayer {
  uint8_t A;
  uint8_t B;
  uint8_t X;
  uint8_t Y;
  uint8_t Z;
  uint8_t L;
  uint8_t R;
  uint8_t D_UP;
  float main_stick_x;
  float main_stick_y;
  float c_stick_x;
  float c_stick_y;
  float shoulder;
} MslPythonControllerPlayer;

typedef struct MslPythonControllerInput {
  MslPythonControllerPlayer p[MSL_MAX_PLAYERS];
} MslPythonControllerInput;
#pragma pack(pop)

/* Offline replay prefix reconstruction using the validation stream layout. */
MSL_PYTHON_API MslResult msl_python_replay_advance(MslBatch* batch, uint32_t lane,
    const void* header, const void* frames, uint32_t count,
    MslObservation* tail, uint32_t tail_count);
MSL_PYTHON_API MslResult msl_python_replay_step(MslBatch* batch, const void* frames,
    const uint8_t mask[], uint8_t replay_authority, MslObservation observations[],
    MslTerminal terminals[]);
MSL_PYTHON_API MslResult msl_python_contacts(const MslBatch* batch, uint8_t* out);
MSL_PYTHON_API MslResult msl_python_replay_branch(MslBatch* batch, uint32_t lane);

MSL_PYTHON_API int msl_python_controller_inputs(const MslPythonControllerInput* source,
                                                size_t source_stride, MslInput* output,
                                                size_t output_stride, uint32_t count);

#endif
