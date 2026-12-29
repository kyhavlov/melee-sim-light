#include "runtime/scalar.h"

// Count simulated ticks, including the entry tick on reset. Carry only the
// lifetime total across episodes, even when reset clones another lane.
void msl_extension_before_reset(const MslCoreMatch* match, MslResetState* saved)
{
    saved->total_ticks = match->extension.total_ticks;
}

void msl_extension_after_reset(MslCoreMatch* match, const MslResetState* saved)
{
    match->extension = (MslExtensionState) { .total_ticks = saved->total_ticks };
}

void msl_extension_finish_frame(MslCoreMatch* match)
{
    ++match->extension.episode_ticks;
    ++match->extension.total_ticks;
}

bool msl_extension_ended(const MslCoreMatch* match)
{
    return match->extension.episode_ticks >= 3;
}

void msl_extension_terminal(const MslCoreMatch* match, MslTerminal* terminal)
{
    if (msl_extension_ended(match)) {
        terminal->done = terminal->truncated = 1;
    }
}

void msl_extension_publish(const MslCoreMatch* match, void* output, size_t row, bool stepped)
{
    MslTestRow* rows = output;
    rows[row] = (MslTestRow) { match->extension, stepped };
}

MslCoreResult msl_extension_prepare(MslCoreBatch* batch, MslCoreMatchConfig* configs,
                                    const uint8_t* mask)
{
    return MSL_CORE_OK;
}

MslCoreResult msl_extension_start(MslCoreBatch* batch, const uint8_t* mask)
{
    return MSL_CORE_OK;
}

void msl_extension_construct(MslCoreMatch* match) {}
void msl_extension_inputs(MslCoreMatch* match, MslCoreInput* input) {}
void msl_extension_begin_frame(MslCoreMatch* match) {}
void msl_extension_after_simulation(MslCoreMatch* match) {}
void msl_extension_observe(const MslCoreMatch* match, MslObservation* observation) {}
void msl_extension_frozen(MslCoreMatch* match) {}
void msl_extension_damage(struct Fighter* a, struct Fighter* b, float damage, MslDamageKind kind) {}
void msl_extension_item_contact(struct Item* item, struct Fighter* fighter) {}
