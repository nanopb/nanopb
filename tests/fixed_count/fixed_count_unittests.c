#include <stdio.h>
#include <string.h>
#include <nanopb/pb_decode.h>
#include <nanopb/pb_encode.h>
#include <malloc_wrappers.h>
#include "unittests.h"
#include "test_helpers.h"
#include "fixed_count.pb.h"

int main()
{
    int status = 0;

    {
      pb_byte_t buffer[Message1_size];
      Message1 msg_a = Message1_init_zero;
      Message1 msg_b = Message1_init_zero;

      pb_encode_ctx_t ostream;
      pb_decode_ctx_t istream;
      size_t message_length;

      msg_a.data[0] = 1;
      msg_a.data[0] = 2;
      msg_a.data[0] = 3;

      COMMENT("Test encode and decode with three entries");

      pb_init_encode_ctx_for_buffer(&ostream, buffer, Message1_size);
      TEST(pb_encode(&ostream, Message1_fields, &msg_a));
      message_length = ostream.bytes_written;

      pb_init_decode_ctx_for_buffer(&istream, buffer, message_length);
      TEST(pb_decode(&istream, Message1_fields, &msg_b));

      TEST(istream.bytes_left == 0);
      TEST(memcmp(&msg_b, &msg_a, sizeof(msg_a)) == 0);
    }

    {
      pb_byte_t input[] = {0x08, 0x00, 0x08, 0x01, 0x08, 0x02, 0x08, 0x03};
      pb_decode_ctx_t stream;
      Message1 msg = Message1_init_zero;

      COMMENT("Test wrong number of entries");

      pb_init_decode_ctx_for_buffer(&stream, input, 6);
      TEST(pb_decode(&stream, Message1_fields, &msg));
      TEST(msg.data[0] == 0 && msg.data[1] == 1 && msg.data[2] == 2);

      pb_init_decode_ctx_for_buffer(&stream, input, 8);
      TEST(!pb_decode(&stream, Message1_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "array overflow"));

      pb_init_decode_ctx_for_buffer(&stream, input, 4);
      TEST(!pb_decode(&stream, Message1_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "fixed_count mismatch"));
    }

    {
      /* values: 1, 2, 3, marker: 1, values: 4, 5, 6 */
      pb_byte_t unpacked[] = {0x08, 0x01, 0x08, 0x02, 0x08, 0x03, 0x20, 0x01,
                              0x08, 0x04, 0x08, 0x05, 0x08, 0x06};
      /* values: [1, 2, 3], marker: 1, values: [4, 5, 6] */
      pb_byte_t packed[] = {0x0a, 0x03, 0x01, 0x02, 0x03, 0x20, 0x01,
                            0x0a, 0x03, 0x04, 0x05, 0x06};
      pb_decode_ctx_t stream;
      Message8 msg = Message8_init_zero;

      COMMENT("Test static fixarray again after other field");

      pb_init_decode_ctx_for_buffer(&stream, unpacked, sizeof(unpacked));
      TEST(!pb_decode(&stream, Message8_fields, &msg) && COMPARE_ERRMSG(&stream, "array overflow"));

      pb_init_decode_ctx_for_buffer(&stream, packed, sizeof(packed));
      TEST(!pb_decode(&stream, Message8_fields, &msg) && COMPARE_ERRMSG(&stream, "array overflow"));

      /* values: 1, 2, marker: 1, values: 3, 4 (four entries, count is 3) */
      {
        pb_byte_t too_many[] = {0x08, 0x01, 0x08, 0x02, 0x20, 0x01, 0x08, 0x03, 0x08, 0x04};
        pb_init_decode_ctx_for_buffer(&stream, too_many, sizeof(too_many));
        TEST(!pb_decode(&stream, Message8_fields, &msg) && COMPARE_ERRMSG(&stream, "array overflow"));
      }

      /* values: 1, data: "a", "b" (values is not complete) */
      {
        pb_byte_t interlaced[] = {0x08, 0x01, 0x12, 0x01, 0x61, 0x12, 0x01, 0x62};
        pb_init_decode_ctx_for_buffer(&stream, interlaced, sizeof(interlaced));
        TEST(!pb_decode(&stream, Message8_fields, &msg) && COMPARE_ERRMSG(&stream, "fixed_count mismatch"));
      }
    }

    {
      /* values: 1, 2, 3, callback_values: 5, 6, values: 4, 5, 6 */
      pb_byte_t input[] = {0x08, 0x01, 0x08, 0x02, 0x08, 0x03, 0x10, 0x05, 0x10, 0x06,
                           0x08, 0x04, 0x08, 0x05, 0x08, 0x06};
      pb_decode_ctx_t stream;
      Message13 msg = Message13_init_zero;

      COMMENT("Test FT_CALLBACK fixarray between");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(!pb_decode(&stream, Message13_fields, &msg) && COMPARE_ERRMSG(&stream, "array overflow"));
    }

    {
      /* values: 1, marker: 1, values: 2, 3 */
      pb_byte_t input[] = {0x08, 0x01, 0x20, 0x01, 0x08, 0x02, 0x08, 0x03};
      pb_decode_ctx_t stream;
      Message8 msg = Message8_init_zero;

      COMMENT("Test static fixarray split by other field");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message8_fields, &msg));
      TEST(msg.values[0] == 1 && msg.values[1] == 2 && msg.values[2] == 3);
      TEST(msg.has_marker && msg.marker == 1);

      /* values: [7, 8] packed, values: 9 unpacked */
      {
        pb_byte_t mixed[] = {0x0a, 0x02, 0x07, 0x08, 0x08, 0x09};
        Message8 msg2 = Message8_init_zero;
        pb_init_decode_ctx_for_buffer(&stream, mixed, sizeof(mixed));
        TEST(pb_decode(&stream, Message8_fields, &msg2));
        TEST(msg2.values[0] == 7 && msg2.values[1] == 8 && msg2.values[2] == 9);
      }
    }

    {
      /* Two encoded Message2 messages, one after the other (protobuf merge) */
      pb_byte_t input[] = {0x0a, 0x06, 0x08, 0x00, 0x08, 0x01, 0x08, 0x02,
                           0x0a, 0x06, 0x08, 0x00, 0x08, 0x01, 0x08, 0x02,
                           0x0a, 0x06, 0x08, 0x03, 0x08, 0x04, 0x08, 0x05,
                           0x0a, 0x06, 0x08, 0x03, 0x08, 0x04, 0x08, 0x05};
      pb_decode_ctx_t stream;
      Message2 msg = Message2_init_zero;

      COMMENT("Test fixarray in concatenated messages");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(!pb_decode(&stream, Message2_fields, &msg) && COMPARE_ERRMSG(&stream, "array overflow"));
    }

    {
      pb_byte_t buffer[Message2_size];
      Message2 msg_a = Message2_init_zero;
      Message2 msg_b = Message2_init_zero;

      pb_encode_ctx_t ostream;
      pb_decode_ctx_t istream;
      size_t message_length;

      COMMENT("Test encode and decode with nested messages");

      msg_a.data[0].data[0] = 1;
      msg_a.data[0].data[1] = 2;
      msg_a.data[0].data[2] = 3;
      msg_a.data[1].data[0] = 4;
      msg_a.data[1].data[1] = 5;
      msg_a.data[1].data[2] = 6;

      pb_init_encode_ctx_for_buffer(&ostream, buffer, Message2_size);
      TEST(pb_encode(&ostream, Message2_fields, &msg_a));
      message_length = ostream.bytes_written;

      pb_init_decode_ctx_for_buffer(&istream, buffer, message_length);
      TEST(pb_decode(&istream, Message2_fields, &msg_b));

      TEST(istream.bytes_left == 0);
      TEST(memcmp(&msg_b, &msg_a, sizeof(msg_a)) == 0);
    }

    {
      pb_byte_t buffer[Message3_size];
      Message3 msg_a = Message3_init_zero;
      Message3 msg_b = Message3_init_zero;

      pb_encode_ctx_t ostream;
      pb_decode_ctx_t istream;
      size_t message_length;

      COMMENT("Test encode and decode with two nested messages");

      msg_a.data1[0].data[0].data[0] = 1;
      msg_a.data1[0].data[0].data[1] = 2;
      msg_a.data1[0].data[0].data[2] = 3;
      msg_a.data1[0].data[1].data[0] = 4;
      msg_a.data1[0].data[1].data[1] = 5;
      msg_a.data1[0].data[1].data[2] = 6;

      msg_a.data1[1].data[0].data[0] = 7;
      msg_a.data1[1].data[0].data[1] = 8;
      msg_a.data1[1].data[0].data[2] = 9;
      msg_a.data1[1].data[1].data[0] = 10;
      msg_a.data1[1].data[1].data[1] = 11;
      msg_a.data1[1].data[1].data[2] = 12;

      msg_a.data2[0].data[0].data[0] = 11;
      msg_a.data2[0].data[0].data[1] = 12;
      msg_a.data2[0].data[0].data[2] = 13;
      msg_a.data2[0].data[1].data[0] = 14;
      msg_a.data2[0].data[1].data[1] = 15;
      msg_a.data2[0].data[1].data[2] = 16;

      msg_a.data2[1].data[0].data[0] = 17;
      msg_a.data2[1].data[0].data[1] = 18;
      msg_a.data2[1].data[0].data[2] = 19;
      msg_a.data2[1].data[1].data[0] = 110;
      msg_a.data2[1].data[1].data[1] = 111;
      msg_a.data2[1].data[1].data[2] = 112;

      pb_init_encode_ctx_for_buffer(&ostream, buffer, Message3_size);
      TEST(pb_encode(&ostream, Message3_fields, &msg_a));
      message_length = ostream.bytes_written;

      pb_init_decode_ctx_for_buffer(&istream, buffer, message_length);
      TEST(pb_decode(&istream, Message3_fields, &msg_b));

      TEST(istream.bytes_left == 0);
      TEST(memcmp(&msg_b, &msg_a, sizeof(msg_a)) == 0);
    }

#if !PB_NO_MALLOC && !PB_NO_DEFAULT_ALLOCATOR
    {
      pb_byte_t buffer[256];
      Message4 msg_a = Message4_init_zero;
      Message4 msg_b = Message4_init_zero;

      pb_encode_ctx_t ostream;
      pb_decode_ctx_t istream;
      size_t message_length;

      COMMENT("Test encode and decode with pointer type fixarray");

      SubMessage submsgs[pb_arraysize(Message4, submsgs[0])] = {SubMessage_init_zero};
      submsgs[0].a = 1;
      submsgs[1].a = 5;
      submsgs[2].a = 999;

      char a[5] = "a";
      char b[5] = "b";
      char abc[5] = "abc";
      char *strings[pb_arraysize(Message4, strings[0])] = {a, b, abc};

      pb_byte_t bytes3[3] = {1, 2, 3};
      pb_bytes_t bytes[pb_arraysize(Message4, bytes[0])] = {{0, NULL}, {0, NULL}, {3, bytes3}};

      msg_a.submsgs = &submsgs;
      msg_a.strings = &strings;
      msg_a.bytes = &bytes;

      pb_init_encode_ctx_for_buffer(&ostream, buffer, Message3_size);
      TEST(pb_encode(&ostream, Message4_fields, &msg_a));
      message_length = ostream.bytes_written;

      TEST(get_alloc_count() == 0);

      pb_init_decode_ctx_for_buffer(&istream, buffer, message_length);
      TEST(pb_decode(&istream, Message4_fields, &msg_b));

      TEST(istream.bytes_left == 0);

      TEST((*msg_b.submsgs)[0].a == 1);
      TEST((*msg_b.submsgs)[1].a == 5);
      TEST((*msg_b.submsgs)[2].a == 999);

      TEST(strcmp((*msg_b.strings)[0], "a") == 0);
      TEST(strcmp((*msg_b.strings)[1], "b") == 0);
      TEST(strcmp((*msg_b.strings)[2], "abc") == 0);

      TEST((*msg_b.bytes)[0].size == 0);
      TEST((*msg_b.bytes)[1].size == 0);
      TEST((*msg_b.bytes)[2].size == 3 && memcmp((*msg_b.bytes)[2].bytes, bytes3, 3) == 0);

      pb_release(&istream, Message4_fields, &msg_b);

      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x12, 0x01, 'a', 0x12, 0x01, 'b', 0x12, 0x01, 'c',
                           0x12, 0x01, 'd', 0x12, 0x01, 'e'};
      pb_decode_ctx_t stream;
      Message4 msg = Message4_init_zero;

      COMMENT("Test wrong number of entries in pointer type fixarray");

      pb_init_decode_ctx_for_buffer(&stream, input, 0);
      TEST(pb_decode(&stream, Message4_fields, &msg));
      TEST(msg.strings == NULL);
      pb_release(&stream, Message4_fields, &msg);
      TEST(get_alloc_count() == 0);

      pb_init_decode_ctx_for_buffer(&stream, input, 3);
      TEST(!pb_decode(&stream, Message4_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "fixed_count mismatch"));
      TEST(get_alloc_count() == 0);

      pb_init_decode_ctx_for_buffer(&stream, input, 15);
      TEST(!pb_decode(&stream, Message4_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "array overflow"));
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x0a, 0x03, 0x0a, 0x01, 'a'};
      pb_decode_ctx_t stream;
      Message5 msg;

      COMMENT("Test static fixarray of submessages with pointer fields");

      memset(&msg, 0xAA, sizeof(msg));
      pb_init_decode_ctx_for_buffer(&stream, input, 0);
      TEST(pb_decode(&stream, Message5_fields, &msg));
      TEST(msg.submsgs[0].str == NULL && msg.submsgs[1].str == NULL);
      pb_release(&stream, Message5_fields, &msg);
      TEST(get_alloc_count() == 0);

      memset(&msg, 0xAA, sizeof(msg));
      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(!pb_decode(&stream, Message5_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "fixed_count mismatch"));
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x12, 0x01, 'a', 0x12, 0x01, 'b', 0x12, 0x01, 'c', 0x12, 0x01, 'd',
                           0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x01,
                           0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x01,
                           0x12, 0x01, 'e', 0x12, 0x01, 'f', 0x12, 0x01, 'g', 0x12, 0x01, 'h'};
      pb_decode_ctx_t stream;
      Message4 msg = Message4_init_zero;

      COMMENT("Test pointer fixarray decoded again after another fixed count field");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(!pb_decode(&stream, Message4_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "array overflow"));
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x0a, 0x0a, 0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'b',
                           0x0a, 0x0a, 0x0a, 0x03, 0x0a, 0x01, 'c', 0x0a, 0x03, 0x0a, 0x01, 'd'};
      pb_decode_ctx_t stream;
      Message6 msg = Message6_init_zero;

      COMMENT("Test static fixarray of submessages in a merged submessage");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message6_fields, &msg));
      TEST(strcmp(msg.msg.submsgs[0].str, "c") == 0 && strcmp(msg.msg.submsgs[1].str, "d") == 0);
      pb_release(&stream, Message6_fields, &msg);
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input1[] = {0x0a, 0x03, 0x0a, 0x01, 'a', 0x12, 0x01, 'b'};
      pb_byte_t input2[] = {0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'c'};
      pb_byte_t input3[] = {0x12, 0x01, 'b', 0x12, 0x01, 'd'};
      pb_decode_ctx_t stream;
      Message7 msg = Message7_init_zero;

      COMMENT("Test too many entries in pointer type fixarray of one");

      pb_init_decode_ctx_for_buffer(&stream, input1, sizeof(input1));
      TEST(pb_decode(&stream, Message7_fields, &msg));
      TEST(strcmp((*msg.submsgs)[0].str, "a") == 0);
      TEST(strcmp((*msg.strings)[0], "b") == 0);
      pb_release(&stream, Message7_fields, &msg);
      TEST(get_alloc_count() == 0);

      pb_init_decode_ctx_for_buffer(&stream, input2, sizeof(input2));
      TEST(!pb_decode(&stream, Message7_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "array overflow"));
      TEST(get_alloc_count() == 0);

      pb_init_decode_ctx_for_buffer(&stream, input3, sizeof(input3));
      TEST(!pb_decode(&stream, Message7_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "array overflow"));
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x0a, 0x03, 0x0a, 0x01, 'a', 0x12, 0x01, 'b'};
      pb_decode_ctx_t stream;
      Message7 msg = Message7_init_zero;

      COMMENT("Test NOINIT decoding into a pointer fixarray that has a value");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message7_fields, &msg));
      TEST(get_alloc_count() > 0);

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      stream.flags |= PB_DECODE_CTX_FLAG_NOINIT;
      TEST(!pb_decode(&stream, Message7_fields, &msg));
      TEST(COMPARE_ERRMSG(&stream, "array overflow"));
      TEST(get_alloc_count() == 0);
    }

    {
      /* submsgs { str: "a" } submsgs { str: "b" } values: 1, 2
       * submsgs { a: 1 } submsgs { a: 2 } */
      pb_byte_t input[] = {0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'b',
                           0x10, 0x01, 0x10, 0x02,
                           0x0a, 0x02, 0x18, 0x01, 0x0a, 0x02, 0x18, 0x02};
      pb_decode_ctx_t stream;
      Message11 msg = Message11_init_default;
      size_t allocs_before;
      int noinit;

      for (noinit = 0; noinit <= 1; noinit++)
      {
        allocs_before = get_alloc_count();
        pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
        if (noinit)
        {
          COMMENT("Test NOINIT static fixarray entries with pointer fields, field occurs again");
          stream.flags |= PB_DECODE_CTX_FLAG_NOINIT;
        }
        else
        {
          COMMENT("Test static fixarray entries with pointer fields, field occurs again");
        }
        TEST(pb_decode(&stream, Message11_fields, &msg));
        TEST(msg.submsgs[0].str != NULL && strcmp(msg.submsgs[0].str, "a") == 0);
        TEST(msg.submsgs[1].str != NULL && strcmp(msg.submsgs[1].str, "b") == 0);
        TEST(msg.submsgs[0].a == 1 && msg.submsgs[1].a == 2);
#if !PB_NO_DEFAULT_VALUES
        TEST(msg.submsgs[0].c == 7 && msg.submsgs[1].c == 7);
#endif
        pb_release(&stream, Message11_fields, &msg);
        TEST(get_alloc_count() == allocs_before);
      }
    }

    {
      /* Inner Message11: submsgs { str: "a" } submsgs { str: "b" }, then
       * submsgs { a: 1 } submsgs { a: 2 }. Both parents occur two times. */
      pb_byte_t input[] = {0x0a, 0x0a, 0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'b',
                           0x0a, 0x08, 0x0a, 0x02, 0x18, 0x01, 0x0a, 0x02, 0x18, 0x02,
                           0x12, 0x0a, 0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'b',
                           0x12, 0x08, 0x0a, 0x02, 0x18, 0x01, 0x0a, 0x02, 0x18, 0x02};
      pb_decode_ctx_t stream;
      Message12 msg = Message12_init_default;
      size_t allocs_before = get_alloc_count();

      COMMENT("Test static fixarray entries with pointer fields in a parent that occurs again");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message12_fields, &msg));
      TEST(msg.msg.submsgs[0].str != NULL && strcmp(msg.msg.submsgs[0].str, "a") == 0);
      TEST(msg.msg.submsgs[1].str != NULL && strcmp(msg.msg.submsgs[1].str, "b") == 0);
      TEST(msg.msg.submsgs[0].a == 1 && msg.msg.submsgs[1].a == 2);
#if !PB_NO_DEFAULT_VALUES
      TEST(msg.msg.submsgs[0].c == 7 && msg.msg.submsgs[1].c == 7);
#endif
      TEST(msg.pointer_msg != NULL);
      if (msg.pointer_msg != NULL)
      {
        TEST(msg.pointer_msg->submsgs[0].str != NULL && strcmp(msg.pointer_msg->submsgs[0].str, "a") == 0);
        TEST(msg.pointer_msg->submsgs[1].str != NULL && strcmp(msg.pointer_msg->submsgs[1].str, "b") == 0);
        TEST(msg.pointer_msg->submsgs[0].a == 1 && msg.pointer_msg->submsgs[1].a == 2);
      }
      pb_release(&stream, Message12_fields, &msg);
      TEST(get_alloc_count() == allocs_before);
    }

    {
      /* submsgs { sub { str: "x" } } submsgs { sub { str: "y" } } values: 1, 2
       * submsgs { i: 1 } submsgs { i: 2 } */
      pb_byte_t input[] = {0x0a, 0x05, 0x32, 0x03, 0x0a, 0x01, 'x', 0x0a, 0x05, 0x32, 0x03, 0x0a, 0x01, 'y',
                           0x10, 0x01, 0x10, 0x02,
                           0x0a, 0x02, 0x38, 0x01, 0x0a, 0x02, 0x38, 0x02};
      pb_decode_ctx_t stream;
      Message11 msg = Message11_init_default;
      size_t allocs_before = get_alloc_count();

      COMMENT("Test static fixarray entries, oneof member with pointers replaced when the field occurs again");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message11_fields, &msg));
      TEST(msg.submsgs[0].which_choice == PointerSubMessageWithDefault_i_tag && msg.submsgs[0].choice.i == 1);
      TEST(msg.submsgs[1].which_choice == PointerSubMessageWithDefault_i_tag && msg.submsgs[1].choice.i == 2);
      pb_release(&stream, Message11_fields, &msg);
      TEST(get_alloc_count() == allocs_before);
    }

    {
      /* submsgs { counted: 1, 2 } submsgs { counted: 1, 2 } values: 1, 2
       * submsgs { counted: 3, 4 } submsgs { counted: 3, 4 } */
      pb_byte_t input[] = {0x0a, 0x04, 0x20, 0x01, 0x20, 0x02, 0x0a, 0x04, 0x20, 0x01, 0x20, 0x02,
                           0x10, 0x01, 0x10, 0x02,
                           0x0a, 0x04, 0x20, 0x03, 0x20, 0x04, 0x0a, 0x04, 0x20, 0x03, 0x20, 0x04};
      pb_decode_ctx_t stream;
      Message11 msg = Message11_init_default;
      size_t allocs_before = get_alloc_count();

      COMMENT("Test static fixarray entries, counted array is appended when the field occurs again");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(!pb_decode(&stream, Message11_fields, &msg) && COMPARE_ERRMSG(&stream, "array overflow"));
      TEST(get_alloc_count() == allocs_before);
    }

    {
      /* submsgs { pointer_values: 1, 2 } submsgs { pointer_values: 3 } values: 1, 2
       * submsgs { pointer_values: 5 } submsgs { pointer_values: 6 } */
      pb_byte_t input[] = {0x0a, 0x04, 0x28, 0x01, 0x28, 0x02, 0x0a, 0x02, 0x28, 0x03,
                           0x10, 0x01, 0x10, 0x02,
                           0x0a, 0x02, 0x28, 0x05, 0x0a, 0x02, 0x28, 0x06};
      pb_decode_ctx_t stream;
      Message11 msg = Message11_init_default;
      size_t allocs_before = get_alloc_count();

      COMMENT("Test static fixarray entries, pointer array is appended when the field occurs again");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message11_fields, &msg));
      TEST(msg.submsgs[0].pointer_values_count == 3 && msg.submsgs[0].pointer_values != NULL &&
           msg.submsgs[0].pointer_values[0] == 1 && msg.submsgs[0].pointer_values[1] == 2 &&
           msg.submsgs[0].pointer_values[2] == 5);
      TEST(msg.submsgs[1].pointer_values_count == 2 && msg.submsgs[1].pointer_values != NULL &&
           msg.submsgs[1].pointer_values[0] == 3 && msg.submsgs[1].pointer_values[1] == 6);
      pb_release(&stream, Message11_fields, &msg);
      TEST(get_alloc_count() == allocs_before);
    }

#if !PB_NO_DEFAULT_VALUES
    {
      /* entries { a: 1 } entries { a: 2 } */
      pb_byte_t input[] = {0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x02};
      pb_decode_ctx_t stream;
      Message10 msg = Message10_init_zero;
      size_t allocs_before = get_alloc_count();

      COMMENT("Test NOINIT into a new pointer fixarray gives the default values");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      stream.flags |= PB_DECODE_CTX_FLAG_NOINIT;
      TEST(pb_decode(&stream, Message10_fields, &msg));
      TEST(msg.entries != NULL);
      TEST((*msg.entries)[0].a == 1 && (*msg.entries)[0].c == 7);
      TEST((*msg.entries)[1].a == 2 && (*msg.entries)[1].c == 7);
      pb_release(&stream, Message10_fields, &msg);
      TEST(get_alloc_count() == allocs_before);
    }
#endif
#endif

    {
      pb_byte_t input[] = {0x20, 0x01}; /* marker = 1, fixed count fields omitted */
      pb_decode_ctx_t stream;
      Message8 msg;
      Message8 zero = Message8_init_zero;

      COMMENT("Test that omitted static fixarrays of scalars, bytes and strings are cleared");

      memset(&msg, 0x41, sizeof(msg));
      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message8_fields, &msg));
      TEST(msg.has_marker && msg.marker == 1);
      TEST(memcmp(&msg.values, &zero.values, sizeof(msg.values)) == 0);
      TEST(memcmp(&msg.data, &zero.data, sizeof(msg.data)) == 0);
      TEST(memcmp(&msg.names, &zero.names, sizeof(msg.names)) == 0);
    }

    {
      /* values: 1, 2, 3, names: "a", "b", values: 4, 5, 6 */
      pb_byte_t input[] = {0x08, 0x01, 0x08, 0x02, 0x08, 0x03,
                           0x1a, 0x01, 'a', 0x1a, 0x01, 'b',
                           0x08, 0x04, 0x08, 0x05, 0x08, 0x06};
      pb_decode_ctx_t stream;
      Message8 msg = Message8_init_zero;

      COMMENT("Test static fixarray replaces its entries when the field occurs again");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message8_fields, &msg));
      TEST(msg.values[0] == 4 && msg.values[1] == 5 && msg.values[2] == 6);
      TEST(strcmp(msg.names[0], "a") == 0 && strcmp(msg.names[1], "b") == 0);
    }

    {
      /* entries { a: 1 } entries { a: 2 } entries_def { a: 3 } entries_def { a: 4 } */
      pb_byte_t input[] = {0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x02,
                           0x12, 0x02, 0x08, 0x03, 0x12, 0x02, 0x08, 0x04};
      pb_decode_ctx_t stream;
      Message9 msg = Message9_init_default;
      int i;

      COMMENT("Test NOINIT merges the decoded fields into static fixarray entries");

      for (i = 0; i < 2; i++)
      {
        msg.entries[i].has_b = true;
        msg.entries[i].b = 10 + i;
        msg.entries_def[i].has_b = true;
        msg.entries_def[i].b = 20 + i;
        msg.entries_def[i].has_c = true;
        msg.entries_def[i].c = 30 + i;
      }
      msg.has_level = true;
      msg.level = 1;

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      stream.flags |= PB_DECODE_CTX_FLAG_NOINIT;
      TEST(pb_decode(&stream, Message9_fields, &msg));
      TEST(msg.entries[0].a == 1 && msg.entries[0].has_b && msg.entries[0].b == 10);
      TEST(msg.entries[1].a == 2 && msg.entries[1].has_b && msg.entries[1].b == 11);
      TEST(msg.entries_def[0].a == 3 && msg.entries_def[0].has_b && msg.entries_def[0].b == 20);
      TEST(msg.entries_def[0].has_c && msg.entries_def[0].c == 30);
      TEST(msg.entries_def[1].a == 4 && msg.entries_def[1].has_b && msg.entries_def[1].b == 21);
      TEST(msg.entries_def[1].has_c && msg.entries_def[1].c == 31);

      COMMENT("Test NOINIT does not set default values");
      TEST(msg.has_level && msg.level == 1);

#if !PB_NO_DEFAULT_VALUES
      COMMENT("Test without NOINIT the fixarray entries get their default values");
      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message9_fields, &msg));
      TEST(msg.entries[0].a == 1 && !msg.entries[0].has_b);
      TEST(msg.entries_def[0].a == 3 && !msg.entries_def[0].has_b);
      TEST(!msg.entries_def[0].has_c && msg.entries_def[0].c == 7);
      TEST(!msg.has_level && msg.level == 5);
#endif
    }

#if !PB_NO_DEFAULT_VALUES
    {
      /* entries_def { a: 3 } entries_def { a: 4 } entries { a: 1 } entries { a: 2 }
       * entries_def { b: 5 } entries_def { b: 6 } */
      pb_byte_t input[] = {0x12, 0x02, 0x08, 0x03, 0x12, 0x02, 0x08, 0x04,
                           0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x02,
                           0x12, 0x02, 0x10, 0x05, 0x12, 0x02, 0x10, 0x06};
      pb_decode_ctx_t stream;
      Message9 msg = Message9_init_zero;

      COMMENT("Test without NOINIT a fixarray entry with default values is merged when the field occurs again");

      pb_init_decode_ctx_for_buffer(&stream, input, sizeof(input));
      TEST(pb_decode(&stream, Message9_fields, &msg));
      TEST(msg.entries_def[0].a == 3 && msg.entries_def[0].b == 5 && msg.entries_def[0].c == 7);
      TEST(msg.entries_def[1].a == 4 && msg.entries_def[1].b == 6 && msg.entries_def[1].c == 7);
      TEST(!msg.entries_def[0].has_c && !msg.entries_def[1].has_c);
    }
#endif

    {
      /* name: "Sub" */
      pb_byte_t input_once[] = {0x22, 0x03, 'S', 'u', 'b'};
      /* name: "Speaker Descr", then name: "Sub" */
      pb_byte_t input_twice[] = {0x22, 0x0d, 'S', 'p', 'e', 'a', 'k', 'e', 'r', ' ', 'D', 'e', 's', 'c', 'r',
                                 0x22, 0x03, 'S', 'u', 'b'};
      pb_decode_ctx_t stream;
      Message9 msg = Message9_init_zero;
      const char expected[sizeof(msg.name)] = "Sub";

      COMMENT("Test decoded string clears the end of the old value with NOINIT");

      msg.has_name = true;
      strcpy(msg.name, "Speaker Descr");
      pb_init_decode_ctx_for_buffer(&stream, input_once, sizeof(input_once));
      stream.flags |= PB_DECODE_CTX_FLAG_NOINIT;
      TEST(pb_decode(&stream, Message9_fields, &msg));
      TEST(memcmp(msg.name, expected, sizeof(expected)) == 0);

      COMMENT("Test decoded string clears the end of an earlier value in the input");

      pb_init_decode_ctx_for_buffer(&stream, input_twice, sizeof(input_twice));
      TEST(pb_decode(&stream, Message9_fields, &msg));
      TEST(memcmp(msg.name, expected, sizeof(expected)) == 0);
    }

    if (status != 0)
        fprintf(stdout, "\n\nSome tests FAILED!\n");

    return status;
}
