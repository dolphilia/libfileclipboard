#include "check.h"
#include "internal.h"

#include <stdbool.h>
#include <string.h>

struct fake {
    fileclipboard_change_token token;
    uint64_t now;
    uint64_t start_id;
    uint64_t ended_id;
    uint64_t queued_id;
    fileclipboard_status queued_status;
    fileclipboard_result *queued_result;
    fileclipboard_presence presence;
    bool connected;
    bool change_on_read;
    bool timeout_on_read;
    size_t reads;
};

static fileclipboard_presence fake_probe(void *state)
{
    return ((struct fake *)state)->presence;
}

static fileclipboard_status fake_token(void *state, fileclipboard_change_token *out_token)
{
    struct fake *fake = state;
    if (!fake->connected) {
        return FILECLIPBOARD_OS_ERROR;
    }
    *out_token = fake->token;
    return FILECLIPBOARD_OK;
}

static fileclipboard_status fake_now(void *state, uint64_t *out_ms)
{
    *out_ms = ((struct fake *)state)->now;
    return FILECLIPBOARD_OK;
}

static fileclipboard_status fake_read(void *state, uint64_t id, uint64_t started_ms,
                                     uint64_t *response_id, fileclipboard_result **out_result)
{
    (void)started_ms;
    struct fake *fake = state;
    fake->start_id = id;
    ++fake->reads;
    if (fake->change_on_read) {
        ++fake->token;
    }
    if (fake->timeout_on_read) {
        fake->now += FILECLIPBOARD_TIMEOUT_MS;
    }
    if (!fake->queued_id) {
        return FILECLIPBOARD_PENDING;
    }
    *response_id = fake->queued_id;
    *out_result = fake->queued_result;
    fake->queued_id = 0;
    fake->queued_result = NULL;
    return fake->queued_status;
}

static void fake_end(void *state, uint64_t id)
{
    ((struct fake *)state)->ended_id = id;
}

static void fake_destroy(void *state)
{
    struct fake *fake = state;
    fake->connected = false;
    fileclipboard_result_free(fake->queued_result);
    fake->queued_result = NULL;
    fake->queued_id = 0;
}

fileclipboard_status fileclipboard_platform_create(fileclipboard_context **out_context)
{
    (void)out_context;
    return FILECLIPBOARD_OS_ERROR;
}

static fileclipboard_context *connect_fake(struct fake *fake)
{
    static const struct fileclipboard_backend backend = {
        .probe = fake_probe,
        .token = fake_token,
        .now = fake_now,
        .read = fake_read,
        .end = fake_end,
        .destroy = fake_destroy
    };
    fileclipboard_context *context = NULL;
    fake->connected = true;
    CHECK(fileclipboard_create_with_backend(&backend, fake, &context) == FILECLIPBOARD_OK);
    return context;
}

static fileclipboard_result *one_path(const char *path)
{
    fileclipboard_result *result = fileclipboard_result_create();
    CHECK(result);
    CHECK(fileclipboard_result_append(result, path, strlen(path)) == FILECLIPBOARD_OK);
    return result;
}

static void queue_response(struct fake *fake, uint64_t id, fileclipboard_status status,
                           fileclipboard_result *result)
{
    if (!fake->connected) {
        fileclipboard_result_free(result);
        return;
    }
    CHECK(!fake->queued_id);
    fake->queued_id = id;
    fake->queued_status = status;
    fake->queued_result = result;
}

static void expect_no_result(fileclipboard_context *context, fileclipboard_status status)
{
    fileclipboard_result *sentinel = fileclipboard_result_create();
    CHECK(sentinel);
    fileclipboard_result *out = sentinel;
    CHECK(fileclipboard_read_take(context, &out) == status);
    CHECK(out == NULL);
    fileclipboard_result_free(sentinel);
}

static void test_empty_and_tokens(void)
{
    struct fake fake = {0};
    fileclipboard_context *context = connect_fake(&fake);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_UNKNOWN);
    fake.presence = FILECLIPBOARD_PRESENCE_NO;
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    fake.presence = FILECLIPBOARD_PRESENCE_YES;
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
    CHECK(fake.reads == 0);

    fileclipboard_change_token before, after;
    CHECK(fileclipboard_get_change_token(context, &before) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_get_change_token(context, &after) == FILECLIPBOARD_OK);
    CHECK(before == after);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_BUSY);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    fileclipboard_result *empty = fileclipboard_result_create();
    CHECK(empty);
    queue_response(&fake, fake.start_id, FILECLIPBOARD_OK, empty);
    expect_no_result(context, FILECLIPBOARD_NO_FILES);
    expect_no_result(context, FILECLIPBOARD_NO_REQUEST);

    fake.presence = FILECLIPBOARD_PRESENCE_NO;
    ++fake.token;
    CHECK(fileclipboard_get_change_token(context, &after) == FILECLIPBOARD_OK);
    CHECK(before != after);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    fileclipboard_destroy(context);
}

static void test_changed_and_timeout(void)
{
    struct fake fake = {0};
    fileclipboard_context *context = connect_fake(&fake);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    queue_response(&fake, fake.start_id, FILECLIPBOARD_OK, one_path("/old"));
    fake.change_on_read = true;
    expect_no_result(context, FILECLIPBOARD_CHANGED);
    fake.change_on_read = false;

    queue_response(&fake, fake.start_id + 1, FILECLIPBOARD_OK, one_path("/uncollected"));
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_BUSY);
    ++fake.token;
    expect_no_result(context, FILECLIPBOARD_CHANGED);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    uint64_t expired = fake.start_id;
    fake.now += FILECLIPBOARD_TIMEOUT_MS - 1;
    expect_no_result(context, FILECLIPBOARD_PENDING);
    ++fake.now;
    expect_no_result(context, FILECLIPBOARD_TIMED_OUT);
    CHECK(fake.ended_id == expired);

    queue_response(&fake, expired, FILECLIPBOARD_OK, one_path("/expired"));
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    queue_response(&fake, fake.start_id, FILECLIPBOARD_OK, one_path("/too-slow"));
    fake.timeout_on_read = true;
    expect_no_result(context, FILECLIPBOARD_TIMED_OUT);
    fake.timeout_on_read = false;

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    queue_response(&fake, fake.start_id, FILECLIPBOARD_OS_ERROR, NULL);
    expect_no_result(context, FILECLIPBOARD_OS_ERROR);
    fileclipboard_destroy(context);
}

static void test_cancellation_and_destroy(void)
{
    struct fake fake = {0};
    fileclipboard_context *context = connect_fake(&fake);
    CHECK(fileclipboard_read_cancel(context) == FILECLIPBOARD_NO_REQUEST);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    uint64_t cancelled = fake.start_id;
    CHECK(fileclipboard_read_cancel(context) == FILECLIPBOARD_OK);
    CHECK(fake.ended_id == cancelled);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_BUSY);
    expect_no_result(context, FILECLIPBOARD_CANCELLED);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fake.start_id != cancelled);
    queue_response(&fake, cancelled, FILECLIPBOARD_OK, one_path("/late"));
    expect_no_result(context, FILECLIPBOARD_PENDING);

    fileclipboard_result *paths = one_path("/日本語 😀");
    CHECK(fileclipboard_result_append(paths, "/e\xcc\x81", 4) == FILECLIPBOARD_OK);
    const char *duplicate = fileclipboard_result_path(paths, 0);
    CHECK(fileclipboard_result_append(paths, duplicate, strlen(duplicate)) == FILECLIPBOARD_OK);
    queue_response(&fake, fake.start_id, FILECLIPBOARD_OK, paths);
    fileclipboard_result *taken = NULL;
    CHECK(fileclipboard_read_take(context, &taken) == FILECLIPBOARD_OK);

    queue_response(&fake, fake.start_id + 1, FILECLIPBOARD_OK, one_path("/uncollected"));
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_cancel(context) == FILECLIPBOARD_OK);
    expect_no_result(context, FILECLIPBOARD_CANCELLED);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    uint64_t destroyed = fake.start_id;
    fileclipboard_destroy(context);
    CHECK(fake.ended_id == destroyed && !fake.connected);
    queue_response(&fake, destroyed, FILECLIPBOARD_OK, one_path("/after-destroy"));
    CHECK(fake.queued_id == 0 && fake.queued_result == NULL);

    struct fake next = {0};
    context = connect_fake(&next);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    expect_no_result(context, FILECLIPBOARD_PENDING);
    fileclipboard_destroy(context);

    CHECK(fileclipboard_result_count(taken) == 3);
    CHECK(strcmp(fileclipboard_result_path(taken, 0), "/日本語 😀") == 0);
    CHECK(strcmp(fileclipboard_result_path(taken, 1), "/e\xcc\x81") == 0);
    CHECK(strcmp(fileclipboard_result_path(taken, 0), fileclipboard_result_path(taken, 2)) == 0);
    CHECK(fileclipboard_result_path(taken, 3) == NULL);
    fileclipboard_result_free(taken);
}

static void test_validation_and_limits(void)
{
    static const struct {
        const char *path;
        size_t length;
    } invalid[] = {
        { "", 0 }, { "/a\0b", 4 }, { "/\x80", 2 }, { "/\xc0\xaf", 3 },
        { "/\xe2\x82", 3 }, { "/\xe0\x80\xaf", 4 },
        { "/\xed\xa0\x80", 4 }, { "/\xf4\x90\x80\x80", 5 },
        { "/\xf0\x90\x80""a", 5 }
    };
    struct fake fake = {0};
    fileclipboard_context *context = connect_fake(&fake);
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    fileclipboard_result *result = one_path("/valid");
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        CHECK(fileclipboard_result_append(result, invalid[i].path, invalid[i].length) ==
              FILECLIPBOARD_INVALID_DATA);
    }
    queue_response(&fake, fake.start_id, FILECLIPBOARD_INVALID_DATA, result);
    expect_no_result(context, FILECLIPBOARD_INVALID_DATA);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    result = fileclipboard_result_create();
    CHECK(result);
    for (size_t i = 0; i < FILECLIPBOARD_MAX_PATHS; ++i) {
        CHECK(fileclipboard_result_append(result, "/", 1) == FILECLIPBOARD_OK);
    }
    CHECK(fileclipboard_result_append(result, "/", 1) == FILECLIPBOARD_LIMIT_EXCEEDED);
    queue_response(&fake, fake.start_id, FILECLIPBOARD_LIMIT_EXCEEDED, result);
    expect_no_result(context, FILECLIPBOARD_LIMIT_EXCEEDED);
    fileclipboard_destroy(context);

    result = fileclipboard_result_create();
    CHECK(result);
    char *path = malloc(FILECLIPBOARD_MAX_PATH_BYTES);
    CHECK(path);
    memset(path, 'x', FILECLIPBOARD_MAX_PATH_BYTES);
    path[0] = '/';
    CHECK(fileclipboard_result_append(result, path, FILECLIPBOARD_MAX_PATH_BYTES) ==
          FILECLIPBOARD_LIMIT_EXCEEDED);
    CHECK(fileclipboard_result_append(result, path, FILECLIPBOARD_MAX_PATH_BYTES - 1) ==
          FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_append(result, "/", 1) == FILECLIPBOARD_LIMIT_EXCEEDED);
    free(path);
    fileclipboard_result_free(result);
}

int main(void)
{
    test_empty_and_tokens();
    test_changed_and_timeout();
    test_cancellation_and_destroy();
    test_validation_and_limits();
    return 0;
}
