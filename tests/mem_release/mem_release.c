/* Make sure that all fields are freed in various scenarios. */

#include <nanopb/pb_decode.h>
#include <nanopb/pb_common.h>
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

/* Nested decode from a callback: the inner delimited + PB_DECODE_NOINIT decode
 * fails on its length prefix and must release the data already held by the
 * destination without disturbing the outer message being decoded. */
typedef struct {
    SubMessage *dest;
    pb_decode_ctx_flags_t call_flags;
    bool inner_result;
    bool handled;              /* Return value of the callback */
    pb_fieldidx_t max_depth;   /* Non-zero: temporarily limit the walk nesting */
    pb_tag_t tag_before;
    pb_tag_t tag_after;
} nested_decode_ctx_t;

static bool nested_decode_cb(pb_decode_ctx_t *stream, const pb_field_iter_t *field, void **arg)
{
    nested_decode_ctx_t *ctx = (nested_decode_ctx_t*)*arg;
    pb_decode_ctx_flags_t saved_flags = stream->flags;
    pb_fieldidx_t saved_max_depth = 0;

    ctx->tag_before = field->tag;
    if (ctx->max_depth != 0 && stream->walk_state != NULL)
    {
        saved_max_depth = stream->walk_state->max_depth;
        stream->walk_state->max_depth = ctx->max_depth;
    }

    stream->flags |= ctx->call_flags;
    ctx->inner_result = pb_decode(stream, SubMessage_fields, ctx->dest);
    stream->flags = saved_flags;

    if (ctx->max_depth != 0 && stream->walk_state != NULL)
        stream->walk_state->max_depth = saved_max_depth;

    ctx->tag_after = field->tag;
    return ctx->handled;
}

static bool test_NestedDelimitedNoinitError()
{
    /* RepeatedMessage: first = 1, tail = "B" (field 3), subs (callback field 2)
     * = truncated delimited message (length 16 announced, no data follows). */
    const uint8_t input[] = {0x08, 0x01, 0x1A, 0x01, 'B', 0x12, 0x01, 0x10};
    /* Earlier valid delimited message for the destination: dynamic_str = "abc" */
    const uint8_t first[] = {0x05, 0x0A, 0x03, 0x61, 0x62, 0x63};

    SubMessage dest = SubMessage_init_zero;
    RepeatedMessage msg = RepeatedMessage_init_zero;
    nested_decode_ctx_t cb_ctx = {0};
    pb_decode_ctx_t stream;

    pb_init_decode_ctx_for_buffer(&stream, first, sizeof(first));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    stream.flags |= PB_DECODE_CTX_FLAG_DELIMITED;
    TEST(pb_decode(&stream, SubMessage_fields, &dest));
    TEST(get_alloc_count() > 0);

    pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    cb_ctx.dest = &dest;
    cb_ctx.call_flags = PB_DECODE_CTX_FLAG_DELIMITED | PB_DECODE_CTX_FLAG_NOINIT;
    cb_ctx.handled = true;
    msg.subs.funcs.decode = &nested_decode_cb;
    msg.subs.arg = &cb_ctx;

    /* The handled inner failure must not disturb the outer message */
    TEST(pb_decode(&stream, RepeatedMessage_fields, &msg));
    TEST(!cb_ctx.inner_result);
    TEST(cb_ctx.tag_before == RepeatedMessage_subs_tag);
    TEST(cb_ctx.tag_after == RepeatedMessage_subs_tag);
    TEST(dest.dynamic_str == NULL);
    TEST(msg.tail != NULL && strcmp(msg.tail, "B") == 0);
    TEST(get_alloc_count() == 1); /* Only msg.tail remains */

    pb_release(&stream, RepeatedMessage_fields, &msg);
    TEST(get_alloc_count() == 0);
    return true;
}

static bool test_NestedDelimitedNoinitLimitedDepth()
{
    /* Delimited SubMessage with dynamic_submsg[0].dynamic_str = "A":
     * length 5, field 3 (submessage) length 3, field 1 string length 1 "A". */
    const uint8_t first[] = {0x05, 0x1A, 0x03, 0x0A, 0x01, 'A'};
    /* RepeatedMessage: first = 1, subs (callback) = invalid length prefix only. */
    const uint8_t input[] = {0x08, 0x01, 0x12, 0x01, 0x10};

    SubMessage dest = SubMessage_init_zero;
    RepeatedMessage msg = RepeatedMessage_init_zero;
    nested_decode_ctx_t cb_ctx = {0};
    pb_decode_ctx_t stream;

    pb_init_decode_ctx_for_buffer(&stream, first, sizeof(first));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    stream.flags |= PB_DECODE_CTX_FLAG_DELIMITED;
    TEST(pb_decode(&stream, SubMessage_fields, &dest));
    TEST(get_alloc_count() == 2);

    pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    cb_ctx.dest = &dest;
    cb_ctx.call_flags = PB_DECODE_CTX_FLAG_DELIMITED | PB_DECODE_CTX_FLAG_NOINIT;
    cb_ctx.handled = false;
    cb_ctx.max_depth = 1; /* Emulate PB_MESSAGE_NESTING_MAX=1 during nested cleanup */
    msg.subs.funcs.decode = &nested_decode_cb;
    msg.subs.arg = &cb_ctx;

    TEST(!pb_decode(&stream, RepeatedMessage_fields, &msg));
    TEST(cb_ctx.tag_before == RepeatedMessage_subs_tag);
    TEST(!cb_ctx.inner_result);
    TEST(dest.dynamic_submsg_count == 0);
    TEST(dest.dynamic_submsg == NULL);
    TEST(get_alloc_count() == 0);
    return true;
}

static bool test_NestedDecodeBodyErrorLimitedDepth()
{
    /* SubMessage content: dynamic_str = "abc", then truncated dynamic_str_arr.
     * The body error happens after an allocation, at the nesting limit 2. */
    const uint8_t input[] = {0x08, 0x01, 0x12, 0x09,
                             0x0A, 0x03, 'a', 'b', 'c',
                             0x12, 0x05, 'a', 'b'};

    SubMessage dest = SubMessage_init_zero;
    RepeatedMessage msg = RepeatedMessage_init_zero;
    nested_decode_ctx_t cb_ctx = {0};
    pb_decode_ctx_t stream;

    pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    cb_ctx.dest = &dest;
    cb_ctx.call_flags = 0;
    cb_ctx.handled = false;
    cb_ctx.max_depth = 2;
    msg.subs.funcs.decode = &nested_decode_cb;
    msg.subs.arg = &cb_ctx;

    TEST(!pb_decode(&stream, RepeatedMessage_fields, &msg));
    TEST(cb_ctx.tag_before == RepeatedMessage_subs_tag);
    TEST(!cb_ctx.inner_result);
    TEST(dest.dynamic_str == NULL);
    TEST(get_alloc_count() == 0);
    return true;
}

static bool test_NestedDecodeDefaultsFailureNoRelease()
{
    /* Ordinary (non-NOINIT) nested decode fails while setting defaults because
     * the nesting limit is reached. The destination is uninitialized and must
     * not be released, or the sentinel pointer would be passed to the allocator. */
    const uint8_t input[] = {0x08, 0x01, 0x12, 0x01, 0x10};

    SubMessage dest = SubMessage_init_zero;
    RepeatedMessage msg = RepeatedMessage_init_zero;
    nested_decode_ctx_t cb_ctx = {0};
    pb_decode_ctx_t stream;
    char *sentinel = (char*)malloc_with_check(5);
    TEST(sentinel != NULL);
    dest.dynamic_str = sentinel;

    pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    cb_ctx.dest = &dest;
    cb_ctx.call_flags = 0;
    cb_ctx.handled = false;
    cb_ctx.max_depth = 1;
    msg.subs.funcs.decode = &nested_decode_cb;
    msg.subs.arg = &cb_ctx;

    TEST(!pb_decode(&stream, RepeatedMessage_fields, &msg));
    TEST(cb_ctx.tag_before == RepeatedMessage_subs_tag);
    TEST(cb_ctx.tag_after == RepeatedMessage_subs_tag);
    TEST(!cb_ctx.inner_result);
    /* The uninitialized destination was not released */
    TEST(get_alloc_count() == 1);
    TEST(dest.dynamic_str == sentinel);

    free_with_check(sentinel);
    TEST(get_alloc_count() == 0);
    return true;
}

#if !PB_NO_CONTEXT_FIELD_CALLBACK
typedef struct {
    SubMessage *dest;
    bool called;
    bool inner_result;
    pb_tag_t tag_before;
    pb_tag_t tag_after;
    unsigned type_before;
    unsigned type_after;
} unknown_field_ctx_t;

static bool unknown_field_cb(pb_decode_ctx_t *stream, const pb_field_iter_t *field)
{
    unknown_field_ctx_t *ctx = (unknown_field_ctx_t*)stream->field_callback_state;
    pb_decode_ctx_flags_t saved_flags = stream->flags;

    ctx->called = true;
    ctx->tag_before = field->tag;
    ctx->type_before = (unsigned)field->type;

    stream->flags |= PB_DECODE_CTX_FLAG_DELIMITED | PB_DECODE_CTX_FLAG_NOINIT;
    ctx->inner_result = pb_decode(stream, SubMessage_fields, ctx->dest);
    stream->flags = saved_flags;

    ctx->tag_after = field->tag;
    ctx->type_after = (unsigned)field->type;
    return false;
}

static bool test_NestedDecodeUnknownFieldCallback()
{
    /* RepeatedMessage: first = 1, unknown field 4 (length-delimited, 2 bytes).
     * The context callback handles the unknown field and triggers a nested
     * delimited NOINIT decode that fails on its length prefix. The synthetic
     * unknown-field iterator must remain intact for the callback. */
    const uint8_t input[] = {0x08, 0x01, 0x22, 0x02, 0x10, 0x0A};
    const uint8_t first[] = {0x05, 0x0A, 0x03, 0x61, 0x62, 0x63};

    SubMessage dest = SubMessage_init_zero;
    RepeatedMessage msg = RepeatedMessage_init_zero;
    unknown_field_ctx_t cb_ctx = {0};
    pb_decode_ctx_t stream;

    pb_init_decode_ctx_for_buffer(&stream, first, sizeof(first));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    stream.flags |= PB_DECODE_CTX_FLAG_DELIMITED;
    TEST(pb_decode(&stream, SubMessage_fields, &dest));
    TEST(get_alloc_count() > 0);

    pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
#if PB_NO_DEFAULT_ALLOCATOR
    stream.allocator = malloc_wrappers_allocator;
#endif
    cb_ctx.dest = &dest;
    stream.field_callback = &unknown_field_cb;
    stream.field_callback_state = &cb_ctx;
    TEST(!pb_decode(&stream, RepeatedMessage_fields, &msg));
    TEST(cb_ctx.called);
    TEST(!cb_ctx.inner_result);
    TEST(cb_ctx.tag_before == 4);
    TEST(cb_ctx.tag_after == cb_ctx.tag_before);
    TEST(cb_ctx.type_after == cb_ctx.type_before);
    TEST(dest.dynamic_str == NULL);
    TEST(get_alloc_count() == 0);
    return true;
}
#endif

int main()
{
    if (test_TestMessage() && test_OneofMessage() && test_Garbage() && test_StaticRepeatedError() &&
        test_DelimitedNoinitError() && test_NestedDelimitedNoinitError() &&
        test_NestedDelimitedNoinitLimitedDepth() && test_NestedDecodeBodyErrorLimitedDepth() &&
        test_NestedDecodeDefaultsFailureNoRelease()
#if !PB_NO_CONTEXT_FIELD_CALLBACK
        && test_NestedDecodeUnknownFieldCallback()
#endif
        )
        return 0;
    else
        return 1;
}

