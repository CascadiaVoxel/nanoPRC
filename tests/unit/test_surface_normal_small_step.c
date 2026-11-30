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

/* prc_compute_surface_normal takes the normal from differences a small step apart in u and in v.
   With a step of 1e-4 (a surface's own precision, as used for the vertices along a trim loop)
   the two differences are about 2e-4 long and their cross about 4e-8, under the FLT_EPSILON at
   which a vector is too short to normalise. The normal must still be the surface's, not the +z
   kept for a surface with none there. A surface with no normal at a point still gets +z, and
   orientation 0 still turns the normal round. */

#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define SMALL_STEP 1e-4

/* A wall: the plane x = 0, facing +x. A normal that falls back to +z is a right angle out */
static prc_vec3
wall(prc_context *ctx, void *params, double u, double v)
{
    prc_vec3 p;

    (void)ctx;
    (void)params;
    p.x = 0.0;
    p.y = u;
    p.z = v;
    return p;
}

/* A tilted plane, z = 0.5 x + 0.25 y, facing (-0.5, -0.25, 1): within 30 degrees of +z, so a
   fallback is near the surface's normal, but not near enough */
static prc_vec3
tilted(prc_context *ctx, void *params, double u, double v)
{
    prc_vec3 p;

    (void)ctx;
    (void)params;
    p.x = u;
    p.y = v;
    p.z = 0.5 * u + 0.25 * v;
    return p;
}

/* A surface that does not move in v: it has no normal anywhere */
static prc_vec3
line(prc_context *ctx, void *params, double u, double v)
{
    prc_vec3 p;

    (void)ctx;
    (void)params;
    (void)v;
    p.x = 0.0;
    p.y = u;
    p.z = 0.0;
    return p;
}

/* Within 1e-6: prc_vec_normalize takes the length through a float, so a unit vector is unit to
   about 1e-7. The +z fallback is 0.13 or more away on every surface here */
static int
normal_is(prc_vec3 n, double x, double y, double z)
{
    double len = sqrt(x * x + y * y + z * z);

    return fabs(n.x - x / len) < 1e-6 && fabs(n.y - y / len) < 1e-6 && fabs(n.z - z / len) < 1e-6;
}

int
main(void)
{
    prc_context *ctx;
    prc_surface_sampling_info info;
    prc_vec3 n;

    PRC_TEST_BEGIN("surface_normal_small_step");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);
    memset(&info, 0, sizeof info);

    /* The wall, with the small step and with a large one */
    PRC_ASSERT_EQ(prc_compute_surface_normal(ctx, wall, NULL, 0.3, 0.7, SMALL_STEP, SMALL_STEP,
        -10.0, 10.0, -10.0, 10.0, &info, 1, &n), 0);
    PRC_ASSERT(normal_is(n, 1.0, 0.0, 0.0));
    PRC_ASSERT_EQ(prc_compute_surface_normal(ctx, wall, NULL, 0.3, 0.7, 0.1, 0.1,
        -10.0, 10.0, -10.0, 10.0, &info, 1, &n), 0);
    PRC_ASSERT(normal_is(n, 1.0, 0.0, 0.0));

    /* Orientation 0 turns it round */
    PRC_ASSERT_EQ(prc_compute_surface_normal(ctx, wall, NULL, 0.3, 0.7, SMALL_STEP, SMALL_STEP,
        -10.0, 10.0, -10.0, 10.0, &info, 0, &n), 0);
    PRC_ASSERT(normal_is(n, -1.0, 0.0, 0.0));

    /* The tilted plane, with the small step */
    PRC_ASSERT_EQ(prc_compute_surface_normal(ctx, tilted, NULL, 0.3, 0.7, SMALL_STEP, SMALL_STEP,
        -10.0, 10.0, -10.0, 10.0, &info, 1, &n), 0);
    PRC_ASSERT(normal_is(n, -0.5, -0.25, 1.0));

    /* No normal: the +z fallback, with either step */
    PRC_ASSERT_EQ(prc_compute_surface_normal(ctx, line, NULL, 0.3, 0.7, SMALL_STEP, SMALL_STEP,
        -10.0, 10.0, -10.0, 10.0, &info, 1, &n), 0);
    PRC_ASSERT(normal_is(n, 0.0, 0.0, 1.0));
    PRC_ASSERT_EQ(prc_compute_surface_normal(ctx, line, NULL, 0.3, 0.7, 0.1, 0.1,
        -10.0, 10.0, -10.0, 10.0, &info, 1, &n), 0);
    PRC_ASSERT(normal_is(n, 0.0, 0.0, 1.0));

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
