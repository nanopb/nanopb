#include "defaults.pb.h"
#include <unittests.h>
#include <nanopb/pb_decode.h>

int check_defaults(const DefaultsMsg *msg)
{
    int status = 0;
    
    TEST(msg->b1[0] == 0xDE && msg->b1[1] == 0xAD && msg->b1[2] == 0x00 &&
         msg->b1[3] == 0xBE && msg->b1[4] == 0xEF);
    TEST(msg->b2.bytes[0] == 0xDE && msg->b2.bytes[1] == 0xAD &&
         msg->b2.bytes[2] == 0x00 && msg->b2.bytes[3] == 0xBE &&
         msg->b2.bytes[4] == 0xEF && msg->b2.size == 5);
    TEST(msg->b3.bytes[0] == 0xDE && msg->b3.bytes[1] == 0xAD &&
         msg->b3.bytes[2] == 0x00 && msg->b3.bytes[3] == 0xBE &&
         msg->b3.bytes[4] == 0xEF && msg->b2.size == 5);
    TEST(msg->s1[0] == (char)0xC3 && msg->s1[1] == (char)0xA4 &&
         msg->s1[2] == (char)0xC3 && msg->s1[3] == (char)0xB6 &&
         msg->s1[4] == '\0');
    TEST(strcmp(msg->s2, "say \"hello\"") == 0);
    TEST(memcmp(msg->s3, "\001a\002F\0030\0007", 9) == 0);
    TEST(strcmp(msg->s4, "slash\\quote'line\n\r\t") == 0);
    TEST(strcmp(msg->s5, "\303\251A9f\344\270\2550") == 0);
    TEST(msg->s6[0] == '\0');
    TEST(strcmp(msg->s7, "\?\?/n") == 0);
    
    return status;
}

int main()
{
    int status = 0;
    
    {
        DefaultsMsg msg = DefaultsMsg_init_default;
        COMMENT("Checking defaults from static initializer");
        status += check_defaults(&msg);
    }

#if !PB_NO_DEFAULT_VALUES
    {
        DefaultsMsg msg = DefaultsMsg_init_zero;
        pb_decode_ctx_t empty;
        pb_init_decode_ctx_for_buffer(&empty, NULL, 0);
        TEST(pb_decode(&empty, DefaultsMsg_fields, &msg));
        COMMENT("Checking defaults set at runtime");
        status += check_defaults(&msg);
    }
#endif

    return status;
}

