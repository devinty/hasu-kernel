#ifndef HASU_KERNEL_H
#define HASU_KERNEL_H
#include <stdint.h>
#if defined(_WIN32) && defined(HASU_SHARED)
# ifdef HASU_EXPORTS
#  define HASU_API __declspec(dllexport)
# else
#  define HASU_API __declspec(dllimport)
# endif
#elif defined(__GNUC__)
# define HASU_API __attribute__((visibility("default")))
#else
# define HASU_API
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct hasu_workspace hasu_workspace;
typedef int32_t hasu_status;
enum {
    HASU_OK, HASU_INVALID, HASU_STORAGE, HASU_CANCELLED, HASU_NOT_FOUND, HASU_INTERNAL, HASU_CONFLICT
};
typedef int32_t (*hasu_progress)(void *, uint64_t, uint64_t);
HASU_API uint32_t hasu_abi_version(void);
HASU_API const char *hasu_version(void);
HASU_API hasu_status hasu_open(const char *path, hasu_workspace **workspace, char **error);
HASU_API hasu_status hasu_call(hasu_workspace *, const char *operation, const char *request_json,
                              hasu_progress, void *context, char **response_json, char **error);
HASU_API void hasu_close(hasu_workspace *);
HASU_API void hasu_free(char *);
#ifdef __cplusplus
}
#endif
#endif
