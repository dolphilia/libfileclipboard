#import "macos.h"

#include "check.h"
#include <string.h>

static NSPasteboardItem *item_with_url(NSString *value)
{
    NSPasteboardItem *item = [[NSPasteboardItem alloc] init];
    CHECK([item setString:value forType:NSPasteboardTypeFileURL]);
    return item;
}

static void expect_read_status(fileclipboard_context *context, fileclipboard_status expected)
{
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    fileclipboard_status status = fileclipboard_read_take(context, &result);
    if (status != expected) {
        fprintf(stderr, "read returned %d, expected %d\n", (int)status, (int)expected);
    }
    CHECK(status == expected && result == NULL);
}

static void test_pasteboard(NSPasteboard *board, fileclipboard_context *context)
{
    [board clearContents];
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    expect_read_status(context, FILECLIPBOARD_NO_FILES);

    fileclipboard_change_token empty, files, text;
    CHECK(fileclipboard_get_change_token(context, &empty) == FILECLIPBOARD_OK);

    NSPasteboardItem *web_url = [[NSPasteboardItem alloc] init];
    CHECK([web_url setString:@"https://example.com/file" forType:NSPasteboardTypeURL]);
    NSString *first_url = @"file:///missing/%E6%97%A5%E6%9C%AC%20%F0%9F%9A%80%25%3B%23";
    NSString *second_url = @"file://localhost/missing/e%CC%81%20folder/";
    [board clearContents];
    CHECK(([board writeObjects:@[web_url, item_with_url(first_url), item_with_url(second_url),
                                 item_with_url(first_url)]]));
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
    CHECK(fileclipboard_get_change_token(context, &files) == FILECLIPBOARD_OK);
    CHECK(empty != files);

    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 3);
    CHECK(strcmp(fileclipboard_result_path(result, 0), "/missing/日本 🚀%;#") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 1), "/missing/e\xcc\x81 folder/") == 0);
    CHECK(strcmp(fileclipboard_result_path(result, 2), fileclipboard_result_path(result, 0)) == 0);
    fileclipboard_result_free(result);

    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    [board clearContents];
    CHECK([board setString:@"text" forType:NSPasteboardTypeString]);
    CHECK(fileclipboard_get_change_token(context, &text) == FILECLIPBOARD_OK);
    CHECK(files != text);
    CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_NO);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_CHANGED);
    CHECK(result == NULL);
    expect_read_status(context, FILECLIPBOARD_NO_FILES);

    for (NSString *bad in @[@"file:///tmp/bad%00suffix", @"file:///tmp/%FF",
                             @"file:///tmp/%GG", @"file:relative", @"https://example.com/file",
                             @"file://example.com/share/foo", @"file:///tmp/score#1"]) {
        [board clearContents];
        CHECK(([board writeObjects:@[item_with_url(first_url), item_with_url(bad)]]));
        CHECK(fileclipboard_probe(context) == FILECLIPBOARD_PRESENCE_YES);
        expect_read_status(context, FILECLIPBOARD_INVALID_DATA);
    }

    static const unsigned char invalid_utf8[] = "file:///invalid/\xff";
    NSPasteboardItem *bad_data = [[NSPasteboardItem alloc] init];
    CHECK([bad_data setData:[NSData dataWithBytes:invalid_utf8 length:sizeof(invalid_utf8) - 1]
                    forType:NSPasteboardTypeFileURL]);
    [board clearContents];
    CHECK([board writeObjects:@[bad_data]]);
    expect_read_status(context, FILECLIPBOARD_INVALID_DATA);

    NSPasteboardItem *oversize = [[NSPasteboardItem alloc] init];
    NSUInteger first_length = [first_url lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
    CHECK([oversize setData:[NSMutableData dataWithLength:FILECLIPBOARD_MAX_RECEIVE_BYTES -
                                                        first_length + 1]
                    forType:NSPasteboardTypeFileURL]);
    [board clearContents];
    CHECK(([board writeObjects:@[item_with_url(first_url), oversize]]));
    expect_read_status(context, FILECLIPBOARD_LIMIT_EXCEEDED);
}

static void test_file_reference(NSPasteboard *board, fileclipboard_context *context)
{
    NSURL *temporary = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
    NSURL *directory = [temporary URLByAppendingPathComponent:NSUUID.UUID.UUIDString
                                                  isDirectory:YES];
    NSFileManager *manager = NSFileManager.defaultManager;
    CHECK([manager createDirectoryAtURL:directory withIntermediateDirectories:NO
                             attributes:nil error:NULL]);
    NSURL *file = [directory URLByAppendingPathComponent:@"日本語 🚀.txt"];
    CHECK([@"fixture" writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:NULL]);

    NSURL *reference = file.fileReferenceURL;
    CHECK(reference.isFileReferenceURL);
    [board clearContents];
    CHECK([board writeObjects:@[item_with_url(reference.absoluteString)]]);
    fileclipboard_result *result = NULL;
    CHECK(fileclipboard_read_start(context) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_read_take(context, &result) == FILECLIPBOARD_OK);
    CHECK(fileclipboard_result_count(result) == 1);
    CHECK(strcmp(fileclipboard_result_path(result, 0), reference.path.UTF8String) == 0);
    CHECK([@(fileclipboard_result_path(result, 0)).lastPathComponent isEqualToString:@"日本語 🚀.txt"]);
    fileclipboard_result_free(result);
    CHECK([manager removeItemAtURL:directory error:NULL]);
}

int main(void)
{
    @autoreleasepool {
        NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName];
        fileclipboard_context *context = NULL;
        CHECK(fileclipboard_macos_create(board, &context) == FILECLIPBOARD_OK);
        test_pasteboard(board, context);
        test_file_reference(board, context);
        fileclipboard_destroy(context);
        [board releaseGlobally];
    }
    return 0;
}
