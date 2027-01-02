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

/* A count that is multiplied before it is handed to the allocator must not wrap.

   prc_size_mul gives the product of two sizes, or the largest size if it does not fit, and prc_calloc refuses a
   count that large. The compressed tessellation decoder also holds its point count in an int and multiplies it
   by three, so it now refuses a count of more than a third of INT_MAX.

   The test checks the product, and then gives prc_decode_compressed_tess a point array size of 0xF0000000
   (more than a third of INT_MAX points) in a structure with nothing else in it. The context's allocator fails
   any request over 64 MB, so that without the check the decoder gets as far as sizing its edge list from the
   count and fails with a memory error; with the check it is refused as a parse error, before that. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_decode_compressed_tess.h"

static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return realloc(ptr, size);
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
    prc_tess_3d_compressed *data;
    int code;

    PRC_TEST_BEGIN("test_size_times_count");

    printf("  sub-case: the product of two sizes\n");
    PRC_ASSERT(prc_size_mul(6, 7) == 42);
    PRC_ASSERT(prc_size_mul(0, 7) == 0);
    PRC_ASSERT(prc_size_mul(7, 0) == 0);
    PRC_ASSERT(prc_size_mul((size_t)-1, 1) == (size_t)-1);
    PRC_ASSERT(prc_size_mul((size_t)-1, 2) == (size_t)-1);
    PRC_ASSERT(prc_size_mul(((size_t)-1) / 3 + 1, 3) == (size_t)-1);
    PRC_ASSERT(prc_size_mul(((size_t)-1) / 3, 3) == ((size_t)-1) / 3 * 3);

    printf("  sub-case: a point count that would wrap an int is refused as a parse error\n");
    hooks.opaque = NULL;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);
    data = (prc_tess_3d_compressed *)calloc(1, sizeof(*data));
    PRC_ASSERT_NOT_NULL(data);
    data->point_array_size = 0xF0000000u;
    code = prc_decode_compressed_tess(ctx, data, 0);
    PRC_ASSERT_EQ(code, PRC_ERROR_PARSE);
    free(data);

    prc_release_context(ctx);
    PRC_TEST_END;
}
