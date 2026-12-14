#include <nanopb/pb_decode.h>
#include <string.h>
#include "test.pb.h"
#include "unittests.h"

typedef struct {
    const pb_byte_t *data;
    size_t size;
    size_t position;
} stream_state_t;

static pb_size_t stream_callback(pb_decode_ctx_t *stream, pb_byte_t *buf, pb_size_t count)
{
    stream_state_t *state = stream->stream_callback_state;

    if (count > state->size - state->position)
    {
        count = state->size - state->position;
    }

    if (buf != NULL)
        memcpy(buf, state->data + state->position, count);

    state->position += count;
    return count;
}

int main(void)
{
    int status = 0;
    static const pb_byte_t truncated_submessage[] = {0x0a, 0x04, 0x08, 0x01};
    static const pb_byte_t truncated_delimited[] = {0x04, 0x08, 0x01};
    static const pb_byte_t truncated_tag[] = {0x08, 0x01, 0x90};
    static const pb_byte_t complete_message[] = {0x08, 0x01};
    stream_state_t state;
    pb_decode_ctx_t stream;
    pb_byte_t stream_buf[10];
    TestMessage msg;
    SubMessage submsg;

    COMMENT("Buffer and callback streams reject a truncated submessage");
    msg = (TestMessage)TestMessage_init_zero;
    pb_init_decode_ctx_for_buffer(&stream, truncated_submessage, sizeof(truncated_submessage));
    TEST(!pb_decode(&stream, TestMessage_fields, &msg));

    msg = (TestMessage)TestMessage_init_zero;
    pb_init_decode_ctx_for_callback(&stream, &stream_callback, &state, PB_SIZE_MAX, stream_buf, sizeof(stream_buf));
    state.data = truncated_submessage;
    state.size = sizeof(truncated_submessage);
    state.position = 0;
    TEST(!pb_decode(&stream, TestMessage_fields, &msg));

    COMMENT("Callback streams reject a truncated delimited message");
    submsg = (SubMessage)SubMessage_init_zero;
    pb_init_decode_ctx_for_callback(&stream, &stream_callback, &state, PB_SIZE_MAX, stream_buf, sizeof(stream_buf));
    state.data = truncated_delimited;
    state.size = sizeof(truncated_delimited);
    state.position = 0;
    stream.flags |= PB_DECODE_CTX_FLAG_DELIMITED;
    TEST(!pb_decode(&stream, SubMessage_fields, &submsg));

    COMMENT("Callback streams distinguish a truncated tag from clean EOF");
    submsg = (SubMessage)SubMessage_init_zero;
    pb_init_decode_ctx_for_callback(&stream, &stream_callback, &state, PB_SIZE_MAX, stream_buf, sizeof(stream_buf));
    state.data = truncated_tag;
    state.size = sizeof(truncated_tag);
    state.position = 0;
    TEST(!pb_decode(&stream, SubMessage_fields, &submsg));

    submsg = (SubMessage)SubMessage_init_zero;
    pb_init_decode_ctx_for_callback(&stream, &stream_callback, &state, PB_SIZE_MAX, stream_buf, sizeof(stream_buf));
    state.data = complete_message;
    state.size = sizeof(complete_message);
    state.position = 0;
    TEST(pb_decode(&stream, SubMessage_fields, &submsg));
    TEST(submsg.a == 1);

    return status;
}
