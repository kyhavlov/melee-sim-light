// Compile this consumer independently of the simulator, with the normal
// SysV calling convention. Keep a live value in r15 across each public call.
#include "api.h"

#include <stdint.h>
#include <stdio.h>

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
    return 0;
}
