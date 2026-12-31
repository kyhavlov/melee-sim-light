#include "gobj.h"

#include "class.h"
#include "cobj.h"
#include "fog.h"
#include "gobjplink.h"
#include "gobjproc.h"
#include "jobj.h"
#include "lobj.h"
#include "object.h"

#ifdef MSL_SUBSYSTEM_PROFILE
#include "runtime/subsystem_profile.h"
#endif

#ifndef MSL_CORE_HOSTED
u8 HSD_GObj_804D784B;
s8 HSD_GObj_804D784A;
u8 HSD_GObj_804D7849;
s8 HSD_GObj_804D7848;
HSD_GObjProc** HSD_GObj_804D7844;
HSD_GObjProc** HSD_GObj_804D7840;
s32 HSD_GObj_804D783C;
HSD_GObjProc* HSD_GObj_804D7838;
s32 HSD_GObj_804D7834;
HSD_GObjProc* HSD_GObj_804D7830;
HSD_GObjList* HSD_GObj_Entities;
HSD_GObj** plinklow_gobjs;
HSD_GObj** HSD_GObjGXLinkHead;
HSD_GObj** HSD_GObj_804D7820;
HSD_GObj* HSD_GObj_804D781C;
HSD_GObj* HSD_GObj_804D7818;
HSD_GObj* HSD_GObj_804D7814;
GObjFunc* HSD_GObj_804D7810;
#endif

int HSD_GObj_804085F0[] = { 1, 4, 2, 0 };

static GObjFunc HSD_GObj_80408600[] = {
    HSD_GObj_80391120,
    (GObjFunc) HSD_LObjRemoveAll,
    (GObjFunc) HSD_JObjRemoveAll,
    HSD_GObj_803911C0,
};

static GObjFuncs HSD_GObj_80408610 = {
    0,
    4,
    HSD_GObj_80408600,
};

inline void GObj_SetFlag1_inline(HSD_GObjProc* proc, u8 value)
{
    while (proc != NULL) {
        proc->flags_1 = value;
        proc = proc->child;
    }
}

inline void GObj_SetFlag2_inline(HSD_GObjProc* proc, u8 value)
{
    while (proc != NULL) {
        proc->flags_2 = value;
        proc = proc->child;
    }
}

void HSD_GObj_80390C5C(HSD_GObj* gobj)
{
    GObj_SetFlag1_inline(gobj->proc, 1);
}

void HSD_GObj_80390C84(HSD_GObj* gobj)
{
    GObj_SetFlag1_inline(gobj->proc, 0);
}

void HSD_GObj_80390CAC(HSD_GObj* gobj)
{
    GObj_SetFlag2_inline(gobj->proc, 0);
}

void HSD_GObj_80390CD4(HSD_GObj* gobj)
{
    HSD_GObjProc* p = gobj->proc;

    while (p != NULL) {
        p->flags_3 = HSD_GObj_804D783C;
        p = p->child;
    }
}

/// GObj_RunProcs
#ifndef MSL_CORE_HOSTED
void HSD_GObj_80390CFC(void)
{
    s32 i;
    HSD_GObjProc* proc;
    HSD_GObj* gobj;

    u64 var_r31 =
        HSD_GObjLibInitData.unk_2 != NULL ? *HSD_GObjLibInitData.unk_2 : 0;
    HSD_GObj_804D783C += 1;
    if (HSD_GObj_804D783C > 2) {
        HSD_GObj_804D783C = 0;
    }

    for (i = 0; i <= HSD_GObjLibInitData.gproc_pri_max; i++) {
        HSD_GObj_804D7834 = i;
        proc = HSD_GObj_804D7840[i];
        while (proc != NULL) {
            HSD_GObj_804D7830 = proc->next;
            if (proc->flags_3 != HSD_GObj_804D783C) {
                proc->flags_3 = HSD_GObj_804D783C;
                gobj = proc->gobj;
                if (!(var_r31 & (1LL << gobj->p_link)) && !(proc->flags_1) &&
                    !(proc->flags_2))
                {
                    HSD_GObj_804D781C = gobj;
                    HSD_GObj_804D7838 = proc;
                    proc->on_invoke(proc->gobj);
                    HSD_GObj_804D7830 = proc->next;
                    if (HSD_GObj_804CE3E4.flags != 0) {
                        HSD_GObj_804CE3E4.b0 = 1;
                        if (HSD_GObj_804CE3E4.b1) {
                            HSD_GObjPLink_80390228(proc->gobj);
                        } else {
                            if (HSD_GObj_804CE3E4.b3) {
                                HSD_GObjPLink_8039032C(
                                    HSD_GObj_804CE3E4.type, proc->gobj,
                                    HSD_GObj_804CE3E4.p_link,
                                    HSD_GObj_804CE3E4.p_prio,
                                    HSD_GObj_804CE3E4.gobj);
                            }
                            if (HSD_GObj_804CE3E4.b2) {
                                HSD_GObjProc_8038FE24(proc);
                            }
                        }
                        HSD_GObj_804CE3E4.flags = 0;
                    }
                    HSD_GObj_804D781C = NULL;
                    HSD_GObj_804D7838 = NULL;
                }
            }
            proc = HSD_GObj_804D7830;
        }
    }
}
#else
#include <melee/ft/fighter.h>
#include "runtime/secondary.h"

void msl_run_events(HSD_GObjContext* context, u64 proc_link_mask,
                           HSD_GObjProc* proc)
{
    while (proc != NULL) {
        HSD_GObj* gobj;
        context->next_proc = proc->next;
        if (proc->flags_3 == context->proc_epoch) {
            proc = context->next_proc;
            continue;
        }
        proc->flags_3 = context->proc_epoch;
        gobj = proc->gobj;
        if (!(proc_link_mask & (1LL << gobj->p_link)) && !(proc->flags_1) &&
            !(proc->flags_2)) {
            context->current_proc_gobj = gobj;
            context->current_proc = proc;
#ifdef MSL_SUBSYSTEM_PROFILE
            {
                uint64_t started = msl_profile_cycles();
                proc->on_invoke(gobj);
                msl_profile_add_owner((uintptr_t)proc->on_invoke,
                                      msl_profile_cycles() - started);
            }
#else
            proc->on_invoke(gobj);
#endif
            context->next_proc = proc->next;
            if (__builtin_expect(context->pending.flags != 0, 0)) {
                context->pending.b0 = 1;
                if (context->pending.b1) {
                    HSD_GObjPLink_80390228(proc->gobj);
                } else {
                    if (context->pending.b3) {
                        HSD_GObjPLink_8039032C(
                            context->pending.type, proc->gobj,
                            context->pending.p_link, context->pending.p_prio,
                            context->pending.gobj);
                    }
                    if (context->pending.b2) {
                        HSD_GObjProc_8038FE24(proc);
                    }
                }
                context->pending.flags = 0;
            }
            context->current_proc_gobj = NULL;
            context->current_proc = NULL;
        }
        proc = context->next_proc;
    }
}

void msl_chain_stage(HSD_GObjContext* context, u64 mask, MslChainQueue* queue)
{
    if (context->init_data.gproc_pri_max < 16)
        return;
    context->current_proc_priority = 16;
    if (context->proc_heads[32])
        msl_run_events(context, mask, context->proc_heads[32]);
    if (!(mask & (UINT64_C(1) << MSL_FIGHTER_LINK)) &&
        context->init_data.p_link_max >= MSL_FIGHTER_LINK) {
        HSD_GObjProc active;
        active.s_link = 16;
        context->current_proc = &active;
        for (HSD_GObj* g = context->entities->fighters; g; g = g->next) {
            if (g->classifier != HSD_GOBJ_CLASS_FIGHTER)
                continue;
            context->current_proc_gobj = g;
#ifdef MSL_CHAIN_SIMD
            if (queue)
                msl_chain_actor(g, queue);
            else
#endif
                Fighter_8006D9AC(g);
        }
        context->current_proc_gobj = NULL;
        context->current_proc = NULL;
    }
}

void HSD_GObj_80390CFC(void)
{
    HSD_GObjContext* context = msl_core_gobj_context();
    u64 mask = context->init_data.unk_2 ? *context->init_data.unk_2 : 0;
    msl_run_gameplay(context, mask);
    msl_chain_stage(context, mask, NULL);
    msl_run_secondary(context, mask);
}
#endif

/// GObj_GetFlagFromArray
u32 HSD_GObj_80390EB8(s32 i)
{
    return HSD_GObj_804085F0[i];
}

inline void render_gobj(HSD_GObj* cur, int i)
{
    HSD_GObj* saved = HSD_GObj_804D7814;
    HSD_GObj_804D7814 = cur;
    cur->render_cb(cur, i);
    HSD_GObj_804D7814 = saved;
}

/// GObj_SetTextureCamera
void HSD_GObj_80390ED0(HSD_GObj* gobj, u32 mask)
{
    s32 i = 0;
    while (mask) {
        if (mask & 1) {
            u64 prios = gobj->gxlink_prios;
            s32 j = 0;
            while (prios) {
                if (prios & 1) {
                    HSD_GObj* cur;
                    for (cur = HSD_GObjGXLinkHead[j]; cur != NULL;
                         cur = cur->next_gx)
                    {
                        if (cur->render_cb != NULL) {
                            render_gobj(cur, i);
                        }
                    }
                }
                j++;
                prios >>= 1;
            }
        }
        i++;
        mask >>= 1;
    }
}

/// GObj_RunGXLinkMaxCallbacks
void HSD_GObj_80390FC0(void)
{
    HSD_GObj* saved;
    HSD_GObj* cur = HSD_GObjGXLinkHead[HSD_GObjLibInitData.gx_link_max + 1];
    while (cur != NULL) {
        if (cur->render_cb != NULL) {
            saved = HSD_GObj_804D7818;
            HSD_GObj_804D7818 = cur;
            cur->render_cb(cur, 0);
            HSD_GObj_804D7818 = saved;
        }
        cur = cur->next_gx;
    }
}

void HSD_GObj_LObjCallback(HSD_GObj* gobj, int unused)
{
    HSD_LObj_803668EC(gobj->hsd_obj);
    HSD_LObjSetupInit(HSD_CObjGetCurrent());
}

void HSD_GObj_JObjCallback(HSD_GObj* gobj, int arg1)
{
    HSD_JObj* jobj = gobj->hsd_obj;
    /// @todo don't inline #HSD_GObj_80390EB8
    ///       is there a file boundary between #HSD_GObj_80390EB8 and
    ///       #HSD_GObj_JObjCallback?
#pragma push
#pragma dont_inline on
    HSD_JObjDispAll(jobj, NULL, HSD_GObj_80390EB8(arg1), 0);
}
#pragma pop

void HSD_GObj_FogCallback(HSD_GObj* gobj, int unused)
{
    HSD_FogSet(gobj->hsd_obj);
}

void HSD_GObj_803910D8(HSD_GObj* gobj, int renderpass)
{
    if (HSD_CObjSetCurrent(gobj->hsd_obj)) {
        HSD_GObj_80390ED0(gobj, 7);
        HSD_CObjEndCurrent();
    }
}

void HSD_GObj_80391120(HSD_Obj* obj)
{
    if (obj != NULL && ref_DEC(obj)) {
        hsdDelete(obj);
    }
}

void HSD_GObj_803911C0(HSD_Obj* obj)
{
    HSD_GObj_80391120(obj);
}

void HSD_GObj_80391260(HSD_GObjLibInitDataType* arg0)
{
    u8 count = HSD_GObj_803912A8(arg0, &HSD_GObj_80408610);
    HSD_GObj_804D784B = count++;
    HSD_GObj_804D784A = count++;
    HSD_GObj_804D7849 = count++;
    HSD_GObj_804D7848 = count;
}

u8 HSD_GObj_803912A8(HSD_GObjLibInitDataType* arg0, GObjFuncs* arg1)
{
    GObjFuncs* cur;
    GObjFuncs** pcur = &arg0->funcs;
    u8 var_r3 = 0;
    while ((cur = *pcur) != NULL) {
        pcur = &cur->next;
        var_r3 += cur->size;
    }
    *pcur = arg1;
    // Hosted bootstrap appends only the static, already terminated descriptor.
#ifndef MSL_CORE_HOSTED
    (*pcur)->next = NULL;
#endif
    return var_r3;
}

#ifndef MSL_CORE_HOSTED
struct _unk_gobj_struct HSD_GObj_804CE3E4;
HSD_ObjAllocData gobjproc_alloc_data;
HSD_ObjAllocData gobj_alloc_data;
HSD_GObjLibInitDataType HSD_GObjLibInitData;
#endif
