/* Tests for PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT: the fields with implicit
 * presence are encoded also when they have zero value. */

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_encode.h>
#include <nanopb/pb_decode.h>
#include "unittests.h"
#include "implicit_present.pb.h"

/* Size of TestMessage_init_zero with the flag:
 * int 2 + float 5 + bool 2 + enum 2 + string 2 + bytes 2
 * + sub 4 (tag, length, int 2) = 19 bytes.
 * The array, sub_has and choice are not encoded. */
#define ZERO_MSG_SIZE_WITH_FLAG 19

/* Size of Outer_init_zero with the flag: tag, length, TestMessage */
#define ZERO_OUTER_SIZE_WITH_FLAG (2 + ZERO_MSG_SIZE_WITH_FLAG)

static pb_size_t encode_test_message(pb_byte_t *buf, pb_size_t bufsize,
                                     const TestMessage *msg,
                                     pb_encode_ctx_flags_t flags)
{
    pb_encode_ctx_t ctx;
    pb_init_encode_ctx_for_buffer(&ctx, buf, bufsize);
    ctx.flags |= flags;

    if (!pb_encode(&ctx, TestMessage_fields, msg))
        return 0;

    return ctx.bytes_written;
}

#if !PB_NO_STREAM_CALLBACK
typedef struct {
    pb_byte_t data[64];
    pb_size_t count;
} output_t;

static bool write_to_output(pb_encode_ctx_t *ctx, const pb_byte_t *buf, pb_size_t count)
{
    output_t *output = (output_t*)ctx->stream_callback_state;

    if (count > sizeof(output->data) - output->count)
        return false;

    memcpy(output->data + output->count, buf, count);
    output->count = (pb_size_t)(output->count + count);
    return true;
}
#endif

int main()
{
    int status = 0;

    {
        pb_byte_t buf[16];
        pb_encode_ctx_t ctx;
        OneField msg = OneField_init_zero;

        COMMENT("Without the flag a zero field is not encoded");
        pb_init_encode_ctx_for_buffer(&ctx, buf, sizeof(buf));
        TEST(pb_encode(&ctx, OneField_fields, &msg));
        TEST(ctx.bytes_written == 0);

        COMMENT("With the flag a zero field is encoded as tag and value");
        pb_init_encode_ctx_for_buffer(&ctx, buf, sizeof(buf));
        ctx.flags |= PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT;
        TEST(pb_encode(&ctx, OneField_fields, &msg));
        TEST(ctx.bytes_written == 2);
        TEST(buf[0] == 0x08 && buf[1] == 0x00);
    }

    {
        pb_byte_t buf[TestMessage_size];
        TestMessage msg = TestMessage_init_zero;

        COMMENT("The flag has no effect on the fields with other presence rules");
        /* Without the flag only the submessage without has_ field is encoded */
        TEST(encode_test_message(buf, sizeof(buf), &msg, 0) == 2);
        TEST(encode_test_message(buf, sizeof(buf), &msg,
                                 PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT) == ZERO_MSG_SIZE_WITH_FLAG);
    }

    {
        pb_byte_t buf[TestMessage_size];
        pb_size_t msglen;
        pb_decode_ctx_t ctx;
        TestMessage msg = TestMessage_init_zero;

        COMMENT("Zero values overwrite the destination with PB_DECODE_CTX_FLAG_NOINIT");
        msglen = encode_test_message(buf, sizeof(buf), &msg, PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT);
        TEST(msglen == ZERO_MSG_SIZE_WITH_FLAG);

        /* Values of the application before the decode */
        msg.int_value = 5;
        msg.float_value = 1.5f;
        msg.bool_value = true;
        msg.enum_value = Mode_MODE_ONE;
        strcpy(msg.string_value, "abc");
        msg.bytes_value.size = 2;
        msg.bytes_value.bytes[0] = 1;
        msg.bytes_value.bytes[1] = 2;
        msg.sub.value = 7;
        msg.has_sub_has = true;
        msg.sub_has.value = 3;

        pb_init_decode_ctx_for_buffer(&ctx, buf, msglen);
        ctx.flags |= PB_DECODE_CTX_FLAG_NOINIT;
        TEST(pb_decode(&ctx, TestMessage_fields, &msg));
        TEST(msg.int_value == 0);
        TEST(msg.float_value == 0.0f);
        TEST(msg.bool_value == false);
        TEST(msg.enum_value == Mode_MODE_ZERO);
        TEST(msg.string_value[0] == '\0');
        TEST(msg.bytes_value.size == 0);
        TEST(msg.sub.value == 0);

        /* has_sub_has was false in the encoded message: not encoded */
        TEST(msg.has_sub_has && msg.sub_has.value == 3);
    }

    {
        pb_byte_t buf[16];
        pb_encode_ctx_t ectx;
        pb_decode_ctx_t dctx;
        OneField one = OneField_init_zero;
        TestMessage msg = TestMessage_init_zero;

        COMMENT("A field that is not in the message keeps its value with PB_DECODE_CTX_FLAG_NOINIT");
        /* OneField.value has the same tag as TestMessage.int_value */
        pb_init_encode_ctx_for_buffer(&ectx, buf, sizeof(buf));
        ectx.flags |= PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT;
        TEST(pb_encode(&ectx, OneField_fields, &one));

        msg.int_value = 5;
        msg.bool_value = true;
        pb_init_decode_ctx_for_buffer(&dctx, buf, ectx.bytes_written);
        dctx.flags |= PB_DECODE_CTX_FLAG_NOINIT;
        TEST(pb_decode(&dctx, TestMessage_fields, &msg));
        TEST(msg.int_value == 0);
        TEST(msg.bool_value == true);
    }

    {
        pb_encode_ctx_t ctx;
        TestMessage msg = TestMessage_init_zero;

        COMMENT("A sizing context with the flag gives the same size");
        pb_init_encode_ctx_sizing(&ctx);
        ctx.flags |= PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT;
        TEST(pb_encode(&ctx, TestMessage_fields, &msg));
        TEST(ctx.bytes_written == ZERO_MSG_SIZE_WITH_FLAG);
    }

#if !PB_NO_STREAM_CALLBACK
    {
        pb_byte_t expected[TestMessage_size];
        TestMessage msg = TestMessage_init_zero;
        /* 4 bytes: the submessage size is found with a separate sizing pass.
         * 64 bytes: one-pass encoding into the buffer. */
        static const pb_size_t cache_sizes[] = {4, 64};
        size_t i;

        COMMENT("A callback stream with the flag gives the same data");
        TEST(encode_test_message(expected, sizeof(expected), &msg,
                                 PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT) == ZERO_MSG_SIZE_WITH_FLAG);

        for (i = 0; i < sizeof(cache_sizes) / sizeof(cache_sizes[0]); i++)
        {
            pb_byte_t cache[64];
            output_t output;
            pb_encode_ctx_t ctx;

            output.count = 0;
            pb_init_encode_ctx_for_callback(&ctx, write_to_output, &output,
                                            PB_SIZE_MAX, cache, cache_sizes[i]);
            ctx.flags |= PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT;
            TEST(pb_encode(&ctx, TestMessage_fields, &msg));
            TEST(output.count == ZERO_MSG_SIZE_WITH_FLAG);
            TEST(memcmp(output.data, expected, ZERO_MSG_SIZE_WITH_FLAG) == 0);
        }
    }

    {
        pb_byte_t expected[Outer_size];
        pb_encode_ctx_t ctx;
        Outer msg = Outer_init_zero;
        static const pb_size_t cache_sizes[] = {4, 64};
        size_t i;

        COMMENT("Nested submessages with a callback stream give the same data");
        pb_init_encode_ctx_for_buffer(&ctx, expected, sizeof(expected));
        ctx.flags |= PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT;
        TEST(pb_encode(&ctx, Outer_fields, &msg));
        TEST(ctx.bytes_written == ZERO_OUTER_SIZE_WITH_FLAG);

        for (i = 0; i < sizeof(cache_sizes) / sizeof(cache_sizes[0]); i++)
        {
            pb_byte_t cache[64];
            output_t output;

            output.count = 0;
            pb_init_encode_ctx_for_callback(&ctx, write_to_output, &output,
                                            PB_SIZE_MAX, cache, cache_sizes[i]);
            ctx.flags |= PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT;
            TEST(pb_encode(&ctx, Outer_fields, &msg));
            TEST(output.count == ZERO_OUTER_SIZE_WITH_FLAG);
            TEST(memcmp(output.data, expected, ZERO_OUTER_SIZE_WITH_FLAG) == 0);
        }
    }
#endif

    if (status != 0)
        fprintf(stdout, "\n\nSome tests FAILED!\n");

    return status;
}
