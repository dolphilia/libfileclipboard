#ifndef FILECLIPBOARD_INTERNAL_H
#define FILECLIPBOARD_INTERNAL_H

#include <fileclipboard/fileclipboard.h>

#define FILECLIPBOARD_MAX_PATHS 4096u
#define FILECLIPBOARD_MAX_PATH_BYTES (4u * 1024u * 1024u)
#define FILECLIPBOARD_MAX_RECEIVE_BYTES (8u * 1024u * 1024u)
#define FILECLIPBOARD_TIMEOUT_MS 5000u

struct fileclipboard_backend {
    fileclipboard_presence (*probe)(void *state);
    fileclipboard_status (*token)(void *state, fileclipboard_change_token *out_token);
    fileclipboard_status (*now)(void *state, uint64_t *out_ms);
    /* Start or advance this request. On a terminal response, set response_id,
     * even if delivering a late response for a different request. The core owns
     * any returned result. Backends own their event queues and never retain a
     * context pointer. */
    fileclipboard_status (*read)(void *state, uint64_t request_id, uint64_t started_ms,
                                 uint64_t *response_id,
                                 fileclipboard_result **out_result);
    void (*end)(void *state, uint64_t request_id);
    void (*destroy)(void *state);
};

fileclipboard_status fileclipboard_platform_create(fileclipboard_context **out_context);
fileclipboard_status fileclipboard_create_with_backend(const struct fileclipboard_backend *backend,
                                                        void *state,
                                                        fileclipboard_context **out_context);
void *fileclipboard_backend_state(fileclipboard_context *context,
                                  const struct fileclipboard_backend *backend);
fileclipboard_result *fileclipboard_result_create(void);
fileclipboard_status fileclipboard_result_append(fileclipboard_result *result,
                                                const void *bytes, size_t length);

#endif
