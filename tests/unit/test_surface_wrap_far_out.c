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

/* The normal of a surface is found from points a little either side of the one asked for. For a periodic surface a
   point outside the domain was taken back into it by adding or taking away the period one time after another,
   which does not end when the point is far out and the period small: adding it to a large number changes
   nothing. A point further out than a million periods, or one that is not finite, is now clamped to the
   domain instead. An ordinary point, a period or two out, is wrapped as before.

   The surface is a plane, which has no real period: the period is only that given in its sampling data. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

int
main(void)
{
    prc_context *ctx;
    prc_surf_plane plane;
    prc_surface_params params;
    prc_surface_sampling_info info;
    prc_vec3 normal;
    int code;

    PRC_TEST_BEGIN("surface_wrap_far_out");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&plane, 0, sizeof plane);
    memset(&params, 0, sizeof params);
    memset(&info, 0, sizeof info);
    plane.u_parameter_coeff_a = 1.0;
    plane.v_parameter_coeff_a = 1.0;
    plane.exact_geom_transform.is_identity = 1;
    params.surface_params = &plane;
    info.u_periodic = 1;
    info.u_period = 1e-300;

    printf("  sub-case: a point far out, with a tiny period, ends\n");
    memset(&normal, 0, sizeof normal);
    code = prc_compute_surface_normal(ctx, prc_evaluate_surf_plane, &params, -1e200, 0.5, 1e-3, 1e-3,
        0.0, 1.0, 0.0, 1.0, &info, 0, &normal);
    (void)code;

    printf("  sub-case: a point at infinity ends\n");
    info.u_period = 1.0;
    code = prc_compute_surface_normal(ctx, prc_evaluate_surf_plane, &params, INFINITY, 0.5, 1e-3, 1e-3,
        0.0, 1.0, 0.0, 1.0, &info, 0, &normal);
    (void)code;

    printf("  sub-case: an ordinary point just past the end is wrapped, as before\n");
    code = prc_compute_surface_normal(ctx, prc_evaluate_surf_plane, &params, 0.9995, 0.5, 1e-3, 1e-3,
        0.0, 1.0, 0.0, 1.0, &info, 0, &normal);
    PRC_ASSERT_EQ(code, 0);

    prc_api_release_context(ctx);

    PRC_TEST_END;
}
