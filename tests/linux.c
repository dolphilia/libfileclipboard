#include "check.h"
#include "linux.h"

#include <string.h>

static void parse_invalid(const char *data, size_t length)
{
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_uri_list((const unsigned char *)data, length, &result) ==
          FILECLIPBOARD_INVALID_DATA);
    CHECK(result == NULL);
}

int main(void)
{
    static const unsigned char list[] =
        "# copied entries\r\n"
        "file:///tmp/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80%25%23\r\n"
        "https://example.org/not-local\n"
        "file://other-host/tmp/remote\n"
        "FILE://LOCALHOST/tmp/e%CC%81%20folder/\n"
        "file:///tmp/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80%25%23";
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_uri_list(list, sizeof(list) - 1, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 3);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/tmp/日本 🚀%#") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 1), "/tmp/e\xcc\x81 folder/") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 2), fileclipboard_result_path(result, 0)) == 0);
    fileclipboard_result_free(result);
    result = NULL;

    CHECK(fileclipboard_uri_list(NULL, 0, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 0);
    fileclipboard_result_free(result);

    static const char *invalid[] = {
        "file:relative", "file://localhost", "file:///tmp/%C0%AF", "file:///tmp/%00x",
        "file:///tmp/%A", "file:///tmp/%$A", "file:///tmp/\xff",
        "file:///tmp/raw space", "file:///tmp/?query", "file:///tmp/#fragment",
        "file:///valid\nfile:///bad%00suffix"
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        parse_invalid(invalid[i], strlen(invalid[i]));
    }
    parse_invalid("file:///tmp/a\0b", sizeof("file:///tmp/a\0b") - 1);

    static const unsigned char copied[] = "cut\r\nfile:///tmp/kept%20path";
    CHECK(fileclipboard_gnome_files(copied, sizeof(copied) - 1, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 1);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/tmp/kept path") == 0);
    fileclipboard_result_free(result);
    result = NULL;
    static const unsigned char bad_header[] = "cutx\nfile:///tmp/should-not-pass";
    CHECK(fileclipboard_gnome_files(bad_header, sizeof(bad_header) - 1, &result) ==
          FILECLIPBOARD_INVALID_DATA);
    CHECK(result == NULL);

    struct fileclipboard_buffer buffer = {0};
    CHECK(fileclipboard_buffer_append(&buffer, "x", 1) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_buffer_append(&buffer, NULL, FILECLIPBOARD_MAX_RECEIVE_BYTES) ==
          FILECLIPBOARD_LIMIT_EXCEEDED);
    CHECK(buffer.size == 1 && buffer.data[0] == 'x');
    fileclipboard_buffer_clear(&buffer);
    return 0;
}
