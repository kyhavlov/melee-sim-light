#include "api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int check_step_window(const char* root, MslBatch* reference, MslMatchConfig configs[2]) {
  enum { ENVS = 2, FRAMES = 18, ROWS = ENVS * FRAMES };
  MslBatch* window = NULL;
  MslObservation expected[ENVS], actual[ROWS];
  MslTerminal terminals[ENVS], results[ROWS];
  MslInput inputs[ROWS] = {0};
  uint8_t reset[ENVS] = {0, 1};
  void* snapshot = NULL;
  size_t size = 0, written = 0;
  int ok = 0;

  configs[0].max_frame = 22;
  if (msl_batch_create(root, ENVS, &window) != MSL_OK ||
      msl_batch_step_window(window, FRAMES, inputs, actual, results) != MSL_INVALID_STATE ||
      msl_batch_reset(window, configs, NULL, actual) != MSL_OK ||
      msl_batch_reset(reference, configs, NULL, expected) != MSL_OK ||
      msl_batch_step_window(window, 0, inputs, actual, results) != MSL_INVALID_ARGUMENT ||
      msl_batch_step_window(window, 1, NULL, actual, results) != MSL_INVALID_ARGUMENT ||
      msl_batch_step_window(window, 1, inputs, NULL, results) != MSL_INVALID_ARGUMENT ||
      msl_batch_step_window(window, 1, inputs, actual, NULL) != MSL_INVALID_ARGUMENT) {
    goto done;
  }

  for (int block = 0; block < 12; ++block) {
    if (block == 7) {
      // Enter a window after restoring one lane and resetting the other.
      if (msl_batch_save_size(reference, 0, &size) != MSL_OK ||
          (snapshot = malloc(size)) == NULL ||
          msl_batch_save(reference, 0, snapshot, size, &written) != MSL_OK || written != size ||
          msl_batch_restore(window, 0, snapshot, size) != MSL_OK ||
          msl_batch_reset(window, configs, reset, actual) != MSL_OK ||
          msl_batch_reset(reference, configs, reset, expected) != MSL_OK) {
        goto done;
      }
    }
    for (int row = 0; row < ROWS; ++row) {
      MslInputPlayer* pad = &inputs[row].players[(row + block) % 2];
      pad->main_x = (row + block) % 3 ? 80 : -70;
      pad->main_y = (row * 7 + block) % 140 - 70;
      pad->buttons = (row + block) % 5 ? 0 : 0x100;
      pad->l = row * 5;
    }
    if (msl_batch_step_window(window, FRAMES, inputs, actual, results) != MSL_OK) {
      goto done;
    }
    for (int row = 0; row < ROWS; row += ENVS) {
      if (msl_batch_step(reference, &inputs[row], expected, terminals) != MSL_OK ||
          memcmp(&actual[row], expected, sizeof(expected)) != 0 ||
          memcmp(&results[row], terminals, sizeof(terminals)) != 0) {
        fprintf(stderr, "window mismatch at block %d frame %d\n", block, row / ENVS);
        goto done;
      }
    }
  }
  ok = actual[ROWS - 2].frame_id == 22 && results[ROWS - 2].max_frame_reached &&
       !results[ROWS - 1].done;

done:
  free(snapshot);
  msl_batch_destroy(window);
  return ok;
}

int main(int argc, char** argv) {
  enum { BATCH_SIZE = 2 };
  MslBatch* batch = NULL;
  MslMatchConfig configs[BATCH_SIZE];
  MslInput inputs[BATCH_SIZE] = {0};
  MslObservation observations[BATCH_SIZE];
  MslObservation expected;
  MslTerminal terminals[BATCH_SIZE];
  uint8_t reset_mask[BATCH_SIZE] = {0, 1};
  uint32_t destination = 1;
  uint32_t source = 0;
  void* save = NULL;
  size_t save_size = 0;
  size_t written = 0;
  int result = 1;
  const char* phase = "create";

  if (argc != 2) {
    fprintf(stderr, "usage: %s DATA_ROOT\n", argv[0]);
    return 2;
  }
  configs[0] = msl_match_config_default();
  configs[1] = msl_match_config_default();
  configs[0].viewpoint_player = 1;
  configs[1].stage = MSL_STAGE_BATTLEFIELD;
  configs[1].players[0].character = MSL_CHARACTER_MEWTWO;
  configs[1].players[1].character = MSL_CHARACTER_GAMEWATCH;
  configs[1].max_frame = 120;

  if (configs[0].max_frame != 28800 ||
      strcmp(msl_result_string(MSL_INVALID_ARGUMENT), "invalid argument") != 0 ||
      msl_batch_create(argv[1], BATCH_SIZE, &batch) != MSL_OK ||
      msl_batch_size(batch) != BATCH_SIZE ||
      msl_batch_step(batch, inputs, observations, terminals) != MSL_INVALID_STATE ||
      msl_batch_reset(batch, configs, NULL, observations) != MSL_OK) {
    goto done;
  }
  if (observations[0].frame_id != -123 || observations[0].stage_id != MSL_STAGE_FINAL_DESTINATION ||
      observations[0].viewpoint_player != 1 ||
      observations[0].slots[0].char_id != MSL_CHARACTER_FALCO ||
      observations[1].stage_id != MSL_STAGE_BATTLEFIELD ||
      observations[1].slots[0].char_id != MSL_CHARACTER_MEWTWO ||
      observations[1].slots[1].char_id != MSL_CHARACTER_GAMEWATCH) {
    goto done;
  }

  phase = "invalid config";
  configs[1].num_players = 1;
  if (msl_batch_reset(batch, configs, reset_mask, observations) != MSL_INVALID_ARGUMENT) {
    goto done;
  }
  phase = "three-player team config";
  configs[1].num_players = 3;
  configs[1].is_teams = 1;
  if (msl_batch_reset(batch, configs, reset_mask, observations) != MSL_OK ||
      msl_batch_observe(batch, observations, terminals) != MSL_OK ||
      observations[1].num_players != 3 || observations[1].is_teams != 1 ||
      terminals[1].alive_count != 3 || terminals[1].alive_team_count != 2) {
    goto done;
  }
  configs[1].num_players = 2;
  configs[1].is_teams = 0;
  if (msl_batch_reset(batch, configs, reset_mask, observations) != MSL_OK) {
    goto done;
  }

  phase = "save";
  if (msl_batch_save_size(batch, 0, &save_size) != MSL_OK || save_size == 0 ||
      (save = malloc(save_size)) == NULL ||
      msl_batch_save(batch, 0, save, save_size, &written) != MSL_OK || written != save_size) {
    goto done;
  }

  inputs[0].players[0].main_x = 80;
  phase = "step";
  {
    MslResult step_result = msl_batch_step(batch, inputs, observations, terminals);
    if (step_result != MSL_OK || terminals[0].done != 0 || terminals[1].done != 0) {
      fprintf(stderr, "step=%s frames=%d,%d done=%u,%u max=%u,%u\n", msl_result_string(step_result),
              observations[0].frame_id, observations[1].frame_id, terminals[0].done,
              terminals[1].done, terminals[0].max_frame_reached, terminals[1].max_frame_reached);
      goto done;
    }
  }
  expected = observations[0];

  inputs[1].players[0].main_x = 80;
  phase = "restore and copy";
  if (msl_batch_restore(batch, 1, save, save_size) != MSL_OK ||
      msl_batch_observe(batch, observations, terminals) != MSL_OK ||
      observations[1].frame_id != -123 || observations[1].viewpoint_player != 1 ||
      msl_batch_step(batch, inputs, observations, terminals) != MSL_OK ||
      memcmp(&observations[1], &expected, sizeof(expected)) != 0 ||
      msl_batch_copy(batch, batch, &destination, &source, 1) != MSL_OK ||
      msl_batch_observe(batch, observations, terminals) != MSL_OK ||
      memcmp(&observations[1], &observations[0], sizeof(observations[0])) != 0) {
    goto done;
  }

  phase = "shared game data";
  {
    // A second batch reuses this process's game data rather than loading its
    // own copy, and steps the same match to the same observation. Acquiring
    // the data explicitly (as a fork template would) keeps it loaded across
    // batch destruction; a different root is rejected.
    MslBatch* second = NULL;
    MslObservation second_observations[1];
    MslTerminal second_terminals[1];
    MslInput second_inputs[1] = {0};
    second_inputs[0].players[0].main_x = 80;
    if (msl_game_data_references() != 1 ||
        msl_batch_create(argv[1], 1, &second) != MSL_OK ||
        msl_game_data_references() != 2 ||
        msl_batch_reset(second, configs, NULL, second_observations) != MSL_OK ||
        msl_batch_step(second, second_inputs, second_observations, second_terminals) != MSL_OK ||
        memcmp(&second_observations[0], &expected, sizeof(expected)) != 0 ||
        msl_game_data_acquire("/nonexistent/other-root") != MSL_INVALID_STATE ||
        msl_game_data_acquire(argv[1]) != MSL_OK || msl_game_data_references() != 3) {
      msl_batch_destroy(second);
      goto done;
    }
    msl_batch_destroy(second);
    if (msl_game_data_references() != 2) {
      goto done;
    }
    msl_game_data_release();
    if (msl_game_data_references() != 1) {
      goto done;
    }
  }

  phase = "step window";
  if (!check_step_window(argv[1], batch, configs)) {
    goto done;
  }
  result = 0;

done:
  free(save);
  msl_batch_destroy(batch);
  if (result == 0 && msl_game_data_references() != 0) {
    result = 1;
    phase = "game data release";
  }
  if (result == 0) {
    puts("public C API smoke passed");
  } else {
    fprintf(stderr, "public C API smoke failed during %s\n", phase);
  }
  return result;
}
