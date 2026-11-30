#ifndef FILECLIPBOARD_MACOS_H
#define FILECLIPBOARD_MACOS_H

#import <AppKit/AppKit.h>

#include "internal.h"

fileclipboard_status fileclipboard_macos_create(NSPasteboard *board,
                                               fileclipboard_context **out_context);

#endif
