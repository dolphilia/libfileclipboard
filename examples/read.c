#define _POSIX_C_SOURCE 200809L

#include <fileclipboard/fileclipboard.h>

#include <stdio.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void wait_for_clipboard(fileclipboard_context *context)
{
    (void)context;
    MsgWaitForMultipleObjectsEx(0, NULL, 25, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}
#else
#include <fileclipboard/x11.h>
#include <poll.h>

static void wait_for_clipboard(fileclipboard_context *context)
{
    struct pollfd event = { .fd = fileclipboard_x11_get_fd(context), .events = POLLIN };
    poll(&event, 1, 25);
    fileclipboard_x11_dispatch(context);
}
#endif

int main(void)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    fileclipboard_context *context = NULL;
    fileclipboard_status status = fileclipboard_create(&context);
    if (status == FILECLIPBOARD_OK) {
        status = fileclipboard_read_start(context);
    }

    fileclipboard_result *result = NULL;
    if (status == FILECLIPBOARD_OK) {
        while ((status = fileclipboard_read_take(context, &result)) == FILECLIPBOARD_PENDING) {
            wait_for_clipboard(context);
        }
    }

    int exit_code = 0;
    if (status == FILECLIPBOARD_OK) {
        for (size_t i = 0; i < fileclipboard_result_count(result); ++i) {
            puts(fileclipboard_result_path(result, i));
        }
    } else if (status == FILECLIPBOARD_NO_FILES) {
        puts("No files on the clipboard.");
    } else {
        fprintf(stderr, "Clipboard read failed (%d).\n", (int)status);
        exit_code = 1;
    }
    fileclipboard_result_free(result);
    fileclipboard_destroy(context);
    return exit_code;
}
