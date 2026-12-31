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

/* A polyline of no points: the last point is number_of_points - 1 and the samples between points are one fewer than
   their count, so both wrapped to about four billion, and the sampling that follows ran for as many. It is now
   refused when its sampling is set up. A polyline of two points is sampled as before. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

int
main(void)
{
    prc_context *ctx;
    prc_crv_polyline polyline;
    prc_polyline_point points[2];
    prc_ptr_curve curve;
    prc_curve_sampling_info info;
    int code;

    PRC_TEST_BEGIN("polyline_no_points");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&polyline, 0, sizeof polyline);
    memset(points, 0, sizeof points);
    memset(&curve, 0, sizeof curve);
    curve.curve_type = PRC_TYPE_CRV_PolyLine;
    curve.crv_polyline = &polyline;

    printf("  sub-case: no points is refused\n");
    memset(&info, 0, sizeof info);
    code = prc_get_curve_sample_info(ctx, &curve, &info);
    PRC_ASSERT(code < 0);

    printf("  sub-case: two points are sampled as before\n");
    polyline.number_of_points = 2;
    polyline.points = points;
    memset(&info, 0, sizeof info);
    code = prc_get_curve_sample_info(ctx, &curve, &info);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(info.num_samples, 2);
    PRC_ASSERT_NEAR(info.end, 1.0, 1e-12);

    prc_api_release_context(ctx);

    PRC_TEST_END;
}
