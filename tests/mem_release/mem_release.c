/* Make sure that all fields are freed in various scenarios. */

#include <nanopb/pb_decode.h>
#include <nanopb/pb_encode.h>
#include <malloc_wrappers.h>
#include <stdio.h>
#include <test_helpers.h>
#include "mem_release.pb.h"

#define TEST(x) if (!(x)) { \
    fprintf(stderr, "Test %s on line %d failed.\n", #x, __LINE__); \
    return false; \
    }

static char *test_str_arr[] = {"1", "2", ""};
static SubMessage test_msg_arr[] = {SubMessage_init_zero, SubMessage_init_zero};
static pb_extension_t ext1, ext2;

static void fill_TestMessage(TestMessage *msg)
{
    msg->static_req_submsg.dynamic_str = "12345";
    msg->static_req_submsg.dynamic_str_arr_count = 3;
    msg->static_req_submsg.dynamic_str_arr = test_str_arr;
    msg->static_req_submsg.dynamic_submsg_count = 2;
    msg->static_req_submsg.dynamic_submsg = test_msg_arr;
    msg->static_req_submsg.dynamic_submsg[1].dynamic_str = "abc";
    msg->static_opt_submsg.dynamic_str = "abc";
    msg->static_rep_submsg_count = 2;
    msg->static_rep_submsg[1].dynamic_str = "abc";
    msg->has_static_opt_submsg = true;
    msg->dynamic_submsg = &msg->static_req_submsg;

    msg->extensions = &ext1;
    ext1.type = &dynamic_ext;
    ext1.dest = &msg->static_req_submsg;
    ext1.next = &ext2;
    ext2.type = &static_ext;
    ext2.dest = &msg->static_req_submsg;
    ext2.next = NULL;
}

/* Basic fields, nested submessages, extensions */
static bool test_TestMessage()
{
    uint8_t buffer[256];
    size_t msgsize;
    
    /* Construct a message with various fields filled in */
    {
        TestMessage msg = TestMessage_init_zero;
        pb_encode_ctx_t stream;

        fill_TestMessage(&msg);
        
        pb_init_encode_ctx_for_buffer(&stream, buffer, sizeof(buffer));
        if (!pb_encode(&stream, TestMessage_fields, &msg))
        {
            fprintf(stderr, "Encode failed: %s\n", PB_GET_ERROR(&stream));
            return false;
        }
        msgsize = stream.bytes_written;
    }
    
    /* Output encoded message for debug */
    SET_BINARY_MODE(stdout);
    fwrite(buffer, 1, msgsize, stdout);
    
    /* Decode memory using dynamic allocation */
    {
        TestMessage msg = TestMessage_init_zero;
        pb_decode_ctx_t stream;
        SubMessage ext2_dest;

        msg.extensions = &ext1;
        ext1.type = &dynamic_ext;
        ext1.dest = NULL;
        ext1.next = &ext2;
        ext2.type = &static_ext;
        ext2.dest = &ext2_dest;
        ext2.next = NULL;
        
        pb_init_decode_ctx_for_buffer(&stream, buffer, msgsize);

#if PB_NO_DEFAULT_ALLOCATOR
        stream.allocator = malloc_wrappers_allocator;
#endif

        if (!pb_decode(&stream, TestMessage_fields, &msg))
        {
            fprintf(stderr, "Decode failed: %s\n", PB_GET_ERROR(&stream));
            return false;
        }
        
        /* Make sure it encodes back to same data */
        {
            uint8_t buffer2[256];
            pb_encode_ctx_t ostream;
            pb_init_encode_ctx_for_buffer(&ostream, buffer2, sizeof(buffer2));
            TEST(pb_encode(&ostream, TestMessage_fields, &msg));
            TEST(ostream.bytes_written == msgsize);
            TEST(memcmp(buffer, buffer2, msgsize) == 0);
        }
        
        /* Make sure that malloc counters work */
        TEST(get_alloc_count() > 0);
        
        /* Make sure that pb_release releases everything */
        pb_release(&stream, TestMessage_fields, &msg);
        TEST(get_alloc_count() == 0);
        
        /* Check that double-free is a no-op */
        pb_release(&stream, TestMessage_fields, &msg);
        TEST(get_alloc_count() == 0);
    }
    
    return true;
}

static bool encode_SubMessage(pb_encode_ctx_t *ctx, const pb_field_iter_t *field, void * const *arg)
{
    SubMessage submsg = SubMessage_init_zero;
    submsg.dynamic_str = "abcd";
    return pb_encode_tag_for_field(ctx, field)
        && pb_encode_submessage(ctx, SubMessage_fields, &submsg);
}

/* Test proper release when multiple fields of oneof occur repeatedly in a message. */
static bool test_OneofMessage()
{
    uint8_t buffer[512];
    size_t msgsize;

    {
        pb_encode_ctx_t stream;
        pb_init_encode_ctx_for_buffer(&stream, buffer, sizeof(buffer));

        /* Encode first with TestMessage */
        {
            OneofMessage msg = OneofMessage_init_zero;
            msg.which_msgs = OneofMessage_msg1_tag;

            fill_TestMessage(&msg.msgs.msg1);

            if (!pb_encode(&stream, OneofMessage_fields, &msg))
            {
                fprintf(stderr, "Encode failed: %s\n", PB_GET_ERROR(&stream));
                return false;
            }
        }

        /* Encode callback SubMessage, replacing the oneof item */
        {
            OneofMessage msg = OneofMessage_init_zero;
            msg.which_msgs = OneofMessage_msg3_tag;

            msg.msgs.msg3.funcs.encode = &encode_SubMessage;

            if (!pb_encode(&stream, OneofMessage_fields, &msg))
            {
                fprintf(stderr, "Encode failed: %s\n", PB_GET_ERROR(&stream));
                return false;
            }
        }

        /* Encode again with TestMessage */
        {
            OneofMessage msg = OneofMessage_init_zero;
            msg.which_msgs = OneofMessage_msg1_tag;

            msg.msgs.msg1.static_req_submsg.dynamic_str = "12345";
            
            if (!pb_encode(&stream, OneofMessage_fields, &msg))
            {
                fprintf(stderr, "Encode failed: %s\n", PB_GET_ERROR(&stream));
                return false;
            }
        }

        /* Encode second with SubMessage, replacing the oneof item */
        {
            OneofMessage msg = OneofMessage_init_zero;
            char *teststr = "1";
            msg.which_msgs = OneofMessage_msg2_tag;

            msg.first = 999;
            msg.msgs.msg2.dynamic_str = "ABCD";
            msg.msgs.msg2.dynamic_str_arr_count = 1;
            msg.msgs.msg2.dynamic_str_arr = &teststr;
            msg.last = 888;

            if (!pb_encode(&stream, OneofMessage_fields, &msg))
            {
                fprintf(stderr, "Encode failed: %s\n", PB_GET_ERROR(&stream));
                return false;
            }
        }

        /* Encode second SubMessage, invoking submessage merge behavior */
        {
            OneofMessage msg = OneofMessage_init_zero;
            char *teststr = "2";
            msg.which_msgs = OneofMessage_msg2_tag;

            msg.first = 99;
            msg.msgs.msg2.dynamic_str = "EFGH";
            msg.msgs.msg2.dynamic_str_arr_count = 1;
            msg.msgs.msg2.dynamic_str_arr = &teststr;
            msg.last = 88;

            if (!pb_encode(&stream, OneofMessage_fields, &msg))
            {
                fprintf(stderr, "Encode failed: %s\n", PB_GET_ERROR(&stream));
                return false;
            }
        }

        msgsize = stream.bytes_written;
    }

    {
        OneofMessage msg = OneofMessage_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer, msgsize);

#if PB_NO_DEFAULT_ALLOCATOR
        stream.allocator = malloc_wrappers_allocator;
#endif

        if (!pb_decode(&stream, OneofMessage_fields, &msg))
        {
            fprintf(stderr, "Decode failed: %s\n", PB_GET_ERROR(&stream));
            return false;
        }

        TEST(msg.first == 99);
        TEST(msg.which_msgs == OneofMessage_msg2_tag);
        TEST(msg.msgs.msg2.dynamic_str);
        TEST(strcmp(msg.msgs.msg2.dynamic_str, "EFGH") == 0);
        TEST(msg.msgs.msg2.dynamic_str_arr != NULL);
        TEST(msg.msgs.msg2.dynamic_str_arr_count == 2);
        TEST(strcmp(msg.msgs.msg2.dynamic_str_arr[0], "1") == 0);
        TEST(strcmp(msg.msgs.msg2.dynamic_str_arr[1], "2") == 0);
        TEST(msg.msgs.msg2.dynamic_submsg == NULL);
        TEST(msg.last == 88);

        pb_release(&stream, OneofMessage_fields, &msg);
        TEST(get_alloc_count() == 0);
        pb_release(&stream, OneofMessage_fields, &msg);
        TEST(get_alloc_count() == 0);
    }

    return true;
}

static bool dummy_decode_cb(pb_decode_ctx_t *stream, const pb_field_iter_t *field, void **arg)
{
    return false;
}

/* Garbage input */
static bool test_Garbage()
{
    const uint8_t buffer[] = "I'm only happy when it rains";
    const size_t msgsize = sizeof(buffer);

    {
        OneofMessage msg = OneofMessage_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer, msgsize);
        TEST(!pb_decode(&stream, OneofMessage_fields, &msg));
    }

    {
        TestMessage msg = TestMessage_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer, msgsize);
        TEST(!pb_decode(&stream, TestMessage_fields, &msg));
    }

    {
        RepeatedMessage msg = RepeatedMessage_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer, msgsize);
        msg.subs.arg = NULL;
        msg.subs.funcs.decode = dummy_decode_cb;
        TEST(!pb_decode(&stream, RepeatedMessage_fields, &msg));
    }

    return true;
}

/* Decoding fails on a static repeated submessage entry before the entry has
 * been initialized. The array contents are not cleared by pb_decode(), so the
 * pointers in the entry must not be taken from the old memory contents. */
static bool test_StaticRepeatedError()
{
    /* static_rep_submsg with wrong wire type */
    const uint8_t wrong_type[] = {0x20, 0x00};
    /* static_rep_submsg with length past the end of input */
    const uint8_t truncated[] = {0x22, 0x05};
    /* One valid entry with dynamic_str = "a", then wrong wire type */
    const uint8_t second_entry[] = {0x22, 0x03, 0x0A, 0x01, 0x61, 0x20, 0x00};

    const struct {
        const uint8_t *data;
        size_t size;
    } inputs[] = {
        {wrong_type, sizeof(wrong_type)},
        {truncated, sizeof(truncated)},
        {second_entry, sizeof(second_entry)}
    };
    size_t i;

    for (i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++)
    {
        TestMessage msg;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, inputs[i].data, inputs[i].size);
        memset(&msg, 0xAA, sizeof(msg));
        msg.extensions = NULL;
        TEST(!pb_decode(&stream, TestMessage_fields, &msg));
        TEST(get_alloc_count() == 0);
    }

    return true;
}

/* Merging a delimited message with PB_DECODE_NOINIT fails already on the
 * length prefix. The data decoded earlier must still be released. */
static bool test_DelimitedNoinitError()
{
    /* Length 5, dynamic_str = "abc" */
    const uint8_t first[] = {0x05, 0x0A, 0x03, 0x61, 0x62, 0x63};
    /* Length 16, but only 2 bytes follow */
    const uint8_t truncated[] = {0x10, 0x0A, 0x00};

    {
        SubMessage msg = SubMessage_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, first, sizeof(first));
#if PB_NO_DEFAULT_ALLOCATOR
        stream.allocator = malloc_wrappers_allocator;
#endif
        stream.flags |= PB_DECODE_CTX_FLAG_DELIMITED;
        TEST(pb_decode(&stream, SubMessage_fields, &msg));
        TEST(get_alloc_count() > 0);

        pb_init_decode_ctx_for_buffer(&stream, truncated, sizeof(truncated));
#if PB_NO_DEFAULT_ALLOCATOR
        stream.allocator = malloc_wrappers_allocator;
#endif
        stream.flags |= PB_DECODE_CTX_FLAG_DELIMITED | PB_DECODE_CTX_FLAG_NOINIT;
        TEST(!pb_decode(&stream, SubMessage_fields, &msg));
        TEST(get_alloc_count() == 0);
        TEST(msg.dynamic_str == NULL);
    }

    return true;
}

/* Build a payload of `levels` nested SubMessages, each containing a
 * single dynamic_submsg entry (tag 3, wire type 2 => 0x1A). */
static size_t build_nested_submsg(uint8_t *buffer, size_t bufsize, int levels)
{
    size_t len = 0;
    int i;
    for (i = 0; i < levels; i++)
    {
        /* Varint length prefix, at most 5 bytes for these sizes */
        uint8_t hdr[6];
        size_t hdrlen = 1;
        size_t remaining = len;
        hdr[0] = 0x1A;
        do {
            hdr[hdrlen++] = (uint8_t)(remaining & 0x7F);
            remaining >>= 7;
            if (remaining)
                hdr[hdrlen - 1] |= 0x80;
        } while (remaining);

        if (len + hdrlen > bufsize)
            return 0;
        memmove(buffer + hdrlen, buffer, len);
        memcpy(buffer, hdr, hdrlen);
        len += hdrlen;
    }
    return len;
}

/* Decoding a message nested deeper than PB_MESSAGE_NESTING_MAX fails,
 * and the error path must release every allocation made before the
 * limit was hit. decode_submsg() allocates the submessage before
 * pb_walk() checks the depth, so the partially built structure is one
 * level deeper than decoding could enter. */
static bool test_MaxDepthRelease()
{
    /* Comfortably past the limit, whatever it is configured to. */
    const int levels = PB_MESSAGE_NESTING_MAX + 2;
    uint8_t *buffer = malloc((size_t)levels * 8);
    size_t msgsize;
    TEST(buffer != NULL);
    msgsize = build_nested_submsg(buffer, (size_t)levels * 8, levels);
    TEST(msgsize > 0);

    {
        SubMessage msg = SubMessage_init_zero;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer, msgsize);
#if PB_NO_DEFAULT_ALLOCATOR
        stream.allocator = malloc_wrappers_allocator;
#endif
        TEST(!pb_decode(&stream, SubMessage_fields, &msg));
        TEST(get_alloc_count() == 0);
    }

    free(buffer);
    return true;
}

/* Same, but decoding the nested message from a field callback, which
 * reuses the walk state (pb_decode_walk_reuse). RepeatedMessage.subs
 * is a callback field; the payload is one subs entry (tag 2 => 0x12)
 * wrapping the nested SubMessage payload. */
static bool maxdepth_decode_cb(pb_decode_ctx_t *stream, const pb_field_iter_t *field, void **arg)
{
    SubMessage sub = SubMessage_init_zero;
    (void)field; (void)arg;
    return pb_decode(stream, SubMessage_fields, &sub);
}

static bool test_MaxDepthReleaseCallback()
{
    const int levels = PB_MESSAGE_NESTING_MAX + 2;
    uint8_t *buffer = malloc((size_t)levels * 8 + 8);
    size_t msgsize;
    TEST(buffer != NULL);
    msgsize = build_nested_submsg(buffer + 8, (size_t)levels * 8, levels);
    TEST(msgsize > 0);

    /* Wrap in RepeatedMessage.subs entry header, built backwards
     * into the 8 spare bytes. */
    {
        uint8_t hdr[6];
        size_t hdrlen = 1;
        size_t remaining = msgsize;
        hdr[0] = 0x12;
        do {
            hdr[hdrlen++] = (uint8_t)(remaining & 0x7F);
            remaining >>= 7;
            if (remaining)
                hdr[hdrlen - 1] |= 0x80;
        } while (remaining);
        memcpy(buffer + 8 - hdrlen, hdr, hdrlen);

        {
            RepeatedMessage msg = RepeatedMessage_init_zero;
            pb_decode_ctx_t stream;
            pb_init_decode_ctx_for_buffer(&stream, buffer + 8 - hdrlen, msgsize + hdrlen);
#if PB_NO_DEFAULT_ALLOCATOR
            stream.allocator = malloc_wrappers_allocator;
#endif
            msg.subs.funcs.decode = maxdepth_decode_cb;
            TEST(!pb_decode(&stream, RepeatedMessage_fields, &msg));
            TEST(get_alloc_count() == 0);
        }
    }

    free(buffer);
    return true;
}

int main()
{
    if (test_TestMessage() && test_OneofMessage() && test_Garbage() && test_StaticRepeatedError() &&
        test_DelimitedNoinitError() && test_MaxDepthRelease() &&
        test_MaxDepthReleaseCallback())
        return 0;
    else
        return 1;
}

