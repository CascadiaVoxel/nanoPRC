/* Copyright (C) 2023-2026 CascadiaVoxel LLC

    nanoPRC is free software: you can redistribute it and/or modify it under
    the terms of the GNU Affero General Public License as published by the
    Free Software Foundation, either version 3 of the License, or (at your
    option) any later version.

    nanoPRC is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
    FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
    License for more details.

    You should have received a copy of the GNU Affero General Public License
    along with nanoPRC. If not, see <https://www.gnu.org/licenses/>.
*/

/* PDF object streams and decode parameters: sizes and offsets are checked against the data, and a key that is
   not one of the five asked for does not stop the parse for ever.

   /N, the number of objects in an object stream, sized an allocation as it stood. A stream of a few bytes that
   gave an /N of four billion asked for thirty-two gigabytes. Each object takes at least four bytes of the index
   at the start of the stream, so /N is now checked against the length of the stream.

   The offset of an object is its number in the index plus /First. The sum was made in 32 bits and then
   compared with the length of the stream, so a /First of 4294967295 turned an offset of 5 into 4.

   pdf_get_decode_params looked for five keys in turn and, when none matched, did not move on. A key it does not
   know (or the space before one) therefore held it where it was. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"
#include "zlib.h"

typedef struct
{
    size_t largest;
} alloc_stats;

static void *
hook_malloc(void *opaque, size_t size)
{
    alloc_stats *st = (alloc_stats *)opaque;

    if (size > st->largest)
        st->largest = size;
    if (size > ((size_t)1 << 30))
        return NULL;
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    alloc_stats *st = (alloc_stats *)opaque;

    if (size > st->largest)
        st->largest = size;
    if (size > ((size_t)1 << 30))
        return NULL;
    return realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

static prc_context *
new_counting_context(alloc_stats *st)
{
    prc_hooks hooks;

    st->largest = 0;
    hooks.opaque = st;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    return prc_new_context(&hooks);
}

/* A deflated object stream, object 7, whose dictionary gives n and first and whose data is the given text */
static size_t
build_object_stream(uint8_t *out, size_t cap, const char *n, const char *first, const char *data,
    uint32_t *obj_offset)
{
    uLongf packed_size = 128;
    Bytef packed[128];
    size_t k = (size_t)snprintf((char *)out, cap, "%%PDF-1.5\n");

    PRC_ASSERT_EQ(compress(packed, &packed_size, (const Bytef *)data, (uLong)strlen(data)), Z_OK);
    *obj_offset = (uint32_t)k;
    k += (size_t)snprintf((char *)out + k, cap - k,
        "7 0 obj\n<</Type/ObjStm/N %s/First %s/Filter/FlateDecode/Length %lu>>\nstream\n",
        n, first, (unsigned long)packed_size);
    memcpy(out + k, packed, packed_size);
    k += packed_size;
    memcpy(out + k, "\nendstream\nendobj\n", 18);
    return k + 18;
}

/* prc_pdf_object_stream_decompress for object 5 held in the stream above. The data is copied to a buffer of
   exactly its size. Returns the code, and the stream list for the caller to look at. */
static int
decompress(prc_context *ctx, const uint8_t *data, size_t size, uint32_t obj_offset,
    prc_pdf_uncompressed_object_stream_list *list)
{
    prc_pdf_xref entries[2];
    prc_pdf_head_xref head;
    uint8_t *buf = (uint8_t *)malloc(size);
    int code;

    PRC_ASSERT_NOT_NULL(buf);
    memcpy(buf, data, size);
    memset(entries, 0, sizeof(entries));
    memset(&head, 0, sizeof(head));
    memset(list, 0, sizeof(*list));
    entries[0].type = PRC_PDF_XREF_USED_TYPE;
    entries[0].object_number = 7;
    entries[0].byte_offset = obj_offset;
    entries[1].type = PRC_PDF_XREF_COMPRESSED_TYPE;
    entries[1].is_compressed = 1;
    entries[1].object_number = 5;
    entries[1].byte_offset = 7;     /* the object stream it is in */
    head.num_objects = 2;
    head.xref_objects = entries;
    code = prc_pdf_object_stream_decompress(ctx, buf, (uint32_t)size, &head, 1, list, 0, 0, NULL);
    free(buf);
    return code;
}

static void
test_object_stream(void)
{
    uint8_t data[512];
    prc_pdf_uncompressed_object_stream_list list;
    alloc_stats st;
    prc_context *ctx;
    uint32_t off;
    size_t size;

    printf("  sub-case: an object stream with one object is read, its offset the index entry plus /First\n");
    ctx = new_counting_context(&st);
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_object_stream(data, sizeof(data), "1", "4", "5 0 <</A 1>>", &off);
    PRC_ASSERT_EQ(decompress(ctx, data, size, off, &list), 0);
    PRC_ASSERT_EQ(list.ustream[0].n, 1);
    PRC_ASSERT_EQ(list.ustream[0].object_offsets[0].object_number, 5);
    PRC_ASSERT_EQ(list.ustream[0].object_offsets[0].offset, 4);
    prc_release_context(ctx);

    printf("  sub-case: /N of 4000000000 over 12 bytes of index is refused before it is allocated\n");
    ctx = new_counting_context(&st);
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_object_stream(data, sizeof(data), "4000000000", "4", "5 0 <</A 1>>", &off);
    st.largest = 0;
    PRC_ASSERT(decompress(ctx, data, size, off, &list) < 0);
    printf("    largest allocation asked for: %llu bytes\n", (unsigned long long)st.largest);
    PRC_ASSERT(st.largest < ((size_t)1 << 20));
    prc_release_context(ctx);

    printf("  sub-case: an offset plus /First that passes 32 bits is refused, not wrapped to a small one\n");
    ctx = new_counting_context(&st);
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_object_stream(data, sizeof(data), "1", "4294967295", "5 5 <</A 1>>", &off);
    PRC_ASSERT(decompress(ctx, data, size, off, &list) < 0);
    prc_release_context(ctx);
}

static void
parse_params(prc_context *ctx, const char *text, int expect_ok, int predictor, int columns)
{
    size_t n = strlen(text);
    uint8_t *buf = (uint8_t *)malloc(n);
    prc_pdf_decode_params params;
    int code;

    PRC_ASSERT_NOT_NULL(buf);
    memcpy(buf, text, n);
    code = pdf_get_decode_params(ctx, buf, buf + n, &params);
    if (expect_ok)
    {
        PRC_ASSERT_EQ(code, 0);
        PRC_ASSERT_EQ(params.predictor, predictor);
        PRC_ASSERT_EQ(params.columns, columns);
    }
    else
    {
        PRC_ASSERT(code < 0);
    }
    free(buf);
}

static void
test_decode_params(prc_context *ctx)
{
    printf("  sub-case: the two keys of a cross-reference stream are read\n");
    parse_params(ctx, "<</Columns 5/Predictor 12>>", 1, 12, 5);

    printf("  sub-case: a key that is not one of the five is stepped over, and the ones after it read\n");
    parse_params(ctx, "<</Foo 1/Columns 5/Predictor 12>>", 1, 12, 5);

    printf("  sub-case: a dictionary of only an unknown key ends at its >>\n");
    parse_params(ctx, "<</Foo 1>>", 1, 1, 1);

    printf("  sub-case: a dictionary that never ends is refused\n");
    parse_params(ctx, "<</Foo 1", 0, 0, 0);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("pdf streams: object stream sizes and decode parameters");

    test_object_stream();

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    test_decode_params(ctx);
    prc_release_context(ctx);

    PRC_TEST_END;
}
