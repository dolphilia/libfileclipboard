#ifndef FILECLIPBOARD_MACOS_H
#define FILECLIPBOARD_MACOS_H

#include "internal.h"
#ifndef __OBJC__
#include <libcocoa/native.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif
#ifdef __OBJC__
@class NSPasteboard;
fileclipboard_status fileclipboard_macos_create(NSPasteboard *board,
                                               fileclipboard_context **out_context);
#else
fileclipboard_status fileclipboard_macos_create(libcocoa_ref board,
                                               fileclipboard_context **out_context);
#endif
#ifdef __cplusplus
}
#endif

#endif
