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
/* A surface from curves samples each of its two curves to find its domain, and a curve drawn on a surface samples
   that surface. A curve on a surface that is itself a surface from curves, whose curves are the first curve, goes
   round for ever: the curve names the surface and the surface names the curve.

   The depth of the curves is counted in the context, and a curve nested more than 64 deep is refused. The refusal
   ended only the one call it was made in. The case of a surface from curves ignored the result of the call for its
   first curve and went on to the second, which led back to the same curve, so that each level made two calls into
   the next and the count to 64 made 2 to the power 64 calls. The stack stayed shallow, so it did not crash, and it
   did not end. The result of the first call is now looked at, and the second is not made after it has failed.

   The test builds the loop in memory (no file is read), and also builds the same two surfaces with the loop cut,
   so that the structure is known to be one that is sampled. The loop is the case that does not return without the
   change, so the test is given a time limit by ctest (30 seconds), and the case that returns is checked to have
   taken well under that. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_tessellation_exact_geom.h"

static void
make_line(prc_crv_line *line, prc_ptr_curve *curve)
{
    memset(line, 0, sizeof(*line));
    memset(curve, 0, sizeof(*curve));
    line->tag = PRC_TYPE_CRV_Line;
    line->exact_geom_transform.is_identity = 1;
    line->parameterization.interval.min_value = 0.0;
    line->parameterization.interval.max_value = 1.0;
    line->parameterization.coeff_a = 1.0;
    curve->curve_type = PRC_TYPE_CRV_Line;
    curve->crv_line = line;
}

int
main(int argc, char **argv)
{
    prc_context *ctx;
    prc_crv_line uv_line, second_line, inner_first_line, inner_second_line;
    prc_ptr_curve uv_curve, second_curve, inner_first, inner_second;
    prc_crv_onsurf onsurf;
    prc_ptr_curve onsurf_curve;
    prc_surf_fromcurves inner, outer;
    prc_type_surf outer_surface;
    prc_ptr_curve *curve_refs[1];
    prc_nano_brep_ref_data refs;
    prc_surface_sampling_info info;
    int cycle, code;
    clock_t t0;
    double seconds;

    PRC_TEST_BEGIN("test_surface_from_curves_cycle");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* Two passes: 0 cuts the loop (the inner surface has lines for curves), 1 closes it (the inner surface's
       curves are the curve on the surface, by reference to the body's table). An argument selects one. */
    for (cycle = 0; cycle < 2; cycle++)
    {
        if (argc > 1 && atoi(argv[1]) != cycle)
            continue;
        printf("  sub-case: %s\n", cycle ? "the inner surface's curves are the curve on the surface (a loop)"
                                          : "the inner surface's curves are lines (no loop)");

        make_line(&uv_line, &uv_curve);
        make_line(&second_line, &second_curve);
        make_line(&inner_first_line, &inner_first);
        make_line(&inner_second_line, &inner_second);

        /* The curve on the surface: a line in the parameter space of the inner surface */
        memset(&onsurf, 0, sizeof(onsurf));
        onsurf.tag = PRC_TYPE_CRV_OnSurf;
        onsurf.exact_geom_transform.is_identity = 1;
        onsurf.uv_curve = uv_curve;
        memset(&onsurf_curve, 0, sizeof(onsurf_curve));
        onsurf_curve.curve_type = PRC_TYPE_CRV_OnSurf;
        onsurf_curve.crv_onsurf = &onsurf;

        /* The inner surface: made from curves, and carried by the curve on the surface */
        memset(&inner, 0, sizeof(inner));
        inner.tag = PRC_TYPE_SURF_FromCurves;
        inner.exact_geom_transform.is_identity = 1;
        if (cycle)
        {
            inner.first_curve.is_referenced = 1;
            inner.first_curve.curve_identifier = 1;
            inner.second_curve.is_referenced = 1;
            inner.second_curve.curve_identifier = 1;
        }
        else
        {
            inner.first_curve = inner_first;
            inner.second_curve = inner_second;
        }
        onsurf.surface.surface.surface_type = PRC_TYPE_SURF_FromCurves;
        onsurf.surface.surface.surf_fromcurves = &inner;

        /* The outer surface, whose first curve is the curve on the surface */
        memset(&outer, 0, sizeof(outer));
        outer.tag = PRC_TYPE_SURF_FromCurves;
        outer.exact_geom_transform.is_identity = 1;
        outer.first_curve = onsurf_curve;
        outer.second_curve = second_curve;
        memset(&outer_surface, 0, sizeof(outer_surface));
        outer_surface.surface_type = PRC_TYPE_SURF_FromCurves;
        outer_surface.surf_fromcurves = &outer;

        /* The body's table of curves: number 1 is the curve on the surface */
        memset(&refs, 0, sizeof(refs));
        curve_refs[0] = &onsurf_curve;
        refs.curve_refs = curve_refs;
        refs.number_of_curve_refs = 1;
        ctx->internal.nano_brep_ref_current = &refs;
        ctx->internal.curve_depth = 0;

        memset(&info, 0, sizeof(info));
        t0 = clock();
        code = prc_get_surface_data(ctx, &outer_surface, &info);
        seconds = (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
        printf("    code %d, %.3f seconds\n", code, seconds);
        ctx->internal.nano_brep_ref_current = NULL;

        if (cycle)
        {
            /* Refused, and the count of the depth of the curves is back to 0 */
            PRC_ASSERT(code < 0);
            PRC_ASSERT_EQ(ctx->internal.curve_depth, 0u);
        }
        else
        {
            /* The same surfaces without the loop are sampled */
            PRC_ASSERT_EQ(code, 0);
        }
        PRC_ASSERT(seconds < 10.0);
    }

    prc_release_context(ctx);
    PRC_TEST_END;
}
