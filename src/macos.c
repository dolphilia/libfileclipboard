#include "macos.h"
#include <libcocoa/pasteboard.h>

#include <string.h>
#include <time.h>

static fileclipboard_presence macos_probe(void *state)
{
    if (!libcocoa_is_main_thread()) {
        return FILECLIPBOARD_PRESENCE_UNKNOWN;
    }
    libcocoa_ref pool = libcocoa_pool_create();
    int64_t before = libcocoa_pasteboard_change_count(state);
    libcocoa_ref types = libcocoa_pasteboard_types(state);
    fileclipboard_presence result = FILECLIPBOARD_PRESENCE_UNKNOWN;
    if (types && libcocoa_pasteboard_change_count(state) == before) {
        result = libcocoa_array_contains(types, libcocoa_pasteboard_file_url_type()) ?
                 FILECLIPBOARD_PRESENCE_YES : FILECLIPBOARD_PRESENCE_NO;
    }
    libcocoa_pool_drain(pool);
    return result;
}

static fileclipboard_status macos_token(void *state, fileclipboard_change_token *out_token)
{
    if (!libcocoa_is_main_thread()) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    *out_token = (fileclipboard_change_token)libcocoa_pasteboard_change_count(state);
    return FILECLIPBOARD_OK;
}

static fileclipboard_status macos_now(void *state, uint64_t *out_ms)
{
    (void)state;
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) {
        return FILECLIPBOARD_OS_ERROR;
    }
    *out_ms = (uint64_t)time.tv_sec * 1000u + (uint64_t)time.tv_nsec / 1000000u;
    return FILECLIPBOARD_OK;
}

static fileclipboard_status append_file_url(fileclipboard_result *result,
                                             const void *raw, size_t length)
{
    if (length == 0 || memchr(raw, 0, length)) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    libcocoa_ref string = libcocoa_string_from_bytes(raw, length);
    if (!string) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    libcocoa_ref components = libcocoa_url_components(string);
    // Keep the original URL so Finder file references preserve their identity.
    libcocoa_ref url = libcocoa_url_from_string(string);
    libcocoa_ref host = libcocoa_url_components_host(components);
    const char *hostname = libcocoa_string_utf8(host);
    if (!libcocoa_url_is_file(url) ||
        !libcocoa_string_equal(libcocoa_url_components_string(components), string) ||
        (hostname && *hostname &&
         !libcocoa_string_equal_ignoring_case(host, libcocoa_string_from_utf8("localhost"))) ||
        libcocoa_url_components_has_user_info(components) ||
        libcocoa_url_components_has_port(components) ||
        libcocoa_url_components_has_query_or_fragment(components)) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    libcocoa_ref slash = libcocoa_string_from_utf8("/");
    libcocoa_ref path = libcocoa_string_remove_percent_encoding(
        libcocoa_url_components_encoded_path(components));
    size_t size;
    const void *bytes = libcocoa_data_bytes(libcocoa_string_utf8_data(path), &size);
    if (!libcocoa_string_has_prefix(path, slash) || !bytes || memchr(bytes, 0, size)) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    if (libcocoa_url_is_file_reference(url)) {
        path = libcocoa_url_path(url);
        if (!libcocoa_string_has_prefix(path, slash)) {
            return FILECLIPBOARD_OS_ERROR;
        }
        bytes = libcocoa_data_bytes(libcocoa_string_utf8_data(path), &size);
    }
    return fileclipboard_result_append(result, bytes, size);
}

static fileclipboard_status collect_file_urls(libcocoa_ref items, uint64_t started_ms,
                                              fileclipboard_result *result)
{
    size_t file_count = 0;
    size_t received_bytes = 0;
    libcocoa_ref type = libcocoa_pasteboard_file_url_type();
    const size_t count = libcocoa_array_count(items);
    for (size_t i = 0; i < count; ++i) {
        libcocoa_ref item = libcocoa_array_at(items, i);
        if (!libcocoa_array_contains(libcocoa_pasteboard_types(item), type)) {
            continue;
        }
        if (++file_count > FILECLIPBOARD_MAX_PATHS) {
            return FILECLIPBOARD_LIMIT_EXCEEDED;
        }
        uint64_t now_ms;
        fileclipboard_status status = macos_now(NULL, &now_ms);
        if (status != FILECLIPBOARD_OK) {
            return status;
        }
        if (now_ms - started_ms >= FILECLIPBOARD_TIMEOUT_MS) {
            return FILECLIPBOARD_TIMED_OUT;
        }

        libcocoa_ref pool = libcocoa_pool_create();
        libcocoa_ref data = libcocoa_pasteboard_item_data(item, type);
        size_t size;
        const void *bytes = libcocoa_data_bytes(data, &size);
        if (!data) {
            status = FILECLIPBOARD_OS_ERROR;
        } else if (size > FILECLIPBOARD_MAX_RECEIVE_BYTES - received_bytes) {
            status = FILECLIPBOARD_LIMIT_EXCEEDED;
        } else {
            received_bytes += size;
            status = append_file_url(result, bytes, size);
        }
        libcocoa_pool_drain(pool);
        if (status != FILECLIPBOARD_OK) {
            return status;
        }
    }
    return FILECLIPBOARD_OK;
}

static fileclipboard_status read_items(libcocoa_ref items, uint64_t started_ms,
                                      fileclipboard_result **out_result)
{
    if (!items) {
        return FILECLIPBOARD_OS_ERROR;
    }
    if (libcocoa_array_count(items) == 0) {
        return FILECLIPBOARD_NO_FILES;
    }
    fileclipboard_result *result = fileclipboard_result_create();
    if (!result) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    fileclipboard_status status = collect_file_urls(items, started_ms, result);
    if (status == FILECLIPBOARD_OK) {
        *out_result = result;
    } else {
        fileclipboard_result_free(result);
    }
    return status;
}

static fileclipboard_status macos_read(void *state, uint64_t request_id, uint64_t started_ms,
                                      uint64_t *response_id, fileclipboard_result **out_result)
{
    libcocoa_ref pool = libcocoa_pool_create();
    *response_id = request_id;
    fileclipboard_status status = read_items(libcocoa_pasteboard_items(state), started_ms, out_result);
    libcocoa_pool_drain(pool);
    return status;
}

static void macos_end(void *state, uint64_t request_id)
{
    (void)state;
    (void)request_id;
}

static void macos_destroy(void *state)
{
    libcocoa_release(state);
}

fileclipboard_status fileclipboard_macos_create(libcocoa_ref board,
                                               fileclipboard_context **out_context)
{
    if (!board) {
        return FILECLIPBOARD_OS_ERROR;
    }
    static const struct fileclipboard_backend backend = {
        .probe = macos_probe,
        .token = macos_token,
        .now = macos_now,
        .read = macos_read,
        .end = macos_end,
        .destroy = macos_destroy
    };
    libcocoa_ref state = libcocoa_retain(board);
    fileclipboard_status status = fileclipboard_create_with_backend(&backend, state, out_context);
    if (status != FILECLIPBOARD_OK) {
        macos_destroy(state);
    }
    return status;
}

fileclipboard_status fileclipboard_platform_create(fileclipboard_context **out_context)
{
    if (!libcocoa_is_main_thread()) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    libcocoa_ref pool = libcocoa_pool_create();
    fileclipboard_status status = fileclipboard_macos_create(libcocoa_pasteboard_general(), out_context);
    libcocoa_pool_drain(pool);
    return status;
}
