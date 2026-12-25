/* Decode oneof submessages that leave nothing to decode after the callback. */

#include <stdio.h>
#include <nanopb/pb_decode.h>
#include "test.pb.h"
#include "unittests.h"

static bool read_all(pb_decode_ctx_t *ctx, const pb_field_iter_t *field, void **arg)
{
    PB_UNUSED(field);
    PB_UNUSED(arg);
    return pb_read(ctx, NULL, ctx->bytes_left);
}

static bool decode(Outer *msg, const pb_byte_t *data, pb_size_t size)
{
    pb_decode_ctx_t ctx;
    pb_init_decode_ctx_for_buffer(&ctx, data, size);
    ctx.flags |= PB_DECODE_CTX_FLAG_NOINIT; /* Keep the callback */
    return pb_decode(&ctx, Outer_fields, msg);
}

int main(void)
{
    int status = 0;

    {
        /* middle { submsg { value: 1 } suffix: 3 } first: 1 second: 2 */
        const pb_byte_t data[] = {0x0a, 0x06, 0x0a, 0x02, 0x08, 0x01, 0x10, 0x03,
                                  0x10, 0x01, 0x18, 0x02};
        Outer msg = Outer_init_default;
        COMMENT("Callback reads the whole submessage");
        msg.middle.cb_values.funcs.decode = read_all;
        TEST(decode(&msg, data, sizeof(data)));
        TEST(msg.middle.which_values == Middle_submsg_tag);
        TEST(msg.middle.suffix == 3);
        TEST(msg.first == 1);
        TEST(msg.second == 2);

        COMMENT("Required field is missing");
        msg = (Outer)Outer_init_default;
        msg.middle.cb_values.funcs.decode = read_all;
        TEST(!decode(&msg, data, sizeof(data) - 2));
    }

    {
        /* middle { submsg { } suffix: 3 } first: 1 second: 2 */
        const pb_byte_t data[] = {0x0a, 0x04, 0x0a, 0x00, 0x10, 0x03,
                                  0x10, 0x01, 0x18, 0x02};
        Outer msg = Outer_init_default;
        COMMENT("Empty submessage without a callback");
        TEST(decode(&msg, data, sizeof(data)));
        TEST(msg.middle.which_values == Middle_submsg_tag);
        TEST(msg.middle.values.submsg.value == 7);
        TEST(msg.middle.suffix == 3);
        TEST(msg.first == 1);
        TEST(msg.second == 2);
    }

    return status;
}
