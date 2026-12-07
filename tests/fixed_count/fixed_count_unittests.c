#include <stdio.h>
#include <string.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <malloc_wrappers.h>
#include "unittests.h"
#include "fixed_count.pb.h"

int main()
{
    int status = 0;

    {
      pb_byte_t buffer[Message1_size];
      Message1 msg_a = Message1_init_zero;
      Message1 msg_b = Message1_init_zero;

      pb_ostream_t ostream;
      pb_istream_t istream;
      size_t message_length;

      msg_a.data[0] = 1;
      msg_a.data[0] = 2;
      msg_a.data[0] = 3;

      COMMENT("Test encode and decode with three entries");

      ostream = pb_ostream_from_buffer(buffer, Message1_size);
      TEST(pb_encode(&ostream, Message1_fields, &msg_a));
      message_length = ostream.bytes_written;

      istream = pb_istream_from_buffer(buffer, message_length);
      TEST(pb_decode(&istream, Message1_fields, &msg_b));

      TEST(istream.bytes_left == 0);
      TEST(memcmp(&msg_b, &msg_a, sizeof(msg_a)) == 0);
    }

    {
      pb_byte_t input[] = {0x08, 0x00, 0x08, 0x01, 0x08, 0x02, 0x08, 0x03};
      pb_istream_t stream;
      Message1 msg = Message1_init_zero;

      COMMENT("Test wrong number of entries");

      stream = pb_istream_from_buffer(input, 6);
      TEST(pb_decode(&stream, Message1_fields, &msg));
      TEST(msg.data[0] == 0 && msg.data[1] == 1 && msg.data[2] == 2);

      stream = pb_istream_from_buffer(input, 8);
      TEST(!pb_decode(&stream, Message1_fields, &msg));
      TEST(strcmp(stream.errmsg, "array overflow") == 0);

      stream = pb_istream_from_buffer(input, 4);
      TEST(!pb_decode(&stream, Message1_fields, &msg));
      TEST(strcmp(stream.errmsg, "wrong size for fixed count field") == 0);
    }

    {
      pb_byte_t buffer[Message2_size];
      Message2 msg_a = Message2_init_zero;
      Message2 msg_b = Message2_init_zero;

      pb_ostream_t ostream;
      pb_istream_t istream;
      size_t message_length;

      COMMENT("Test encode and decode with nested messages");

      msg_a.data[0].data[0] = 1;
      msg_a.data[0].data[1] = 2;
      msg_a.data[0].data[2] = 3;
      msg_a.data[1].data[0] = 4;
      msg_a.data[1].data[1] = 5;
      msg_a.data[1].data[2] = 6;

      ostream = pb_ostream_from_buffer(buffer, Message2_size);
      TEST(pb_encode(&ostream, Message2_fields, &msg_a));
      message_length = ostream.bytes_written;

      istream = pb_istream_from_buffer(buffer, message_length);
      TEST(pb_decode(&istream, Message2_fields, &msg_b));

      TEST(istream.bytes_left == 0);
      TEST(memcmp(&msg_b, &msg_a, sizeof(msg_a)) == 0);
    }

    {
      pb_byte_t buffer[Message3_size];
      Message3 msg_a = Message3_init_zero;
      Message3 msg_b = Message3_init_zero;

      pb_ostream_t ostream;
      pb_istream_t istream;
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

      ostream = pb_ostream_from_buffer(buffer, Message3_size);
      TEST(pb_encode(&ostream, Message3_fields, &msg_a));
      message_length = ostream.bytes_written;

      istream = pb_istream_from_buffer(buffer, message_length);
      TEST(pb_decode(&istream, Message3_fields, &msg_b));

      TEST(istream.bytes_left == 0);
      TEST(memcmp(&msg_b, &msg_a, sizeof(msg_a)) == 0);
    }

    {
      pb_byte_t buffer[256];
      Message4 msg_a = Message4_init_zero;
      Message4 msg_b = Message4_init_zero;

      pb_ostream_t ostream;
      pb_istream_t istream;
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

      msg_a.submsgs = &submsgs;
      msg_a.strings = &strings;

      ostream = pb_ostream_from_buffer(buffer, Message3_size);
      TEST(pb_encode(&ostream, Message4_fields, &msg_a));
      message_length = ostream.bytes_written;

      TEST(get_alloc_count() == 0);

      istream = pb_istream_from_buffer(buffer, message_length);
      TEST(pb_decode(&istream, Message4_fields, &msg_b));

      TEST(istream.bytes_left == 0);

      TEST((*msg_b.submsgs)[0].a == 1);
      TEST((*msg_b.submsgs)[1].a == 5);
      TEST((*msg_b.submsgs)[2].a == 999);

      TEST(strcmp((*msg_b.strings)[0], "a") == 0);
      TEST(strcmp((*msg_b.strings)[1], "b") == 0);
      TEST(strcmp((*msg_b.strings)[2], "abc") == 0);

      pb_release(Message4_fields, &msg_b);

      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x12, 0x01, 'a', 0x12, 0x01, 'b', 0x12, 0x01, 'c',
                           0x12, 0x01, 'd', 0x12, 0x01, 'e'};
      pb_istream_t stream;
      Message4 msg = Message4_init_zero;

      COMMENT("Test wrong number of entries in pointer type fixarray");

      stream = pb_istream_from_buffer(input, 0);
      TEST(pb_decode(&stream, Message4_fields, &msg));
      TEST(msg.strings == NULL);
      pb_release(Message4_fields, &msg);
      TEST(get_alloc_count() == 0);

      stream = pb_istream_from_buffer(input, 3);
      TEST(!pb_decode(&stream, Message4_fields, &msg));
      TEST(strcmp(stream.errmsg, "wrong size for fixed count field") == 0);
      TEST(get_alloc_count() == 0);

      stream = pb_istream_from_buffer(input, 15);
      TEST(!pb_decode(&stream, Message4_fields, &msg));
      TEST(strcmp(stream.errmsg, "array overflow") == 0);
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x0a, 0x03, 0x0a, 0x01, 'a'};
      pb_istream_t stream;
      Message5 msg;

      COMMENT("Test static fixarray of submessages with pointer fields");

      memset(&msg, 0xAA, sizeof(msg));
      stream = pb_istream_from_buffer(input, 0);
      TEST(pb_decode(&stream, Message5_fields, &msg));
      TEST(msg.submsgs[0].str == NULL && msg.submsgs[1].str == NULL);
      pb_release(Message5_fields, &msg);
      TEST(get_alloc_count() == 0);

      memset(&msg, 0xAA, sizeof(msg));
      stream = pb_istream_from_buffer(input, sizeof(input));
      TEST(!pb_decode(&stream, Message5_fields, &msg));
      TEST(strcmp(stream.errmsg, "wrong size for fixed count field") == 0);
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x12, 0x01, 'a', 0x12, 0x01, 'b', 0x12, 0x01, 'c', 0x12, 0x01, 'd',
                           0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x01,
                           0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x01,
                           0x12, 0x01, 'e', 0x12, 0x01, 'f', 0x12, 0x01, 'g', 0x12, 0x01, 'h'};
      pb_istream_t stream;
      Message4 msg = Message4_init_zero;

      COMMENT("Test pointer fixarray decoded again after another fixed count field");

      stream = pb_istream_from_buffer(input, sizeof(input));
      TEST(pb_decode(&stream, Message4_fields, &msg));
      TEST(strcmp((*msg.strings)[0], "e") == 0 && strcmp((*msg.strings)[3], "h") == 0);
      pb_release(Message4_fields, &msg);
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x0a, 0x0a, 0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'b',
                           0x0a, 0x0a, 0x0a, 0x03, 0x0a, 0x01, 'c', 0x0a, 0x03, 0x0a, 0x01, 'd'};
      pb_istream_t stream;
      Message6 msg = Message6_init_zero;

      COMMENT("Test static fixarray of submessages in a merged submessage");

      stream = pb_istream_from_buffer(input, sizeof(input));
      TEST(pb_decode(&stream, Message6_fields, &msg));
      TEST(strcmp(msg.msg.submsgs[0].str, "c") == 0 && strcmp(msg.msg.submsgs[1].str, "d") == 0);
      pb_release(Message6_fields, &msg);
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input1[] = {0x0a, 0x03, 0x0a, 0x01, 'a', 0x12, 0x01, 'b'};
      pb_byte_t input2[] = {0x0a, 0x03, 0x0a, 0x01, 'a', 0x0a, 0x03, 0x0a, 0x01, 'c'};
      pb_byte_t input3[] = {0x12, 0x01, 'b', 0x12, 0x01, 'd'};
      pb_istream_t stream;
      Message7 msg = Message7_init_zero;

      COMMENT("Test too many entries in pointer type fixarray of one");

      stream = pb_istream_from_buffer(input1, sizeof(input1));
      TEST(pb_decode(&stream, Message7_fields, &msg));
      TEST(strcmp((*msg.submsgs)[0].str, "a") == 0);
      TEST(strcmp((*msg.strings)[0], "b") == 0);
      pb_release(Message7_fields, &msg);
      TEST(get_alloc_count() == 0);

      stream = pb_istream_from_buffer(input2, sizeof(input2));
      TEST(!pb_decode(&stream, Message7_fields, &msg));
      TEST(strcmp(stream.errmsg, "array overflow") == 0);
      TEST(get_alloc_count() == 0);

      stream = pb_istream_from_buffer(input3, sizeof(input3));
      TEST(!pb_decode(&stream, Message7_fields, &msg));
      TEST(strcmp(stream.errmsg, "array overflow") == 0);
      TEST(get_alloc_count() == 0);
    }

    {
      pb_byte_t input[] = {0x20, 0x01}; /* marker = 1, fixed count fields omitted */
      pb_istream_t stream;
      Message8 msg;
      Message8 zero = Message8_init_zero;

      COMMENT("Test that omitted static fixarrays of scalars, bytes and strings are cleared");

      memset(&msg, 0x41, sizeof(msg));
      stream = pb_istream_from_buffer(input, sizeof(input));
      TEST(pb_decode(&stream, Message8_fields, &msg));
      TEST(msg.has_marker && msg.marker == 1);
      TEST(memcmp(&msg.values, &zero.values, sizeof(msg.values)) == 0);
      TEST(memcmp(&msg.data, &zero.data, sizeof(msg.data)) == 0);
      TEST(memcmp(&msg.names, &zero.names, sizeof(msg.names)) == 0);
    }

    if (status != 0)
        fprintf(stdout, "\n\nSome tests FAILED!\n");

    return status;
}
