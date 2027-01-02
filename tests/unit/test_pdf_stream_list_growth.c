/* Copyright (C) 2023-2027 CascadiaVoxel LLC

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


/* The list of decoded object streams keeps its count in step with its array.

   prc_pdf_object_stream_decompress raised the count of streams before it grew the array, so when the allocation
   failed the count claimed entries the array did not have. The cleanup in prc_pdf.c walks as many entries as the
   count says and frees each, so it went past the end of the array.

   The test gives the function a list of one stream, asks for two more with the allocation made to fail, and checks
   that the count is still one. It does the same for a list that has no array yet. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    return malloc(size);
}

/* Every realloc fails */
static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    (void)ptr;
    (void)size;
    return NULL;
}

/* Every calloc through malloc fails once armed */
static int fail_malloc = 0;

static void *
hook_malloc_armed(void *opaque, size_t size)
{
    (void)opaque;
    return fail_malloc ? NULL : malloc(size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

int
main(void)
{
    prc_hooks hooks;
    prc_context *ctx;
    prc_pdf_head_xref head;
    prc_pdf_uncompressed_object_stream_list list;
    prc_pdf_uncompressed_object_stream *one;
    uint8_t file[4] = { 0, 0, 0, 0 };
    int code;

    PRC_TEST_BEGIN("test_pdf_stream_list_growth");

    hooks.opaque = NULL;
    hooks.malloc = hook_malloc_armed;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    (void)hook_malloc;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&head, 0, sizeof(head));

    printf("  sub-case: a list with an array, grown while the allocation fails\n");
    memset(&list, 0, sizeof(list));
    one = (prc_pdf_uncompressed_object_stream *)prc_calloc(ctx, 1, sizeof(*one));
    PRC_ASSERT_NOT_NULL(one);
    list.ustream = one;
    list.number_streams = 1;
    code = prc_pdf_object_stream_decompress(ctx, file, sizeof(file), &head, 2, &list, 0, 0, NULL);
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(list.number_streams, 1);
    PRC_ASSERT(list.ustream == one);
    prc_free(ctx, one);

    printf("  sub-case: a list with no array, while the allocation fails\n");
    memset(&list, 0, sizeof(list));
    fail_malloc = 1;
    code = prc_pdf_object_stream_decompress(ctx, file, sizeof(file), &head, 3, &list, 0, 0, NULL);
    fail_malloc = 0;
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(list.number_streams, 0);
    PRC_ASSERT(list.ustream == NULL);

    PRC_TEST_END;
}
