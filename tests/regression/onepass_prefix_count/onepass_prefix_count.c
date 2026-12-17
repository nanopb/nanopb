/* Regression test for one-pass sizing with a callback stream.
 * When a submessage of 128 bytes or more fit in the memory buffer of the
 * stream, the encoder wrote its length prefix directly to the callback,
 * but counted only one byte of the prefix in bytes_written. Thus
 * bytes_written was too small, max_size was not checked for the other
 * bytes, and a parent submessage that was encoded in two passes failed
 * with "submsg size changed". */

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_encode.h>
#include "onepass_prefix_count.pb.h"
#include "unittests.h"

typedef struct {
    pb_byte_t data[512];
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

/* Encode with a callback stream and compare with the encoding into a
 * memory buffer. Returns the test status. */
static int encode_and_compare(const pb_msgdesc_t *msgdesc, const void *msg, size_t struct_size,
                              pb_size_t cache_size, pb_encode_ctx_flags_t flags)
{
    int status = 0;
    pb_byte_t expected[512];
    pb_byte_t cache[512];
    output_t output;
    pb_encode_ctx_t ctx;
    pb_size_t expected_count;

    pb_init_encode_ctx_for_buffer(&ctx, expected, sizeof(expected));
    ctx.flags |= flags;
    TEST(pb_encode_s(&ctx, msgdesc, msg, struct_size));
    expected_count = ctx.bytes_written;

    output.count = 0;
    pb_init_encode_ctx_for_callback(&ctx, write_to_output, &output,
                                    PB_SIZE_MAX, cache, cache_size);
    ctx.flags |= flags;
    TEST(pb_encode_s(&ctx, msgdesc, msg, struct_size));
    TEST(ctx.bytes_written == expected_count);
    TEST(output.count == expected_count);
    TEST(memcmp(output.data, expected, expected_count) == 0);

    return status;
}

int main(void)
{
    int status = 0;
    Wrapper wrapper = Wrapper_init_zero;
    Top top = Top_init_zero;

    /* Submessage of 153 bytes: its length prefix has 2 bytes */
    wrapper.has_sub = true;
    memset(wrapper.sub.text, 'x', 150);

    /* Sub (153 bytes) fits in a memory buffer of 200 bytes,
     * Mid (258 bytes) does not: Mid is encoded in two passes. */
    top.has_mid = true;
    top.mid.has_sub = true;
    memset(top.mid.sub.text, 'x', 150);
    memset(top.mid.pad, 'p', 100);

    COMMENT("Submessage with a 2-byte length prefix in the memory buffer");
    status |= encode_and_compare(Wrapper_fields, &wrapper, sizeof(wrapper), 256, 0);

    COMMENT("Parent submessage that does not fit in the memory buffer");
    status |= encode_and_compare(Top_fields, &top, sizeof(top), 200, 0);

    COMMENT("Same with PB_ENCODE_CTX_FLAG_DELIMITED");
    status |= encode_and_compare(Top_fields, &top, sizeof(top), 200, PB_ENCODE_CTX_FLAG_DELIMITED);

    COMMENT("max_size includes the whole length prefix");
    {
        pb_byte_t cache[256];
        output_t output;
        pb_encode_ctx_t ctx;
        pb_size_t size = 0;

        TEST(pb_get_encoded_size(&size, Wrapper_fields, &wrapper));

        output.count = 0;
        pb_init_encode_ctx_for_callback(&ctx, write_to_output, &output, size, cache, sizeof(cache));
        TEST(pb_encode(&ctx, Wrapper_fields, &wrapper));

        output.count = 0;
        pb_init_encode_ctx_for_callback(&ctx, write_to_output, &output, (pb_size_t)(size - 1), cache, sizeof(cache));
        TEST(!pb_encode(&ctx, Wrapper_fields, &wrapper));
    }

    if (status != 0)
        fprintf(stdout, "\n\nSome tests FAILED!\n");

    return status;
}
