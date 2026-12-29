// Compare every compiled track to the original FObj interpreter with
// fractional rates, skipped publications, seeks and end-of-track crossings.
#include "runtime/fighter_pose.c"
#ifdef MSL_NATIVE_POSE
#include "runtime/scalar.h"

static int msl_check_curves(const MslFighterPosePrograms* pg) {
  uint64_t tracks = 0, steps = 0, changed = 0;
  uint32_t rand_state = 0x5172a78d;
  for (unsigned i = 0; i < pg->program_count; i++) {
    const MslFighterPoseProgram* program = pg->programs + i;
    for (unsigned j = 0; j < program->track_count; j++) {
      unsigned offset = pg->curve_offsets[program->track_map_start + j];
      if (!offset) continue;
      const FigaTrack* source = program->tree->tracks + j;
      tracks++;
      for (int k = 0; k < 4; k++) {
        MslFighterPoseTrack a = {0}, b = {0};
        MslFighterPoseJoint na = {0}, nb = {0};
        HSD_JObj ja = {0}, jb = {0};
        na.joint = &ja;
        nb.joint = &jb;
        init_track(&a, source);
        b = a;
        b.msl_curve = offset;
        float start = k == 0   ? 0.0f
                      : k == 1 ? -.5f
                      : k == 2 ? (float)(program->sample_count / 3)
                               : .375f;
        request_track(&a, start);
        request_track(&b, start);
        for (unsigned tick = 0; tick < (k == 3 ? 16 : program->sample_count + 5); tick++) {
          rand_state = 1664525u * rand_state + 1013904223u;
          float rate = tick == 0 ? 0.0f
                       : k == 0  ? 1.0f
                       : k == 1  ? 1.125f
                       : k == 2  ? (float)(rand_state >> 8) * 0x1.4p-23f
                                 : ((tick & 1) ? (float)program->sample_count : -.375f);
          bool publish = k == 0 || ((rand_state >> 28) >= 3 && !(k == 2 && tick == 0));
          bool p1 = interpret_track(&na, &a, rate, publish, NULL);
          bool p2 = interpret_track(&nb, &b, rate, publish, NULL);
          steps++;
          changed += p1;
          if (p1 != p2 || memcmp(&a.time, &b.time, 4) || ja.flags != jb.flags ||
              memcmp(&ja.rotate, &jb.rotate, sizeof(ja.rotate)) ||
              memcmp(&ja.translate, &jb.translate, sizeof(ja.translate)) ||
              memcmp(&ja.scale, &jb.scale, sizeof(ja.scale))) {
            fprintf(stderr,
                    "program=%u track=%u type=%u wave=%d step=%u pub=%d rate=%a times=%a,%a "
                    "published=%d,%d op=%d state=%d term=%d pos=%d\n",
                    i, j, source->obj_type, k, tick, publish, rate, a.time, b.time, p1, p2,
                    a.op_intrp, track_state(&a), a.fterm, b.nb_pack);
            return 1;
          }
        }
      }
    }
  }
  printf("programs=%u curves=%zu tracks=%lu steps=%lu published=%lu\n", pg->program_count,
         pg->curve_count, tracks, steps, changed);
  return 0;
}
int main(int argc, char** argv) {
  MslCoreGameData* data = calloc(1, sizeof(*data));
  if (argc != 2 || !data || msl_core_game_data_init(data, argv[1]) != 0) return 2;
  msl_core_bind_game_data(data);
  int rc = msl_check_curves(&data->fighter_pose_programs);
  msl_core_game_data_deinit(data);
  free(data);
  return rc;
}

#else
int main(void) { return 0; }
#endif
