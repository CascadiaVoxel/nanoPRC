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


/* prc_sample_compressed_curve fills in a prc_exact_geom_wire_data that its caller gives it.

   When the array of sample points could not be allocated it freed the structure it had been given. Two of the
   three callers (src/prc_tessellation_exact_geom_core.c and src/prc_tessellation_exact_geom_ana_iso.c) give the
   address of a local variable, which is not something that can be freed, and the third gives a structure that it
   keeps a pointer to, which was then left pointing at freed memory and was freed again when the data was released.
   The structure belongs to the caller, and is left alone now, with no points.

   The test samples a straight line into a structure on the stack, in a context whose allocator fails the
   next request once it is switched on, and checks that the failure is reported as a memory error and that the
   structure has no points. (When the structure is freed, the program stops on the free of an address that is not
   on the heap.) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_tessellation_exact_geom.h"

/* The next request is failed, once, and the ones after it are allowed, so that the error report can be kept. The
   first request that the sampling of a line makes is the array of its points. */
static int fail_next = 0;

static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    if (fail_next)
    {
        fail_next = 0;
        return NULL;
    }
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    if (fail_next)
    {
        fail_next = 0;
        return NULL;
    }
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
    prc_compressed_curve curve;
    prc_exact_geom_wire_data wire;
    int code;

    PRC_TEST_BEGIN("test_sample_curve_alloc_failure");

    memset(&hooks, 0, sizeof(hooks));
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&curve, 0, sizeof(curve));
    curve.curve_type = PRC_HCG_Line;
    memset(&wire, 0, sizeof(wire));

    printf("  sub-case: a line is sampled\n");
    code = prc_sample_compressed_curve(ctx, NULL, &curve, 0.0, &wire, NULL);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(wire.number_of_points, 2u);
    PRC_ASSERT_NOT_NULL(wire.points);
    prc_free(ctx, wire.points);

    printf("  sub-case: the array of points cannot be allocated\n");
    memset(&wire, 0, sizeof(wire));
    fail_next = 1;
    code = prc_sample_compressed_curve(ctx, NULL, &curve, 0.0, &wire, NULL);
    fail_next = 0;
    PRC_ASSERT_EQ(code, PRC_ERROR_MEMORY);
    PRC_ASSERT_EQ(wire.number_of_points, 0u);
    PRC_ASSERT(wire.points == NULL);

    prc_release_context(ctx);
    PRC_TEST_END;
}
