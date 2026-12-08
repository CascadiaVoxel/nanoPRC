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

/* The exact geometry quality setting: prc_api_set_exact_geom_quality and its
   companions, and the table of numbers behind each level.

   What this pins down:
   - the default is FAST;
   - a level is kept, and read back, per context;
   - a value that is not one of the three levels is refused and changes nothing;
   - a level cannot be changed once the exact geometry has been approximated
     (the call that does that is prc_api_get_number_tessellations), and the
     refusal says so, as PRC_API_ERROR_UNSUPPORTED;
   - the names "fast", "medium" and "exact" are read in any case, and nothing
     near them is;
   - the numbers of PRC_API_QUALITY_EXACT are the numbers that were fixed
     before the setting existed. They are written out here on purpose: a
     change to one of them changes the output of exact geometry for everyone
     who asks for EXACT, and it should be made on purpose, in this file too. */
#include <stdint.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_tessellation_exact_geom.h"

static void
check_exact_numbers(const prc_exact_geom_params *p)
{
    PRC_ASSERT_EQ(p->curve_samples, 32);
    PRC_ASSERT(p->curve_precision == 1e-1);
    PRC_ASSERT_EQ(p->surface_samples, 32);
    PRC_ASSERT(p->surface_precision == 1e-4);
    PRC_ASSERT_EQ(p->surface_max_samples, 1024);
    PRC_ASSERT(p->cylinder_precision == 1e-2);
    PRC_ASSERT_EQ(p->cylinder_max_samples, 128);
    PRC_ASSERT(p->cone_precision == 1e-2);
    PRC_ASSERT_EQ(p->cone_max_samples, 128);
    PRC_ASSERT(p->sphere_precision == 1e-2);
    PRC_ASSERT_EQ(p->sphere_max_samples, 128);
    PRC_ASSERT(p->torus_precision == 1e-2);
    PRC_ASSERT_EQ(p->torus_max_samples, 128);
    PRC_ASSERT(p->cylindrical_precision == 1e-2);
    PRC_ASSERT_EQ(p->cylindrical_max_samples, 128);
    PRC_ASSERT(p->extrusion_precision == 1e-1);
    PRC_ASSERT_EQ(p->extrusion_max_samples, 128);
    PRC_ASSERT(p->ruled_precision == 1e-1);
    PRC_ASSERT_EQ(p->ruled_max_samples, 128);
    PRC_ASSERT(p->revolution_precision == 1e-1);
    PRC_ASSERT_EQ(p->revolution_max_samples, 128);
    PRC_ASSERT(p->plane_precision == 1e-2);
    PRC_ASSERT_EQ(p->plane_max_samples, 4);
    PRC_ASSERT(p->nurbs_precision == 1e-4);
    PRC_ASSERT_EQ(p->nurbs_max_samples, 1024);
    PRC_ASSERT_EQ(p->trim_boundary_max_depth, 7);
    PRC_ASSERT_EQ(p->trim_boundary_exact_clip, 0);
    PRC_ASSERT_EQ(p->curved_loop_max_depth, 3);
    PRC_ASSERT_EQ(p->curved_edge_split_max_depth, 12);
}

static void
assert_name(const char *name, int expect_ok, prc_api_quality expect_level)
{
    prc_api_quality level = (prc_api_quality)99;
    int code = prc_api_quality_from_string(name, &level);

    if (expect_ok)
    {
        PRC_ASSERT_EQ(code, 0);
        PRC_ASSERT_EQ(level, expect_level);
    }
    else
    {
        PRC_ASSERT_EQ(code, PRC_API_ERROR_PARAMETER);
        PRC_ASSERT_EQ(level, 99); /* untouched */
    }
}

int
main(void)
{
    prc_context *ctx;
    prc_context *other;
    prc_api_quality level;

    PRC_TEST_BEGIN("test_exact_geom_quality");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* The default is FAST, and the numbers read for it are those of the FAST entry */
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_FAST);
    PRC_ASSERT(prc_exact_geom_params_for(ctx) == prc_exact_geom_params_of_level(PRC_API_QUALITY_FAST));
    PRC_ASSERT(prc_api_get_exact_geom_quality(NULL) == PRC_API_QUALITY_FAST);

    /* Each level is kept, read back, and selects its own entry */
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, PRC_API_QUALITY_EXACT), 0);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_EXACT);
    PRC_ASSERT(prc_exact_geom_params_for(ctx) == prc_exact_geom_params_of_level(PRC_API_QUALITY_EXACT));
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, PRC_API_QUALITY_MEDIUM), 0);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_MEDIUM);
    PRC_ASSERT(prc_exact_geom_params_for(ctx) == prc_exact_geom_params_of_level(PRC_API_QUALITY_MEDIUM));
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, PRC_API_QUALITY_FAST), 0);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_FAST);

    /* The levels are separate entries, not one shared by three names */
    PRC_ASSERT(prc_exact_geom_params_of_level(0) != prc_exact_geom_params_of_level(1));
    PRC_ASSERT(prc_exact_geom_params_of_level(1) != prc_exact_geom_params_of_level(2));
    /* A level outside the three reads as FAST's, and never as a stray pointer */
    PRC_ASSERT(prc_exact_geom_params_of_level(-1) == prc_exact_geom_params_of_level(0));
    PRC_ASSERT(prc_exact_geom_params_of_level(3) == prc_exact_geom_params_of_level(0));

    /* A value that is not a level is refused and changes nothing */
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, PRC_API_QUALITY_MEDIUM), 0);
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, (prc_api_quality)3), PRC_API_ERROR_PARAMETER);
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, (prc_api_quality)-1), PRC_API_ERROR_PARAMETER);
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(NULL, PRC_API_QUALITY_FAST), PRC_API_ERROR_PARAMETER);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_MEDIUM);

    /* Contexts do not share the setting */
    other = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(other);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(other), PRC_API_QUALITY_FAST);
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(other, PRC_API_QUALITY_EXACT), 0);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_MEDIUM);
    prc_release_context(other);

    /* Once the exact geometry has been approximated the level is fixed: the call says so, and keeps the
       level it had. (The flag is set by prc_approximate_objects_exact_geom, which
       prc_api_get_number_tessellations calls; a test cannot reach it without a file that has exact geometry,
       so it is set here as that function sets it.) */
    PRC_ASSERT_EQ(ctx->exact_geom_approximated, 0);
    ctx->exact_geom_approximated = 1;
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, PRC_API_QUALITY_EXACT), PRC_API_ERROR_UNSUPPORTED);
    PRC_ASSERT_EQ(prc_api_get_exact_geom_quality(ctx), PRC_API_QUALITY_MEDIUM);
    /* ... and a value that is not a level is still a parameter error, not an unsupported one */
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, (prc_api_quality)7), PRC_API_ERROR_PARAMETER);

    /* The names */
    assert_name("fast", 1, PRC_API_QUALITY_FAST);
    assert_name("FAST", 1, PRC_API_QUALITY_FAST);
    assert_name("Medium", 1, PRC_API_QUALITY_MEDIUM);
    assert_name("mEdIuM", 1, PRC_API_QUALITY_MEDIUM);
    assert_name("exact", 1, PRC_API_QUALITY_EXACT);
    assert_name("EXACT", 1, PRC_API_QUALITY_EXACT);
    assert_name("", 0, PRC_API_QUALITY_FAST);
    assert_name("fas", 0, PRC_API_QUALITY_FAST);
    assert_name("faster", 0, PRC_API_QUALITY_FAST);
    assert_name("fast-small", 0, PRC_API_QUALITY_FAST);
    assert_name(" fast", 0, PRC_API_QUALITY_FAST);
    assert_name("fast ", 0, PRC_API_QUALITY_FAST);
    assert_name("exactly", 0, PRC_API_QUALITY_FAST);
    level = (prc_api_quality)99;
    PRC_ASSERT_EQ(prc_api_quality_from_string(NULL, &level), PRC_API_ERROR_PARAMETER);
    PRC_ASSERT_EQ(level, 99);
    PRC_ASSERT_EQ(prc_api_quality_from_string("fast", NULL), PRC_API_ERROR_PARAMETER);

    /* The exact trim clip: on for FAST, off for the others (their output is what it was) */
    PRC_ASSERT_EQ(prc_exact_geom_params_of_level(PRC_API_QUALITY_FAST)->trim_boundary_exact_clip, 1);
    PRC_ASSERT_EQ(prc_exact_geom_params_of_level(PRC_API_QUALITY_MEDIUM)->trim_boundary_exact_clip, 0);
    PRC_ASSERT_EQ(prc_exact_geom_params_of_level(PRC_API_QUALITY_EXACT)->trim_boundary_exact_clip, 0);

    /* EXACT holds the numbers that were fixed before the setting existed */
    check_exact_numbers(prc_exact_geom_params_of_level(PRC_API_QUALITY_EXACT));

    prc_release_context(ctx);
    PRC_TEST_END;
}
