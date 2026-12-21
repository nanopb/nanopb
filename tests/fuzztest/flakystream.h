/* This module implements a custom input stream that can be set to give IO error
 * at specific point. */

#ifndef FLAKYSTREAM_H
#define FLAKYSTREAM_H

#include <nanopb/pb_decode.h>

#if !PB_NO_STREAM_CALLBACK

typedef struct {
    pb_decode_ctx_t stream;
    const uint8_t *buffer;
    size_t position;
    size_t msglen;
    size_t fail_after;
    bool partial_read;
} flakystream_t;

void flakystream_init(flakystream_t *stream, const uint8_t *buffer,
    size_t msglen, size_t fail_after, bool partial_read,
    uint8_t *tmpbuf, size_t tmpbuf_size);

#endif

#endif
