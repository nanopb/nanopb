/* Decode and encode arrays of bytes fields that have padding between the entries. */

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_decode.h>
#include <nanopb/pb_encode.h>
#include "test.pb.h"
#include "unittests.h"

/* values: "abcde", values: "fg", values: "hij" */
static const pb_byte_t data[] = {0x0a, 0x05, 'a', 'b', 'c', 'd', 'e',
                                 0x0a, 0x02, 'f', 'g',
                                 0x0a, 0x03, 'h', 'i', 'j'};

int main(void)
{
    int status = 0;

    {
        Repeated msg = Repeated_init_zero;
        pb_byte_t buffer[sizeof(data)];
        pb_decode_ctx_t ctx;
        pb_encode_ctx_t ectx;

        COMMENT("Repeated bytes field");
        pb_init_decode_ctx_for_buffer(&ctx, data, sizeof(data));
        TEST(pb_decode(&ctx, Repeated_fields, &msg));
        TEST(msg.values_count == 3);
        TEST(msg.values[0].size == 5 && memcmp(msg.values[0].bytes, "abcde", 5) == 0);
        TEST(msg.values[1].size == 2 && memcmp(msg.values[1].bytes, "fg", 2) == 0);
        TEST(msg.values[2].size == 3 && memcmp(msg.values[2].bytes, "hij", 3) == 0);

        pb_init_encode_ctx_for_buffer(&ectx, buffer, sizeof(buffer));
        TEST(pb_encode(&ectx, Repeated_fields, &msg));
        TEST(ectx.bytes_written == sizeof(data) && memcmp(buffer, data, sizeof(data)) == 0);
    }

#if !PB_NO_FIXED_COUNT
    {
        FixedCount msg = FixedCount_init_zero;
        pb_byte_t buffer[sizeof(data)];
        pb_decode_ctx_t ctx;
        pb_encode_ctx_t ectx;

        COMMENT("Fixed count bytes field");
        pb_init_decode_ctx_for_buffer(&ctx, data, sizeof(data));
        TEST(pb_decode(&ctx, FixedCount_fields, &msg));
        TEST(msg.values[0].size == 5 && memcmp(msg.values[0].bytes, "abcde", 5) == 0);
        TEST(msg.values[1].size == 2 && memcmp(msg.values[1].bytes, "fg", 2) == 0);
        TEST(msg.values[2].size == 3 && memcmp(msg.values[2].bytes, "hij", 3) == 0);

        pb_init_encode_ctx_for_buffer(&ectx, buffer, sizeof(buffer));
        TEST(pb_encode(&ectx, FixedCount_fields, &msg));
        TEST(ectx.bytes_written == sizeof(data) && memcmp(buffer, data, sizeof(data)) == 0);
    }
#endif

    return status;
}
