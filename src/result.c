#include "internal.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

struct fileclipboard_result {
    char **paths;
    size_t count;
    size_t capacity;
    size_t bytes;
};

static bool valid_utf8(const unsigned char *bytes, size_t length)
{
    for (size_t i = 0; i < length;) {
        unsigned char first = bytes[i++];
        if (first == 0) {
            return false;
        }
        if (first < 0x80) {
            continue;
        }

        size_t remaining;
        uint32_t code_point;
        uint32_t minimum;
        if (first >= 0xc2 && first <= 0xdf) {
            remaining = 1;
            code_point = first & 0x1f;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            remaining = 2;
            code_point = first & 0x0f;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            remaining = 3;
            code_point = first & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }

        if (remaining > length - i) {
            return false;
        }
        for (size_t j = 0; j < remaining; ++j) {
            unsigned char next = bytes[i++];
            if ((next & 0xc0) != 0x80) {
                return false;
            }
            code_point = (code_point << 6) | (next & 0x3f);
        }
        if (code_point < minimum || code_point > 0x10ffff ||
            (code_point >= 0xd800 && code_point <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

fileclipboard_result *fileclipboard_result_create(void)
{
    return calloc(1, sizeof(fileclipboard_result));
}

fileclipboard_status fileclipboard_result_append(fileclipboard_result *result,
                                                const void *bytes, size_t length)
{
    if (result->count == FILECLIPBOARD_MAX_PATHS ||
        length >= FILECLIPBOARD_MAX_PATH_BYTES - result->bytes) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }
    const unsigned char *path = bytes;
    if (!path || length == 0 || !valid_utf8(path, length)) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    if (result->count == result->capacity) {
        size_t capacity = result->capacity ? result->capacity * 2 : 8;
        char **paths = realloc(result->paths, capacity * sizeof(*paths));
        if (!paths) {
            return FILECLIPBOARD_OUT_OF_MEMORY;
        }
        result->paths = paths;
        result->capacity = capacity;
    }
    char *copy = malloc(length + 1);
    if (!copy) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    memcpy(copy, path, length);
    copy[length] = '\0';
    result->paths[result->count++] = copy;
    result->bytes += length + 1;
    return FILECLIPBOARD_OK;
}

size_t fileclipboard_result_count(const fileclipboard_result *result)
{
    return result ? result->count : 0;
}

const char *fileclipboard_result_path(const fileclipboard_result *result, size_t index)
{
    return result && index < result->count ? result->paths[index] : NULL;
}

void fileclipboard_result_free(fileclipboard_result *result)
{
    if (result) {
        for (size_t i = 0; i < result->count; ++i) {
            free(result->paths[i]);
        }
        free(result->paths);
        free(result);
    }
}
