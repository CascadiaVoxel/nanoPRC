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

/* Cross-reference parsing: a wide type field is not cut short, a failed allocation leaves the table whole,
   and a file that ends part way through a keyword is not read past its end.

   The type of an xref stream entry was read into eight bits, so with /W [2 2 1] a type field of 0x0101 was read
   as 1: an entry that is not of type 0, 1 or 2 was taken as one in use. The field is now read whole.

   The count of objects was stored before the array that holds them was allocated. When the allocation failed the
   structure claimed entries it did not have. The test fails each allocation of one parse in turn and checks that
   a structure with no array has no count.

   A search for "trailer" or "xref" compared with strncmp, which reads past the end of a buffer that ends in the
   first letters of the word. The last case ends a file with "trail". Its read past the end shows only to a
   tool that checks reads, such as AddressSanitizer; it is here so that the file is read as it is. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

/* An allocator that fails the Nth allocation made after it is armed */
typedef struct
{
    long armed;     /* 0 = never fail */
    long count;
    int failed;
} fail_state;

static int
should_fail(fail_state *st)
{
    if (st->armed == 0)
        return 0;
    st->count++;
    if (st->count == st->armed)
    {
        st->failed = 1;
        return 1;
    }
    return 0;
}

static void *
hook_malloc(void *opaque, size_t size)
{
    return should_fail((fail_state *)opaque) ? NULL : malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    return should_fail((fail_state *)opaque) ? NULL : realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

static prc_context *
new_failing_context(fail_state *st)
{
    prc_hooks hooks;

    memset(st, 0, sizeof(*st));
    hooks.opaque = st;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    return prc_new_context(&hooks);
}

/* pdf_parse_xref over a copy of data (size bytes) in a buffer of exactly that size */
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

/* A cross-reference stream of three entries with /W [w0 w1 1] and the given 12 or 15 bytes of data */
static size_t
build_stream(uint8_t *out, size_t cap, const char *w, const uint8_t *entries, size_t entries_size)
{
    size_t n;

    n = (size_t)snprintf((char *)out, cap, "%%PDF-1.5\n5 0 obj\n<</Type/XRef/W [%s]/Size 3/Index [0 3]/Length %lu>>\nstream\n",
        w, (unsigned long)entries_size);
    memcpy(out + n, entries, entries_size);
    n += entries_size;
    memcpy(out + n, "\nendstream\nendobj\n", 18);
    return n + 18;
}

static void
test_wide_type_field(prc_context *ctx)
{
    uint8_t data[512];
    prc_pdf_head_xref head;
    size_t size;
    /* /W [2 2 1]: five bytes an entry. The third entry's type is set below. */
    uint8_t entries[15] = {
        0, 0,  0, 0,   255,     /* free */
        0, 1,  0, 17,  0,       /* type 1, in use at 17 */
        0, 1,  0, 17,  0        /* type 1, in use at 17 */
    };

    printf("  sub-case: /W [2 2 1] with every type field 0x0001 is read as type 1\n");
    size = build_stream(data, sizeof(data), "2 2 1", entries, sizeof(entries));
    PRC_ASSERT_EQ(parse_xref_buffer(ctx, data, size, 9, &head), 0);
    PRC_ASSERT_EQ(head.num_objects, 3);
    PRC_ASSERT_EQ(head.xref_objects[2].type, PRC_PDF_XREF_USED_TYPE);
    prc_free(ctx, head.xref_objects);

    printf("  sub-case: a type field of 0x0101 is refused, not read as type 1\n");
    entries[10] = 1;
    entries[11] = 1;
    size = build_stream(data, sizeof(data), "2 2 1", entries, sizeof(entries));
    PRC_ASSERT(parse_xref_buffer(ctx, data, size, 9, &head) < 0);
    if (head.xref_objects != NULL)
        prc_free(ctx, head.xref_objects);

    printf("  sub-case: a field wider than eight bytes is refused\n");
    entries[10] = 0;
    entries[11] = 1;
    size = build_stream(data, sizeof(data), "9 2 1", entries, sizeof(entries));
    PRC_ASSERT(parse_xref_buffer(ctx, data, size, 9, &head) < 0);
    if (head.xref_objects != NULL)
        prc_free(ctx, head.xref_objects);
}

static void
test_fail_each_allocation(void)
{
    uint8_t data[512];
    uint8_t entries[12] = {
        0, 0, 0, 255,      /* free */
        1, 0, 17, 0,       /* in use at 17 */
        1, 0, 18, 0        /* in use at 18 */
    };
    size_t size;
    long k, finished_at = 0, failures_seen = 0;

    printf("  sub-case: each allocation of one xref stream parse is failed in turn\n");
    size = build_stream(data, sizeof(data), "1 2 1", entries, sizeof(entries));
    for (k = 1; k < 100 && finished_at == 0; k++)
    {
        fail_state st;
        prc_context *ctx = new_failing_context(&st);
        prc_pdf_head_xref head;
        int code;

        PRC_ASSERT_NOT_NULL(ctx);
        st.armed = k;
        code = parse_xref_buffer(ctx, data, size, 9, &head);
        st.armed = 0;

        /* Whatever happened, a table with no array has no count */
        if (head.xref_objects == NULL)
        {
            PRC_ASSERT_EQ(head.num_objects, 0);
        }
        if (st.failed)
        {
            failures_seen++;
        }
        else
        {
            PRC_ASSERT_EQ(code, 0);
            finished_at = k;
        }
        if (head.xref_objects != NULL)
            prc_free(ctx, head.xref_objects);
        prc_release_context(ctx);
    }
    printf("    the parse allocates %ld times; each was failed in turn\n", finished_at - 1);
    PRC_ASSERT(finished_at > 1);
    PRC_ASSERT_EQ(failures_seen, finished_at - 1);
}

static void
test_file_ends_in_keyword_letters(prc_context *ctx)
{
    static const char text[] = "%PDF-1.4\nxref\n0 1\n0000000000 65535 f \ntrail";
    prc_pdf_head_xref head;

    printf("  sub-case: a file that ends in \"trail\" has no trailer and is refused\n");
    PRC_ASSERT(parse_xref_buffer(ctx, (const uint8_t *)text, strlen(text), 9, &head) < 0);
    if (head.xref_objects != NULL)
        prc_free(ctx, head.xref_objects);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("pdf xref: widths, failed allocations and the end of the file");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    test_wide_type_field(ctx);
    test_file_ends_in_keyword_letters(ctx);
    prc_release_context(ctx);

    test_fail_each_allocation();

    PRC_TEST_END;
}
