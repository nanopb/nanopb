/* Regression test for pb_encode() called from a field callback.
 * Inside a submessage, the encoder keeps the data in the memory buffer of
 * the callback stream until the submessage size is known. The nested
 * pb_encode() tried to flush the buffer, which failed with "onepass flush".
 * If the buffer filled up during the nested call, that information was also
 * lost when the context flags were restored. */

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_encode.h>
#include "onepass_nested_encode.pb.h"
#include "unittests.h"

typedef struct {
    pb_byte_t data[256];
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

/* Write the payload as a normal submessage field */
static bool encode_delimited(pb_encode_ctx_t *ctx, const pb_field_iter_t *field, void * const *arg)
{
    const Payload *payload = (const Payload*)*arg;
    pb_encode_ctx_flags_t old_flags;
    bool status;

    if (!pb_encode_tag_for_field(ctx, field))
        return false;

    old_flags = ctx->flags;
    ctx->flags |= PB_ENCODE_CTX_FLAG_DELIMITED;
    status = pb_encode(ctx, Payload_fields, payload);
    ctx->flags = old_flags;
    return status;
}

/* Write the fields of the payload directly to the parent message */
static bool encode_inline(pb_encode_ctx_t *ctx, const pb_field_iter_t *field, void * const *arg)
{
    const Payload *payload = (const Payload*)*arg;
    PB_UNUSED(field);
    return pb_encode(ctx, Payload_fields, payload);
}

/* Encode with callback streams that have different buffer sizes and compare
 * with the encoding into a memory buffer. */
static bool encode_and_compare(const Outer *msg)
{
    pb_byte_t expected[256];
    pb_byte_t cache[256];
    pb_encode_ctx_t ctx;
    pb_size_t expected_count;
    pb_size_t cache_size;

    pb_init_encode_ctx_for_buffer(&ctx, expected, sizeof(expected));
    if (!pb_encode(&ctx, Outer_fields, msg))
        return false;
    expected_count = ctx.bytes_written;

    for (cache_size = 0; cache_size <= expected_count + 1; cache_size++)
    {
        output_t output;
        output.count = 0;
        pb_init_encode_ctx_for_callback(&ctx, write_to_output, &output,
                                        PB_SIZE_MAX, cache, cache_size);

        if (!pb_encode(&ctx, Outer_fields, msg))
        {
            fprintf(stderr, "Buffer size %d: %s\n", (int)cache_size, PB_GET_ERROR(&ctx));
            return false;
        }

        if (ctx.bytes_written != expected_count ||
            output.count != expected_count ||
            memcmp(output.data, expected, expected_count) != 0)
        {
            fprintf(stderr, "Buffer size %d: wrong output\n", (int)cache_size);
            return false;
        }
    }

    return true;
}

int main(void)
{
    int status = 0;
    Outer msg = Outer_init_zero;
    Payload payload = Payload_init_zero;

    memset(payload.text, 'x', 50);
    payload.number = 1234;

    msg.has_inner = true;
    msg.inner.start = 1;
    msg.inner.payload.arg = &payload;
    msg.inner.end = 2;
    msg.end = 3;

    COMMENT("Callback calls pb_encode() with PB_ENCODE_CTX_FLAG_DELIMITED");
    msg.inner.payload.funcs.encode = &encode_delimited;
    TEST(encode_and_compare(&msg));

    COMMENT("Callback calls pb_encode() without a size prefix");
    msg.inner.payload.funcs.encode = &encode_inline;
    TEST(encode_and_compare(&msg));

    if (status != 0)
        fprintf(stdout, "\n\nSome tests FAILED!\n");

    return status;
}
