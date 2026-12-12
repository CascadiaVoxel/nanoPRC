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

/* The identifiers of curves, surfaces and topological entities are assigned within a topological context
   (ISO 14739-1, References), and a context holds several bodies. A body after the first numbers its own
   entities from where the body before it stopped, and names an entity of an earlier body by that body's
   identifier. nanoPRC kept a table for each body alone, so such a name found nothing: in
   Release-to-Manufacturing_Prendergast (prc-db), a body with 16 entities of its own named surface 77 and
   topology 3192 to 3199, which its first body, of 185 surfaces and 3185 topology entities, and itself
   defined, and the part failed to tessellate with "Invalid surface identifier".

   The test writes a FileStructureExactGeometry of one context with three bodies, each a SingleWireBody:
     body 1: a WireEdge of its own (identifier 1);
     body 2: a WireEdge of its own (identifier 2, though it is the first this body defines);
     body 3: names the WireEdge of body 1 (identifier 1) and defines nothing.
   and checks the table of each body: it holds the entities of the bodies before it and its own. */

#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_parse_common.h"
#include "prc_parse_extra_geometry.h"

/* The start of a SingleWireBody: tag, ContentBody (no base, no bounding box behaviour) */
static void
write_body_start(prc_context *ctx, prc_bit_write_state *w)
{
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, PRC_TYPE_TOPO_SingleWireBody), 0);
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* no BaseTopology */
    PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, 0), 0);    /* bounding_box_behavior */
}

/* A body whose wire is a WireEdge stored here, with its curve named by identifier 1 and not trimmed */
static void
write_body_with_wire_edge(prc_context *ctx, prc_bit_write_state *w)
{
    write_body_start(ctx, w);
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* PtrTopology: the data is stored here */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, PRC_TYPE_TOPO_WireEdge), 0);
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* no BaseTopology */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 1), 0);      /* PtrCurve: a reference ... */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, 1), 0);   /* ... to identifier 1 */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* not trimmed */
}

/* A body whose wire is the topology entity of the given identifier */
static void
write_body_naming(prc_context *ctx, prc_bit_write_state *w, uint32_t identifier)
{
    write_body_start(ctx, w);
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 1), 0);      /* PtrTopology: a reference ... */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, identifier), 0);
}

int
main(void)
{
    prc_context *ctx;
    prc_bit_write_state w;
    prc_bit_state r;
    prc_file_structure_exact_geometry geom;
    prc_topo *bodies;
    prc_topo *edge1, *edge2;

    PRC_TEST_BEGIN("test_context_reference_numbering");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 1), 0);                      /* one topological context */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, PRC_TYPE_TOPO_Context), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);                      /* no attributes */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, 1), 0);                         /* same name */
    PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, &w, 0), 0);                       /* behavior */
    PRC_ASSERT_EQ(prc_bitwrite_double(ctx, &w, 0.0), 0);                    /* granularity */
    PRC_ASSERT_EQ(prc_bitwrite_double(ctx, &w, 0.001), 0);                  /* tolerance */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, 0), 0);                         /* no face thickness */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, 0), 0);                         /* no scale */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 3), 0);                      /* three bodies */
    write_body_with_wire_edge(ctx, &w);
    write_body_with_wire_edge(ctx, &w);
    write_body_naming(ctx, &w, 1);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    memset(&geom, 0, sizeof(geom));
    PRC_ASSERT_EQ(prc_parse_exact_geometry(ctx, &r, &geom), 0);
    PRC_ASSERT_EQ(geom.topo_context_count, 1);
    PRC_ASSERT_EQ(geom.topo_contexts[0].number_of_bodies, 3);
    bodies = geom.topo_contexts[0].bodies;

    PRC_ASSERT_NOT_NULL(bodies[0].brep_ref_data);
    PRC_ASSERT_NOT_NULL(bodies[1].brep_ref_data);
    PRC_ASSERT_NOT_NULL(bodies[2].brep_ref_data);
    edge1 = bodies[0].topo_single_wire_body->wire_body.topo;
    edge2 = bodies[1].topo_single_wire_body->wire_body.topo;
    PRC_ASSERT_NOT_NULL(edge1);
    PRC_ASSERT_NOT_NULL(edge2);
    PRC_ASSERT(edge1 != edge2);

    /* Body 1 holds its own entity; body 2 holds body 1's and its own, as identifier 2; body 3 defines
       nothing and holds the two, so that identifier 1 is body 1's WireEdge */
    PRC_ASSERT_EQ(bodies[0].brep_ref_data->number_of_topo_refs, 1);
    PRC_ASSERT(bodies[0].brep_ref_data->topo_refs[0] == edge1);
    PRC_ASSERT_EQ(bodies[1].brep_ref_data->number_of_topo_refs, 2);
    PRC_ASSERT(bodies[1].brep_ref_data->topo_refs[0] == edge1);
    PRC_ASSERT(bodies[1].brep_ref_data->topo_refs[1] == edge2);
    PRC_ASSERT_EQ(bodies[2].brep_ref_data->number_of_topo_refs, 2);
    PRC_ASSERT(bodies[2].brep_ref_data->topo_refs[0] == edge1);
    PRC_ASSERT(bodies[2].brep_ref_data->topo_refs[1] == edge2);
    PRC_ASSERT_EQ(bodies[2].topo_single_wire_body->wire_body.is_stored, 1);
    PRC_ASSERT_EQ(bodies[2].topo_single_wire_body->wire_body.topo_identifier, 1);

    /* The curves named in the edges are not entities of the context: the tables of curves stay empty */
    PRC_ASSERT_EQ(bodies[1].brep_ref_data->number_of_curve_refs, 0);

    /* The process ends here; the parsed data and the context are not released one by one */
    prc_bitwrite_release(ctx, &w);

    PRC_TEST_END;
}
