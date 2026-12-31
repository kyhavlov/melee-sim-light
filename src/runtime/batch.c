#include "runtime/batch_internal.h"

#include "runtime/observation.h"
#include "runtime/savestate.h"
#include "runtime/scalar.h"
#include "runtime/secondary.h"
#include "runtime/subsystem_profile.h"
#include "runtime/viewer.h"

#include <math.h>
#include <stddef.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { MSL_CORE_BATCH_MATCH_LIMIT = 16384 };

static _Atomic uint32_t msl_last_checkpoint_batch_id;

static inline int selected(const uint8_t* mask, size_t stride, uint32_t index)
{
    return mask == NULL || mask[(size_t) index * stride] != 0;
}

static const void* row_const(const void* rows, size_t stride, uint32_t index)
{
    return (const uint8_t*) rows + (size_t) index * stride;
}

static void* row_mutable(void* rows, size_t stride, uint32_t index)
{
    return (uint8_t*) rows + (size_t) index * stride;
}

static int supported_stage(uint32_t stage_id)
{
    return stage_id == MSL_STAGE_FOUNTAIN_OF_DREAMS ||
           stage_id == MSL_STAGE_POKEMON_STADIUM ||
           stage_id == MSL_STAGE_YOSHIS_STORY ||
           stage_id == MSL_STAGE_DREAM_LAND_N64 ||
           stage_id == MSL_STAGE_BATTLEFIELD ||
           stage_id == MSL_STAGE_FINAL_DESTINATION;
}

static int supported_character(uint8_t char_id)
{
    return char_id == MSL_CHARACTER_FOX ||
           char_id == MSL_CHARACTER_MEWTWO ||
           char_id == MSL_CHARACTER_GAMEWATCH ||
           char_id == MSL_CHARACTER_CAPTAIN_FALCON ||
           char_id == MSL_CHARACTER_SHEIK ||
           char_id == MSL_CHARACTER_PEACH ||
           char_id == MSL_CHARACTER_ICE_CLIMBERS ||
           char_id == MSL_CHARACTER_DONKEY_KONG ||
           char_id == MSL_CHARACTER_GANONDORF ||
           char_id == MSL_CHARACTER_YOSHI ||
           char_id == MSL_CHARACTER_BOWSER ||
           char_id == MSL_CHARACTER_PIKACHU ||
           char_id == MSL_CHARACTER_PICHU ||
           char_id == MSL_CHARACTER_KIRBY ||
           char_id == MSL_CHARACTER_SAMUS ||
           char_id == MSL_CHARACTER_NESS ||
           char_id == MSL_CHARACTER_LINK ||
           char_id == MSL_CHARACTER_YOUNG_LINK ||
           char_id == MSL_CHARACTER_JIGGLYPUFF ||
           char_id == MSL_CHARACTER_LUIGI ||
           char_id == MSL_CHARACTER_MARIO ||
           char_id == MSL_CHARACTER_DRMARIO ||
           char_id == MSL_CHARACTER_MARTH ||
           char_id == MSL_CHARACTER_ROY ||
           char_id == MSL_CHARACTER_ZELDA ||
           char_id == MSL_CHARACTER_FALCO;
}

static int valid_config(const MslCoreMatchConfig* config)
{
    uint8_t source_slots[MSL_CORE_MAX_PLAYERS];
    uint32_t player;
    if (config == NULL || !supported_stage(config->stage_id) ||
        (config->num_players < 2 || config->num_players > 4) ||
        !isfinite(config->match_damage_ratio) ||
        config->match_damage_ratio < 0.0F)
    {
        return 0;
    }
    for (player = 0; player < config->num_players; ++player) {
        uint8_t encoded = config->players[player].facing_and_port;
        uint8_t port = (encoded >> 1) & 7;
        uint32_t previous;
        source_slots[player] = port == 0 ? (uint8_t) player : (uint8_t) (port - 1);
        if (!supported_character(config->players[player].char_id) ||
            config->players[player].handicap > 9 ||
            config->players[player].start_percent > 150 ||
            (config->is_teams && config->players[player].team_id > 2) ||
            source_slots[player] >= MSL_CORE_MAX_PLAYERS || (encoded & 0xE0))
        {
            return 0;
        }
        for (previous = 0; previous < player; ++previous) {
            if (source_slots[previous] == source_slots[player]) {
                return 0;
            }
        }
    }
    return 1;
}

MslCoreResult msl_core_game_data_create(
    const char* data_root, MslCoreGameData** out_game_data)
{
    MslCoreGameData* game_data;
    if (data_root == NULL || data_root[0] == '\0' || out_game_data == NULL) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    *out_game_data = NULL;
    game_data = calloc(1, sizeof(*game_data));
    if (game_data == NULL) {
        return MSL_CORE_OUT_OF_MEMORY;
    }
    if (msl_core_game_data_init(game_data, data_root) != 0) {
        msl_core_game_data_deinit(game_data);
        free(game_data);
        return MSL_CORE_INVALID_STATE;
    }
    *out_game_data = game_data;
    return MSL_CORE_OK;
}

void msl_core_game_data_destroy(MslCoreGameData* game_data)
{
    if (game_data == NULL) {
        return;
    }
    msl_core_game_data_deinit(game_data);
    free(game_data);
}

MslCoreResult msl_core_batch_create(
    const MslCoreGameData* game_data, uint32_t match_count,
    MslCoreBatch** out_batch)
{
    MslCoreBatch* batch;
    size_t match_capacity;
    uint32_t i;
    if (game_data == NULL || out_batch == NULL || match_count == 0 ||
        match_count > MSL_CORE_BATCH_MATCH_LIMIT)
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    *out_batch = NULL;
    batch = calloc(1, sizeof(*batch));
    if (batch == NULL) {
        return MSL_CORE_OUT_OF_MEMORY;
    }
    batch->game_data = game_data;
    batch->match_count = match_count;
    batch->matches = calloc(match_count, sizeof(*batch->matches));
    batch->initialized = calloc(match_count, sizeof(*batch->initialized));
    batch->checkpoint_generations =
        calloc(match_count, sizeof(*batch->checkpoint_generations));
    batch->reset_index_capacity = 1;
    while (batch->reset_index_capacity < match_count * 2) {
        batch->reset_index_capacity *= 2;
    }
    batch->reset_index = calloc(batch->reset_index_capacity,
                                sizeof(*batch->reset_index));
    batch->scratch = calloc(1, sizeof(*batch->scratch));
    batch->match_arenas = msl_memory_map_match_arenas(match_count);
    if (batch->matches == NULL || batch->initialized == NULL ||
        batch->checkpoint_generations == NULL ||
        batch->reset_index == NULL || batch->match_arenas == NULL ||
        batch->scratch == NULL)
    {
        msl_core_batch_destroy(batch);
        return MSL_CORE_OUT_OF_MEMORY;
    }
    match_capacity = msl_memory_match_capacity();
    for (i = 0; i < match_count; ++i) {
        if (msl_core_match_storage_bind(
                &batch->matches[i],
                batch->match_arenas + (size_t) i * match_capacity,
                match_capacity, batch->scratch) != 0)
        {
            msl_core_batch_destroy(batch);
            return MSL_CORE_OUT_OF_MEMORY;
        }
    }
    uint32_t previous_id =
        atomic_load_explicit(&msl_last_checkpoint_batch_id, memory_order_relaxed);
    do {
        if (previous_id == UINT32_MAX) {
            msl_core_batch_destroy(batch);
            return MSL_CORE_OUT_OF_MEMORY;
        }
    } while (!atomic_compare_exchange_weak_explicit(
        &msl_last_checkpoint_batch_id, &previous_id, previous_id + 1,
        memory_order_relaxed, memory_order_relaxed));
    batch->checkpoint_id = previous_id + 1;
    *out_batch = batch;
    return MSL_CORE_OK;
}

void msl_core_batch_destroy(MslCoreBatch* batch)
{
    uint32_t i;
    if (batch == NULL) {
        return;
    }
    if (batch->matches != NULL) {
        for (i = 0; i < batch->match_count; ++i) {
            msl_core_match_destroy(&batch->matches[i]);
        }
    }
    msl_memory_unmap_match_arenas(batch->match_arenas, batch->match_count);
    free(batch->scratch);
    free(batch->reset_index);
    free(batch->checkpoint_generations);
    free(batch->initialized);
    free(batch->matches);
    free(batch);
}

static uint32_t hash_config(const MslCoreMatchConfig* config)
{
    const uint8_t* bytes = (const uint8_t*) config;
    uint32_t hash = UINT32_C(2166136261);
    size_t i;
    for (i = 0; i < sizeof(*config); ++i) {
        hash ^= bytes[i];
        hash *= UINT32_C(16777619);
    }
    return hash;
}

uint32_t msl_core_batch_match_count(const MslCoreBatch* batch)
{
    return batch != NULL ? batch->match_count : 0;
}

static MslCoreResult validate_mask(const MslCoreBatch* batch,
                                   const uint8_t* mask, size_t stride)
{
    if (batch == NULL || (mask != NULL && stride < sizeof(uint8_t))) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_reset_matches(
    MslCoreBatch* batch, const MslCoreMatchConfig* configs,
    size_t config_stride, const uint8_t* match_mask, size_t mask_stride)
{
    MslCoreInput previous = { 0 };
    uint32_t i;
    if (validate_mask(batch, match_mask, mask_stride) != MSL_CORE_OK ||
        configs == NULL || config_stride < sizeof(*configs))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < batch->match_count; ++i) {
        const MslCoreMatchConfig* config =
            row_const(configs, config_stride, i);
        if (selected(match_mask, mask_stride, i) && !valid_config(config)) {
            return MSL_CORE_INVALID_ARGUMENT;
        }
    }
    memset(batch->reset_index, 0,
           (size_t) batch->reset_index_capacity *
               sizeof(*batch->reset_index));
    for (i = 0; i < batch->match_count; ++i) {
        const MslCoreMatchConfig* config =
            row_const(configs, config_stride, i);
        if (selected(match_mask, mask_stride, i)) {
#ifdef MSL_WITH_EXTENSION
            MslResetState previous_state;
            msl_extension_before_reset(&batch->matches[i], &previous_state);
#endif
            uint32_t slot =
                hash_config(config) & (batch->reset_index_capacity - 1);
            uint32_t source = UINT32_MAX;
            while (batch->reset_index[slot] != 0) {
                uint32_t candidate = batch->reset_index[slot] - 1;
                if (memcmp(config, &batch->matches[candidate].config,
                           sizeof(*config)) == 0)
                {
                    source = candidate;
                    break;
                }
                slot = (slot + 1) & (batch->reset_index_capacity - 1);
            }
            ++batch->checkpoint_generations[i];
            if (source == UINT32_MAX) {
                if (msl_core_match_reset(&batch->matches[i], batch->game_data,
                                         config, &previous) != 0)
                {
                    return MSL_CORE_INVALID_STATE;
                }
                batch->reset_index[slot] = i + 1;
            } else {
                batch->matches[i].game_data = batch->game_data;
                if (msl_core_match_copy(&batch->matches[i],
                                        &batch->matches[source]) != 0)
                {
                    return MSL_CORE_INVALID_STATE;
                }
            }
            batch->initialized[i] = 1;
#ifdef MSL_WITH_EXTENSION
            msl_extension_after_reset(&batch->matches[i], &previous_state);
#endif
        }
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_set_max_frame(
    MslCoreBatch* batch, uint32_t index, int32_t max_frame)
{
    if (batch == NULL || index >= batch->match_count) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    if (!batch->initialized[index]) {
        return MSL_CORE_INVALID_STATE;
    }
    batch->matches[index].rules.max_frame = max_frame;
    return MSL_CORE_OK;
}

static bool match_frozen(MslCoreMatch* match)
{
#ifdef MSL_WITH_EXTENSION
    if (msl_extension_ended(match)) return true;
#endif
    return match->rules.ended || match->rules.truncated ||
           (match->rules.max_frame >= 0 && match->frame_id >= match->rules.max_frame);
}

static inline int msl_step_running_match(bool first, MslCoreMatch* match,
                                         const MslCoreInput* input,
                                         const MslInput* pads)
{
    static const MslCoreStageEvents no_stage_events = {0};
    // Freeze completed games at the batch boundary. The replay runner
    // can still step the scalar match through recorded tails.
    if (match_frozen(match)) {
#ifdef MSL_WITH_EXTENSION
        msl_extension_frozen(match);
#endif
        return 0;
    }
    return msl_core_match_step_contiguous(first, match, input, pads,
                                          match->random_seed, &no_stage_events);
}

// A window visits one lane at a time. Borrow just that lane for the
// ordinary reset/bootstrap path, so a reset never scans unrelated matches.
static MslResult reset_window_lane(const MslWindow* window, uint32_t i,
                                   MslObservation* observation)
{
    MslBatch lane = *window->owner;
    MslCoreBatch runtime = *lane.runtime;
    uint32_t index = 0;
    runtime.match_count = 1;
    runtime.matches += i;
    runtime.match_arenas += (size_t) i * msl_memory_match_capacity();
    runtime.initialized += i;
    runtime.checkpoint_generations += i;
    runtime.reset_index_capacity = 1;
    runtime.reset_index = &index;
    lane.runtime = &runtime;
    lane.size = 1;
    lane.configs += i;
    lane.inputs += i;
    lane.viewpoint_players += i;
    lane.step_mask += i;
    return msl_batch_reset(&lane, window->configs + i, NULL, observation);
}

// One owner stays bound until the window completes or a secondary chain
// needs the rest of a packet. A suspended lane still owns its current row.
// Publish it immediately after the chain completes, before the next input.
typedef struct MslFrameLane {
    uint32_t index, frame;
    bool reset;
#ifdef MSL_CHAIN_SIMD
    uint32_t frame_seed;
    u64 mask;
    bool suspended;
    MslBindings owner;
#endif
} MslFrameLane;

static inline __attribute__((always_inline)) MslCoreResult
msl_run_lane(MslCoreBatch* batch, uint32_t frames, const MslInput* inputs,
             const uint8_t* viewpoints, MslCoreObservation* observations,
             MslCoreTerminal* terminals, MslFrameLane* lane,
             const MslWindow* window, MslChainQueue* queue)
{
    uint32_t i = lane->index;
    MslCoreMatch* match = batch->matches + i;
    bool first = true;
#ifdef MSL_CHAIN_SIMD
    if (queue) {
        msl_switch_to(&lane->owner);
        if (!lane->suspended)
            msl_core_match_bind(match);
        first = false;
    }
#endif
    if (lane->frame == 0 && window && window->fresh
#ifdef MSL_CHAIN_SIMD
        && !lane->suspended
#endif
    ) {
        MslCoreTerminal initial;
        msl_core_match_write_terminal(match, -1, &initial);
        lane->reset = initial.done;
    }
    for (; lane->frame < frames; ++lane->frame) {
        size_t row = (size_t) lane->frame * batch->match_count + i;
        if (lane->frame + 1 < frames) {
            size_t next = row + batch->match_count;
            for (size_t j = 0; j < sizeof(*observations); j += 64)
                __builtin_prefetch((char*)&observations[next] + j, 1, 3);
            __builtin_prefetch(&terminals[next], 1, 3);
            __builtin_prefetch(&inputs[next], 0, 3);
        }
        bool step = !lane->reset && (!window || !window->mask || window->mask[row]);
        if (lane->reset) {
            MslResult result = reset_window_lane(window, i, &observations[row]);
            if (result != MSL_OK)
                return (MslCoreResult) result;
            first = true;
        } else if (step) {
#ifdef MSL_CHAIN_SIMD
            if (queue) {
                static const MslCoreStageEvents none = { 0 };
                if (first) {
                    msl_core_match_bind(match);
                    first = false;
                }
                if (lane->suspended) {
                    lane->suspended = false;
                } else if (match_frozen(match)) {
#ifdef MSL_WITH_EXTENSION
                    msl_extension_frozen(match);
#endif
                    goto publish;
                } else {
                    lane->frame_seed = match->random_seed;
                    if (msl_core_match_step_prepare(false, match, NULL,
                                                    inputs + row,
                                                    lane->frame_seed, &none))
                        return MSL_CORE_INVALID_STATE;
                    u64* mask = match->gobj.init_data.unk_2;
                    lane->mask = mask ? *mask : 0;
                    msl_run_gameplay(&match->gobj, lane->mask);
                    unsigned before = queue->count;
                    msl_chain_stage(&match->gobj, lane->mask, queue);
                    if (queue->count != before) {
                        lane->suspended = true;
                        return MSL_CORE_OK;
                    }
                }
                msl_run_secondary(&match->gobj, lane->mask);
                if (msl_core_match_step_finish(match, lane->frame_seed, &none))
                    return MSL_CORE_INVALID_STATE;
            } else
#endif
            {
                if (msl_step_running_match(first, match, NULL, inputs + row))
                    return MSL_CORE_INVALID_STATE;
                first = false;
            }
        }
#ifdef MSL_CHAIN_SIMD
    publish:
#endif
        if (!lane->reset && msl_core_match_write_observation(
                match, viewpoints[i], observations + row))
            return MSL_CORE_INVALID_STATE;
        msl_core_match_write_terminal(match, -1, terminals + row);
#ifdef MSL_WITH_EXTENSION
        if (window && window->extension_output)
            msl_extension_publish(match, window->extension_output, row, step);
#endif
        if (window && window->fresh) {
            window->fresh[row] = lane->reset;
            lane->reset = terminals[row].done;
        }
    }
    return MSL_CORE_OK;
}

#ifdef MSL_CHAIN_SIMD
enum { MSL_TILE = 6 };

static bool msl_has_solver(const MslCoreMatch* match)
{
    for (int i = 0; i < match->config.num_players; ++i) {
        if (match->config.players[i].char_id == MSL_CHARACTER_FOX)
            return true;
    }
    return false;
}

static MslCoreResult
msl_simulate_tile(MslCoreBatch* batch, uint32_t frames, const MslInput* inputs,
                  const uint8_t* viewpoints, MslCoreObservation* observations,
                  MslCoreTerminal* terminals, MslFrameLane* lanes,
                  unsigned width, const MslWindow* window)
{
    uintptr_t parent __attribute__((cleanup(msl_context_leave))) =
        (uintptr_t) &msl_bound;
    for (;;) {
        MslChainQueue queue;
        queue.count = 0;
        for (unsigned j = 0; j < width; ++j) {
            if (lanes[j].frame < frames) {
                MslCoreResult result = msl_run_lane(
                    batch, frames, inputs, viewpoints, observations,
                    terminals, lanes + j, window, &queue);
                if (result != MSL_CORE_OK)
                    return result;
            }
        }
        if (!queue.count)
            return MSL_CORE_OK;
        msl_chain_solve(&queue);
    }
}
#endif

MslCoreResult msl_core_batch_step_window(
    MslCoreBatch* batch, uint32_t frame_count, const MslInput* inputs,
    const uint8_t* viewpoints, MslCoreObservation* observations,
    MslCoreTerminal* terminals, const MslWindow* window)
{
    if (!batch || !frame_count || !inputs || !viewpoints || !observations ||
        !terminals || frame_count > SIZE_MAX / sizeof(*observations) / batch->match_count)
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0; i < batch->match_count; ++i) {
        if (!batch->initialized[i]) {
            return MSL_CORE_INVALID_STATE;
        }
        if (viewpoints[i] >= batch->matches[i].config.num_players) {
            return MSL_CORE_INVALID_ARGUMENT;
        }
    }
#ifdef MSL_CHAIN_SIMD
    MslFrameLane lanes[MSL_TILE];
    unsigned used = 0;
#endif
    for (uint32_t i = 0; i < batch->match_count; ++i) {
#ifdef MSL_WITH_EXTENSION
        if (window && window->lanes && !window->lanes[i])
            continue;
#endif
        MslCoreResult result;
#ifdef MSL_CHAIN_SIMD
        if (batch->match_count >= MSL_TILE && frame_count > 1 &&
            msl_has_solver(batch->matches + i))
        {
            MslFrameLane* lane = &lanes[used++];
            lane->index = i;
            lane->frame = 0;
            lane->suspended = false;
            lane->reset = false;
            if (used < MSL_TILE)
                continue;
            result = msl_simulate_tile(batch, frame_count, inputs, viewpoints,
                                       observations, terminals, lanes, used, window);
            used = 0;
        } else
#endif
        {
            MslFrameLane lane;
            lane.index = i;
            lane.frame = 0;
            lane.reset = false;
#ifdef MSL_CHAIN_SIMD
            lane.suspended = false;
#endif
            result = msl_run_lane(batch, frame_count, inputs, viewpoints,
                                  observations, terminals, &lane, window, NULL);
        }
        if (result != MSL_CORE_OK)
            return result;
    }
#ifdef MSL_CHAIN_SIMD
    if (used)
        return msl_simulate_tile(batch, frame_count, inputs, viewpoints,
                                 observations, terminals, lanes, used, window);
#endif
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_step_matches(
    MslCoreBatch* batch, const MslCoreInput* inputs, size_t input_stride,
    const uint8_t* match_mask, size_t mask_stride)
{
    uint32_t i;
#ifdef MSL_SUBSYSTEM_PROFILE
    uint64_t started = msl_profile_cycles();
#endif
    if (validate_mask(batch, match_mask, mask_stride) != MSL_CORE_OK ||
        inputs == NULL || input_stride < sizeof(*inputs))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i) && !batch->initialized[i]) {
            return MSL_CORE_INVALID_STATE;
        }
    }
    // Until an owner has a real cross-environment kernel, interleaving its
    // scalar source callbacks only evicts the current Match and republishes
    // the full hosted context. Keep one Match resident for its complete
    // source scheduler; later batch kernels can cut in at explicit owner
    // boundaries instead of paying a generic callback-grouping tax.
    // refs/melee/src/sysdolphin/baselib/gobj.c::HSD_GObj_80390CFC
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i)) {
            if (msl_step_running_match(true, &batch->matches[i],
                                       row_const(inputs, input_stride, i),
                                       NULL) != 0) {
                return MSL_CORE_INVALID_STATE;
            }
        }
    }
#ifdef MSL_SUBSYSTEM_PROFILE
    msl_profile_add(MSL_PROFILE_STEP,
                         msl_profile_cycles() - started);
#endif
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_write_state(
    const MslCoreBatch* batch, MslCoreCompare* output, size_t output_stride,
    const uint8_t* match_mask, size_t mask_stride)
{
    uint32_t i;
    if (validate_mask(batch, match_mask, mask_stride) != MSL_CORE_OK ||
        output == NULL || output_stride < sizeof(*output))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i)) {
            if (!batch->initialized[i]) {
                return MSL_CORE_INVALID_STATE;
            }
            memcpy(row_mutable(output, output_stride, i),
                   msl_core_match_output(&batch->matches[i]), sizeof(*output));
        }
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_write_terminal(
    const MslCoreBatch* batch, MslCoreTerminal* output, size_t output_stride,
    int32_t max_frame_id, const uint8_t* match_mask, size_t mask_stride)
{
    uint32_t i;
#ifdef MSL_SUBSYSTEM_PROFILE
    uint64_t started = msl_profile_cycles();
#endif
    if (validate_mask(batch, match_mask, mask_stride) != MSL_CORE_OK ||
        output == NULL || output_stride < sizeof(*output))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i)) {
            if (!batch->initialized[i]) {
                return MSL_CORE_INVALID_STATE;
            }
            msl_core_match_write_terminal(
                &batch->matches[i], max_frame_id,
                row_mutable(output, output_stride, i));
        }
    }
#ifdef MSL_SUBSYSTEM_PROFILE
    msl_profile_add(MSL_PROFILE_TERMINAL,
                         msl_profile_cycles() - started);
#endif
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_write_observation(
    const MslCoreBatch* batch, const uint8_t* viewpoint_players,
    size_t viewpoint_stride, MslCoreObservation* output,
    size_t output_stride, const uint8_t* match_mask, size_t mask_stride)
{
    uint32_t i;
#ifdef MSL_SUBSYSTEM_PROFILE
    uint64_t started = msl_profile_cycles();
#endif
    if (validate_mask(batch, match_mask, mask_stride) != MSL_CORE_OK ||
        viewpoint_players == NULL || viewpoint_stride < sizeof(uint8_t) ||
        output == NULL || output_stride < sizeof(*output))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i)) {
            uint8_t viewpoint = viewpoint_players[(size_t) i * viewpoint_stride];
            if (!batch->initialized[i]) {
                return MSL_CORE_INVALID_STATE;
            }
            if (viewpoint >= batch->matches[i].config.num_players) {
                return MSL_CORE_INVALID_ARGUMENT;
            }
        }
    }
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i)) {
            uint8_t viewpoint = viewpoint_players[(size_t) i * viewpoint_stride];
            if (msl_core_match_write_observation(
                    &batch->matches[i], viewpoint,
                    row_mutable(output, output_stride, i)) != 0)
            {
                return MSL_CORE_INVALID_STATE;
            }
        }
    }
#ifdef MSL_SUBSYSTEM_PROFILE
    msl_profile_add(MSL_PROFILE_OBSERVATION,
                         msl_profile_cycles() - started);
#endif
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_write_viewer(
    const MslCoreBatch* batch, MslCoreViewerState* output,
    size_t output_stride, const uint8_t* match_mask, size_t mask_stride)
{
    uint32_t i;
    if (validate_mask(batch, match_mask, mask_stride) != MSL_CORE_OK ||
        output == NULL || output_stride < sizeof(*output))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < batch->match_count; ++i) {
        if (selected(match_mask, mask_stride, i)) {
            if (!batch->initialized[i]) {
                return MSL_CORE_INVALID_STATE;
            }
            msl_core_match_write_viewer(&batch->matches[i],
                                        row_mutable(output, output_stride, i));
        }
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_copy_matches(
    MslCoreBatch* destination, const MslCoreBatch* source,
    const uint32_t* destination_indices, const uint32_t* source_indices,
    uint32_t count)
{
    uint32_t i;
    uint32_t j;
    if (destination == NULL || source == NULL ||
        (count != 0 &&
         (destination_indices == NULL || source_indices == NULL)))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (i = 0; i < count; ++i) {
        if (destination_indices[i] >= destination->match_count ||
            source_indices[i] >= source->match_count ||
            !source->initialized[source_indices[i]])
        {
            return MSL_CORE_INVALID_ARGUMENT;
        }
        if (destination == source &&
            destination_indices[i] != source_indices[i])
        {
            for (j = 0; j < count; ++j) {
                if (destination_indices[i] == source_indices[j]) {
                    return MSL_CORE_INVALID_ARGUMENT;
                }
            }
        }
    }
    for (i = 0; i < count; ++i) {
        MslCoreMatch* dst = &destination->matches[destination_indices[i]];
        const MslCoreMatch* src = &source->matches[source_indices[i]];
        if (dst != src) {
            ++destination->checkpoint_generations[destination_indices[i]];
            dst->game_data = destination->game_data;
            if (msl_core_match_copy(dst, src) != 0) {
                return MSL_CORE_INCOMPATIBLE;
            }
        }
        destination->initialized[destination_indices[i]] = 1;
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_match_save_size(
    const MslCoreBatch* batch, uint32_t match_index, size_t* required_size)
{
    if (batch == NULL || required_size == NULL ||
        match_index >= batch->match_count)
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    if (!batch->initialized[match_index]) {
        return MSL_CORE_INVALID_STATE;
    }
    *required_size = msl_core_match_save_size(&batch->matches[match_index]);
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_save_match(
    const MslCoreBatch* batch, uint32_t match_index, void* buffer,
    size_t buffer_size, size_t* written)
{
    if (batch == NULL || buffer == NULL || match_index >= batch->match_count) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    if (!batch->initialized[match_index]) {
        return MSL_CORE_INVALID_STATE;
    }
    return msl_core_match_save(&batch->matches[match_index], buffer,
                               buffer_size, written) == 0
               ? MSL_CORE_OK
               : MSL_CORE_INVALID_ARGUMENT;
}

MslCoreResult msl_core_batch_restore_match(
    MslCoreBatch* batch, uint32_t match_index, const void* buffer,
    size_t buffer_size)
{
    MslCoreMatch* match;
    if (batch == NULL || buffer == NULL || match_index >= batch->match_count) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    match = &batch->matches[match_index];
    ++batch->checkpoint_generations[match_index];
    match->game_data = batch->game_data;
    if (msl_core_match_restore(match, buffer, buffer_size) != 0) {
        return MSL_CORE_INCOMPATIBLE;
    }
    batch->initialized[match_index] = 1;
    return MSL_CORE_OK;
}

typedef struct MslCheckpointHeader {
    uint64_t generation;
    uint32_t batch_id;
    uint16_t match_index;
    uint16_t full;
} MslCheckpointHeader;

static inline uint32_t msl_checkpoint_page_count(size_t capacity)
{
    return (uint32_t) ((capacity + MSL_CORE_CHECKPOINT_PAGE - 1) /
                       MSL_CORE_CHECKPOINT_PAGE);
}

static inline size_t msl_checkpoint_match_offset(uint32_t arena_pages)
{
    return sizeof(MslCheckpointHeader) + (arena_pages + 7) / 8;
}

static inline size_t msl_checkpoint_size(size_t capacity)
{
    return msl_checkpoint_match_offset(msl_checkpoint_page_count(capacity)) +
           sizeof(MslCoreMatch) + capacity;
}

static inline int msl_checkpoint_buffer_valid(const MslCoreBatch* batch,
                                              uint32_t match_index,
                                              const void* buffer,
                                              size_t buffer_size)
{
    return batch != NULL && buffer != NULL &&
           match_index < batch->match_count &&
           batch->initialized[match_index] &&
           buffer_size == msl_checkpoint_size(
                              batch->matches[match_index].memory.capacity);
}

static inline int msl_checkpoint_header_valid(const MslCheckpointHeader* header,
                                              const MslCoreBatch* batch,
                                              uint32_t match_index)
{
    return header->batch_id == batch->checkpoint_id &&
           header->match_index == match_index &&
           header->generation == batch->checkpoint_generations[match_index] &&
           header->full <= 1;
}

static inline int msl_checkpoint_overlaps(const void* first, size_t first_size,
                                          const void* second, size_t second_size)
{
    uintptr_t a = (uintptr_t) first;
    uintptr_t b = (uintptr_t) second;
    return first_size != 0 && second_size != 0 &&
           (a <= b ? b - a < first_size : a - b < second_size);
}

static int msl_checkpoint_pages_valid(const uint32_t* pages,
                                      uint32_t page_count, uint32_t arena_pages,
                                      const uint8_t* coverage)
{
    if (pages == NULL) {
        return page_count == 0 && coverage == NULL;
    }
    if (page_count > arena_pages ||
        (uintptr_t) pages % _Alignof(uint32_t) != 0)
    {
        return 0;
    }
    for (uint32_t i = 0; i < page_count; ++i) {
        uint32_t page = pages[i];
        if (page >= arena_pages ||
            (coverage != NULL && !(coverage[page / 8] & (1u << (page % 8)))))
        {
            return 0;
        }
    }
    return 1;
}

static void msl_checkpoint_copy_pages(uint8_t* destination,
                                      const uint8_t* source, size_t capacity,
                                      const uint32_t* pages, uint32_t page_count,
                                      uint8_t* coverage)
{
    if (pages == NULL) {
        memcpy(destination, source, capacity);
        return;
    }
    for (uint32_t i = 0; i < page_count; ++i) {
        uint32_t page = pages[i];
        size_t offset = (size_t) page * MSL_CORE_CHECKPOINT_PAGE;
        size_t size = capacity - offset < MSL_CORE_CHECKPOINT_PAGE
                          ? capacity - offset
                          : MSL_CORE_CHECKPOINT_PAGE;
        memcpy(destination + offset, source + offset, size);
        if (coverage != NULL) {
            coverage[page / 8] |= 1u << (page % 8);
        }
    }
}

MslCoreResult msl_core_batch_checkpoint_size(
    const MslCoreBatch* batch, uint32_t match_index, size_t* required_size)
{
    if (batch == NULL || required_size == NULL ||
        match_index >= batch->match_count)
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    if (!batch->initialized[match_index]) {
        return MSL_CORE_INVALID_STATE;
    }
    *required_size =
        msl_checkpoint_size(batch->matches[match_index].memory.capacity);
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_checkpoint(
    const MslCoreBatch* batch, uint32_t match_index, void* buffer,
    size_t buffer_size, const uint32_t* pages, uint32_t page_count)
{
    if (!msl_checkpoint_buffer_valid(batch, match_index, buffer, buffer_size)) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    const MslCoreMatch* match = &batch->matches[match_index];
    uint32_t arena_pages = msl_checkpoint_page_count(match->memory.capacity);
    if (!msl_checkpoint_pages_valid(pages, page_count, arena_pages, NULL) ||
        msl_checkpoint_overlaps(buffer, buffer_size, pages,
                                page_count * sizeof(*pages)))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }

    MslCheckpointHeader header = {
        .generation = batch->checkpoint_generations[match_index],
        .batch_id = batch->checkpoint_id,
        .match_index = (uint16_t) match_index,
        .full = pages == NULL,
    };
    uint8_t* coverage = (uint8_t*) buffer + sizeof(header);
    size_t match_offset = msl_checkpoint_match_offset(arena_pages);
    uint8_t* saved_match = (uint8_t*) buffer + match_offset;
    memcpy(buffer, &header, sizeof(header));
    memset(coverage, 0, match_offset - sizeof(header));
    memcpy(saved_match, match, sizeof(*match));
    msl_checkpoint_copy_pages(saved_match + sizeof(*match), match->memory.arena,
                              match->memory.capacity, pages, page_count,
                              coverage);
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_rollback(
    MslCoreBatch* batch, uint32_t match_index, const void* buffer,
    size_t buffer_size, const uint32_t* pages, uint32_t page_count)
{
    if (!msl_checkpoint_buffer_valid(batch, match_index, buffer, buffer_size)) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    MslCoreMatch* match = &batch->matches[match_index];
    uint32_t arena_pages = msl_checkpoint_page_count(match->memory.capacity);
    const uint8_t* saved_match =
        (const uint8_t*) buffer + msl_checkpoint_match_offset(arena_pages);
    MslCheckpointHeader header;
    const uint8_t* arena;
    memcpy(&header, buffer, sizeof(header));
    memcpy(&arena, saved_match + offsetof(MslCoreMatch, memory.arena),
           sizeof(arena));
    if (!msl_checkpoint_header_valid(&header, batch, match_index) ||
        arena != match->memory.arena)
    {
        return MSL_CORE_INVALID_STATE;
    }
    const uint8_t* coverage =
        header.full ? NULL : (const uint8_t*) buffer + sizeof(header);
    if (!msl_checkpoint_pages_valid(pages, page_count, arena_pages, coverage)) {
        return MSL_CORE_INVALID_ARGUMENT;
    }

    msl_checkpoint_copy_pages(match->memory.arena, saved_match + sizeof(*match),
                              match->memory.capacity, pages, page_count, NULL);
    memcpy(match, saved_match, sizeof(*match));
    match->memory.scratch = batch->scratch;
    msl_core_bind_match(match);
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_diff_pages(
    const MslCoreBatch* batch, uint32_t match_index, const void* buffer,
    size_t buffer_size, uint8_t* page_flags, uint32_t flag_count)
{
    if (page_flags == NULL ||
        !msl_checkpoint_buffer_valid(batch, match_index, buffer, buffer_size) ||
        msl_checkpoint_overlaps(buffer, buffer_size, page_flags, flag_count))
    {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    MslCheckpointHeader header;
    memcpy(&header, buffer, sizeof(header));
    if (!msl_checkpoint_header_valid(&header, batch, match_index) ||
        !header.full)
    {
        return MSL_CORE_INVALID_STATE;
    }
    const MslCoreMatch* match = &batch->matches[match_index];
    size_t capacity = match->memory.capacity;
    uint32_t arena_pages = msl_checkpoint_page_count(capacity);
    const uint8_t* saved = (const uint8_t*) buffer +
                           msl_checkpoint_match_offset(arena_pages) +
                           sizeof(*match);
    for (uint32_t page = 0; page < flag_count && page < arena_pages; ++page) {
        size_t offset = (size_t) page * MSL_CORE_CHECKPOINT_PAGE;
        size_t size = capacity - offset < MSL_CORE_CHECKPOINT_PAGE
                          ? capacity - offset
                          : MSL_CORE_CHECKPOINT_PAGE;
        page_flags[page] =
            memcmp(match->memory.arena + offset, saved + offset, size) != 0;
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_truncate(MslCoreBatch* batch, const uint8_t* mask)
{
    if (!batch || !mask) return MSL_CORE_INVALID_ARGUMENT;
    for (unsigned i = 0; i < batch->match_count; ++i) {
        if (mask[i] && !batch->initialized[i]) return MSL_CORE_INVALID_STATE;
    }
    for (unsigned i = 0; i < batch->match_count; ++i) {
        if (mask[i] && !match_frozen(&batch->matches[i])) {
            batch->matches[i].rules.truncated = true;
        }
    }
    return MSL_CORE_OK;
}

#ifdef MSL_CORE_SHARED
MslCoreResult msl_core_batch_replay_advance(MslCoreBatch* batch, uint32_t lane,
    const MslCoreStreamJobHeader* header, const MslCoreStreamFrame* frames,
    uint32_t count, uint8_t viewpoint, MslCoreObservation* tail, uint32_t tail_count)
{
    MslCoreMatch* match;
    if (batch == NULL || lane >= batch->match_count || frames == NULL ||
        tail_count > count || (tail_count && tail == NULL)) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    match = &batch->matches[lane];
    if (header != NULL) {
        MslCoreMatchConfig config;
        msl_core_decode_match_config(&config, (const uint8_t*)&header->config);
        if (!valid_config(&config) ||
            msl_core_match_reset(match, batch->game_data, &config, &header->previous)) {
            return MSL_CORE_INVALID_STATE;
        }
        ++batch->checkpoint_generations[lane];
        batch->initialized[lane] = 1;
    }
    if (!batch->initialized[lane]) {
        return MSL_CORE_INVALID_STATE;
    }
    for (uint32_t i = 0; i < count; ++i) {
        MslCoreStageEvents events;
        msl_core_decode_stage_events(&events, (const uint8_t*)&frames[i].stage_events);
        uint32_t frame_seed = msl_core_get_le32(&frames[i].frame_pre_random_seed);
        if (msl_core_match_step(match, &frames[i].input, frame_seed, &events)) {
            return MSL_CORE_INVALID_STATE;
        }
        if (i >= count - tail_count &&
            msl_core_match_write_observation(match, viewpoint, &tail[i - (count - tail_count)])) {
            return MSL_CORE_INVALID_STATE;
        }
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_replay_step(MslCoreBatch* batch,
    const MslCoreStreamFrame* frames, const uint8_t* mask, uint8_t replay_authority)
{
    if (batch == NULL || frames == NULL || mask == NULL) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    for (uint32_t lane = 0; lane < batch->match_count; ++lane) {
        if (!mask[lane]) {
            continue;
        }
        if (!batch->initialized[lane]) {
            return MSL_CORE_INVALID_STATE;
        }
        MslCoreMatch* match = &batch->matches[lane];
        // Playback can have recorded tails. Live branches stop like ordinary matches.
        if (!replay_authority && match_frozen(match)) {
#ifdef MSL_WITH_EXTENSION
            msl_extension_frozen(match);
#endif
            continue;
        }
        MslCoreStageEvents events = { 0 };
        uint32_t frame_seed = match->random_seed;
        if (replay_authority) {
            frame_seed = msl_core_get_le32(&frames[lane].frame_pre_random_seed);
            msl_core_decode_stage_events(&events, (const uint8_t*)&frames[lane].stage_events);
        }
        if (msl_core_match_step(match, &frames[lane].input, frame_seed, &events)) {
            return MSL_CORE_INVALID_STATE;
        }
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_contacts(const MslCoreBatch* batch, uint8_t* out)
{
    if (batch == NULL || out == NULL) { return MSL_CORE_INVALID_ARGUMENT; }
    for (uint32_t i = 0; i < batch->match_count; ++i) {
        if (!batch->initialized[i]) { return MSL_CORE_INVALID_STATE; }
        const MslCoreCompare* frame = msl_core_match_output(&batch->matches[i]);
        memcpy(out, frame->last_hit_by, MSL_CORE_MAX_PLAYERS);
        out += MSL_CORE_MAX_PLAYERS;
        memcpy(out, frame->combo_count, MSL_CORE_MAX_PLAYERS);
        out += MSL_CORE_MAX_PLAYERS;
    }
    return MSL_CORE_OK;
}

MslCoreResult msl_core_batch_replay_branch(MslCoreBatch* batch, uint32_t lane)
{
    if (batch == NULL || lane >= batch->match_count || !batch->initialized[lane]) {
        return MSL_CORE_INVALID_ARGUMENT;
    }
    batch->matches[lane].slippi.stage_event_streams = 0;
    return MSL_CORE_OK;
}
#endif
