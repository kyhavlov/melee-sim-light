#include "smoke_context.h"

#include "gr/ground.h"
#include "lb/lbarchive.h"
#include "mp/mpcoll.h"
#include "mp/mplib.h"
#include "mp/types.h"
#include "platform/files.h"

#include <math.h>
#include <stdio.h>

#if defined(MSL_CORE_NATIVE) && defined(__AVX2__)
static int msl_floor_visits;
static bool msl_visit_floor(Fighter_GObj* gobj, int line)
{
    ++msl_floor_visits;
    return true;
}

static bool msl_test_moving_floors(MslMpLibState* mp)
{
    // Two active joints with a gap in line IDs, as on frozen Stadium.
    // The second platform rose by ten units during this frame. A stationary
    // cast halfway up its path can intersect after mpRemap2d.
    MapJoint data[2] = { { .floor_count = 1 },
                         { .floor_start = 15, .floor_count = 1 } };
    CollJoint joints[2] = { { .inner = data, .next = joints + 1 },
                            { .inner = data + 1 } };
    CollLine lines[16] = { 0 };
    CollVtx vertices[4] = {
        { .pos = { -20, 0 }, .x10 = -20 },
        { .pos = { -10, 0 }, .x10 = -10 },
        { .pos = { 10, 10 }, .x10 = 10 },
        { .pos = { 20, 10 }, .x10 = 20 },
    };
    lines[0].x0->v1_idx = 1;
    lines[15].x0->v0_idx = 2;
    lines[15].x0->v1_idx = 3;
    MslMpLibState saved = *mp;
    mp->joint_list_start = joints;
    mp->vertices = vertices;
    mp->lines = lines;
    msl_index_map();
    bool ok = mp->bounds.state == MSL_MAP_INDEXED &&
              mp->bounds.floors[1] == 15 &&
              msl_mp_floor_candidates(15, 5, 15, 5) == 2 &&
              !msl_mp_floor_candidates(15, 30, 15, 29);
    vertices[3].x10 = vertices[2].x10;
    msl_index_map();
    ok &= mp->bounds.state == MSL_MAP_SCAN;
    *mp = saved;
    return ok;
}
#endif

int main(int argc, char** argv)
{
    static MslSmokeContext context;
    static const float spawn_x[] = { -60.0F, 0.0F, 60.0F };
    HSD_Archive* archive;
    MapCollData* coll_data = NULL;
    UnkStage6B0* ground_param = NULL;
    Vec3 contact = { 0 };
    Vec3 normal = { 0 };
    int line_id = -1;
    int i;
    u32 flags = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: %s GAME_DATA_DIRECTORY\n", argv[0]);
        return 2;
    }

    if (msl_smoke_context_init(&context, argv[1]) != 0) {
        return 1;
    }
    archive =
        lbArchive_LoadSymbols("GrNLa.dat", (void**) &coll_data, "coll_data",
                              (void**) &ground_param, "grGroundParam", NULL);
    if (archive == NULL || coll_data == NULL || ground_param == NULL) {
        fprintf(stderr, "failed to load Final Destination collision data\n");
        return 1;
    }

    stage_info.coll_data = coll_data;
    stage_info.param = ground_param;
    stage_info.internal_stage_id = LAST;
    fprintf(stderr,
            "FD data: data=%p reloc=%p coll=%p verts=%p lines=%p joints=%p "
            "verts=%d lines=%d joints=%d floor=%d@%d scale=%g\n",
            (void*) archive->data, (void*) archive->reloc_info,
            (void*) coll_data, (void*) coll_data->verts,
            (void*) coll_data->lines, (void*) coll_data->joints,
            coll_data->vert_count, coll_data->line_count,
            coll_data->joint_count, coll_data->floor_count,
            coll_data->floor_start, ground_param->x0);
    fflush(stderr);
    mpColl_80041C78();
    fprintf(stderr, "mpColl initialized\n");
    fflush(stderr);
    mpLibLoad(stage_info.coll_data);
    fprintf(stderr, "mpLib initialized\n");
    fflush(stderr);

    for (i = 0; i < (int) (sizeof(spawn_x) / sizeof(spawn_x[0])); ++i) {
        if (!mpCheckFloor(spawn_x[i], 50.0F, spawn_x[i], -50.0F, 0.0F,
                          &contact, &line_id, &flags, &normal, -1, -1, -1,
                          NULL, NULL))
        {
            fprintf(stderr,
                    "source collision did not find FD floor at x=%.3f\n",
                    spawn_x[i]);
            return 1;
        }
        if (fabsf(contact.x - spawn_x[i]) > 0.001F ||
            fabsf(contact.y) > 0.001F || normal.y < 0.99F)
        {
            fprintf(stderr,
                    "unexpected FD floor contact: line=%d pos=(%.6f,%.6f) "
                    "normal=(%.6f,%.6f)\n",
                    line_id, contact.x, contact.y, normal.x, normal.y);
            return 1;
        }

        printf("source FD floor: line=%d pos=(%.3f,%.3f) "
               "normal=(%.3f,%.3f)\n",
               line_id, contact.x, contact.y, normal.x, normal.y);
    }
#ifdef MSL_CORE_NATIVE
#ifdef __AVX2__
    if (!msl_test_moving_floors(&context.match.source.mp_lib)) {
        fprintf(stderr, "moving floor broad phase failed\n");
        return 1;
    }
    {
        // A miss must still invoke the platform filter. Moving the floor
        // into the same sweep must immediately retire the static bounds.
        CollLine* floor = &mpGetGroundCollLine()[line_id];
        CollVtx* vertices = mpGetGroundCollVtx();
        Vec2 a = vertices[floor->x0->v0_idx].pos;
        Vec2 b = vertices[floor->x0->v1_idx].pos;
        mpBoundingCheck(-10.f, -10.f, 10.f, 20.f);
        mpLib_LineBroadphase(-1, 5, 1, 6, CollLine_LeftWall, -1, -1);
        if (context.match.source.mp_lib.bounds.state != MSL_MAP_INDEXED ||
            msl_mp_floor_candidates(0, 11, 0, 9) ||
            !msl_mp_floor_candidates(0, 1, 0, -1) ||
            mpCheckFloor(0, 11, 0, 9, 0, NULL, NULL, NULL, NULL, -1, -1, -1,
                         msl_visit_floor, NULL) || !msl_floor_visits)
        {
            fprintf(stderr, "stationary floor query failed\n");
            return 1;
        }
        mpLineSetPos(line_id, a.x, 10, b.x, 10);
        if (!mpCheckFloor(0, 11, 0, 9, 0, NULL, NULL, NULL, NULL, -1, -1, -1,
                          NULL, NULL))
        {
            fprintf(stderr, "moved floor was incorrectly rejected\n");
            return 1;
        }
        mpLineSetPos(line_id, a.x, a.y, b.x, b.y);
        mpUncheckBounding();
    }
#endif
    // A bound collision transform need not move. Its stationary walls can
    // reject a distant ECB; moving and degenerate walls must remain admitted.
    {
        CollJoint* joint = mpGetGroundCollJoint();
        CollLine* line = &mpGetGroundCollLine()[joint->inner->left_wall_start];
        CollVtx* vertices = mpGetGroundCollVtx();
        CollVtx* v0 = &vertices[line->x0->v0_idx];
        CollVtx* v1 = &vertices[line->x0->v1_idx];
        CollVtx saved;
        if (joint->inner->left_wall_count == 0) return 1;
        for (i = 0; i < coll_data->vert_count; ++i) {
            vertices[i].x10 = vertices[i].pos.x;
            vertices[i].x14 = vertices[i].pos.y;
        }
        joint->flags |= CollJoint_B8;
        if (mpLib_LineBroadphase(-0.0F, 20, 0.0F, 30,
                                 CollLine_LeftWall, -1, -1) ||
            !mpLib_LineBroadphase(fminf(v0->pos.x, v1->pos.x) - 1,
                                  fminf(v0->pos.y, v1->pos.y) - 1,
                                  fmaxf(v0->pos.x, v1->pos.x) + 1,
                                  fmaxf(v0->pos.y, v1->pos.y) + 1,
                                  CollLine_LeftWall, -1, -1))
        {
            fprintf(stderr, "stationary transformed-wall broad phase failed\n");
            return 1;
        }
        v0->x10 += 1;
        if (!mpLib_LineBroadphase(-1, 20, 1, 30,
                                  CollLine_LeftWall, -1, -1))
        {
            fprintf(stderr, "moving wall was incorrectly rejected\n");
            return 1;
        }
        v0->x10 = v0->pos.x;
        saved = *v1;
        v1->pos = v0->pos;
        v1->x10 = v0->x10;
        v1->x14 = v0->x14;
        if (!mpLib_LineBroadphase(-1, 20, 1, 30,
                                  CollLine_LeftWall, -1, -1))
        {
            fprintf(stderr, "degenerate wall was incorrectly rejected\n");
            return 1;
        }
        *v1 = saved;
    }
#endif
    msl_smoke_context_destroy(&context);
    return 0;
}
