#ifndef GALE01_00D2EC
#define GALE01_00D2EC

#include <baselib/forward.h>

#include <dolphin/mtx.h>
#include <MetroTRK/intrinsics.h>

static float lbVector_Len(Vec3* vec);
static float lbVector_Len_xy(Vec3* vec);

float lbVector_Normalize(Vec3* vec);
float lbVector_NormalizeXY(Vec3* a);
Vec3* lbVector_Add(Vec3* a, Vec3* b);
Vec3* lbVector_Add_xy(Vec3* a, Vec3* b);
Vec3* lbVector_Sub(Vec3* a, Vec3* b);
Vec3* lbVector_Diff(Vec3* a, Vec3* b, Vec3* result);
Vec3* lbVector_CrossprodNormalized(Vec3* a, Vec3* b, Vec3* result);

float lbVector_Angle(Vec3* a, Vec3* b);
float lbVector_AngleXY(Vec3* a, Vec3* b);

#ifdef MSL_CORE_NATIVE
bool msl_dynamics_angle_greater(Vec3* a, Vec3* b, float threshold, u32 cutoff);
bool msl_dynamics_angle_less(Vec3* a, Vec3* b, float threshold, u32 cutoff);
bool msl_dynamics_angle_greater_value(Vec3* a, Vec3* b, float threshold,
                                      u32 cutoff, float* angle);
#endif

// These are private single-precision approximations in lbvector.c. Their
// original private names collide with hosted libc's ISO C declarations.
unsigned msl_camera_clip_rays(Vec3**, const Vec3*, const Vec3*, float, float);
static float lbVector_Sin(float angle);
static float lbVector_Cos(float angle);

void lbVector_RotateAboutUnitAxis(Vec3* v, Vec3* axis, float angle);
void lbVector_Rotate(Vec3* v, int axis, float angle);

float dummy(void);
void lbVector_Mirror(Vec3* a, Vec3* b);
float lbVector_CosAngle(Vec3* a, Vec3* b);
Vec3* lbVector_Lerp(Vec3* a, Vec3* b, Vec3* result, float f);
Vec3* lbVector_8000DE38(Mtx m, Vec3* v, float c);

Vec3* lbVector_EulerAnglesFromONB(Vec3* result_angles, Vec3* a, Vec3* b,
                                  Vec3* c);
Vec3* lbVector_EulerAnglesFromPartialONB(Vec3* result_angles, Vec3* a,
                                         Vec3* c);
Vec3* lbVector_ApplyEulerRotation(Vec3* v, Vec3* angles);
float lbVector_sqrtf_accurate(float x);

Vec3* lbVector_WorldToScreen(HSD_CObj* cobj, const Vec3* pos3d,
                             Vec3* screenCoords, int d);
void lbVector_CreateEulerMatrix(Mtx m, Quaternion* angles);
float lbVector_8000E838(Vec3* a, Vec3* b, Vec3* c, Vec3* d);

#endif
