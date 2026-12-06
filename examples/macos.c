#include <fileclipboard/fileclipboard.h>
#include <libcocoa/interface.h>
#include <libcocoa/windows.h>

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    fileclipboard_context *clipboard;
    libcocoa_ref window, paths, status, timer;
    fileclipboard_change_token token;
    bool has_token;
} clipboard_demo;

static const char *read_message(fileclipboard_status status, char *buffer, size_t capacity)
{
    switch (status) {
    case FILECLIPBOARD_NO_FILES: return "No file URLs on the clipboard.";
    case FILECLIPBOARD_CHANGED: return "The clipboard changed during the read. Paste again.";
    case FILECLIPBOARD_INVALID_DATA: return "The clipboard contains an invalid file URL.";
    case FILECLIPBOARD_LIMIT_EXCEEDED: return "The file list exceeds the library limits.";
    case FILECLIPBOARD_TIMED_OUT: return "The clipboard read timed out.";
    default:
        snprintf(buffer, capacity, "Clipboard read failed (%d).", (int)status);
        return buffer;
    }
}

static void refresh(void *context)
{
    clipboard_demo *demo = context;
    fileclipboard_change_token token;
    if (fileclipboard_get_change_token(demo->clipboard, &token) != FILECLIPBOARD_OK) {
        libcocoa_control_text(demo->status, "Clipboard unavailable");
        return;
    }
    if (demo->has_token && token != demo->token) {
        libcocoa_text_log_write(demo->paths, "Clipboard changed. Copy files in Finder and paste to list them.", false);
    }
    demo->token = token;
    demo->has_token = true;

    const fileclipboard_presence presence = fileclipboard_probe(demo->clipboard);
    const char *availability = "File URL availability unknown";
    if (presence == FILECLIPBOARD_PRESENCE_YES) availability = "File URLs available";
    if (presence == FILECLIPBOARD_PRESENCE_NO) availability = "No file URLs on the clipboard";
    char label[96];
    snprintf(label, sizeof(label), "%s  ·  Clipboard token %" PRIu64, availability, (uint64_t)token);
    libcocoa_control_text(demo->status, label);
}

static bool can_paste(void *context)
{
    clipboard_demo *demo = context;
    return demo->clipboard && fileclipboard_probe(demo->clipboard) != FILECLIPBOARD_PRESENCE_NO;
}

static void paste(void *context)
{
    clipboard_demo *demo = context;
    refresh(demo);
    fileclipboard_result *result = NULL;
    fileclipboard_status status = fileclipboard_read_start(demo->clipboard);
    if (status == FILECLIPBOARD_OK) status = fileclipboard_read_take(demo->clipboard, &result);
    if (status != FILECLIPBOARD_OK) {
        char message[80];
        libcocoa_text_log_write(demo->paths, read_message(status, message, sizeof(message)), false);
        return;
    }
    libcocoa_text_log_write(demo->paths, "", false);
    const size_t count = fileclipboard_result_count(result);
    for (size_t i = 0; i < count; ++i) {
        const char *path = fileclipboard_result_path(result, i);
        char prefix[32];
        snprintf(prefix, sizeof(prefix), "%s%zu. ", i ? "\n" : "", i + 1);
        libcocoa_text_log_write(demo->paths, prefix, true);
        libcocoa_text_log_write(demo->paths, path, true);
    }
    fileclipboard_result_free(result);
}

static void start(void *context)
{
    clipboard_demo *demo = context;
    demo->window = libcocoa_window_create(LIBCOCOA_WINDOW_STANDARD, 760, 360, "libfileclipboard Example");
    if (!demo->window) {
        libcocoa_application_terminate(NULL);
        return;
    }
    demo->status = libcocoa_control_label("");
    libcocoa_ref scroll = libcocoa_text_log(NULL, 13, 10, &demo->paths);
    libcocoa_text_log_write(demo->paths, "Copy files or folders in Finder, then choose Edit → Paste (⌘V).", false);
    libcocoa_window_layout(demo->window, demo->status, scroll, 16, 12);
    libcocoa_release(demo->status);
    libcocoa_release(scroll);
    libcocoa_window_minimum(demo->window, 440, 220);
    libcocoa_window_center(demo->window);
    libcocoa_menu_command("Edit", "Paste", "v", paste, can_paste, demo);

    if (fileclipboard_create(&demo->clipboard) == FILECLIPBOARD_OK) {
        refresh(demo);
        demo->timer = libcocoa_timer_start(0.35, refresh, demo);
    } else {
        libcocoa_control_text(demo->status, "Could not open the clipboard.");
    }
    libcocoa_window_focus(demo->window);
}

static void shutdown(void *context)
{
    clipboard_demo *demo = context;
    libcocoa_timer_stop(demo->timer);
    fileclipboard_destroy(demo->clipboard);
    libcocoa_release(demo->window);
}

int main(void)
{
    clipboard_demo demo = {0};
    libcocoa_application_run(&(libcocoa_application_callbacks){
        .quit_title = "Quit", .quit_after_last_window = true,
        .start = start, .shutdown = shutdown, .context = &demo
    });
    return EXIT_SUCCESS;
}
