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

/* PRC_TYPE_SURF_Blend01 (pdf-issues #858, CR-46; the text of PR 94 of the TWG).
   The tangent T of the cross-section is the tangent curve at v, or, if there is
   none, the first derivative of the CENTER curve at v; in either case unitized.
   XYZ = center(v) + cos(u) R(v) + sin(u) (T ^ R(v)), with R = origin - center.

   The spine is the x axis, centre(v) = (v, 0, 0). The origin curve is
   (v, 6, 0.2 v), so R = (0, 6, 0.2 v): perpendicular to the spine, and the
   origin curve itself is NOT parallel to the spine, which is what separates
   the centre-curve derivative from the origin-curve derivative. With T along
   the spine the cross-section is a circle of radius |R| in the plane x = v. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_tessellation_exact_geom.h"

#define RISE 0.2
#define BASE_RADIUS 6.0
#define V_MAX 40.0

static void
set_line_interval(prc_crv_line *line)
{
    memset(line, 0, sizeof(*line));
    line->parameterization.interval.min_value = 0.0;
    line->parameterization.interval.max_value = V_MAX;
    line->parameterization.coeff_a = 1.0;
    line->parameterization.coeff_b = 0.0;
}

/* The origin line (v, 6, 0.2 v): the line (v, 0, 0) turned and scaled onto the direction
   (1, 0, 0.2) and moved by (0, 6, 0) */
static void
set_origin_line(prc_crv_line *line)
{
    double len = sqrt(1.0 + RISE * RISE);

    set_line_interval(line);
    line->has_transform = 1;
    line->transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate | PRC_TRANSFORMATION_Scale;
    line->transform.translation.x = 0.0;
    line->transform.translation.y = BASE_RADIUS;
    line->transform.translation.z = 0.0;
    line->transform.rotation[0].x = 1.0 / len;
    line->transform.rotation[0].y = 0.0;
    line->transform.rotation[0].z = RISE / len;
    line->transform.rotation[1].x = 0.0;
    line->transform.rotation[1].y = 1.0;
    line->transform.rotation[1].z = 0.0;
    line->transform.scale = len;
}

static prc_vec3
eval_blend(prc_surf_blend01 *blend, double u, double v)
{
    prc_surface_params sp;

    memset(&sp, 0, sizeof(sp));
    sp.surface_params = blend;
    return prc_evaluate_surf_blend01(NULL, &sp, u, v);
}

/* The surface point at (u, v) against what the clause gives with T = (1, 0, 0) */
static void
check_circle(prc_surf_blend01 *blend, double v)
{
    double r_y = BASE_RADIUS, r_z = RISE * v;
    double radius = sqrt(r_y * r_y + r_z * r_z);
    prc_vec3 p;
    double angles[4] = { 0.0, 1.5707963267948966, 3.141592653589793, 1.0 };
    int k;

    /* u = 0: the origin curve itself */
    p = eval_blend(blend, 0.0, v);
    PRC_ASSERT_NEAR(p.x, v, 1e-6);
    PRC_ASSERT_NEAR(p.y, r_y, 1e-6);
    PRC_ASSERT_NEAR(p.z, r_z, 1e-6);

    /* u = pi/2: centre + T ^ R = (v, -0.2 v, 6) for T = (1, 0, 0) */
    p = eval_blend(blend, angles[1], v);
    PRC_ASSERT_NEAR(p.x, v, 1e-6);
    PRC_ASSERT_NEAR(p.y, -r_z, 1e-6);
    PRC_ASSERT_NEAR(p.z, r_y, 1e-6);

    /* every u: in the plane x = v, at the distance |R| from the centre curve */
    for (k = 0; k < 4; k++)
    {
        double dy, dz;

        p = eval_blend(blend, angles[k], v);
        dy = p.y;
        dz = p.z;
        PRC_ASSERT_NEAR(p.x, v, 1e-6);
        PRC_ASSERT_NEAR(sqrt(dy * dy + dz * dz), radius, 1e-6);
    }
}

int
main(void)
{
    prc_crv_line center, origin, tangent;
    prc_surf_blend01 blend;
    double v;

    PRC_TEST_BEGIN("blend01_center_tangent");

    set_line_interval(&center);
    set_origin_line(&origin);

    memset(&blend, 0, sizeof(blend));
    blend.center_curve.curve_type = PRC_TYPE_CRV_Line;
    blend.center_curve.crv_line = &center;
    blend.origin_curve.curve_type = PRC_TYPE_CRV_Line;
    blend.origin_curve.crv_line = &origin;
    /* tangent_curve stays zero: curve_type PRC_TYPE_ROOT, no tangent curve */

    /* No tangent curve: the tangent is the derivative of the centre curve, along the spine, whatever
       way the origin curve leans (the origin curve's own derivative is (1, 0, 0.2)) */
    for (v = 5.0; v < 36.0; v += 10.0)
        check_circle(&blend, v);

    /* A tangent curve that is not of unit length: it is unitized all the same. The "curve" here is the
       line (v, 0, 0), a vector of length v along the spine */
    set_line_interval(&tangent);
    blend.tangent_curve.curve_type = PRC_TYPE_CRV_Line;
    blend.tangent_curve.crv_line = &tangent;
    for (v = 5.0; v < 36.0; v += 10.0)
        check_circle(&blend, v);

    PRC_TEST_END;
}
