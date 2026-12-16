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


/* Moving a trim boundary onto a loop that lies off its surface (prc_warp_trim_boundary). A boundary vertex
   the stitch had to move by more than the stitch distance takes the vertices round it with it, by less the
   further they are, and not at all beyond one grid step. When no boundary vertex moved that far, nothing
   moves. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define GRID_N 5

int
main(void)
{
    prc_context *ctx;
    prc_vec2 grid_uv[GRID_N], fringe_uv[1];
    prc_exact_geom_vertex verts[GRID_N + 1];
    float surface_pos[3];
    uint8_t moved[1];
    uint32_t i;

    PRC_TEST_BEGIN("trim_boundary_warp");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    /* Grid vertices at u = 0, 0.5, 1, 1.5, 2 along v = 0, one grid step (0.5 in u) apart, all on z = 0. One
       boundary vertex at u = 1 that was moved up by 0.2 (z) onto its loop. */
    for (i = 0; i < GRID_N; i++)
    {
        grid_uv[i].x = 0.5 * (double)i;
        grid_uv[i].y = 0.0;
        memset(&verts[i], 0, sizeof verts[i]);
        verts[i].position[0] = (float)grid_uv[i].x;
    }
    fringe_uv[0].x = 1.0;
    fringe_uv[0].y = 0.0;
    memset(&verts[GRID_N], 0, sizeof verts[GRID_N]);
    verts[GRID_N].position[0] = 1.0f;
    verts[GRID_N].position[2] = 0.2f;
    surface_pos[0] = 1.0f;
    surface_pos[1] = 0.0f;
    surface_pos[2] = 0.0f;
    moved[0] = 1;

    /* 1. The move is within the stitch distance: nothing else moves */
    prc_warp_trim_boundary(ctx, grid_uv, GRID_N, fringe_uv, 1, verts, surface_pos, moved, 0.5, 0.5, 0.5);
    for (i = 0; i < GRID_N; i++)
        PRC_ASSERT(verts[i].position[2] == 0.0f);

    /* 2. The move is more than the stitch distance: the vertex at the same u moves the whole way, the ones one
       step either side are not moved (the reach is one step), and the boundary vertex is left as it is */
    prc_warp_trim_boundary(ctx, grid_uv, GRID_N, fringe_uv, 1, verts, surface_pos, moved, 0.05, 0.5, 0.5);
    PRC_ASSERT(fabs(verts[2].position[2] - 0.2) < 1e-6);
    PRC_ASSERT(verts[0].position[2] == 0.0f);
    PRC_ASSERT(verts[1].position[2] == 0.0f);
    PRC_ASSERT(verts[3].position[2] == 0.0f);
    PRC_ASSERT(verts[4].position[2] == 0.0f);
    PRC_ASSERT(fabs(verts[GRID_N].position[2] - 0.2) < 1e-6);

    /* 3. A vertex half a step away follows by less than the whole move (a quarter of it: the weight and the
       fade are each one half) and in the same direction; a vertex that is not near stays */
    for (i = 0; i < GRID_N; i++)
    {
        verts[i].position[2] = 0.0f;
        grid_uv[i].x = 1.0 + 0.25 * (double)i;
    }
    prc_warp_trim_boundary(ctx, grid_uv, GRID_N, fringe_uv, 1, verts, surface_pos, moved, 0.05, 0.5, 0.5);
    PRC_ASSERT(fabs(verts[0].position[2] - 0.2) < 1e-6);
    PRC_ASSERT(verts[1].position[2] > 0.0f && verts[1].position[2] < 0.2f);
    PRC_ASSERT(fabs(verts[1].position[2] - 0.2 * 0.25) < 1e-6);
    PRC_ASSERT(verts[2].position[2] == 0.0f);

    /* 4. No boundary vertex marked as moved: nothing happens */
    moved[0] = 0;
    for (i = 0; i < GRID_N; i++)
        verts[i].position[2] = 0.0f;
    prc_warp_trim_boundary(ctx, grid_uv, GRID_N, fringe_uv, 1, verts, surface_pos, moved, 0.05, 0.5, 0.5);
    for (i = 0; i < GRID_N; i++)
        PRC_ASSERT(verts[i].position[2] == 0.0f);

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
