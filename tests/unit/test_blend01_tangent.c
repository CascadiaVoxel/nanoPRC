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

/* PRC_TYPE_SURF_Blend01: XYZ = center(v) + cos(u) R(v) + sin(u) (T(v) ^ R(v)), R = origin - center.
   T is the tangent curve at v, or, with none, the first derivative of the CENTRE curve at v (Adobe
   Acrobat, on Datalogics' blendtan files of 10 December 2026, tests/fixtures/datalogics: with an origin
   curve that is not parallel to the centre curve the ends are level, so the drawing follows the centre
   curve's derivative and not the origin curve's, and it has no rescaling of T ^ R to |R|); in either case
   T is unitized, and T ^ R is used as it comes. The files themselves are checked in
   test_datalogics_blend01_tangent_files.

   The spine is the x axis, centre(v) = (v, 0, 0). The origin curve is (v, 6, 0.2 v), so
   R = (0, 6, 0.2 v) and the origin curve leans away from the spine: its derivative is (1, 0, 0.2),
   the centre curve's (1, 0, 0). The two readings of the missing tangent, and a rescaling of T ^ R, each
   give another point, so the test fixes all three. */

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

/* The origin line (v, 6, 0.2 v): the line (v, 0, 0) turned and scaled onto the direction (1, 0, 0.2)
   and moved by (0, 6, 0) */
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

/* The point of the clause for the unit tangent (tx, ty, tz), computed here from the formula */
static void
expected_point(double u, double v, double tx, double ty, double tz, double out[3])
{
    double r[3], c[3];

    r[0] = 0.0;
    r[1] = BASE_RADIUS;
    r[2] = RISE * v;
    c[0] = ty * r[2] - tz * r[1];
    c[1] = tz * r[0] - tx * r[2];
    c[2] = tx * r[1] - ty * r[0];
    out[0] = v + cos(u) * r[0] + sin(u) * c[0];
    out[1] = cos(u) * r[1] + sin(u) * c[1];
    out[2] = cos(u) * r[2] + sin(u) * c[2];
}

static void
check_surface(prc_surf_blend01 *blend, double tx, double ty, double tz)
{
    double angles[4] = { 0.0, 1.5707963267948966, 3.141592653589793, 1.0 };
    double v;
    int k;

    for (v = 5.0; v < 36.0; v += 10.0)
    {
        for (k = 0; k < 4; k++)
        {
            double want[3];
            prc_vec3 p = eval_blend(blend, angles[k], v);

            expected_point(angles[k], v, tx, ty, tz, want);
            PRC_ASSERT_NEAR(p.x, want[0], 1e-5);
            PRC_ASSERT_NEAR(p.y, want[1], 1e-5);
            PRC_ASSERT_NEAR(p.z, want[2], 1e-5);
        }
    }
}

int
main(void)
{
    prc_crv_line center, origin, tangent;
    prc_surf_blend01 blend;
    double len = sqrt(1.0 + RISE * RISE);

    PRC_TEST_BEGIN("blend01_tangent");

    set_line_interval(&center);
    set_origin_line(&origin);
    memset(&blend, 0, sizeof(blend));
    blend.center_curve.curve_type = PRC_TYPE_CRV_Line;
    blend.center_curve.crv_line = &center;
    blend.origin_curve.curve_type = PRC_TYPE_CRV_Line;
    blend.origin_curve.crv_line = &origin;
    /* tangent_curve stays zero: no tangent curve */

    /* No tangent curve: T is the unit derivative of the CENTRE curve, (1, 0, 0), not that of the origin
       curve, (1, 0, 0.2) / |(1, 0, 0.2)|; T ^ R is not rescaled (it is shorter than |R| here on the
       origin reading, and R is perpendicular to T on this one) */
    check_surface(&blend, 1.0, 0.0, 0.0);

    /* A tangent curve of length v along x: it is unitized, to (1, 0, 0) */
    set_line_interval(&tangent);
    blend.tangent_curve.curve_type = PRC_TYPE_CRV_Line;
    blend.tangent_curve.crv_line = &tangent;
    check_surface(&blend, 1.0, 0.0, 0.0);

    PRC_TEST_END;
}
