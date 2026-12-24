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


/* An xref entry, or an object stream's offsets, must lie inside what they index.

   - A classic xref entry marked in use whose byte offset is not inside the file names no object. The
     reader kept the offset, and prc_pdf_get_ptr_to_obj returned a pointer past the end of the buffer
     with a size of size_in - offset, which wraps. Such an entry is now kept as a free one, and the
     lookup does not use an offset outside the file.
   - An object in an object stream runs from its offset to the next object's offset, or to the end
     of the stream for the last. Offsets that run backwards, or past the stream, made that size wrap.
     Such an object is now not found.
   - An xref stream's /Index counts are checked against the data the stream holds before the array
     of entries is sized from them. The test counts the largest allocation the reader asks for. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

#define ENTRY_FREE "0000000000 65535 f \n"
#define ENTRY_USED "0000000017 00000 n \n"
#define ENTRY_FAR  "4000000000 00000 n \n"
#define TRAILER "trailer\n<</Size 3>>\nstartxref\n9\n%%EOF\n"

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

/* pdf_parse_xref over a copy of data (size bytes), whose xref starts at xref_offset */
static int
parse_xref_buffer(prc_context *ctx, const uint8_t *data, size_t size, uint32_t xref_offset, prc_pdf_head_xref *head)
{
    uint8_t *buf = (uint8_t *)malloc(size);
    prc_pdf_uncompressed_object_stream_list streams;
    prc_pdf_decrypt_params decrypt;
    uint8_t encrypted = 0;
    int code;

    PRC_ASSERT_NOT_NULL(buf);
    memcpy(buf, data, size);
    memset(head, 0, sizeof(*head));
    memset(&streams, 0, sizeof(streams));
    memset(&decrypt, 0, sizeof(decrypt));
    decrypt.file_id_length = 16; /* an xref stream's dictionary is not asked for one */
    code = pdf_parse_xref(ctx, buf, (uint32_t)size, head, &streams, &xref_offset, &encrypted, &decrypt);
    free(buf);
    return code;
}

static void
test_classic_entry_outside_file(prc_context *ctx)
{
    static const char text[] = "%PDF-1.4\nxref\n0 3\n" ENTRY_FREE ENTRY_FAR ENTRY_USED TRAILER;
    prc_pdf_head_xref head;

    printf("  sub-case: a classic entry in use at an offset outside the file is kept as a free one\n");
    PRC_ASSERT_EQ(parse_xref_buffer(ctx, (const uint8_t *)text, strlen(text), 9, &head), 0);
    PRC_ASSERT_EQ(head.num_objects, 3);
    PRC_ASSERT_EQ(head.xref_objects[1].type, PRC_PDF_XREF_FREE_TYPE);
    PRC_ASSERT_EQ(head.xref_objects[1].is_free, 1);
    PRC_ASSERT_EQ(head.xref_objects[2].type, PRC_PDF_XREF_USED_TYPE);
    PRC_ASSERT_EQ(head.xref_objects[2].byte_offset, 17);
    prc_free(ctx, head.xref_objects);
}

static void
test_lookup_offsets(prc_context *ctx)
{
    uint8_t file[64];
    prc_pdf_xref entries[2];
    prc_pdf_head_xref head;
    prc_pdf_uncompressed_object_stream_list list;
    prc_pdf_uncompressed_object_stream ustream;
    prc_pdf_object_stream_offsets offs[4];
    prc_pdf_state state;
    uint32_t size = 0;
    uint8_t in_stream = 0;
    uint8_t stream_data[20];

    memset(file, 'x', sizeof(file));
    memset(stream_data, 'y', sizeof(stream_data));
    memset(&head, 0, sizeof(head));
    memset(&list, 0, sizeof(list));
    memset(&state, 0, sizeof(state));
    memset(entries, 0, sizeof(entries));
    entries[0].object_number = 1;
    entries[0].type = PRC_PDF_XREF_USED_TYPE;
    entries[0].byte_offset = 10;
    entries[1].object_number = 2;
    entries[1].type = PRC_PDF_XREF_USED_TYPE;
    entries[1].byte_offset = 4000000000u;
    head.num_objects = 2;
    head.xref_objects = entries;

    /* an object stream of 20 bytes: object 10 at 4, object 11 at 12, object 12 at 8 (backwards), object 13 at 25 */
    memset(&ustream, 0, sizeof(ustream));
    offs[0].object_number = 10; offs[0].offset = 4;
    offs[1].object_number = 11; offs[1].offset = 12;
    offs[2].object_number = 12; offs[2].offset = 8;
    offs[3].object_number = 13; offs[3].offset = 25;
    ustream.stream = stream_data;
    ustream.stream_length = sizeof(stream_data);
    ustream.n = 4;
    ustream.object_offsets = offs;
    list.number_streams = 1;
    list.ustream = &ustream;

    state.pdf_buff_in = file;
    state.size_in = sizeof(file);
    state.head_xref = &head;
    state.stream_list = &list;

    printf("  sub-case: an in-use offset inside the file is found, with the size to the end of the file\n");
    PRC_ASSERT(prc_pdf_get_ptr_to_obj(ctx, &state, 1, &size, &in_stream) == file + 10);
    PRC_ASSERT_EQ(size, sizeof(file) - 10);

    printf("  sub-case: an in-use offset outside the file is not found\n");
    PRC_ASSERT(prc_pdf_get_ptr_to_obj(ctx, &state, 2, &size, &in_stream) == NULL);

    printf("  sub-case: object stream items: in order are found, backwards or past the end are not\n");
    PRC_ASSERT(prc_pdf_get_ptr_to_obj(ctx, &state, 10, &size, &in_stream) == stream_data + 4);
    PRC_ASSERT_EQ(size, 8);
    PRC_ASSERT_EQ(in_stream, 1);
    PRC_ASSERT(prc_pdf_get_ptr_to_obj(ctx, &state, 11, &size, &in_stream) == NULL);   /* next offset is 8, before 12 */
    PRC_ASSERT(prc_pdf_get_ptr_to_obj(ctx, &state, 12, &size, &in_stream) == NULL);   /* next offset is 25, past 20 */
    PRC_ASSERT(prc_pdf_get_ptr_to_obj(ctx, &state, 13, &size, &in_stream) == NULL);   /* the last, and past the end */
}

/* A cross-reference stream: three entries of /W [1 2 1], 12 bytes of data, with the given /Index. The last
   entry is in use at the offset last_hi * 256 + last_lo. */
static size_t
build_xref_stream(uint8_t *out, size_t cap, const char *index, uint8_t last_hi, uint8_t last_lo)
{
    uint8_t entries[12] = {
        0, 0, 0, 255,      /* free */
        1, 0, 17, 0,       /* in use at 17 */
        1, 0, 0, 0         /* in use, offset set below */
    };
    size_t n;

    entries[9] = last_hi;
    entries[10] = last_lo;

    n = (size_t)snprintf((char *)out, cap, "%%PDF-1.5\n5 0 obj\n<</Type/XRef/W [1 2 1]/Size 3/Index %s/Length 12>>\nstream\n", index);
    memcpy(out + n, entries, sizeof(entries));
    n += sizeof(entries);
    memcpy(out + n, "\nendstream\nendobj\n", 18);
    return n + 18;
}

static void
test_xref_stream_counts(void)
{
    uint8_t data[512];
    alloc_stats st;
    prc_context *ctx;
    prc_pdf_head_xref head;
    size_t size;

    printf("  sub-case: an xref stream of three entries is read\n");
    ctx = new_counting_context(&st);
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_xref_stream(data, sizeof(data), "[0 3]", 0, 81);
    PRC_ASSERT_EQ(parse_xref_buffer(ctx, data, size, 9, &head), 0);
    PRC_ASSERT_EQ(head.num_objects, 3);
    PRC_ASSERT_EQ(head.xref_objects[2].type, PRC_PDF_XREF_USED_TYPE);
    PRC_ASSERT_EQ(head.xref_objects[1].byte_offset, 17);
    prc_free(ctx, head.xref_objects);
    prc_release_context(ctx);

    printf("  sub-case: an /Index count of 2000000000 over 12 bytes of data is refused before it is allocated\n");
    ctx = new_counting_context(&st);
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_xref_stream(data, sizeof(data), "[0 2000000000]", 0, 81);
    st.largest = 0;
    PRC_ASSERT(parse_xref_buffer(ctx, data, size, 9, &head) < 0);
    printf("    largest allocation asked for: %lu bytes\n", (unsigned long)st.largest);
    PRC_ASSERT(st.largest < ((size_t)1 << 20));
    prc_release_context(ctx);

    printf("  sub-case: an xref stream entry in use at offset 4000, in a file of about 110 bytes, is kept as a free one\n");
    ctx = new_counting_context(&st);
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_xref_stream(data, sizeof(data), "[0 3]", 15, 160);
    PRC_ASSERT(size < 4000);
    PRC_ASSERT_EQ(parse_xref_buffer(ctx, data, size, 9, &head), 0);
    PRC_ASSERT_EQ(head.xref_objects[1].type, PRC_PDF_XREF_USED_TYPE);
    PRC_ASSERT_EQ(head.xref_objects[2].type, PRC_PDF_XREF_FREE_TYPE);
    prc_free(ctx, head.xref_objects);
    prc_release_context(ctx);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("pdf xref: offsets and counts are checked against what they index");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    test_classic_entry_outside_file(ctx);
    test_lookup_offsets(ctx);
    prc_release_context(ctx);

    test_xref_stream_counts();

    PRC_TEST_END;
}
