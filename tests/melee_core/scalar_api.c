#include "runtime/scalar.h"
#include "runtime/observation.h"
#include "ft/fighter.h"
#include "ft/chara/ftCommon/forward.h"
#include "runtime/wire.h"
#include "runtime/context.h"
#include "runtime/camera.h"
#include "runtime/source_state.h"
#include "runtime/match.h"
#include "gm/gm_1601.h"
#include "pl/player.h"
#include "ft/types.h"
#include "platform/memory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int msl_test_visibility(MslCoreMatch* match)
{
    Camera* camera = &msl_core_source_match_state()->camera.camera;
    Camera saved = *camera;
    Fighter* fp = GET_FIGHTER(match->fighters[0]);
    Fighter fighter = *fp;
    CmSubject subject = { 0 };
    MslCoreStageEvents events = { 0 };
    fp->x890_cameraBox = &subject;
    fp->x2220_b7 = fp->x2229_b3 = 0;
    camera->transform.position = (Vec3) { 0, 0, 100 };
    camera->transform.interest = (Vec3) { 0, 0, 0 };
    camera->transform.fov = 38;
    camera->translation = (Vec2) { 3, -4 };

    // At depth 100 these edges are about 41.916 and 34.433 units
    // from center. A fractional negative pixel truncates to zero.
    static const struct {
        float x, y;
        int outside;
    } points[] = {
        { 0, 0, 0 }, { 41.90f, 0, 0 }, { 41.93f, 0, 1 },
        { -42, 0, 0 }, { -42.1f, 0, 1 }, { 0, 34.42f, 0 },
        { 0, 34.45f, 0 }, { 0, 34.6f, 1 }, { 0, -34.45f, 1 },
    };
    int result = 0;
    for (size_t i = 0; i < sizeof(points) / sizeof(*points); ++i) {
        subject.x1C = (Vec3) { 3 + points[i].x, -4 + points[i].y, 0 };
        msl_camera_publish_match_visibility(match->fighters, 1, false, &events);
        if (fp->x221F_b0 != points[i].outside) {
            fprintf(stderr, "camera visibility failed at point %zu\n", i);
            result = 1;
        }
    }
    *camera = saved;
    *fp = fighter;
    return result;
}

static int check_absent_observation(MslCoreMatch* match)
{
    Fighter* fp = GET_FIGHTER(match->fighters[0]);
    Fighter saved = *fp;
    int stocks = Player_GetStocks(fp->player_id);
    MslCoreObservation direct;
    MslCoreObservation compared;
    MslCoreObservationPlayer expected = { 0 };
    int result = 0;

    Player_SetStocks(fp->player_id, 0);
    fp->motion_id = ftCo_MS_DeadDown;
    fp->x221F_b3 = 0;
    fp->dmg.x1830_percent = 43;
    msl_core_match_write_observation(match, 0, &direct);
    if (!direct.slots[0].present || msl_core_get_lef32(&direct.slots[0].percent) != 43) {
        fprintf(stderr, "KO animation disappeared before Sleep\n");
        result = 1;
    }
    fp->motion_id = ftCo_MS_Sleep;
    fp->x221F_b3 = 1;
    msl_core_match_write_observation(match, 0, &direct);
    msl_core_match_write_observation_from_compare(match, 0, &compared);
    expected.char_id = fp->kind;
    expected.team_id = fp->team;
    if (memcmp(&direct.slots[0], &expected, sizeof(expected)) != 0 ||
        memcmp(&direct, &compared, sizeof(direct)) != 0 ||
        fp->dmg.x1830_percent != 43 || fp->motion_id != ftCo_MS_Sleep)
    {
        fprintf(stderr, "absent fighter observation leaked state or changed the fighter\n");
        result = 1;
    }
    *fp = saved;
    Player_SetStocks(fp->player_id, stocks);
    return result;
}

static int check_ledge_grabs(MslCoreMatch* match)
{
    Fighter* fp = GET_FIGHTER(match->fighters[0]);
    int previous = fp->motion_id;
    MslCoreObservation direct, compared;

    fp->motion_id = ftCo_MS_CliffCatch;
    msl_core_advance_match_frame();
    msl_core_advance_match_frame();
    if (match->rules.ledge_grabs[0] != 1) return 1;
    fp->motion_id = ftCo_MS_CliffWait;
    msl_core_advance_match_frame();
    fp->motion_id = ftCo_MS_CliffCatch;
    msl_core_advance_match_frame();
    fp->motion_id = previous;
    if (msl_core_match_write_observation(match, 1, &direct) ||
        msl_core_match_write_observation_from_compare(match, 1, &compared)) {
        return 1;
    }
    return direct.slots[0].ledge_grabs != 0 ||
           msl_core_get_le32(&direct.slots[1].ledge_grabs) != 2 ||
           memcmp(&direct, &compared, sizeof(direct)) != 0;
}

int main(int argc, char** argv)
{
    MslCoreGameData game_data;
    MslCoreMatchConfig config;
    MslCoreInput previous_input;
    MslCoreInput input;
    const MslCoreCompare* output;
    MslCoreCompare first_row;
    MslCoreMatch match;
    int i;

    if (argc < 2 || argc > 5) {
        fprintf(stderr, "usage: %s GAME_DATA [STAGE_ID [CHAR_ID [OPPONENT_ID]]]\n", argv[0]);
        return 2;
    }
    memset(&config, 0, sizeof(config));
    memset(&previous_input, 0, sizeof(previous_input));
    memset(&input, 0, sizeof(input));
    config.stage_id = argc >= 3 ? (uint8_t) strtoul(argv[2], NULL, 0) : 32;
    config.frame_id = -123;
    config.frame_pre_random_seed = 1;
    config.initial_random_seed = 1;
    config.match_damage_ratio = 1.0F;
    config.num_players = 2;
    config.stock_count = 4;
    config.players[0].char_id =
        argc >= 4 ? (uint8_t) strtoul(argv[3], NULL, 0) : 1;
    config.players[1].char_id =
        argc >= 5 ? (uint8_t) strtoul(argv[4], NULL, 0)
                  : config.players[0].char_id;

    if (msl_core_game_data_init(&game_data, argv[1]) != 0 ||
        msl_core_match_init(&match, &game_data, &config, &previous_input) !=
            0 ||
        msl_core_match_step(&match, &input, config.frame_pre_random_seed,
                            &(MslCoreStageEvents) { 0 }) !=
            0) {
        return 1;
    }
    output = msl_core_match_output(&match);
    if ((int32_t) msl_core_get_le32(&output->frame_id) != -122 ||
        msl_core_get_le32(&output->stage_id) != config.stage_id ||
        output->num_players != 2) {
        fprintf(stderr, "private scalar API produced an invalid first row\n");
        return 1;
    }
    first_row = *output;

    // Cached costume models must survive recycling the Match arena.
    for (i = 0; i < 2; ++i) {
        Fighter* fp = (Fighter*) match.fighters[i]->user_data;
        if (msl_memory_context_owns(&match.memory, fp->x108_costume_joint)) {
            fprintf(stderr, "fighter %d caches its costume model in the Match arena\n", i);
            return 1;
        }
    }
    for (i = 0; i < FTKIND_MAX; ++i) {
        const void* copy = i == 0
                               ? (const void*) game_data.source.fighter.kirby_copy.x0
                               : (const void*) game_data.source.fighter.kirby_copy.hats[i - 1];
        if (copy != NULL && msl_memory_context_owns(&match.memory, copy)) {
            fprintf(stderr, "Kirby copy %d is cached in the Match arena\n", i);
            return 1;
        }
    }
    for (i = 0; i < 5 * 12; ++i) {
        const void* model = game_data.source.fighter.kirby_costume_hats[i / 12][i % 12];
        if (model != NULL && msl_memory_context_owns(&match.memory, model)) {
            fprintf(stderr, "Kirby costume model %d is cached in the Match arena\n", i);
            return 1;
        }
    }

    // A reset with the same configuration must construct the same match:
    // its first output row equals the fresh construction's.
    if (msl_core_match_reset(&match, &game_data, &config, &previous_input) !=
            0 ||
        msl_core_match_step(&match, &input, config.frame_pre_random_seed,
                            &(MslCoreStageEvents) { 0 }) != 0) {
        fprintf(stderr, "same-configuration reset failed to construct\n");
        return 1;
    }
    if (memcmp(msl_core_match_output(&match), &first_row, sizeof(first_row)) !=
        0) {
        fprintf(stderr, "same-configuration reset diverged from the fresh "
                        "construction's first row\n");
        return 1;
    }
    msl_core_bind_match(&match);
    msl_core_bind_match_rules(&match.rules);

    if (msl_test_visibility(&match)) return 1;
    if (check_ledge_grabs(&match)) {
        fprintf(stderr, "ledge grabs did not follow the source player\n");
        return 1;
    }
    Player_SetStocks(match.source_slots[0], 0);
    gm_80167320(match.source_slots[0], false);
    msl_core_advance_match_frame();
    if (!match.rules.ended) {
        fprintf(stderr, "singles last stock did not end the match\n");
        return 1;
    }
    config.num_players = 4;
    config.is_teams = 1;
    config.players[2].char_id = config.players[0].char_id;
    config.players[3].char_id = config.players[0].char_id;
    config.players[1].team_id = config.players[2].team_id = 1;
    if (msl_core_match_reset(&match, &game_data, &config, &previous_input) != 0) {
        return 1;
    }
    msl_core_bind_match(&match);
    msl_core_bind_match_rules(&match.rules);
    if (match.rules.ledge_grabs[0] != 0 || check_absent_observation(&match) != 0) return 1;
    Player_SetStocks(match.source_slots[0], 4);
    Player_SetStocks(match.source_slots[1], 2);
    Player_SetStocks(match.source_slots[2], 2);
    Player_SetStocks(match.source_slots[3], 0);
    int first_team_rank = Player_80033BB8(match.source_slots[0]);
    int second_team_rank = Player_80033BB8(match.source_slots[2]);
    if (first_team_rank != 0 || second_team_rank != 0) {
        fprintf(stderr, "doubles standings broke a tie between surviving stocks (%d, %d)\n",
                first_team_rank, second_team_rank);
        return 1;
    }
    Player_SetStocks(match.source_slots[1], 0);
    gm_80167320(match.source_slots[1], false);
    msl_core_advance_match_frame();
    if (match.rules.ended) {
        fprintf(stderr, "doubles ended with a living teammate\n");
        return 1;
    }
    Player_SetStocks(match.source_slots[2], 0);
    gm_80167320(match.source_slots[2], false);
    msl_core_advance_match_frame();
    if (!match.rules.ended) {
        fprintf(stderr, "doubles team elimination did not end the match\n");
        return 1;
    }
    msl_core_match_destroy(&match);
    return 0;
}
