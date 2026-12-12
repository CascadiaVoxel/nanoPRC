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

/* PRC_TYPE_TOPO_MultipleVertex (ISO 14739-1): "a vertex whose position is the average of all extremity positions
   of the edges, which end at that vertex". prc_get_ptr_vertex gave PRC_ERROR_INTERNAL for it ("Invalid topo
   identifier"), and every face with such a vertex failed the exact-geometry tessellation. It must give the mean of
   the points, whether the edge names the vertex directly or by an index into the topology references. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_tessellation_exact_geom.h"

int
main(void)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_nano_brep_ref_data refs;
    prc_topo *refs_table[1];
    prc_topo topo;
    prc_topo_multiple_vertex multi;
    prc_vec3 points[3];
    prc_ptr_topology ptr;
    prc_vec3 v;

    PRC_TEST_BEGIN("multiple_vertex");
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&refs, 0, sizeof(refs));
    memset(&topo, 0, sizeof(topo));
    memset(&multi, 0, sizeof(multi));
    memset(&ptr, 0, sizeof(ptr));
    points[0].x = 0.0; points[0].y = 0.0; points[0].z = 3.0;
    points[1].x = 3.0; points[1].y = 6.0; points[1].z = 3.0;
    points[2].x = 6.0; points[2].y = 3.0; points[2].z = 0.0;
    multi.tag = PRC_TYPE_TOPO_MultipleVertex;
    multi.number_of_points = 3;
    multi.points = points;
    topo.tag = PRC_TYPE_TOPO_MultipleVertex;
    topo.topo_multiple_vertex = &multi;

    /* named directly */
    ptr.is_stored = 0;
    ptr.topo = &topo;
    PRC_ASSERT_EQ(prc_get_ptr_vertex(ctx, &refs, &ptr, &v), 0);
    PRC_ASSERT_NEAR(v.x, 3.0, 1e-12);
    PRC_ASSERT_NEAR(v.y, 3.0, 1e-12);
    PRC_ASSERT_NEAR(v.z, 2.0, 1e-12);

    /* named by index (biased by one) */
    refs_table[0] = &topo;
    refs.topo_refs = refs_table;
    refs.number_of_topo_refs = 1;
    ptr.is_stored = 1;
    ptr.topo = NULL;
    ptr.topo_identifier = 1;
    PRC_ASSERT_EQ(prc_get_ptr_vertex(ctx, &refs, &ptr, &v), 0);
    PRC_ASSERT_NEAR(v.x, 3.0, 1e-12);

    /* no points: an error, not a division by zero */
    multi.number_of_points = 0;
    PRC_ASSERT(prc_get_ptr_vertex(ctx, &refs, &ptr, &v) < 0);

    PRC_TEST_END;
}
