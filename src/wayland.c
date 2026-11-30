#define _GNU_SOURCE

#include <fileclipboard/wayland.h>
#include <wayland-client.h>

#include "linux.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

struct wayland_clipboard {
    struct wl_display *display;
    struct wl_data_offer *offer;
    fileclipboard_change_token token;
    fileclipboard_presence presence;
    int receive_fd;
    unsigned int formats;
    struct fileclipboard_buffer bytes;
};

static fileclipboard_presence wayland_probe(void *state)
{
    struct wayland_clipboard *clipboard = state;
    return wl_display_get_error(clipboard->display) ? FILECLIPBOARD_PRESENCE_UNKNOWN
                                                     : clipboard->presence;
}

static fileclipboard_status wayland_token(void *state, fileclipboard_change_token *out_token)
{
    struct wayland_clipboard *clipboard = state;
    if (wl_display_get_error(clipboard->display)) {
        return FILECLIPBOARD_OS_ERROR;
    }
    *out_token = clipboard->token;
    return FILECLIPBOARD_OK;
}

static fileclipboard_status open_transfer(struct wayland_clipboard *clipboard)
{
    if (clipboard->presence == FILECLIPBOARD_PRESENCE_UNKNOWN) {
        return FILECLIPBOARD_OS_ERROR;
    }
    if (!clipboard->offer || clipboard->presence == FILECLIPBOARD_PRESENCE_NO) {
        return FILECLIPBOARD_NO_FILES;
    }

    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) {
        return FILECLIPBOARD_OS_ERROR;
    }
    if (fcntl(fds[0], F_SETFL, O_NONBLOCK) == -1) {
        close(fds[0]);
        close(fds[1]);
        return FILECLIPBOARD_OS_ERROR;
    }
    const char *mime = clipboard->formats & FILECLIPBOARD_WAYLAND_URI_LIST
                           ? FILECLIPBOARD_URI_LIST : FILECLIPBOARD_GNOME_FILES;
    wl_data_offer_receive(clipboard->offer, mime, fds[1]);
    close(fds[1]);
    clipboard->receive_fd = fds[0];
    return FILECLIPBOARD_OK;
}

static fileclipboard_status wayland_read(void *state, uint64_t request_id, uint64_t started_ms,
                                        uint64_t *response_id, fileclipboard_result **out_result)
{
    struct wayland_clipboard *clipboard = state;
    *response_id = request_id;
    if (clipboard->receive_fd < 0) {
        fileclipboard_status status = open_transfer(clipboard);
        if (status != FILECLIPBOARD_OK) {
            return status;
        }
    }

    unsigned char bytes[8192];
    for (;;) {
        uint64_t now;
        fileclipboard_status status = fileclipboard_linux_now(NULL, &now);
        if (status != FILECLIPBOARD_OK) {
            return status;
        }
        if (now - started_ms >= FILECLIPBOARD_TIMEOUT_MS) {
            return FILECLIPBOARD_TIMED_OUT;
        }
        ssize_t length = read(clipboard->receive_fd, bytes, sizeof(bytes));
        if (length == 0) {
            if (clipboard->formats & FILECLIPBOARD_WAYLAND_URI_LIST) {
                return fileclipboard_uri_list(clipboard->bytes.data, clipboard->bytes.size, out_result);
            }
            return fileclipboard_gnome_files(clipboard->bytes.data, clipboard->bytes.size, out_result);
        }
        if (length > 0) {
            status = fileclipboard_buffer_append(&clipboard->bytes, bytes, (size_t)length);
            if (status != FILECLIPBOARD_OK) {
                return status;
            }
        } else if (errno != EINTR) {
            return errno == EAGAIN || errno == EWOULDBLOCK ? FILECLIPBOARD_PENDING
                                                          : FILECLIPBOARD_OS_ERROR;
        }
    }
}

static void wayland_end(void *state, uint64_t request_id)
{
    (void)request_id;
    struct wayland_clipboard *clipboard = state;
    if (clipboard->receive_fd >= 0) {
        close(clipboard->receive_fd);
        clipboard->receive_fd = -1;
    }
    fileclipboard_buffer_clear(&clipboard->bytes);
}

static void wayland_destroy(void *state)
{
    free(state);
}

static const struct fileclipboard_backend wayland_backend = {
    .probe = wayland_probe,
    .token = wayland_token,
    .now = fileclipboard_linux_now,
    .read = wayland_read,
    .end = wayland_end,
    .destroy = wayland_destroy
};

fileclipboard_status fileclipboard_wayland_create(struct wl_display *display,
                                                  fileclipboard_context **out_context)
{
    if (!out_context) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    *out_context = NULL;
    if (!display) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    if (wl_display_get_error(display)) {
        return FILECLIPBOARD_OS_ERROR;
    }
    struct wayland_clipboard *clipboard = calloc(1, sizeof(*clipboard));
    if (!clipboard) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    clipboard->display = display;
    clipboard->receive_fd = -1;
    fileclipboard_status status =
        fileclipboard_create_with_backend(&wayland_backend, clipboard, out_context);
    if (status != FILECLIPBOARD_OK) {
        wayland_destroy(clipboard);
    }
    return status;
}

fileclipboard_status fileclipboard_wayland_set_selection(fileclipboard_context *context,
                                                         struct wl_data_offer *offer,
                                                         unsigned int formats)
{
    struct wayland_clipboard *clipboard = fileclipboard_backend_state(context, &wayland_backend);
    if (!clipboard || (!offer && formats) ||
        (formats & ~(FILECLIPBOARD_WAYLAND_URI_LIST | FILECLIPBOARD_WAYLAND_GNOME_FILES))) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    clipboard->offer = offer;
    clipboard->formats = formats;
    clipboard->presence = formats ? FILECLIPBOARD_PRESENCE_YES : FILECLIPBOARD_PRESENCE_NO;
    ++clipboard->token;
    return FILECLIPBOARD_OK;
}

fileclipboard_status fileclipboard_wayland_selection_lost(fileclipboard_context *context)
{
    struct wayland_clipboard *clipboard = fileclipboard_backend_state(context, &wayland_backend);
    if (!clipboard) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    if (clipboard->presence != FILECLIPBOARD_PRESENCE_UNKNOWN) {
        clipboard->offer = NULL;
        clipboard->formats = 0;
        clipboard->presence = FILECLIPBOARD_PRESENCE_UNKNOWN;
        ++clipboard->token;
    }
    return FILECLIPBOARD_OK;
}

int fileclipboard_wayland_get_fd(fileclipboard_context *context)
{
    struct wayland_clipboard *clipboard = fileclipboard_backend_state(context, &wayland_backend);
    return clipboard ? clipboard->receive_fd : -1;
}
