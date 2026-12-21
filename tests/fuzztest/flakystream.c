#include "flakystream.h"
#include <string.h>

#if !PB_NO_STREAM_CALLBACK

pb_size_t flakystream_callback(pb_decode_ctx_t *stream, pb_byte_t *buf, pb_size_t count)
{
    flakystream_t *state = (flakystream_t*)stream;

    if (state->position + count > state->msglen)
    {
        count = state->msglen - state->position;
    }

    if (state->position + count > state->fail_after)
    {
        if (state->partial_read)
        {
            /* Simulate EOF through a short read instead of an IO error. */
            if (state->position >= state->fail_after)
            {
                count = 0;
            }
            else
            {
                count = state->fail_after - state->position;
            }
        }
        else
        {
            PB_SET_ERROR(stream, "flaky error");
            return PB_READ_ERROR;
        }
    }

    if (count > 0)
    {
        memcpy(buf, state->buffer + state->position, count);
        state->position += count;
    }

    return count;
}

void flakystream_init(flakystream_t *stream, const uint8_t *buffer,
    size_t msglen, size_t fail_after, bool partial_read,
    uint8_t *tmpbuf, size_t tmpbuf_size)
{
    pb_init_decode_ctx_for_callback(&stream->stream, flakystream_callback, NULL,
        msglen, tmpbuf, tmpbuf_size);

    stream->buffer = buffer;
    stream->position = 0;
    stream->msglen = msglen;
    stream->fail_after = fail_after;
    stream->partial_read = partial_read;
}

#endif
