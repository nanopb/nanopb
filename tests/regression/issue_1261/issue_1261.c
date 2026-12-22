/* Regression test for issue 1261: a field callback decodes a submessage,
 * the decoding fails, and the callback returns true so that the rest of
 * the outer message still gets decoded. */

#include <stdio.h>
#include <nanopb/pb_decode.h>
#include "issue_1261.pb.h"
#include "unittests.h"

typedef struct {
    int calls;
    bool decoded;
    Payload payload;
} result_t;

/* The field data is a length-prefixed Payload message */
static bool read_payload(pb_decode_ctx_t *stream, const pb_field_iter_t *field, void **arg)
{
    result_t *result = (result_t*)*arg;
    pb_size_t old_length;
    PB_UNUSED(field);

    if (!pb_decode_open_substream(stream, &old_length))
        return false;

    result->calls++;
    result->decoded = pb_decode(stream, Payload_fields, &result->payload);

    /* Ignore decoding failure, but skip the rest of the substream */
    return pb_decode_close_substream(stream, old_length);
}

static bool decode_outer(const pb_byte_t *buffer, size_t msglen, Outer *msg, result_t *result)
{
    pb_decode_ctx_t stream;
    pb_init_decode_ctx_for_buffer(&stream, buffer, msglen);
    msg->container.payload.funcs.decode = &read_payload;
    msg->container.payload.arg = result;
    return pb_decode(&stream, Outer_fields, msg);
}

int main(void)
{
    int status = 0;

    {
        /* container { payload: { inner { value: 1 } } after: 2 } trailer: 3 */
        const pb_byte_t buffer[] = {0x0a, 0x09,
                                        0x0a, 0x05, 0x04, 0x0a, 0x02, 0x08, 0x01,
                                        0x10, 0x02,
                                    0x10, 0x03};
        Outer msg = Outer_init_zero;
        result_t result = {0};

        COMMENT("Callback decodes a valid submessage");
        TEST(decode_outer(buffer, sizeof(buffer), &msg, &result));
        TEST(result.calls == 1);
        TEST(result.decoded);
        TEST(result.payload.inner.value == 1);
        TEST(msg.container.after == 2);
        TEST(msg.trailer == 3);
    }

    {
        /* Inner starts with invalid wire type 7 and has unread bytes after it */
        const pb_byte_t buffer[] = {0x0a, 0x0a,
                                        0x0a, 0x06, 0x05, 0x0a, 0x03, 0x0f, 0x00, 0x00,
                                        0x10, 0x02,
                                    0x10, 0x03};
        Outer msg = Outer_init_zero;
        result_t result = {0};

        COMMENT("Callback ignores a failure inside a nested submessage");
        TEST(decode_outer(buffer, sizeof(buffer), &msg, &result));
        TEST(result.calls == 1);
        TEST(!result.decoded);
        TEST(msg.container.after == 2);
        TEST(msg.trailer == 3);
    }

    return status;
}
