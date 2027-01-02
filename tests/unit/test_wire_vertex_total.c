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


/* prc_write_wire_tess_ex dedups the vertices of its wire elements in a hash table, and counts them in 32 bits.

   The vertices of all the elements were added up in 32 bits, and the table was made as large as the power of
   two above twice that, so a total of 2^31 vertices or more made twice the total wrap, to 0 or to a small number,
   and gave a table of 16 slots (or fewer than there were vertices to put in it). The search for a free slot in a
   table with none does not end. A total that the 32-bit counts cannot hold (more than 2^30 - 1 vertices and
   elements) is refused now, before anything is allocated.

   The test gives one element that says it has 0x80000000 vertices, with a pointer that is never read (the
   vertices are not looked at when the total is refused), and counts the allocations of more than a megabyte that are asked for (the error report makes a small one). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_write_wire_tess.h"

static unsigned alloc_count = 0;
static int counting = 0;

static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    if (counting && size > 1024u * 1024u)
        alloc_count++;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    if (counting && size > 1024u * 1024u)
        alloc_count++;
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
    prc_bit_write_state w;
    prc_write_wire_element elem;
    static const float one_vertex[3] = { 0.0f, 0.0f, 0.0f };
    int code;

    PRC_TEST_BEGIN("test_wire_vertex_total");

    memset(&hooks, 0, sizeof(hooks));
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);

    memset(&elem, 0, sizeof(elem));
    elem.positions = one_vertex;
    elem.num_vertices = 0x80000000u;

    alloc_count = 0;
    counting = 1;
    code = prc_write_wire_tess(ctx, &w, &elem, 1);
    counting = 0;
    printf("  a total of 0x80000000 vertices: code %d, %u large allocations asked for\n", code, alloc_count);
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(alloc_count, 0u);

    prc_bitwrite_release(ctx, &w);
    prc_release_context(ctx);
    PRC_TEST_END;
}
