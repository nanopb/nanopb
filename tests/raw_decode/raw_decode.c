/* A small tool that decodes a raw binary message, while providing useful
 * info on corrupted messages also. */

/* Define _ISOC99_SOURCE to get snprintf() even though otherwise in ansi-C mode */
#define _ISOC99_SOURCE 1

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_decode.h>
#include "test_helpers.h"

#define HISTORY_LEN 32
static pb_byte_t g_history[HISTORY_LEN];
static pb_size_t g_callback_position;
static const pb_byte_t *g_buffer_start;

/* This binds the pb_istream_t to stdin and logs the most recent bytes read. */
pb_size_t callback(pb_decode_ctx_t *stream, uint8_t *buf, pb_size_t count)
{
    FILE *file = (FILE*)stream->stream_callback_state;
    size_t len = fread(buf, 1, count, file);
    
    if (len < HISTORY_LEN)
    {
        memmove(g_history, g_history + len, HISTORY_LEN - len);
        memcpy(g_history + HISTORY_LEN - len, buf, len);
    }
    else
    {
        memcpy(g_history, buf + len - HISTORY_LEN, HISTORY_LEN);
    }
    
    g_callback_position += len;
    
    if (len != count && !feof(file))
    {
        PB_SET_ERROR(stream, "fread failed");
        return PB_READ_ERROR;
    }

    return (pb_size_t)len;
}

pb_size_t get_stream_position(pb_decode_ctx_t *stream)
{
    if (stream->stream_callback == NULL)
    {
        // Calculate position from read pointer
        return stream->rdpos - g_buffer_start;
    }
    else
    {
        // Calculate position from callback position and buffered amount
        pb_size_t bytes_in_buffer = 0;
        if (stream->rdpos != NULL)
            bytes_in_buffer = (stream->buffer + stream->buffer_size) - stream->rdpos;
        PB_OPT_ASSERT(bytes_in_buffer <= g_callback_position);
        return g_callback_position - bytes_in_buffer;
    }
}

void print_history(pb_decode_ctx_t *stream, pb_size_t position)
{
    pb_size_t i;
    pb_size_t end_position = get_stream_position(stream);
    pb_size_t oldest_pos;
    const pb_byte_t *history_ptr;

    if (stream->stream_callback == NULL)
    {
        oldest_pos = 0;
        history_ptr = g_buffer_start;
    }
    else
    {
        history_ptr = g_history;
        oldest_pos = (g_callback_position > HISTORY_LEN) ? (g_callback_position - HISTORY_LEN) : 0;
        if (position < oldest_pos)
            position = oldest_pos;
    }
    
    printf("LATEST BYTES READ (%u to %u): ", (unsigned)position, (unsigned)end_position);
    
    for (i = position; i <= end_position; i++)
    {
        printf("%02x ", history_ptr[i - oldest_pos]);
    }
    
    printf("\n");
}

bool raw_decode(pb_decode_ctx_t *stream, const char *indent)
{
    const char *wiretypes[8] = {"VARINT", "64BIT", "STRING", "SGRP", "EGRP", "32BIT", "????", "????"};

    while (stream->bytes_left)
    {
        pb_tag_t tag;
        pb_wire_type_t wire_type;
        bool eof;
        int position = get_stream_position(stream);

        if (!pb_decode_tag(stream, &wire_type, &tag, &eof))
        {
            if (eof)
            {
                break;
            }
            else
            {
                printf("ERROR: Failed to parse tag: %s\n", PB_GET_ERROR(stream));
                print_history(stream, position);
                return false;
            }
        }
        
        printf("%sAt %d: field tag %d, wire type %d (%s)",
               indent, position, (int)tag, wire_type, wiretypes[wire_type]);

        if (tag == 0)
        {
            printf("%s Got zero tag!\n", indent);
            return false;
        }

        if (wire_type == PB_WT_VARINT)
        {
            uint64_t value;
            position = get_stream_position(stream);
            if (!pb_decode_varint(stream, &value))
            {
                printf("\n%sERROR: Failed to parse varint: %s\n", indent, PB_GET_ERROR(stream));
                print_history(stream, position);
                return false;
            }
            
            printf(", varint value (%u bytes): %llu\n",
                   (unsigned)(get_stream_position(stream) - position), (unsigned long long)value);
        }
        else if (wire_type == PB_WT_64BIT)
        {
            uint64_t value;
            position = get_stream_position(stream);
            if (!pb_decode_fixed64(stream, &value))
            {
                printf("\n%sERROR: Failed to parse fixed64: %s\n", indent, PB_GET_ERROR(stream));
                print_history(stream, position);
                return false;
            }
            
            printf(", fixed64 value (%u bytes): 0x%016llx\n",
                   (unsigned)(get_stream_position(stream) - position), (unsigned long long)value);
        }
        else if (wire_type == PB_WT_32BIT)
        {
            uint32_t value;
            position = get_stream_position(stream);
            if (!pb_decode_fixed32(stream, &value))
            {
                printf("\n%sERROR: Failed to parse fixed32: %s\n", indent, PB_GET_ERROR(stream));
                print_history(stream, position);
                return false;
            }
            
            printf(", fixed32 value (%u bytes): 0x%08lx\n",
                   (unsigned)(get_stream_position(stream) - position), (unsigned long)value);
        }
        else if (wire_type == PB_WT_STRING)
        {
            pb_size_t old_length;
            position = get_stream_position(stream);
            if (!pb_decode_open_substream(stream, &old_length))
            {
                printf("ERROR: Failed to parse string length: %s\n", PB_GET_ERROR(stream));
                print_history(stream, position);
                return false;
            }
            else
            {
            
                if (stream->bytes_left == 0)
                {
                    printf(", empty string\n");
                }
                else
                {
                    char prefix[64];
                    snprintf(prefix, sizeof(prefix), "%s f%d> ", indent, (int)tag);
                    
                    printf(", string len %u bytes, attempting recursive decode\n",
                       (unsigned)stream->bytes_left);
                
                    if (!raw_decode(stream, prefix))
                    {
                        printf("%sfield %d: recursive decode failed, continuing with upper level\n\n",
                               indent, (int)tag);
                    }
                    
                    pb_decode_close_substream(stream, old_length);

#if !PB_NO_ERRMSG
                    stream->errmsg = NULL;
#endif
                }
            }
        }
        else
        {
            printf("\n");
        }
    }
    
    return true;
}

int main(int argc, char **argv)
{
    int mode = (argc > 1) ? atoi(argv[1]) : 0;

    if (mode == 0)
    {
        // Decode from stream with minimal buffer
        pb_decode_ctx_t stream;
        pb_byte_t stream_buf[10];
        pb_init_decode_ctx_for_callback(&stream, &callback, stdin, PB_SIZE_MAX, stream_buf, sizeof(stream_buf));
        SET_BINARY_MODE(stdin);

        if (!raw_decode(&stream, ""))
        {
            fprintf(stderr, "Parsing failed: %s\n", PB_GET_ERROR(&stream));
            return 1;
        }
        else
        {
            return 0;
        }
    }
    else
    {
        // Decode from memory buffer
        pb_decode_ctx_t stream;
        pb_byte_t buffer[4096];
        SET_BINARY_MODE(stdin);
        size_t count = fread(buffer, 1, sizeof(buffer), stdin);
        pb_init_decode_ctx_for_buffer(&stream, buffer, count);
        g_buffer_start = buffer;

        if (!raw_decode(&stream, ""))
        {
            fprintf(stderr, "Parsing failed: %s\n", PB_GET_ERROR(&stream));
            return 1;
        }
        else
        {
            return 0;
        }
    }
}
