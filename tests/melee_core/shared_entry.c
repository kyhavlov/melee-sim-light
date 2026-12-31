// Compile this consumer independently of the simulator, with the normal
// SysV calling convention. Keep a live value in r15 across each public call.
#include "api.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MSL_COOKIE UINT64_C(0x2ae3c94156fe720b)
#define MSL_CHECK_CALL(call, expected)                                         \
    do {                                                                       \
        __asm__ volatile("" : "+r"(cookie));                                   \
        int ok = (call) == (expected);                                         \
        __asm__ volatile("" : "+r"(cookie));                                   \
        if (!ok || cookie != MSL_COOKIE) {                                     \
            fprintf(stderr, "shared ABI failure: %s\n", #call);                \
            return 1;                                                          \
        }                                                                      \
    } while (0)

// Cover full and partial packets, plus ordinary lanes in the same window.
// The one-row calls always own a single match through the end of the frame.
static int msl_check_windows(const char* root)
{
    enum { lanes = 10, frames = 17, rows = lanes * frames };
    register uintptr_t cookie __asm__("r15") = MSL_COOKIE;
    MslBatch* reference = NULL;
    MslBatch* window = NULL;
    MslMatchConfig configs[lanes];
    MslObservation obs[rows], expected[lanes];
    MslTerminal terminals[rows], ends[lanes];
    MslInput pads[rows] = { 0 };
    uint8_t mask[rows], fresh[rows], resets[lanes];
    unsigned reset_count = 0;
    MSL_CHECK_CALL(msl_batch_create(root, lanes, &reference), MSL_OK);
    MSL_CHECK_CALL(msl_batch_create(root, lanes, &window), MSL_OK);
    for (int i = 0; i < lanes; ++i) {
        configs[i] = msl_match_config_default();
        configs[i].stage = i & 1 ? MSL_STAGE_BATTLEFIELD : MSL_STAGE_YOSHIS_STORY;
        configs[i].random_seed = 947 + 1781 * i;
        configs[i].viewpoint_player = i & 1;
        configs[i].max_frame = 23 + 10 * i;
        if (i == 2)
            configs[i].players[0].character = MSL_CHARACTER_MARTH;
        if (i % 3 == 0)
            configs[i].players[1].character = MSL_CHARACTER_FOX;
    }
    MSL_CHECK_CALL(msl_batch_reset(reference, configs, NULL, expected), MSL_OK);
    MSL_CHECK_CALL(msl_batch_reset(window, configs, NULL, obs), MSL_OK);
    for (int w = 0; w < 32; ++w) {
        for (int j = 0; j < rows; ++j) {
            mask[j] = w != 3 && (j + w) % 5 != 0;
            pads[j].players[0].main_x = ((j + w) % 3 - 1) * 80;
            pads[j].players[1].buttons = (j + w) % 7 ? 0 : MSL_BUTTON_X;
        }
        MSL_CHECK_CALL(msl_batch_step_window_ex(window, frames, configs, pads, mask,
                                                 obs, terminals, fresh), MSL_OK);
        for (int t = 0; t < frames; ++t) {
            int row = t * lanes;
            MSL_CHECK_CALL(msl_batch_step_window_ex(reference, 1, configs, pads + row,
                                                     mask + row, expected, ends, resets),
                           MSL_OK);
            if (memcmp(expected, obs + row, sizeof(expected)) ||
                memcmp(ends, terminals + row, sizeof(ends)) ||
                memcmp(resets, fresh + row, sizeof(resets))) {
                fprintf(stderr, "interleaved window %d diverged on row %d\n", w, t);
                return 1;
            }
            for (int i = 0; i < lanes; ++i)
                reset_count += resets[i];
        }
    }
    MSL_CHECK_CALL((msl_batch_destroy(window), 0), 0);
    MSL_CHECK_CALL((msl_batch_destroy(reference), 0), 0);
    return reset_count < lanes;
}

int main(int argc, char** argv)
{
    register uintptr_t cookie __asm__("r15") = MSL_COOKIE;
    MslBatch* batch = NULL;
    MslMatchConfig config = msl_match_config_default();
    MslObservation obs[2];
    MslTerminal terminals[2];
    MslInput inputs[2] = { 0 };

    if (argc != 2) {
        return 2;
    }
    MSL_CHECK_CALL(msl_batch_create(argv[1], 0, &batch), MSL_INVALID_ARGUMENT);
    MSL_CHECK_CALL(msl_batch_create(argv[1], 1, &batch), MSL_OK);
    MSL_CHECK_CALL(msl_batch_reset(batch, &config, NULL, obs), MSL_OK);
    MSL_CHECK_CALL(msl_batch_step(batch, inputs, obs, terminals), MSL_OK);
    MSL_CHECK_CALL(msl_batch_step_window(batch, 2, inputs, obs, terminals), MSL_OK);
    MSL_CHECK_CALL((msl_batch_destroy(batch), 0), 0);
    return msl_check_windows(argv[1]);
}
