#import "macos.h"

#include <string.h>
#include <time.h>

static fileclipboard_presence macos_probe(void *state)
{
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            return FILECLIPBOARD_PRESENCE_UNKNOWN;
        }
        NSPasteboard *board = (__bridge NSPasteboard *)state;
        NSInteger before = board.changeCount;
        NSArray<NSPasteboardType> *types = board.types;
        if (!types || board.changeCount != before) {
            return FILECLIPBOARD_PRESENCE_UNKNOWN;
        }
        return [types containsObject:NSPasteboardTypeFileURL] ? FILECLIPBOARD_PRESENCE_YES
                                                             : FILECLIPBOARD_PRESENCE_NO;
    }
}

static fileclipboard_status macos_token(void *state, fileclipboard_change_token *out_token)
{
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            return FILECLIPBOARD_INVALID_ARGUMENT;
        }
        NSPasteboard *board = (__bridge NSPasteboard *)state;
        *out_token = (fileclipboard_change_token)board.changeCount;
        return FILECLIPBOARD_OK;
    }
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

static fileclipboard_status append_file_url(fileclipboard_result *result, NSData *data)
{
    if (data.length == 0 || memchr(data.bytes, 0, data.length)) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    NSString *string = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (!string) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    NSURLComponents *components = [NSURLComponents componentsWithString:string];
    // Rebuilding the URL through NSURLComponents can lose its file reference identity.
    NSURL *url = [NSURL URLWithString:string];
    NSString *host = components.host;
    if (!url.isFileURL || ![components.string isEqualToString:string] ||
        (host.length && [host caseInsensitiveCompare:@"localhost"] != NSOrderedSame) ||
        components.user || components.password || components.port ||
        components.query || components.fragment) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    NSString *path = [components.percentEncodedPath stringByRemovingPercentEncoding];
    NSData *bytes = [path dataUsingEncoding:NSUTF8StringEncoding];
    if (![path hasPrefix:@"/"] || !bytes || memchr(bytes.bytes, 0, bytes.length)) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    if (url.isFileReferenceURL) {
        // Finder can provide a file reference URL. Ask Foundation for its current path.
        path = url.path;
        if (![path hasPrefix:@"/"]) {
            return FILECLIPBOARD_OS_ERROR;
        }
        bytes = [path dataUsingEncoding:NSUTF8StringEncoding];
    }
    return fileclipboard_result_append(result, bytes.bytes, bytes.length);
}

static fileclipboard_status collect_file_urls(NSArray<NSPasteboardItem *> *items,
                                             uint64_t started_ms, fileclipboard_result *result)
{
    size_t file_count = 0;
    size_t received_bytes = 0;
    for (NSPasteboardItem *item in items) {
        @autoreleasepool {
            if (![item.types containsObject:NSPasteboardTypeFileURL]) {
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

            NSData *data = [item dataForType:NSPasteboardTypeFileURL];
            if (!data) {
                return FILECLIPBOARD_OS_ERROR;
            }
            if (data.length > FILECLIPBOARD_MAX_RECEIVE_BYTES - received_bytes) {
                return FILECLIPBOARD_LIMIT_EXCEEDED;
            }
            received_bytes += data.length;
            status = append_file_url(result, data);
            if (status != FILECLIPBOARD_OK) {
                return status;
            }
        }
    }
    return FILECLIPBOARD_OK;
}

static fileclipboard_status macos_read(void *state, uint64_t request_id, uint64_t started_ms,
                                      uint64_t *response_id, fileclipboard_result **out_result)
{
    @autoreleasepool {
        *response_id = request_id;
        NSPasteboard *board = (__bridge NSPasteboard *)state;
        NSArray<NSPasteboardItem *> *items = board.pasteboardItems;
        if (!items) {
            return FILECLIPBOARD_OS_ERROR;
        }
        if (items.count == 0) {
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
}

static void macos_end(void *state, uint64_t request_id)
{
    (void)state;
    (void)request_id;
}

static void macos_destroy(void *state)
{
    CFRelease(state);
}

fileclipboard_status fileclipboard_macos_create(NSPasteboard *board,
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
    void *state = (__bridge_retained void *)board;
    fileclipboard_status status = fileclipboard_create_with_backend(&backend, state, out_context);
    if (status != FILECLIPBOARD_OK) {
        macos_destroy(state);
    }
    return status;
}

fileclipboard_status fileclipboard_platform_create(fileclipboard_context **out_context)
{
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            return FILECLIPBOARD_INVALID_ARGUMENT;
        }
        return fileclipboard_macos_create(NSPasteboard.generalPasteboard, out_context);
    }
}
