#define _USE_MATH_DEFINES 1
#undef __STRICT_ANSI__
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <nanopb/pb_decode.h>
#include <nanopb/pb_encode.h>
#include "doublemsg.pb.h"
#include "unittests.h"

/* This message mimics how DoubleMsg would appear on e.g. AVR. */
typedef struct {
    float value;
} FloatMsg;
PB_BIND(DoubleMsg, FloatMsg, S)

static const double testvalues[] = {
           0.0,        -0.0,         0.1,         -0.1,
          M_PI,       -M_PI,  123456.789,  -123456.789,
#if defined(NAN) && defined(INFINITY)
      INFINITY,   -INFINITY,         NAN, INFINITY - INFINITY,
#endif
          1e38,       -1e38,        1e39,        -1e39,
         1e-38,      -1e-38,       1e-39,       -1e-39,
   3.14159e-37,-3.14159e-37, 3.14159e-43, -3.14159e-43,
         1e-60,      -1e-60,       1e-45,       -1e-45,
    0.99999999999999, -0.99999999999999, 127.999999999999, -127.999999999999,
    /* Exactly halfway between two floats, must round to even */
    16777217.0, -16777217.0, 16777219.0, -16777219.0,
    0x1.000001p0, 0x1.000003p0, 0x1.fffffep127 + 0x1p103,
    /* Halfway cases of denormalized floats */
    0x1p-150, 0x1.8p-149, 0x1.4p-148, -0x1.8p-149
};

#define TESTVALUES_COUNT (sizeof(testvalues)/sizeof(testvalues[0]))

/* NaN payloads below, at and above the float mantissa cutoff. */
static const uint8_t nanvalues[][8] = {
    {1, 0, 0, 0,    0, 0, 0xF0, 0x7F},
    {1, 0, 0, 0,    0, 0, 0xF0, 0xFF},
    {0, 0, 0, 0x10, 0, 0, 0xF0, 0x7F},
    {0, 0, 0, 0x10, 0, 0, 0xF0, 0xFF},
    {0, 0, 0, 0x20, 0, 0, 0xF0, 0x7F},
    {0, 0, 0, 0x20, 0, 0, 0xF0, 0xFF}
};

int main()
{
    uint8_t buf[16];
    size_t msglen;
    int status = 0;
    int i;
    for (i = 0; i < TESTVALUES_COUNT; i++)
    {
        double orig_double = testvalues[i];
        float expected_float = (float)orig_double;
        double expected_double = (double)expected_float;

        printf("\n---- Testcase: %f ----\n", expected_float);

        {
            /* Encode the original double */
            pb_encode_ctx_t stream;
            pb_init_encode_ctx_for_buffer(&stream, buf, sizeof(buf));
            DoubleMsg msg = { 0.0 };
            msg.value = orig_double;
            TEST(pb_encode(&stream, &DoubleMsg_msg, &msg));
            msglen = stream.bytes_written;
            TEST(msglen == 9);
        }

        {
            /* Decode as float */
            pb_encode_ctx_t ostream;
            pb_decode_ctx_t stream;
            pb_init_decode_ctx_for_buffer(&stream, buf, msglen);
            FloatMsg msg = { 0.0f };
            TEST(pb_decode(&stream, &FloatMsg_msg, &msg));
            TEST(memcmp(&msg.value, &expected_float, sizeof(float)) == 0);

            /* Re-encode */
            pb_init_encode_ctx_for_buffer(&ostream, buf, sizeof(buf));
            TEST(pb_encode(&ostream, &FloatMsg_msg, &msg));
            msglen = ostream.bytes_written;
            TEST(msglen == 9);
        }

        {
            /* Decode as double */
            pb_decode_ctx_t stream;
            pb_init_decode_ctx_for_buffer(&stream, buf, msglen);
            DoubleMsg msg = { 0.0 };
            TEST(pb_decode(&stream, &DoubleMsg_msg, &msg));

            if (isnan(expected_double))
            {
                /* Bottom bits of NAN converted to double can vary */
                TEST(isnan(msg.value));
            }
            else
            {
                TEST(memcmp(&msg.value, &expected_double, sizeof(double)) == 0);
            }
        }
    }

    for (i = 0; i < sizeof(nanvalues) / sizeof(nanvalues[0]); i++)
    {
        float value;
        pb_decode_ctx_t stream;
        pb_init_decode_ctx_for_buffer(&stream, nanvalues[i], sizeof(nanvalues[i]));
        TEST(pb_decode_double_as_float(&stream, &value));
        TEST(isnan(value));
    }

    return status;
}
