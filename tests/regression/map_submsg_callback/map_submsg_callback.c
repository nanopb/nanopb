#include <stdio.h>
#include <nanopb/pb_decode.h>
#include "map_submsg_callback.pb.h"
#include "unittests.h"

static bool count_entries(pb_decode_ctx_t *stream, const pb_field_iter_t *field, void **arg)
{
    PB_UNUSED(stream);
    PB_UNUSED(field);
    (*(int*)*arg)++;
    return true;
}

int main(void)
{
    int status = 0;
    int calls = 0;
    /* numbers { key: 1 value: 10 } numbers { key: 2 value: 20 } */
    const pb_byte_t data[] = {0x0a, 0x04, 0x08, 0x01, 0x10, 0x0a,
                              0x0a, 0x04, 0x08, 0x02, 0x10, 0x14};
    MapMessage msg = MapMessage_init_zero;
    pb_decode_ctx_t stream;

    msg.cb_numbers.funcs.decode = &count_entries;
    msg.cb_numbers.arg = &calls;

    pb_init_decode_ctx_for_buffer(&stream, data, sizeof(data));
    TEST(pb_decode(&stream, MapMessage_fields, &msg));
    TEST(calls == 2);
    TEST(msg.numbers_count == 2);
    TEST(msg.numbers[0].key == 1 && msg.numbers[0].value == 10);
    TEST(msg.numbers[1].key == 2 && msg.numbers[1].value == 20);

    return status;
}
