/* This includes the whole .c file to get access to static functions. */
#define PB_ENABLE_MALLOC
#include "pb_common.c"
#include "pb_decode.c"

#include <stdio.h>
#include <string.h>
#include "test_helpers.h"
#include "unittests.h"
#include "unittestproto.pb.h"
#include "malloc_wrappers.h"

#define S(s,x) pb_init_decode_ctx_for_buffer(s,(uint8_t*)x, sizeof(x) - 1)

#if !PB_NO_STREAM_CALLBACK
pb_size_t stream_callback(pb_decode_ctx_t *stream, uint8_t *buf, pb_size_t count)
{
    if (stream->stream_callback_state != NULL)
        return PB_READ_ERROR; /* Simulate error */

    if (buf != NULL)
        memset(buf, 'x', count);

    return count;
}

typedef struct
{
    const pb_byte_t *data;
    pb_size_t len;
    pb_size_t pos;
} short_read_stream_t;

static pb_size_t short_read_callback(pb_decode_ctx_t *stream, pb_byte_t *buf, pb_size_t count)
{
    short_read_stream_t *state = (short_read_stream_t*)stream->stream_callback_state;
    pb_size_t remaining = state->len - state->pos;
    pb_size_t to_read = (remaining < count) ? remaining : count;

    if (to_read > 0)
    {
        memcpy(buf, state->data + state->pos, to_read);
        state->pos += to_read;
    }

    return to_read;
}
#endif

/* Verifies that the stream passed to callback matches the byte array pointed to by arg. */
bool callback_check(pb_decode_ctx_t *stream, const pb_field_iter_t *field, void **arg)
{
    int i;
    uint8_t byte;
    pb_bytes_array_t *ref = (pb_bytes_array_t*) *arg;

    for (i = 0; i < ref->size; i++)
    {
        if (!pb_read(stream, &byte, 1))
            return false;

        if (byte != ref->bytes[i])
            return false;
    }

    return true;
}

int main()
{
    int status = 0;

    {
        uint8_t buffer1[] = "foobartest1234";
        uint8_t buffer2[sizeof(buffer1)];
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, buffer1, sizeof(buffer1));

        COMMENT("Test pb_read and pb_istream_t");
        TEST(pb_read(&stream, buffer2, 6))
        TEST(memcmp(buffer2, "foobar", 6) == 0)
        TEST(stream.bytes_left == sizeof(buffer1) - 6)
        TEST(pb_read(&stream, buffer2 + 6, stream.bytes_left))
        TEST(memcmp(buffer1, buffer2, sizeof(buffer1)) == 0)
        TEST(stream.bytes_left == 0)
        TEST(!pb_read(&stream, buffer2, 1))
    }

#if !PB_NO_STREAM_CALLBACK
    {
        uint8_t buffer[20];
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_callback(&stream, &stream_callback, NULL, 20, NULL, 0);

        COMMENT("Test pb_read with custom stream callback");
        TEST(pb_read(&stream, buffer, 5))
        TEST(memcmp(buffer, "xxxxx", 5) == 0)

        TEST(!pb_read(&stream, buffer, 50))
        TEST(COMPARE_ERRMSG(&stream, "end-of-stream"));
        TEST(stream.bytes_left == 0);

        COMMENT("Test pb_read with custom stream callback + buffer");
        pb_byte_t stream_buf[10];
        pb_init_decode_ctx_for_callback(&stream, &stream_callback, NULL, 20, stream_buf, sizeof(stream_buf));

        TEST(pb_read(&stream, buffer, 5))
        TEST(memcmp(buffer, "xxxxx", 5) == 0)

        TEST(pb_read(&stream, buffer, 15))
        TEST(memcmp(buffer, "xxxxxxxxxxxxxxx", 15) == 0)

        TEST(!pb_read(&stream, buffer, 1))
        TEST(COMPARE_ERRMSG(&stream, "end-of-stream"));
        TEST(stream.bytes_left == 0);

        COMMENT("Test pb_read with IO error from stream callback");
        pb_init_decode_ctx_for_callback(&stream, &stream_callback, NULL, 20, NULL, 0);
        stream.stream_callback_state = (void*)1; /* Simulated error return from callback */
        TEST(!pb_read(&stream, buffer, 5))
        stream.stream_callback_state = NULL;
        TEST(pb_read(&stream, buffer, 15))

        COMMENT("Test short read at EOF from stream callback");
        {
            pb_byte_t data[] = {0x80};
            pb_byte_t stream_buf[10];
            short_read_stream_t state = {data, sizeof(data), 0};
            pb_size_t available = 0;

            pb_init_decode_ctx_for_callback(&stream, &short_read_callback, &state, 10, stream_buf, sizeof(stream_buf));
            TEST(pb_fill_stream_buffer(&stream, PB_VARINT_MAX_LENGTH, &available))
            TEST(available == sizeof(data));
            TEST(stream.bytes_left == sizeof(data));
        }

        {
            pb_byte_t data[] = {0x80};
            pb_byte_t stream_buf[10];
            short_read_stream_t state = {data, sizeof(data), 0};
            uint64_t value = 0;

            pb_init_decode_ctx_for_callback(&stream, &short_read_callback, &state, 10, stream_buf, sizeof(stream_buf));
            TEST(!pb_decode_varint(&stream, &value))
            TEST(COMPARE_ERRMSG(&stream, "end-of-stream"));
        }
    }
#endif

    {
        pb_decode_ctx_t s;
        uint64_t u;
        int64_t i;

        COMMENT("Test pb_decode_varint");
        TEST((S(&s,"\x00"), pb_decode_varint(&s, &u) && u == 0));
        TEST((S(&s,"\x01"), pb_decode_varint(&s, &u) && u == 1));
        TEST((S(&s,"\xAC\x02"), pb_decode_varint(&s, &u) && u == 300));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\x0F"), pb_decode_varint(&s, &u) && u == UINT32_MAX));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\x0F"), pb_decode_varint(&s, (uint64_t*)&i) && i == UINT32_MAX));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01"),
              pb_decode_varint(&s, (uint64_t*)&i) && i == -1));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01"),
              pb_decode_varint(&s, &u) && u == UINT64_MAX));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01"),
              !pb_decode_varint(&s, &u)));
    }

    {
        pb_decode_ctx_t s;
        uint32_t u;

        COMMENT("Test pb_decode_varint32");
        TEST((S(&s,"\x00"), pb_decode_varint32(&s, &u) && u == 0));
        TEST((S(&s,"\x01"), pb_decode_varint32(&s, &u) && u == 1));
        TEST((S(&s,"\xAC\x02"), pb_decode_varint32(&s, &u) && u == 300));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\x0F"), pb_decode_varint32(&s, &u) && u == UINT32_MAX));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\x8F\x00"), pb_decode_varint32(&s, &u) && u == UINT32_MAX));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\x10"), !pb_decode_varint32(&s, &u)));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\x40"), !pb_decode_varint32(&s, &u)));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\x01"), !pb_decode_varint32(&s, &u)));
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x80\x00"), !pb_decode_varint32(&s, &u)));
    }

    {
        pb_decode_ctx_t s;
        COMMENT("Test pb_skip_field using PB_WT_VARINT");
        TEST((S(&s,"\x00""foobar"), pb_skip_field(&s, PB_WT_VARINT) && s.bytes_left == 6))
        TEST((S(&s,"\xAC\x02""foobar"), pb_skip_field(&s, PB_WT_VARINT) && s.bytes_left == 6))
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01""foobar"),
              pb_skip_field(&s, PB_WT_VARINT) && s.bytes_left == 6))
        TEST((S(&s,"\xFF"), !pb_skip_field(&s, PB_WT_VARINT)))
    }

    {
        pb_decode_ctx_t s;
        COMMENT("Test pb_skip_field using PB_WT_STRING")
        TEST((S(&s,"\x00""foobar"), pb_skip_field(&s, PB_WT_STRING) && s.bytes_left == 6))
        TEST((S(&s,"\x04""testfoobar"), pb_skip_field(&s, PB_WT_STRING) && s.bytes_left == 6))
        TEST((S(&s,"\x04"), !pb_skip_field(&s, PB_WT_STRING)))
        TEST((S(&s,"\xFF"), !pb_skip_field(&s, PB_WT_STRING)))
    }

    {
        pb_decode_ctx_t s;
        S(&s,"\x01\x00");

        uint32_t d;

        COMMENT("Test pb_decode_varint_internal using uint32_t")
        TEST(pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == 1)

        /* Verify that no more than data_size is written. */
        d = 0xFFFFFFFF;
        TEST(pb_decode_varint_internal(&s, &d, 1, PB_LTYPE_UVARINT) && (d == 0xFFFFFF00 || d == 0x00FFFFFF))
    }

    {
        pb_decode_ctx_t s;
        int32_t d;

        COMMENT("Test pb_decode_varint_internal using sint32_t")
        TEST((S(&s,"\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == -1))
        TEST((S(&s,"\x02"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == 1))
        TEST((S(&s,"\xfe\xff\xff\xff\x0f"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == INT32_MAX))
        TEST((S(&s,"\xff\xff\xff\xff\x0f"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == INT32_MIN))
    }

    {
        pb_decode_ctx_t s;
        int64_t d;

        COMMENT("Test pb_decode_varint_internal using sint64_t")
        TEST((S(&s,"\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == -1))
        TEST((S(&s,"\x02"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == 1))
        TEST((S(&s,"\xFE\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == INT64_MAX))
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT) && d == INT64_MIN))
    }

    {
        pb_decode_ctx_t s;
        int32_t d;

        COMMENT("Test pb_decode_varint_internal overflow detection using sint32_t");
        TEST((S(&s,"\xfe\xff\xff\xff\x0f"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT)));
        TEST((S(&s,"\xfe\xff\xff\xff\x10"), !pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT)));
        TEST((S(&s,"\xff\xff\xff\xff\x0f"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT)));
        TEST((S(&s,"\xff\xff\xff\xff\x10"), !pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_SVARINT)));
    }

    {
        pb_decode_ctx_t s;
        uint32_t d;

        COMMENT("Test pb_decode_varint_internal using uint32_t")
        TEST((S(&s,"\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == 1))
        TEST((S(&s,"\x02"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == 2))
        TEST((S(&s,"\xff\xff\xff\xff\x0f"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == UINT32_MAX))
    }

    {
        pb_decode_ctx_t s;
        uint64_t d;

        COMMENT("Test pb_dec_varint using uint64_t")
        TEST((S(&s,"\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == 1))
        TEST((S(&s,"\x02"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == 2))
        TEST((S(&s,"\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x01"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT) && d == UINT64_MAX))
    }

    {
        pb_decode_ctx_t s;
        uint32_t d;

        COMMENT("Test pb_decode_varint_internal overflow detection using uint32_t");
        TEST((S(&s,"\xff\xff\xff\xff\x0f"), pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT)));
        TEST((S(&s,"\xff\xff\xff\xff\x10"), !pb_decode_varint_internal(&s, &d, sizeof(d), PB_LTYPE_UVARINT)));
    }

    {
        pb_decode_ctx_t s;
        float d;

        COMMENT("Test pb_dec_fixed using float (failures here may be caused by imperfect rounding)")
        TEST((S(&s,"\x00\x00\x00\x00"), pb_decode_fixed32(&s, &d) && d == 0.0f))
        TEST((S(&s,"\x00\x00\xc6\x42"), pb_decode_fixed32(&s, &d) && d == 99.0f))
        TEST((S(&s,"\x4e\x61\x3c\xcb"), pb_decode_fixed32(&s, &d) && d == -12345678.0f))
        TEST((S(&s,"\x00"), !pb_decode_fixed32(&s, &d)))
    }

    if (sizeof(double) == 8)
    {
        pb_decode_ctx_t s;
        double d;

        COMMENT("Test pb_dec_fixed64 using double (failures here may be caused by imperfect rounding)")
        TEST((S(&s,"\x00\x00\x00\x00\x00\x00\x00\x00"), pb_decode_fixed64(&s, &d) && d == 0.0))
        TEST((S(&s,"\x00\x00\x00\x00\x00\xc0\x58\x40"), pb_decode_fixed64(&s, &d) && d == 99.0))
        TEST((S(&s,"\x00\x00\x00\xc0\x29\x8c\x67\xc1"), pb_decode_fixed64(&s, &d) && d == -12345678.0f))
    }

    {
        pb_decode_ctx_t s;
        struct { pb_size_t size; uint8_t bytes[5]; } d;
        pb_field_iter_t f;

        f.type = PB_LTYPE_BYTES;
        f.data_size = sizeof(d);
        f.pData = &d;

        COMMENT("Test pb_dec_bytes")
        TEST((S(&s,"\x00"), pb_dec_bytes(&s, &f) && d.size == 0))
        TEST((S(&s,"\x01\xFF"), pb_dec_bytes(&s, &f) && d.size == 1 && d.bytes[0] == 0xFF))
        TEST((S(&s,"\x05xxxxx"), pb_dec_bytes(&s, &f) && d.size == 5))
        TEST((S(&s,"\x05xxxx"), !pb_dec_bytes(&s, &f)))

        // Note: Actual PB_DS_PB_LTYPE_BYTES() macro uses a smarter way that properly
        // takes into account padding bytes in the bytes field. That is tested later
        // in this file in section "Testing pb_decode with bytes fields".
        // For this low-level test, just check that exceedingly overlength bytes are
        // rejected.
        TEST((S(&s,"\x10xxxxxxxxxx"), !pb_dec_bytes(&s, &f)))
    }

    {
        pb_decode_ctx_t s;
        pb_field_iter_t f;
        char d[5];

        f.type = PB_LTYPE_STRING;
        f.data_size = sizeof(d);
        f.pData = &d;

        COMMENT("Test pb_dec_string")
        TEST((S(&s,"\x00"), pb_dec_string(&s, &f) && d[0] == '\0'))
        TEST((S(&s,"\x04xyzz"), pb_dec_string(&s, &f) && strcmp(d, "xyzz") == 0))
        TEST((S(&s,"\x05xyzzy"), !pb_dec_string(&s, &f)))
        TEST((S(&s,"\x02\xc3\xa4"), pb_dec_string(&s, &f) && strcmp(d, "\xc3\xa4") == 0))
        TEST((S(&s,"\x03a\xff\xff"), !pb_dec_string(&s, &f)))

        /* Embedded null byte cannot be represented in a C string and
         * must not silently truncate the value or hide trailing bytes
         * from UTF-8 validation. */
        TEST((S(&s,"\x01\x00"), !pb_dec_string(&s, &f)))
        TEST((S(&s,"\x04a\x00bc"), !pb_dec_string(&s, &f)))
        TEST((S(&s,"\x04a\x00\xff\xff"), !pb_dec_string(&s, &f)))
    }

    {
        pb_decode_ctx_t s;
        IntegerArray dest;

        COMMENT("Testing pb_decode with repeated int32 field")
        TEST((S(&s,""), pb_decode(&s, IntegerArray_fields, &dest) && dest.data_count == 0))
        TEST((S(&s,"\x08\x01\x08\x02"), pb_decode(&s, IntegerArray_fields, &dest)
             && dest.data_count == 2 && dest.data[0] == 1 && dest.data[1] == 2))
        S(&s,"\x08\x01\x08\x02\x08\x03\x08\x04\x08\x05\x08\x06\x08\x07\x08\x08\x08\x09\x08\x0A");
        TEST(pb_decode(&s, IntegerArray_fields, &dest) && dest.data_count == 10 && dest.data[9] == 10)
        S(&s,"\x08\x01\x08\x02\x08\x03\x08\x04\x08\x05\x08\x06\x08\x07\x08\x08\x08\x09\x08\x0A\x08\x0B");
        TEST(!pb_decode(&s, IntegerArray_fields, &dest))
    }

    {
        pb_decode_ctx_t s;
        IntegerArray dest;

        COMMENT("Testing pb_decode with packed int32 field")
        TEST((S(&s,"\x0A\x00"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 0))
        TEST((S(&s,"\x0A\x01\x01"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 1 && dest.data[0] == 1))
        TEST((S(&s,"\x0A\x0A\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0A"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 10 && dest.data[0] == 1 && dest.data[9] == 10))
        TEST((S(&s,"\x0A\x0B\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0A\x0B"), !pb_decode(&s, IntegerArray_fields, &dest)))

        /* Test invalid wire data */
        TEST((S(&s,"\x0A\xFF"), !pb_decode(&s, IntegerArray_fields, &dest)))
        TEST((S(&s,"\x0A\x01"), !pb_decode(&s, IntegerArray_fields, &dest)))
    }

    {
        pb_decode_ctx_t s;
        IntegerArray dest;

        COMMENT("Testing pb_decode with unknown fields")
        TEST((S(&s,"\x18\x0F\x08\x01"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 1 && dest.data[0] == 1))
        TEST((S(&s,"\x19\x00\x00\x00\x00\x00\x00\x00\x00\x08\x01"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 1 && dest.data[0] == 1))
        TEST((S(&s,"\x1A\x00\x08\x01"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 1 && dest.data[0] == 1))
        TEST((S(&s,"\x1B\x08\x01"), !pb_decode(&s, IntegerArray_fields, &dest)))
        TEST((S(&s,"\x1D\x00\x00\x00\x00\x08\x01"), pb_decode(&s, IntegerArray_fields, &dest)
            && dest.data_count == 1 && dest.data[0] == 1))
    }

    {
        pb_decode_ctx_t s;
        BytesMessage dest;

        COMMENT("Testing pb_decode with bytes fields")
        TEST((S(&s,"\x0A\x00"), pb_decode(&s, BytesMessage_fields, &dest))
             && dest.data.size == 0)
        TEST((S(&s,"\x0A\x01\xAA"), pb_decode(&s, BytesMessage_fields, &dest))
             && dest.data.size == 1 && dest.data.bytes[0] == 0xAA)
        TEST((S(&s,"\x0A\x09\x01\x02\x03\x04\x05\x06\x07\x08\x09"),
                pb_decode(&s, BytesMessage_fields, &dest))
             && dest.data.size == 9
             && dest.data.bytes[0] == 0x01
             && dest.data.bytes[8] == 0x09)

        // Check that the length check is exact even in presence of
        // compiler padding bytes.
        TEST((S(&s,"\x0A\x0A\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0A"),
                !pb_decode(&s, BytesMessage_fields, &dest))
             && COMPARE_ERRMSG(&s, "bytes overflow"))
    }

#if !PB_NO_STRUCT_FIELD_CALLBACK
    {
        pb_decode_ctx_t s;
        CallbackArray dest;
        struct { pb_size_t size; uint8_t bytes[10]; } ref;
        dest.data.funcs.decode = &callback_check;
        dest.data.arg = &ref;

        COMMENT("Testing pb_decode with callbacks")
        /* Single varint */
        ref.size = 1; ref.bytes[0] = 0x55;
        TEST((S(&s,"\x08\x55"), pb_decode(&s, CallbackArray_fields, &dest)))
        /* Packed varint */
        ref.size = 3; ref.bytes[0] = ref.bytes[1] = ref.bytes[2] = 0x55;
        TEST((S(&s,"\x0A\x03\x55\x55\x55"), pb_decode(&s, CallbackArray_fields, &dest)))
        /* Packed varint with loop */
        ref.size = 1; ref.bytes[0] = 0x55;
        TEST((S(&s,"\x0A\x03\x55\x55\x55"), pb_decode(&s, CallbackArray_fields, &dest)))
        /* Single fixed32 */
        ref.size = 4; ref.bytes[0] = ref.bytes[1] = ref.bytes[2] = ref.bytes[3] = 0xAA;
        TEST((S(&s,"\x0D\xAA\xAA\xAA\xAA"), pb_decode(&s, CallbackArray_fields, &dest)))
        /* Single fixed64 */
        ref.size = 8; memset(ref.bytes, 0xAA, 8);
        TEST((S(&s,"\x09\xAA\xAA\xAA\xAA\xAA\xAA\xAA\xAA"), pb_decode(&s, CallbackArray_fields, &dest)))
        /* Unsupported field type */
        TEST((S(&s,"\x0B\x00"), !pb_decode(&s, CallbackArray_fields, &dest)))

        /* Just make sure that our test function works */
        ref.size = 1; ref.bytes[0] = 0x56;
        TEST((S(&s,"\x08\x55"), !pb_decode(&s, CallbackArray_fields, &dest)))
    }
#endif

    {
        pb_decode_ctx_t s;
        IntegerArray dest;

        COMMENT("Testing pb_decode message termination")
        TEST((S(&s,""), pb_decode(&s, IntegerArray_fields, &dest)))
        TEST((S(&s,"\x08\x01"), pb_decode(&s, IntegerArray_fields, &dest)))
        TEST((S(&s,"\x08"), !pb_decode(&s, IntegerArray_fields, &dest)))
    }

    {
        pb_decode_ctx_t s;
        IntegerArray dest;

        COMMENT("Testing pb_decode with invalid tag numbers")
        TEST((S(&s,"\x9f\xea"), !pb_decode(&s, IntegerArray_fields, &dest)));
        TEST((S(&s,"\x00"), !pb_decode(&s, IntegerArray_fields, &dest)));
    }

    {
        pb_decode_ctx_t s;
        VariousTypes dest;

        COMMENT("Testing pb_decode with wrong wire types")
        TEST((S(&s,"\x08\x55\x12\x01\x41\x1d\x11\x22\x33\x44"), pb_decode(&s, VariousTypes_fields, &dest)));
        TEST(dest.intval == 85 && dest.strval[0] == 'A' && dest.f32val == 0x44332211);

        TEST((S(&s,"\x09\x55\x12\x01\x41\x1d\x11\x22\x33\x44"), !pb_decode(&s, VariousTypes_fields, &dest)));
        TEST(COMPARE_ERRMSG(&s, "wrong wire type"));

        TEST((S(&s,"\x0A\x55\x12\x01\x41\x1d\x11\x22\x33\x44"), !pb_decode(&s, VariousTypes_fields, &dest)));
        TEST(COMPARE_ERRMSG(&s, "wrong wire type"));

        TEST((S(&s,"\x08\x55\x10\x00\x1d\x11\x22\x33\x44"), !pb_decode(&s, VariousTypes_fields, &dest)));
        TEST(COMPARE_ERRMSG(&s, "wrong wire type"));

        TEST((S(&s,"\x08\x55\x12\x00\x19\x11\x22\x33\x44"), !pb_decode(&s, VariousTypes_fields, &dest)));
        TEST(COMPARE_ERRMSG(&s, "wrong wire type"));
    }

    {
        pb_decode_ctx_t s;
        IntegerArray dest;

        COMMENT("Testing wrong message type detection")
        TEST((S(&s,"\x0A\x07\x0A\x05\x01\x02\x03\x04\x05"), !pb_decode(&s, CallbackArray_fields, &dest)));
        TEST(COMPARE_ERRMSG(&s, "struct_size mismatch"));
    }

    {
        pb_decode_ctx_t s;
        IntegerContainer dest = {{0}};

        COMMENT("Testing pb_decode_delimited")
        S(&s,"\x09\x0A\x07\x0A\x05\x01\x02\x03\x04\x05");
        s.flags |= PB_DECODE_CTX_FLAG_DELIMITED;
        TEST(pb_decode(&s, IntegerContainer_fields, &dest) && dest.submsg.data_count == 5)

#if !PB_NO_STREAM_CALLBACK && !PB_NO_MALLOC
        {
            const uint8_t truncated[] = "\x20\x0A\x0F" "aaaaaaaaaaaaaaa";
            short_read_stream_t state = { truncated, (pb_size_t)(sizeof(truncated) - 1), 0 };
            pb_byte_t stream_buf[16];
            StringPointerContainer ptr_dest = StringPointerContainer_init_zero;
            size_t alloc_before = get_alloc_count();

            pb_init_decode_ctx_for_callback(&s, &short_read_callback, &state, PB_SIZE_MAX,
                                            stream_buf, sizeof(stream_buf));
#if PB_NO_DEFAULT_ALLOCATOR
            s.allocator = malloc_wrappers_allocator;
#endif
            s.flags |= PB_DECODE_CTX_FLAG_DELIMITED;

            TEST(!pb_decode(&s, StringPointerContainer_fields, &ptr_dest));
            TEST(COMPARE_ERRMSG(&s, "end-of-stream"));
            TEST(ptr_dest.rep_str == NULL && ptr_dest.rep_str_count == 0);
            TEST(get_alloc_count() == alloc_before);
        }
#endif
    }

#if !PB_NO_MALLOC
    {
        pb_decode_ctx_t s = {0};
        void *data = NULL;

#if PB_NO_DEFAULT_ALLOCATOR
        s.allocator = malloc_wrappers_allocator;
#endif

        COMMENT("Testing pb_allocate_field")
        TEST(pb_allocate_field(&s, &data, 10, 10) && data != NULL);
        TEST(pb_allocate_field(&s, &data, 10, 20) && data != NULL);

        {
            void *oldvalue = data;
            pb_size_t very_big = (pb_size_t)-1;
            pb_size_t somewhat_big = very_big / 2 + 1;
            pb_size_t not_so_big = (pb_size_t)1 << (4 * sizeof(pb_size_t));

            TEST(!pb_allocate_field(&s, &data, very_big, 2) && data == oldvalue);
            TEST(!pb_allocate_field(&s, &data, somewhat_big, 2) && data == oldvalue);
            TEST(!pb_allocate_field(&s, &data, not_so_big, not_so_big) && data == oldvalue);
        }

        pb_release_field(&s, data);
    }
#endif

#if !PB_NO_EXTENSIONS
    {
        typedef struct {
            pb_extension_t *extensions;
        } ext_parent_t;

        static const uint32_t parent_field_info[] = {
            PB_FIELDINFO_S(1, PB_ATYPE_STATIC | PB_HTYPE_OPTIONAL | PB_LTYPE_EXTENSION,
                           0, sizeof(pb_extension_t*), 0, 0)
            0
        };
        static const pb_msgdesc_t parent_msg = {
            .struct_size = sizeof(ext_parent_t),
            .field_count = 1,
            .required_field_count = 0,
            .largest_tag = 1,
            .msg_flags = PB_MSGFLAG_EXTENSIBLE,
            .field_info = parent_field_info
        };
        static const uint32_t ext100_field_info[] = {
            PB_FIELDINFO_S(100, PB_ATYPE_STATIC | PB_HTYPE_REQUIRED | PB_LTYPE_VARINT,
                           0, sizeof(int32_t), 0, 0)
            0
        };
        static const pb_msgdesc_t ext100_msg = {
            .struct_size = sizeof(int32_t),
            .field_count = 1,
            .required_field_count = 1,
            .largest_tag = 100,
            .msg_flags = 0,
            .field_info = ext100_field_info
        };

        const pb_byte_t wire[] = { 0xA0, 0x06, 0x01, 0xA0, 0x06, 0x02 };
        int32_t val = 0;
        pb_extension_t ext = { &ext100_msg, &val, NULL, false };
        ext_parent_t msg = { &ext };
        pb_decode_ctx_t ctx;

        COMMENT("Testing repeated required extension tag does not overflow required-field bitset")
        pb_init_decode_ctx_for_buffer(&ctx, wire, sizeof(wire));
        TEST(pb_decode(&ctx, &parent_msg, &msg));
        TEST(ext.found);
        TEST(val == 2);
    }
#endif

    if (status != 0)
        fprintf(stdout, "\n\nSome tests FAILED!\n");

    return status;
}
