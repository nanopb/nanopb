/* Continue decoding after a callback field inside a nested pb_decode() call
 * had an invalid wire type or length. */

#include <stdio.h>
#include <nanopb/pb_decode.h>
#include "test.pb.h"
#include "unittests.h"

static bool read_payload(pb_decode_ctx_t *ctx, const pb_field_iter_t *field, void **arg)
{
    Payload payload = Payload_init_zero;
    int *failures = (int*)*arg;
    PB_UNUSED(field);

    /* Ignore invalid payloads */
    if (!pb_decode(ctx, Payload_fields, &payload))
        (*failures)++;

    return true;
}

static bool decode_outer(pb_decode_ctx_t *ctx, const pb_byte_t *data, pb_size_t size,
                         Outer *msg, int *failures)
{
    *failures = 0;
    msg->payload.funcs.decode = &read_payload;
    msg->payload.arg = failures;
    pb_init_decode_ctx_for_buffer(ctx, data, size);
    return pb_decode(ctx, Outer_fields, msg);
}

int main(void)
{
    int status = 0;

    {
        /* payload { value: 1, text with wire type 3, 4 unread bytes } after: 2 */
        const pb_byte_t data[] = {0x0a, 0x07, 0x08, 0x01, 0x13, 0x08, 0x01, 0x08, 0x01,
                                  0x10, 0x02};
        Outer msg = Outer_init_zero;
        pb_decode_ctx_t ctx;
        int failures;

        COMMENT("Invalid wire type for a callback field");
        TEST(decode_outer(&ctx, data, sizeof(data), &msg, &failures));
        TEST(failures > 0);
        TEST(ctx.bytes_left == 0);
        TEST(ctx.rdpos == data + sizeof(data));
        TEST(msg.has_after && msg.after == 2);
    }

    {
        /* payload { text with length 100, 4 unread bytes } after: 2 */
        const pb_byte_t data[] = {0x0a, 0x06, 0x12, 0x64, 0x08, 0x01, 0x08, 0x01,
                                  0x10, 0x02};
        Outer msg = Outer_init_zero;
        pb_decode_ctx_t ctx;
        int failures;

        COMMENT("Too large length for a callback field");
        TEST(decode_outer(&ctx, data, sizeof(data), &msg, &failures));
        TEST(failures > 0);
        TEST(ctx.bytes_left == 0);
        TEST(ctx.rdpos == data + sizeof(data));
        TEST(msg.has_after && msg.after == 2);
    }

    return status;
}
