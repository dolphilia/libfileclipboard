#include <fileclipboard/x11.h>

#include "check.h"

#include <poll.h>
#include <string.h>
#include <xcb/xcb.h>

struct owner {
    xcb_connection_t *connection;
    xcb_window_t window;
    xcb_atom_t clipboard;
    xcb_atom_t targets;
    xcb_atom_t uri_list;
    xcb_atom_t gnome_files;
    xcb_atom_t incr;
};

static const char first_chunk[] = "file:///tmp/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80.txt\r\n";
static const char second_chunk[] = "file:///tmp/my%20folder/\r\n";

static xcb_atom_t intern_atom(xcb_connection_t *connection, const char *name)
{
    xcb_intern_atom_cookie_t cookie = xcb_intern_atom(connection, 0, (uint16_t)strlen(name), name);
    xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(connection, cookie, NULL);
    CHECK(reply);
    xcb_atom_t atom = reply->atom;
    free(reply);
    return atom;
}

static void synchronize(xcb_connection_t *connection)
{
    xcb_get_input_focus_cookie_t cookie = xcb_get_input_focus(connection);
    xcb_get_input_focus_reply_t *reply = xcb_get_input_focus_reply(connection, cookie, NULL);
    CHECK(reply);
    free(reply);
}

static void acquire_selection(const struct owner *owner)
{
    xcb_set_selection_owner(owner->connection, owner->window, owner->clipboard, XCB_CURRENT_TIME);
    synchronize(owner->connection);
}

static xcb_generic_event_t *next_event(xcb_connection_t *connection, uint8_t kind)
{
    for (int i = 0; i < 80; ++i) {
        xcb_generic_event_t *event = xcb_poll_for_event(connection);
        if (event) {
            if ((event->response_type & 0x7f) == kind) {
                return event;
            }
            free(event);
        } else {
            struct pollfd fd = { .fd = xcb_get_file_descriptor(connection), .events = POLLIN };
            CHECK(poll(&fd, 1, 25) >= 0);
        }
    }
    CHECK(0 && "X11 event did not arrive");
    return NULL;
}

static xcb_selection_request_event_t request_for(const struct owner *owner, xcb_atom_t target)
{
    xcb_generic_event_t *event = next_event(owner->connection, XCB_SELECTION_REQUEST);
    xcb_selection_request_event_t request = *(xcb_selection_request_event_t *)event;
    free(event);
    CHECK(request.owner == owner->window && request.selection == owner->clipboard);
    CHECK(request.target == target);
    return request;
}

static void notify(const struct owner *owner, xcb_selection_request_event_t request,
                   xcb_atom_t property)
{
    xcb_selection_notify_event_t event = {
        .response_type = XCB_SELECTION_NOTIFY,
        .time = request.time,
        .requestor = request.requestor,
        .selection = request.selection,
        .target = request.target,
        .property = property
    };
    char wire[32] = {0};
    memcpy(wire, &event, sizeof(event));
    xcb_send_event(owner->connection, 0, request.requestor, 0, wire);
    synchronize(owner->connection);
}

static void set_property(const struct owner *owner, xcb_selection_request_event_t request,
                         xcb_atom_t type, uint8_t format, uint32_t length, const void *data)
{
    xcb_change_property(owner->connection, XCB_PROP_MODE_REPLACE, request.requestor,
                        request.property, type, format, length, data);
}

static void wait_for_delete(const struct owner *owner, xcb_selection_request_event_t request)
{
    for (;;) {
        xcb_generic_event_t *event = next_event(owner->connection, XCB_PROPERTY_NOTIFY);
        const xcb_property_notify_event_t *property = (const xcb_property_notify_event_t *)event;
        int deleted = property->window == request.requestor &&
                      property->atom == request.property && property->state == XCB_PROPERTY_DELETE;
        free(event);
        if (deleted) {
            return;
        }
    }
}

static void expect_no_result(fileclipboard_context *context, fileclipboard_status expected)
{
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(context, &result) == expected);
    CHECK(result == NULL);
}

static void test_incremental(struct owner *owner, fileclipboard_context *context)
{
    acquire_selection(owner);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_UNKNOWN);
    xcb_selection_request_event_t probe = request_for(owner, owner->targets);
    const xcb_atom_t atoms[] = { owner->targets, owner->uri_list };
    set_property(owner, probe, XCB_ATOM_ATOM, 32, 2, atoms);
    notify(owner, probe, probe.property);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    xcb_selection_request_event_t read = request_for(owner, owner->uri_list);
    uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(owner->connection, read.requestor, XCB_CW_EVENT_MASK, &mask);
    uint32_t total = sizeof(first_chunk) + sizeof(second_chunk) - 2;
    set_property(owner, read, owner->incr, 32, 1, &total);
    notify(owner, read, read.property);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    wait_for_delete(owner, read);

    set_property(owner, read, owner->uri_list, 8, sizeof(first_chunk) - 1, first_chunk);
    synchronize(owner->connection);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    wait_for_delete(owner, read);
    set_property(owner, read, owner->uri_list, 8, sizeof(second_chunk) - 1, second_chunk);
    synchronize(owner->connection);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    wait_for_delete(owner, read);
    set_property(owner, read, owner->uri_list, 8, 0, NULL);
    synchronize(owner->connection);

    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 2);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/tmp/日本 🚀.txt") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 1), "/tmp/my folder/") == 0);
    fileclipboard_result_free(result);
}

static void test_cancel_and_replace(struct owner *owner, fileclipboard_context *context)
{
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    xcb_selection_request_event_t old = request_for(owner, owner->uri_list);
    CHECK(fileclipboard_read_cancel(context) == FILECLIPBOARD_OK);
    expect_no_result(context, FILECLIPBOARD_CANCELLED);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    xcb_selection_request_event_t current = request_for(owner, owner->uri_list);
    CHECK(current.requestor != old.requestor);
    notify(owner, old, XCB_NONE);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    set_property(owner, current, owner->uri_list, 8, sizeof(first_chunk) - 1, first_chunk);
    notify(owner, current, current.property);

    fileclipboard_change_token before, after;
    CHECK(fileclipboard_get_change_token(context, &before) == FILECLIPBOARD_OK);
    acquire_selection(owner);
    CHECK(fileclipboard_get_change_token(context, &after) == FILECLIPBOARD_OK);
    CHECK(before != after);
    expect_no_result(context, FILECLIPBOARD_CHANGED);

    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_UNKNOWN);
    xcb_selection_request_event_t probe = request_for(owner, owner->targets);
    const xcb_atom_t plain_text = intern_atom(owner->connection, "UTF8_STRING");
    set_property(owner, probe, XCB_ATOM_ATOM, 32, 1, &plain_text);
    notify(owner, probe, probe.property);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    expect_no_result(context, FILECLIPBOARD_NO_FILES);

    acquire_selection(owner);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    probe = request_for(owner, owner->targets);
    set_property(owner, probe, XCB_ATOM_ATOM, 32, 1, &plain_text);
    notify(owner, probe, probe.property);
    expect_no_result(context, FILECLIPBOARD_NO_FILES);
}

static void test_gnome_fallback(struct owner *owner, fileclipboard_context *context)
{
    acquire_selection(owner);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    xcb_selection_request_event_t probe = request_for(owner, owner->targets);
    notify(owner, probe, XCB_NONE);
    expect_no_result(context, FILECLIPBOARD_PENDING);

    xcb_selection_request_event_t uri = request_for(owner, owner->uri_list);
    notify(owner, uri, XCB_NONE);
    expect_no_result(context, FILECLIPBOARD_PENDING);

    xcb_selection_request_event_t gnome = request_for(owner, owner->gnome_files);
    CHECK(gnome.requestor != uri.requestor);
    static const char payload[] = "copy\nfile:///tmp/fallback%20file\n";
    set_property(owner, gnome, owner->gnome_files, 8, sizeof(payload) - 1, payload);
    notify(owner, gnome, gnome.property);
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 1);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/tmp/fallback file") == 0);
    fileclipboard_result_free(result);
}

static void test_timeout(struct owner *owner, fileclipboard_context *context)
{
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    xcb_selection_request_event_t expired = request_for(owner, owner->uri_list);
    fileclipboard_result *result = NULL;
    fileclipboard_status status;
    do {
        struct pollfd fd = { .fd = fileclipboard_x11_get_fd(context), .events = POLLIN };
        CHECK(poll(&fd, 1, 50) >= 0);
        status = fileclipboard_read_take(context, &result);
    } while (status == FILECLIPBOARD_PENDING);
    CHECK(status == FILECLIPBOARD_TIMED_OUT && !result);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    xcb_selection_request_event_t current = request_for(owner, owner->uri_list);
    CHECK(current.requestor != expired.requestor);
    notify(owner, expired, XCB_NONE);
    set_property(owner, current, owner->uri_list, 8, sizeof(first_chunk) - 1, first_chunk);
    notify(owner, current, current.property);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    fileclipboard_result_free(result);
}

int main(void)
{
    struct owner owner = {0};
    owner.connection = xcb_connect(NULL, NULL);
    CHECK(!xcb_connection_has_error(owner.connection));
    xcb_window_t root = xcb_setup_roots_iterator(xcb_get_setup(owner.connection)).data->root;
    owner.window = xcb_generate_id(owner.connection);
    xcb_create_window(owner.connection, XCB_COPY_FROM_PARENT, owner.window, root, 0, 0, 1, 1, 0,
                      XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0, NULL);
    owner.clipboard = intern_atom(owner.connection, "CLIPBOARD");
    owner.targets = intern_atom(owner.connection, "TARGETS");
    owner.uri_list = intern_atom(owner.connection, "text/uri-list");
    owner.gnome_files = intern_atom(owner.connection, "x-special/gnome-copied-files");
    owner.incr = intern_atom(owner.connection, "INCR");

    fileclipboard_context *context;
    CHECK(fileclipboard_x11_create(NULL, &context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_x11_get_fd(context) >= 0);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    test_incremental(&owner, context);
    test_cancel_and_replace(&owner, context);
    test_gnome_fallback(&owner, context);
    test_timeout(&owner, context);
    fileclipboard_destroy(context);
    xcb_disconnect(owner.connection);
    return 0;
}
