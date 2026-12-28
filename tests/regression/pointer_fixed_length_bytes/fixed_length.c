#include <stdio.h>
#include <string.h>
#include <nanopb/pb_decode.h>
#include <nanopb/pb_encode.h>
#include <malloc_wrappers.h>
#include "fixed_length.pb.h"
#include "unittests.h"

int main(void)
{
    int status = 0;
    const pb_byte_t data[] = {0x0a, 0x02, 'a', 'b', 0x0a, 0x02, 'c', 'd', 0x0a, 0x02, 'e', 'f'};
    TestMessage msg = TestMessage_init_zero;

    {
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, data, sizeof(data));
        TEST(pb_decode(&stream, TestMessage_fields, &msg));
        TEST(msg.ids_count == 3);
        TEST(sizeof(msg.ids[0]) == 2);
        TEST(msg.ids != NULL && memcmp(msg.ids, "abcdef", 6) == 0);
    }

    {
        pb_byte_t buffer[sizeof(data)];
        pb_encode_ctx_t stream;
        pb_init_encode_ctx_for_buffer(&stream, buffer, sizeof(buffer));
        TEST(pb_encode(&stream, TestMessage_fields, &msg));
        TEST(stream.bytes_written == sizeof(data));
        TEST(memcmp(buffer, data, sizeof(data)) == 0);
    }

    TEST(pb_release(NULL /* Uses default allocator */, TestMessage_fields, &msg));
    TEST(get_alloc_count() == 0);

    return status;
}
