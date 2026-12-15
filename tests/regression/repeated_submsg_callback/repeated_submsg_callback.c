/* Regression test for submsg_callback on a static repeated field.
 * The encoder used to write the second item over and over
 * until the output stream was full. */

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_encode.h>
#include <nanopb/pb_decode.h>
#include "repeated_submsg_callback.pb.h"
#include "unittests.h"

int main(void)
{
    int status = 0;
    pb_byte_t buffer[64];
    size_t msglen;
    /* items { value: 10 } items { value: 20 } items { value: 30 } trailer: 99 */
    const pb_byte_t expected[] = {0x0a, 0x02, 0x08, 0x0a,
                                  0x0a, 0x02, 0x08, 0x14,
                                  0x0a, 0x02, 0x08, 0x1e,
                                  0x10, 0x63};

    {
        ItemList msg = ItemList_init_zero;
        pb_encode_ctx_t stream;
        pb_size_t size = 0;
        pb_init_encode_ctx_for_buffer(&stream, buffer, sizeof(buffer));

        msg.items_count = 3;
        msg.items[0].value = 10;
        msg.items[1].value = 20;
        msg.items[2].value = 30;
        msg.has_trailer = true;
        msg.trailer = 99;

        if (!pb_encode(&stream, ItemList_fields, &msg))
        {
            fprintf(stderr, "pb_encode() failed: %s\n", PB_GET_ERROR(&stream));
            return 1;
        }

        msglen = stream.bytes_written;
        TEST(msglen == sizeof(expected));
        TEST(memcmp(buffer, expected, sizeof(expected)) == 0);
        TEST(pb_get_encoded_size(&size, ItemList_fields, &msg));
        TEST(size == sizeof(expected));
    }

    {
        ItemList msg = ItemList_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer, msglen);

        TEST(pb_decode(&stream, ItemList_fields, &msg));
        TEST(msg.items_count == 3);
        TEST(msg.items[0].value == 10);
        TEST(msg.items[1].value == 20);
        TEST(msg.items[2].value == 30);
        TEST(msg.has_trailer && msg.trailer == 99);
    }

    return status;
}
