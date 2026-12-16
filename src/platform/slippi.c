#include "platform/slippi.h"

#include "runtime/match.h"
#include "runtime/wire.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <baselib/random.h>
#include <ft/ftcommon.h>
#include <ft/types.h>
#include <mp/mpcoll.h>
#include <pl/player.h>

static _Thread_local MslCoreSlippiState* msl_bound_slippi_state;

// refs/slippi-ssbm-asm/Recording/GetLCancelStatus/GetLCancelStatus.asm
void msl_slippi_state_bind(MslCoreSlippiState* state)
{
    msl_bound_slippi_state = state;
}

void msl_slippi_state_init(MslCoreSlippiState* state, u8 stage_event_streams)
{
    memset(state, 0, sizeof(*state));
    state->stage_event_streams = stage_event_streams;
    msl_slippi_state_bind(state);
}

void msl_slippi_stage_events_begin(const MslCoreStageEvents* events)
{
    msl_bound_slippi_state->fod_platform_pending_mask =
        events->fod_platform_mask;
    msl_bound_slippi_state->fod_platform_changed_mask =
        events->fod_platform_mask;
    if ((events->fod_platform_mask & 1) != 0) {
        msl_bound_slippi_state->fod_platform_height[0] =
            events->fod_platform_height[0];
    }
    if ((events->fod_platform_mask & 2) != 0) {
        msl_bound_slippi_state->fod_platform_height[1] =
            events->fod_platform_height[1];
    }
    if (events->dreamland_whispy_valid != 0) {
        msl_bound_slippi_state->dreamland_whispy_direction =
            events->dreamland_whispy_direction;
    }
    msl_bound_slippi_state->fighter_pre_random_seed_pending =
        (events->replay_frame_flags & MSL_REPLAY_FRAME_FIGHTER_SEED) != 0;
    msl_bound_slippi_state->skip_screen_ko_model =
        (events->replay_frame_flags & MSL_REPLAY_FRAME_SKIP_RENDER) != 0;
    msl_bound_slippi_state->fighter_pre_random_seed =
        events->fighter_pre_random_seed;
    memcpy(msl_bound_slippi_state->fighter_inputs, events->fighter_inputs,
           sizeof(events->fighter_inputs));
}

bool msl_slippi_fod_platform_height(u8 platform, f32 source_height,
                                    f32* height, bool* changed)
{
    u8 bit;
    if ((msl_bound_slippi_state->stage_event_streams & MSL_STAGE_FOD_PLATFORM_EVENTS) == 0 ||
        platform >= 2)
    {
        return false;
    }
    bit = (u8) (1U << platform);
    *changed = (msl_bound_slippi_state->fod_platform_changed_mask & bit) != 0;
    if ((msl_bound_slippi_state->fod_platform_pending_mask & bit) != 0) {
        msl_bound_slippi_state->fod_platform_known_mask |= bit;
        msl_bound_slippi_state->fod_platform_pending_mask &= (u8) ~bit;
    } else if ((msl_bound_slippi_state->fod_platform_known_mask & bit) == 0) {
        // The event only records changes, so the stage DAT's initial height
        // owns the value until the first event for this platform.
        msl_bound_slippi_state->fod_platform_height[platform] = source_height;
        msl_bound_slippi_state->fod_platform_known_mask |= bit;
    }
    *height = msl_bound_slippi_state->fod_platform_height[platform];
    return true;
}

void msl_slippi_record_fod_platform(u8 platform)
{
    msl_bound_slippi_state->fod_platform_changed_mask |= (u8)(1U << platform);
}

bool msl_slippi_dreamland_whispy_direction(u8* direction)
{
    if ((msl_bound_slippi_state->stage_event_streams & MSL_STAGE_WHISPY_EVENTS) == 0) {
        return false;
    }
    *direction = msl_bound_slippi_state->dreamland_whispy_direction;
    return true;
}

bool msl_slippi_skip_screen_ko_model(void)
{
    return msl_bound_slippi_state->skip_screen_ko_model;
}

void msl_slippi_apply_fighter_pre_random_seed(void)
{
    if (msl_bound_slippi_state->fighter_pre_random_seed_pending != 0) {
        // Recording/SendFrameStart.s runs at the beginning of the source
        // scheduler. SendGamePreFrame.asm observes the same stream later at
        // Fighter_Spaghetti_8006AD10+0x3D0 (GALE01 0x8006B0E0), after any
        // earlier stage/effect callbacks. Replay validation supplies both
        // source observations; ordinary free-running steps leave this lane
        // invalid and advance HSD RNG without intervention.
        // refs/slippi-ssbm-asm/Recording/{SendFrameStart.s,SendGamePreFrame.asm}
        *seed_ptr = msl_bound_slippi_state->fighter_pre_random_seed;
        msl_bound_slippi_state->fighter_pre_random_seed_pending = 0;
    }
}

void msl_slippi_apply_fighter_input(struct Fighter* fp)
{
    MslReplayFighterInput* input;
    if (fp->player_id >= MSL_CORE_MAX_PLAYERS) {
        return;
    }
    input = &msl_bound_slippi_state->fighter_inputs[fp->player_id];
    u8 role = fp->x221F_b4 ? MSL_REPLAY_INPUT_FOLLOWER : MSL_REPLAY_INPUT_LEADER;
    if ((input->kind & (MSL_REPLAY_INPUT_LEADER | MSL_REPLAY_INPUT_FOLLOWER)) != role) {
        return;
    }
    // Playback/Core/RestoreGameFrame.asm, before input edges and timers.
    fp->input.lstick.x = input->main_x;
    fp->input.lstick.y = input->main_y;
    fp->input.cstick.x = input->c_x;
    fp->input.cstick.y = input->c_y;
    fp->input.x650 = input->trigger;
    fp->input.held_inputs = input->buttons;
    if (input->kind & MSL_REPLAY_INPUT_RESTORE_SEED) {
        // CPU leader validation also restores the RNG observation.
        *seed_ptr = input->random_seed;
    }
    if (input->kind & MSL_REPLAY_INPUT_RESET_SPAWN_COLLISION) {
        // RestoreGameFrame corrects collision and entry state on the first
        // playback frame, including playback without resync.
        if ((input->kind & MSL_REPLAY_INPUT_AIRBORNE_SPAWN) &&
            fp->ground_or_air == GA_Ground)
        {
            ftCommon_8007D5D4(fp);
            fp->coll_data.floor.index = -1;
        }
        fp->coll_data.cur_pos = fp->cur_pos;
        fp->coll_data.last_pos = fp->cur_pos;
        fp->coll_data.x38 = mpColl_804D64AC;
        fp->mv.co.entry.x4 = fp->cur_pos.y;
        Player_80032828(fp->player_id, fp->x221F_b4, &fp->cur_pos);
    }
    input->kind = 0;
}

static size_t msl_slippi_fighter_state_index(
    const MslCoreSlippiState* state, const struct Fighter* fp)
{
    const size_t count = ARRAY_SIZE(state->fighters);
    // Entries are assigned in order and kept until the match resets.
    for (size_t i = 0; i < count; ++i) {
        if (state->fighters[i].fighter == fp ||
            state->fighters[i].fighter == NULL)
        {
            return i;
        }
    }
    return count;
}

void msl_slippi_lcancel_set(struct Fighter* fp, u8 value)
{
    // The alternate hook at GALE01 0x8008D698 writes a flash timer
    // instead of the status byte produced by the Slippi recorder.
    if (value != 0 && msl_slippi_patch(MSL_PATCH_L_CANCEL_FLASH)) {
        return;
    }
    MslCoreSlippiState* state = msl_bound_slippi_state;
    size_t i = msl_slippi_fighter_state_index(state, fp);

    if (i == ARRAY_SIZE(state->fighters)) {
        fprintf(stderr, "hosted Slippi fighter-state capacity exceeded\n");
        abort();
    }
    state->fighters[i].fighter = fp;
    state->fighters[i].lcancel = value;
}

u8 msl_slippi_lcancel_get(const MslCoreSlippiState* state,
                         const struct Fighter* fp)
{
    size_t i = msl_slippi_fighter_state_index(state, fp);

    if (i == ARRAY_SIZE(state->fighters) ||
        state->fighters[i].fighter == NULL)
    {
        return 0;
    }
    return state->fighters[i].lcancel;
}
