/* Regression test for submsg_callback on an optional field together with
 * the sort_has_beginning option. The message callback is stored in front of
 * the has_ field, so the has_ field must not be moved to the beginning. */

#include <stdio.h>
#include <nanopb/pb_decode.h>
#include "sort_has_submsg_callback.pb.h"
#include "unittests.h"

static int callback_count = 0;

static bool sub_callback(pb_decode_ctx_t *ctx, const pb_field_iter_t *field, void **arg)
{
    TestMessage *msg = (TestMessage*)*arg;
    (void)ctx;

    if (field->tag == TestMessage_sub_tag && field->pData == &msg->sub)
    {
        callback_count++;
    }

    return true;
}

int main(void)
{
    int status = 0;
    /* first: 1, sub { value: 5 }, last: 7 */
    const pb_byte_t data[] = {0x08, 0x01, 0x12, 0x02, 0x08, 0x05, 0x18, 0x07};
    TestMessage msg = TestMessage_init_zero;
    pb_decode_ctx_t stream;

    msg.cb_sub.funcs.decode = sub_callback;
    msg.cb_sub.arg = &msg;

    pb_init_decode_ctx_for_buffer(&stream, data, sizeof(data));
    TEST(pb_decode(&stream, TestMessage_fields, &msg));
    TEST(callback_count == 1);
    TEST(msg.has_first && msg.first == 1);
    TEST(msg.has_sub && msg.sub.has_value && msg.sub.value == 5);
    TEST(msg.has_last && msg.last == 7);

    return status;
}
