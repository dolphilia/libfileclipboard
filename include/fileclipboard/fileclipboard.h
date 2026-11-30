#ifndef FILECLIPBOARD_FILECLIPBOARD_H
#define FILECLIPBOARD_FILECLIPBOARD_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#if defined(FILECLIPBOARD_BUILDING_DLL)
#define FILECLIPBOARD_API __declspec(dllexport)
#elif defined(FILECLIPBOARD_USING_DLL)
#define FILECLIPBOARD_API __declspec(dllimport)
#else
#define FILECLIPBOARD_API
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define FILECLIPBOARD_API __attribute__((visibility("default")))
#else
#define FILECLIPBOARD_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fileclipboard_context fileclipboard_context;
typedef struct fileclipboard_result fileclipboard_result;

/* Compare tokens with ==, only within the context that produced them. */
typedef uint64_t fileclipboard_change_token;

typedef enum fileclipboard_presence {
    FILECLIPBOARD_PRESENCE_UNKNOWN = 0,
    FILECLIPBOARD_PRESENCE_NO,
    FILECLIPBOARD_PRESENCE_YES
} fileclipboard_presence;

typedef enum fileclipboard_status {
    FILECLIPBOARD_OK = 0,
    FILECLIPBOARD_PENDING,
    FILECLIPBOARD_NO_FILES,
    FILECLIPBOARD_BUSY,
    FILECLIPBOARD_CHANGED,
    FILECLIPBOARD_CANCELLED,
    FILECLIPBOARD_TIMED_OUT,
    FILECLIPBOARD_INVALID_DATA,
    FILECLIPBOARD_LIMIT_EXCEEDED,
    FILECLIPBOARD_OS_ERROR,
    FILECLIPBOARD_OUT_OF_MEMORY,
    FILECLIPBOARD_INVALID_ARGUMENT,
    FILECLIPBOARD_NO_REQUEST
} fileclipboard_status;

/* Run serialized context operations on the creating thread without reentry.
 * macOS requires the main thread. Wayland requires its host-selection API
 * in <fileclipboard/wayland.h>. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_create(fileclipboard_context **out_context);
FILECLIPBOARD_API void fileclipboard_destroy(fileclipboard_context *context);

/* Inspect availability without requesting path data. YES describes the
 * advertised format; its data can still change or fail validation. */
FILECLIPBOARD_API fileclipboard_presence fileclipboard_probe(fileclipboard_context *context);

/* On success, writes a token for the clipboard as a whole, including non-file data. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_get_change_token(fileclipboard_context *context, fileclipboard_change_token *out_token);

/* OK means a request was accepted. Take its status and result with read_take.
 * A pending or completed but uncollected request occupies the context. */
FILECLIPBOARD_API fileclipboard_status fileclipboard_read_start(fileclipboard_context *context);

/* PENDING leaves the request in progress. Every terminal request status consumes
 * it. Only OK gives the caller a result, which survives context destruction.
 * With a valid out_result pointer, all other statuses set *out_result to NULL. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_read_take(fileclipboard_context *context, fileclipboard_result **out_result);

/* Cancel an uncollected request. On OK, read_take returns CANCELLED. */
FILECLIPBOARD_API fileclipboard_status fileclipboard_read_cancel(fileclipboard_context *context);

/* Result access and release require no context. The result owns its NUL-terminated
 * UTF-8 path strings. They remain valid until result_free. An out-of-range index
 * returns NULL. Pass NULL to result_count or result_free for zero or a no-op. */
FILECLIPBOARD_API size_t fileclipboard_result_count(const fileclipboard_result *result);
FILECLIPBOARD_API const char *fileclipboard_result_path(const fileclipboard_result *result, size_t index);
FILECLIPBOARD_API void fileclipboard_result_free(fileclipboard_result *result);

#ifdef __cplusplus
}
#endif

#endif
