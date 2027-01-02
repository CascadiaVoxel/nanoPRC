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


/* prc_get_surface_data works out the domain and the sampling of a surface from what the surface holds, and
   refuses a surface that does not hold enough.

   Two surfaces were not refused:

     a Blend03 surface with no elements was given the domain from its first parameter to its last, which are
     read from an array that is not there (and from the element before the first);

     a surface from curves took the range of each of its two curves from prc_get_curve_sample_info, without
     looking whether the call worked, so that for a curve that cannot be resolved the domain was made of
     whatever was in the two variables the answer was to go in.

   Both are refused now, as errors. The test gives each of them to prc_get_surface_data. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_tessellation_exact_geom.h"

int
main(int argc, char **argv)
{
    prc_context *ctx;
    prc_type_surf surface;
    prc_surface_sampling_info info;
    prc_surf_blend03 blend;
    prc_surf_fromcurves from_curves;
    int code;

    PRC_TEST_BEGIN("test_surface_sampling_info");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* A number on the command line runs only that sub-case, to see one by itself */
    printf("  sub-case: a Blend03 surface with no elements\n");
    if (argc <= 1 || atoi(argv[1]) == 0)
    {
    memset(&surface, 0, sizeof(surface));
    memset(&blend, 0, sizeof(blend));
    memset(&info, 0, sizeof(info));
    surface.surface_type = PRC_TYPE_SURF_Blend03;
    surface.surf_blend03 = &blend;
    code = prc_get_surface_data(ctx, &surface, &info);
    PRC_ASSERT_EQ(code, PRC_ERROR_PARSE);
    }

    printf("  sub-case: a surface from curves whose curves cannot be resolved\n");
    if (argc <= 1 || atoi(argv[1]) == 1)
    {
    memset(&surface, 0, sizeof(surface));
    memset(&from_curves, 0, sizeof(from_curves));
    memset(&info, 0, sizeof(info));
    /* Curves given by reference, with no table of curves for them to be found in */
    from_curves.first_curve.is_referenced = 1;
    from_curves.first_curve.curve_identifier = 1;
    from_curves.second_curve.is_referenced = 1;
    from_curves.second_curve.curve_identifier = 2;
    surface.surface_type = PRC_TYPE_SURF_FromCurves;
    surface.surf_fromcurves = &from_curves;
    code = prc_get_surface_data(ctx, &surface, &info);
    PRC_ASSERT_EQ(code, PRC_ERROR_INTERNAL);
    }

    prc_release_context(ctx);
    PRC_TEST_END;
}
