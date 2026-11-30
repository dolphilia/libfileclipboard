#include <fileclipboard/wayland.h>
#include <wayland-client.h>
#include <wayland-server.h>

#include "check.h"

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

struct fixture {
    struct wl_display *server;
    struct wl_display *client;
    struct wl_client *peer;
    struct wl_resource *server_device;
    struct wl_data_device *client_device;
    struct wl_data_offer *offer;
    struct wl_data_offer *announced;
    unsigned int announced_formats;
    const char *expected_mime;
    int write_fd;
    fileclipboard_context *context;
};

static void destroy_offer(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    wl_resource_destroy(resource);
}

static void receive_offer(struct wl_client *client, struct wl_resource *resource,
                          const char *mime, int32_t fd)
{
    (void)client;
    struct fixture *fixture = wl_resource_get_user_data(resource);
    CHECK(strcmp(mime, fixture->expected_mime) == 0 && fixture->write_fd == -1);
    fixture->write_fd = fd;
}

static const struct wl_data_offer_interface server_offer = {
    .receive = receive_offer,
    .destroy = destroy_offer
};

static void bind_device(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
    struct fixture *fixture = data;
    fixture->server_device = wl_resource_create(client, &wl_data_device_interface, (int)version, id);
    CHECK(fixture->server_device);
}

static void offer_mime(void *data, struct wl_data_offer *offer, const char *mime)
{
    struct fixture *fixture = data;
    CHECK(offer == fixture->announced);
    if (strcmp(mime, "text/uri-list") == 0) {
        fixture->announced_formats |= FILECLIPBOARD_WAYLAND_URI_LIST;
    } else if (strcmp(mime, "x-special/gnome-copied-files") == 0) {
        fixture->announced_formats |= FILECLIPBOARD_WAYLAND_GNOME_FILES;
    }
}

static const struct wl_data_offer_listener offer_listener = { .offer = offer_mime };

static void data_offer(void *data, struct wl_data_device *device, struct wl_data_offer *offer)
{
    (void)device;
    struct fixture *fixture = data;
    fixture->announced = offer;
    fixture->announced_formats = 0;
    CHECK(wl_data_offer_add_listener(offer, &offer_listener, fixture) == 0);
}

static void selection(void *data, struct wl_data_device *device, struct wl_data_offer *offer)
{
    (void)device;
    struct fixture *fixture = data;
    CHECK(!offer || offer == fixture->announced);
    CHECK(fileclipboard_wayland_set_selection(fixture->context, offer,
          offer ? fixture->announced_formats : 0) == FILECLIPBOARD_OK);
    if (fixture->offer) {
        wl_data_offer_destroy(fixture->offer);
    }
    fixture->offer = offer;
}

static const struct wl_data_device_listener device_listener = { .data_offer = data_offer,
                                                                .selection = selection };

static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
                   uint32_t version)
{
    (void)version;
    struct fixture *fixture = data;
    if (strcmp(interface, wl_data_device_interface.name) == 0) {
        fixture->client_device = wl_registry_bind(registry, name, &wl_data_device_interface, 1);
        CHECK(fixture->client_device);
        CHECK(wl_data_device_add_listener(fixture->client_device, &device_listener, fixture) == 0);
    }
}

static void global_remove(void *data, struct wl_registry *registry, uint32_t name)
{
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = global,
    .global_remove = global_remove
};

static void dispatch_server(struct fixture *fixture)
{
    CHECK(wl_display_flush(fixture->client) >= 0);
    CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(fixture->server), 0) == 0);
    wl_display_flush_clients(fixture->server);
}

static void advertise(struct fixture *fixture, const char *mime)
{
    struct wl_resource *offer = NULL;
    fixture->expected_mime = mime;
    if (mime) {
        offer = wl_resource_create(fixture->peer, &wl_data_offer_interface, 1, 0);
        CHECK(offer);
        wl_resource_set_implementation(offer, &server_offer, fixture, NULL);
        wl_data_device_send_data_offer(fixture->server_device, offer);
        wl_data_offer_send_offer(offer, mime);
    }
    wl_data_device_send_selection(fixture->server_device, offer);
    wl_display_flush_clients(fixture->server);
    CHECK(wl_display_dispatch(fixture->client) > 0);
}

static void write_data(struct fixture *fixture, const char *data)
{
    size_t length = strlen(data);
    CHECK(write(fixture->write_fd, data, length) == (ssize_t)length);
    close(fixture->write_fd);
    fixture->write_fd = -1;
}

static void test_gnome_offer(struct fixture *fixture)
{
    fileclipboard_context *context = fixture->context;
    advertise(fixture, "x-special/gnome-copied-files");
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    dispatch_server(fixture);
    write_data(fixture, "copy\nfile:///tmp/fallback%20file");
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 1);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/tmp/fallback file") == 0);
    fileclipboard_result_free(result);
}

static void expect_no_result(struct fixture *fixture, fileclipboard_status expected)
{
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(fixture->context, &result) == expected && !result);
}

static void test_transfer(struct fixture *fixture)
{
    fileclipboard_context *context = fixture->context;
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_UNKNOWN);
    advertise(fixture, "text/uri-list");
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_wayland_get_fd(context) >= 0);
    dispatch_server(fixture);
    CHECK(fixture->write_fd >= 0);
    expect_no_result(fixture, FILECLIPBOARD_PENDING);
    write_data(fixture, "file:///tmp/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80.txt\r\n"
                        "file:///tmp/my%20folder/\r\n"
                        "file:///tmp/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80.txt\r\n");
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_wayland_get_fd(context) == -1);
    CHECK(fileclipboard_result_count(result) == 3);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/tmp/日本 🚀.txt") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 1), "/tmp/my folder/") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 2), fileclipboard_result_path(result, 0)) == 0);
    fileclipboard_result_free(result);
}

static void test_replace_and_cancel(struct fixture *fixture)
{
    fileclipboard_context *context = fixture->context;
    fileclipboard_change_token before, after;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    dispatch_server(fixture);
    CHECK(fileclipboard_get_change_token(context, &before) == FILECLIPBOARD_OK);
    advertise(fixture, "text/plain");
    CHECK(fileclipboard_get_change_token(context, &after) == FILECLIPBOARD_OK);
    CHECK(before != after);
    expect_no_result(fixture, FILECLIPBOARD_CHANGED);
    CHECK(write(fixture->write_fd, "x", 1) == -1 && errno == EPIPE);
    close(fixture->write_fd);
    fixture->write_fd = -1;

    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    expect_no_result(fixture, FILECLIPBOARD_NO_FILES);

    advertise(fixture, "text/uri-list");
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    dispatch_server(fixture);
    CHECK(fileclipboard_read_cancel(context) == FILECLIPBOARD_OK);
    expect_no_result(fixture, FILECLIPBOARD_CANCELLED);
    CHECK(write(fixture->write_fd, "x", 1) == -1 && errno == EPIPE);
    close(fixture->write_fd);
    fixture->write_fd = -1;
    CHECK(fileclipboard_wayland_selection_lost(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_UNKNOWN);
}

int main(void)
{
    CHECK(signal(SIGPIPE, SIG_IGN) != SIG_ERR);
    struct fixture fixture = { .write_fd = -1 };
    fixture.server = wl_display_create();
    CHECK(fixture.server);
    CHECK(wl_global_create(fixture.server, &wl_data_device_interface, 1, &fixture, bind_device));

    int sockets[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    fixture.peer = wl_client_create(fixture.server, sockets[0]);
    CHECK(fixture.peer);
    fixture.client = wl_display_connect_to_fd(sockets[1]);
    CHECK(fixture.client);
    CHECK(fileclipboard_wayland_create(fixture.client, &fixture.context) == FILECLIPBOARD_OK);

    struct wl_registry *registry = wl_display_get_registry(fixture.client);
    CHECK(wl_registry_add_listener(registry, &registry_listener, &fixture) == 0);
    dispatch_server(&fixture);
    CHECK(wl_display_dispatch(fixture.client) > 0);
    dispatch_server(&fixture);
    CHECK(fixture.client_device && fixture.server_device);

    test_transfer(&fixture);
    test_replace_and_cancel(&fixture);
    test_gnome_offer(&fixture);

    fileclipboard_destroy(fixture.context);
    wl_data_offer_destroy(fixture.offer);
    wl_data_device_destroy(fixture.client_device);
    wl_registry_destroy(registry);
    wl_display_disconnect(fixture.client);
    wl_display_destroy_clients(fixture.server);
    wl_display_destroy(fixture.server);
    return 0;
}
