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

/* The PDF 2.0 rich media path, and the helpers it uses, on files that carry what they should and a little less.

   A rich media annotation may give a /RichMediaSettings dictionary that has no /Activation in it, because the
   whole of it is optional. The search for /Activation was not checked, so the pointer that search was to set
   was used with nothing in it, and the end of the dictionary was measured from the wrong place. Settings with no
   /Activation now give a file with no named view, and the file is read.

   The copy of an unfiltered stream was not given a terminating zero, and the dictionary readers that are handed
   it use sscanf, which reads to the end of a run of digits. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

/* An allocator that fills what it hands out with 0xAA, so that a byte nobody set is not zero by accident */
static void *
hook_malloc(void *opaque, size_t size)
{
    void *p = malloc(size);

    (void)opaque;
    if (p != NULL)
        memset(p, 0xAA, size);
    return p;
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    return realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

static prc_context *
new_filled_context(void)
{
    prc_hooks hooks;

    hooks.opaque = NULL;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    return prc_new_context(&hooks);
}

static void
test_unfiltered_stream_ends_in_zero(void)
{
    static const char object[] = "<</Length 4>>";
    uint8_t stream[4] = { '1', '2', '3', '4' };
    uint8_t *out = NULL;
    uint32_t size = 0;
    prc_context *ctx = new_filled_context();

    printf("  sub-case: the copy of an unfiltered stream of digits ends in a zero byte\n");
    PRC_ASSERT_NOT_NULL(ctx);
    PRC_ASSERT_EQ(pdf_get_stream_data(ctx, (uint8_t *)object, (uint8_t *)object + sizeof(object) - 1,
        stream, sizeof(stream), &out, &size), 0);
    PRC_ASSERT_EQ(size, 4);
    PRC_ASSERT(memcmp(out, "1234", 4) == 0);
    PRC_ASSERT_EQ(out[4], 0);
    prc_free(ctx, out);
    prc_release_context(ctx);
}

/* A classic cross-reference table over the objects in text, which are numbered from 1 in order */
static size_t
build_pdf(uint8_t *out, size_t cap, const char *settings_dict)
{
    char objs[7][400];
    size_t offs[7];
    size_t n = 0;
    size_t xref_at;
    int k;

    snprintf(objs[1], sizeof(objs[1]), "<</Type/Catalog>>");
    snprintf(objs[2], sizeof(objs[2]), "<</Type/Annot/Subtype/RichMedia/RichMediaContent 3 0 R/RichMediaSettings 4 0 R>>");
    snprintf(objs[3], sizeof(objs[3]), "<</Assets <</Names [(model.prc) 5 0 R]>> >>");
    snprintf(objs[4], sizeof(objs[4]), "%s", settings_dict);
    snprintf(objs[5], sizeof(objs[5]), "<</Type/Filespec/F(model.prc)/EF <</F 6 0 R>> >>");
    snprintf(objs[6], sizeof(objs[6]), "<</Type/EmbeddedFile/Subtype/model#2Fprc/Length 8>>\nstream\nDATA1234\nendstream");

    n += (size_t)snprintf((char *)out + n, cap - n, "%%PDF-1.7\n");
    for (k = 1; k <= 6; k++)
    {
        offs[k] = n;
        n += (size_t)snprintf((char *)out + n, cap - n, "%d 0 obj\n%s\nendobj\n", k, objs[k]);
    }
    xref_at = n;
    n += (size_t)snprintf((char *)out + n, cap - n, "xref\n0 7\n0000000000 65535 f \n");
    for (k = 1; k <= 6; k++)
        n += (size_t)snprintf((char *)out + n, cap - n, "%010lu 00000 n \n", (unsigned long)offs[k]);
    n += (size_t)snprintf((char *)out + n, cap - n,
        "trailer\n<</Size 7/Root 1 0 R/ID [<00112233445566778899AABBCCDDEEFF><00112233445566778899AABBCCDDEEFF>]>>\nstartxref\n%lu\n%%%%EOF\n",
        (unsigned long)xref_at);
    return n;
}

static void
test_settings_without_activation(void)
{
    uint8_t file[2048];
    uint8_t *buf;
    uint8_t *prc = NULL;
    uint32_t prc_size = 0;
    prc_api_view *views = NULL;
    uint32_t number_views = 0;
    prc_context *ctx;
    size_t size;
    int code;

    printf("  sub-case: rich media settings with no /Activation give a file with no named view\n");
    ctx = new_filled_context();
    PRC_ASSERT_NOT_NULL(ctx);
    size = build_pdf(file, sizeof(file), "<</Foo 1>>");
    buf = (uint8_t *)malloc(size);
    PRC_ASSERT_NOT_NULL(buf);
    memcpy(buf, file, size);
    code = pdf_extract_prc(ctx, buf, (uint32_t)size, &prc, &prc_size, &views, &number_views);
    if (code < 0)
        prc_print_error_stack(ctx);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(prc_size, 8);
    PRC_ASSERT(memcmp(prc, "DATA1234", 8) == 0);
    PRC_ASSERT_EQ(number_views, 0);
    prc_free(ctx, prc);
    free(buf);
    prc_release_context(ctx);
}

int
main(void)
{
    PRC_TEST_BEGIN("pdf container: rich media settings and stream copies");

    test_unfiltered_stream_ends_in_zero();
    test_settings_without_activation();

    PRC_TEST_END;
}
