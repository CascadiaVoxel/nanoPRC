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

/* A size so large that adding the memory guards to it wraps must be refused.

   prc_malloc, prc_calloc and prc_realloc ask the hooks for the size wanted plus a header and a guard. With a size
   within 72 bytes of the largest size_t, that sum wraps to a small number, the hooks give back a small block, and it
   is then written to as if it were as large as was asked: the guards go at the wrong place and, for prc_calloc, so
   does the memset. Nothing in a file can ask for so much on a 64-bit build, but on a 32-bit one a count of
   0xFFFFFFF0 one-byte items is enough.

   The test asks for such a size directly. It should get NULL, and a block it holds across a prc_realloc that fails
   should still be its own. */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"

int
main(void)
{
    prc_context *ctx;
    uint8_t *p;
    uint8_t *q;

    PRC_TEST_BEGIN("memory: sizes that wrap when the guards are added");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: an ordinary allocation still works\n");
    p = (uint8_t *)prc_malloc(ctx, 100);
    PRC_ASSERT_NOT_NULL(p);
    memset(p, 7, 100);

    printf("  sub-case: prc_malloc of the largest size minus 8 is refused\n");
    PRC_ASSERT(prc_malloc(ctx, SIZE_MAX - 8) == NULL);

    printf("  sub-case: prc_calloc of one item of the largest size minus 8 is refused\n");
    PRC_ASSERT(prc_calloc(ctx, 1, SIZE_MAX - 8) == NULL);

    printf("  sub-case: prc_realloc to the largest size minus 8 is refused, and leaves the block as it was\n");
    q = (uint8_t *)prc_realloc(ctx, p, SIZE_MAX - 8);
    PRC_ASSERT(q == NULL);
    PRC_ASSERT_EQ(p[0], 7);
    PRC_ASSERT_EQ(p[99], 7);
    prc_free(ctx, p);

    prc_release_context(ctx);

    PRC_TEST_END;
}
