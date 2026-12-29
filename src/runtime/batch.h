#ifndef MSL_CORE_RUNTIME_BATCH_H
#define MSL_CORE_RUNTIME_BATCH_H

#include "runtime/wire.h"

#include <stddef.h>
#include <stdint.h>

typedef struct MslCoreGameData MslCoreGameData;
typedef struct MslCoreBatch MslCoreBatch;
typedef MslCoreCompare MslCoreState;

typedef enum MslCoreResult {
    MSL_CORE_OK = 0,
    MSL_CORE_INVALID_ARGUMENT = 1,
    MSL_CORE_OUT_OF_MEMORY = 2,
    MSL_CORE_INVALID_STATE = 3,
    MSL_CORE_INCOMPATIBLE = 4,
} MslCoreResult;

MslCoreResult msl_core_game_data_create(
    const char* data_root, MslCoreGameData** out_game_data);
void msl_core_game_data_destroy(MslCoreGameData* game_data);

MslCoreResult msl_core_batch_create(
    const MslCoreGameData* game_data, uint32_t match_count,
    MslCoreBatch** out_batch);
void msl_core_batch_destroy(MslCoreBatch* batch);
uint32_t msl_core_batch_match_count(const MslCoreBatch* batch);

MslCoreResult msl_core_batch_reset_matches(
    MslCoreBatch* batch, const MslCoreMatchConfig* configs,
    size_t config_stride, const uint8_t* match_mask, size_t mask_stride);
MslCoreResult msl_core_batch_set_max_frame(
    MslCoreBatch* batch, uint32_t index, int32_t max_frame);
static inline void msl_core_translate_input(MslCoreInput* dst, const MslInput* src)
{
    // Public pads have no replay overrides for post-clamp axes.
    *dst = (MslCoreInput) { 0 };
    for (uint32_t i = 0; i < MSL_MAX_PLAYERS; ++i) {
        dst->p[i].buttons = src->players[i].buttons;
        dst->p[i].main_x = src->players[i].main_x;
        dst->p[i].main_y = src->players[i].main_y;
        dst->p[i].c_x = src->players[i].c_x;
        dst->p[i].c_y = src->players[i].c_y;
        dst->p[i].l = src->players[i].l;
        dst->p[i].r = src->players[i].r;
    }
}

MslCoreResult msl_core_batch_step_window(
    MslCoreBatch* batch, uint32_t frame_count, const MslInput* inputs,
    const uint8_t* viewpoints, MslCoreObservation* observations,
    MslCoreTerminal* terminals);
MslCoreResult msl_core_batch_step_matches(
    MslCoreBatch* batch, const MslCoreInput* inputs, size_t input_stride,
    const uint8_t* match_mask, size_t mask_stride);
MslCoreResult msl_core_batch_write_state(
    const MslCoreBatch* batch, MslCoreCompare* output, size_t output_stride,
    const uint8_t* match_mask, size_t mask_stride);
MslCoreResult msl_core_batch_write_observation(
    const MslCoreBatch* batch, const uint8_t* viewpoint_players,
    size_t viewpoint_stride, MslCoreObservation* output,
    size_t output_stride, const uint8_t* match_mask, size_t mask_stride);
MslCoreResult msl_core_batch_write_terminal(
    const MslCoreBatch* batch, MslCoreTerminal* output, size_t output_stride,
    int32_t max_frame_id, const uint8_t* match_mask, size_t mask_stride);
MslCoreResult msl_core_batch_write_viewer(
    const MslCoreBatch* batch, MslCoreViewerState* output,
    size_t output_stride, const uint8_t* match_mask, size_t mask_stride);

MslCoreResult msl_core_batch_copy_matches(
    MslCoreBatch* destination, const MslCoreBatch* source,
    const uint32_t* destination_indices, const uint32_t* source_indices,
    uint32_t count);
MslCoreResult msl_core_batch_match_save_size(
    const MslCoreBatch* batch, uint32_t match_index, size_t* required_size);
MslCoreResult msl_core_batch_save_match(
    const MslCoreBatch* batch, uint32_t match_index, void* buffer,
    size_t buffer_size, size_t* written);
MslCoreResult msl_core_batch_restore_match(
    MslCoreBatch* batch, uint32_t match_index, const void* buffer,
    size_t buffer_size);

#define MSL_CORE_CHECKPOINT_PAGE 4096u

// In-place checkpoints belong to one match generation. A NULL page list
// captures or restores the whole arena. See src/api.h for the buffer contract.
MslCoreResult msl_core_batch_checkpoint_size(
    const MslCoreBatch* batch, uint32_t match_index, size_t* required_size);
MslCoreResult msl_core_batch_checkpoint(
    const MslCoreBatch* batch, uint32_t match_index, void* buffer,
    size_t buffer_size, const uint32_t* pages, uint32_t page_count);
MslCoreResult msl_core_batch_rollback(
    MslCoreBatch* batch, uint32_t match_index, const void* buffer,
    size_t buffer_size, const uint32_t* pages, uint32_t page_count);
MslCoreResult msl_core_batch_diff_pages(
    const MslCoreBatch* batch, uint32_t match_index, const void* buffer,
    size_t buffer_size, uint8_t* page_flags, uint32_t flag_count);

#endif
