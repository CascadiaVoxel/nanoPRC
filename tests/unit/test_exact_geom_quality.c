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
#include <string.h>
#include <math.h>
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
    /* what FAST and MEDIUM add is off */
    PRC_ASSERT(p->curve_precision_rel == 0.0);
    PRC_ASSERT_EQ(p->initial_samples_cap, 0);
    PRC_ASSERT(p->surface_tolerance_rel == 0.0);
    PRC_ASSERT(p->surface_tolerance_floor_rel == 0.0);
    PRC_ASSERT(p->grid_width_cells == 0.0);
    PRC_ASSERT_EQ(p->grid_narrow_to_loops, 0);
    PRC_ASSERT_EQ(p->trim_boundary_stitch, 0);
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

    /* FAST and MEDIUM: written out on purpose, like EXACT's, so that a change to one is made on purpose.
       What they have in common: the trim boundary is split once, cut exactly, and stitched to the loops, and a
       trimmed face's grid is narrowed to its loops and given 4 cells across its mean width. */
    {
        const prc_exact_geom_params *f = prc_exact_geom_params_of_level(PRC_API_QUALITY_FAST);
        const prc_exact_geom_params *m = prc_exact_geom_params_of_level(PRC_API_QUALITY_MEDIUM);
        const prc_exact_geom_params *x = prc_exact_geom_params_of_level(PRC_API_QUALITY_EXACT);

        PRC_ASSERT_EQ(f->curve_samples, 16);
        PRC_ASSERT(f->curve_precision_rel == 1e-3);
        PRC_ASSERT_EQ(f->surface_samples, 8);
        PRC_ASSERT_EQ(f->initial_samples_cap, 8);
        PRC_ASSERT(f->surface_tolerance_rel == 1e-2);
        PRC_ASSERT(f->surface_tolerance_floor_rel == 1e-4);
        PRC_ASSERT_EQ(m->curve_samples, 32);
        PRC_ASSERT(m->curve_precision_rel == 2e-4);
        PRC_ASSERT_EQ(m->surface_samples, 16);
        PRC_ASSERT_EQ(m->initial_samples_cap, 16);
        PRC_ASSERT(m->surface_tolerance_rel == 3e-3);
        PRC_ASSERT(m->surface_tolerance_floor_rel == 5e-5);
        PRC_ASSERT_EQ(f->trim_boundary_max_depth, 1);
        PRC_ASSERT_EQ(m->trim_boundary_max_depth, 1);
        PRC_ASSERT_EQ(f->trim_boundary_exact_clip, 1);
        PRC_ASSERT_EQ(m->trim_boundary_exact_clip, 1);
        PRC_ASSERT_EQ(f->trim_boundary_stitch, 1);
        PRC_ASSERT_EQ(m->trim_boundary_stitch, 1);
        PRC_ASSERT(f->grid_width_cells == 4.0);
        PRC_ASSERT(m->grid_width_cells == 4.0);
        PRC_ASSERT_EQ(f->grid_narrow_to_loops, 1);
        PRC_ASSERT_EQ(m->grid_narrow_to_loops, 1);
        /* each level is finer than the one before it, in every number that sets the fineness */
        PRC_ASSERT(f->curve_samples < m->curve_samples && m->curve_samples <= x->curve_samples);
        PRC_ASSERT(f->curve_precision_rel > m->curve_precision_rel);
        PRC_ASSERT(f->surface_tolerance_rel > m->surface_tolerance_rel);
        PRC_ASSERT(f->surface_samples < m->surface_samples && m->surface_samples <= x->surface_samples);
    }

    /* The curve precision: a fraction of the body's diagonal where the level has one and the diagonal is known,
       else the absolute number (which is all that EXACT has) */
    other = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(other);
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(other, PRC_API_QUALITY_FAST), 0);
    PRC_ASSERT(prc_exact_geom_curve_precision(other) == 1e-1);          /* no diagonal known */
    other->exact_geom_body_diagonal = 50.0;
    PRC_ASSERT(fabs(prc_exact_geom_curve_precision(other) - 0.05) < 1e-12);
    other->exact_geom_body_diagonal = 0.0;
    prc_release_context(other);
    other = prc_new_context(NULL);
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(other, PRC_API_QUALITY_EXACT), 0);
    other->exact_geom_body_diagonal = 50.0;
    PRC_ASSERT(prc_exact_geom_curve_precision(other) == 1e-1);          /* EXACT ignores it */
    prc_release_context(other);

    /* The diagonal of a body: its bounding box for a B-rep, and nothing for what has no box */
    {
        prc_topo topo;
        prc_topo_brep_data brep;

        memset(&topo, 0, sizeof topo);
        memset(&brep, 0, sizeof brep);
        PRC_ASSERT(prc_exact_geom_body_diagonal(NULL) == 0.0);
        PRC_ASSERT(prc_exact_geom_body_diagonal(&topo) == 0.0);
        topo.tag = PRC_TYPE_TOPO_BrepData;
        topo.topo_brep_data = &brep;
        PRC_ASSERT(prc_exact_geom_body_diagonal(&topo) == 0.0);         /* a box with no extent */
        brep.bounding_box.minimum_corner.x = 1.0;
        brep.bounding_box.minimum_corner.y = 2.0;
        brep.bounding_box.minimum_corner.z = 3.0;
        brep.bounding_box.maximum_corner.x = 4.0;
        brep.bounding_box.maximum_corner.y = 6.0;
        brep.bounding_box.maximum_corner.z = 3.0;
        PRC_ASSERT(fabs(prc_exact_geom_body_diagonal(&topo) - 5.0) < 1e-12);
        brep.bounding_box.maximum_corner.x = 0.0;                        /* upside down: no box */
        PRC_ASSERT(prc_exact_geom_body_diagonal(&topo) == 0.0);
    }

    /* EXACT holds the numbers that were fixed before the setting existed */
    check_exact_numbers(prc_exact_geom_params_of_level(PRC_API_QUALITY_EXACT));

    prc_release_context(ctx);
    PRC_TEST_END;
}
