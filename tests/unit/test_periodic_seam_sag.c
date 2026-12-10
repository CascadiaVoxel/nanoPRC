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

/* The regular grid of a periodic surface (here a unit circle swept along z: a cylinder) is refined by
   doubling until the surface's midpoint is within the precision of the midpoint of each straight cell
   edge. On a periodic axis the last cell runs from the last vertex round to the start again, and the
   test of that cell must measure the chord to the end of the domain (u = 2*pi), not to its start
   (u = 0). Measured to the start, the "midpoint" of that cell lies half way back across the whole
   circle, the sag is about the radius of the circle at every sample count, and every periodic surface
   refines to its maximum.

   With a precision of 1e-2 on a unit circle, a cell of angle a has sag 1 - cos(a / 2), which first
   passes under 1e-2 at 32 cells (a = 11.25 degrees); the grid must stop there, a long way under the
   maximum of 1024. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_tessellation_exact_geom.h"

#define TWO_PI 6.283185307179586

static prc_vec3
cylinder_eval(prc_context *ctx, void *params, double u, double v)
{
    prc_vec3 p;

    (void)ctx;
    (void)params;
    p.x = cos(u);
    p.y = sin(u);
    p.z = v;
    return p;
}

static void
make_info(prc_surface_sampling_info *info, uint8_t u_periodic, uint8_t v_periodic)
{
    info->u_periodic = u_periodic;
    info->v_periodic = v_periodic;
    info->u_linear = 0;
    info->v_linear = 1;
    info->u_period = TWO_PI;
    info->v_period = 0.0;
    info->start_u = 0.0;
    info->end_u = TWO_PI;
    info->start_v = 0.0;
    info->end_v = 1.0;
    info->max_samples_u = 1024;
    info->max_samples_v = 1024;
    info->precision_u = 1e-2;
    info->precision_v = 1e-2;
    info->num_samples_u = 9;
    info->num_samples_v = 2;
}

int
main(void)
{
    prc_context *ctx;
    prc_surface_sampling_info info;
    prc_regular_grid grid;
    uint32_t cells;

    PRC_TEST_BEGIN("periodic_seam_sag");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    /* The precision in the sampling info is the one that EXACT uses as it stands; FAST and MEDIUM take a
       tolerance relative to the body instead, so the count of cells is for EXACT */
    PRC_ASSERT_EQ(prc_api_set_exact_geom_quality(ctx, PRC_API_QUALITY_EXACT), 0);

    /* A full circle in u: the grid stops once the sag is under the precision, at a few dozen cells */
    make_info(&info, 1, 0);
    memset(&grid, 0, sizeof grid);
    PRC_ASSERT_EQ(prc_build_regular_grid(ctx, cylinder_eval, NULL, &info, 0, &grid), 0);
    PRC_ASSERT_EQ(grid.wrap_u, 1);
    cells = grid.vertex_samples_u;      /* on a wrapping axis, one cell per vertex */
    PRC_ASSERT(cells >= 32);
    PRC_ASSERT(cells <= 72);
    prc_free(ctx, grid.uv);
    prc_free(ctx, grid.verts);

    /* The same circle as an open arc of almost the full turn (not wrapping): the same count, within a
       doubling, so the periodic case is not refined any harder than the plain one */
    make_info(&info, 0, 0);
    info.end_u = TWO_PI * 0.999;
    memset(&grid, 0, sizeof grid);
    PRC_ASSERT_EQ(prc_build_regular_grid(ctx, cylinder_eval, NULL, &info, 0, &grid), 0);
    PRC_ASSERT_EQ(grid.wrap_u, 0);
    PRC_ASSERT(grid.vertex_samples_u >= 32);
    PRC_ASSERT(grid.vertex_samples_u <= 80);
    prc_free(ctx, grid.uv);
    prc_free(ctx, grid.verts);

    prc_release_context(ctx);
    PRC_TEST_END;
}
