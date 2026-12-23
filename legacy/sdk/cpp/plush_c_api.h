/* C interface for Tizen native, JNI (Android), C# P/Invoke, Unity or Unreal. Not thread safe per handle. */
#pragma once
#if defined(_WIN32) && defined(PLUSH_BUILD)
#define PLUSH_API __declspec(dllexport)
#elif defined(__GNUC__)
#define PLUSH_API __attribute__((visibility("default")))
#else
#define PLUSH_API
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct plush_handle plush_handle;
PLUSH_API plush_handle* plush_create(const char* data_json, const char* rig_json, unsigned seed); /* file CONTENTS, NULL on error */
PLUSH_API int plush_play(plush_handle*, const char* script_json);                                  /* 0 = ok, old motion continues on error */
PLUSH_API int plush_joint_count(const plush_handle*);
PLUSH_API const char* plush_joint_name(const plush_handle*, int);
PLUSH_API const float* plush_update(plush_handle*, double dt);                                    /* joint_count * 10 floats: t3 q4(xyzw) s3, NULL on error */
PLUSH_API int plush_done(const plush_handle*);
PLUSH_API const char* plush_last_error(void);
PLUSH_API void plush_destroy(plush_handle*);
#ifdef __cplusplus
}
#endif
