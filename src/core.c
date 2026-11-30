#include "internal.h"

#include <stdlib.h>

struct fileclipboard_context {
    const struct fileclipboard_backend *backend;
    void *state;
    uint64_t last_request_id;
    uint64_t request_id;
    uint64_t started_ms;
    fileclipboard_change_token start_token;
    fileclipboard_status status;
    fileclipboard_result *result;
};

fileclipboard_status fileclipboard_create(fileclipboard_context **out_context)
{
    if (!out_context) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    *out_context = NULL;
    return fileclipboard_platform_create(out_context);
}

fileclipboard_status fileclipboard_create_with_backend(const struct fileclipboard_backend *backend,
                                                        void *state,
                                                        fileclipboard_context **out_context)
{
    *out_context = calloc(1, sizeof(**out_context));
    if (!*out_context) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    (*out_context)->backend = backend;
    (*out_context)->state = state;
    return FILECLIPBOARD_OK;
}

void *fileclipboard_backend_state(fileclipboard_context *context,
                                  const struct fileclipboard_backend *backend)
{
    return context && context->backend == backend ? context->state : NULL;
}

void fileclipboard_destroy(fileclipboard_context *context)
{
    if (context) {
        if (context->request_id && context->status == FILECLIPBOARD_PENDING) {
            context->backend->end(context->state, context->request_id);
        }
        context->backend->destroy(context->state);
        fileclipboard_result_free(context->result);
        free(context);
    }
}

fileclipboard_presence fileclipboard_probe(fileclipboard_context *context)
{
    return context ? context->backend->probe(context->state) : FILECLIPBOARD_PRESENCE_UNKNOWN;
}

fileclipboard_status fileclipboard_get_change_token(fileclipboard_context *context,
                                                   fileclipboard_change_token *out_token)
{
    if (!context || !out_token) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    return context->backend->token(context->state, out_token);
}

static fileclipboard_status check_token(fileclipboard_context *context)
{
    fileclipboard_change_token current_token;
    fileclipboard_status status = fileclipboard_get_change_token(context, &current_token);
    if (status == FILECLIPBOARD_OK && current_token != context->start_token) {
        return FILECLIPBOARD_CHANGED;
    }
    return status;
}

static fileclipboard_status check_deadline(fileclipboard_context *context)
{
    uint64_t now_ms;
    fileclipboard_status status = context->backend->now(context->state, &now_ms);
    if (status == FILECLIPBOARD_OK && now_ms - context->started_ms >= FILECLIPBOARD_TIMEOUT_MS) {
        return FILECLIPBOARD_TIMED_OUT;
    }
    return status;
}

static void finish(fileclipboard_context *context, fileclipboard_status status)
{
    if (context->status == FILECLIPBOARD_PENDING) {
        context->backend->end(context->state, context->request_id);
    }
    context->status = status;
}

static void advance(fileclipboard_context *context)
{
    fileclipboard_status status = check_token(context);
    if (status == FILECLIPBOARD_OK) {
        status = check_deadline(context);
    }
    if (status != FILECLIPBOARD_OK) {
        finish(context, status);
        return;
    }

    uint64_t response_id = 0;
    fileclipboard_result *result = NULL;
    fileclipboard_status response = context->backend->read(
        context->state, context->request_id, context->started_ms, &response_id, &result);

    status = check_token(context);
    if (status == FILECLIPBOARD_OK) {
        status = check_deadline(context);
    }
    if (status == FILECLIPBOARD_OK && response != FILECLIPBOARD_PENDING &&
        response_id == context->request_id) {
        status = response;
        if (status == FILECLIPBOARD_OK && fileclipboard_result_count(result) == 0) {
            status = FILECLIPBOARD_NO_FILES;
        }
    } else if (status == FILECLIPBOARD_OK) {
        status = FILECLIPBOARD_PENDING;
    }

    if (status == FILECLIPBOARD_OK) {
        context->result = result;
    } else {
        fileclipboard_result_free(result);
    }
    if (status != FILECLIPBOARD_PENDING) {
        finish(context, status);
    }
}

fileclipboard_status fileclipboard_read_start(fileclipboard_context *context)
{
    if (!context) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    if (context->request_id) {
        return FILECLIPBOARD_BUSY;
    }
    if (context->last_request_id == UINT64_MAX) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }
    fileclipboard_status status = context->backend->now(context->state, &context->started_ms);
    if (status == FILECLIPBOARD_OK) {
        status = fileclipboard_get_change_token(context, &context->start_token);
    }
    if (status != FILECLIPBOARD_OK) {
        return status;
    }

    context->request_id = ++context->last_request_id;
    context->status = FILECLIPBOARD_PENDING;
    advance(context);
    return FILECLIPBOARD_OK;
}

fileclipboard_status fileclipboard_read_take(fileclipboard_context *context,
                                             fileclipboard_result **out_result)
{
    if (!out_result) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    *out_result = NULL;
    if (!context) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    if (!context->request_id) {
        return FILECLIPBOARD_NO_REQUEST;
    }
    if (context->status == FILECLIPBOARD_PENDING) {
        advance(context);
    }

    fileclipboard_status status = context->status;
    if (status != FILECLIPBOARD_PENDING) {
        if (status == FILECLIPBOARD_OK || status == FILECLIPBOARD_NO_FILES) {
            status = check_token(context);
            if (status == FILECLIPBOARD_OK) {
                status = context->status;
            }
        }
        if (status == FILECLIPBOARD_OK) {
            *out_result = context->result;
        } else {
            fileclipboard_result_free(context->result);
        }
        context->result = NULL;
        context->request_id = 0;
    }
    return status;
}

fileclipboard_status fileclipboard_read_cancel(fileclipboard_context *context)
{
    if (!context) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    if (!context->request_id) {
        return FILECLIPBOARD_NO_REQUEST;
    }
    finish(context, FILECLIPBOARD_CANCELLED);
    fileclipboard_result_free(context->result);
    context->result = NULL;
    return FILECLIPBOARD_OK;
}
