#include <fileclipboard/x11.h>

#include "linux.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>
#include <xcb/xfixes.h>

enum transfer_phase {
    TRANSFER_IDLE,
    TRANSFER_WAIT_NOTIFY,
    TRANSFER_INCREMENTAL,
    TRANSFER_DONE
};

struct x11_transfer {
    xcb_window_t window;
    xcb_atom_t target;
    enum transfer_phase phase;
    fileclipboard_status status;
    uint32_t minimum_size;
    struct fileclipboard_buffer buffer;
};

struct x11_clipboard {
    xcb_connection_t *connection;
    xcb_window_t root;
    xcb_window_t listener;
    xcb_window_t owner;
    xcb_atom_t clipboard;
    xcb_atom_t targets;
    xcb_atom_t uri_list;
    xcb_atom_t gnome_files;
    xcb_atom_t file_target;
    xcb_atom_t incr;
    xcb_atom_t property;
    uint8_t fixes_event;
    fileclipboard_change_token token;
    struct x11_transfer probe;
    struct x11_transfer read;
    uint64_t probe_started;
    bool probe_finished;
    fileclipboard_presence presence;
};

static xcb_window_t new_window(struct x11_clipboard *clipboard, uint32_t events)
{
    xcb_window_t id = xcb_generate_id(clipboard->connection);
    if (id == (xcb_window_t)-1) {
        return XCB_NONE;
    }
    xcb_create_window(clipboard->connection, XCB_COPY_FROM_PARENT, id, clipboard->root,
                      0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
                      XCB_CW_EVENT_MASK, &events);
    return id;
}

static void clear_transfer(struct x11_clipboard *clipboard, struct x11_transfer *transfer)
{
    if (transfer->window) {
        xcb_destroy_window(clipboard->connection, transfer->window);
        xcb_flush(clipboard->connection);
    }
    fileclipboard_buffer_clear(&transfer->buffer);
    *transfer = (struct x11_transfer){0};
}

static fileclipboard_status start_transfer(struct x11_clipboard *clipboard,
                                          struct x11_transfer *transfer, xcb_atom_t target)
{
    transfer->window = new_window(clipboard, XCB_EVENT_MASK_PROPERTY_CHANGE);
    if (!transfer->window) {
        return FILECLIPBOARD_OS_ERROR;
    }
    transfer->target = target;
    transfer->phase = TRANSFER_WAIT_NOTIFY;
    xcb_convert_selection(clipboard->connection, transfer->window, clipboard->clipboard,
                          target, clipboard->property, XCB_CURRENT_TIME);
    return xcb_flush(clipboard->connection) > 0 ? FILECLIPBOARD_OK : FILECLIPBOARD_OS_ERROR;
}

static void finish_transfer(struct x11_transfer *transfer, fileclipboard_status status)
{
    transfer->phase = TRANSFER_DONE;
    transfer->status = status;
}

static void read_property(struct x11_clipboard *clipboard, struct x11_transfer *transfer)
{
    bool incremental = transfer->phase == TRANSFER_INCREMENTAL;
    xcb_get_property_cookie_t cookie = xcb_get_property(
        clipboard->connection, true, transfer->window, clipboard->property,
        XCB_GET_PROPERTY_TYPE_ANY, 0, FILECLIPBOARD_MAX_RECEIVE_BYTES / 4);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(clipboard->connection, cookie, NULL);
    if (!reply) {
        finish_transfer(transfer, FILECLIPBOARD_OS_ERROR);
        return;
    }

    fileclipboard_status status = FILECLIPBOARD_OK;
    size_t length = (size_t)xcb_get_property_value_length(reply);
    const void *value = xcb_get_property_value(reply);
    xcb_atom_t expected = transfer->target == clipboard->targets ? XCB_ATOM_ATOM : transfer->target;
    uint8_t format = expected == XCB_ATOM_ATOM ? 32 : 8;
    if (reply->bytes_after) {
        status = FILECLIPBOARD_LIMIT_EXCEEDED;
    } else if (!incremental && reply->type == clipboard->incr) {
        uint32_t size = 0;
        if (reply->format != 32 || length != sizeof(size)) {
            status = FILECLIPBOARD_INVALID_DATA;
        } else {
            memcpy(&size, value, sizeof(size));
            if (size > FILECLIPBOARD_MAX_RECEIVE_BYTES) {
                status = FILECLIPBOARD_LIMIT_EXCEEDED;
            } else {
                transfer->minimum_size = size;
                transfer->phase = TRANSFER_INCREMENTAL;
                free(reply);
                return;
            }
        }
    } else if (reply->type != expected || reply->format != format) {
        status = FILECLIPBOARD_INVALID_DATA;
    } else {
        status = fileclipboard_buffer_append(&transfer->buffer, value, length);
        if (status == FILECLIPBOARD_OK && incremental && length != 0) {
            free(reply);
            return;
        }
        if (status == FILECLIPBOARD_OK && incremental &&
            transfer->buffer.size < transfer->minimum_size) {
            status = FILECLIPBOARD_INVALID_DATA;
        }
    }
    free(reply);
    finish_transfer(transfer, status);
}

static void receive_selection(struct x11_clipboard *clipboard, struct x11_transfer *transfer,
                              const xcb_selection_notify_event_t *event)
{
    if (transfer->phase != TRANSFER_WAIT_NOTIFY || event->requestor != transfer->window ||
        event->selection != clipboard->clipboard || event->target != transfer->target) {
        return;
    }
    if (event->property == clipboard->property) {
        read_property(clipboard, transfer);
    } else if (event->property == XCB_NONE) {
        fileclipboard_status status = FILECLIPBOARD_NO_FILES;
        if (transfer == &clipboard->read && transfer->target == clipboard->file_target) {
            status = FILECLIPBOARD_OS_ERROR;
        }
        finish_transfer(transfer, status);
    } else {
        finish_transfer(transfer, FILECLIPBOARD_INVALID_DATA);
    }
}

static void receive_property(struct x11_clipboard *clipboard, struct x11_transfer *transfer,
                             const xcb_property_notify_event_t *event)
{
    if (transfer->phase == TRANSFER_INCREMENTAL && event->window == transfer->window &&
        event->atom == clipboard->property && event->state == XCB_PROPERTY_NEW_VALUE) {
        read_property(clipboard, transfer);
    }
}

static void update_owner(struct x11_clipboard *clipboard,
                         const xcb_xfixes_selection_notify_event_t *event)
{
    if (event->window == clipboard->listener && event->selection == clipboard->clipboard) {
        clipboard->owner = event->owner;
        clipboard->file_target = XCB_NONE;
        ++clipboard->token;
        clipboard->presence = clipboard->owner ? FILECLIPBOARD_PRESENCE_UNKNOWN
                                               : FILECLIPBOARD_PRESENCE_NO;
        clipboard->probe_finished = false;
        clear_transfer(clipboard, &clipboard->probe);
    }
}

static void collect_probe(struct x11_clipboard *clipboard)
{
    struct x11_transfer *probe = &clipboard->probe;
    if (probe->phase == TRANSFER_IDLE) {
        return;
    }
    if (probe->phase == TRANSFER_DONE && probe->status == FILECLIPBOARD_OK) {
        clipboard->presence = FILECLIPBOARD_PRESENCE_NO;
        for (size_t i = 0; i < probe->buffer.size; i += sizeof(xcb_atom_t)) {
            xcb_atom_t atom;
            memcpy(&atom, probe->buffer.data + i, sizeof(atom));
            if (atom == clipboard->uri_list) {
                clipboard->file_target = atom;
                break;
            }
            if (atom == clipboard->gnome_files) {
                clipboard->file_target = atom;
            }
        }
        if (clipboard->file_target) {
            clipboard->presence = FILECLIPBOARD_PRESENCE_YES;
        }
    } else if (probe->phase != TRANSFER_DONE) {
        uint64_t now;
        if (fileclipboard_linux_now(NULL, &now) == FILECLIPBOARD_OK &&
            now - clipboard->probe_started < FILECLIPBOARD_TIMEOUT_MS) {
            return;
        }
    }
    clipboard->probe_finished = true;
    clear_transfer(clipboard, probe);
}

static fileclipboard_status x11_dispatch(struct x11_clipboard *clipboard)
{
    xcb_generic_event_t *event;
    while ((event = xcb_poll_for_event(clipboard->connection))) {
        uint8_t type = event->response_type & 0x7f;
        if (type == clipboard->fixes_event && event->response_type == type) {
            update_owner(clipboard, (const xcb_xfixes_selection_notify_event_t *)event);
        } else if (type == XCB_SELECTION_NOTIFY) {
            const xcb_selection_notify_event_t *selection = (const xcb_selection_notify_event_t *)event;
            receive_selection(clipboard, &clipboard->probe, selection);
            receive_selection(clipboard, &clipboard->read, selection);
        } else if (type == XCB_PROPERTY_NOTIFY) {
            const xcb_property_notify_event_t *property = (const xcb_property_notify_event_t *)event;
            receive_property(clipboard, &clipboard->probe, property);
            receive_property(clipboard, &clipboard->read, property);
        }
        free(event);
    }
    collect_probe(clipboard);
    return xcb_connection_has_error(clipboard->connection) ? FILECLIPBOARD_OS_ERROR : FILECLIPBOARD_OK;
}

static fileclipboard_status ensure_probe(struct x11_clipboard *clipboard)
{
    if (!clipboard->owner || clipboard->probe_finished || clipboard->probe.phase != TRANSFER_IDLE) {
        return FILECLIPBOARD_OK;
    }
    fileclipboard_status status = fileclipboard_linux_now(NULL, &clipboard->probe_started);
    if (status == FILECLIPBOARD_OK) {
        status = start_transfer(clipboard, &clipboard->probe, clipboard->targets);
        if (status != FILECLIPBOARD_OK) {
            clear_transfer(clipboard, &clipboard->probe);
        }
    }
    return status;
}

static fileclipboard_presence x11_probe(void *state)
{
    struct x11_clipboard *clipboard = state;
    if (x11_dispatch(clipboard) != FILECLIPBOARD_OK || ensure_probe(clipboard) != FILECLIPBOARD_OK) {
        return FILECLIPBOARD_PRESENCE_UNKNOWN;
    }
    return clipboard->presence;
}

static fileclipboard_status x11_token(void *state, fileclipboard_change_token *out_token)
{
    struct x11_clipboard *clipboard = state;
    fileclipboard_status status = x11_dispatch(clipboard);
    if (status == FILECLIPBOARD_OK) {
        *out_token = clipboard->token;
    }
    return status;
}

static fileclipboard_status request_paths(struct x11_clipboard *clipboard, xcb_atom_t target)
{
    fileclipboard_status status = start_transfer(clipboard, &clipboard->read, target);
    return status == FILECLIPBOARD_OK ? FILECLIPBOARD_PENDING : status;
}

static fileclipboard_status x11_read(void *state, uint64_t request_id, uint64_t started_ms,
                                    uint64_t *response_id, fileclipboard_result **out_result)
{
    (void)started_ms;
    struct x11_clipboard *clipboard = state;
    struct x11_transfer *read = &clipboard->read;
    *response_id = request_id;
    if (read->phase == TRANSFER_IDLE) {
        if (clipboard->presence == FILECLIPBOARD_PRESENCE_NO) {
            return FILECLIPBOARD_NO_FILES;
        }
        if (!clipboard->probe_finished) {
            fileclipboard_status status = ensure_probe(clipboard);
            return status == FILECLIPBOARD_OK ? FILECLIPBOARD_PENDING : status;
        }
        return request_paths(clipboard, clipboard->file_target ? clipboard->file_target
                                                               : clipboard->uri_list);
    }
    if (read->phase != TRANSFER_DONE) {
        return FILECLIPBOARD_PENDING;
    }
    if (read->status == FILECLIPBOARD_NO_FILES && read->target == clipboard->uri_list &&
        clipboard->presence != FILECLIPBOARD_PRESENCE_NO) {
        clear_transfer(clipboard, read);
        return request_paths(clipboard, clipboard->gnome_files);
    }
    if (read->status != FILECLIPBOARD_OK) {
        return read->status;
    }
    if (read->target == clipboard->gnome_files) {
        return fileclipboard_gnome_files(read->buffer.data, read->buffer.size, out_result);
    }
    return fileclipboard_uri_list(read->buffer.data, read->buffer.size, out_result);
}

static void x11_end(void *state, uint64_t request_id)
{
    (void)request_id;
    struct x11_clipboard *clipboard = state;
    clear_transfer(clipboard, &clipboard->read);
}

static void x11_destroy(void *state)
{
    struct x11_clipboard *clipboard = state;
    fileclipboard_buffer_clear(&clipboard->probe.buffer);
    fileclipboard_buffer_clear(&clipboard->read.buffer);
    xcb_disconnect(clipboard->connection);
    free(clipboard);
}

static bool initialize_atoms(struct x11_clipboard *clipboard)
{
    const char *names[] = { "CLIPBOARD", "TARGETS", FILECLIPBOARD_URI_LIST, FILECLIPBOARD_GNOME_FILES,
                            "INCR", "FILECLIPBOARD" };
    xcb_atom_t *atoms[] = { &clipboard->clipboard, &clipboard->targets, &clipboard->uri_list,
                           &clipboard->gnome_files, &clipboard->incr, &clipboard->property };
    xcb_intern_atom_cookie_t cookies[sizeof(names) / sizeof(names[0])];
    for (size_t i = 0; i < sizeof(cookies) / sizeof(cookies[0]); ++i) {
        cookies[i] = xcb_intern_atom(clipboard->connection, false, (uint16_t)strlen(names[i]), names[i]);
    }
    for (size_t i = 0; i < sizeof(cookies) / sizeof(cookies[0]); ++i) {
        xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(clipboard->connection, cookies[i], NULL);
        if (!reply) {
            return false;
        }
        *atoms[i] = reply->atom;
        free(reply);
    }
    return true;
}

static bool initialize_listener(struct x11_clipboard *clipboard)
{
    xcb_connection_t *connection = clipboard->connection;
    const xcb_query_extension_reply_t *fixes = xcb_get_extension_data(connection, &xcb_xfixes_id);
    if (!fixes || !fixes->present) {
        return false;
    }
    clipboard->fixes_event = fixes->first_event + XCB_XFIXES_SELECTION_NOTIFY;
    xcb_xfixes_query_version_cookie_t version_cookie = xcb_xfixes_query_version(connection, 2, 0);
    xcb_xfixes_query_version_reply_t *version = xcb_xfixes_query_version_reply(
        connection, version_cookie, NULL);
    bool supported = version && version->major_version >= 2;
    free(version);
    if (!supported) {
        return false;
    }

    clipboard->listener = new_window(clipboard, 0);
    if (!clipboard->listener) {
        return false;
    }
    xcb_void_cookie_t selected = xcb_xfixes_select_selection_input_checked(
        connection, clipboard->listener, clipboard->clipboard,
        XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
        XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
        XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE);
    xcb_generic_error_t *error = xcb_request_check(connection, selected);
    if (error) {
        free(error);
        return false;
    }

    xcb_get_selection_owner_cookie_t owner_cookie = xcb_get_selection_owner(connection,
                                                                             clipboard->clipboard);
    xcb_get_selection_owner_reply_t *owner = xcb_get_selection_owner_reply(connection,
                                                                         owner_cookie, NULL);
    if (!owner) {
        return false;
    }
    clipboard->owner = owner->owner;
    clipboard->presence = owner->owner ? FILECLIPBOARD_PRESENCE_UNKNOWN : FILECLIPBOARD_PRESENCE_NO;
    free(owner);
    return true;
}

static const struct fileclipboard_backend x11_backend = {
    .probe = x11_probe,
    .token = x11_token,
    .now = fileclipboard_linux_now,
    .read = x11_read,
    .end = x11_end,
    .destroy = x11_destroy
};

fileclipboard_status fileclipboard_x11_create(const char *display_name,
                                              fileclipboard_context **out_context)
{
    if (!out_context) {
        return FILECLIPBOARD_INVALID_ARGUMENT;
    }
    *out_context = NULL;
    struct x11_clipboard *clipboard = calloc(1, sizeof(*clipboard));
    if (!clipboard) {
        return FILECLIPBOARD_OUT_OF_MEMORY;
    }
    int screen_index;
    clipboard->connection = xcb_connect(display_name, &screen_index);
    if (xcb_connection_has_error(clipboard->connection)) {
        x11_destroy(clipboard);
        return FILECLIPBOARD_OS_ERROR;
    }
    xcb_screen_iterator_t screen = xcb_setup_roots_iterator(xcb_get_setup(clipboard->connection));
    while (screen_index-- > 0 && screen.rem) {
        xcb_screen_next(&screen);
    }
    if (!screen.rem) {
        x11_destroy(clipboard);
        return FILECLIPBOARD_OS_ERROR;
    }
    clipboard->root = screen.data->root;
    if (!initialize_atoms(clipboard) || !initialize_listener(clipboard)) {
        x11_destroy(clipboard);
        return FILECLIPBOARD_OS_ERROR;
    }
    fileclipboard_status status =
        fileclipboard_create_with_backend(&x11_backend, clipboard, out_context);
    if (status != FILECLIPBOARD_OK) {
        x11_destroy(clipboard);
    }
    return status;
}

int fileclipboard_x11_get_fd(fileclipboard_context *context)
{
    struct x11_clipboard *clipboard = fileclipboard_backend_state(context, &x11_backend);
    return clipboard ? xcb_get_file_descriptor(clipboard->connection) : -1;
}

fileclipboard_status fileclipboard_x11_dispatch(fileclipboard_context *context)
{
    struct x11_clipboard *clipboard = fileclipboard_backend_state(context, &x11_backend);
    return clipboard ? x11_dispatch(clipboard) : FILECLIPBOARD_INVALID_ARGUMENT;
}
