#include "runtime/wire.h"

#include <stddef.h>
#include <string.h>

void msl_core_decode_match_config(MslCoreMatchConfig* config,
                                  const uint8_t* wire)
{
    memset(config, 0, sizeof(*config));
    config->stage_id =
        msl_core_get_le32(wire + offsetof(MslCoreMatchConfig, stage_id));
    config->frame_id = (int32_t) msl_core_get_le32(
        wire + offsetof(MslCoreMatchConfig, frame_id));
    config->frame_pre_random_seed = msl_core_get_le32(
        wire + offsetof(MslCoreMatchConfig, frame_pre_random_seed));
    config->initial_random_seed = msl_core_get_le32(
        wire + offsetof(MslCoreMatchConfig, initial_random_seed));
    config->match_damage_ratio = msl_core_get_lef32(
        wire + offsetof(MslCoreMatchConfig, match_damage_ratio));
    config->num_players = wire[offsetof(MslCoreMatchConfig, num_players)];
    config->is_teams = wire[offsetof(MslCoreMatchConfig, is_teams)];
    config->friendly_fire = wire[offsetof(MslCoreMatchConfig, friendly_fire)];
    config->stock_count = wire[offsetof(MslCoreMatchConfig, stock_count)];
    config->camera_mode = wire[offsetof(MslCoreMatchConfig, camera_mode)];
    config->arithmetic_flags =
        wire[offsetof(MslCoreMatchConfig, arithmetic_flags)];
    config->brawl_offscreen_damage =
        wire[offsetof(MslCoreMatchConfig, brawl_offscreen_damage)];
    config->freeze_dead_up_fall_physics =
        wire[offsetof(MslCoreMatchConfig, freeze_dead_up_fall_physics)];
    config->ucf_cardinals_1_0_enabled =
        wire[offsetof(MslCoreMatchConfig, ucf_cardinals_1_0_enabled)];
    config->ucf_shield_sdi_enabled =
        wire[offsetof(MslCoreMatchConfig, ucf_shield_sdi_enabled)];
    config->ucf_sdi_enabled =
        wire[offsetof(MslCoreMatchConfig, ucf_sdi_enabled)];
    config->ucf_shield_drop_extended_enabled =
        wire[offsetof(MslCoreMatchConfig, ucf_shield_drop_extended_enabled)];
    config->ucf_shield_drop_profile =
        wire[offsetof(MslCoreMatchConfig, ucf_shield_drop_profile)];
    config->whispy_dead_fighter_fix =
        wire[offsetof(MslCoreMatchConfig, whispy_dead_fighter_fix)];
    config->stage_flags =
        wire[offsetof(MslCoreMatchConfig, stage_flags)];
    config->replay_flags = msl_core_get_le16(
        wire + offsetof(MslCoreMatchConfig, replay_flags));
    memcpy(config->players, wire + offsetof(MslCoreMatchConfig, players),
           sizeof(config->players));
    config->ucf_074_disabled_ports =
        wire[offsetof(MslCoreMatchConfig, ucf_074_disabled_ports)];
    config->recorded_spawn_mask =
        wire[offsetof(MslCoreMatchConfig, recorded_spawn_mask)];
    for (unsigned i = 0; i < MSL_CORE_MAX_PLAYERS; ++i) {
        for (unsigned axis = 0; axis < 2; ++axis) {
            config->recorded_spawn_xy[i][axis] = msl_core_get_lef32(
                wire + offsetof(MslCoreMatchConfig, recorded_spawn_xy) +
                (i * 2 + axis) * sizeof(float));
        }
    }
}

void msl_core_decode_stage_events(MslCoreStageEvents* events,
                                  const uint8_t* wire)
{
    memset(events, 0, sizeof(*events));
    events->fod_platform_height[0] = msl_core_get_lef32(
        wire + offsetof(MslCoreStageEvents, fod_platform_height));
    events->fod_platform_height[1] = msl_core_get_lef32(
        wire + offsetof(MslCoreStageEvents, fod_platform_height) +
        sizeof(float));
    events->fighter_pre_random_seed = msl_core_get_le32(
        wire + offsetof(MslCoreStageEvents, fighter_pre_random_seed));
    events->fod_platform_mask =
        wire[offsetof(MslCoreStageEvents, fod_platform_mask)];
    events->dreamland_whispy_valid =
        wire[offsetof(MslCoreStageEvents, dreamland_whispy_valid)];
    events->dreamland_whispy_direction =
        wire[offsetof(MslCoreStageEvents, dreamland_whispy_direction)];
    events->replay_frame_flags =
        wire[offsetof(MslCoreStageEvents, replay_frame_flags)];
    for (int i = 0; i < MSL_CORE_MAX_PLAYERS; ++i) {
        const uint8_t* p = wire + offsetof(MslCoreStageEvents, fighter_inputs) +
                           i * sizeof(MslReplayFighterInput);
        MslReplayFighterInput* dst = &events->fighter_inputs[i];
        dst->main_x = msl_core_get_lef32(p + offsetof(MslReplayFighterInput, main_x));
        dst->main_y = msl_core_get_lef32(p + offsetof(MslReplayFighterInput, main_y));
        dst->c_x = msl_core_get_lef32(p + offsetof(MslReplayFighterInput, c_x));
        dst->c_y = msl_core_get_lef32(p + offsetof(MslReplayFighterInput, c_y));
        dst->trigger = msl_core_get_lef32(p + offsetof(MslReplayFighterInput, trigger));
        dst->buttons = msl_core_get_le32(p + offsetof(MslReplayFighterInput, buttons));
        dst->random_seed = msl_core_get_le32(p + offsetof(MslReplayFighterInput, random_seed));
        dst->kind = p[offsetof(MslReplayFighterInput, kind)];
    }
    events->screen_ko_mask = msl_core_get_le32(
        wire + offsetof(MslCoreStageEvents, screen_ko_mask));
    if (events->screen_ko_mask != 0) {
        for (int i = 0; i < 2 * MSL_CORE_MAX_PLAYERS; ++i) {
            for (int axis = 0; axis < 2; ++axis) {
                events->screen_ko_xy[i][axis] = msl_core_get_lef32(
                    wire + offsetof(MslCoreStageEvents, screen_ko_xy) +
                    (2 * i + axis) * sizeof(float));
            }
        }
    }
}
