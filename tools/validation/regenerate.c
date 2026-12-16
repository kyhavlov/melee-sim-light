#include "regenerate.h"

#include <stdlib.h>
#include <string.h>

enum {
  MSL_SLP_RAW_BEGIN = 15,
  MSL_SLP_PAYLOADS = 0x35,
  MSL_SLP_START = 0x36,
  MSL_SLP_PRE = 0x37,
  MSL_SLP_POST = 0x38,
  MSL_SLP_END = 0x39,
  MSL_SLP_FRAME_START = 0x3A,
  MSL_SLP_ITEM = 0x3B,
  MSL_SLP_FRAME_END = 0x3C,
  MSL_SLP_FOD = 0x3F,
  MSL_SLP_WHISPY = 0x40,
  MSL_SLP_STADIUM = 0x41,
  MSL_SLP_HITLAG_OFFSET = 0x49,
  MSL_SLP_ANIMATION_OFFSET = 0x4D,
  MSL_SLP_INSTANCE_OFFSET = 0x51,
  MSL_SLP_STORED_OFFSET = 0x55,
  MSL_SLP_STORED_END = 0x5D,
};

typedef struct MslReplayFrame {
  size_t start;
  size_t end;
  uint8_t present;
  uint8_t stage_events;
} MslReplayFrame;

uint16_t msl_slp_payload_size(const uint8_t* raw, Py_ssize_t size, uint8_t command) {
  if (size >= 17 && raw[15] == MSL_SLP_PAYLOADS && 16 + raw[16] <= size) {
    for (size_t i = 17; i + 2 < 16U + raw[16]; i += 3) {
      if (raw[i] == command) {
        return (uint16_t)((unsigned)raw[i + 1] << 8 | raw[i + 2]);
      }
    }
  }
  return 0;
}

static uint32_t msl_read_be32(const uint8_t* bytes) {
  return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
         (uint32_t)bytes[2] << 8 | bytes[3];
}

static void msl_write_be32(uint8_t* bytes, uint32_t value) {
  bytes[0] = (uint8_t)(value >> 24);
  bytes[1] = (uint8_t)(value >> 16);
  bytes[2] = (uint8_t)(value >> 8);
  bytes[3] = (uint8_t)value;
}

static unsigned msl_stage_changes(const MslRegenFrame* frame, const MslRegenFrame* previous) {
  unsigned changes = frame->replay.fod_mask;
  if (frame->replay.whispy_direction != previous->replay.whispy_direction) {
    changes |= 4;
  }
  if (frame->stadium_state != previous->stadium_state ||
      frame->stadium_type != previous->stadium_type) {
    changes |= 8;
  }
  return changes;
}

static uint8_t* msl_write_stage_events(uint8_t* dest, unsigned changes, int32_t frame,
                                       const MslRegenFrame* source) {
  for (int side = 0; side < 2; ++side) {
    if ((changes & (1U << side)) != 0) {
      dest[0] = MSL_SLP_FOD;
      msl_write_be32(dest + 1, frame);
      dest[5] = (uint8_t)side;
      msl_write_be32(dest + 6, msl_core_get_le32(&source->replay.fod_height[side]));
      dest += 10;
    }
  }
  if ((changes & 4U) != 0) {
    dest[0] = MSL_SLP_WHISPY;
    msl_write_be32(dest + 1, frame);
    dest[5] = source->replay.whispy_direction;
    dest += 6;
  }
  if ((changes & 8U) != 0) {
    dest[0] = MSL_SLP_STADIUM;
    msl_write_be32(dest + 1, frame);
    dest[5] = 0;
    dest[6] = source->stadium_state;
    dest[7] = 0;
    dest[8] = source->stadium_type;
    dest += 9;
  }
  return dest;
}

// Index the last complete attempt for each frame. The checks below ensure the
// writer and the validator use the same physical-port/follower coverage.
static const char* msl_index_replay_frames(
    const uint8_t* raw, size_t offset, size_t raw_end, const uint16_t sizes[256],
    int32_t first_frame, size_t frame_count, MslReplayFrame* frames, size_t* prefix,
    size_t* suffix, bool trim_provisional) {
  MslReplayFrame* open = NULL;
  MslReplayFrame discarded;
  int32_t current = 0;
  for (; offset < raw_end;) {
    uint8_t command = raw[offset];
    size_t event_size = 1 + sizes[command];
    if (event_size == 1 || event_size > raw_end - offset) {
      return "invalid replay event size";
    }
    if (command == MSL_SLP_FRAME_START) {
      if (open != NULL || *suffix != 0 || event_size < 5) {
        return "invalid replay frame start";
      }
      current = (int32_t)msl_read_be32(raw + offset + 1);
      int64_t index = (int64_t)current - first_frame;
      if (index < 0 || ((uint64_t)index >= frame_count && !trim_provisional)) {
        return "unexpected replay frame number";
      }
      if (*prefix == 0) {
        *prefix = offset;
      }
      open = (uint64_t)index < frame_count ? &frames[index] : &discarded;
      *open = (MslReplayFrame){.start = offset};
    } else if (command == MSL_SLP_POST) {
      if (open == NULL || (int32_t)msl_read_be32(raw + offset + 1) != current ||
          raw[offset + 5] >= 4 || raw[offset + 6] >= 2) {
        return "invalid replay post-frame row";
      }
      unsigned slot = raw[offset + 5] + 4 * raw[offset + 6];
      if (open->present & (1U << slot)) {
        return "duplicate fighter within a replay frame";
      }
      open->present |= (uint8_t)(1U << slot);
    } else if (command == MSL_SLP_FRAME_END) {
      if (open == NULL || event_size < 5 ||
          (int32_t)msl_read_be32(raw + offset + 1) != current) {
        return "invalid replay frame bookend";
      }
      open->end = offset + event_size;
      open = NULL;
    } else if (command == MSL_SLP_END) {
      if (open != NULL || *prefix == 0 ||
          (*suffix != 0 && memcmp(raw + *suffix, raw + offset, event_size) != 0)) {
        return "invalid replay game end";
      }
      if (*suffix == 0) {
        *suffix = offset;
      }
    } else if (open == NULL && *prefix != 0) {
      return "unexpected event between replay frames";
    }
    offset += event_size;
  }
  if (open != NULL || *prefix == 0) {
    return "incomplete replay frame history";
  }
  if (*suffix == 0) {
    *suffix = raw_end;
  }
  return NULL;
}

PyObject* msl_regenerate_slp(const uint8_t* raw, Py_ssize_t raw_size,
                            const MslRegenFrame* captured, const uint8_t* items,
                            int32_t first_frame, size_t frame_count, bool trim_provisional) {
  static const char header[] = "{U\003raw[$U#l";
  if (raw_size < 17 || memcmp(raw, header, sizeof(header) - 1) != 0 ||
      raw[MSL_SLP_RAW_BEGIN] != MSL_SLP_PAYLOADS || raw[16] < 4 ||
      (raw[16] - 1) % 3 != 0) {
    PyErr_SetString(PyExc_ValueError, "invalid Slippi replay header");
    return NULL;
  }
  size_t raw_end = MSL_SLP_RAW_BEGIN + (uint64_t)msl_read_be32(raw + 11);
  size_t start = 16 + raw[16];
  if (raw_end > (size_t)raw_size || start >= raw_end || raw[start] != MSL_SLP_START) {
    PyErr_SetString(PyExc_ValueError, "invalid Slippi replay length or game start");
    return NULL;
  }
  uint16_t sizes[256] = {0};
  for (size_t i = 17; i < start; i += 3) {
    sizes[raw[i]] = (uint16_t)((unsigned)raw[i + 1] << 8 | raw[i + 2]);
  }
  size_t post_bytes = 1 + sizes[MSL_SLP_POST];
  if (post_bytes < MSL_SLP_STORED_END && post_bytes != MSL_SLP_HITLAG_OFFSET &&
      post_bytes != MSL_SLP_ANIMATION_OFFSET &&
      post_bytes != MSL_SLP_INSTANCE_OFFSET &&
      post_bytes != MSL_SLP_STORED_OFFSET) {
    PyErr_SetString(PyExc_ValueError, "unsupported legacy Slippi post-frame size");
    return NULL;
  }
  if (trim_provisional && sizes[MSL_SLP_FRAME_END] < 8) {
    PyErr_SetString(PyExc_ValueError, "missing Slippi frame finalization markers");
    return NULL;
  }
  size_t appended = post_bytes < MSL_SLP_STORED_END ? MSL_SLP_STORED_END - post_bytes : 0;
  uint16_t output_sizes[256];
  memcpy(output_sizes, sizes, sizeof(sizes));
  if (appended) {
    output_sizes[MSL_SLP_POST] = MSL_SLP_STORED_END - 1;
  }
  if (sizes[MSL_SLP_PRE] == 63 || sizes[MSL_SLP_PRE] == 64) {
    output_sizes[MSL_SLP_PRE] = 66;
  }
  if (sizes[MSL_SLP_FRAME_START] == 8) {
    output_sizes[MSL_SLP_FRAME_START] = 12;
  }
  if (sizes[MSL_SLP_ITEM] == 42 && items != NULL) {
    output_sizes[MSL_SLP_ITEM] = 44;
  }
  if (sizes[MSL_SLP_END] == 2) {
    output_sizes[MSL_SLP_END] = 6;
  }
  static const uint8_t stage_table[] = { MSL_SLP_FOD, 0, 9, MSL_SLP_WHISPY, 0, 5,
                                         MSL_SLP_STADIUM, 0, 8 };
  bool add_stage = sizes[MSL_SLP_FOD] == 0 && sizes[MSL_SLP_WHISPY] == 0 &&
                   sizes[MSL_SLP_STADIUM] == 0 && raw[16] <= UINT8_MAX - sizeof(stage_table);
  size_t table_added = add_stage ? sizeof(stage_table) : 0;
  uint16_t end_added = output_sizes[MSL_SLP_END] - sizes[MSL_SLP_END];
  MslReplayFrame* frames = calloc(frame_count, sizeof(*frames));
  if (frames == NULL) {
    return PyErr_NoMemory();
  }
  size_t prefix = 0, suffix = 0, body_size = 0, suffix_added = 0;
  const char* error;
  Py_BEGIN_ALLOW_THREADS
  error = msl_index_replay_frames(raw, start, raw_end, sizes, first_frame, frame_count, frames,
                                  &prefix, &suffix, trim_provisional);
  if (error == NULL) {
    const MslRegenFrame initial = { .stadium_type = 5 };
    for (size_t i = 0; i < frame_count; ++i) {
      MslReplayFrame* frame = &frames[i];
      if (frame->end == 0 || frame->present != captured[i].fighters[0]) {
        error = "post-frame fighter coverage differs from the validated replay";
        break;
      }
      body_size += frame->end - frame->start;
      unsigned items_seen = 0;
      for (size_t pos = frame->start; pos < frame->end;) {
        uint8_t command = raw[pos];
        body_size += output_sizes[command] - sizes[command];
        if (command == MSL_SLP_ITEM && sizes[command] != output_sizes[command]) {
          const uint8_t* item = items + (i * MSL_CORE_MAX_ITEMS + items_seen) * MSL_REGEN_ITEM_BYTES;
          if (items_seen >= captured[i].item_count || memcmp(item, raw + pos + 0x22, 4) != 0) {
            error = "item instance source does not match replay spawn ID";
            break;
          }
          ++items_seen;
        }
        pos += 1 + sizes[command];
      }
      if (error != NULL) {
        break;
      }
      if (add_stage) {
        unsigned changes = msl_stage_changes(&captured[i], i == 0 ? &initial : &captured[i - 1]);
        frame->stage_events = (uint8_t)changes;
        body_size += (changes & 1U ? 10 : 0) + (changes & 2U ? 10 : 0) +
                     (changes & 4U ? 6 : 0) + (changes & 8U ? 9 : 0);
      }
    }
    suffix_added = ((raw_end - suffix) / (1 + sizes[MSL_SLP_END])) * end_added;
  }
  Py_END_ALLOW_THREADS
  if (error != NULL ||
      body_size + prefix + table_added + raw_end - suffix + suffix_added - MSL_SLP_RAW_BEGIN > UINT32_MAX ||
      body_size + prefix + table_added + (size_t)raw_size - suffix + suffix_added > PY_SSIZE_T_MAX) {
    free(frames);
    PyErr_SetString(PyExc_ValueError, error != NULL ? error : "regenerated replay is too large");
    return NULL;
  }

  size_t output_size = prefix + table_added + body_size + (size_t)raw_size - suffix + suffix_added;
  PyObject* output = PyBytes_FromStringAndSize(NULL, (Py_ssize_t)output_size);
  if (output == NULL) {
    free(frames);
    return NULL;
  }
  uint8_t* out = (uint8_t*)PyBytes_AS_STRING(output);
  Py_BEGIN_ALLOW_THREADS
  memcpy(out, raw, start);
  if (add_stage) {
    out[16] += sizeof(stage_table);
    memcpy(out + start, stage_table, sizeof(stage_table));
  }
  memcpy(out + start + table_added, raw + start, prefix - start);
  msl_write_be32(out + 11,
                 (uint32_t)(prefix + table_added + body_size + raw_end - suffix + suffix_added -
                            MSL_SLP_RAW_BEGIN));
  for (size_t pos = 17; pos < start; pos += 3) {
    uint16_t size = output_sizes[out[pos]];
    out[pos + 1] = (uint8_t)(size >> 8);
    out[pos + 2] = (uint8_t)size;
  }
  uint8_t* dest = out + prefix + table_added;
  for (size_t i = 0; i < frame_count; ++i) {
    const uint8_t* fighter_data = captured[i].fighters + 1;
    unsigned changes = frames[i].stage_events;
    unsigned item = 0;
    for (size_t offset = frames[i].start; offset < frames[i].end;) {
      uint8_t command = raw[offset];
      size_t event_size = 1 + sizes[command];
      size_t added = output_sizes[command] - sizes[command];
      if (changes != 0 && (command == MSL_SLP_POST || command == MSL_SLP_FRAME_END)) {
        dest = msl_write_stage_events(dest, changes, (int32_t)(first_frame + (int64_t)i), &captured[i]);
        changes = 0;
      }
      memcpy(dest, raw + offset, event_size);
      dest += event_size;
      if (command == MSL_SLP_POST && added) {
        unsigned slot = raw[offset + 5] + 4 * raw[offset + 6];
        memcpy(dest, fighter_data + slot * MSL_REGEN_FIGHTER_BYTES +
                         MSL_REGEN_FIGHTER_BYTES - added, added);
      } else if (command == MSL_SLP_ITEM && added) {
        memcpy(dest, items + (i * MSL_CORE_MAX_ITEMS + item++) * MSL_REGEN_ITEM_BYTES + 4, added);
      } else if (command == MSL_SLP_FRAME_START && added) {
        msl_write_be32(dest, (uint32_t)i);
      } else if (added) {
        // Playback leaves unavailable raw axes at zero.
        memset(dest, 0, added);
      }
      dest += added;
      offset += event_size;
    }
  }
  if (trim_provisional) {
    // The later source bookend confirmed this frame. Publish that marker
    // after omitting the provisional frames that carried the confirmation.
    msl_write_be32(dest - sizes[MSL_SLP_FRAME_END] + 4,
                   (uint32_t)((int64_t)first_frame + (int64_t)frame_count - 1));
  }
  if (suffix_added != 0) {
    for (size_t pos = suffix; pos < raw_end; pos += 1 + sizes[MSL_SLP_END]) {
      size_t size = 1 + sizes[MSL_SLP_END];
      memcpy(dest, raw + pos, size);
      memcpy(dest + size, captured[frame_count - 1].replay.placements, end_added);
      dest += size + end_added;
    }
    memcpy(dest, raw + raw_end, (size_t)raw_size - raw_end);
  } else {
    memcpy(dest, raw + suffix, (size_t)raw_size - suffix);
  }
  Py_END_ALLOW_THREADS
  free(frames);
  return output;
}
