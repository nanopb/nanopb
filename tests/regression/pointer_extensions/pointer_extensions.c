/* Decode, encode and release extension fields that have FT_POINTER type. */

#include <stdio.h>
#include <string.h>
#include <nanopb/pb_decode.h>
#include <nanopb/pb_encode.h>
#include <malloc_wrappers.h>
#include "pointer_extensions.pb.h"
#include "unittests.h"

static void init_ctx(pb_decode_ctx_t *ctx, const pb_byte_t *data, pb_size_t size)
{
    pb_init_decode_ctx_for_buffer(ctx, data, size);
#if PB_NO_DEFAULT_ALLOCATOR
    ctx->allocator = malloc_wrappers_allocator;
#endif
}

int main(void)
{
    int status = 0;

    {
        /* bytes_ext: 24 bytes, int_ext: 7 */
        const pb_byte_t data[] = {0xa2, 0x06, 0x18,
                                  'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h',
                                  'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p',
                                  'q', 'r', 's', 't', 'u', 'v', 'w', 'x',
                                  0xb0, 0x06, 0x07};
        pb_byte_t buffer[sizeof(data)];
        Container msg = Container_init_zero;
        pb_extension_t ext1 = pb_extension_init_zero;
        pb_extension_t ext2 = pb_extension_init_zero;
        pb_bytes_t bytes = {0, NULL};
        pb_decode_ctx_t ctx;
        pb_encode_ctx_t ectx;

        COMMENT("Bytes field as an extension");
        msg.extensions = &ext1;
        ext1.type = &bytes_ext;
        ext1.dest = &bytes;
        ext1.next = &ext2;
        ext2.type = &int_ext;

        init_ctx(&ctx, data, sizeof(data));
        TEST(pb_decode(&ctx, Container_fields, &msg));
        TEST(ext1.found);
        TEST(ext1.dest == &bytes);
        TEST(ext1.next == &ext2);
        TEST(bytes.size == 24 && memcmp(bytes.bytes, data + 3, 24) == 0);
        TEST(ext2.found);
        TEST(ext2.dest != NULL && *(int32_t*)ext2.dest == 7);

        pb_init_encode_ctx_for_buffer(&ectx, buffer, sizeof(buffer));
        TEST(pb_encode(&ectx, Container_fields, &msg));
        TEST(ectx.bytes_written == sizeof(data) && memcmp(buffer, data, sizeof(data)) == 0);

        TEST(pb_release(&ctx, Container_fields, &msg));
        TEST(bytes.size == 0 && bytes.bytes == NULL);
        TEST(ext2.dest == NULL);
        TEST(get_alloc_count() == 0);

        COMMENT("Bytes field without a destination");
        ext1.dest = NULL;
        init_ctx(&ctx, data, sizeof(data));
        TEST(!pb_decode(&ctx, Container_fields, &msg));
        TEST(get_alloc_count() == 0);
    }

    {
        /* submsg_ext { inner { value: 1 } } value: 2 */
        const pb_byte_t data[] = {0xaa, 0x06, 0x04, 0x0a, 0x02, 0x08, 0x01,
                                  0x08, 0x02};
        /* submsg_ext, where the field 1 has wrong type */
        const pb_byte_t wrong_type[] = {0xaa, 0x06, 0x02, 0x08, 0x01};
        Container msg = Container_init_zero;
        pb_extension_t ext = pb_extension_init_zero;
        pb_decode_ctx_t ctx;
        SubMsg *submsg;

        COMMENT("Submessage with default values as an extension");
        msg.extensions = &ext;
        ext.type = &submsg_ext;
        init_ctx(&ctx, data, sizeof(data));
        TEST(pb_decode(&ctx, Container_fields, &msg));
        TEST(ext.found);
        TEST(msg.value == 2);
        submsg = (SubMsg*)ext.dest;
        TEST(submsg != NULL && submsg->has_inner && submsg->inner.value == 1);
#if !PB_NO_DEFAULT_VALUES
        TEST(submsg != NULL && submsg->value == 5);
#endif
        TEST(pb_release(&ctx, Container_fields, &msg));
        TEST(ext.dest == NULL);
        TEST(get_alloc_count() == 0);

        init_ctx(&ctx, wrong_type, sizeof(wrong_type));
        TEST(!pb_decode(&ctx, Container_fields, &msg));
        TEST(get_alloc_count() == 0);
    }

    {
        /* container { int_ext: 7 } */
        const pb_byte_t data[] = {0x0a, 0x03, 0xb0, 0x06, 0x07};
        Outer msg = Outer_init_zero;
        pb_extension_t ext = pb_extension_init_zero;
        pb_decode_ctx_t ctx;

        COMMENT("Release extension of a submessage");
        msg.container.extensions = &ext;
        ext.type = &int_ext;
        init_ctx(&ctx, data, sizeof(data));
        TEST(pb_decode(&ctx, Outer_fields, &msg));
        TEST(ext.dest != NULL && *(int32_t*)ext.dest == 7);
        TEST(pb_release(&ctx, Outer_fields, &msg));
        TEST(ext.dest == NULL);
        TEST(get_alloc_count() == 0);
    }

    return status;
}
