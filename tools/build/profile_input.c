// Generated gameplay for profile training. Optional output preserves
// every observation and terminal for differential testing.
#include "api.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = 26, MAX_T = 64, TOTAL = 1024 };
static uint32_t state = 5176418;
static uint32_t next_u32(void) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}
static int fighter(int port) {
  int id = port % N;
  return id + (id >= 11);
}
static void generate(MslInputPlayer* p, unsigned side) {
  static const uint16_t buttons[] = {0, 0, 0, 0x100, 0x100, 0x200, 0x400, 0x20, 0x10, 0x200};
  static const int8_t stick[] = {-80, -40, 0, 0, 0, 40, 80};
  uint32_t u = next_u32();
  p->main_x = (u & 3) ? stick[next_u32() % 7] : (side ? -80 : 80);
  p->main_y = stick[next_u32() % 7];
  p->buttons = buttons[next_u32() % 10];
  p->c_x = (u & 4) ? 0 : stick[next_u32() % 7];
  p->c_y = (u & 8) ? 0 : stick[next_u32() % 7];
  p->l = (u & 0x70) ? 0 : u >> 24;
  p->r = (u & 0x380) ? 0 : (u >> 16) & 255;
}
static MslInput pads[N * MAX_T], held[N];
static MslObservation obs[N * MAX_T];
static MslTerminal end[N * MAX_T];
#define TRY(expr)                                                           \
  do {                                                                      \
    int status = (expr);                                                    \
    if (status) {                                                           \
      fprintf(stderr, "group %d line %d status %d\n", g, __LINE__, status); \
      return 1;                                                             \
    }                                                                       \
  } while (0)

int main(int argc, char** argv) {
  if (argc != 2 && argc != 3) return 2;
  FILE* out = argc == 3 ? fopen(argv[2], "wb") : NULL;
  if (argc == 3 && !out) return 2;
  static const int stages[] = {2, 3, 8, 28, 31, 32};
  static const int steps[] = {18, 1, 3, 32, 7, 64, 19, 18};
  int g = -1;
  MslBatch* b = NULL;
  uint64_t rows = 0, done = 0;
  TRY(msl_batch_create(argv[1], N, &b));
  for (g = 0; g < 38; g++) {
    unsigned players = g < 26 ? 2 : g < 32 ? 3 : 4;
    MslMatchConfig c[N];
    state = 5176418u + g;
    memset(held, 0, sizeof(held));
    for (int i = 0; i < N; i++) {
      c[i] = msl_match_config_default();
      c[i].num_players = players;
      c[i].is_teams = players > 2;
      c[i].stage = stages[(i + g) % 6];
      c[i].random_seed = next_u32();
      c[i].viewpoint_player = i % players;
      if (players > 2 && (i % 5) == 0) c[i].max_frame = 371;
      for (int k = 0; k < players; k++) {
        c[i].players[k].character = fighter(i + g * k);
        if (players > 2) c[i].players[k].team = k % 2;
      }
    }
    TRY(msl_batch_reset(b, c, NULL, obs));
    size_t size = 0;
    void* save = NULL;
    unsigned lane = g % N;
    for (int frame = 0, w = 0; frame < TOTAL; w++) {
      unsigned count = steps[w % 8];
      if (count > TOTAL - frame) count = TOTAL - frame;
      if (w == 11) {
        TRY(msl_batch_save_size(b, lane, &size));
        save = malloc(size);
        size_t got;
        if (!save) return 2;
        TRY(msl_batch_save(b, lane, save, size, &got));
        if (got != size) return 3;
      }
      if (w == 14) {
        TRY(msl_batch_restore(b, lane, save, size));
        free(save);
      }
      if (w == 24 && players > 2) {
        unsigned src = lane, dst = (lane + 1) % N;
        TRY(msl_batch_copy(b, b, &dst, &src, 1));
      }
      for (unsigned t = 0; t < count; t++)
        for (int i = 0; i < N; i++) {
          for (unsigned k = 0; k < players; k++)
            if ((frame + t + k + i) % 4 == 0) generate(held[i].players + k, k & 1);
          pads[t * N + i] = held[i];
        }
      TRY(msl_batch_step_window(b, count, pads, obs, end));
      if (out && (fwrite(obs, sizeof(*obs), count * N, out) != count * N ||
                  fwrite(end, sizeof(*end), count * N, out) != count * N))
        return 4;
      for (unsigned j = 0; j < count * N; j++) done += end[j].done;
      rows += count * N;
      frame += count;
    }
  }
  fprintf(stderr, "profile training: %lu frames, %lu terminal rows\n", (unsigned long)rows,
          (unsigned long)done);
  msl_batch_destroy(b);
  return out && fclose(out);
}
