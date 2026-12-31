#include "cm/camera.h"
#include "MSL/math_ppc.h"

#include "match.h"

#include "cm/types.h"

#include "ft/chara/ftCommon/forward.h"

#include "ft/fighter.h"
#include "ft/ftcamera.h"
#include "ft/ftlib.h"
#include "ft/types.h"
#include "gr/ground.h"
#include "gr/stage.h"
#include "lb/lbvector.h"
#include "lb/types.h"
#include "platform/slippi.h"
#include "pl/player.h"
#include "runtime/camera.h"
#include "runtime/context.h"
#include "sc/types.h"

#include <math.h>
#include <string.h>
#include <baselib/aobj.h>
#include <baselib/controller.h>
#include <baselib/gobj.h>
#include <baselib/gobjobject.h>
#include <baselib/gobjplink.h>
#include <baselib/gobjproc.h>
#include <baselib/jobj.h>

extern void msl_camera_get_render_transform(Vec3* position, Vec3* interest,
                                            float* fov);
extern void msl_camera_get_deadup_render_transform(Vec3* position,
                                                   Vec3* interest, float* fov);

#define msl_vanilla_magnify_offscreen \
    (msl_bound.camera->vanilla_magnify_offscreen)

const Vec3* msl_camera_local_rays(const Vec3* forward, float half_fov,
                                  float aspect)
{
    MslCoreCameraState* state = msl_bound.camera;
    if (!state->msl_rays_valid ||
        memcmp(&half_fov, &state->msl_half_fov, sizeof(float)) ||
        memcmp(&aspect, &state->msl_aspect, sizeof(float))) {
        // refs/melee/src/melee/cm/camera.c::Camera_8002A768
        // All four signs are significant. Compute each independently with
        // the original quintic rotation and Gekko length rounding.
        for (unsigned i = 0; i < 4; ++i) {
            Vec3 ray = *forward;
            lbVector_Rotate(&ray, 1, (i & 2) ? -half_fov : half_fov);
            lbVector_Rotate(&ray, 2, (i & 1) ? -half_fov : half_fov);
            ray.x *= aspect;
            lbVector_Normalize(&ray);
            state->msl_rays[i] = ray;
        }
        state->msl_half_fov = half_fov;
        state->msl_aspect = aspect;
        state->msl_rays_valid = true;
    }
    return state->msl_rays;
}

void msl_camera_state_bind(MslCoreCameraState* state)
{
    msl_bound.camera = state;
}

void msl_camera_state_init(MslCoreCameraState* state)
{
    memset(state, 0, sizeof(*state));
    msl_camera_state_bind(state);
}
// camera.static.h documents this DOL data block but intentionally leaves its
// definition commented out. Retain the exact source values for the standard
// gameplay-camera owner.
// refs/melee/src/melee/cm/camera.static.h::cm_803BCCA0
CameraUnkGlobals cm_803BCCA0 = {
    83.0F,  1000.0F, -30.0F, 5.0F,   -7.0F,  17.5F,  -17.5F, 0.0F,
    0.0682F, 60.0F,   120.0F, 0.05F,  0.1F,   120.0F, 900.0F, 0.15F,
    38.0F,   0.1F,    0.1F,   0.001F, 0.1F,   1.0F,   1.0F,   0.6F,
    0.6F,    0.05F,   0.1F,   29.0F,  0.1F,   0.1F,   0.1F,   0.1F,
    0.5F,    0.5F,    0.4F,   -11.0F, 400.0F, 0.2F,   4.0F,   0.05F,
    1.0F,    -7.0F,   7.0F,   0.5F,   0.5F,   0.004F, 0.2F,   0.025F,
    0.2F,    0.003F,  0.2F,   0.025F, 0.2F,   0.02F,  1.0F,   0.14F,
    1200.0F, -0.2F,   1.2F,   0.0F,
};

float Stage_GetCamBoundsLeftOffset(void)
{
    return stage_info.cam_info.cam_bounds.left +
           stage_info.cam_info.cam_x_offset;
}

float Stage_GetCamBoundsRightOffset(void)
{
    return stage_info.cam_info.cam_bounds.right +
           stage_info.cam_info.cam_x_offset;
}

float Stage_GetCamFixedZoom(void)
{
    return stage_info.cam_info.cam_fixed_zoom;
}

float Stage_GetCamZoomRate(void)
{
    return stage_info.cam_info.cam_zoom_rate;
}

float Stage_GetCamInfoX20(void) { return stage_info.cam_info.x20; }
float Stage_GetCamInfoX24(void) { return stage_info.cam_info.x24; }
float Stage_GetCamTrackRatio(void)
{
    return stage_info.cam_info.cam_track_ratio;
}
float Stage_GetCamTrackSmooth(void)
{
    return stage_info.cam_info.cam_track_smooth;
}
float Stage_GetCamMaxDepth(void)
{
    return stage_info.cam_info.cam_max_depth;
}

float Stage_GetCamPanAngleRadians(void)
{
    return 0.0174532923847F * stage_info.cam_info.cam_pan_degrees;
}

float Stage_GetPauseCamZPosInit(void)
{
    return stage_info.cam_info.pausecam_zpos_init;
}

float Stage_GetCamAngleRadiansUp(void)
{
    return 0.0174532923847F * stage_info.cam_info.cam_angle_up;
}

float Stage_GetCamAngleRadiansDown(void)
{
    return 0.0174532923847F * stage_info.cam_info.cam_angle_down;
}

float Stage_GetCamAngleRadiansLeft(void)
{
    return 0.0174532923847F * stage_info.cam_info.cam_angle_left;
}

float Stage_GetCamAngleRadiansRight(void)
{
    return 0.0174532923847F * stage_info.cam_info.cam_angle_right;
}

void Stage_80224CAC(Vec3* out)
{
    Vec3 forward = { 0.0F, 0.0F, -100.0F };
    Vec3 rotation;
    Vec3 result;
    float scale;

    *out = stage_info.cam_info.fixed_cam_pos;
    rotation.x =
        0.0174532923847F * stage_info.cam_info.fixed_cam_vert_angle;
    rotation.y =
        0.0174532923847F * stage_info.cam_info.fixed_cam_horz_angle;
    rotation.z = 0.0F;
    lbVector_ApplyEulerRotation(&forward, &rotation);
    scale = out->z / -forward.z;
    result.x = forward.x * scale + out->x;
    result.y = forward.y * scale + out->y;
    result.z = 0.0F;
    *out = result;
}

void Stage_SetVecToFixedCamPos(Vec3* out)
{
    *out = stage_info.cam_info.fixed_cam_pos;
}

float Stage_GetCamFixedFov(void)
{
    return stage_info.cam_info.fixed_cam_fov;
}

// Standard camera mode does not consume these input helpers, but all mode
// callbacks share one source table and therefore retain their link closure.
u64 gm_GetButtonsPressed(u8 slot)
{
    return slot < 4 ? HSD_PadCopyStatus[slot].button : 0;
}

u64 gm_GetButtonsTriggered(u8 slot)
{
    return slot < 4 ? HSD_PadCopyStatus[slot].trigger : 0;
}

// Exact source camera-subject maintenance. Drawing is absent, but these
// callbacks are motion-state owners and feed fp->x221F_b0 and magnify logic.
// refs/melee/src/melee/ft/ftcamera.c
void ftCamera_80076018(UnkFloat6_Camera* in, UnkFloat6_Camera* out, float mul)
{
    out->x0.x = in->x0.x * mul;
    out->x0.y = in->x0.y * mul;
    out->x0.z = in->x0.z * mul;
    out->xC.x = in->xC.x * mul;
    out->xC.y = in->xC.y * mul;
    out->xC.z = in->xC.z * mul;
}

void ftCamera_80076064(Fighter* fp)
{
    CmSubject* camera_box = fp->x890_cameraBox;
    UnkFloat6_Camera scaled;

    ftCamera_80076018(fp->ft_data->x3C, &scaled, fp->x34_scale.y);
    camera_box->x8 = 0;
    if (fp->facing_dir == 1.0F) {
        camera_box->x40.x = scaled.x0.z;
        camera_box->x40.y = scaled.x0.y * Stage_GetCamFixedZoom();
        camera_box->x28 = 1.0F;
    } else {
        camera_box->x40.x = -scaled.x0.y * Stage_GetCamFixedZoom();
        camera_box->x40.y = -scaled.x0.z;
        camera_box->x28 = -1.0F;
    }
    camera_box->x48.x = scaled.xC.x;
    camera_box->x48.y = scaled.xC.y;
    camera_box->x48.z = scaled.xC.z;
    camera_box->x2C = camera_box->x40;
    camera_box->x34 = camera_box->x48;
    camera_box->x10.x = fp->cur_pos.x;
    camera_box->x10.y = fp->cur_pos.y + scaled.x0.x;
    camera_box->x10.z = fp->cur_pos.z;
    camera_box->x1C = camera_box->x10;
}

void ftCamera_UpdateCameraBox(HSD_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    CmSubject* camera_box = fp->x890_cameraBox;
    UnkFloat6_Camera scaled;

    ftCamera_80076018(fp->ft_data->x3C, &scaled, fp->x34_scale.y);
    if (fp->facing_dir == 1.0F) {
        camera_box->x40.x = scaled.x0.z;
        camera_box->x40.y = scaled.x0.y * Stage_GetCamFixedZoom();
        camera_box->x28 = 1.0F;
    } else {
        camera_box->x40.x = -scaled.x0.y * Stage_GetCamFixedZoom();
        camera_box->x40.y = -scaled.x0.z;
        camera_box->x28 = -1.0F;
    }
    camera_box->x10.x = fp->cur_pos.x;
    camera_box->x10.y = fp->cur_pos.y + scaled.x0.x;
    camera_box->x10.z = fp->cur_pos.z;
    camera_box->xC_b0 = false;
    ftLib_800866DC(gobj, &camera_box->x1C);
}

void ftCamera_800762F4(HSD_GObj* gobj)
{
    Fighter* fp = GET_FIGHTER(gobj);
    ftLib_800866DC(gobj, &fp->x890_cameraBox->x1C);
}

void ftCamera_80076320(HSD_GObj* gobj)
{
    Vec3 center_pos;
    Fighter* fp = GET_FIGHTER(gobj);
    CmSubject* camera_box = fp->x890_cameraBox;
    float blast_height;
    float camera_height;

    ftCamera_UpdateCameraBox(gobj);
    Stage_UnkSetVec3TCam_Offset(&center_pos);
    blast_height = Stage_GetBlastZoneTopOffset() - center_pos.y;
    camera_height = Stage_GetCamBoundsTopOffset() - center_pos.y;
    camera_box->x10.x = (camera_box->x10.x * camera_height) / blast_height;
    camera_box->x10.y = Stage_GetBlastZoneTopOffset();
}

static void headless_camera_build_view(Mtx view, Vec3* eye, float* fov,
                                       bool deadup_camera)
{
    Vec3 interest;
    Vec3 camera_forward;
    Vec3 camera_up;
    Vec3 look;
    Vec3 right;
    Vec3 up;

    // Camera_8002AF68 adds the current quake translation when publishing the
    // HSD CObj used by Camera_80030BBC. The raw transform accessors omit it.
    // refs/melee/src/melee/cm/camera.c::Camera_8002AF68
    if (deadup_camera) {
        msl_camera_get_deadup_render_transform(eye, &interest, fov);
    } else {
        msl_camera_get_render_transform(eye, &interest, fov);
    }

    // The standard CObj descriptor stores roll=0 rather than an explicit up
    // vector. HSD_CObjGetUpVector therefore derives and normalizes the up
    // vector from the current eye vector before C_MTXLookAt consumes it.
    // refs/melee/src/sysdolphin/baselib/cobj.c::{HSD_CObjGetEyeVector,
    // roll2upvec,HSD_CObjGetUpVector}
    camera_forward.x = interest.x - eye->x;
    camera_forward.y = interest.y - eye->y;
    camera_forward.z = interest.z - eye->z;
    PSVECNormalize(&camera_forward, &camera_forward);
    // GALE01 roll2upvec 0x80368CD8 uses a double predicate; its sqrtf
    // expansions at 0x80368D00/DA4 use the Gekko Newton sequence.
    if (1.0 - fabsf(camera_forward.y) < 0.0001) {
        camera_up.x = msl_gekko_sqrtf(camera_forward.y * camera_forward.y +
                            camera_forward.z * camera_forward.z);
        camera_up.y = camera_forward.y *
                      (-camera_forward.x / camera_up.x);
        camera_up.z = camera_forward.z *
                      (-camera_forward.x / camera_up.x);
    } else {
        camera_up.y = msl_gekko_sqrtf(camera_forward.x * camera_forward.x +
                            camera_forward.z * camera_forward.z);
        camera_up.x = camera_forward.x *
                      (-camera_forward.y / camera_up.y);
        camera_up.z = camera_forward.z *
                      (-camera_forward.y / camera_up.y);
    }
    // The descriptor stores roll rather than an explicit up vector. Preserve
    // roll2upvec's nominally-identity rotation and second normalization: its
    // paired-single signed-zero and rounding steps are part of the matrix
    // consumed by PSMTXInverse.
    // refs/melee/src/sysdolphin/baselib/cobj.c::roll2upvec
    // PSMTXRotAxisRad(-0) has unit diagonals and signed zero off
    // diagonals. The extra normalization in the SDK never changes the
    // signs of this unit axis. Preserve zero components when projecting.
    if (!camera_up.x || !camera_up.y || !camera_up.z) {
        Mtx m;
        PSMTXRotAxisRad(m, &camera_forward, -0.0F);
        PSMTXMultVecSR(m, &camera_up, &camera_up);
    }
    PSVECNormalize(&camera_up, &camera_up);
    // Reciprocal length depends only on squares. Reuse it implicitly
    // and take the direction from the actual reverse subtraction.
    look.x = copysignf(camera_forward.x, eye->x - interest.x);
    look.y = copysignf(camera_forward.y, eye->y - interest.y);
    look.z = copysignf(camera_forward.z, eye->z - interest.z);
    PSVECCrossProduct(&camera_up, &look, &right);
    PSVECNormalize(&right, &right);
    PSVECCrossProduct(&look, &right, &up);
    view[0][0] = right.x;
    view[0][1] = right.y;
    view[0][2] = right.z;
    // GALE01 C_MTXLookAt 0x803427E8..2804 (and the next two rows)
    // rounds all three products before either addition.
    view[0][3] = -(eye->z * right.z +
                     (eye->x * right.x + eye->y * right.y));
    view[1][0] = up.x;
    view[1][1] = up.y;
    view[1][2] = up.z;
    view[1][3] = -(eye->z * up.z +
                     (eye->x * up.x + eye->y * up.y));
    view[2][0] = look.x;
    view[2][1] = look.y;
    view[2][2] = look.z;
    view[2][3] = -(eye->z * look.z +
                     (eye->x * look.x + eye->y * look.y));
}

static float headless_camera_cotangent(float fov)
{
    float angle = 0.5F * fov;
    angle = angle * 0.017453293F;
    return 1.0F / tanf(angle);
}

static inline void headless_camera_project(const Mtx view, const Vec3* point,
                                           float x_scale, float y_scale,
                                           float* x, float* y)
{
    Vec3 projected_point;
    Vec3 eye_point;
    float clip_x;
    float clip_y;
    float reciprocal_w;
    float near_test;
    // Exact lbVector_WorldToScreen near-plane projection followed by the
    // perspective subset of SDK GXProject. cm_803BCB64 uses a 640x480
    // viewport/scissor and aspect 1.2173333.
    // refs/melee/src/melee/lb/lbvector.c::lbVector_WorldToScreen
    // refs/melee/extern/dolphin/src/dolphin/gx/GXTransform.c::GXProject
    projected_point = *point;
    near_test = view[2][0] * point->x + view[2][1] * point->y +
                view[2][2] * point->z + view[2][3];
    if (near_test > -0.01F) {
        near_test = -near_test - 0.01F;
        projected_point.x += view[2][0] * near_test;
        projected_point.y += view[2][1] * near_test;
        projected_point.z += view[2][2] * near_test;
    }
    eye_point.x =
        view[0][3] +
        ((view[0][2] * projected_point.z) +
         ((view[0][0] * projected_point.x) +
          (view[0][1] * projected_point.y)));
    eye_point.y =
        view[1][3] +
        ((view[1][2] * projected_point.z) +
         ((view[1][0] * projected_point.x) +
          (view[1][1] * projected_point.y)));
    eye_point.z =
        view[2][3] +
        ((view[2][2] * projected_point.z) +
         ((view[2][0] * projected_point.x) +
          (view[2][1] * projected_point.y)));
    clip_x = eye_point.x * x_scale;
    clip_y = eye_point.y * y_scale;
    reciprocal_w = 1.0F / -eye_point.z;
    *x = 320.0F + (reciprocal_w * (clip_x * 320.0F));
    *y = 240.0F + (reciprocal_w * (-clip_y * 240.0F));
}

bool msl_camera_stadium_monitor_fits(const Vec3* point, bool widescreen)
{
    Mtx view;
    Vec3 eye;
    float fov, x, y;
    // External/Widescreen/Overwrite CObj Values.asm scales the base aspect.
    float aspect = widescreen ? 1.2173333F * 320.0F / 219.0F : 1.2173333F;
    headless_camera_build_view(view, &eye, &fov, false);
    float cotangent = headless_camera_cotangent(fov);
    headless_camera_project(view, point, cotangent / aspect, cotangent, &x, &y);
    // grStadium_801D32D0 switches screens when this 124x80 window clips.
    return x >= 62.0F && x <= 578.0F && y >= 40.0F && y <= 440.0F;
}

#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
typedef struct {
    Vec3 eye, axis;
    float horizontal_sq, length_sq, slope, margin;
} MslFrustum;

static inline bool msl_bounded_point(Vec3 p)
{
    return (fabsf(p.x) <= 1024.f) & (fabsf(p.y) <= 1024.f) &
           (fabsf(p.z) <= 1024.f);
}

static inline void msl_frustum_init(MslFrustum* view)
{
    Vec3 target;
    float fov;
    msl_camera_get_render_transform(&view->eye, &target, &fov);
    Vec3 d = { view->eye.x - target.x, view->eye.y - target.y,
               view->eye.z - target.z };
    view->axis = d;
    view->horizontal_sq = d.x * d.x + d.z * d.z;
    view->length_sq = view->horizontal_sq + d.y * d.y;
    bool regular = msl_bounded_point(view->eye) & msl_bounded_point(target) &
                   (fov >= 10.f) & (fov <= 60.f) & (view->length_sq >= 16.f) &
                   (view->horizontal_sq >= .5f * view->length_sq);

    // Inner cone only. In this interval tanf uses quadrant zero. With
    // y = angle * 4/pi and y^2 < .45, the polynomials in MSL/trigf.c
    // give sin(y*pi/4)/y >= .78539 - .081*y^2 and cos <= 1 - .30*y^2.
    // Thus .0086 per degree is below the half-angle tangent even after
    // rounding. Shrink the horizontal aspect from 1.2173333 as well.
    view->slope = regular ? .0086f * fov : 0.f;
    view->margin = 2.f * (fabsf(d.x) + fabsf(d.y) + fabsf(d.z));
}

// For the roll-zero camera let h = length(axis.xz), l = length(axis).
// The unnormalized right, up and depth projections below are scaled by
// h, h*l and l respectively. Test the squared ratios without division.
//
// The 1024 coordinate bound and h/l >= sqrt(.5) keep the roll2upvec
// branch and both cross products well conditioned. The frsqrte table
// endpoints bound relative seed error by .00019, hence below 1e-6 after
// PSVECNormalize's Newton step including rounding. Allowing 2e-5 per
// basis vector gives < .08 units of projection error for |eye-p| < 3548,
// including the rounded dots. Subtracting at least two depth units leaves
// > .17 on both axes at the minimum slope, covering both errors. Never
// infer an offscreen bit here. Edges still use the retail integer cast.
static inline bool msl_frustum_contains(const MslFrustum* view, const Vec3* p)
{
    Vec3 d = view->axis;
    Vec3 r = { view->eye.x - p->x, view->eye.y - p->y, view->eye.z - p->z };
    float side = d.z * r.x - d.x * r.z;
    float along = d.x * r.x + d.z * r.z;
    float up = view->horizontal_sq * r.y - d.y * along;
    float depth = (along + d.y * r.y) - view->margin;
    float radius = depth * view->slope;
    float limit = radius * radius * view->horizontal_sq;
    return msl_bounded_point(*p) & (depth > 0.f) &
           (side * side * view->length_sq < 1.45f * limit) &
           (up * up < limit);
}
#endif

void msl_camera_publish_match_visibility(Fighter_GObj* const* fighters,
                                         int fighter_count, bool magnifier_enabled,
                                         const MslCoreStageEvents* events)
{
    Mtx view;
    Mtx deadup_view;
    Vec3 eye;
    float x_scale = 0.0F;
    float y_scale = 0.0F;
    float deadup_fov;
    bool view_ready = false;
    bool deadup_view_ready = false;
    int i;

#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
    MslFrustum volume;
    msl_frustum_init(&volume);
#endif
    for (i = 0; i < fighter_count; ++i) {
        Fighter_GObj* gobj = fighters[i];
        Fighter* fp = GET_FIGHTER(gobj);
        CmSubject* subject = fp->x890_cameraBox;

        // The magnifier camera is GX link 0 while fighter drawing is GX link
        // 5. Its vanilla render callback therefore consumes the visibility
        // bit left by the preceding fighter draw before this pass publishes
        // a new one.
        // refs/melee/src/melee/if/ifmagnify.c::ifMagnify_802FC618
        // refs/melee/src/melee/ft/fighter.c::Fighter_80068E64
        // ifMagnify_IsHUDVisible also gates the magnifier until the VS HUD
        // is enabled. The fighter draw still publishes visibility before GO.
        // ifMagnify_802FBBDC reads Player_GetEntity(slot): Nana must not
        // overwrite her leader's bit.
        if (magnifier_enabled && fp->player_id >= 0 && fp->player_id < 6 && !fp->x221F_b4) {
            bool offscreen = fp->x221F_b0;
            if (events->replay_frame_flags & MSL_REPLAY_FRAME_MAGNIFIER_VISIBILITY) {
                offscreen = (events->replay_frame_flags &
                             (MSL_REPLAY_FRAME_OFFSCREEN_P1 << fp->player_id)) != 0;
            }
            msl_vanilla_magnify_offscreen[fp->player_id] = offscreen && ftLib_80086ED0(gobj);
        }

        // This is the gameplay-visible side effect at the head of
        // ftDrawCommon_80080E18, with Camera_80030CD8's viewport test
        // projected from the source camera transform. Build that transform
        // once per Match render pass rather than once per fighter.
        // refs/melee/src/melee/ft/ftdrawcommon.c::ftDrawCommon_80080E18
        // refs/melee/src/melee/ft/ftlib.c::ftLib_80086A8C
        // refs/melee/src/melee/cm/camera.c::{Camera_80030BBC,Camera_80030CD8}
        if (subject == NULL || fp->x2229_b3 || fp->x2220_b7) {
            fp->x221F_b0 = false;
        } else {
#if defined(MSL_CORE_NATIVE) && !defined(MSL_CORE_WASM)
            if (!view_ready && msl_frustum_contains(&volume, &subject->x1C)) {
                fp->x221F_b0 = false;
                continue;
            }
#endif
            if (!view_ready) {
                float fov;
                headless_camera_build_view(view, &eye, &fov, false);
                y_scale = headless_camera_cotangent(fov);
                x_scale = y_scale / 1.2173333F;
                view_ready = true;
            }
            float x, y;
            headless_camera_project(view, &subject->x1C, x_scale, y_scale, &x, &y);
            fp->x221F_b0 = (int) x < 0 || (int) x >= 640 || (int) y < 0 || (int) y >= 480;
        }

        if (fp->x2220_b7 && !fp->x221F_b3) {
            const bool frozen = msl_core_freezes_dead_up_fall_physics();
            Vec3 model_pos = fp->cur_pos;
            bool publish = false;
            if (!msl_slippi_skip_screen_ko_model() &&
                (!frozen || msl_core_needs_screen_ko_model())) {
                Mtx inverse;
                if (!deadup_view_ready) {
                    headless_camera_build_view(deadup_view, &eye, &deadup_fov, true);
                    deadup_view_ready = true;
                }
                publish = PSMTXInverse(deadup_view, inverse);
                if (publish) {
                    PSMTXMultVec(inverse, &fp->mv.co.unk_deadup.x50, &model_pos);
                }
            }
            if (!frozen && events->screen_ko_mask && fp->player_id < MSL_CORE_MAX_PLAYERS) {
                // Pre-Frame captures the preceding retail draw's XY publication.
                // The client camera and rollback schedule can change this write.
                unsigned slot = fp->player_id + MSL_CORE_MAX_PLAYERS * fp->x221F_b4;
                if (events->screen_ko_mask & (1U << slot)) {
                    model_pos.x = events->screen_ko_xy[slot][0];
                    model_pos.y = events->screen_ko_xy[slot][1];
                    publish = true;
                }
            }
            if (publish) {
                // FreezeDeadUpFallPhysics/UpdateModelPos.asm replaces
                // the render callback's physics write with a JObj write.
                if (!frozen) {
                    fp->cur_pos = model_pos;
                }
                HSD_JObjSetTranslate(gobj->hsd_obj, &model_pos);
            }
        }
    }
}

bool ifMagnify_802FC998(s32 slot)
{
    u8 profile = msl_core_brawl_offscreen_damage();
    Vec3 position;

    // Slippi netplay replaces Fighter_8006A360's call at 0x8006A880 with
    // BrawlOffscreenDamage. It deliberately removes the render-owned vanilla
    // magnifier dependency and tests the fighter root against the stage camera
    // bounds, while excluding dead/star-KO states. Offline versus retains the
    // prior-render magnifier publication modeled above.
    // refs/slippi-ssbm-asm/Online/Core/BrawlOffscreenDamage.asm
    // refs/melee/src/melee/if/ifmagnify.c::{ifMagnify_802FBBDC,
    //     ifMagnify_802FC998}
    // refs/melee/src/melee/ft/fighter.c::Fighter_8006A360
    if (profile == MSL_OFFSCREEN_MAGNIFIER) {
        return slot >= 0 && slot < 6 &&
               msl_vanilla_magnify_offscreen[slot];
    }
    if (profile == MSL_OFFSCREEN_PLAYER_POS) {
        // The first Slippi 3.6 hook reads the player block's published pose.
        Player_LoadPlayerCoords(slot, &position);
    } else {
        HSD_GObj* gobj = Player_GetEntity(slot);
        if (gobj == NULL) {
            return false;
        }
        Fighter* fp = GET_FIGHTER(gobj);
        if (fp->x221F_b1 || fp->motion_id == ftCo_MS_DeadUpStar ||
            fp->motion_id == ftCo_MS_DeadUpFall)
        {
            return false;
        }
        position = fp->cur_pos;
    }
    const StageInfo* stage = &stage_info;
    return position.x < stage->cam_info.cam_bounds.left + stage->cam_info.cam_x_offset ||
           position.x > stage->cam_info.cam_bounds.right + stage->cam_info.cam_x_offset ||
           position.y > stage->cam_info.cam_bounds.top + stage->cam_info.cam_y_offset ||
           position.y < stage->cam_info.cam_bounds.bottom + stage->cam_info.cam_y_offset;
}
