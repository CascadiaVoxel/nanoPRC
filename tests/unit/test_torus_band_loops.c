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

/* A band of a torus is bounded by two circles that each go once round the torus (here round
   the axis, so they wind once in u), one traversed the opposite way to the other. They sit at
   two angles round the tube, here -0.968 radians and 0. The two loops are mapped into uv one by
   one, each with its tube angle reduced on its own, so the lower can land below 0 and the upper
   at 0; the band is then not a stretch of the grid's domain [0, 2 * pi) and no grid point lies
   inside it. prc_map_loops_to_surface must hand back the pair as one stretch: the loop wound the
   positive way (the lower edge of the band) inside [0, 2 * pi), and the other not below it, so
   the band is 0.968 radians wide.

   The second case is a band whose two edges go once round the tube instead (they wind in v), at
   two angles round the axis. A loop that goes the positive way in v has the material on its left
   at smaller u, the reverse of the case above, so it is the upper edge of the band, not the lower.
   With the two swapped the band is the long way round (3 * pi / 2 wide here, where it should be
   pi / 2) and the part is drawn in the wrong place. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define PI 3.14159265358979323846
#define SAMPLES 32

/* A circle round the axis of a torus at tube angle v; going_up traverses it with u increasing */
static void
make_ring(prc_loop_samples *loop, prc_vec3 *pts, double major, double minor, double v, int going_up)
{
    uint32_t i;

    for (i = 0; i <= SAMPLES; i++)
    {
        double f = (double)i / (double)SAMPLES;
        double u = 2.0 * PI * (going_up ? f : 1.0 - f);
        double r = major + minor * cos(v);

        pts[i].x = r * cos(u);
        pts[i].y = r * sin(u);
        pts[i].z = minor * sin(v);
    }
    memset(loop, 0, sizeof *loop);
    loop->num_samples = SAMPLES + 1;
    loop->samples = pts;
}

/* A circle round the tube of a torus at angle u round the axis; going_up traverses it with v increasing */
static void
make_meridian(prc_loop_samples *loop, prc_vec3 *pts, double major, double minor, double u, int going_up)
{
    uint32_t i;

    for (i = 0; i <= SAMPLES; i++)
    {
        double f = (double)i / (double)SAMPLES;
        double v = 2.0 * PI * (going_up ? f : 1.0 - f);
        double r = major + minor * cos(v);

        pts[i].x = r * cos(u);
        pts[i].y = r * sin(u);
        pts[i].z = minor * sin(v);
    }
    memset(loop, 0, sizeof *loop);
    loop->num_samples = SAMPLES + 1;
    loop->samples = pts;
}

int
main(void)
{
    prc_context *ctx;
    prc_surf_torus torus;
    prc_type_surf surface;
    prc_loop_samples loops[2];
    prc_vec3 pts_a[SAMPLES + 1], pts_b[SAMPLES + 1];
    double va, vb;

    PRC_TEST_BEGIN("torus_band_loops");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    memset(&torus, 0, sizeof torus);
    memset(&surface, 0, sizeof surface);
    torus.major_radius = 3.0;
    torus.minor_radius = 1.0;
    torus.exact_geom_transform.is_identity = 1;
    surface.surface_type = PRC_TYPE_SURF_Torus;
    surface.surf_torus = &torus;

    /* Loop 0 is the lower edge of the band (u increasing, wound the positive way), at tube
       angle -0.968; loop 1 the upper edge (u decreasing) at tube angle 0 */
    make_ring(&loops[0], pts_a, 3.0, 1.0, -0.968, 1);
    make_ring(&loops[1], pts_b, 3.0, 1.0, 0.0, 0);

    PRC_ASSERT_EQ(prc_map_loops_to_surface(ctx, NULL, 0, &surface, 2, loops), 0);
    PRC_ASSERT_EQ(loops[0].wind_u, 1);
    PRC_ASSERT_EQ(loops[0].wind_v, 0);
    PRC_ASSERT_EQ(loops[1].wind_u, -1);
    PRC_ASSERT_EQ(loops[1].wind_v, 0);

    va = loops[0].uv_samples[0].y;
    vb = loops[1].uv_samples[0].y;
    PRC_ASSERT(va >= 0.0 && va < 2.0 * PI);
    PRC_ASSERT(vb >= va);
    PRC_ASSERT_NEAR(vb - va, 0.968, 1e-6);

    prc_free(ctx, loops[0].uv_samples);
    prc_free(ctx, loops[1].uv_samples);

    /* Loop 0 goes round the tube the negative way at -0.3 radians round the axis, which on its own
       reduces to 2 * pi - 0.3, loop 1 the positive way at pi / 2 - 0.3. The band between them is
       pi / 2 wide, from loop 0 up to loop 1 */
    make_meridian(&loops[0], pts_a, 3.0, 1.0, -0.3, 0);
    make_meridian(&loops[1], pts_b, 3.0, 1.0, PI / 2.0 - 0.3, 1);

    PRC_ASSERT_EQ(prc_map_loops_to_surface(ctx, NULL, 0, &surface, 2, loops), 0);
    PRC_ASSERT_EQ(loops[0].wind_u, 0);
    PRC_ASSERT_EQ(loops[0].wind_v, -1);
    PRC_ASSERT_EQ(loops[1].wind_u, 0);
    PRC_ASSERT_EQ(loops[1].wind_v, 1);
    PRC_ASSERT(loops[0].side_by_axis != 0);
    PRC_ASSERT(loops[1].side_by_axis != 0);

    va = loops[0].uv_samples[0].x;
    vb = loops[1].uv_samples[0].x;
    PRC_ASSERT(va >= 0.0 && va < 2.0 * PI);
    PRC_ASSERT(vb >= va);
    PRC_ASSERT_NEAR(vb - va, PI / 2.0, 1e-6);

    prc_free(ctx, loops[0].uv_samples);
    prc_free(ctx, loops[1].uv_samples);

    /* The same band with its lower edge at the seam, where the angle comes out a hair below a whole turn
       (here 3e-14 under 2 * pi) and not at 0. The band is pi / 2 wide from there, and the lower edge has to
       be put at the start of the domain, not left at the far end where the band would lie wholly outside
       the grid and no cell would be inside it */
    make_meridian(&loops[0], pts_a, 3.0, 1.0, -3e-14, 0);
    make_meridian(&loops[1], pts_b, 3.0, 1.0, PI / 2.0 - 3e-14, 1);

    PRC_ASSERT_EQ(prc_map_loops_to_surface(ctx, NULL, 0, &surface, 2, loops), 0);
    va = loops[0].uv_samples[0].x;
    vb = loops[1].uv_samples[0].x;
    PRC_ASSERT(va > -1e-9 && va < 1e-9);
    PRC_ASSERT_NEAR(vb - va, PI / 2.0, 1e-6);

    prc_free(ctx, loops[0].uv_samples);
    prc_free(ctx, loops[1].uv_samples);

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
