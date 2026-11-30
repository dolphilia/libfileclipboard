#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <fileclipboard/fileclipboard.h>
#include "check.h"

#include <string.h>

static void replace_clipboard(HWND window, UINT format, const void *bytes, size_t length)
{
    HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, length);
    CHECK(handle);
    void *data = GlobalLock(handle);
    CHECK(data);
    memcpy(data, bytes, length);
    GlobalUnlock(handle);

    CHECK(OpenClipboard(window));
    CHECK(EmptyClipboard());
    CHECK(SetClipboardData(format, handle));
    CHECK(CloseClipboard());
}

static void set_file_list(HWND window, const void *paths, size_t bytes, BOOL wide)
{
    unsigned char *payload = malloc(sizeof(DROPFILES) + bytes);
    CHECK(payload);
    DROPFILES header = { .pFiles = sizeof(DROPFILES), .fWide = wide };
    memcpy(payload, &header, sizeof(header));
    memcpy(payload + sizeof(header), paths, bytes);
    replace_clipboard(window, CF_HDROP, payload, sizeof(header) + bytes);
    free(payload);
}

static void take_without_result(fileclipboard_context *context, fileclipboard_status expected)
{
    fileclipboard_result *result = NULL;
    fileclipboard_status status = fileclipboard_read_take(context, &result);
    if (status != expected) {
        fprintf(stderr, "read returned %d, expected %d\n", (int)status, (int)expected);
    }
    CHECK(status == expected && result == NULL);
}

int main(void)
{
    HWND window = CreateWindowExW(0, L"STATIC", L"fileclipboard fixture", 0, 0, 0, 0, 0,
                                 HWND_MESSAGE, NULL, GetModuleHandleW(NULL), NULL);
    CHECK(window);
    fileclipboard_context *context = NULL;
    CHECK(fileclipboard_create(&context) == FILECLIPBOARD_OK);

    static const wchar_t paths[] = L"C:\\日本語 \U0001F680.txt\0\\\\server\\share\\folder\0"
                                   L"C:\\日本語 \U0001F680.txt\0";
    set_file_list(window, paths, sizeof(paths), TRUE);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
    fileclipboard_change_token before, after;
    CHECK(fileclipboard_get_change_token(context, &before) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 3);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "C:\\日本語 🚀.txt") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 1), "\\\\server\\share\\folder") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 2), fileclipboard_result_path(result, 0)) == 0);
    fileclipboard_result_free(result);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    static const wchar_t text[] = L"plain text";
    replace_clipboard(window, CF_UNICODETEXT, text, sizeof(text));
    CHECK(fileclipboard_get_change_token(context, &after) == FILECLIPBOARD_OK);
    CHECK(before != after);
    MSG event;
    while (PeekMessageW(&event, NULL, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&event);
    }
    fileclipboard_change_token notified;
    CHECK(fileclipboard_get_change_token(context, &notified) == FILECLIPBOARD_OK);
    CHECK(after == notified);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    take_without_result(context, FILECLIPBOARD_CHANGED);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    take_without_result(context, FILECLIPBOARD_NO_FILES);

    static const wchar_t malformed[] = { L'C', L':', L'\\', 0xd800, 0, 0 };
    set_file_list(window, malformed, sizeof(malformed), TRUE);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    take_without_result(context, FILECLIPBOARD_INVALID_DATA);

    static const wchar_t relative[] = L"C:relative\0";
    set_file_list(window, relative, sizeof(relative), TRUE);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    take_without_result(context, FILECLIPBOARD_INVALID_DATA);

    DROPFILES bad_offset = { .pFiles = 4096, .fWide = TRUE };
    replace_clipboard(window, CF_HDROP, &bad_offset, sizeof(bad_offset));
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    take_without_result(context, FILECLIPBOARD_INVALID_DATA);

    static const char ansi[] = "C:\\space name\0";
    set_file_list(window, ansi, sizeof(ansi), FALSE);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "C:\\space name") == 0);
    fileclipboard_result_free(result);

    fileclipboard_destroy(context);
    CHECK(OpenClipboard(window));
    CHECK(EmptyClipboard());
    CHECK(CloseClipboard());
    DestroyWindow(window);
    return 0;
}
