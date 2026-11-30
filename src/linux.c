#define _POSIX_C_SOURCE 200809L

#include "linux.h"

#include <fileclipboard/x11.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

fileclipboard_status fileclipboard_platform_create(fileclipboard_context **out_context)
{
    const char *session = getenv("XDG_SESSION_TYPE");
    const char *wayland_display = getenv("WAYLAND_DISPLAY");
    const char *wayland_socket = getenv("WAYLAND_SOCKET");
    if ((session && strcmp(session, "wayland") == 0) ||
        (wayland_display && *wayland_display) || (wayland_socket && *wayland_socket)) {
        return FILECLIPBOARD_OS_ERROR;
    }
    return fileclipboard_x11_create(NULL, out_context);
}

fileclipboard_status fileclipboard_linux_now(void *state, uint64_t *out_ms)
{
    (void)state;
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) {
        return FILECLIPBOARD_OS_ERROR;
    }
    *out_ms = (uint64_t)time.tv_sec * 1000u + (uint64_t)time.tv_nsec / 1000000u;
    return FILECLIPBOARD_OK;
}

fileclipboard_status fileclipboard_buffer_append(struct fileclipboard_buffer *buffer,
                                                 const void *data, size_t length)
{
    if (length == 0) {
        return FILECLIPBOARD_OK;
    }
    if (length > FILECLIPBOARD_MAX_RECEIVE_BYTES - buffer->size) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }
    size_t needed = buffer->size + length;
    if (needed > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity * 2 : 8192;
        if (capacity < needed) {
            capacity = needed;
        }
        if (capacity > FILECLIPBOARD_MAX_RECEIVE_BYTES) {
            capacity = FILECLIPBOARD_MAX_RECEIVE_BYTES;
        }
        unsigned char *replacement = realloc(buffer->data, capacity);
        if (!replacement) {
            return FILECLIPBOARD_OUT_OF_MEMORY;
        }
        buffer->data = replacement;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->size, data, length);
    buffer->size = needed;
    return FILECLIPBOARD_OK;
}

void fileclipboard_buffer_clear(struct fileclipboard_buffer *buffer)
{
    free(buffer->data);
    *buffer = (struct fileclipboard_buffer){0};
}

static int hex_digit(unsigned char value)
{
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    return -1;
}

static int ascii_equal(const unsigned char *data, size_t length, const char *literal)
{
    if (length != strlen(literal)) {
        return 0;
    }
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = data[i];
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
        if (c != (unsigned char)literal[i]) {
            return 0;
        }
    }
    return 1;
}

static int path_character(unsigned char c)
{
    return c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') || strchr("/-._~!$&'()*+,;=:@", c) != NULL;
}

static fileclipboard_status append_uri(fileclipboard_result *result, const unsigned char *line,
                                       size_t length)
{
    if (length < 5 || !ascii_equal(line, 5, "file:")) {
        return FILECLIPBOARD_OK;
    }
    size_t begin = 5;
    if (length - begin >= 2 && line[begin] == '/' && line[begin + 1] == '/') {
        begin += 2;
        const unsigned char *slash = memchr(line + begin, '/', length - begin);
        if (!slash) {
            return FILECLIPBOARD_INVALID_DATA;
        }
        size_t authority_length = (size_t)(slash - (line + begin));
        if (authority_length && !ascii_equal(line + begin, authority_length, "localhost")) {
            return FILECLIPBOARD_OK;
        }
        begin += authority_length;
    }
    if (begin == length || line[begin] != '/') {
        return FILECLIPBOARD_INVALID_DATA;
    }

    size_t maximum = length - begin;
    if (maximum > FILECLIPBOARD_MAX_PATH_BYTES) {
        maximum = FILECLIPBOARD_MAX_PATH_BYTES;
    }
    unsigned char *path = malloc(maximum);
    if (!path) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    size_t written = 0;
    fileclipboard_status status = FILECLIPBOARD_OK;
    for (size_t i = begin; i < length; ++i) {
        unsigned char c = line[i];
        if (c == '%') {
            if (length - i < 3 || hex_digit(line[i + 1]) < 0 || hex_digit(line[i + 2]) < 0) {
                status = FILECLIPBOARD_INVALID_DATA;
                break;
            }
            c = (unsigned char)(hex_digit(line[i + 1]) * 16 + hex_digit(line[i + 2]));
            i += 2;
        } else if (!path_character(c)) {
            status = FILECLIPBOARD_INVALID_DATA;
            break;
        }
        if (written == maximum) {
            status = FILECLIPBOARD_LIMIT_EXCEEDED;
            break;
        }
        path[written++] = c;
    }
    if (status == FILECLIPBOARD_OK) {
        status = fileclipboard_result_append(result, path, written);
    }
    free(path);
    return status;
}

fileclipboard_status fileclipboard_uri_list(const unsigned char *data, size_t length,
                                            fileclipboard_result **out_result)
{
    if (length > FILECLIPBOARD_MAX_RECEIVE_BYTES) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }
    if (length && (!data || memchr(data, 0, length))) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    fileclipboard_result *result = fileclipboard_result_create();
    if (!result) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    for (size_t start = 0; start < length;) {
        const unsigned char *lf = memchr(data + start, '\n', length - start);
        size_t end = lf ? (size_t)(lf - data) : length;
        size_t line_length = end - start;
        if (line_length && data[end - 1] == '\r') {
            --line_length;
        }
        if (line_length && data[start] != '#') {
            fileclipboard_status status = append_uri(result, data + start, line_length);
            if (status != FILECLIPBOARD_OK) {
                fileclipboard_result_free(result);
                return status;
            }
        }
        start = lf ? end + 1 : length;
    }
    *out_result = result;
    return FILECLIPBOARD_OK;
}

fileclipboard_status fileclipboard_gnome_files(const unsigned char *data, size_t length,
                                               fileclipboard_result **out_result)
{
    if (length > FILECLIPBOARD_MAX_RECEIVE_BYTES) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }
    if (!length || !data) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    const unsigned char *lf = memchr(data, '\n', length);
    size_t header_length = lf ? (size_t)(lf - data) : length;
    if (header_length && data[header_length - 1] == '\r') {
        --header_length;
    }
    if (!((header_length == 4 && memcmp(data, "copy", 4) == 0) ||
          (header_length == 3 && memcmp(data, "cut", 3) == 0))) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    size_t begin = lf ? (size_t)(lf - data) + 1 : length;
    return fileclipboard_uri_list(data + begin, length - begin, out_result);
}
