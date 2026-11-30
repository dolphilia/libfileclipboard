#ifndef FILECLIPBOARD_WAYLAND_H
#define FILECLIPBOARD_WAYLAND_H

#include <fileclipboard/fileclipboard.h>

#ifdef __cplusplus
extern "C" {
#endif

struct wl_display;
struct wl_data_offer;

typedef enum fileclipboard_wayland_format {
    FILECLIPBOARD_WAYLAND_URI_LIST = 1u,
    FILECLIPBOARD_WAYLAND_GNOME_FILES = 2u
} fileclipboard_wayland_format;

/* Borrow the host display and the clipboard offer. Call on the host event
 * thread and destroy the context before disconnecting the display. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_wayland_create(struct wl_display *display, fileclipboard_context **out_context);

/* Forward each wl_data_device.selection event before destroying the previous
 * offer. OR the flags for text/uri-list and x-special/gnome-copied-files
 * advertised by wl_data_offer.offer. Use zero for other MIME types. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_wayland_set_selection(fileclipboard_context *context, struct wl_data_offer *offer,
                                    unsigned int formats);

/* Clear the borrowed offer on loss of keyboard focus or observation. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_wayland_selection_lost(fileclipboard_context *context);

/* Borrow the current receive FD for polling. Returns -1 outside a transfer.
 * Recheck after context operations. Do not read from or close it in the host. */
FILECLIPBOARD_API int fileclipboard_wayland_get_fd(fileclipboard_context *context);

#ifdef __cplusplus
}
#endif

#endif
