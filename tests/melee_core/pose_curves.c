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
// Compare the independent three-channel clock with the source decoder,
// including an interruption after a table sample. Compare local time as
// well as published values so the next key cannot silently drift.
static int msl_check_euler(const MslFighterPosePrograms* pg) {
  uint64_t nodes = 0, steps = 0;
  unsigned random = 0x8c200f05;
  for (unsigned i = 0; i < pg->node_count; ++i) {
    if (!pg->euler[i].curve[0]) continue;
    ++nodes;
    const MslFighterPoseProgramNode* meta = &pg->nodes[i];
    const MslFighterPoseProgram* p = &pg->programs[meta->program_index];
    for (unsigned pass = 0; pass < 4; ++pass) {
      MslFighterPoseTrack tracks[3] = {0};
      HSD_JObj a = {0}, b = {0};
      MslFighterPoseJoint reference = {.joint = &a};
      MslFighterPoseJoint actor = {.joint = &b, .program_is_figa = 1, .program_node_index = i};
      MslPoseCommand slot = {0};
      MslFighterPose pose = {.joints = &actor, .msl_stream = &slot};
      MslCurveCursor* state = (void*)&slot;
      float start = pass == 0 ? 0 : pass == 1 ? -.375f : pass == 2 ? .25f : (float)(p->sample_count / 3);
      actor.curr_frame = start;
      actor.last_table_frame = pass == 3 ? (unsigned) start : MSL_FIGHTER_POSE_TABLE_FRAME_NONE;
      for (unsigned k = 0; k < 3; ++k) {
        const FigaTrack* source = p->tree->tracks + meta->track_start + k;
        MslFighterPoseTrack* track = tracks + source->obj_type - 1;
        init_track(track, source);
        request_track(track, start);
        if (pass == 3) interpret_track(&reference, track, 0, false, NULL);
      }
      for (unsigned tick = 0; tick < 21; ++tick) {
        random = 1664525u * random + 1013904223u;
        float rate = tick == 0 && pass != 3 ? 0 : pass == 0 ? 1.125f
                     : pass == 2 ? (tick & 1 ? (float)p->sample_count : -.5f)
                     : (float)(random >> 8) * 0x1.4p-23f;
        bool publish = (random >> 28) > 1;
        a.flags = b.flags = 0;
        if (!msl_advance_euler(&pose, &actor, rate, publish)) return 1;
        for (unsigned k = 0; k < 3; ++k) {
          interpret_track(&reference, tracks + k, rate, publish, NULL);
          if (memcmp(&tracks[k].time, &state->t[k], sizeof(float))) {
            fprintf(stderr, "curve time node %u pass %u tick %u axis %u\n", i, pass, tick, k);
            return 1;
          }
        }
        ++steps;
        if (a.flags != b.flags || memcmp(&a.rotate, &b.rotate, sizeof(a.rotate))) {
          fprintf(stderr, "curve output node %u pass %u tick %u\n", i, pass, tick);
          return 1;
        }
      }
    }
  }
  printf("Euler groups=%lu steps=%lu\n", nodes, steps);
  return !nodes;
}

int main(int argc, char** argv) {
  MslCoreGameData* data = calloc(1, sizeof(*data));
  if (argc != 2 || !data || msl_core_game_data_init(data, argv[1]) != 0) return 2;
  msl_core_bind_game_data(data);
  int rc = msl_check_curves(&data->fighter_pose_programs);
  if (!rc) rc = msl_check_euler(&data->fighter_pose_programs);
  msl_core_game_data_deinit(data);
  free(data);
  return rc;
}

#else
int main(void) { return 0; }
#endif
