#ifndef FILECLIPBOARD_X11_H
#define FILECLIPBOARD_X11_H

#include <fileclipboard/fileclipboard.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The context owns its own XCB connection. NULL display_name uses DISPLAY. */
FILECLIPBOARD_API fileclipboard_status
fileclipboard_x11_create(const char *display_name, fileclipboard_context **out_context);

/* Borrow the X server socket for polling. Returns -1 for a non-X11 context.
 * Dispatch on the context thread when readable. Recheck while a request or
 * availability query is pending, including on a timer for deadlines. */
FILECLIPBOARD_API int fileclipboard_x11_get_fd(fileclipboard_context *context);
FILECLIPBOARD_API fileclipboard_status fileclipboard_x11_dispatch(fileclipboard_context *context);

#ifdef __cplusplus
}
#endif

#endif
