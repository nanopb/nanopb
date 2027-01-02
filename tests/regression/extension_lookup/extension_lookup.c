#include <stdio.h>
#include <nanopb/pb_decode.h>
#include "extension_lookup.pb.h"
#include "unittests.h"

int main(void)
{
    int status = 0;
    pb_decode_ctx_t stream;

    {
        /* only_first: 5 */
        const pb_byte_t data[] = {0xa0, 0x06, 0x05};
        OnlyExtensions msg = OnlyExtensions_init_zero;
        pb_extension_t ext = pb_extension_init_zero;
        int32_t value = 0;

        COMMENT("First tag of the extension range");
        ext.type = &only_first;
        ext.dest = &value;
        msg.extensions = &ext;
        pb_init_decode_ctx_for_buffer(&stream, data, sizeof(data));
        TEST(pb_decode(&stream, OnlyExtensions_fields, &msg));
        TEST(ext.found && value == 5);
    }

    {
        /* first_middle: 5 value: 6 */
        const pb_byte_t data[] = {0xb0, 0x09, 0x05, 0xe0, 0x12, 0x06};
        ExtensionsFirst msg = ExtensionsFirst_init_zero;
        pb_extension_t ext = pb_extension_init_zero;
        int32_t value = 0;

        COMMENT("Extension range before the other fields");
        ext.type = &first_middle;
        ext.dest = &value;
        msg.extensions = &ext;
        pb_init_decode_ctx_for_buffer(&stream, data, sizeof(data));
        TEST(pb_decode(&stream, ExtensionsFirst_fields, &msg));
        TEST(ext.found && value == 5);
        TEST(msg.has_value && msg.value == 6);
    }

    {
        /* value1: 5 two_second: 6 value2: 7 */
        const pb_byte_t data[] = {0xe0, 0x12, 0x05, 0x80, 0x19, 0x06, 0xc0, 0x25, 0x07};
        TwoRanges msg = TwoRanges_init_zero;
        pb_extension_t ext = pb_extension_init_zero;
        int32_t value = 0;

        COMMENT("Extension after a field that follows the first range");
        ext.type = &two_second;
        ext.dest = &value;
        msg.extensions = &ext;
        pb_init_decode_ctx_for_buffer(&stream, data, sizeof(data));
        TEST(pb_decode(&stream, TwoRanges_fields, &msg));
        TEST(ext.found && value == 6);
        TEST(msg.has_value1 && msg.value1 == 5);
        TEST(msg.has_value2 && msg.value2 == 7);
    }

    return status;
}
