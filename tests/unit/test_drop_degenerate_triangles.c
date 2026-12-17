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

/* Removing the triangles of a trimmed face's mesh that have no area (prc_drop_degenerate_triangles): one with two
   corners on one vertex, or with all three on a line, long or short. A triangle that is small but has area is
   kept, and so are the others, in their order: removing one with area would open a gap. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define NV 9
#define NT 6

static void
set_vertex(prc_exact_geom_vertex *v, float x, float y, float z)
{
    memset(v, 0, sizeof *v);
    v->position[0] = x;
    v->position[1] = y;
    v->position[2] = z;
}

int
main(void)
{
    prc_exact_geom_vertex verts[NV];
    uint32_t tris[NT * 3];
    prc_exact_geom_tess_data data;

    PRC_TEST_BEGIN("drop_degenerate_triangles");

    set_vertex(&verts[0], 0.0f, 0.0f, 0.0f);
    set_vertex(&verts[1], 10.0f, 0.0f, 0.0f);
    set_vertex(&verts[2], 10.0f, 10.0f, 0.0f);
    set_vertex(&verts[3], 5.0f, 5.0f, 0.0f);
    set_vertex(&verts[4], 5.0005f, 5.0f, 0.0f);     /* 3, 4, 5 are 5e-4 apart: tiny, with area */
    set_vertex(&verts[5], 5.0f, 5.0004f, 0.0f);
    set_vertex(&verts[6], 5.0f, 5.01f, 0.0f);
    set_vertex(&verts[7], 7.0f, 5.0f, 0.0f);
    set_vertex(&verts[8], 9.0f, 5.0f, 0.0f);        /* 3, 7, 8 are on one line */

    /* 0: a triangle of the face; 1: two corners on one vertex (goes); 2: tiny with area (kept); 3: small with area
       (kept); 4: three corners on a line, long edges (goes); 5: a triangle of the face */
    tris[0] = 0; tris[1] = 1; tris[2] = 2;
    tris[3] = 0; tris[4] = 1; tris[5] = 1;
    tris[6] = 3; tris[7] = 4; tris[8] = 5;
    tris[9] = 3; tris[10] = 4; tris[11] = 6;
    tris[12] = 3; tris[13] = 7; tris[14] = 8;
    tris[15] = 1; tris[16] = 2; tris[17] = 8;

    data.number_of_vertices = NV;
    data.vertices = verts;
    data.number_of_triangles = NT;
    data.triangles = tris;

    /* 1. The two with no area go, and the order of the rest is kept */
    PRC_ASSERT_EQ(prc_drop_degenerate_triangles(&data), 2);
    PRC_ASSERT_EQ(data.number_of_triangles, 4);
    PRC_ASSERT_EQ(tris[0], 0);
    PRC_ASSERT_EQ(tris[1], 1);
    PRC_ASSERT_EQ(tris[2], 2);
    PRC_ASSERT_EQ(tris[3], 3);
    PRC_ASSERT_EQ(tris[4], 4);
    PRC_ASSERT_EQ(tris[5], 5);
    PRC_ASSERT_EQ(tris[6], 3);
    PRC_ASSERT_EQ(tris[7], 4);
    PRC_ASSERT_EQ(tris[8], 6);
    PRC_ASSERT_EQ(tris[9], 1);
    PRC_ASSERT_EQ(tris[10], 2);
    PRC_ASSERT_EQ(tris[11], 8);

    /* 2. Nothing more to remove */
    PRC_ASSERT_EQ(prc_drop_degenerate_triangles(&data), 0);
    PRC_ASSERT_EQ(data.number_of_triangles, 4);

    /* 3. A corner moved a hair off the line is a triangle with area, and stays */
    set_vertex(&verts[8], 9.0f, 5.0001f, 0.0f);
    tris[0] = 3; tris[1] = 7; tris[2] = 8;
    data.number_of_triangles = 1;
    PRC_ASSERT_EQ(prc_drop_degenerate_triangles(&data), 0);
    PRC_ASSERT_EQ(data.number_of_triangles, 1);

    /* 4. A mesh in which every triangle has no area is left as it is, with its count */
    set_vertex(&verts[8], 9.0f, 5.0f, 0.0f);
    tris[0] = 3; tris[1] = 7; tris[2] = 8;
    tris[3] = 0; tris[4] = 1; tris[5] = 1;
    data.number_of_triangles = 2;
    PRC_ASSERT_EQ(prc_drop_degenerate_triangles(&data), 0);
    PRC_ASSERT_EQ(data.number_of_triangles, 2);
    PRC_ASSERT_EQ(tris[0], 3);
    PRC_ASSERT_EQ(tris[3], 0);

    /* 5. No mesh: nothing happens */
    data.number_of_triangles = 0;
    PRC_ASSERT_EQ(prc_drop_degenerate_triangles(&data), 0);
    data.number_of_triangles = 4;
    data.triangles = NULL;
    PRC_ASSERT_EQ(prc_drop_degenerate_triangles(&data), 0);
    PRC_ASSERT_EQ(data.number_of_triangles, 4);

    PRC_TEST_END;
}
