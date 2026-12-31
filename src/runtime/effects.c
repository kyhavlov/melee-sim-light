#include "effects.h"
#include "runtime/context.h"
#include "runtime/secondary.h"

#include "cm/camera.h"
#include "ef/efasync.h"
#include "ef/eflib.h"
#include "ef/efsync.h"
#include "ef/types.h"
#include "gr/ground.h"
#include "lb/lb_00B0.h"
#include "lb/lbarchive.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <baselib/gobj.h>
#include <baselib/gobjplink.h>
#include <baselib/gobjproc.h>
#include <baselib/gobjuserdata.h>
#include <baselib/jobj.h>
#include <baselib/psstructs.h>
#include <baselib/random.h>

#ifdef MSL_CORE_NATIVE
#include "platform/native_dat.h"
#endif

#define msl_effect_banks (msl_bound.effect_data->banks)
#define msl_effect_nodes (msl_bound.effect_state->nodes)
#define msl_effect_free (msl_bound.effect_state->free)

static void msl_effect_consume_bank_command(
    const MslCoreEffectGeneratorBank* data, int index);

static void msl_effect_record_model_generator(int link_no, int bank,
                                              int gfx_id, HSD_JObj* jobj)
{
    MslCoreEffectData* data = (MslCoreEffectData*) msl_bound.effect_data;
    MslCoreEffectModelStart* start;
    int index;

    (void) link_no;
    (void) jobj;
    if (data == NULL || data->recording_common_model < 0 ||
        data->recording_common_model >= MSL_CORE_EFFECT_COMMON_MODEL_CAPACITY)
    {
        return;
    }
    index = data->recording_common_model;
    start = &data->common_model_start[index];
    if (start->count >= MSL_CORE_EFFECT_MODEL_START_CAPACITY) {
        fprintf(stderr, "common effect model %d has too many startup generators\n",
                index + 9);
        abort();
    }
    start->generator_ids[start->count++] = bank * 1000 + gfx_id;
}

static void msl_effect_record_model_start(MslCoreEffectData* data,
                                          int model_id)
{
    EF_EffectDesc* desc = &data->banks[0].models[model_id];
    HSD_JObj* jobj;

    if (desc->model_desc.joint == NULL) {
        return;
    }
    jobj = HSD_JObjLoadJoint(desc->model_desc.joint);
    if (jobj == NULL) {
        fprintf(stderr, "failed to load common effect model %d\n", model_id);
        abort();
    }
    HSD_JObjAddAnimAll(jobj, desc->model_desc.animjoint,
                       desc->model_desc.matanim_joint,
                       desc->model_desc.shapeanim_joint);
    HSD_JObjReqAnimAll(jobj, 0.0F);
    data->recording_common_model = (s8) model_id;
    HSD_JObjAnimAll(jobj);
    data->recording_common_model = -1;
    HSD_JObjRemoveAll(jobj);
}

static void msl_effect_load_bank(MslCoreEffectData* data, int bank,
                                 const char* filename,
                                 const char* symbol)
{
    MslCoreEffectGeneratorBank* effect_bank = &data->banks[bank];
#ifdef MSL_CORE_NATIVE
    effect_bank->archive = lbArchive_LoadArchive(filename);
    if (msl_native_effect_bank(effect_bank->archive, symbol,
                               &effect_bank->count, &effect_bank->id_base,
                               &effect_bank->commands) != 0)
    {
        fprintf(stderr, "%s has invalid %s command data\n", filename,
                symbol);
        abort();
    }
    if (bank == 0) {
        effect_bank->models =
            msl_native_effect_models(
                effect_bank->archive, symbol,
                MSL_CORE_EFFECT_COMMON_MODEL_CAPACITY);
        if (effect_bank->models == NULL) {
            fprintf(stderr, "%s has invalid common effect model data\n",
                    filename);
            abort();
        }
    }
#else
    void** table = NULL;
    int* command_bank;
    u16 version;

    effect_bank->archive =
        lbArchive_80016DBC(filename, &table, symbol, MSL_LBARCHIVE_END);
    if (table == NULL) {
        fprintf(stderr, "%s is missing %s command data\n", filename, symbol);
        abort();
    }
    if (table[0] == NULL && table[1] == NULL) {
        // A model-only effect archive carries no particle banks and retail
        // skips psInitDataBank entirely (EfDkData.dat is the supported-domain
        // case). Publish an empty command bank so generator lookups consume
        // nothing. refs/melee/src/melee/ef/efasync.c::efAsync_LoadSync
        effect_bank->command_bank = NULL;
        effect_bank->count = 0;
        effect_bank->commands = NULL;
        effect_bank->id_base = 0;
        return;
    }
    if (table[0] == NULL) {
        fprintf(stderr, "%s is missing %s command data\n", filename, symbol);
        abort();
    }
    command_bank = table[0];
    effect_bank->command_bank = command_bank;
    version = *(u16*) command_bank;
    switch (version) {
    case 0:
        effect_bank->count = command_bank[1];
        effect_bank->commands = (HSD_PSCmdList**) (command_bank + 2);
        effect_bank->id_base = 0;
        break;
    case 0x40:
    case 0x41:
    case 0x42:
    case 0x43:
        effect_bank->count = command_bank[1] + command_bank[2];
        effect_bank->commands =
            (HSD_PSCmdList**) (command_bank + 3);
        effect_bank->id_base = command_bank[1];
        break;
    default:
        fprintf(stderr, "%s has unsupported particle command version %x\n",
                filename, version);
        abort();
    }
    if (bank == 0) {
        // efAsync_LoadSync publishes &table[2] as the EF_EffectDesc array.
        // refs/melee/src/melee/ef/efasync.c::efAsync_LoadSync
        effect_bank->models = (EF_EffectDesc*) &table[2];
    }
#endif
}

void msl_effect_projection_bind(const MslCoreEffectData* data,
                                MslCoreEffectState* state)
{
    msl_bound.effect_data = data;
    msl_bound.effect_state = state;
}

void msl_effect_game_data_init(MslCoreEffectData* data)
{
    memset(data, 0, sizeof(*data));
    data->recording_common_model = -1;
    msl_effect_load_bank(data, 0, "/EfCoData.dat", "effCommonDataTable");
    // Mario and Dr. Mario share efAsync bank 1 (ftData_UnkBytePerCharacter
    // maps both kinds to 1).
    msl_effect_load_bank(data, 1, "/EfMrData.dat", "effMarioDataTable");
    // Samus owns efAsync bank 2 (ftData_UnkBytePerCharacter maps
    // FTKIND_SAMUS to 2).
    msl_effect_load_bank(data, 2, "/EfSsData.dat", "effSamusDataTable");
    msl_effect_load_bank(data, 3, "/EfFxData.dat", "effFoxDataTable");
    // Donkey Kong owns efAsync bank 8 (ftData_UnkBytePerCharacter maps
    // FTKIND_DONKEY to 8).
    msl_effect_load_bank(data, 8, "/EfDkData.dat", "effDonkeyDataTable");
    // Yoshi owns efAsync bank 9 (ftData_UnkBytePerCharacter maps
    // FTKIND_YOSHI to 9). Both Yoshi-reachable efSync generator ids
    // (0x4CD/0x4CE -> 0x2328) resolve into this bank.
    msl_effect_load_bank(data, 9, "/EfYsData.dat", "effYoshiDataTable");
    // Ness owns efAsync bank 10 (ftData_UnkBytePerCharacter maps FTKIND_NESS
    // to 10). EfNsData.dat is MODEL-ONLY -- both leading effNessDataTable
    // words are unrelocated NULLs, the same shape as EfDkData.dat -- so
    // retail efAsync_LoadSync skips psInitDataBank and the hosted loader
    // publishes an empty command bank. Every Ness-reachable efSync id
    // (0x4EE/0x4EF from PK Thunder, 0x4F0 from PSI Magnet) is a pure efLib
    // model create, so no generator RNG projection consumes bank-10 ids.
    // refs/melee/src/melee/ef/efasync.c::efAsync_LoadSync
    msl_effect_load_bank(data, 10, "/EfNsData.dat", "effNessDataTable");
    // Link and Young Link share efAsync bank 6 (ftData_UnkBytePerCharacter
    // maps FTKIND_LINK and FTKIND_CLINK to 6; there is no EfClData.dat).
    // EfLkData.dat is MODEL-ONLY -- both leading effLinkDataTable words are
    // unrelocated NULLs, the EfDkData.dat/EfNsData.dat shape -- so the hosted
    // loader publishes an empty command bank. Every Link-reachable efSync id
    // (0x4BB/0x4BC from the spin attack) is a pure efLib model create on
    // bank-6 model ids 0x1770..0x1773, and the item-side ids (0x448 arrow
    // sparkle, 0x41C/0x3F1 hookshot) resolve into the already-loaded common
    // bank 0, so no generator RNG projection consumes bank-6 ids.
    // refs/melee/src/melee/ef/efasync.c::{efAsync_DatEntries,efAsync_LoadSync}
    msl_effect_load_bank(data, 6, "/EfLkData.dat", "effLinkDataTable");
    msl_effect_load_bank(data, 13, "/EfMtData.dat", "effMewtwoDataTable");
    msl_effect_load_bank(data, 12, "/EfKpData.dat", "effKoopaDataTable");
    // Pikachu owns efAsync bank 7 (ftData_UnkBytePerCharacter maps
    // FTKIND_PIKACHU to 7; Pichu shares the bank in retail).
    msl_effect_load_bank(data, 7, "/EfPkData.dat", "effPikachuDataTable");
    // Popo and Nana share efAsync bank 14 (ftData_UnkBytePerCharacter maps
    // both kinds to 14).
    msl_effect_load_bank(data, 14, "/EfIcData.dat", "effIceclimberDataTable");
    msl_effect_load_bank(data, 18, "/EfLgData.dat", "effLuigiDataTable");
    // Kirby owns efAsync bank 5, and each copy ability loads its own bank
    // through ftKb_SpecialN_800EED50 (ftKb_Init_803CB46C maps fighter kinds
    // to banks 20..48; the kinds whose table entry is NULL load nothing).
    // refs/melee/src/melee/ef/efasync.c::efAsync_DatEntries
    // refs/melee/src/melee/ft/chara/ftKirby/ftkirby.c::ftKb_Init_803CB46C
    msl_effect_load_bank(data, 5, "/EfKbData.dat", "effKirbyDataTable");
    msl_effect_load_bank(data, 20, "/EfKbMs.dat", "effKirbyMarsDataTable");
    msl_effect_load_bank(data, 21, "/EfKbZd.dat", "effKirbyZeldaDataTable");
    msl_effect_load_bank(data, 32, "/EfKbMr.dat", "effKirbyMarioDataTable");
    msl_effect_load_bank(data, 33, "/EfKbFx.dat", "effKirbyFoxDataTable");
    msl_effect_load_bank(data, 34, "/EfKbSs.dat", "effKirbySamusDataTable");
    msl_effect_load_bank(data, 36, "/EfKbPk.dat", "effKirbyPikachuDataTable");
    msl_effect_load_bank(data, 37, "/EfKbLg.dat", "effKirbyLuigiDataTable");
    msl_effect_load_bank(data, 38, "/EfKbCa.dat", "effKirbyCaptainDataTable");
    msl_effect_load_bank(data, 39, "/EfKbDk.dat", "effKirbyDonkeyDataTable");
    msl_effect_load_bank(data, 41, "/EfKbKp.dat", "effKirbyKoopaDataTable");
    msl_effect_load_bank(data, 46, "/EfKbIc.dat", "effKirbyIceDataTable");
    msl_effect_load_bank(data, 47, "/EfKbGn.dat", "effKirbyGanonDataTable");
    msl_effect_load_bank(data, 48, "/EfKbFe.dat", "effKirbyEmblemDataTable");
    // efLib_Create queues each common model's frame-zero animation, and both
    // efAsync_Dispatch and efSync_Spawn drain that queue before returning.
    // Record its data-defined DPtcl generator events once while allocation is
    // legal; runtime replays only their RNG-bearing generator initialization
    // through the immutable catalog below.
    // refs/melee/src/melee/ef/{efasync.c::efAsync_Dispatch,
    //     efsync.c::efSync_Spawn,eflib.c::efLib_Cb_DPtcl}
    // refs/melee/src/sysdolphin/baselib/jobj.c::JObjUpdateFunc
    msl_effect_projection_bind(data, NULL);
    HSD_JObjSetDPtclCallback(msl_effect_record_model_generator);
    for (int model_id = 0;
         model_id < MSL_CORE_EFFECT_COMMON_MODEL_CAPACITY; ++model_id)
    {
        msl_effect_record_model_start(data, model_id);
    }
    HSD_JObjSetDPtclCallback(NULL);
}

#ifndef MSL_CORE_NATIVE
// psInitDataBankLoad's header parse for an in-place command bank; entries
// stay bank-relative (msl_effect_consume_bank_command relocates them).
// refs/melee/src/sysdolphin/baselib/particle.c::psInitDataBankLoad
static int msl_effect_parse_command_bank(MslCoreEffectGeneratorBank* bank,
                                         int* command_bank)
{
    u16 version;

    memset(bank, 0, sizeof(*bank));
    if (command_bank == NULL) {
        return 0;
    }
    version = *(u16*) command_bank;
    bank->command_bank = command_bank;
    if (version == 0) {
        bank->count = command_bank[1];
        bank->commands = (HSD_PSCmdList**) (command_bank + 2);
    } else if (version >= 0x40 && version <= 0x43) {
        bank->count = command_bank[1] + command_bank[2];
        bank->commands = (HSD_PSCmdList**) (command_bank + 3);
        bank->id_base = command_bank[1];
    } else {
        return -1;
    }
    return 0;
}
#endif

#ifdef MSL_CORE_NATIVE
int msl_effect_load_stage_bank(MslCoreEffectData* data,
                               s32 internal_stage_id, HSD_Archive* archive)
{
    MslCoreEffectGeneratorBank* bank;

    if ((u32) internal_stage_id >= sizeof(data->stage_banks) /
                                      sizeof(data->stage_banks[0]))
    {
        return -1;
    }
    bank = &data->stage_banks[internal_stage_id];
    bank->archive = archive;
    return msl_native_particle_bank(archive, "map_ptcl", &bank->count,
                                    &bank->id_base, &bank->commands);
}
#endif

// efLib_Cb_DPtcl -> grLib_801C99C0 -> hsd_8039F05C: stage generators
// consume gameplay RNG during joint animation, before fighter CPU decisions.
static void msl_effect_match_dptcl(int link_no, int bank, int gfx_id,
                                   HSD_JObj* jobj)
{
    if (bank != 0x1E || msl_bound.effect_state == NULL) {
        return;
    }
#ifdef MSL_CORE_NATIVE
    msl_effect_consume_bank_command(
        &msl_bound.effect_data->stage_banks[stage_info.internal_stage_id],
        gfx_id);
#else
    MslCoreEffectGeneratorBank data;
    if (msl_effect_parse_command_bank(&data, (int*) stage_info.map_ptcl) == 0) {
        msl_effect_consume_bank_command(&data, gfx_id);
    }
#endif
}

void msl_effect_install_match_callbacks(void)
{
    HSD_JObjSetDPtclCallback(msl_effect_match_dptcl);
}

void msl_effect_match_init(const MslCoreEffectData* data,
                           MslCoreEffectState* state)
{
    int i;

    memset(state, 0, sizeof(*state));
    msl_effect_projection_bind(data, state);
    msl_effect_free = NULL;
    for (i = MSL_CORE_EFFECT_QUEUE_CAPACITY - 1; i >= 0; --i) {
        msl_effect_nodes[i].next = msl_effect_free;
        msl_effect_free = &msl_effect_nodes[i];
    }
}

static MslCoreEffectQueueNode* msl_effect_alloc(void)
{
    MslCoreEffectQueueNode* node = msl_effect_free;
    if (node == NULL) {
        fprintf(stderr, "headless effect queue exhausted (%d nodes)\n",
                MSL_CORE_EFFECT_QUEUE_CAPACITY);
        abort();
    }
    msl_effect_free = node->next;
    memset(node, 0, sizeof(*node));
    return node;
}

u32 msl_effect_queue_used(void)
{
    u32 free_count = 0;
    const MslCoreEffectQueueNode* node;
    if (msl_bound.effect_state == NULL) {
        return 0;
    }
    for (node = msl_effect_free; node != NULL; node = node->next) {
        free_count += 1;
    }
    return (u32) MSL_CORE_EFFECT_QUEUE_CAPACITY - free_count;
}

void msl_effect_queue_dump(void)
{
    u8 is_free[MSL_CORE_EFFECT_QUEUE_CAPACITY] = {0};
    const MslCoreEffectQueueNode* node;
    int i;
    if (msl_bound.effect_state == NULL) {
        return;
    }
    for (node = msl_effect_free; node != NULL; node = node->next) {
        is_free[node - msl_effect_nodes] = 1;
    }
    for (i = 0; i < MSL_CORE_EFFECT_QUEUE_CAPACITY; ++i) {
        if (!is_free[i]) {
            fprintf(stderr,
                    "effect node %d checked out: spawn_kind=%u gfx_id=0x%x\n",
                    i, msl_effect_nodes[i].spawn_kind,
                    (unsigned) msl_effect_nodes[i].gfx_id);
        }
    }
}

static void msl_effect_release(MslCoreEffectQueueNode* node)
{
    node->next = msl_effect_free;
    msl_effect_free = node;
}

static void msl_effect_consume_generator_rng(s32 generator_id)
{
    int bank = generator_id / 1000;
    // hsd_8039EFAC(linkNo, bank, id) indexes ptclref[bank] by the full
    // generator id (Mario's fireball: bank 1, 0x3E9), and a version-0x4x bank
    // lists [id_base, count) at those ids. The id modulo 1000 is below
    // id_base for every such bank and found nothing.
    // refs/melee/src/sysdolphin/baselib/generator.c::hsd_8039F05C
    int index = generator_id;

    if (bank < 0 || bank >= (int) (sizeof(msl_effect_banks) /
                                   sizeof(msl_effect_banks[0])))
    {
        return;
    }
    msl_effect_consume_bank_command(&msl_effect_banks[bank], index);
}

// hsd_8039F05C's gate for one generator of a bank: a generator whose command
// list is not a static kind and has a nonnegative random spread draws once.
static void msl_effect_consume_bank_command(
    const MslCoreEffectGeneratorBank* data, int index)
{
    HSD_PSCmdList* command;

    // Only [id_base, count) is present in the immutable command array.
    if (index < data->id_base || index >= data->count ||
        data->commands == NULL)
    {
        return;
    }
    // Particle command entries are bank-relative offsets, not ordinary DAT
    // relocations. psInitDataBankLocate adds the command-bank base in place;
    // keep the immutable archive bytes and perform the same relocation here.
    // refs/melee/src/sysdolphin/baselib/particle.c::psInitDataBankLocate
    command = data->commands[index - data->id_base];
#ifndef MSL_CORE_NATIVE
    if (command != NULL) {
        command = (HSD_PSCmdList*) ((u8*) data->command_bank + (u32) command);
    }
#endif
    if (command != NULL && !(command->kind & 0x100) && command->random >= 0.0F)
    {
        // refs/melee/src/sysdolphin/baselib/particle.c::hsd_8039F05C
        (void) HSD_Randf();
    }
}

static void msl_effect_consume_common_model_start(int model_id)
{
    const MslCoreEffectModelStart* start;
    int i;

    if (model_id < 0 ||
        model_id >= MSL_CORE_EFFECT_COMMON_MODEL_CAPACITY)
    {
        return;
    }
    start = &msl_bound.effect_data->common_model_start[model_id];
    for (i = 0; i < start->count; ++i) {
        msl_effect_consume_generator_rng(start->generator_ids[i]);
    }
}

static void msl_effect_release_model_slot(void* data)
{
    MslCoreEffectModelSlot* slot = data;
    slot->parent = NULL;
    slot->lifetime = 0;
}

void msl_age_effects(HSD_GObj* gobj)
{
    while (gobj) {
        HSD_GObj* next = gobj->next;
        if (gobj->classifier == HSD_GOBJ_CLASS_EFFECT) {
            MslCoreEffectModelSlot* slot = gobj->user_data;
            if (slot->state_flags != EF_STATE_PAUSED) {
                if (slot->state_flags == EF_STATE_ENTERING_PAUSE)
                    slot->state_flags = EF_STATE_PAUSED;
                if (!--slot->lifetime)
                    HSD_GObjPLink_80390228(gobj);
            }
        }
        gobj = next;
    }
}

static void msl_effect_spawn_common_model(HSD_GObj* parent, int model_id)
{
    const EF_EffectDesc* desc = &msl_effect_banks[0].models[model_id];
    u16 lifetime = desc->lifetime;

    // Finite common impact effects share the GObj allocator with items.
    // Their source lifetime affects deferred tip-hit credit when a freed
    // item slot is reused. Keep their allocation and priority-15 expiry.
    // refs/melee/src/melee/ef/{efasync.c::efAsync_Dispatch,eflib.c::efLib_Create}
    if (lifetime != 0 && msl_bound.effect_state != NULL) {
        MslCoreEffectModelSlot* slots = msl_bound.effect_state->model_slots;
        MslCoreEffectModelSlot* slot = slots;
        while (slot != slots + MSL_CORE_EFFECT_MODEL_SLOT_CAPACITY &&
               slot->lifetime != 0)
        {
            ++slot;
        }
        if (slot == slots + MSL_CORE_EFFECT_MODEL_SLOT_CAPACITY) {
            // efLib_RemoveLast frees the oldest effect on process link 11.
            HSD_GObj* oldest = HSD_GObj_Entities->x2C;
            while (oldest->classifier != HSD_GOBJ_CLASS_EFFECT) {
                oldest = oldest->next;
            }
            slot = oldest->user_data;
            HSD_GObjPLink_80390228(oldest);
        }
        HSD_GObj* gobj = GObj_Create(HSD_GOBJ_CLASS_EFFECT, 11, 0);
        slot->parent = parent;
        slot->lifetime = lifetime + 1;
        // efAsync_Dispatch leaves model 0x27 subject to hitlag pauses.
        slot->state_flags = model_id == 0x27 ? EF_STATE_ACTIVE : EF_STATE_ASYNC;
        GObj_InitUserData(gobj, 8, msl_effect_release_model_slot, slot);
    }
    msl_effect_consume_common_model_start(model_id);
}

static void msl_effect_set_pause(HSD_GObj* parent, u8 state)
{
    for (HSD_GObj* gobj = HSD_GObj_Entities->x2C; gobj != NULL; gobj = gobj->next) {
        if (gobj->classifier == HSD_GOBJ_CLASS_EFFECT) {
            MslCoreEffectModelSlot* slot = gobj->user_data;
            if (slot->parent == parent && !(slot->state_flags & EF_STATE_ASYNC)) {
                slot->state_flags = state;
            }
        }
    }
}

void efLib_PauseAll(HSD_GObj* parent)
{
    msl_effect_set_pause(parent, EF_STATE_ENTERING_PAUSE);
}

void efLib_ResumeAll(HSD_GObj* parent)
{
    msl_effect_set_pause(parent, EF_STATE_ACTIVE);
}

void efLib_DestroyAll(HSD_GObj* parent)
{
    for (HSD_GObj* gobj = HSD_GObj_Entities->x2C; gobj != NULL;) {
        HSD_GObj* next = gobj->next;
        if (gobj->classifier == HSD_GOBJ_CLASS_EFFECT) {
            const MslCoreEffectModelSlot* slot = gobj->user_data;
            if (slot->parent == parent) {
                HSD_GObjPLink_80390228(gobj);
            }
        }
        gobj = next;
    }
}

static void msl_effect_consume_common_dispatch_generator(s32 gfx_id)
{
    s32 generator_id = -1;

    // Direct projection of the generator-producing cases in
    // refs/melee/src/melee/ef/efasync.c::efAsync_Dispatch. Model-backed
    // effects do not touch HSD RNG during creation and are absent headlessly.
    switch (gfx_id) {
    case 0x3E9: generator_id = 0xC; break;
    case 0x3EA: generator_id = 0x14; break;
    case 0x3ED:
        msl_effect_consume_generator_rng(0x50);
        generator_id = 0x54;
        break;
    case 0x3EF:
    case 0x3F0: generator_id = 0x42; break;
    case 0x3F1:
    case 0x3F2: generator_id = 0x14B; break;
    case 0x3F3: generator_id = 0xB; break;
    case 0x3F4: generator_id = 0x48; break;
    case 0x3FE: generator_id = 0x107; break;
    case 0x400:
    case 0x401: generator_id = 0x5A; break;
    case 0x402: generator_id = 0x59; break;
    case 0x403: generator_id = 0x5E; break;
    case 0x405: generator_id = 0x2C; break;
    case 0x407: generator_id = 0x3C; break;
    case 0x408: generator_id = 0x3E; break;
    case 0x409: generator_id = 0xE2; break;
    case 0x40A: generator_id = 0x241; break;
    case 0x40B: generator_id = 0x242; break;
    case 0x40C:
    case 0x40D: generator_id = 0x19; break;
    case 0x40E: generator_id = 0x43; break;
    case 0x40F: generator_id = 0xE3; break;
    case 0x410: generator_id = 0x22A; break;
    case 0x411: generator_id = 0x4B; break;
    case 0x412: generator_id = 0x13; break;
    case 0x413: generator_id = 0x37; break;
    case 0x414: generator_id = 0xE1; break;
    case 0x416: generator_id = 0x196; break;
    case 0x41B: generator_id = 0x31; break;
    case 0x41C: generator_id = 0x5D; break;
    case 0x41E: generator_id = 0x55; break;
    case 0x41F: generator_id = 0x5C; break;
    case 0x420: generator_id = 0x159; break;
    case 0x421: generator_id = 0x3F; break;
    case 0x422: generator_id = 0x5B; break;
    case 0x425: generator_id = 0x7E; break;
    case 0x426: generator_id = 0x7F; break;
    case 0x428:
    case 0x43F: generator_id = 0xCA; break;
    case 0x429: generator_id = 0xCE; break;
    case 0x42A: generator_id = 0xCF; break;
    case 0x42D: generator_id = 0x121; break;
    case 0x42E: generator_id = 0x13C; break;
    case 0x430: generator_id = 0x140; break;
    case 0x432: generator_id = 0x145; break;
    case 0x433: generator_id = 0x115; break;
    case 0x434: generator_id = 0x14D; break;
    case 0x435: generator_id = 0x14E; break;
    case 0x436: generator_id = 0x153; break;
    case 0x437: generator_id = 0x156; break;
    case 0x43A: generator_id = 0x193; break;
    case 0x43B: generator_id = 0x192; break;
    case 0x43C: generator_id = 0x1A0; break;
    case 0x43D: generator_id = 0x1AF; break;
    case 0x440: generator_id = 0x1D8; break;
    case 0x441: generator_id = 0x1FB; break;
    case 0x442: generator_id = 0x1DC; break;
    case 0x443: generator_id = 0x1F1; break;
    case 0x444: generator_id = 0x1FF; break;
    case 0x445: generator_id = 0x209; break;
    case 0x446: generator_id = 0x1B; break;
    case 0x448: generator_id = 0x92; break;
    case 0x44A:
    case 0x44B:
    case 0x44C: generator_id = 0x237; break;
    case 0x44D: generator_id = 0x48; break;
    case 0x44E:
    case 0x457: generator_id = 0xDA; break;
    case 0x44F:
    case 0x458: generator_id = 0xDB; break;
    case 0x450:
    case 0x459: generator_id = 0xDC; break;
    case 0x451:
    case 0x45A: generator_id = 0xDD; break;
    case 0x452: generator_id = 0x21E; break;
    case 0x453: generator_id = 0x234; break;
    case 0x454: generator_id = 0x235; break;
    case 0x455: generator_id = 0x236; break;
    case 0x456: generator_id = 0x23D; break;
    case 0x45B: generator_id = 0x8C; break;
    case 0x45C: generator_id = 0x8D; break;
    case 0x45D: generator_id = 0x23F; break;
    case 0x45E: generator_id = 0x240; break;
    case 0x45F: generator_id = 0x8E; break;
    case 0x460: generator_id = 0x99; break;
    case 0x461: generator_id = 0x95; break;
    case 0x462: generator_id = 0x219; break;
    case 0x465: generator_id = 0x88; break;
    case 0x466: generator_id = 0x89; break;
    case 0x467: generator_id = 0x8A; break;
    case 0x46A: generator_id = 0xAC; break;
    case 0x46C: generator_id = 0x9E; break;
    case 0x46E: generator_id = 0xAE; break;
    case 0x46F: generator_id = 0xA0; break;
    case 0x470: generator_id = 0x21B; break;
    case 0x471: generator_id = 0x220; break;
    case 0x472: generator_id = 0x131; break;
    case 0x473: generator_id = 0x82; break;
    case 0x474: generator_id = 0xF7; break;
    case 0x475: generator_id = 0xFC; break;
    case 0x476: generator_id = 0xFF; break;
    case 0x477: generator_id = 0x7918; break;
    }
    if (generator_id >= 0) {
        msl_effect_consume_generator_rng(generator_id);
    }
}

void* efSync_Spawn(s32 gfx_id, HSD_GObj* gobj, ...)
{
    // Immediate generator initialization and explicit dispatch randomness
    // share the gameplay HSD stream. The lookup above reads `kind` and
    // `random` directly from EfCoData/EfFxData and
    // applies hsd_8039F05C's source gate.
    // refs/melee/src/melee/ef/{efsync.c,efasync.c,efalt.c}
    // refs/melee/src/sysdolphin/baselib/particle.c::hsd_8039F05C
    if (gfx_id < 0x250 || gfx_id / 1000 == 0x1E) {
        msl_effect_consume_generator_rng(gfx_id);
    } else if (gfx_id < 0x478) {
        msl_effect_consume_common_dispatch_generator(gfx_id);
    } else if (gfx_id == 0x48D) {
        // refs/melee/src/melee/ef/efalt.c::efAlt_Spawn Fox reflector pulse.
        msl_effect_consume_generator_rng(0xBC0);
    } else {
        switch (gfx_id) {
        // Mario/Dr. Mario efAlt cases: fireball spawn pairs a model effect
        // with bank-1 generator 0x3E9; the fireball trail (0x47B) and both
        // cape flourishes (0x47D/0x47E) are generators alone. The tornado
        // (0x47C) is model-backed only. Doc's pill sparkle (0x4A0) resolves
        // to generator 0x7D02 in efAsync bank 32 (EfKbMr.dat), which is not
        // loaded outside Kirby-hat matches, so it consumes nothing here.
        // refs/melee/src/melee/ef/efalt.c
        case 0x47A: msl_effect_consume_generator_rng(0x3E9); break;
        case 0x47B: msl_effect_consume_generator_rng(0x3EB); break;
        case 0x47D: msl_effect_consume_generator_rng(0x3F0); break;
        case 0x47E: msl_effect_consume_generator_rng(0x3F1); break;
        case 0x4A0: msl_effect_consume_generator_rng(0x7D02); break;
        // Kirby efAlt cases (bank 5 and the copy banks): generator-backed
        // spawns draw their dispatcher gate; the model creations (0x494..
        // 0x499, 0x49D, 0x4A4, 0x4A9..0x4AC, 0x4B3..0x4B9) consume nothing.
        // 0x49A inhale wind, 0x49B/0x49C Stone transform and impact, 0x49E
        // spit star, 0x49F Mario copy fireball, 0x4A1..0x4A3 Samus copy
        // charge, 0x4A5..0x4A8 Bowser copy breath, 0x4AD Pikachu copy jolt,
        // 0x4AE..0x4B0 Ice Climbers copy shot, 0x4B1/0x4B2 Luigi copy
        // fireball. refs/melee/src/melee/ef/efalt.c::efAlt_Spawn
        case 0x49A: msl_effect_consume_generator_rng(0x138B); break;
        case 0x49B: msl_effect_consume_generator_rng(0x138F); break;
        case 0x49C: msl_effect_consume_generator_rng(0x1395); break;
        case 0x49E: msl_effect_consume_generator_rng(0x206); break;
        case 0x49F: msl_effect_consume_generator_rng(0x7D00); break;
        case 0x4A1: msl_effect_consume_generator_rng(0x84D4); break;
        case 0x4A2: msl_effect_consume_generator_rng(0x84D2); break;
        case 0x4A3: msl_effect_consume_generator_rng(0x84D3); break;
        case 0x4A5: msl_effect_consume_generator_rng(0xA028); break;
        case 0x4A6: msl_effect_consume_generator_rng(0xA029); break;
        case 0x4A7: msl_effect_consume_generator_rng(0xA02A); break;
        case 0x4A8: msl_effect_consume_generator_rng(0xA02B); break;
        case 0x4AD: msl_effect_consume_generator_rng(0x8CA0); break;
        case 0x4AE: msl_effect_consume_generator_rng(0xB3B0); break;
        case 0x4AF: msl_effect_consume_generator_rng(0xB3B1); break;
        case 0x4B0: msl_effect_consume_generator_rng(0xB3B6); break;
        case 0x4B1: msl_effect_consume_generator_rng(0x9088); break;
        case 0x4B2: msl_effect_consume_generator_rng(0x908A); break;
        case 0x4BD: msl_effect_consume_generator_rng(0x1B58); break;
        case 0x4BE: msl_effect_consume_generator_rng(0x1B5C); break;
        case 0x4BF:
            msl_effect_consume_generator_rng(0x1B5D);
            msl_effect_consume_generator_rng(0x5F);
            break;
        case 0x4C3: msl_effect_consume_generator_rng(0x24C); break;
        case 0x4CD:
        case 0x4CE: msl_effect_consume_generator_rng(0x2328); break;
        case 0x4D1: msl_effect_consume_generator_rng(0x64); break;
        case 0x4D3:
            msl_effect_consume_generator_rng(0x172);
            msl_effect_consume_generator_rng(0x173);
            break;
        case 0x4D4: msl_effect_consume_generator_rng(0x11E); break;
        case 0x4D8: msl_effect_consume_generator_rng(0x61); break;
        case 0x4DF: msl_effect_consume_generator_rng(0x143); break;
        case 0x4E3: msl_effect_consume_generator_rng(0x18A); break;
        case 0x4E4: msl_effect_consume_generator_rng(0x194); break;
        case 0x4E5: msl_effect_consume_generator_rng(0x17D); break;
        case 0x4E6: msl_effect_consume_generator_rng(0x17E); break;
        case 0x4E7: msl_effect_consume_generator_rng(0x196); break;
        case 0x4F8: msl_effect_consume_generator_rng(0x6E); break;
        case 0x4F9: msl_effect_consume_generator_rng(0x1C8); break;
        case 0x4FA: msl_effect_consume_generator_rng(0x166); break;
        case 0x4FB: msl_effect_consume_generator_rng(0x71); break;
        case 0x502: msl_effect_consume_generator_rng(0x1A6); break;
        case 0x503: msl_effect_consume_generator_rng(0x6A); break;
        case 0x504: msl_effect_consume_generator_rng(0x6D); break;
        case 0x505: msl_effect_consume_generator_rng(0x79); break;
        // Luigi fireball spawn pairs a model effect with generator 0x4650;
        // the fizzle-out is generator 0x4652 alone. The cyclone (0x509) is
        // model-backed only. refs/melee/src/melee/ef/efsync.c
        case 0x507: msl_effect_consume_generator_rng(0x4650); break;
        case 0x508: msl_effect_consume_generator_rng(0x4652); break;
        case 0x50A: msl_effect_consume_generator_rng(0x5F); break;
        }
    }

    switch (gfx_id) {
    case 0x3E8: {
        int model_id = HSD_Randi(8) == 0 ? 9 : 10;
        msl_effect_spawn_common_model(gobj, model_id);
        break;
    }
    case 0x3EB:
        msl_effect_spawn_common_model(gobj, 7);
        break;
    case 0x3EC:
        msl_effect_spawn_common_model(gobj, 8);
        (void) HSD_Randf();
        break;
    case 0x3EE:
        msl_effect_spawn_common_model(gobj, 0x27);
        (void) HSD_Randf();
        break;
    // The smoke/impact puff family dispatches straight model creations
    // (efLib_Create_Attach_Pos(gfx - 0x3E5)) with no dispatcher randomness;
    // their frame-zero DPtcl events still initialize RNG-bearing generators.
    // Popo's damage-animation GFXSpawn 0x3F8 sits one draw ahead of the
    // DamageFlyRoll roll on the bf-marth/medium-marth launches.
    // refs/melee/src/melee/ef/efasync.c::efAsync_Dispatch
    case 0x3F5:
    case 0x3F6:
    case 0x3F7:
    case 0x3F8:
    case 0x3F9:
    case 0x3FA:
    case 0x3FB:
    case 0x3FC:
        msl_effect_spawn_common_model(gobj, gfx_id - 0x3E5);
        break;
    // Large fire impact: efLib_Create_Attach_Pos(3, ...) whose frame-zero
    // DPtcl events initialize the explosion's generator fan-out (observed as
    // the retail 60-draw block ahead of the DamageFlyRoll roll on Mario
    // f-smash hits). refs/melee/src/melee/ef/efasync.c::efAsync_Dispatch
    case 0x3FD:
        msl_effect_spawn_common_model(gobj, 3);
        break;
    // Yoshi ground-pound landing dust and Egg Roll wall bump: straight
    // model creations (efLib_Create_Attach_Pos(5) and (4)) with no
    // dispatcher randomness; their frame-zero DPtcl events still initialize
    // RNG-bearing generators.
    // refs/melee/src/melee/ef/efasync.c::efAsync_Dispatch
    case 0x3FF:
        msl_effect_spawn_common_model(gobj, 5);
        break;
    case 0x404:
        msl_effect_spawn_common_model(gobj, 0x18);
        break;
    case 0x406:
        msl_effect_spawn_common_model(gobj, 4);
        break;
    case 0x427: {
        int i;
        for (i = 0; i < 6; ++i) {
            (void) HSD_Randf();
            (void) HSD_Randf();
        }
        break;
    }
    case 0x4CF:
    case 0x4D0: {
        int i;
        for (i = 0; i < 12; ++i) {
            (void) HSD_Randf();
            (void) HSD_Randf();
            (void) HSD_Randf();
        }
        break;
    }
    }
    return NULL;
}

static void msl_effect_process(HSD_GObj* gobj, MslCoreEffectQueueNode* node)
{
    Vec3 position;
    Vec3* offset = NULL;

    // Retail efAsync_QueueProcessDeferred resolves position effects before
    // dispatch. The matrix read can update a grab constraint's local SRT
    // before ftCo_800DB500 saves it for release.
    switch (node->spawn_kind) {
    case EF_SPAWN_POS_OFFSET:
    case EF_SPAWN_POS_OFFSET_PARAM:
    case EF_SPAWN_POS_OFFSET_PARAM2:
        offset = &node->params;
        // fall through
    case EF_SPAWN_POS:
    case EF_SPAWN_POS_PARAM:
        if (node->jobj != NULL) {
            if (node->jobj->parent != NULL) {
                HSD_JObjSetupMatrix(node->jobj);
            } else {
                lb_8000B1CC(node->jobj, offset, &position);
            }
        }
        break;
    case EF_SPAWN_CAMERA_SHAKE:
        lb_8000B1CC(node->jobj, &node->params, &position);
        Camera_80030E44(node->gfx_id, &position);
        return;
    default:
        break;
    }
    efSync_Spawn(node->gfx_id, gobj);
}

void efAsync_QueueFlush(HSD_GObj* gobj, void* queue_head)
{
    MslCoreEffectQueueNode* node = ((MslCoreEffectQueueNode*) queue_head)->next;
    while (node != NULL) {
        MslCoreEffectQueueNode* next = node->next;
        msl_effect_process(gobj, node);
        msl_effect_release(node);
        node = next;
    }
    ((MslCoreEffectQueueNode*) queue_head)->next = NULL;
}

void efAsync_QueueClear(void* queue_head)
{
    MslCoreEffectQueueNode* node = ((MslCoreEffectQueueNode*) queue_head)->next;
    while (node != NULL) {
        MslCoreEffectQueueNode* next = node->next;
        msl_effect_release(node);
        node = next;
    }
    ((MslCoreEffectQueueNode*) queue_head)->next = NULL;
}

void efAsync_Spawn(HSD_GObj* gobj, void* queue_head, u32 spawn_kind,
                   u32 gfx_id, HSD_JObj* jobj, ...)
{
    MslCoreEffectQueueNode* node = msl_effect_alloc();

    node->spawn_kind = spawn_kind;
    node->gfx_id = gfx_id;
    node->jobj = jobj;
    if (spawn_kind == EF_SPAWN_CAMERA_SHAKE ||
        (jobj != NULL &&
         (spawn_kind == EF_SPAWN_POS_OFFSET ||
          spawn_kind == EF_SPAWN_POS_OFFSET_PARAM ||
          spawn_kind == EF_SPAWN_POS_OFFSET_PARAM2)))
    {
        va_list args;
        va_start(args, jobj);
        node->params = *va_arg(args, Vec3*);
        va_end(args);
    }

    // Source inserts at the head while a lower-priority GObj process is
    // running, then Fighter's queue owner flushes in that reverse order.
    // refs/melee/src/melee/ef/efasync.c::{efAsync_Spawn,efAsync_QueueFlush}
    if (HSD_GObj_804D7838 != NULL && HSD_GObj_804D7838->s_link < 9U) {
        node->next = ((MslCoreEffectQueueNode*) queue_head)->next;
        ((MslCoreEffectQueueNode*) queue_head)->next = node;
    } else {
        msl_effect_process(gobj, node);
        msl_effect_release(node);
    }
}
