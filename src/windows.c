#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include "internal.h"

#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <wchar.h>

struct windows_clipboard {
    HWND window;
    HINSTANCE instance;
    wchar_t class_name[64];
    DWORD sequence;
    fileclipboard_change_token token;
};

static fileclipboard_status observe_sequence(struct windows_clipboard *clipboard)
{
    DWORD sequence = GetClipboardSequenceNumber();
    if (!sequence) {
        return FILECLIPBOARD_OS_ERROR;
    }
    if (sequence != clipboard->sequence) {
        clipboard->sequence = sequence;
        ++clipboard->token;
    }
    return FILECLIPBOARD_OK;
}

static LRESULT CALLBACK clipboard_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW *create = (const CREATESTRUCTW *)lparam;
        SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)create->lpCreateParams);
    } else if (message == WM_CLIPBOARDUPDATE) {
        struct windows_clipboard *clipboard =
            (struct windows_clipboard *)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (clipboard) {
            observe_sequence(clipboard);
        }
        return 0;
    }

    return DefWindowProcW(window, message, wparam, lparam);
}

static fileclipboard_presence windows_probe(void *state)
{
    struct windows_clipboard *clipboard = state;
    if (observe_sequence(clipboard) != FILECLIPBOARD_OK) {
        return FILECLIPBOARD_PRESENCE_UNKNOWN;
    }
    fileclipboard_change_token previous = clipboard->token;
    BOOL available = IsClipboardFormatAvailable(CF_HDROP);
    if (observe_sequence(clipboard) != FILECLIPBOARD_OK || previous != clipboard->token) {
        return FILECLIPBOARD_PRESENCE_UNKNOWN;
    }
    return available ? FILECLIPBOARD_PRESENCE_YES : FILECLIPBOARD_PRESENCE_NO;
}

static fileclipboard_status windows_token(void *state, fileclipboard_change_token *out_token)
{
    struct windows_clipboard *clipboard = state;
    fileclipboard_status status = observe_sequence(clipboard);
    if (status == FILECLIPBOARD_OK) {
        *out_token = clipboard->token;
    }
    return status;
}

static fileclipboard_status windows_now(void *state, uint64_t *out_ms)
{
    (void)state;
    *out_ms = GetTickCount64();
    return FILECLIPBOARD_OK;
}

static bool separator(wchar_t c)
{
    return c == L'\\' || c == L'/';
}

static bool drive_absolute(const wchar_t *path, size_t size)
{
    return size >= 3 &&
           ((path[0] >= L'a' && path[0] <= L'z') || (path[0] >= L'A' && path[0] <= L'Z')) &&
           path[1] == L':' && separator(path[2]);
}

static bool unc_absolute(const wchar_t *path, size_t size)
{
    for (size_t i = 1; i + 1 < size; ++i) {
        if (separator(path[i])) {
            return !separator(path[0]) && !separator(path[i + 1]);
        }
    }
    return false;
}

static bool absolute_path(const wchar_t *path, size_t size)
{
    if (drive_absolute(path, size)) {
        return true;
    }
    if (size < 5 || !separator(path[0]) || !separator(path[1])) {
        return false;
    }
    if ((path[2] == L'.' || path[2] == L'?') && separator(path[3])) {
        if (path[2] != L'?') {
            return false;
        }
        path += 4;
        size -= 4;
        if (size >= 4 && _wcsnicmp(path, L"UNC\\", 4) == 0) {
            return unc_absolute(path + 4, size - 4);
        }
        if (size >= 45 && _wcsnicmp(path, L"Volume{", 7) == 0 &&
            path[43] == L'}' && separator(path[44])) {
            return true;
        }
        return drive_absolute(path, size);
    }
    return unc_absolute(path + 2, size - 2);
}

static fileclipboard_status validate_dropfiles(const unsigned char *data, size_t length,
                                              UINT *out_count)
{
    if (length < sizeof(DROPFILES)) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    const DROPFILES *drop = (const DROPFILES *)data;
    size_t offset = drop->pFiles;
    if (offset < sizeof(*drop) || offset >= length) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    size_t width = drop->fWide ? sizeof(wchar_t) : 1;
    if (offset % width != 0 || (length - offset) / width < 2) {
        return FILECLIPBOARD_INVALID_DATA;
    }

    UINT count = 0;
    size_t start = offset;
    for (size_t i = offset; length - i >= width; i += width) {
        unsigned int c = drop->fWide ? *(const wchar_t *)(data + i) : data[i];
        if (c != 0) {
            continue;
        }
        if (i == start) {
            if (!count && (drop->fWide ? *(const wchar_t *)(data + i + width) : data[i + width])) {
                return FILECLIPBOARD_INVALID_DATA;
            }
            *out_count = count;
            return FILECLIPBOARD_OK;
        }
        if (++count > FILECLIPBOARD_MAX_PATHS) {
            return FILECLIPBOARD_LIMIT_EXCEEDED;
        }
        if (!drop->fWide && !MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS,
                                               (const char *)data + start, (int)(i - start),
                                               NULL, 0)) {
            return FILECLIPBOARD_INVALID_DATA;
        }
        start = i + width;
    }
    return FILECLIPBOARD_INVALID_DATA;
}

static fileclipboard_status append_drop_path(fileclipboard_result *result, HDROP drop, UINT index)
{
    UINT length = DragQueryFileW(drop, index, NULL, 0);
    if (!length) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    if (length >= FILECLIPBOARD_MAX_PATH_BYTES) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }
    wchar_t *path = malloc(((size_t)length + 1) * sizeof(*path));
    if (!path) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }

    fileclipboard_status status = FILECLIPBOARD_INVALID_DATA;
    if (DragQueryFileW(drop, index, path, length + 1) == length && path[length] == L'\0' &&
        !wmemchr(path, L'\0', length) && absolute_path(path, length)) {
        int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, (int)length,
                                       NULL, 0, NULL, NULL);
        if (size >= (int)FILECLIPBOARD_MAX_PATH_BYTES) {
            status = FILECLIPBOARD_LIMIT_EXCEEDED;
        } else if (size > 0) {
            char *utf8 = malloc((size_t)size);
            if (!utf8) {
                status = FILECLIPBOARD_OUT_OF_MEMORY;
            } else {
                if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, (int)length,
                                        utf8, size, NULL, NULL) == size) {
                    status = fileclipboard_result_append(result, utf8, (size_t)size);
                }
                free(utf8);
            }
        }
    }
    free(path);
    return status;
}

static fileclipboard_status collect_dropfiles(uint64_t started_ms, fileclipboard_result **out_result)
{
    if (!IsClipboardFormatAvailable(CF_HDROP)) {
        return FILECLIPBOARD_NO_FILES;
    }
    HANDLE handle = GetClipboardData(CF_HDROP);
    if (!handle) {
        return FILECLIPBOARD_OS_ERROR;
    }
    SIZE_T length = GlobalSize(handle);
    if (!length) {
        return FILECLIPBOARD_OS_ERROR;
    }
    if (length > FILECLIPBOARD_MAX_RECEIVE_BYTES) {
        return FILECLIPBOARD_LIMIT_EXCEEDED;
    }

    const void *data = GlobalLock(handle);
    if (!data) {
        return FILECLIPBOARD_OS_ERROR;
    }
    UINT count = 0;
    fileclipboard_status status = validate_dropfiles(data, length, &count);
    GlobalUnlock(handle);
    if (status != FILECLIPBOARD_OK) {
        return status;
    }
    HDROP drop = (HDROP)handle;
    if (DragQueryFileW(drop, UINT_MAX, NULL, 0) != count) {
        return FILECLIPBOARD_INVALID_DATA;
    }
    if (!count) {
        return FILECLIPBOARD_NO_FILES;
    }

    fileclipboard_result *result = fileclipboard_result_create();
    if (!result) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    for (UINT i = 0; i < count; ++i) {
        if (GetTickCount64() - started_ms >= FILECLIPBOARD_TIMEOUT_MS) {
            status = FILECLIPBOARD_TIMED_OUT;
        } else {
            status = append_drop_path(result, drop, i);
        }
        if (status != FILECLIPBOARD_OK) {
            fileclipboard_result_free(result);
            return status;
        }
    }
    *out_result = result;
    return FILECLIPBOARD_OK;
}

static fileclipboard_status windows_read(void *state, uint64_t request_id, uint64_t started_ms,
                                        uint64_t *response_id, fileclipboard_result **out_result)
{
    struct windows_clipboard *clipboard = state;
    *response_id = request_id;
    if (!OpenClipboard(clipboard->window)) {
        DWORD error = GetLastError();
        return error == ERROR_ACCESS_DENIED || error == ERROR_BUSY
                   ? FILECLIPBOARD_PENDING : FILECLIPBOARD_OS_ERROR;
    }
    fileclipboard_status status = collect_dropfiles(started_ms, out_result);
    return CloseClipboard() ? status : FILECLIPBOARD_OS_ERROR;
}

static void windows_end(void *state, uint64_t request_id)
{
    (void)state;
    (void)request_id;
}

static void windows_destroy(void *state)
{
    struct windows_clipboard *clipboard = state;
    if (clipboard->window) {
        RemoveClipboardFormatListener(clipboard->window);
        DestroyWindow(clipboard->window);
    }
    UnregisterClassW(clipboard->class_name, clipboard->instance);
    free(clipboard);
}

fileclipboard_status fileclipboard_platform_create(fileclipboard_context **out_context)
{
    static const struct fileclipboard_backend backend = {
        .probe = windows_probe,
        .token = windows_token,
        .now = windows_now,
        .read = windows_read,
        .end = windows_end,
        .destroy = windows_destroy
    };

    struct windows_clipboard *clipboard = calloc(1, sizeof(*clipboard));
    if (!clipboard) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    clipboard->instance = GetModuleHandleW(NULL);
    swprintf(clipboard->class_name, sizeof(clipboard->class_name) / sizeof(wchar_t),
             L"libfileclipboard.%p", (void *)clipboard);
    WNDCLASSW window_class = {
        .lpfnWndProc = clipboard_window_proc,
        .hInstance = clipboard->instance,
        .lpszClassName = clipboard->class_name
    };
    if (!RegisterClassW(&window_class)) {
        free(clipboard);
        return FILECLIPBOARD_OS_ERROR;
    }
    clipboard->window = CreateWindowExW(0, clipboard->class_name, L"", 0, 0, 0, 0, 0,
                                       HWND_MESSAGE, NULL, clipboard->instance, clipboard);
    if (!clipboard->window || !AddClipboardFormatListener(clipboard->window)) {
        windows_destroy(clipboard);
        return FILECLIPBOARD_OS_ERROR;
    }
    fileclipboard_status status = fileclipboard_create_with_backend(&backend, clipboard, out_context);
    if (status != FILECLIPBOARD_OK) {
        windows_destroy(clipboard);
    }
    return status;
}
