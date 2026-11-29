#ifndef MSL_CORE_RUNTIME_CAMERA_H
#define MSL_CORE_RUNTIME_CAMERA_H

#include "ft/forward.h"

#include <dolphin/mtx.h>
#include <stdbool.h>

typedef struct MslCoreCameraState {
    bool vanilla_magnify_offscreen[6];
} MslCoreCameraState;

struct MslCoreStageEvents;

void msl_camera_state_init(MslCoreCameraState* state);
void msl_camera_state_bind(MslCoreCameraState* state);
void msl_camera_publish_match_visibility(Fighter_GObj* const* fighters,
                                         int fighter_count, bool magnifier_enabled,
                                         const struct MslCoreStageEvents* events);
bool msl_camera_stadium_monitor_fits(const Vec3* point, bool widescreen);

#endif
