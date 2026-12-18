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


/* The interval of a base curve is in its parameter; the implicit parameter the
   evaluation functions take is coeff_a x parameter + coeff_b (ISO 14739-1,
   6.3.4.3 Parameterization). Checked through the sampling information the
   exact-geometry tessellator uses:

   - a line whose reparameterization reverses it (coeff_a -1), as a coedge of
     Component_View_2_23_17 has: it runs the other way, and so meets the next
     coedge of its loop;
   - a circle given on [0, 1] with coeff_a 2 pi, as the standard's own example;
   - a curve with no parameterization set (coeff_a 0, as built by hand) is
     sampled over its interval as it was. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_tessellation_exact_geom.h"

#define EPS 1e-9
#define PI 3.14159265358979323846

static void
test_reversed_line(void)
{
    prc_crv_line line;
    prc_ptr_curve curve;
    prc_curve_sampling_info info;
    prc_vec3 p0, p1;

    memset(&line, 0, sizeof(line));
    memset(&curve, 0, sizeof(curve));
    memset(&info, 0, sizeof(info));
    line.parameterization.interval.min_value = -0.02592;
    line.parameterization.interval.max_value = -0.01965;
    line.parameterization.coeff_a = -1.0;
    line.parameterization.coeff_b = -0.0456;
    curve.curve_type = PRC_TYPE_CRV_Line;
    curve.crv_line = &line;
    PRC_ASSERT_EQ(prc_get_curve_sample_info(NULL, &curve, &info), 0);

    /* implicit parameters: -1 x -0.02592 - 0.0456 = -0.01968, and -0.02595 */
    PRC_ASSERT_NEAR(info.start, -0.01968, EPS);
    PRC_ASSERT_NEAR(info.end, -0.02595, EPS);
    p0 = info.curve_eval_func(NULL, info.curve_params, info.start);
    p1 = info.curve_eval_func(NULL, info.curve_params, info.end);
    PRC_ASSERT_NEAR(p0.x, -0.01968, EPS);
    PRC_ASSERT_NEAR(p1.x, -0.02595, EPS);
}

static void
test_scaled_circle(void)
{
    prc_crv_circle circle;
    prc_ptr_curve curve;
    prc_curve_sampling_info info;
    prc_vec3 q, e;

    memset(&circle, 0, sizeof(circle));
    memset(&curve, 0, sizeof(curve));
    memset(&info, 0, sizeof(info));
    circle.radius = 2.0;
    circle.parameterization.interval.min_value = 0.0;
    circle.parameterization.interval.max_value = 1.0;
    circle.parameterization.coeff_a = 2.0 * PI;
    circle.parameterization.coeff_b = 0.0;
    curve.curve_type = PRC_TYPE_CRV_Circle;
    curve.crv_circle = &circle;
    PRC_ASSERT_EQ(prc_get_curve_sample_info(NULL, &curve, &info), 0);

    PRC_ASSERT_NEAR(info.start, 0.0, EPS);
    PRC_ASSERT_NEAR(info.end, 2.0 * PI, 1e-12);
    /* a quarter of the way round the interval is a quarter turn: (0, r) */
    q = info.curve_eval_func(NULL, info.curve_params, info.start + 0.25 * (info.end - info.start));
    PRC_ASSERT_NEAR(q.x, 0.0, 1e-9);
    PRC_ASSERT_NEAR(q.y, 2.0, 1e-9);
    e = info.curve_eval_func(NULL, info.curve_params, info.end);
    PRC_ASSERT_NEAR(e.x, 2.0, 1e-9);
    PRC_ASSERT_NEAR(e.y, 0.0, 1e-9);
}

/* A semicircle with parameter values in [0, 1] (ISO 14739-1, Parameterization, the example after the full circle's):
   the implicit parameter runs from -pi/2 to pi/2, so coeff_a is pi and coeff_b is -pi/2. The values the example
   prints (coeff_a 1, coeff_b 0, interval [-pi/2, pi/2]) are the identity: the same arc, but the interval is then the
   implicit one and the parameter is not in [0, 1] */
static void
test_semicircle(void)
{
    prc_crv_circle circle;
    prc_ptr_curve curve;
    prc_curve_sampling_info info;
    prc_vec3 s, m, e;

    memset(&circle, 0, sizeof(circle));
    memset(&curve, 0, sizeof(curve));
    memset(&info, 0, sizeof(info));
    circle.radius = 2.0;
    circle.parameterization.interval.min_value = 0.0;
    circle.parameterization.interval.max_value = 1.0;
    circle.parameterization.coeff_a = PI;
    circle.parameterization.coeff_b = -PI / 2.0;
    curve.curve_type = PRC_TYPE_CRV_Circle;
    curve.crv_circle = &circle;
    PRC_ASSERT_EQ(prc_get_curve_sample_info(NULL, &curve, &info), 0);
    PRC_ASSERT_NEAR(info.start, -PI / 2.0, 1e-12);
    PRC_ASSERT_NEAR(info.end, PI / 2.0, 1e-12);
    s = info.curve_eval_func(NULL, info.curve_params, info.start);
    m = info.curve_eval_func(NULL, info.curve_params, 0.5 * (info.start + info.end));
    e = info.curve_eval_func(NULL, info.curve_params, info.end);
    PRC_ASSERT_NEAR(s.x, 0.0, 1e-9);
    PRC_ASSERT_NEAR(s.y, -2.0, 1e-9);
    PRC_ASSERT_NEAR(m.x, 2.0, 1e-9);
    PRC_ASSERT_NEAR(m.y, 0.0, 1e-9);
    PRC_ASSERT_NEAR(e.x, 0.0, 1e-9);
    PRC_ASSERT_NEAR(e.y, 2.0, 1e-9);

    /* the printed values: the identity, interval [-pi/2, pi/2] */
    circle.parameterization.interval.min_value = -PI / 2.0;
    circle.parameterization.interval.max_value = PI / 2.0;
    circle.parameterization.coeff_a = 1.0;
    circle.parameterization.coeff_b = 0.0;
    memset(&info, 0, sizeof(info));
    PRC_ASSERT_EQ(prc_get_curve_sample_info(NULL, &curve, &info), 0);
    PRC_ASSERT_NEAR(info.start, -PI / 2.0, 1e-12);
    PRC_ASSERT_NEAR(info.end, PI / 2.0, 1e-12);
    /* the parameter 0.5 is then the angle 0.5, not the middle of the arc */
    m = info.curve_eval_func(NULL, info.curve_params, 0.5);
    PRC_ASSERT_NEAR(m.x, 2.0 * cos(0.5), 1e-9);
}

static void
test_no_parameterization(void)
{
    prc_crv_line line;
    prc_ptr_curve curve;
    prc_curve_sampling_info info;

    memset(&line, 0, sizeof(line));
    memset(&curve, 0, sizeof(curve));
    memset(&info, 0, sizeof(info));
    line.parameterization.interval.min_value = 2.0;
    line.parameterization.interval.max_value = 5.0;
    curve.curve_type = PRC_TYPE_CRV_Line;
    curve.crv_line = &line;
    PRC_ASSERT_EQ(prc_get_curve_sample_info(NULL, &curve, &info), 0);
    PRC_ASSERT_NEAR(info.start, 2.0, EPS);
    PRC_ASSERT_NEAR(info.end, 5.0, EPS);
}

int
main(void)
{
    test_reversed_line();
    test_scaled_circle();
    test_semicircle();
    test_no_parameterization();
    return 0;
}
