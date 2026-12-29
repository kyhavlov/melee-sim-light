#include "runtime/batch_internal.h"
#include "runtime/scalar.h"

#include <stdio.h>
#include <stdlib.h>

#define MSL_CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

int main(int argc, char** argv)
{
    MslBatch* batch = NULL;
    MslMatchConfig configs[] = { msl_match_config_default(), msl_match_config_default() };
    MslInput inputs[6] = { 0 };
    MslObservation observations[6];
    MslTerminal terminals[6];
    MslTestRow rows[6] = { 0 };
    uint8_t fresh[6] = { 0 };
    const uint8_t mask[] = { 0, 1, 0, 1, 1, 0 };
    size_t size, written;

    MSL_CHECK(argc == 2);
    MSL_CHECK(msl_batch_create(argv[1], 2, &batch) == MSL_OK);
    MSL_CHECK(msl_batch_reset(batch, configs, NULL, observations) == MSL_OK);

    // Lane 1 ends on the second step. Its reset takes priority over the mask.
    MslWindow window = { .mask = mask, .owner = batch, .configs = configs,
                         .fresh = fresh, .extension_output = rows };
    MSL_CHECK(msl_core_batch_step_window(batch->runtime, 3, inputs, batch->viewpoint_players,
                                         observations, terminals, &window) == MSL_CORE_OK);
    const unsigned ticks[] = { 1, 2, 1, 3, 2, 1 };
    const unsigned totals[] = { 1, 2, 1, 3, 2, 4 };
    for (unsigned i = 0; i < 6; ++i) {
        MSL_CHECK(rows[i].counts.episode_ticks == ticks[i]);
        MSL_CHECK(rows[i].counts.total_ticks == totals[i]);
        MSL_CHECK(rows[i].stepped == mask[i]);
        MSL_CHECK(terminals[i].done == (i == 3));
        MSL_CHECK(terminals[i].truncated == (i == 3));
        MSL_CHECK(fresh[i] == (i == 5));
    }

    // The identical configs take the shared reset path with distinct histories.
    MSL_CHECK(msl_batch_reset(batch, configs, NULL, observations) == MSL_OK);
    const MslCoreMatch* matches = batch->runtime->matches;
    MSL_CHECK(matches[0].extension.total_ticks == 3);
    MSL_CHECK(matches[1].extension.total_ticks == 5);
    MSL_CHECK(matches[0].extension.episode_ticks == 1);
    MSL_CHECK(matches[1].extension.episode_ticks == 1);

    MSL_CHECK(msl_batch_save_size(batch, 1, &size) == MSL_OK);
    void* save = malloc(size);
    MSL_CHECK(save && msl_batch_save(batch, 1, save, size, &written) == MSL_OK);
    MSL_CHECK(msl_batch_copy(batch, batch, &(uint32_t){1}, &(uint32_t){0}, 1) == MSL_OK);
    MSL_CHECK(matches[1].extension.total_ticks == 3);
    MSL_CHECK(msl_batch_restore(batch, 1, save, written) == MSL_OK);
    MSL_CHECK(matches[1].extension.total_ticks == 5);
    free(save);
    msl_batch_destroy(batch);
    puts("extension: masked windows, automatic and shared resets, copy and restore passed");
    return 0;
}
