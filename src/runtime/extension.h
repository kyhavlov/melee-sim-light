#ifndef MSL_RUNTIME_EXTENSION_H
#define MSL_RUNTIME_EXTENSION_H

// Source-level interface for builds that opt into a native extension.
// Hooks run synchronously on the batch thread. Never retain engine pointers.
#include <stdbool.h>
#include "runtime/batch.h"

typedef struct MslCoreMatch MslCoreMatch;
struct Fighter;
struct Item;

typedef enum MslDamageKind {
    MSL_DAMAGE_FIGHTER, // Accepted fighter hit, already queued.
    MSL_DAMAGE_QUEUED,  // Other accepted damage in the pending sum.
    MSL_DAMAGE_DIRECT,  // Immediately before direct percent application.
} MslDamageKind;

// The extension supplies pointer-free MslExtensionState and MslResetState.
#include <msl_extension.h>

void msl_extension_damage(struct Fighter*, struct Fighter*, float, MslDamageKind);
void msl_extension_item_contact(struct Item*, struct Fighter*);
void msl_extension_construct(MslCoreMatch*);
void msl_extension_inputs(MslCoreMatch*, MslCoreInput*);
void msl_extension_begin_frame(MslCoreMatch*);
void msl_extension_after_simulation(MslCoreMatch*);
void msl_extension_finish_frame(MslCoreMatch*);
void msl_extension_observe(const MslCoreMatch*, MslObservation*);
void msl_extension_terminal(const MslCoreMatch*, MslTerminal*);
bool msl_extension_ended(const MslCoreMatch*);
void msl_extension_frozen(MslCoreMatch*);
void msl_extension_publish(const MslCoreMatch*, void* output, size_t row, bool stepped);
MslCoreResult msl_extension_prepare(MslCoreBatch*, MslCoreMatchConfig*, const uint8_t*);
void msl_extension_before_reset(const MslCoreMatch*, MslResetState*);
void msl_extension_after_reset(MslCoreMatch*, const MslResetState*);
MslCoreResult msl_extension_start(MslCoreBatch*, const uint8_t*);

#endif
