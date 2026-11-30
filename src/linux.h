#ifndef FILECLIPBOARD_LINUX_INTERNAL_H
#define FILECLIPBOARD_LINUX_INTERNAL_H

#include "internal.h"

#define FILECLIPBOARD_URI_LIST "text/uri-list"
#define FILECLIPBOARD_GNOME_FILES "x-special/gnome-copied-files"

struct fileclipboard_buffer {
    unsigned char *data;
    size_t size;
    size_t capacity;
};

fileclipboard_status fileclipboard_buffer_append(struct fileclipboard_buffer *buffer,
                                                 const void *data, size_t length);
void fileclipboard_buffer_clear(struct fileclipboard_buffer *buffer);
fileclipboard_status fileclipboard_uri_list(const unsigned char *data, size_t length,
                                            fileclipboard_result **out_result);
fileclipboard_status fileclipboard_gnome_files(const unsigned char *data, size_t length,
                                               fileclipboard_result **out_result);
fileclipboard_status fileclipboard_linux_now(void *state, uint64_t *out_ms);

#endif
