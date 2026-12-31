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

/* The ruled surface joins a point of its first curve to the point of its second curve with the same parameter.
   prc_evaluate_surf_ruled found the evaluator and parameters of both curves, then evaluated the second curve's
   parameters with the first curve's evaluator, so the second curve was never used: when the two curves are of
   different kinds the second was read as the first (here a circle read as a line). The first curve is a line
   along x (x = v); the second a circle of radius 2. At u = 1 the surface is on the circle. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_tessellation_exact_geom.h"

int
main(void)
{
    prc_crv_line line;
    prc_crv_circle circle;
    prc_surf_ruled ruled;
    prc_surface_params params;
    prc_vec3 p;
    const double pi = 3.14159265358979323846;

    PRC_TEST_BEGIN("ruled_surface_second_curve");

    memset(&line, 0, sizeof line);
    memset(&circle, 0, sizeof circle);
    memset(&ruled, 0, sizeof ruled);
    memset(&params, 0, sizeof params);

    line.parameterization.interval.min_value = 0.0;
    line.parameterization.interval.max_value = 5.0;
    line.parameterization.coeff_a = 1.0;
    circle.parameterization.interval.min_value = 0.0;
    circle.parameterization.interval.max_value = 2.0 * pi;
    circle.parameterization.coeff_a = 1.0;
    circle.radius = 2.0;

    ruled.first_curve.curve_type = PRC_TYPE_CRV_Line;
    ruled.first_curve.crv_line = &line;
    ruled.second_curve.curve_type = PRC_TYPE_CRV_Circle;
    ruled.second_curve.crv_circle = &circle;
    params.surface_params = &ruled;

    /* On the first curve (u = 0) */
    p = prc_evaluate_surf_ruled(NULL, &params, 0.0, 1.5);
    PRC_ASSERT_NEAR(p.x, 1.5, 1e-9);
    PRC_ASSERT_NEAR(p.y, 0.0, 1e-9);

    /* On the second curve (u = 1): a quarter of the way round the circle */
    p = prc_evaluate_surf_ruled(NULL, &params, 1.0, 0.5 * pi);
    PRC_ASSERT_NEAR(p.x, 0.0, 1e-9);
    PRC_ASSERT_NEAR(p.y, 2.0, 1e-9);

    /* Half way between the two */
    p = prc_evaluate_surf_ruled(NULL, &params, 0.5, 0.5 * pi);
    PRC_ASSERT_NEAR(p.x, 0.5 * (0.5 * pi), 1e-9);
    PRC_ASSERT_NEAR(p.y, 1.0, 1e-9);

    PRC_TEST_END;
}
