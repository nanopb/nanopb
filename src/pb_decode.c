/* pb_decode.c: Protobuf message decoding in nanopb.
 *
 * Copyright (c) 2011 Petteri Aimonen <jpa at nanopb.mail.kapsi.fi>
 *
 * This software is provided 'as-is', without any express or
 * implied warranty. In no event will the authors be held liable
 * for any damages arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any
 * purpose, including commercial applications, and to alter it and
 * redistribute it freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you
 *    must not claim that you wrote the original software. If you use
 *    this software in a product, an acknowledgment in the product
 *    documentation would be appreciated but is not required.
 *
 * 2. Altered source versions must be plainly marked as such, and
 *    must not be misrepresented as being the original software.
 *
 * 3. This notice may not be removed or altered from any source
 *    distribution.
 */

#include "nanopb/pb.h"
#include "nanopb/pb_decode.h"
#include "nanopb/pb_common.h"

/* Use the GCC warn_unused_result attribute to check that all return values
 * are propagated correctly. On other compilers, gcc before 3.4.0 and iar
 * before 9.40.1 just ignore the annotation.
 */
#if (defined(__GNUC__) && ((__GNUC__ > 3) || (__GNUC__ == 3 && __GNUC_MINOR__ >= 4))) || \
    (defined(__IAR_SYSTEMS_ICC__) && (__VER__ >= 9040001))
    #define checkreturn __attribute__((warn_unused_result))
#else
    #define checkreturn
#endif

/**************************************
 * Declarations internal to this file *
 **************************************/

static bool checkreturn expand_and_zero_repeated_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field, pb_size_t new_entries);
static bool checkreturn decode_basic_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field);
static bool checkreturn decode_scalar_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field);
static bool checkreturn decode_array(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type, pb_field_iter_t *field);
static bool checkreturn decode_packed_array(pb_decode_ctx_t *ctx, pb_field_iter_t *field);
static bool checkreturn pb_dec_bytes(pb_decode_ctx_t *ctx, const pb_field_iter_t *field);
static bool checkreturn pb_dec_string(pb_decode_ctx_t *ctx, const pb_field_iter_t *field);

#if !PB_NO_FIXED_COUNT
static bool checkreturn pb_dec_fixed_length_bytes(pb_decode_ctx_t *ctx, const pb_field_iter_t *field);
#endif

#if !PB_NO_MALLOC
static pb_size_t get_packed_array_size(const pb_decode_ctx_t *ctx, const pb_field_iter_t *field);
static pb_size_t get_array_size(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type, const pb_field_iter_t *field);
static void pb_release_single_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field);

#if !PB_NO_FUNCTION_POINTERS
PB_WALK_CB_STATIC pb_walk_retval_t pb_release_walk_cb(pb_walk_state_t *state);
#endif
#endif

#if PB_WITHOUT_64BIT
#define pb_int64_t int32_t
#define pb_uint64_t uint32_t
#else
#define pb_int64_t int64_t
#define pb_uint64_t uint64_t
#endif

// If callbacks, defaults and extensions are disabled, we know that
// all messages can be memset to 0 and there is no need to have the
// initialization code.
#if PB_NO_CALLBACKS && PB_NO_DEFAULT_VALUES && PB_NO_EXTENSIONS
#define PB_CAN_ZEROINIT_MESSAGES 1
#else
#define PB_CAN_ZEROINIT_MESSAGES 0
#endif

// Structure used to store information per each message level
// during the decoding operation.
typedef struct {
    // Parent stream length that gets stored when pb_decode_open_substream() is called.
    // It's also used to store wire type when oneof release is done.
    pb_size_t old_length;

    // Flags for this recursion level
    uint_least16_t flags;

#if !PB_NO_FIXED_COUNT
    // Tracking for fixed count repeated fields.
    // This can handle at most one fixarray that is unpacked and
    // unordered among other (non-fixarray) fields.
    // During field processing fixarray_count contains the number
    // of items decoded so far. Otherwise it contains the number
    // of items remaining.
    pb_tag_t fixarray_tag;
    pb_size_t fixarray_count;
#endif

    // Array of (descriptor->required_field_count / 8) bytes is stored
    // after the end of this structure. It is equivalent to a flexible
    // array member, but because of lack of C++ standardization, manual
    // pointer arithmetic is used to access it.
} pb_decode_walk_stackframe_t;

// Total stackframe size, including PB_WALK internal stackframe
#define PB_DECODE_STACKFRAME_SIZE (PB_WALK_STACKFRAME_SIZE + PB_WALK_ALIGN(sizeof(pb_decode_walk_stackframe_t) + PB_MAX_REQUIRED_FIELDS / 8))

// Amount of stack initially allocated for decoding.
// pb_walk() will allocate more automatically unless recursion is disabled.
#ifndef PB_DECODE_INITIAL_STACKSIZE
#define PB_DECODE_INITIAL_STACKSIZE (PB_MESSAGE_NESTING * PB_DECODE_STACKFRAME_SIZE)
#endif

// pb_release() only has the default pb_walk frame
#ifndef PB_RELEASE_INITIAL_STACKSIZE
#define PB_RELEASE_INITIAL_STACKSIZE (PB_MESSAGE_NESTING * PB_WALK_STACKFRAME_SIZE)
#endif

// Make sure each recursion level can fit at least one frame
PB_STATIC_ASSERT(PB_WALK_STACK_SIZE > PB_DECODE_STACKFRAME_SIZE, PB_WALK_STACK_SIZE_is_too_small)

/*******************************
 * pb_istream_t implementation *
 *******************************/

static inline pb_size_t limit_size(pb_size_t size, pb_size_t max_size)
{
    return (size <= max_size) ? size : max_size;
}

// Return how many bytes are available at rdpos
static inline pb_size_t pb_bytes_available(const pb_decode_ctx_t *ctx)
{
#if !PB_NO_STREAM_CALLBACK
    if (ctx->stream_callback != NULL)
    {
        if (ctx->rdpos != NULL)
        {
            pb_byte_t *endptr = ctx->buffer + ctx->buffer_size;
            PB_OPT_ASSERT(ctx->rdpos >= ctx->buffer && ctx->rdpos <= endptr);
            pb_size_t len = (pb_size_t)(endptr - ctx->rdpos);
            if (len > ctx->bytes_left) len = ctx->bytes_left;
            return len;
        }
        else
        {
            return 0;
        }
    }
#endif

    return ctx->bytes_left;
}

#if !PB_NO_STREAM_CALLBACK
// Return true if at least one byte is available at rdpos
static inline bool pb_has_byte_available(const pb_decode_ctx_t *ctx)
{
    if (ctx->bytes_left == 0) return false; // Stream has ended
    if (ctx->stream_callback == NULL) return true; // Memory buffer stream, rdpos is always valid
    if (ctx->rdpos == NULL) return false; // No buffered data
    return (ctx->rdpos < ctx->buffer + ctx->buffer_size); // Check for buffer end
}
#endif

// Fill up cache buffer that is used for accessing callback streams.
// Attempts to read 'count' bytes into the buffer.
// On success, 'available' is set to actual number of bytes available in buffer.
//
// Returns false if there is error from stream callback.
static bool checkreturn pb_fill_stream_buffer(pb_decode_ctx_t *ctx, pb_size_t count, pb_size_t *available)
{
    pb_size_t bytes_in_buf = pb_bytes_available(ctx);
    if (available) *available = bytes_in_buf;

#if !PB_NO_STREAM_CALLBACK
    if (bytes_in_buf < count && ctx->stream_callback != NULL && ctx->buffer_size > 0)
    {
        // Check how many bytes we can buffer in total and whether
        // we already have enough bytes in the buffer.
        pb_size_t total = limit_size(ctx->bytes_left, ctx->buffer_size);
        if (bytes_in_buf >= total)
        {
            return true;
        }

        // Buffer is always end-aligned
        pb_byte_t *buf = ctx->buffer + ctx->buffer_size - total;

        // If there is old data, move it into beginning of new buffer
        if (bytes_in_buf > 0)
        {
            memmove(buf, ctx->rdpos, bytes_in_buf);
        }

        ctx->rdpos = buf;

        // Fill buffer with new data
        pb_size_t to_read = total - bytes_in_buf;
        pb_size_t was_read = ctx->stream_callback(ctx, buf + bytes_in_buf, to_read);
        if (was_read > to_read)
        {
            PB_RETURN_ERROR(ctx, "io error");
        }
        else if (was_read < to_read)
        {
            // On EOF, we need to move the data again to be
            // aligned to the end of the buffer
            bytes_in_buf += was_read;
            ctx->bytes_left = bytes_in_buf;
            pb_byte_t *newpos = ctx->buffer + ctx->buffer_size - bytes_in_buf;
            memmove(newpos, buf, bytes_in_buf);
            ctx->rdpos = newpos;
        }

        if (available)
        {
            if (was_read < to_read)
                *available = bytes_in_buf; /* bytes_in_buf was already updated above */
            else
                *available = bytes_in_buf + was_read;
        }
    }
#else
    PB_UNUSED(count);
#endif

    return true;
}

bool checkreturn pb_read(pb_decode_ctx_t *ctx, pb_byte_t *buf, pb_size_t count)
{
    // Check how much data is available from memory directly
    pb_size_t bufcount = 0;
    if (ctx->rdpos != NULL)
    {
        pb_size_t available = pb_bytes_available(ctx);
        bufcount = limit_size(count, available);

        if (buf != NULL)
        {
            memcpy(buf, ctx->rdpos, bufcount);
        }

        ctx->rdpos += bufcount;
        ctx->bytes_left -= bufcount;
    }
    
    pb_size_t remain = count - bufcount;
    if (remain == 0)
    {
        return true;
    }

#if !PB_NO_STREAM_CALLBACK
    if (ctx->stream_callback != NULL && ctx->bytes_left > 0)
    {
        bool eof = false;
        ctx->rdpos = NULL;

        if (remain > ctx->bytes_left)
        {
            // The read will hit the stream bytes->left limit, but we must
            // still read out what is available from the callback. This keeps
            // the stream in consistent state.
            eof = true;
            remain = ctx->bytes_left;
        }

        if (buf == NULL)
        {
            do
            {
                pb_size_t to_read = limit_size(remain, ctx->buffer_size);
                pb_size_t was_read = ctx->stream_callback(ctx, ctx->buffer, to_read);

                if (was_read != to_read)
                {
                    if (was_read > to_read)
                    {
                        PB_RETURN_ERROR(ctx, "io error");
                    }
                    else
                    {
                        eof = true;
                        break;
                    }
                }

                remain -= was_read;
                ctx->bytes_left -= was_read;
            } while (remain > 0);
        }
        else if (remain <= (limit_size(ctx->buffer_size, ctx->bytes_left) >> 1))
        {
            // Make a larger read to both refill the stream buffer and satisfy the request
            // This is a tradeoff between less IO operations vs. needing a memcpy.
            pb_size_t to_read = limit_size(ctx->buffer_size, ctx->bytes_left);
            pb_byte_t *ctxbuf = ctx->buffer + ctx->buffer_size - to_read;
            pb_size_t was_read = ctx->stream_callback(ctx, ctxbuf, to_read);

            if (was_read == to_read)
            {
                // Buffer fully filled
                memcpy(buf + bufcount, ctxbuf, remain);
                ctx->rdpos = ctxbuf + remain;
                ctx->bytes_left -= remain;
            }
            else if (was_read < to_read)
            {
                // EOF during buffer fill, handle as much as we got.
                // If we got the full request done, no need to report error yet.
                if (was_read < remain)
                {
                    eof = true;
                    remain = was_read;
                }

                memcpy(buf + bufcount, ctxbuf, remain);

                ctx->bytes_left = was_read - remain;
                if (ctx->bytes_left)
                {
                    // Align remainder to the end of the buffer
                    pb_byte_t *ctxbuf2 = ctx->buffer + ctx->buffer_size - ctx->bytes_left;
                    ctx->rdpos = ctxbuf2;
                    memmove(ctxbuf2, ctxbuf + remain, ctx->bytes_left);
                }
            }
            else
            {
                PB_RETURN_ERROR(ctx, "io error");
            }
        }
        else
        {
            // Do the large read directly to destination buffer
            pb_size_t to_read = remain;
            pb_size_t was_read = ctx->stream_callback(ctx, buf + bufcount, to_read);
            if (was_read == to_read)
            {
                ctx->bytes_left -= remain;
            }
            else if (was_read < to_read)
            {
                eof = true;
            }
            else
            {
                PB_RETURN_ERROR(ctx, "io error");
            }
        }

        if (!eof)
        {
            return true;
        }
    }
#endif

    ctx->bytes_left = 0;
    PB_RETURN_ERROR(ctx, "end-of-stream");
}

// Read a single byte from input stream.
// On success returns true.
// On end-of-stream returns false and sets eof to true, but does not set errmsg.
// On io error returns false and sets error message
static bool checkreturn pb_readbyte(pb_decode_ctx_t *ctx, pb_byte_t *buf, bool *eof)
{
    if (ctx->bytes_left == 0)
    {
        *eof = true;
        return false;
    }

#if !PB_NO_STREAM_CALLBACK
    if (!pb_has_byte_available(ctx))
    {
        // Need to read from callback directly
        pb_size_t was_read = ctx->stream_callback(ctx, buf, 1);
        if (was_read == 1)
        {
            ctx->bytes_left--;
            return true;
        }
        else if (was_read == 0)
        {
            *eof = true;
            ctx->bytes_left = 0;
            ctx->flags |= PB_DECODE_CTX_FLAG_STREAM_EOF;
            return false;
        }
        else
        {
            PB_RETURN_ERROR(ctx, "io error");
        }
    }
#endif

    *buf = *ctx->rdpos++;
    ctx->bytes_left--;
    return true;
}

void pb_init_decode_ctx_for_buffer(pb_decode_ctx_t *ctx, const pb_byte_t *buf, pb_size_t msglen)
{
    memset(ctx, 0, sizeof(pb_decode_ctx_t));

    ctx->bytes_left = msglen;
    ctx->rdpos = buf;
}

#if !PB_NO_STREAM_CALLBACK
void pb_init_decode_ctx_for_callback(pb_decode_ctx_t *ctx,
    pb_decode_ctx_read_callback_t stream_callback, void *stream_callback_state,
    pb_size_t max_msglen, pb_byte_t *buf, pb_size_t bufsize)
{
    memset(ctx, 0, sizeof(pb_decode_ctx_t));

    // Reserve PB_READ_ERROR for callback return value.
    if (max_msglen >= PB_READ_ERROR) max_msglen = PB_SIZE_MAX - 1;

    ctx->bytes_left = max_msglen;
    ctx->stream_callback = stream_callback;
    ctx->stream_callback_state = stream_callback_state;
    ctx->buffer = buf;
    ctx->buffer_size = bufsize;
}
#endif

/********************
 * Helper functions *
 ********************/

// Multiply data item size by array count.
// Avoids overflows until the result exceeds size_t capacity,
// which in turn is checked for in pb_allocate_field().
static inline size_t multiply_size(pb_size_t data_size, pb_size_t count)
{
    return (size_t)data_size * (size_t)count;
}

// Decode a 32-bit unsigned varint that is already in ctx->rdpos buffer.
static bool pb_decode_uvarint_from_buffer(pb_decode_ctx_t *ctx, pb_size_t available, uint32_t *low, uint32_t *high)
{
    uint_fast8_t bitpos = 0;
    uint_fast8_t len = 0;
    uint32_t result = 0;
    uint32_t *dest = low;
    *high = 0;

    while (len < available)
    {
        pb_byte_t byte = ctx->rdpos[len++];

        if (bitpos <= 24)
        {
            result |= (uint32_t)(byte & 0x7F) << bitpos;
            bitpos = (uint_fast8_t)(bitpos + 7);
        }
        else if (bitpos == 7 * 4)
        {
            // Fifth byte straddles low and high part
            result |= ((uint32_t)(byte & 0x0F) << 28);
            *dest = result;
            dest = high;
            result = (pb_byte_t)((byte & 0x7F) >> 4);
            bitpos = 3;
        }
        else
        {
            // Tenth byte has only one significant bit
            if ((byte & 0xFE) != 0)
                PB_RETURN_ERROR(ctx, "varint overflow");

            result |= ((uint32_t)byte << 31);
        }

        if ((byte & 0x80) == 0)
        {
            *dest = result;
            ctx->rdpos += len;
            ctx->bytes_left -= (pb_size_t)len;
            return true;
        }
    }

    PB_RETURN_ERROR(ctx, "end-of-stream");
}

// Decode any length and sign type of a varint, checking for overflow.
// dest must point to (u)int8_t, (u)int16_t, (u)int32_t or (u)int64_t.
// data_size must match the size of the type
// ltype should be PB_LTYPE_UVARINT for unsigned, SVARINT or VARINT for signed.
static bool checkreturn pb_decode_varint_internal(pb_decode_ctx_t *ctx, void *dest,
                                                  uint_fast8_t data_size, uint_fast8_t ltype)
{
    pb_size_t available;
    uint32_t low;
    uint32_t high = 0;
    bool valid = true;

    if (!pb_fill_stream_buffer(ctx, PB_VARINT_MAX_LENGTH, &available))
        return false;

    if (available > 0 && (*ctx->rdpos & 0x80) == 0)
    {
        // Fast case of a single-byte varint, it fits in any format without clamping
        low = *ctx->rdpos++;
        ctx->bytes_left--;
    }
    else
    {
        // Proceed to decode full 64 bits and check for overflow
        if (!pb_decode_uvarint_from_buffer(ctx, available, &low, &high))
            return false;

        if (data_size <= sizeof(uint32_t))
        {
            uint32_t sign_extension = 0;
            uint_fast8_t valid_bits = (uint_fast8_t)(data_size * 8);
            if (ltype == PB_LTYPE_VARINT && (int32_t)low < 0)
            {
                sign_extension = ~(uint32_t)0;
                valid_bits = (uint_fast8_t)(valid_bits - 1);
            }

            // Check that sign-extension to 64 bits matches.
            // For negative 32-bit integers, we allow high part of 0 for
            // compatibility with Google's C++ protobuf (see issue #97).
            // This is also needed because pb_decode_varint() does not
            // include the signedness information.
            if (high != 0 && high != sign_extension)
            {
                valid = false;
            }

            // For types less than 32 bits, check bits that would be truncated
            if (data_size < sizeof(uint32_t))
            {
                if ((low ^ sign_extension) >> valid_bits != 0)
                {
                    valid = false;
                }
            }
        }
    }

    if (ltype == PB_LTYPE_SVARINT)
    {
        // Zig-zagged encoding for signed varints
        uint32_t flip = (low & 1) ? ~(uint32_t)0 : 0;
        low = ((low >> 1) | ((high & 1) << 31)) ^ flip;
        high = (high >> 1) ^ flip;
    }

    if (data_size == sizeof(uint32_t))
        *(uint32_t*)dest = low;
    else if (data_size == sizeof(uint_least16_t))
        *(uint_least16_t*)dest = (uint_least16_t)low;
    else if (data_size == sizeof(uint_least8_t))
        *(uint_least8_t*)dest = (uint_least8_t)low;
#if !PB_WITHOUT_64BIT
    else if (data_size == sizeof(uint64_t))
        *(uint64_t*)dest = ((uint64_t)high << 32) | low;
#endif
    else
        valid = false;

    if (!valid)
    {
        PB_RETURN_ERROR(ctx, "varint overflow");
    }

    return true;
}

bool checkreturn pb_decode_varint32(pb_decode_ctx_t *ctx, uint32_t *dest)
{
    return pb_decode_varint_internal(ctx, dest, sizeof(uint32_t), PB_LTYPE_VARINT);
}

#if !PB_WITHOUT_64BIT
bool checkreturn pb_decode_varint(pb_decode_ctx_t *ctx, uint64_t *dest)
{
    return pb_decode_varint_internal(ctx, dest, sizeof(uint64_t), PB_LTYPE_VARINT);
}
#endif

bool checkreturn pb_decode_tag(pb_decode_ctx_t *ctx, pb_wire_type_t *wire_type, pb_tag_t *tag, bool *eof)
{
    *eof = false;
    *wire_type = (pb_wire_type_t) 0;
    *tag = 0;

    // Read first byte so that we can detect EOF without raising error
    pb_byte_t first_byte;
    if (!pb_readbyte(ctx, &first_byte, eof))
    {
        return false;
    }

    *wire_type = (pb_wire_type_t)(first_byte & 7);
    *tag = (pb_byte_t)((first_byte & 0x7F) >> 3);

    if ((first_byte & 0x80) == 0)
    {
        // Fast case, single byte varint
        return true;
    }

    pb_size_t available;
    if (!pb_fill_stream_buffer(ctx, PB_VARINT_MAX_LENGTH, &available))
        return false;

    // Read rest of the varint
    // Note that the value is shifted by 7 bits because
    // first byte was already processed.
    uint32_t low;
    uint32_t high;
    if (!pb_decode_uvarint_from_buffer(ctx, available, &low, &high))
    {
        return false;
    }

    // The rest of the varint should have at most 25 bits
    if ((low >> 25) != 0 || high != 0)
    {
        PB_RETURN_ERROR(ctx, "varint overflow");
    }

    pb_tag_t tagval = (pb_tag_t)(low << 4);
    *tag |= tagval;
    
#if PB_NO_LARGEMSG
    // Range of tags in messages is limited to 4096,
    // make sure large tag numbers are not confused
    // after truncation to 16-bit pb_tag_t. A tag of 65535
    // can never occur in in a small message, so this
    // will cause the field data to be skipped.
    if (tagval != (low << 4))
    {
        *tag = 65535;
    }
#endif

    return true;
}

bool checkreturn pb_skip_field(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type)
{
    switch (wire_type)
    {
        case PB_WT_64BIT: return pb_read(ctx, NULL, 8);
        case PB_WT_32BIT: return pb_read(ctx, NULL, 4);

        case PB_WT_VARINT:
        {
            // This uses the low-level parse routine because we must be able
            // to skip 64-bit varints even with PB_WITHOUT_64BIT build.
            pb_size_t available;
            uint32_t low, high;
            return  pb_fill_stream_buffer(ctx, PB_VARINT_MAX_LENGTH, &available) &&
                    pb_decode_uvarint_from_buffer(ctx, available, &low, &high);
        }

        case PB_WT_STRING:
        {
            pb_size_t size;
            return pb_decode_varint_internal(ctx, &size, sizeof(size), PB_LTYPE_UVARINT) &&
                   pb_read(ctx, NULL, size);
        }

        case PB_WT_INVALID:
        default:
            PB_RETURN_ERROR(ctx, "wrong wire type");
    }
}

/* Start reading a PB_WT_STRING field.
 * This modifies the ctx->bytes_left to the length of the field data.
 * Remember to close the substream using pb_decode_close_substream().
 */
bool pb_decode_open_substream(pb_decode_ctx_t *ctx, pb_size_t *old_length)
{
    uint32_t size;
    if (!pb_decode_varint_internal(ctx, &size, sizeof(uint32_t), PB_LTYPE_UVARINT))
        return false;
    
    if (ctx->bytes_left < size)
        PB_RETURN_ERROR(ctx, "end-of-stream");

    *old_length = (pb_size_t)(ctx->bytes_left - size);
    ctx->bytes_left = (pb_size_t)size;

    return true;
}

bool pb_decode_close_substream(pb_decode_ctx_t *ctx, pb_size_t old_length)
{
    if (ctx->bytes_left > 0)
    {
        /* Read any left-over bytes from the field data */
        if (!pb_read(ctx, NULL, ctx->bytes_left))
            return false;
    }
    else if (ctx->flags & PB_DECODE_CTX_FLAG_STREAM_EOF)
    {
        // Stream callback returned end of stream status before the substream
        // was fully consumed.
        PB_RETURN_ERROR(ctx, "end-of-stream");
    }

    ctx->bytes_left = old_length;
    return true;
}

#if !PB_NO_CALLBACKS

// Find out the length of the field payload that should be passed to the field callback.
// Call close_callback_substream() when done.
static bool checkreturn open_callback_substream(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type, pb_size_t *old_length)
{
    uint32_t length = 0;

    if (wire_type == PB_WT_STRING)
    {
        if (!pb_decode_varint_internal(ctx, &length, sizeof(uint32_t), PB_LTYPE_UVARINT))
            return false;
    }
    else if (wire_type == PB_WT_32BIT)
    {
        length = 4;
    }
    else if (wire_type == PB_WT_64BIT)
    {
        length = 8;
    }
    else if (wire_type == PB_WT_VARINT)
    {
        // Read ahead in the stream buffer to find varint length
        pb_size_t available;
        length = 0;

        if (!pb_fill_stream_buffer(ctx, PB_VARINT_MAX_LENGTH, &available))
            return false;

        do
        {
            length++;
            if (length > available)
            {
                PB_RETURN_ERROR(ctx, "end-of-stream");
            }
            else if (length > PB_VARINT_MAX_LENGTH)
            {
                PB_RETURN_ERROR(ctx, "varint overflow");
            }
        } while ((ctx->rdpos[length-1] & 0x80) != 0);
    }
    else
    {
        PB_RETURN_ERROR(ctx, "wrong wire type");
    }

    // Note: this comparison also ensures that length fits in pb_size_t
    if (length > ctx->bytes_left)
    {
        PB_RETURN_ERROR(ctx, "end-of-stream");
    }

    *old_length = (pb_size_t)(ctx->bytes_left - length);
    ctx->bytes_left = (pb_size_t)length;

    return true;
}

// Restore state after callback invocation
static inline bool close_callback_substream(pb_decode_ctx_t *ctx, const pb_size_t old_length)
{
    return pb_decode_close_substream(ctx, old_length);
}
#endif

#if !PB_NO_MALLOC
// Estimate the array allocation size of packed array.
static pb_size_t get_packed_array_size(const pb_decode_ctx_t *ctx, const pb_field_iter_t *field)
{
    pb_size_t result = 0;

    if (PB_LTYPE(field->type) == PB_LTYPE_BOOL)
    {
        result = ctx->bytes_left;
    }
    else if (PB_LTYPE(field->type) == PB_LTYPE_FIXED32)
    {
        result = ctx->bytes_left / 4;
    }
    else if (PB_LTYPE(field->type) == PB_LTYPE_FIXED64)
    {
        result = ctx->bytes_left / 8;
    }
#if !PB_NO_FIXED_COUNT
    else if (field->type & PB_TYPE_FLAG_FIXARRAY)
    {
        result = field->array_size - *(pb_size_t*)field->pSize;
    }
#endif
    else
    {
#if !PB_NO_STREAM_CALLBACK
        if (ctx->stream_callback != NULL && pb_bytes_available(ctx) < ctx->bytes_left)
        {
            // Stream contents not available, make a guess.
            result = (pb_size_t)((ctx->bytes_left - 1) / field->data_size + 1);
        }
        else
#endif
        {
            // Varint, count bytes that have top bit unset.
            pb_size_t length = ctx->bytes_left;
            const pb_byte_t *p = ctx->rdpos;
            const pb_byte_t *end = p + length;

            while (p < end)
            {
                if ((*p++ & 0x80) == 0)
                {
                    result++;
                }
            }
        }
    }

    if (result == 0 && ctx->bytes_left > 0)
    {
        result = 1;
    }

    return result;
}

// Count how many times the non-packed array field occurs
static pb_size_t get_array_size(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type, const pb_field_iter_t *field)
{
    const pb_byte_t *old_rdpos = ctx->rdpos;
    pb_size_t old_length = ctx->bytes_left;
    pb_size_t count = 0;

#if !PB_NO_STREAM_CALLBACK
    if (ctx->stream_callback)
    {
        // Don't read more than what is available in memory buffer
        pb_size_t available = pb_bytes_available(ctx);
        if (available < ctx->bytes_left)
        {
            ctx->bytes_left = available;
        }
    }
#endif

    while (ctx->bytes_left > 0 && count < PB_SIZE_MAX)
    {
        pb_tag_t tag;
        pb_wire_type_t wt;
        bool eof;

        count++;

        if (!pb_skip_field(ctx, wire_type) ||
            !pb_decode_tag(ctx, &wt, &tag, &eof))
        {
#if !PB_NO_ERRMSG
            ctx->errmsg = NULL;
#endif
            break;
        }

        if (tag != field->tag || wt != wire_type)
        {
            break;
        }
    }

    ctx->rdpos = old_rdpos;
    ctx->bytes_left = old_length;

    if (count == 0)
    {
        // Always return at least 1, because otherwise errors involving
        // truncated message can go undetected in decode_array()
        count = 1;
    }

    return count;
}

#endif

// Check that the size of a repeated field to check that it can store 'new_entries' more than currently.
// Space for the new entries is memset() to zero.
// On successful return, field->pData points to first new entry.
// This function does not increment pSize, but checks that it can be done without overflow.
//
// For pointer fields, this function handles allocating space for the new entries.
static bool expand_and_zero_repeated_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field, pb_size_t new_entries)
{
    pb_size_t *size = (pb_size_t*)field->pSize;
    bool is_fixarray = ((field->type & PB_TYPE_FLAG_FIXARRAY) != 0);

    if (*size > PB_SIZE_MAX - new_entries)
    {
        PB_RETURN_ERROR(ctx, "too many array entries");
    }

    if ((*size + new_entries > field->array_size) &&
        (PB_ATYPE(field->type) != PB_ATYPE_POINTER || is_fixarray))
    {
        PB_RETURN_ERROR(ctx, "array overflow");
    }

    if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
    {
#if !PB_NO_MALLOC
        void **ptr = (void**)field->pField;

        if (is_fixarray)
        {
            if (*size == 0 && *ptr != NULL)
            {
                // The fixed array has already been allocated, but it is getting repeated.
                // To avoid losing track of existing pointers, error out the decoding.
                // This is correct as per normal protobuf rules, where repeated arrays get
                // combined and would thus overflow the fixed array count. However, non-pointer
                // fixed count arrays instead get replaced in nanopb because it currently
                // cannot detect if they occur multiple times.
                PB_RETURN_ERROR(ctx, "array overflow");
            }
            else if (*size == 0 && new_entries > 0)
            {
                // Fixed count arrays must always allocate the full number of entries on the
                // first time they are encoutered.
                new_entries = field->array_size;
            }
            else
            {
                // Nothing to do, fits within existing allocation
                new_entries = 0;
            }
        }

        if (new_entries > 0)
        {
            if (!pb_allocate_field(ctx, ptr, field->data_size, (pb_size_t)(*size + new_entries)))
                return false;

            field->pData = (char*)*ptr + multiply_size(field->data_size, (*size));
            memset(field->pData, 0, multiply_size(field->data_size, new_entries));
        }
        else
        {
            PB_OPT_ASSERT(*ptr != NULL);
            field->pData = (char*)*ptr + multiply_size(field->data_size, (*size));
        }

#else
        PB_RETURN_ERROR(ctx, "no malloc support");
#endif
    }
    else
    {
        field->pData = (char*)field->pField + multiply_size(field->data_size, (*size));

        // Note: static fixed count arrays are memset already in pb_init_static_field() and must
        // not be memset again, because that could overwrite pointers.
        if (!is_fixarray)
        {
            memset(field->pData, 0, multiply_size(field->data_size, new_entries));
        }
    }

    return true;
}

/*************************
 * Field initialization  *
 *************************/

#if !PB_CAN_ZEROINIT_MESSAGES

// Initialize statically allocated fields, possibly descending
// into submessages.
static pb_walk_retval_t pb_init_static_field(pb_walk_state_t *state)
{
    pb_field_iter_t *iter = &state->iter;

    bool init_data = true;
    if (PB_HTYPE(iter->type) == PB_HTYPE_OPTIONAL && iter->pSize != NULL)
    {
        /* Set has_field to false. Still initialize the optional field itself also. */
        *(bool*)iter->pSize = false;
    }
    else if (iter->type & PB_TYPE_FLAG_FIXARRAY)
    {
        /* Fixed count array, all items must be initialized */
        init_data = true;
    }
    else if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED)
    {
        /* REPEATED: Set array count to 0, no need to initialize contents. */
        *(pb_size_t*)iter->pSize = 0;
        init_data = false;
    }
    else if (PB_HTYPE(iter->type) == PB_HTYPE_ONEOF)
    {
        /* ONEOF: Set which_field to 0. */
        *(pb_tag_t*)iter->pSize = 0;
        init_data = false;
    }

    if (init_data)
    {
        // Submessage needs recursive initialization if it has callbacks
        // that must be skipped or fields with default values.
        // Otherwise it can be memset to 0, which is faster.
        pb_msgflag_t init_flags = (
            (PB_NO_DEFAULT_VALUES ? 0 : PB_MSGFLAG_R_HAS_DEFVAL) |
            (PB_NO_CALLBACKS      ? 0 : PB_MSGFLAG_R_HAS_CBS) |
            (PB_NO_EXTENSIONS     ? 0 : PB_MSGFLAG_R_HAS_EXTS)
        );

        if (PB_LTYPE_IS_SUBMSG(iter->type) &&
            (iter->submsg_desc->msg_flags & init_flags) != 0)
        {
            PB_OPT_ASSERT(iter->submsg_desc->struct_size == iter->data_size);
            return PB_WALK_IN;
        }
        else
        {
            /* Initialize to zeros */
            memset(iter->pData, 0, multiply_size(iter->data_size, iter->array_size));
        }
    }

    return PB_WALK_NEXT_FIELD;
}

//  Initialize message fields to default values, recursively
PB_WALK_CB_STATIC pb_walk_retval_t pb_defaults_walk_cb(pb_walk_state_t *state)
{
    pb_field_iter_t *iter = &state->iter;

    if (iter->tag == 0 || iter->message == NULL)
    {
        // End of message or empty message
        return PB_WALK_OUT;
    }

    if (state->retval == PB_WALK_OUT)
    {
        // End of submessage or extension
        return PB_WALK_NEXT_ITEM;
    }

#if !PB_NO_DEFAULT_VALUES
    pb_decode_ctx_t defctx;
    pb_tag_t tag = 0;
    pb_wire_type_t wire_type = PB_WT_VARINT;
    bool eof;

    if (iter->descriptor->default_value)
    {
        // Field default values are stored as a protobuf stream that ends with a '0' byte.
        // After the last default value is processed, tag is gets decoded as '0'.
        // This doesn't match any real fields, so we don't need to explicitly check the end.
        // Downside of this is that the length of the default value stream is not known here.
        // This uses struct_size * 16 as an approximate upper bound, just as a safe limit if
        // the termination would somehow not work. An int8_t varint field with negative default
        // value can take up to 5 bytes for tag and 10 bytes for value.
        pb_init_decode_ctx_for_buffer(&defctx, iter->descriptor->default_value, iter->descriptor->struct_size * 16);
        if (!pb_decode_tag(&defctx, &wire_type, &tag, &eof))
        {
            return PB_WALK_EXIT_ERR;
        }

        // Seek to current field
        while (tag != 0 && iter->tag > tag)
        {
            if (!pb_skip_field(&defctx, wire_type) ||
                !pb_decode_tag(&defctx, &wire_type, &tag, &eof))
            {
                return PB_WALK_EXIT_ERR;
            }
        }
    }
    else
    {
        pb_init_decode_ctx_for_buffer(&defctx, NULL, 0);
    }
#endif

    do
    {
        if (PB_LTYPE(iter->type) == PB_LTYPE_EXTENSION)
        {
#if !PB_NO_EXTENSIONS
            pb_extension_t* extension = *(pb_extension_t**)iter->pData;
            if (extension)
            {
                // Descend into extension
                return pb_walk_into(state, extension->type, pb_get_extension_data_ptr(extension));
            }
#endif
        }
        else if (PB_ATYPE(iter->type) == PB_ATYPE_POINTER)
        {
            /* Initialize array count to 0. */
            if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED)
            {
                *(pb_size_t*)iter->pSize = 0;
            }
            else if(PB_HTYPE(iter->type) == PB_HTYPE_ONEOF)
            {
                *(pb_tag_t*)iter->pSize = 0;
            }

            if (PB_LTYPE(iter->type) == PB_LTYPE_BYTES &&
                PB_HTYPE(iter->type) != PB_HTYPE_REPEATED)
            {
                /* Initialize a singular pointer-type bytes field to zero length */
                PB_OPT_ASSERT(iter->data_size == sizeof(pb_bytes_t));
                pb_bytes_t *bytes = (pb_bytes_t*)iter->pData;
                bytes->size = 0;
                bytes->bytes = NULL;
            }
            else
            {
                /* Initialize the pointer to NULL. */
                *(void**)iter->pField = NULL;
            }
        }
        else if (PB_ATYPE(iter->type) == PB_ATYPE_CALLBACK)
        {
            /* Don't overwrite callback field contents */
            continue;
        }
        else if (PB_ATYPE(iter->type) == PB_ATYPE_STATIC)
        {
            pb_walk_retval_t retval = pb_init_static_field(state);
            if (retval == PB_WALK_IN)
                return retval;

#if !PB_NO_DEFAULT_VALUES
            /* Only static fields can have default values */
            if (iter->tag == tag)
            {
                /* We have a default value for this field, read it out and read the next tag. */
                if (!decode_basic_field(&defctx, iter))
                    return PB_WALK_EXIT_ERR;

                if (!pb_decode_tag(&defctx, &wire_type, &tag, &eof))
                    return PB_WALK_EXIT_ERR;

                /* The has_field should still be set to false */
                if (PB_HTYPE(iter->type) == PB_HTYPE_OPTIONAL && iter->pSize != NULL)
                    *(bool*)iter->pSize = false;
            }
#endif
        }
    } while (pb_field_iter_next(iter));

    return PB_WALK_OUT;
}

#endif

/*************************
 * Decode a single field *
 *************************/

// Decode the payload of a single data item, based on the LTYPE datatype
// Submessages are handled separately in pb_decode_walk_cb().
static bool checkreturn decode_basic_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field)
{
    // Wire type is already checked in pb_decode_walk_cb().
    switch (PB_LTYPE(field->type))
    {
        case PB_LTYPE_BOOL:
            return pb_decode_bool(ctx, (bool*)field->pData);

        case PB_LTYPE_VARINT:
        case PB_LTYPE_UVARINT:
        case PB_LTYPE_SVARINT:
            return pb_decode_varint_internal(ctx, field->pData, (uint_fast8_t)field->data_size, PB_LTYPE(field->type));

        case PB_LTYPE_FIXED32:
            return pb_decode_fixed32(ctx, field->pData);

        case PB_LTYPE_FIXED64:
#if PB_CONVERT_DOUBLE_FLOAT
            if (field->data_size == sizeof(float))
            {
                return pb_decode_double_as_float(ctx, (float*)field->pData);
            }
#endif

#if PB_WITHOUT_64BIT
            PB_RETURN_ERROR(ctx, "invalid data_size");
#else
            return pb_decode_fixed64(ctx, field->pData);
#endif

        case PB_LTYPE_BYTES:
            return pb_dec_bytes(ctx, field);

        case PB_LTYPE_STRING:
            return pb_dec_string(ctx, field);

#if !PB_NO_FIXED_COUNT
        case PB_LTYPE_FIXED_LENGTH_BYTES:
            return pb_dec_fixed_length_bytes(ctx, field);
#endif

        default:
            // Shouldn't happen unless there is an error in descriptor
            PB_OPT_ASSERT(false);
            PB_RETURN_ERROR(ctx, "invalid field type");
    }
}

// Decode any non-repeated non-callback non-submessage field type
static bool checkreturn decode_scalar_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field)
{
    if (field->pSize != NULL)
    {
        if (PB_HTYPE(field->type) == PB_HTYPE_OPTIONAL)
        {
            *(bool*)field->pSize = true;
        }
        else if (PB_HTYPE(field->type) == PB_HTYPE_ONEOF)
        {
            *(pb_tag_t*)field->pSize = field->tag;
        }
    }

    if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
    {
#if PB_NO_MALLOC
        PB_RETURN_ERROR(ctx, "no malloc support");
#else
        if (PB_LTYPE(field->type) == PB_LTYPE_STRING ||
            PB_LTYPE(field->type) == PB_LTYPE_BYTES)
        {
            /* pb_dec_string and pb_dec_bytes handle allocation themselves */
            field->pData = field->pField;
        }
        else
        {
            if (!pb_allocate_field(ctx, (void**)field->pField, field->data_size, 1))
                return false;

            field->pData = *(void**)field->pField;
        }
#endif
    }
    else
    {
        PB_OPT_ASSERT(field->pData != NULL);
    }

    return decode_basic_field(ctx, field);
}

// Decode unpacked non-submessage arrays
static bool checkreturn decode_array(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type, pb_field_iter_t *field)
{
    pb_size_t *size = (pb_size_t*)field->pSize;
    pb_size_t remain = 1;

    if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
    {
#if PB_NO_MALLOC
        PB_UNUSED(wire_type);
        PB_RETURN_ERROR(ctx, "no malloc support");
#else
        if (!pb_fill_stream_buffer(ctx, ctx->bytes_left, NULL))
            return false;

        // We decode as many consecutive items as there are, to
        // reduce the number of separate allocations.
        remain = get_array_size(ctx, wire_type, field);

        if (*size > PB_SIZE_MAX - remain)
            PB_RETURN_ERROR(ctx, "too many array entries");

        if (!expand_and_zero_repeated_field(ctx, field, remain))
            return false;
#endif
    }
    else
    {
        if (*size >= field->array_size)
            PB_RETURN_ERROR(ctx, "array overflow");

        field->pData = (char*)field->pField + multiply_size(field->data_size, (*size));
    }

    while (remain > 0)
    {
        // Expand the size before decoding to ensure that any allocations inside
        // bytes/strings are freed even if the decoding fails.
        (*size)++;
        remain--;

        if (!decode_basic_field(ctx, field))
        {
            return false;
        }

#if !PB_NO_MALLOC
        // Decode tag for the following field
        if (remain > 0)
        {
            pb_tag_t new_tag;
            pb_wire_type_t new_wt;
            bool eof;
            if (!pb_decode_tag(ctx, &new_wt, &new_tag, &eof))
            {
                return false;
            }

            if (new_tag != field->tag || new_wt != wire_type)
            {
                // Shouldn't happen unless there is an internal bug
                PB_OPT_ASSERT(false);
                PB_RETURN_ERROR(ctx, "wrong tag");
            }

            field->pData = (char*)field->pData + field->data_size;
        }
#endif
    }

    return true;
}

// Decode packed arrays of any non-callback field type
static bool checkreturn decode_packed_array(pb_decode_ctx_t *ctx, pb_field_iter_t *field)
{
    bool status = true;
    bool is_ptr = (PB_ATYPE(field->type) == PB_ATYPE_POINTER);
    pb_size_t old_length;
    pb_size_t *size = (pb_size_t*)field->pSize;
    pb_size_t allocated_size;

    if (is_ptr)
    {
#if PB_NO_MALLOC
        PB_RETURN_ERROR(ctx, "no malloc support");
#else
        allocated_size = *size;
#endif
    }
    else
    {
        field->pData = (char*)field->pField + multiply_size(field->data_size, (*size));
        allocated_size = field->array_size;
    }

    if (!pb_decode_open_substream(ctx, &old_length))
        return false;

    while (ctx->bytes_left > 0)
    {
        if (*size >= allocated_size)
        {
#if !PB_NO_MALLOC
            if (is_ptr)
            {
                // Grow the array size.
                // This tries to estimate the number of remaining entries to minimize
                // the number of reallocs needed.
                pb_size_t remain = get_packed_array_size(ctx, field);

                if (!expand_and_zero_repeated_field(ctx, field, remain))
                {
                    status = false;
                    break;
                }

                allocated_size += remain;
            }
            else
#endif
            {
                PB_SET_ERROR(ctx, "array overflow");
                status = false;
                break;
            }
        }

        // Decode the array entry
        if (!decode_basic_field(ctx, field))
        {
            status = false;
            break;
        }

        (*size)++;
        field->pData = (char*)field->pData + field->data_size;
    }

    if (!pb_decode_close_substream(ctx, old_length))
        return false;

    return status;
}

/*********************
 * Decode all fields *
 *********************/

// State flags apply to all recursion levels.
// Frame flags apply to single level, and are used for unsetting state flags.

#if !PB_NO_DEFAULT_VALUES
#define PB_DECODE_WALK_STATE_FLAG_SET_DEFAULTS      (uint_least16_t)1
#define PB_DECODE_WALK_FRAME_FLAG_END_DEFAULTS      (uint_least16_t)1
#endif

#if !PB_NO_MALLOC
#define PB_DECODE_WALK_STATE_FLAG_RELEASE_FIELD     (uint_least16_t)2
#define PB_DECODE_WALK_FRAME_FLAG_END_RELEASE       (uint_least16_t)2
#endif

static inline pb_walk_stacksize_t stacksize_for_msg(const pb_msgdesc_t *msgdesc)
{
    pb_walk_stacksize_t stacksize = sizeof(pb_decode_walk_stackframe_t);

#if !PB_NO_REQUIRED_FIELD_CHECK
    // Round upwards the needed number of bytes to store required_field_count bits
    stacksize += (pb_walk_stacksize_t)((msgdesc->required_field_count + CHAR_BIT - 1) / CHAR_BIT);
#else
    PB_UNUSED(msgdesc);
#endif

    return stacksize;
}

static void set_required_field_present(pb_walk_state_t *state)
{
#if !PB_NO_REQUIRED_FIELD_CHECK
    unsigned char *req_array = (unsigned char*)state->stack + sizeof(pb_decode_walk_stackframe_t);
    pb_fieldidx_t idx = state->iter.required_field_index;
    req_array[idx / CHAR_BIT] = (unsigned char)(req_array[idx / CHAR_BIT] | (1 << (idx % CHAR_BIT)));
#else
    PB_UNUSED(state);
#endif
}

static bool check_all_required_fields_present(pb_walk_state_t *state)
{
#if !PB_NO_REQUIRED_FIELD_CHECK
    unsigned char *req_array = (unsigned char*)state->stack + sizeof(pb_decode_walk_stackframe_t);
    pb_fieldidx_t count = state->iter.descriptor->required_field_count;

    while (count >= CHAR_BIT)
    {
        unsigned char inverted_bits = (unsigned char)(~(*req_array++));
        count -= 8;
        if (inverted_bits != 0)
        {
            // At least one bit is zero
            return false;
        }
    }

    if (count > 0)
    {
        unsigned char inverted_bits = (unsigned char)(~(*req_array++));
        unsigned char mask = (unsigned char)((1 << count) - 1);
        if ((inverted_bits & mask) != 0)
        {
            // There is zero bit among the lowest 'count' bits
            return false;
        }
    }
#else
    PB_UNUSED(state);
#endif

    return true;
}

#if !PB_NO_MALLOC

// Check if there is old data in the oneof union that needs to be released
// prior to replacing it with a new value.
// Return value:
//   PB_WALK_NEXT_ITEM => ok, released or no release needed
//   PB_WALK_IN => release requires recursion, field->pData has been adjusted to the old field
//   PB_WALK_EXIT_ERR => release failed
static pb_walk_retval_t release_oneof(pb_walk_state_t *state, pb_field_iter_t *field, bool submsg_released)
{
    pb_decode_ctx_t *ctx = (pb_decode_ctx_t*)state->ctx;
    pb_field_iter_t old_field = *field;
    pb_tag_t old_tag = *(pb_tag_t*)field->pSize; /* Previous which_ value */
    pb_tag_t new_tag = field->tag; /* New which_ value */

    if (old_tag == 0)
        return PB_WALK_NEXT_ITEM; /* Ok, no old data in union */

    if (old_tag == new_tag)
        return PB_WALK_NEXT_ITEM; /* Ok, old data is of same type => merge */

    /* Release old data. The find can fail if the message struct contains
     * invalid data. */
    if (!pb_field_iter_find(&old_field, old_tag, NULL))
    {
        PB_SET_ERROR(ctx, "invalid oneof tag");
        return PB_WALK_EXIT_ERR;
    }

    pb_type_t type = old_field.type;
    if (PB_LTYPE_IS_SUBMSG(type) && PB_ATYPE(type) != PB_ATYPE_CALLBACK && !submsg_released)
    {
        if (old_field.submsg_desc->msg_flags & PB_MSGFLAG_R_HAS_PTRS)
        {
            // Recurse into the *old* submessage.
            // After it's done, pb_walk() restores iterator to point to the new field type
            return pb_walk_into(state, old_field.submsg_desc, old_field.pData);
        }
    }

    pb_release_single_field(ctx, &old_field);

    *(pb_tag_t*)field->pSize = 0;

    if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
    {
        field->pData = NULL;
    }
    else
    {
        memset(field->pData, 0, field->data_size);
    }

    return PB_WALK_NEXT_ITEM;
}
#endif

#if !PB_NO_CALLBACKS
static bool decode_callback_field(pb_decode_ctx_t *ctx, pb_wire_type_t wire_type, pb_field_iter_t *field)
{
    bool status = true;

    if (PB_HTYPE(field->type) == PB_HTYPE_ONEOF)
    {
        *(pb_tag_t*)field->pSize = field->tag;
    }

    // Open a substream with limited length.
    // This informs the callback how much it can read.
    pb_size_t old_length = ctx->bytes_left;
    if (!open_callback_substream(ctx, wire_type, &old_length))
        status = false;

#if !PB_NO_STRUCT_FIELD_CALLBACK
    // SUBMSG_W_CB is meant to be used with oneof fields, where it permits
    // configuring fields inside a oneof.
    if (status && PB_LTYPE(field->type) == PB_LTYPE_SUBMSG_W_CB && field->pSize != NULL)
    {
        pb_callback_t* callback;
        *(pb_tag_t*)field->pSize = field->tag;
        callback = (pb_callback_t*)field->pSize - 1;

        if (callback->funcs.decode)
        {
            if (!callback->funcs.decode(ctx, field, &callback->arg))
            {
                PB_SET_ERROR(ctx, "callback failed");
                status = false;
            }
        }
    }
#endif

    // Call callback until all data has been processed or callback stops reading
    while (status)
    {
        pb_size_t prev_bytes_left = ctx->bytes_left;
        bool handled = false;

#if !PB_NO_CONTEXT_FIELD_CALLBACK
        if (ctx->field_callback)
        {
            if (!ctx->field_callback(ctx, field))
            {
                status = false;
                break;
            }
            else if (ctx->bytes_left < prev_bytes_left)
            {
                handled = true;
            }
        }
#endif

#if !PB_NO_NAME_FIELD_CALLBACK
        if (!handled && field->descriptor->field_callback != NULL)
        {
            // Note: pb_default_field_callback() handles pb_callback_t
            if (!field->descriptor->field_callback(ctx, NULL, field))
            {
                status = false;
                break;
            }
        }
#elif !PB_NO_STRUCT_FIELD_CALLBACK
        if (!handled && !pb_default_field_callback(ctx, NULL, field))
        {
            status = false;
            break;
        }
#else
        PB_UNUSED(handled);
#endif

        if (ctx->bytes_left == prev_bytes_left || ctx->bytes_left == 0)
        {
            // If no-one is handling this field, let close_callback_substream() discard it.
            break;
        }
    }

    if (!close_callback_substream(ctx, old_length))
    {
        status = false;
    }

    if (!status)
    {
        // Make sure that there is at least some error message if
        // it wasn't already set.
        PB_SET_ERROR(ctx, "callback failed");
    }

    return status;
}
#endif

#if !PB_NO_CONTEXT_FIELD_CALLBACK
static pb_type_t get_type_for_unknown_field(pb_wire_type_t wire_type)
{
    switch (wire_type)
    {
        case PB_WT_32BIT: return (PB_ATYPE_CALLBACK | PB_HTYPE_OPTIONAL | PB_LTYPE_FIXED32);
        case PB_WT_64BIT: return (PB_ATYPE_CALLBACK | PB_HTYPE_OPTIONAL | PB_LTYPE_FIXED64);
        case PB_WT_VARINT: return (PB_ATYPE_CALLBACK | PB_HTYPE_OPTIONAL | PB_LTYPE_VARINT);
        case PB_WT_STRING:
        default:           return (PB_ATYPE_CALLBACK | PB_HTYPE_OPTIONAL | PB_LTYPE_BYTES);
    }
}
#endif

static pb_walk_retval_t decode_submsg(pb_decode_ctx_t *ctx, pb_walk_state_t *state)
{
    pb_field_iter_t *field = &state->iter;
    pb_decode_walk_stackframe_t *frame = (pb_decode_walk_stackframe_t*)state->stack;

    if (field->submsg_desc == NULL)
    {
        PB_SET_ERROR(ctx, "null descriptor");
        return PB_WALK_EXIT_ERR;
    }

    if (!pb_decode_open_substream(ctx, &frame->old_length))
        return PB_WALK_EXIT_ERR;

    bool need_init = false;

    if (PB_HTYPE(field->type) == PB_HTYPE_REPEATED)
    {
        if (!expand_and_zero_repeated_field(ctx, field, 1))
            return PB_WALK_EXIT_ERR;

        *(pb_size_t*)field->pSize += 1;
        need_init = true;
    }
    else if (!field->pData)
    {
#if !PB_NO_MALLOC
        if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
        {
            if (!pb_allocate_field(ctx, (void**)field->pField, field->data_size, 1))
                return PB_WALK_EXIT_ERR;

            field->pData = *(void**)field->pField;
            memset(field->pData, 0, field->data_size);
            need_init = true;
        }
#else
        PB_SET_ERROR(ctx, "no malloc support");
        return PB_WALK_EXIT_ERR;
#endif
    }

    if (PB_HTYPE(field->type) == PB_HTYPE_OPTIONAL && field->pSize != NULL)
    {
        *(bool*)field->pSize = true;
    }
    else if (PB_HTYPE(field->type) == PB_HTYPE_ONEOF)
    {
        pb_tag_t *which_field = (pb_tag_t*)field->pSize;
        if (*which_field != field->tag)
        {
            memset(field->pData, 0, field->data_size);
            *(pb_tag_t*)field->pSize = field->tag;
            need_init = true;
        }
    }

    if (need_init)
    {
#if !PB_NO_DEFAULT_VALUES
        // Check if it has default values to apply
        // The default values will get applied recursively, and normal
        // decoding resumes when WALK_OUT is returned to this frame.
        if (field->submsg_desc->msg_flags & PB_MSGFLAG_R_HAS_DEFVAL)
        {
            state->flags |= PB_DECODE_WALK_STATE_FLAG_SET_DEFAULTS;
            frame->flags |= PB_DECODE_WALK_FRAME_FLAG_END_DEFAULTS;
        }
#endif
    }

#if !PB_NO_STRUCT_FIELD_CALLBACK
    /* Submessages can have a separate message-level callback that is called
     * before decoding the message. Typically it is used to set callback fields
     * inside oneofs. */
    if (PB_LTYPE(field->type) == PB_LTYPE_SUBMSG_W_CB
        && field->pSize != NULL
        && (field->type & PB_TYPE_FLAG_FIXARRAY) == 0)
    {
        /* Message callback is stored right before pSize. */
        pb_callback_t *callback = (pb_callback_t*)field->pSize - 1;
        bool status = true;
        if (callback->funcs.decode)
        {
            status = callback->funcs.decode(ctx, field, &callback->arg);
        }

        if (!status || ctx->bytes_left == 0)
        {
            status &= pb_decode_close_substream(ctx, frame->old_length);

            if (status)
                return PB_WALK_NEXT_ITEM;
            else
                return PB_WALK_EXIT_ERR;
        }
    }
#endif

    /* Descend to iterate through submessage fields */
    PB_OPT_ASSERT(field->submsg_desc->struct_size == field->data_size);
    state->next_stacksize = stacksize_for_msg(field->submsg_desc);
    return PB_WALK_IN;
}

PB_WALK_CB_STATIC pb_walk_retval_t pb_decode_walk_cb(pb_walk_state_t *state)
{
    pb_field_iter_t *iter = &state->iter;
    pb_decode_ctx_t *ctx = (pb_decode_ctx_t*)state->ctx;
    pb_decode_walk_stackframe_t *frame = (pb_decode_walk_stackframe_t*)state->stack;

    // Tag and wire type of next field from the input stream
    pb_tag_t tag = 0;
    pb_wire_type_t wire_type = PB_WT_VARINT;
    bool eof = false;
    bool skip_decode_tag = false;

#if !PB_NO_DEFAULT_VALUES
    if (state->flags & PB_DECODE_WALK_STATE_FLAG_SET_DEFAULTS)
    {
        if (frame->flags & PB_DECODE_WALK_FRAME_FLAG_END_DEFAULTS)
        {
            // Setting defaults finished, now proceed to decoding
            frame->flags = 0;
            state->flags = 0;
            return PB_WALK_IN;
        }
        else
        {
            // We are setting default values for a new submessage
            return pb_defaults_walk_cb(state);
        }
    }
    else
#endif

#if !PB_NO_MALLOC
    if (state->flags & PB_DECODE_WALK_STATE_FLAG_RELEASE_FIELD)
    {
        if (frame->flags & PB_DECODE_WALK_FRAME_FLAG_END_RELEASE)
        {
            // Old oneof field has been released, proceed to decoding
            // the new one. This will happen through the loop below.
            // Tag of the new field has already been read.
            frame->flags = 0;
            state->flags = 0;
            tag = iter->tag;
            wire_type = (pb_wire_type_t)frame->old_length;
            skip_decode_tag = true;
            frame->old_length = 0;

            // Still need to release the top-level pointer
            pb_walk_retval_t r = release_oneof(state, iter, true);
            PB_OPT_ASSERT(r == PB_WALK_NEXT_ITEM);
        }
        else
        {
            return pb_release_walk_cb(state);
        }
    }
    else
#endif
    if (state->retval == PB_WALK_OUT)
    {
        // Close the substream opened for the submessage
        if (!pb_decode_close_substream(ctx, frame->old_length))
            return PB_WALK_EXIT_ERR;
    }

    PB_OPT_ASSERT(state->stacksize >= stacksize_for_msg(iter->descriptor));

    // Each loop iteration reads one field tag from the input stream
    while (skip_decode_tag || pb_decode_tag(ctx, &wire_type, &tag, &eof))
    {
        skip_decode_tag = false;

        // Protobuf prohibits zero tag in messages, so this indicates an invalid
        // message. Previously nanopb supported null terminated messages, but this
        // support is now provided in user code. See tests/framing.
        if (tag == 0)
        {
            PB_SET_ERROR(ctx, "zero tag");
            return PB_WALK_EXIT_ERR;
        }

        // Find the descriptor for this field
        // Usually fields are encoded in numeric order so the search only
        // needs to advance by one field.
        pb_extension_t *extension = NULL;
        if (!pb_field_iter_find(iter, tag, &extension))
        {
#if !PB_NO_CONTEXT_FIELD_CALLBACK
            if (ctx->field_callback)
            {
                // Create a fake callback field that matches the unknown field,
                // so that we can pass it to the field callback. If the callback
                // does not handle the field, it gets skipped by
                // decode_callback_field().
                iter->tag = tag;
                iter->type = get_type_for_unknown_field(wire_type);
                iter->submsg_desc = NULL;
                iter->index = iter->descriptor->field_count;
                iter->pData = iter->pField = iter->pSize = NULL;
                iter->data_size = 0;
                iter->array_size = 0;
            }
            else
#endif
            {
                // Discard the input data for this field
                if (!pb_skip_field(ctx, wire_type))
                {
                    return PB_WALK_EXIT_ERR;
                }

                continue;
            }
        }

        if (extension)
        {
#if !PB_NO_EXTENSIONS
            // Load iterator information for the extension field contents.
            // Iterator will resume in the parent message after the extension
            // is done.
            if (!pb_field_iter_load_extension(iter, extension))
            {
                PB_SET_ERROR(ctx, "invalid extension");
                return PB_WALK_EXIT_ERR;
            }

            extension->found = true;
#else
            if (!pb_skip_field(ctx, wire_type))
            {
                return PB_WALK_EXIT_ERR;
            }

            continue;
#endif
        }
        else if (PB_HTYPE(iter->type) == PB_HTYPE_REQUIRED)
        {
            set_required_field_present(state);
        }

        if (PB_HTYPE(iter->type) == PB_HTYPE_ONEOF && *(pb_tag_t*)iter->pSize != tag)
        {
#if !PB_NO_MALLOC
            // Release old value of the oneof field
            pb_walk_retval_t retval = release_oneof(state, iter, false);
            if (retval != PB_WALK_NEXT_ITEM)
            {
                if (retval == PB_WALK_IN)
                {
                    // We need to descend into a submessage to fully release the oneof field.
                    // After the release is done, we will resume decoding, and release_oneof()
                    // will then return PB_WALK_NEXT_ITEM immediately.
                    state->flags |= PB_DECODE_WALK_STATE_FLAG_RELEASE_FIELD;
                    frame->flags |= PB_DECODE_WALK_FRAME_FLAG_END_RELEASE;
                    frame->old_length = (pb_size_t)wire_type;
                }
                return retval;
            }
#endif

            if (PB_ATYPE(iter->type) == PB_ATYPE_POINTER)
            {
                // Clear pointer that may have garbage value from another oneof field
                if (PB_LTYPE(iter->type) == PB_LTYPE_BYTES)
                {
                    memset(iter->pField, 0, sizeof(pb_bytes_t));
                }
                else
                {
                    *(void**)iter->pField = NULL;
                }
            }
            else
            {
                // Clear any data that may have been decoded for another oneof field
                // that has come before this field.
                memset(iter->pData, 0, iter->data_size);
            }

            *(pb_tag_t*)iter->pSize = 0;
        }

        if (PB_ATYPE(iter->type) == PB_ATYPE_CALLBACK)
        {
#if !PB_NO_CALLBACKS
            if (!decode_callback_field(ctx, wire_type, iter))
            {
                return PB_WALK_EXIT_ERR;
            }
#else
            if (!pb_skip_field(ctx, wire_type))
            {
                return PB_WALK_EXIT_ERR;
            }
#endif
            continue;
        }

        if (wire_type != pb_ltype_to_wire_type(iter->type) &&
            (wire_type != PB_WT_STRING ||
             PB_LTYPE(iter->type) > PB_LTYPE_LAST_PACKABLE ||
             PB_HTYPE(iter->type) != PB_HTYPE_REPEATED))
        {
            PB_SET_ERROR(ctx, "wrong wire type");
            return PB_WALK_EXIT_ERR;
        }

#if !PB_NO_FIXED_COUNT
        if (iter->type & PB_TYPE_FLAG_FIXARRAY)
        {
            // This is a fixed count array
            // There is no count field in the message structure, so the count is tracked
            // as part of our stackframe.
            if (iter->tag != frame->fixarray_tag)
            {
                if (frame->fixarray_count > 0)
                {
                    // Decoding of previous fixed count array was not finished
                    PB_SET_ERROR(ctx, "fixed_count mismatch");
                    return PB_WALK_EXIT_ERR;
                }

                frame->fixarray_tag = iter->tag;
                frame->fixarray_count = 0;
            }
            else
            {
                // fixarray_count is switched between "items decoded" and "items remaining"
                // This permits verifying the total count without reseeking the iterator.
                frame->fixarray_count = iter->array_size - frame->fixarray_count;
            }

            iter->pSize = &frame->fixarray_count;
        }
#endif

        pb_walk_retval_t retval = PB_WALK_NEXT_ITEM;

        if (PB_LTYPE_IS_SUBMSG(iter->type) && PB_ATYPE(iter->type) != PB_ATYPE_CALLBACK)
        {
            // Descend into submessage decoding
            retval = decode_submsg(ctx, state);
        }
        else if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED)
        {
            if (wire_type == PB_WT_STRING && PB_LTYPE(iter->type) <= PB_LTYPE_LAST_PACKABLE)
            {
                if (!decode_packed_array(ctx, iter))
                    retval = PB_WALK_EXIT_ERR;
            }
            else
            {
                if (!decode_array(ctx, wire_type, iter))
                    retval = PB_WALK_EXIT_ERR;
            }
        }
        else
        {
            if (!decode_scalar_field(ctx, iter))
                retval = PB_WALK_EXIT_ERR;
        }

#if !PB_NO_FIXED_COUNT
        if (iter->type & PB_TYPE_FLAG_FIXARRAY)
        {
            // fixarray_count is switched between "items decoded" and "items remaining"
            // This permits verifying the total count without reseeking the iterator.
            PB_OPT_ASSERT(frame->fixarray_count <= iter->array_size);
            frame->fixarray_count = iter->array_size - frame->fixarray_count;
        }
#endif

        if (retval != PB_WALK_NEXT_ITEM)
        {
            return retval;
        }
    }

    if (!eof)
    {
        // pb_decode_tag() returned error before end of stream
        return PB_WALK_EXIT_ERR;
    }

    if (!check_all_required_fields_present(state))
    {
        PB_SET_ERROR(ctx, "missing required field");
        return PB_WALK_EXIT_ERR;
    }

#if !PB_NO_FIXED_COUNT
    if (frame->fixarray_count > 0)
    {
        PB_SET_ERROR(ctx, "fixed_count mismatch");
        return PB_WALK_EXIT_ERR;
    }
#endif

    return PB_WALK_OUT;
}

#if !PB_NO_MALLOC
// Release allocations of a message that failed to decode. When a decode walk
// state is already active (nested decode from a callback), reuse it instead of
// allocating a second walk stack buffer through pb_release_s().
static void pb_release_on_decode_error(pb_decode_ctx_t *ctx, const pb_msgdesc_t *msgdesc,
                                       void *dest_struct, size_t struct_size)
{
    pb_walk_state_t *state = ctx->walk_state;
    if (state != NULL &&
        state->callback == PB_WALK_CB(pb_decode_walk_cb) &&
        state->ctx == ctx)
    {
        pb_field_iter_t orig_iter = state->iter;
        uint32_t old_flags = state->flags;
        bool raised_depth = false;
        bool released;

        // A positive depth baseline makes pb_walk() return at the boundary of the
        // destination message instead of continuing into the parent message.
        // pb_decode_walk_reuse() already has its own baseline.
        if (state->depth == 0)
        {
            state->depth = 1;
            raised_depth = true;
        }

        state->flags = 0;
        state->iter.pData = dest_struct;
        state->iter.submsg_desc = msgdesc;
        state->retval = PB_WALK_IN;
        state->callback = PB_WALK_CB(pb_release_walk_cb);
        state->next_stacksize = 0;
        released = pb_walk(state);

        state->callback = PB_WALK_CB(pb_decode_walk_cb);
        state->iter = orig_iter;
        state->flags = old_flags;
        if (raised_depth)
            state->depth = 0;

        if (released)
            return;
        // The active walk state did not have enough nesting or stack budget to
        // release the whole message. Fall back to standalone release for the rest.
    }

    (void)pb_release_s(ctx, msgdesc, dest_struct, struct_size);
}
#endif

// Allocate stack buffer and run pb_walk() for decoding the message
static bool checkreturn pb_decode_walk_begin(pb_decode_ctx_t *ctx, const pb_msgdesc_t *msgdesc, void *dest_struct)
{
    pb_walk_state_t state;
    bool status;
    PB_WALK_DECLARE_STACKBUF(PB_DECODE_INITIAL_STACKSIZE) stackbuf;

    /* Set default values, if needed */
    if ((ctx->flags & PB_DECODE_CTX_FLAG_NOINIT) == 0)
    {
#if PB_CAN_ZEROINIT_MESSAGES
        memset(dest_struct, 0, msgdesc->struct_size);
#else
        (void)pb_walk_init(&state, msgdesc, dest_struct, PB_WALK_CB(pb_defaults_walk_cb));
        PB_WALK_SET_STACKBUF(&state, stackbuf);
        if (!pb_walk(&state))
        {
            PB_RETURN_ERROR(ctx, "failed to set defaults");
        }
#endif
    }

#if !PB_NO_STREAM_CALLBACK
    if (ctx->stream_callback != NULL)
    {
        if (ctx->buffer_size < PB_VARINT_MAX_LENGTH)
            PB_RETURN_ERROR(ctx, "need buffer");
    }
#endif

    /* Decode the message */
    (void)pb_walk_init(&state, msgdesc, dest_struct, PB_WALK_CB(pb_decode_walk_cb));
    PB_WALK_SET_STACKBUF(&state, stackbuf);
    state.ctx = ctx;
    state.next_stacksize = stacksize_for_msg(msgdesc);

    pb_walk_state_t *old_walkstate = ctx->walk_state;
    ctx->walk_state = &state;
    status = pb_walk(&state);
    ctx->walk_state = old_walkstate;

    if (!status)
    {
        PB_SET_ERROR(ctx, state.errmsg);

#if !PB_NO_MALLOC
        (void)pb_walk_init(&state, msgdesc, dest_struct, PB_WALK_CB(pb_release_walk_cb));
        PB_WALK_SET_STACKBUF(&state, stackbuf);
        state.ctx = ctx;
        (void)pb_walk(&state);
#endif

        return false;
    }

    return true;
}

// Reuse already allocated pb_walk_state_t and decode the message
static bool checkreturn pb_decode_walk_reuse(pb_decode_ctx_t *ctx, const pb_msgdesc_t *msgdesc, void *dest_struct)
{
    bool status = true;
#if !PB_NO_MALLOC
    bool initialized = true;
#endif
    pb_walk_state_t *state = ctx->walk_state;
    void *orig_pData = state->iter.pData;
    uint32_t old_flags = state->flags;
    state->depth += 1;

    /* Set default values, if needed */
    if ((ctx->flags & PB_DECODE_CTX_FLAG_NOINIT) == 0)
    {
#if PB_CAN_ZEROINIT_MESSAGES
        memset(dest_struct, 0, msgdesc->struct_size);
#else
        state->flags = 0;
        state->iter.pData = dest_struct;
        state->iter.submsg_desc = msgdesc;
        state->retval = PB_WALK_IN;
        state->callback = PB_WALK_CB(pb_defaults_walk_cb);
        state->next_stacksize = 0;
        if (!pb_walk(state))
        {
            PB_SET_ERROR(ctx, "failed to set defaults");
            status = false;
#if !PB_NO_MALLOC
            // The destination was never initialized, so it must not be released.
            initialized = false;
#endif
        }
        state->callback = PB_WALK_CB(pb_decode_walk_cb);
#endif
    }

    /* Decode message contents */
    if (status)
    {
        state->flags = 0;
        state->iter.pData = dest_struct;
        state->iter.submsg_desc = msgdesc;
        state->retval = PB_WALK_IN;
        state->next_stacksize = stacksize_for_msg(msgdesc);
        if (!pb_walk(state))
        {
            PB_SET_ERROR(ctx, state->errmsg);
            status = false;
        }
    }

    /* Release allocations on failure. If setting defaults failed, the
     * destination was never initialized and must not be released. */
#if !PB_NO_MALLOC
    if (!status && initialized)
    {
        pb_release_on_decode_error(ctx, msgdesc, dest_struct, msgdesc->struct_size);
    }
#endif

    state->iter.pData = orig_pData;
    state->flags = old_flags;
    state->depth -= 1;

    return status;
}


bool checkreturn pb_decode_s(pb_decode_ctx_t *ctx, const pb_msgdesc_t *msgdesc,
                             void *dest_struct, size_t struct_size)
{
    // Error in struct_size is typically caused by forgetting to rebuild .pb.c file
    // or by it having different compilation options.
    // NOTE: On GCC, sizeof(*(void*)) == 1
    if (msgdesc->struct_size != struct_size && struct_size > 1)
        PB_RETURN_ERROR(ctx, "struct_size mismatch");

    bool status = true;
    pb_decode_ctx_flags_t orig_flags = ctx->flags;
    pb_size_t old_length = 0;

    if (ctx->flags & PB_DECODE_CTX_FLAG_DELIMITED)
    {
        if (!pb_decode_open_substream(ctx, &old_length))
        {
#if !PB_NO_MALLOC
            if (ctx->flags & PB_DECODE_CTX_FLAG_NOINIT)
            {
                // With PB_DECODE_NOINIT the structure may already hold data
                // from an earlier decode. Release it like on any other error.
                pb_release_on_decode_error(ctx, msgdesc, dest_struct, struct_size);
            }
#endif
            return false;
        }
    }

    // Clear flags:
    // PB_DECODE_CTX_FLAG_DELIMITED: This is handled above, clear it to avoid
    // it accidentally applying to recursive calls from user callbacks.
    //
    // PB_DECODE_CTX_FLAG_STREAM_EOF: Clear this at beginning of decode, it is
    // set by pb_readbyte() if EOF happens.
    ctx->flags &= (pb_decode_ctx_flags_t)~(PB_DECODE_CTX_FLAG_DELIMITED | PB_DECODE_CTX_FLAG_STREAM_EOF);

    if (ctx->walk_state != NULL &&
        ctx->walk_state->callback == PB_WALK_CB(pb_decode_walk_cb) &&
        ctx->walk_state->ctx == ctx)
    {
        // Reuse existing walk state variable to conserve stack space
        status = pb_decode_walk_reuse(ctx, msgdesc, dest_struct);
    }
    else
    {
        // Allocate new walk state on stack
        status = pb_decode_walk_begin(ctx, msgdesc, dest_struct);
    }

    if (orig_flags & PB_DECODE_CTX_FLAG_DELIMITED)
    {
        ctx->flags |= PB_DECODE_CTX_FLAG_DELIMITED;
        if (!pb_decode_close_substream(ctx, old_length))
            status = false;
    }
    
    return status;
}

/*********************************
 * Memory allocation and release *
 *********************************/

#if !PB_NO_MALLOC

/* Allocate storage for 'array_size' entries each of 'data_size' bytes.
 * Uses either the allocator defined by ctx or the default allocator.
 * Pointer to allocate memory is stored in '*ptr'.
 *
 * If old value of '*ptr' is not NULL, realloc is done to expand the allocation.
 * During realloc, the value of '*ptr' may change (old data is copied to new storage).
 *
 * On failure, false is returned and '*ptr' remains unchanged.
 */
bool pb_allocate_field(pb_decode_ctx_t *ctx, void **ptr, pb_size_t data_size, pb_size_t array_size)
{
    PB_OPT_ASSERT(ptr != NULL);

    /* Check for multiplication overflows.
     * This code avoids the costly division if the sizes are small enough.
     * Multiplication is safe as long as only half of bits are set
     * in either multiplicand.
     */
    if (array_size > 1)
    {
        pb_size_t upper_bits = (data_size | array_size) >> (sizeof(pb_size_t) * 4u);
        if (upper_bits != 0)
        {
            if (PB_SIZE_MAX / array_size < data_size)
            {
                PB_RETURN_ERROR(ctx, "size too large");
            }
        }
    }

    size_t bytes = multiply_size(data_size, array_size);
    void *new_ptr = NULL;

#ifdef __AVR__
    /* Workaround for AVR libc bug 53284: http://savannah.nongnu.org/bugs/?53284
     * Realloc to size of 1 byte can cause corruption of the malloc structures.
     */
    if (bytes < 2) bytes = 2;
#else
    /* Zero-length allocation is used as a sentinel for present-but-empty bytes value */
    if (bytes < 1) bytes = 1;
#endif

#if !PB_NO_CONTEXT_ALLOCATOR
    if (ctx != NULL && ctx->allocator != NULL)
    {
        new_ptr = ctx->allocator->realloc(ctx->allocator, *ptr, bytes);
    }
    else
#endif
#if !PB_NO_DEFAULT_ALLOCATOR
    {
        new_ptr = pb_realloc(*ptr, bytes);
    }
#else
    {
        PB_RETURN_ERROR(ctx, "no allocator");
    }
#endif

    if (new_ptr == NULL)
        PB_RETURN_ERROR(ctx, "realloc failed");

    *ptr = new_ptr;
    return true;
}

/* Release storage previously allocated by pb_allocate_field().
 * Uses either the allocator defined by ctx or the default allocator.
 */
void pb_release_field(pb_decode_ctx_t *ctx, void *ptr)
{
#if PB_NO_DEFAULT_ALLOCATOR
    PB_OPT_ASSERT(ctx != NULL);
#endif

    if (ptr == NULL)
        return; // Nothing to do

#if !PB_NO_CONTEXT_ALLOCATOR
    if (ctx != NULL && ctx->allocator != NULL)
    {
        ctx->allocator->free(ctx->allocator, ptr);
        return;
    }
#else
    PB_UNUSED(ctx);
#endif

#if !PB_NO_DEFAULT_ALLOCATOR
    pb_free(ptr);
#endif
}

/* Release a single structure field based on its field_iter information. */
static void pb_release_single_field(pb_decode_ctx_t *ctx, pb_field_iter_t *field)
{
    pb_type_t type;
    type = field->type;

    if (PB_ATYPE(type) != PB_ATYPE_POINTER)
        return;
    
    if (PB_HTYPE(type) == PB_HTYPE_ONEOF)
    {
        /* Set oneof which_field to 0 */
        PB_OPT_ASSERT(*(pb_tag_t*)field->pSize == field->tag);
        *(pb_tag_t*)field->pSize = 0;
    }

    if (PB_HTYPE(type) == PB_HTYPE_REPEATED)
    {
        if (*(void**)field->pField != NULL)
        {
            // Release array contents for bytes/strings
            // Submessages have already been released by pb_release_walk_cb()
            if (PB_LTYPE(type) == PB_LTYPE_BYTES)
            {
                pb_bytes_t *pItem = *(pb_bytes_t**)field->pField;
                pb_size_t count = *(pb_size_t*)field->pSize;
                pb_size_t i;
                for (i = 0; i < count; i++)
                {
                    pb_release_field(ctx, pItem[i].bytes);
                    pItem[i].size = 0;
                    pItem[i].bytes = NULL;
                }
            }
            else if (PB_LTYPE(type) == PB_LTYPE_STRING)
            {
                char **pItem = *(char***)field->pField;
                pb_size_t count = *(pb_size_t*)field->pSize;
                pb_size_t i;
                for (i = 0; i < count; i++)
                {
                    pb_release_field(ctx, pItem[i]);
                    pItem[i] = NULL;
                }
            }

            // Release the array itself
            if ((type & PB_TYPE_FLAG_FIXARRAY) == 0)
                *(pb_size_t*)field->pSize = 0;

            pb_release_field(ctx, *(void**)field->pField);
            *(void**)field->pField = field->pData = NULL;
        }
    }
    else if (PB_LTYPE(type) == PB_LTYPE_BYTES)
    {
        // Pointer-type bytes fields store the pointer inside pb_bytes_t
        PB_OPT_ASSERT(field->data_size == sizeof(pb_bytes_t));
        pb_bytes_t *bytes = (pb_bytes_t*)field->pData;
        pb_release_field(ctx, bytes->bytes);
        bytes->size = 0;
        bytes->bytes = NULL;
    }
    else
    {
        /* Just a single item to release */
        pb_release_field(ctx, *(void**)field->pField);
        *(void**)field->pField = field->pData = NULL;
    }
}

PB_WALK_CB_STATIC pb_walk_retval_t pb_release_walk_cb(pb_walk_state_t *state)
{
    pb_field_iter_t *iter = &state->iter;
    pb_decode_ctx_t *ctx = (pb_decode_ctx_t *)state->ctx;

    // Check the previous action
    if (state->retval == PB_WALK_OUT)
    {
        // Submessage is done, release it (if pointer) and go to
        // next array item or field.

        if (PB_ATYPE(iter->type) == PB_ATYPE_POINTER)
        {
            if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED)
            {
                char *array_start = *(char**)iter->pField;
                char *array_end = array_start + iter->data_size * *(pb_size_t*)iter->pSize;
                char *position = (char*)iter->pData;
                if (position >= array_start && position + iter->data_size < array_end)
                {
                    // More array items remain before we can release the array itself
                    return PB_WALK_NEXT_ITEM;
                }

                // All of the repeated submessages have been released
                *(pb_size_t*)iter->pSize = 0;
            }

            pb_release_single_field(ctx, iter);
        }

        return PB_WALK_NEXT_ITEM;
    }

    do {
        if (iter->pData == NULL)
        {
            // Pointer is already null
            continue;
        }

#if !PB_NO_EXTENSIONS
        if (PB_LTYPE(iter->type) == PB_LTYPE_EXTENSION)
        {
            pb_extension_t* extension = *(pb_extension_t**)iter->pData;
            if (extension)
            {
                // Descend into extension
                return pb_walk_into(state, extension->type, pb_get_extension_data_ptr(extension));
            }
            continue;
        }
#endif

        if (PB_ATYPE(iter->type) == PB_ATYPE_CALLBACK)
        {
            // Nothing to do for callback fields
            continue;
        }

        if (PB_HTYPE(iter->type) == PB_HTYPE_ONEOF &&
            *(pb_tag_t*)iter->pSize != iter->tag)
        {
            // This is not the currently present field in the union
            continue;
        }

        if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED &&
            *(pb_size_t*)iter->pSize == 0)
        {
            // Empty array
            if (iter->pData != NULL && PB_ATYPE(iter->type) == PB_ATYPE_POINTER)
            {
                pb_release_field(ctx, *(void**)iter->pField);
                *(void**)iter->pField = iter->pData = NULL;
            }
            continue;
        }

        if (PB_LTYPE_IS_SUBMSG(iter->type) &&
            (iter->submsg_desc->msg_flags & PB_MSGFLAG_R_HAS_PTRS) != 0)
        {
            // Descend into submessage
            PB_OPT_ASSERT(iter->submsg_desc->struct_size == iter->data_size);
            return PB_WALK_IN;
        }

        if (PB_ATYPE(iter->type) == PB_ATYPE_POINTER)
        {
            pb_release_single_field(ctx, iter);
        }
    } while (pb_field_iter_next(iter));

    return PB_WALK_OUT;
}

bool pb_release_s(pb_decode_ctx_t *ctx, const pb_msgdesc_t *msgdesc, void *dest_struct, size_t struct_size)
{
    if (msgdesc->struct_size != struct_size && struct_size > 1)
    {
        if (ctx) PB_SET_ERROR(ctx, "struct_size mismatch");
        return false;
    }

    if (!dest_struct)
        return true; /* Ignore NULL pointers, similar to free() */

    if ((msgdesc->msg_flags & PB_MSGFLAG_R_HAS_PTRS) == 0)
        return true; /* No pointers inside this message */

    pb_walk_state_t state;
    PB_WALK_DECLARE_STACKBUF(PB_RELEASE_INITIAL_STACKSIZE) stackbuf;

    (void)pb_walk_init(&state, msgdesc, dest_struct, PB_WALK_CB(pb_release_walk_cb));
    PB_WALK_SET_STACKBUF(&state, stackbuf);
    state.ctx = ctx;

    return pb_walk(&state);
}
#else
bool pb_release_s(pb_decode_ctx_t *ctx, const pb_msgdesc_t *msgdesc, void *dest_struct, size_t struct_size)
{
    /* Nothing to release without PB_ENABLE_MALLOC. */
    PB_UNUSED(ctx);
    PB_UNUSED(dest_struct);

    if (msgdesc->struct_size != struct_size && struct_size > 1)
    {
        if (ctx) PB_SET_ERROR(ctx, "struct_size mismatch");
        return false;
    }

    return true;
}
#endif

/* Field decoders */

bool pb_decode_bool(pb_decode_ctx_t *ctx, bool *dest)
{
    uint32_t value;
    if (!pb_decode_varint_internal(ctx, &value, sizeof(uint32_t), PB_LTYPE_UVARINT))
        return false;

    // Note: this ensures that the bool value is valid.
    // It is undefined behavior to write value other than 0 or 1 to C bool field.
    *(bool*)dest = (value != 0);
    return true;
}

bool pb_decode_svarint(pb_decode_ctx_t *ctx, pb_int64_t *dest)
{
    return pb_decode_varint_internal(ctx, dest, sizeof(pb_int64_t), PB_LTYPE_SVARINT);
}

bool pb_decode_fixed32(pb_decode_ctx_t *ctx, void *dest)
{
#if PB_LITTLE_ENDIAN_8BIT
    return pb_read(ctx, (pb_byte_t*)dest, 4);
#else
    pb_byte_t bytes[4];
    if (!pb_read(ctx, bytes, 4))
        return false;

    *(uint32_t*)dest = ((uint32_t)bytes[0] << 0) |
                       ((uint32_t)bytes[1] << 8) |
                       ((uint32_t)bytes[2] << 16) |
                       ((uint32_t)bytes[3] << 24);
    return true;
#endif
}

#if !PB_WITHOUT_64BIT
bool pb_decode_fixed64(pb_decode_ctx_t *ctx, void *dest)
{
#if PB_LITTLE_ENDIAN_8BIT
    return pb_read(ctx, (pb_byte_t*)dest, 8);
#else
    pb_byte_t bytes[8];
    if (!pb_read(ctx, bytes, 8))
        return false;

    *(uint64_t*)dest = ((uint64_t)bytes[0] << 0) |
                       ((uint64_t)bytes[1] << 8) |
                       ((uint64_t)bytes[2] << 16) |
                       ((uint64_t)bytes[3] << 24) |
                       ((uint64_t)bytes[4] << 32) |
                       ((uint64_t)bytes[5] << 40) |
                       ((uint64_t)bytes[6] << 48) |
                       ((uint64_t)bytes[7] << 56);
    return true;
#endif
}
#endif

static bool checkreturn pb_dec_bytes(pb_decode_ctx_t *ctx, const pb_field_iter_t *field)
{
    pb_size_t size;
    pb_byte_t *dest;
    
    if (!pb_decode_varint_internal(ctx, &size, sizeof(pb_size_t), PB_LTYPE_UVARINT))
        return false;
    
    if (size > ctx->bytes_left)
        PB_RETURN_ERROR(ctx, "end-of-stream");
    
    if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
    {
#if PB_NO_MALLOC
        PB_RETURN_ERROR(ctx, "no malloc support");
#else
        PB_OPT_ASSERT(field->data_size == sizeof(pb_bytes_t));
        pb_bytes_t *bytes = (pb_bytes_t*)field->pData;
        bytes->size = size;

        void *alloc = bytes->bytes;
        if (!pb_allocate_field(ctx, &alloc, size, 1))
            return false;
        dest = bytes->bytes = (pb_byte_t*)alloc;
#endif
    }
    else
    {
        if (size > field->data_size - offsetof(pb_bytes_array_t, bytes))
        {
            PB_RETURN_ERROR(ctx, "bytes overflow");
        }

        pb_bytes_array_t *bytes = (pb_bytes_array_t*)field->pData;
        bytes->size = size;
        dest = bytes->bytes;
    }

    return pb_read(ctx, dest, size);
}

static bool checkreturn pb_dec_string(pb_decode_ctx_t *ctx, const pb_field_iter_t *field)
{
    pb_size_t size;
    pb_size_t alloc_size;
    pb_byte_t *dest = (pb_byte_t*)field->pData;

    if (!pb_decode_varint_internal(ctx, &size, sizeof(pb_size_t), PB_LTYPE_UVARINT))
        return false;

    // Note: this comparison also ensures that
    // size <= PB_SIZE_MAX - 1 because ctx->bytes_left
    // was decremented by at least one when the varint was read.
    // Therefore the alloc_size calculation is safe from overflow.
    if (size > ctx->bytes_left)
        PB_RETURN_ERROR(ctx, "end-of-stream");

    /* Space for null terminator */
    alloc_size = (pb_size_t)(size + 1);

    if (PB_ATYPE(field->type) == PB_ATYPE_POINTER)
    {
#if PB_NO_MALLOC
        PB_RETURN_ERROR(ctx, "no malloc support");
#else
        if (!pb_allocate_field(ctx, (void**)field->pData, alloc_size, 1))
            return false;
        dest = *(pb_byte_t**)field->pData;
#endif
    }
    else
    {
        if (alloc_size > field->data_size)
            PB_RETURN_ERROR(ctx, "string overflow");
    }
    
    dest[size] = 0;

    if (!pb_read(ctx, dest, size))
        return false;

#if !PB_NO_VALIDATE_UTF8
    if ((ctx->flags & PB_DECODE_CTX_FLAG_NO_VALIDATE_UTF8) == 0 &&
        !pb_validate_utf8((const char*)dest))
    {
        PB_RETURN_ERROR(ctx, "invalid utf8");
    }
#endif

    return true;
}

#if !PB_NO_FIXED_COUNT
static bool checkreturn pb_dec_fixed_length_bytes(pb_decode_ctx_t *ctx, const pb_field_iter_t *field)
{
    pb_size_t size;

    if (!pb_decode_varint_internal(ctx, &size, sizeof(pb_size_t), PB_LTYPE_UVARINT))
        return false;

    if (size == 0)
    {
        /* As a special case, treat empty bytes string as all zeros for fixed_length_bytes. */
        memset(field->pData, 0, (size_t)field->data_size);
        return true;
    }

    if (size != field->data_size)
        PB_RETURN_ERROR(ctx, "fixed_length mismatch");

    return pb_read(ctx, (pb_byte_t*)field->pData, field->data_size);
}
#endif

#if PB_CONVERT_DOUBLE_FLOAT
bool pb_decode_double_as_float(pb_decode_ctx_t *ctx, float *dest)
{
    uint_least8_t sign;
    int exponent;
    uint32_t mantissa;
    uint64_t value;
    union { float f; uint32_t i; } out;

    if (!pb_decode_fixed64(ctx, &value))
        return false;

    /* Decompose input value */
    sign = (uint_least8_t)((value >> 63) & 1);
    exponent = (int)((value >> 52) & 0x7FF) - 1023;
    mantissa = (value >> 28) & 0xFFFFFF; /* Highest 24 bits */

    /* Figure if value is in range representable by floats. */
    if (exponent == 1024)
    {
        /* Special value */
        exponent = 128;
        mantissa >>= 1;
        /* Preserve NaN if its payload was lost when narrowing the mantissa. */
        if (mantissa == 0 && (uint32_t)value != 0)
            mantissa = 1;
    }
    else
    {
        if (exponent > 127)
        {
            /* Too large, convert to infinity */
            exponent = 128;
            mantissa = 0;
        }
        else if (exponent < -150)
        {
            /* Too small, convert to zero */
            exponent = -127;
            mantissa = 0;
        }
        else if (exponent < -126)
        {
            /* Denormalized */
            mantissa |= 0x1000000;
            mantissa >>= (-126 - exponent);
            exponent = -127;
        }

        /* Round off mantissa */
        mantissa = (mantissa + 1) >> 1;

        /* Check if mantissa went over 2.0 */
        if (mantissa & 0x800000)
        {
            exponent += 1;
            mantissa &= 0x7FFFFF;
            mantissa >>= 1;
        }
    }

    /* Combine fields */
    out.i = mantissa;
    out.i |= (uint32_t)(exponent + 127) << 23;
    out.i |= (uint32_t)sign << 31;

    *dest = out.f;
    return true;
}
#endif
