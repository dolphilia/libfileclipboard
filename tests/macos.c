#define _DARWIN_C_SOURCE

#include "macos.h"
#include "check.h"
#include <libcocoa/pasteboard.h>

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static libcocoa_ref item_with_string(const char *value, libcocoa_ref type)
{
    libcocoa_ref item = libcocoa_pasteboard_item();
    CHECK(libcocoa_pasteboard_set_string(item, libcocoa_string_from_utf8(value), type));
    return item;
}

static void write_items(libcocoa_ref board, const libcocoa_ref *items, size_t count)
{
    libcocoa_pasteboard_clear(board);
    CHECK(libcocoa_pasteboard_write(board, libcocoa_array_create(items, count)));
}

static void expect_read_status(fileclipboard_context *context, fileclipboard_status expected)
{
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    fileclipboard_status status = fileclipboard_read_take(context, &result);
    if (status != expected) {
        fprintf(stderr, "read returned %d, expected %d\n", (int)status, (int)expected);
    }
    CHECK(status == expected && result == NULL);
}

static void test_pasteboard(libcocoa_ref board, fileclipboard_context *context)
{
    libcocoa_pasteboard_clear(board);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    expect_read_status(context, FILECLIPBOARD_NO_FILES);

    fileclipboard_change_token empty, files, text;
    CHECK(fileclipboard_get_change_token(context, &empty) == FILECLIPBOARD_OK);
    libcocoa_ref type = libcocoa_pasteboard_file_url_type();
    const char *first_url = "file:///missing/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80%25%3B%23";
    const char *second_url = "file://localhost/missing/e%CC%81%20folder/";
    libcocoa_ref items[] = {
        item_with_string("https://example.com/file", libcocoa_string_from_utf8("public.url")),
        item_with_string(first_url, type),
        item_with_string(second_url, type),
        item_with_string(first_url, type)
    };
    write_items(board, items, sizeof(items) / sizeof(items[0]));
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
    CHECK(fileclipboard_get_change_token(context, &files) == FILECLIPBOARD_OK);
    CHECK(empty != files);

    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 3);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/missing/日本 🚀%;#") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 1), "/missing/e\xcc\x81 folder/") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 2), fileclipboard_result_path(result, 0)) == 0);
    fileclipboard_result_free(result);
    result = NULL;

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    libcocoa_pasteboard_clear(board);
    CHECK(libcocoa_pasteboard_set_string(board, libcocoa_string_from_utf8("text"),
                                         libcocoa_string_from_utf8("public.utf8-plain-text")));
    CHECK(fileclipboard_get_change_token(context, &text) == FILECLIPBOARD_OK);
    CHECK(files != text);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_CHANGED);
    CHECK(result == NULL);
    expect_read_status(context, FILECLIPBOARD_NO_FILES);

    const char *bad_urls[] = {"file:///tmp/bad%00suffix", "file:///tmp/%FF", "file:///tmp/%GG",
                              "file:relative", "https://example.com/file",
                              "file://example.com/share/foo", "file:///tmp/score#1"};
    for (size_t i = 0; i < sizeof(bad_urls) / sizeof(bad_urls[0]); ++i) {
        libcocoa_ref invalid[] = {item_with_string(first_url, type),
                                  item_with_string(bad_urls[i], type)};
        write_items(board, invalid, 2);
        CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
        expect_read_status(context, FILECLIPBOARD_INVALID_DATA);
    }

    static const unsigned char invalid_utf8[] = "file:///invalid/\xff";
    libcocoa_ref bad_data = libcocoa_pasteboard_item();
    CHECK(libcocoa_pasteboard_item_set_data(bad_data,
          libcocoa_data_create(invalid_utf8, sizeof(invalid_utf8) - 1), type));
    write_items(board, &bad_data, 1);
    expect_read_status(context, FILECLIPBOARD_INVALID_DATA);

    const size_t oversize_length = FILECLIPBOARD_MAX_RECEIVE_BYTES - strlen(first_url) + 1;
    void *zeroes = calloc(oversize_length, 1);
    CHECK(zeroes);
    libcocoa_ref oversize = libcocoa_pasteboard_item();
    CHECK(libcocoa_pasteboard_item_set_data(oversize, libcocoa_data_create(zeroes, oversize_length), type));
    free(zeroes);
    libcocoa_ref oversized[] = {item_with_string(first_url, type), oversize};
    write_items(board, oversized, 2);
    expect_read_status(context, FILECLIPBOARD_LIMIT_EXCEEDED);
}

static void test_file_reference(libcocoa_ref board, fileclipboard_context *context)
{
    const char *parent = getenv("TMPDIR");
    char directory[4096], path[4096];
    int length = snprintf(directory, sizeof(directory), "%s/fileclipboard.XXXXXX",
                          parent && *parent ? parent : "/tmp");
    CHECK(length > 0 && (size_t)length < sizeof(directory) && mkdtemp(directory));
    length = snprintf(path, sizeof(path), "%s/日本語 🚀.txt", directory);
    CHECK(length > 0 && (size_t)length < sizeof(path));
    FILE *file = fopen(path, "wb");
    CHECK(file && fputs("fixture", file) >= 0 && fclose(file) == 0);

    libcocoa_ref url = libcocoa_url_from_path(libcocoa_string_from_utf8(path));
    libcocoa_ref reference = libcocoa_url_file_reference(url);
    CHECK(libcocoa_url_is_file_reference(reference));
    libcocoa_ref item = item_with_string(libcocoa_string_utf8(libcocoa_url_absolute_string(reference)),
                                         libcocoa_pasteboard_file_url_type());
    write_items(board, &item, 1);
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 1);
    const char *actual = fileclipboard_result_path(result, 0);
    CHECK(strcmp(actual, libcocoa_string_utf8(libcocoa_url_path(reference))) == 0);
    CHECK(strrchr(actual, '/') && strcmp(strrchr(actual, '/') + 1, "日本語 🚀.txt") == 0);
    fileclipboard_result_free(result);
    CHECK(unlink(path) == 0);
    CHECK(rmdir(directory) == 0);
}

int main(void)
{
    libcocoa_ref pool = libcocoa_pool_create();
    libcocoa_ref board = libcocoa_pasteboard_unique();
    fileclipboard_context *context = NULL;
    CHECK(board && fileclipboard_macos_create(board, &context) == FILECLIPBOARD_OK);
    test_pasteboard(board, context);
    test_file_reference(board, context);
    fileclipboard_destroy(context);
    libcocoa_pasteboard_release_globally(board);
    libcocoa_pool_drain(pool);
    return 0;
}
