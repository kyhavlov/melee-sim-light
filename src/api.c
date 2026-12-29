#include "api.h"

#include "runtime/batch_internal.h"
#include "runtime/context.h"
#ifdef MSL_WITH_EXTENSION
#include "runtime/extension.h"
#endif
#ifdef MSL_CORE_SHARED
#include "python_api.h"
#endif

#include <math.h>
#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
#include <pthread.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  MSL_BATCH_LIMIT = 16384,
  MSL_SAVE_MAGIC = 0x31564E45,
  MSL_SAVE_VERSION = 2,
};

typedef struct MslSaveHeader {
  uint32_t magic;
  uint32_t version;
  uint32_t payload_size;
  uint8_t viewpoint_player;
  uint8_t _reserved[3];
} MslSaveHeader;

_Static_assert(MSL_OK == MSL_CORE_OK, "result values must agree");
_Static_assert(MSL_CHECKPOINT_PAGE_SIZE == MSL_CORE_CHECKPOINT_PAGE, "page sizes must agree");
_Static_assert(MSL_INCOMPATIBLE == MSL_CORE_INCOMPATIBLE, "result values must agree");
_Static_assert(sizeof(MslPlayerConfig) == 7, "MslPlayerConfig layout");
_Static_assert(sizeof(MslMatchConfig) == 52, "MslMatchConfig layout");
_Static_assert(sizeof(MslInputPlayer) == 8, "MslInputPlayer layout");
_Static_assert(sizeof(MslInput) == 32, "MslInput layout");
_Static_assert(sizeof(MslItem) == 48, "MslItem layout");
_Static_assert(sizeof(MslObservationStored) == 8, "MslObservationStored layout");
_Static_assert(offsetof(MslObservationPlayer, stored) == 64, "MslObservationPlayer stored offset");
_Static_assert(sizeof(MslObservation) == 1372, "MslObservation layout");
_Static_assert(sizeof(MslTerminal) == 16, "MslTerminal layout");
_Static_assert(sizeof(MslSaveHeader) == 16, "MslSaveHeader layout");

uint32_t msl_abi_version(void) { return MSL_ABI_VERSION; }

static MslResult public_result(MslCoreResult result) { return (MslResult)result; }

static int supported_stage(uint32_t stage) {
  return stage == MSL_STAGE_FOUNTAIN_OF_DREAMS || stage == MSL_STAGE_POKEMON_STADIUM ||
         stage == MSL_STAGE_YOSHIS_STORY || stage == MSL_STAGE_DREAM_LAND_N64 ||
         stage == MSL_STAGE_BATTLEFIELD || stage == MSL_STAGE_FINAL_DESTINATION;
}

static int supported_character(uint8_t character) {
  return character == MSL_CHARACTER_MARIO || character == MSL_CHARACTER_DRMARIO ||
         character == MSL_CHARACTER_FOX ||
         character == MSL_CHARACTER_MEWTWO ||
         character == MSL_CHARACTER_GAMEWATCH ||
         character == MSL_CHARACTER_CAPTAIN_FALCON ||
         character == MSL_CHARACTER_SHEIK || character == MSL_CHARACTER_PEACH ||
         character == MSL_CHARACTER_ICE_CLIMBERS ||
         character == MSL_CHARACTER_DONKEY_KONG ||
         character == MSL_CHARACTER_GANONDORF ||
         character == MSL_CHARACTER_YOSHI ||
         character == MSL_CHARACTER_BOWSER ||
         character == MSL_CHARACTER_PIKACHU ||
         character == MSL_CHARACTER_PICHU ||
         character == MSL_CHARACTER_KIRBY ||
         character == MSL_CHARACTER_SAMUS ||
         character == MSL_CHARACTER_NESS ||
         character == MSL_CHARACTER_LINK ||
         character == MSL_CHARACTER_YOUNG_LINK ||
         character == MSL_CHARACTER_JIGGLYPUFF || character == MSL_CHARACTER_LUIGI ||
         character == MSL_CHARACTER_MARTH ||
         character == MSL_CHARACTER_ROY ||
         character == MSL_CHARACTER_ZELDA || character == MSL_CHARACTER_FALCO;
}

int msl_translate_config(const MslMatchConfig* source, MslCoreMatchConfig* target) {
  uint8_t ports[MSL_MAX_PLAYERS];
  uint32_t player;

  if (source == NULL || target == NULL || !supported_stage(source->stage) ||
      (source->num_players < 2 || source->num_players > 4) || !isfinite(source->damage_ratio) ||
      source->damage_ratio <= 0.0F || source->stocks == 0 ||
      source->viewpoint_player >= source->num_players || source->is_teams > 1 ||
      source->friendly_fire > 1 || source->ucf_cardinals > 1 ||
      source->allow_wobbling > MSL_WOBBLING_PREVENT || source->stadium_transformations > 1) {
    return -1;
  }

  memset(target, 0, sizeof(*target));
  target->stage_id = source->stage;
  target->stage_flags = source->stadium_transformations ? MSL_STAGE_STADIUM_TRANSFORMATIONS : 0;
  target->frame_id = -124;
  target->frame_pre_random_seed = source->random_seed;
  target->initial_random_seed = source->random_seed;
  target->match_damage_ratio = source->damage_ratio;
  target->num_players = source->num_players;
  target->is_teams = source->is_teams;
  target->friendly_fire = source->friendly_fire;
  target->stock_count = source->stocks;
  target->arithmetic_flags = MSL_ARITHMETIC_LEGACY_FNMSUBS;
  target->brawl_offscreen_damage = MSL_OFFSCREEN_FIGHTER_POS;
  target->freeze_dead_up_fall_physics = 1;
  target->whispy_dead_fighter_fix = 1;
  target->replay_flags = MSL_PATCH_FREEZE_GLITCH_FIX;
  target->ucf_cardinals_1_0_enabled = source->ucf_cardinals;
  target->ucf_shield_sdi_enabled = 1;
  target->ucf_sdi_enabled = 1;
  target->ucf_shield_drop_extended_enabled = 1;
  target->ucf_shield_drop_profile = MSL_UCF_SHIELD_DROP_084;
  const int allow_wobbling = source->allow_wobbling == MSL_WOBBLING_DEFAULT
                                 ? source->num_players == 4
                                 : source->allow_wobbling == MSL_WOBBLING_ALLOW;
  if (allow_wobbling) {
    target->replay_flags |= MSL_PATCH_ALLOW_WOBBLING;
  }

  for (player = 0; player < source->num_players; ++player) {
    const MslPlayerConfig* src = &source->players[player];
    MslCoreMatchPlayerConfig* dst = &target->players[player];
    uint8_t port;
    uint32_t previous;

    if (!supported_character(src->character) || src->team < MSL_TEAM_AUTO || src->team > 2 ||
        src->facing < MSL_FACING_LEFT || src->facing > MSL_FACING_RIGHT ||
        src->controller_port < MSL_CONTROLLER_PORT_AUTO ||
        src->controller_port >= MSL_MAX_PLAYERS || src->handicap < 1 || src->handicap > 9 ||
        src->start_percent > 150) {
      return -1;
    }

    port = src->controller_port == MSL_CONTROLLER_PORT_AUTO ? (uint8_t)player
                                                            : (uint8_t)src->controller_port;
    for (previous = 0; previous < player; ++previous) {
      if (ports[previous] == port) {
        return -1;
      }
    }
    ports[player] = port;
    dst->char_id = src->character;
    dst->team_id =
        src->team == MSL_TEAM_AUTO
            ? (source->is_teams ? (uint8_t)(player >= source->num_players / 2) : (uint8_t)player)
            : (uint8_t)src->team;
    dst->facing_and_port =
        (uint8_t)((src->facing == MSL_FACING_AUTO ? MSL_FACING_AUTO_FLAG
                                               : src->facing == MSL_FACING_RIGHT) |
                  ((port + 1) << 1));
    dst->costume_id = src->costume;
    dst->handicap = src->handicap;
    dst->start_percent = src->start_percent;
  }
  return 0;
}

static void translate_inputs(MslBatch* batch, const MslInput inputs[]) {
  for (uint32_t env = 0; env < batch->size; ++env) {
    msl_core_translate_input(&batch->inputs[env], &inputs[env]);
  }
}

const char* msl_result_string(MslResult result) {
  switch (result) {
    case MSL_OK:
      return "ok";
    case MSL_INVALID_ARGUMENT:
      return "invalid argument";
    case MSL_OUT_OF_MEMORY:
      return "out of memory";
    case MSL_INVALID_STATE:
      return "invalid simulator state";
    case MSL_INCOMPATIBLE:
      return "incompatible data or savestate";
    default:
      return "unknown error";
  }
}

MslMatchConfig msl_match_config_default(void) {
  MslMatchConfig config;
  uint32_t player;

  memset(&config, 0, sizeof(config));
  config.stage = MSL_STAGE_FINAL_DESTINATION;
  config.random_seed = 1;
  config.max_frame = 8 * 60 * 60;
  config.damage_ratio = 1.0F;
  config.num_players = 2;
  config.stocks = 4;
  for (player = 0; player < MSL_MAX_PLAYERS; ++player) {
    config.players[player].character = player & 1 ? MSL_CHARACTER_FALCO : MSL_CHARACTER_FOX;
    config.players[player].team = MSL_TEAM_AUTO;
    config.players[player].facing = MSL_FACING_AUTO;
    config.players[player].controller_port = MSL_CONTROLLER_PORT_AUTO;
    config.players[player].handicap = 9;
  }
  return config;
}

// Immutable game data is loaded once per process and shared by every batch
// (and by processes forked after msl_game_data_acquire). One data root per
// process: the runtime binds a single game-data context per thread.
static struct {
  MslCoreGameData* data;
  char raw_root[1024];
  uint32_t references;
} shared_game_data;

#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
static pthread_mutex_t msl_game_data_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t msl_game_data_fork_once = PTHREAD_ONCE_INIT;

static void msl_game_data_fork_prepare(void) { pthread_mutex_lock(&msl_game_data_mutex); }
static void msl_game_data_fork_resume(void) { pthread_mutex_unlock(&msl_game_data_mutex); }

static void msl_game_data_register_fork(void) {
  if (pthread_atfork(msl_game_data_fork_prepare, msl_game_data_fork_resume,
                     msl_game_data_fork_resume) != 0) {
    abort();
  }
}

static void msl_game_data_lock(void) {
  pthread_once(&msl_game_data_fork_once, msl_game_data_register_fork);
  pthread_mutex_lock(&msl_game_data_mutex);
}

static void msl_game_data_unlock(void) { pthread_mutex_unlock(&msl_game_data_mutex); }
#else
static void msl_game_data_lock(void) {}
static void msl_game_data_unlock(void) {}
#endif

static MslResult resolve_raw_root(const char* data_root, char* raw_root, size_t capacity) {
  size_t root_length;
  char* resolved;

  if (data_root == NULL || data_root[0] == '\0') {
    return MSL_INVALID_ARGUMENT;
  }
  root_length = strlen(data_root);
  if (root_length >= capacity) {
    return MSL_INVALID_ARGUMENT;
  }
  while (root_length > 1 && data_root[root_length - 1] == '/') {
    --root_length;
  }
  memcpy(raw_root, data_root, root_length);
  raw_root[root_length] = '\0';
  if (!((root_length == 3 && strcmp(raw_root, "raw") == 0) ||
        (root_length >= 4 && strcmp(raw_root + root_length - 4, "/raw") == 0))) {
    if (root_length + sizeof("/raw") > capacity) {
      return MSL_INVALID_ARGUMENT;
    }
    memcpy(raw_root + root_length, "/raw", sizeof("/raw"));
  }
  resolved = realpath(raw_root, NULL);
  if (resolved == NULL) {
    return MSL_INVALID_STATE;
  }
  if (strlen(resolved) >= capacity) {
    free(resolved);
    return MSL_INVALID_ARGUMENT;
  }
  strcpy(raw_root, resolved);
  free(resolved);
  return MSL_OK;
}

static MslResult acquire_game_data(const char* data_root, MslCoreGameData** out_game_data) {
  char raw_root[sizeof(shared_game_data.raw_root)];
  MslResult result;
  MslCoreResult core_result;

  result = resolve_raw_root(data_root, raw_root, sizeof(raw_root));
  if (result != MSL_OK) {
    return result;
  }
  msl_game_data_lock();
  if (shared_game_data.data != NULL) {
    if (strcmp(shared_game_data.raw_root, raw_root) != 0) {
      result = MSL_INVALID_STATE;
    } else {
      ++shared_game_data.references;
      *out_game_data = shared_game_data.data;
    }
  } else {
    core_result = msl_core_game_data_create(raw_root, &shared_game_data.data);
    result = public_result(core_result);
    if (core_result == MSL_CORE_OK) {
      memcpy(shared_game_data.raw_root, raw_root, strlen(raw_root) + 1);
      shared_game_data.references = 1;
      *out_game_data = shared_game_data.data;
    }
  }
  msl_game_data_unlock();
  return result;
}

static void release_game_data(void) {
  msl_game_data_lock();
  if (shared_game_data.data != NULL && --shared_game_data.references == 0) {
    msl_core_game_data_destroy(shared_game_data.data);
    memset(&shared_game_data, 0, sizeof(shared_game_data));
  }
  msl_game_data_unlock();
}

MslResult msl_game_data_acquire(const char* data_root) {
  MSL_RUNTIME_ENTRY();
  MslCoreGameData* game_data;
  return acquire_game_data(data_root, &game_data);
}

void msl_game_data_release(void) {
  MSL_RUNTIME_ENTRY();
  release_game_data();
}

uint32_t msl_game_data_references(void) {
  uint32_t references;
  msl_game_data_lock();
  references = shared_game_data.references;
  msl_game_data_unlock();
  return references;
}

MslResult msl_batch_create(const char* data_root, uint32_t batch_size, MslBatch** out_batch) {
  MSL_RUNTIME_ENTRY();
  MslBatch* batch;
  MslResult result;
  MslCoreResult core_result;

  if (out_batch == NULL || batch_size == 0 || batch_size > MSL_BATCH_LIMIT) {
    return MSL_INVALID_ARGUMENT;
  }
  *out_batch = NULL;
  batch = calloc(1, sizeof(*batch));
  if (batch == NULL) {
    return MSL_OUT_OF_MEMORY;
  }
  batch->size = batch_size;
  batch->configs = calloc(batch_size, sizeof(*batch->configs));
  batch->inputs = calloc(batch_size, sizeof(*batch->inputs));
  batch->viewpoint_players = calloc(batch_size, sizeof(*batch->viewpoint_players));
  batch->step_mask = calloc(batch_size, 1);
  if (!batch->configs || !batch->inputs || !batch->viewpoint_players || !batch->step_mask) {
    msl_batch_destroy(batch);
    return MSL_OUT_OF_MEMORY;
  }
  result = acquire_game_data(data_root, &batch->game_data);
  if (result != MSL_OK) {
    msl_batch_destroy(batch);
    return result;
  }
  core_result = msl_core_batch_create(batch->game_data, batch_size, &batch->runtime);
  if (core_result != MSL_CORE_OK) {
    msl_batch_destroy(batch);
    return public_result(core_result);
  }
  *out_batch = batch;
  return MSL_OK;
}

void msl_batch_destroy(MslBatch* batch) {
  MSL_RUNTIME_ENTRY();
  if (batch == NULL) {
    return;
  }
  msl_core_batch_destroy(batch->runtime);
  if (batch->game_data != NULL) {
    release_game_data();
  }
  free(batch->step_mask);
  free(batch->viewpoint_players);
  free(batch->inputs);
  free(batch->configs);
  free(batch);
}

uint32_t msl_batch_size(const MslBatch* batch) { return batch != NULL ? batch->size : 0; }

int msl_match_winner(const MslObservation* observation, const MslTerminal* terminal) {
  unsigned stocks[MSL_MAX_PLAYERS] = {0};
  float percent[MSL_MAX_PLAYERS] = {0};
  unsigned exceeded[MSL_MAX_PLAYERS] = {0};
  int winner = MSL_NO_WINNER;
  int tied = 0;

  if (!observation || !terminal || !terminal->done ||
      (!terminal->match_ended && !terminal->max_frame_reached) ||
      observation->num_players > MSL_MAX_PLAYERS) {
    return MSL_NO_WINNER;
  }
  for (int i = 0; i < observation->num_players; ++i) {
    const MslObservationPlayer* player = &observation->slots[i];
    unsigned side = observation->is_teams ? player->team_id : player->source_player;
    if (side >= MSL_MAX_PLAYERS) {
      return MSL_NO_WINNER;
    }
    // Eliminated teammates still count for a timeout ledge violation.
    exceeded[side] |= player->ledge_grabs > 60;
    stocks[side] += player->stocks;
    if (player->stocks) {
      percent[side] += player->percent;
    }
  }
  for (int side = 0; side < MSL_MAX_PLAYERS; ++side) {
    if (!stocks[side]) {
      continue;
    }
    if (winner == MSL_NO_WINNER) {
      winner = side;
      continue;
    }
    // Compare surviving sides only. Equal violations cancel each other.
    if (exceeded[side] != exceeded[winner]) {
      if (exceeded[side]) continue;
    } else if (stocks[side] != stocks[winner]) {
      if (stocks[side] < stocks[winner]) continue;
    } else if (percent[side] != percent[winner]) {
      if (percent[side] > percent[winner]) continue;
    } else {
      tied = 1;
      continue;
    }
    winner = side;
    tied = 0;
  }
  return tied ? MSL_NO_WINNER : winner;
}

MslResult msl_batch_reset(MslBatch* batch, const MslMatchConfig configs[],
                          const uint8_t reset_mask[], MslObservation observations[]) {
  MSL_RUNTIME_ENTRY();
  MslCoreResult result;
  uint32_t env;

  if (batch == NULL || configs == NULL || observations == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  for (env = 0; env < batch->size; ++env) {
    if ((reset_mask == NULL || reset_mask[env] != 0) &&
        msl_translate_config(&configs[env], &batch->configs[env]) != 0) {
      return MSL_INVALID_ARGUMENT;
    }
  }
#ifdef MSL_WITH_EXTENSION
  result = msl_extension_prepare(batch->runtime, batch->configs, reset_mask);
  if (result != MSL_CORE_OK) return public_result(result);
#endif
  result = msl_core_batch_reset_matches(batch->runtime, batch->configs, sizeof(batch->configs[0]),
                                        reset_mask, sizeof(reset_mask[0]));
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
  for (env = 0; env < batch->size; ++env) {
    if (reset_mask == NULL || reset_mask[env] != 0) {
      memset(&batch->inputs[env], 0, sizeof(batch->inputs[env]));
      batch->viewpoint_players[env] = configs[env].viewpoint_player;
      result = msl_core_batch_set_max_frame(batch->runtime, env, configs[env].max_frame);
      if (result != MSL_CORE_OK) {
        return public_result(result);
      }
    }
  }
  // Slippi's first published row (-123) is after the first gameplay tick.
  // Match the replay runner's bootstrap before exposing the entry observation.
  result = msl_core_batch_step_matches(batch->runtime, batch->inputs, sizeof(batch->inputs[0]),
                                        reset_mask, reset_mask != NULL ? sizeof(reset_mask[0]) : 0);
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
#ifdef MSL_WITH_EXTENSION
  result = msl_extension_start(batch->runtime, reset_mask);
  if (result != MSL_CORE_OK) return public_result(result);
#endif
  return public_result(msl_core_batch_write_observation(
      batch->runtime, batch->viewpoint_players, sizeof(batch->viewpoint_players[0]), observations,
      sizeof(observations[0]), reset_mask, sizeof(reset_mask[0])));
}

MslResult msl_batch_observe(const MslBatch* batch, MslObservation observations[],
                            MslTerminal terminals[]) {
  MSL_RUNTIME_ENTRY();
  MslCoreResult result;
  if (batch == NULL || observations == NULL || terminals == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  result = msl_core_batch_write_observation(batch->runtime, batch->viewpoint_players,
                                            sizeof(batch->viewpoint_players[0]), observations,
                                            sizeof(observations[0]), NULL, 0);
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
  return public_result(msl_core_batch_write_terminal(batch->runtime, terminals,
                                                     sizeof(terminals[0]), -1, NULL, 0));
}

MslResult msl_batch_step_window(MslBatch* batch, uint32_t frame_count, const MslInput inputs[],
                                MslObservation observations[], MslTerminal terminals[]) {
  MSL_RUNTIME_ENTRY();
  if (batch == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  return public_result(msl_core_batch_step_window(batch->runtime, frame_count, inputs,
                                                  batch->viewpoint_players, observations,
                                                  terminals, NULL));
}

MslResult msl_batch_step_window_ex(
    MslBatch* batch, uint32_t frame_count, const MslMatchConfig configs[],
    const MslInput inputs[], const uint8_t step_mask[],
    MslObservation observations[], MslTerminal terminals[], uint8_t resetting[]) {
  MSL_RUNTIME_ENTRY();
  if (!batch || (configs == NULL) != (resetting == NULL)) return MSL_INVALID_ARGUMENT;
  MslWindow window = {.mask = step_mask, .owner = batch, .configs = configs,
                      .fresh = resetting};
  return public_result(msl_core_batch_step_window(batch->runtime, frame_count, inputs,
      batch->viewpoint_players, observations, terminals, &window));
}

MslResult msl_batch_step_masked(MslBatch* batch, const MslInput inputs[],
                                const uint8_t step_mask[], MslObservation observations[],
                                MslTerminal terminals[]) {
  MSL_RUNTIME_ENTRY();
  MslCoreResult result;
  if (batch == NULL || inputs == NULL || observations == NULL || terminals == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  translate_inputs(batch, inputs);
  result = msl_core_batch_step_matches(batch->runtime, batch->inputs, sizeof(batch->inputs[0]),
                                       step_mask, step_mask != NULL ? sizeof(step_mask[0]) : 0);
  return result == MSL_CORE_OK ? msl_batch_observe(batch, observations, terminals)
                               : public_result(result);
}

MslResult msl_batch_step(MslBatch* batch, const MslInput inputs[], MslObservation observations[],
                         MslTerminal terminals[]) {
  MSL_RUNTIME_ENTRY();
  return msl_batch_step_masked(batch, inputs, NULL, observations, terminals);
}

MslResult msl_batch_copy(MslBatch* destination, const MslBatch* source,
                         const uint32_t destination_indices[], const uint32_t source_indices[],
                         uint32_t count) {
  MSL_RUNTIME_ENTRY();
  MslCoreResult result;
  uint32_t index;
  if (destination == NULL || source == NULL ||
      (count != 0 && (destination_indices == NULL || source_indices == NULL))) {
    return MSL_INVALID_ARGUMENT;
  }
  result = msl_core_batch_copy_matches(destination->runtime, source->runtime, destination_indices,
                                       source_indices, count);
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
  for (index = 0; index < count; ++index) {
    destination->viewpoint_players[destination_indices[index]] =
        source->viewpoint_players[source_indices[index]];
  }
  return MSL_OK;
}

MslResult msl_batch_checkpoint_size(const MslBatch* batch, uint32_t env_index,
                                    size_t* required_size) {
  MSL_RUNTIME_ENTRY();
  if (batch == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  return public_result(msl_core_batch_checkpoint_size(batch->runtime, env_index, required_size));
}

MslResult msl_batch_checkpoint(const MslBatch* batch, uint32_t env_index, void* buffer,
                               size_t buffer_size, const uint32_t pages[], uint32_t page_count) {
  MSL_RUNTIME_ENTRY();
  if (batch == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  return public_result(
      msl_core_batch_checkpoint(batch->runtime, env_index, buffer, buffer_size, pages, page_count));
}

MslResult msl_batch_rollback(MslBatch* batch, uint32_t env_index, const void* buffer,
                             size_t buffer_size, const uint32_t pages[], uint32_t page_count) {
  MSL_RUNTIME_ENTRY();
  if (batch == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  return public_result(
      msl_core_batch_rollback(batch->runtime, env_index, buffer, buffer_size, pages, page_count));
}

MslResult msl_batch_diff_pages(const MslBatch* batch, uint32_t env_index, const void* buffer,
                               size_t buffer_size, uint8_t page_flags[], uint32_t flag_count) {
  MSL_RUNTIME_ENTRY();
  if (batch == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  return public_result(msl_core_batch_diff_pages(batch->runtime, env_index, buffer, buffer_size,
                                                 page_flags, flag_count));
}

MslResult msl_batch_save_size(const MslBatch* batch, uint32_t env_index, size_t* required_size) {
  MSL_RUNTIME_ENTRY();
  size_t payload_size;
  MslCoreResult result;
  if (batch == NULL || required_size == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  result = msl_core_batch_match_save_size(batch->runtime, env_index, &payload_size);
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
  if (payload_size > UINT32_MAX || payload_size > SIZE_MAX - sizeof(MslSaveHeader)) {
    return MSL_INVALID_STATE;
  }
  *required_size = sizeof(MslSaveHeader) + payload_size;
  return MSL_OK;
}

MslResult msl_batch_save(const MslBatch* batch, uint32_t env_index, void* buffer,
                         size_t buffer_size, size_t* written) {
  MSL_RUNTIME_ENTRY();
  MslSaveHeader header;
  size_t required_size;
  size_t payload_written;
  MslResult public_status;
  MslCoreResult result;

  if (batch == NULL || buffer == NULL || written == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  public_status = msl_batch_save_size(batch, env_index, &required_size);
  if (public_status != MSL_OK) {
    return public_status;
  }
  if (buffer_size < required_size) {
    return MSL_INVALID_ARGUMENT;
  }
  memset(&header, 0, sizeof(header));
  header.magic = MSL_SAVE_MAGIC;
  header.version = MSL_SAVE_VERSION;
  header.payload_size = (uint32_t)(required_size - sizeof(header));
  header.viewpoint_player = batch->viewpoint_players[env_index];
  memcpy(buffer, &header, sizeof(header));
  result = msl_core_batch_save_match(batch->runtime, env_index, (uint8_t*)buffer + sizeof(header),
                                     buffer_size - sizeof(header), &payload_written);
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
  *written = sizeof(header) + payload_written;
  return MSL_OK;
}

MslResult msl_batch_restore(MslBatch* batch, uint32_t env_index, const void* buffer,
                            size_t buffer_size) {
  MSL_RUNTIME_ENTRY();
  MslSaveHeader header;
  MslCoreResult result;

  if (batch == NULL || buffer == NULL || env_index >= batch->size || buffer_size < sizeof(header)) {
    return MSL_INVALID_ARGUMENT;
  }
  memcpy(&header, buffer, sizeof(header));
  if (header.magic != MSL_SAVE_MAGIC || header.version != MSL_SAVE_VERSION ||
      header.payload_size != buffer_size - sizeof(header) ||
      header.viewpoint_player >= MSL_MAX_PLAYERS || header._reserved[0] != 0 ||
      header._reserved[1] != 0 || header._reserved[2] != 0) {
    return MSL_INCOMPATIBLE;
  }
  result = msl_core_batch_restore_match(
      batch->runtime, env_index, (const uint8_t*)buffer + sizeof(header), header.payload_size);
  if (result != MSL_CORE_OK) {
    return public_result(result);
  }
  batch->viewpoint_players[env_index] = header.viewpoint_player;
  return MSL_OK;
}

MslResult msl_batch_step_and_reset(MslBatch* batch,
    const MslMatchConfig configs[], const MslInput inputs[], const uint8_t step_mask[],
    MslObservation observations[], MslTerminal terminals[], uint8_t resetting[]) {
  MSL_RUNTIME_ENTRY();
  uint32_t i, any_reset = 0;
  MslResult result;
  if (batch == NULL || configs == NULL || inputs == NULL || observations == NULL ||
      terminals == NULL || resetting == NULL) { return MSL_INVALID_ARGUMENT; }
  result = public_result(msl_core_batch_write_terminal(batch->runtime, terminals,
      sizeof(*terminals), -1, NULL, 0));
  if (result != MSL_OK) { return result; }
  for (i = 0; i < batch->size; ++i) {
    resetting[i] = terminals[i].done;
    any_reset |= resetting[i];
    batch->step_mask[i] = !resetting[i] && (step_mask == NULL || step_mask[i]);
  }
  if (any_reset) {
    result = msl_batch_reset(batch, configs, resetting, observations);
    if (result != MSL_OK) { return result; }
  }
  return msl_batch_step_masked(batch, inputs, batch->step_mask, observations, terminals);
}

MslResult msl_batch_truncate(MslBatch* batch, const uint8_t mask[]) {
  MSL_RUNTIME_ENTRY();
  return batch == NULL ? MSL_INVALID_ARGUMENT : public_result(
      msl_core_batch_truncate(batch->runtime, mask));
}

#ifdef MSL_CORE_SHARED
MslResult msl_python_replay_advance(MslBatch* batch, uint32_t lane,
    const void* header, const void* frames, uint32_t count,
    MslObservation* tail, uint32_t tail_count)
{
  MSL_RUNTIME_ENTRY();
  if (batch == NULL || lane >= batch->size) {
    return MSL_INVALID_ARGUMENT;
  }
  return public_result(msl_core_batch_replay_advance(batch->runtime, lane, header, frames,
      count, batch->viewpoint_players[lane], tail, tail_count));
}

MslResult msl_python_replay_step(MslBatch* batch, const void* frames,
    const uint8_t mask[], uint8_t replay_authority, MslObservation observations[],
    MslTerminal terminals[])
{
  MSL_RUNTIME_ENTRY();
  if (batch == NULL || observations == NULL || terminals == NULL) {
    return MSL_INVALID_ARGUMENT;
  }
  MslCoreResult result = msl_core_batch_replay_step(batch->runtime, frames, mask, replay_authority);
  return result == MSL_CORE_OK ? msl_batch_observe(batch, observations, terminals)
                               : public_result(result);
}

MslResult msl_python_contacts(const MslBatch* batch, uint8_t* out)
{
  MSL_RUNTIME_ENTRY();
  return batch == NULL ? MSL_INVALID_ARGUMENT :
      public_result(msl_core_batch_contacts(batch->runtime, out));
}

MslResult msl_python_replay_branch(MslBatch* batch, uint32_t lane)
{
  MSL_RUNTIME_ENTRY();
  return batch == NULL ? MSL_INVALID_ARGUMENT :
      public_result(msl_core_batch_replay_branch(batch->runtime, lane));
}
#endif
