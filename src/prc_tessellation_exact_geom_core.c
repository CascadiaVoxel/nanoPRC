/* Copyright (C) 2023-2027 CascadiaVoxel LLC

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

/* Segment of exact tessellation work that is the core part of computing
   the surface tessellations */

#include "prc_tessellation_exact_geom.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Infinite_param (Parameter Range Types): the value that stands for infinity in an interval (and its negative for minus infinity) */
#define PRC_INFINITE_PARAM 12345.0


/* One node of the circular doubly-linked-list polygon used for ear clipping.
      uv is a plain surface parameter (u, v), not a screen coordinate */
typedef struct prc_tri_vertex_s
{
    prc_vec2 uv;
    uint32_t next;
    uint32_t prev;
    uint8_t removed;
} prc_tri_vertex;

static double
prc_uv_loop_max_x(const prc_loop_samples *loop)
{
    uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;
    double max_x;
    uint32_t i;

    if (count == 0)
        return 0.0;

    max_x = loop->uv_samples[0].x;
    for (i = 1; i < count; i++)
    {
        if (loop->uv_samples[i].x > max_x)
            max_x = loop->uv_samples[i].x;
    }

    return max_x;
}

static double
prc_uv_loop_max_y(const prc_loop_samples *loop)
{
    uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;
    double max_y;
    uint32_t i;

    if (count == 0)
        return 0.0;

    max_y = loop->uv_samples[0].y;
    for (i = 1; i < count; i++)
    {
        if (loop->uv_samples[i].y > max_y)
            max_y = loop->uv_samples[i].y;
    }

    return max_y;
}

/* Twice the signed area (shoelace formula): positive for CCW, negative for CW */
static double
prc_uv_polygon_signed_area(uint32_t count, const prc_vec2 *pts)
{
    double area = 0.0;
    uint32_t i;

    for (i = 0; i < count; i++)
    {
        uint32_t next = (i + 1 == count) ? 0 : (i + 1);

        area += pts[i].x * pts[next].y - pts[next].x * pts[i].y;
    }

    return area;
}


static int
prc_sample_coedge(prc_context *ctx, prc_nano_brep_ref_data *brep_ref_data,
    prc_coedge_in_loop *topo_coedge, prc_coedge_samples *coedge_samples)
{
    int code;

    /* This function samples a coedge and stores the results in coedge_samples */
    prc_topo *coedge_topo;
    prc_topo *topo;

    /* The coedge is given as the topology that follows in the file, or by a number that stands for one already
       read. A number has no pointer to the topology: it is looked up in the table of the body, as the edge of the
       coedge is below. */
    if (!topo_coedge->next_coedge.is_stored)
    {
        coedge_topo = topo_coedge->next_coedge.topo;
    }
    else
    {
        if (brep_ref_data == NULL ||
            topo_coedge->next_coedge.topo_identifier > brep_ref_data->number_of_topo_refs ||
            topo_coedge->next_coedge.topo_identifier == 0)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid coedge identifier in prc_sample_coedge\n");
            return PRC_ERROR_INTERNAL;
        }
        coedge_topo = brep_ref_data->topo_refs[topo_coedge->next_coedge.topo_identifier - 1];
    }
    if (coedge_topo == NULL || coedge_topo->tag != PRC_TYPE_TOPO_CoEdge)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Error in prc_sample_coedge\n");
        return PRC_ERROR_INTERNAL;
    }

    {
        /* First get the loop that we need */
        if (!coedge_topo->topo_coedge->ptr_topology.is_stored)
        {
            topo = coedge_topo->topo_coedge->ptr_topology.topo;
        }
        else
        {
            if (brep_ref_data == NULL ||
                coedge_topo->topo_coedge->ptr_topology.topo_identifier > brep_ref_data->number_of_topo_refs ||
                coedge_topo->topo_coedge->ptr_topology.topo_identifier == 0)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid topo identifier in prc_sample_coedge\n");
                return PRC_ERROR_INTERNAL;
            }
            /* These are biased I believe */
            topo = brep_ref_data->topo_refs[coedge_topo->topo_coedge->ptr_topology.topo_identifier - 1];
        }
        if (topo == NULL)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "No topology for the coedge in prc_sample_coedge\n");
            return PRC_ERROR_INTERNAL;
        }

        /* PRC_TYPE_TOPO_SingleWireBodyCompress comes when we are dealing with
           compressed bodies and we are trying to use the same code to tessellate
           as we use for the compressed case */
        if (topo->tag == PRC_TYPE_TOPO_Edge ||
            topo->tag == PRC_TYPE_TOPO_SingleWireBodyCompress ||
            topo->tag == PRC_TYPE_TOPO_WireEdge)
        {
            /* Now we finally get to the curve. However, the curve may be
               defined by two vertices */
            prc_topo_coedge *actual_coedge = coedge_topo->topo_coedge;
            prc_exact_geom_wire_data wire_samples = { 0 };

            /* We could have a PRC_TYPE_TOPO_WireEdge or a PRC_TYPE_TOPO_Edge */
            if (topo->tag == PRC_TYPE_TOPO_WireEdge)
            {
                prc_topo_wire_edge *wire_edge = topo->topo_wire_edge;

                code = prc_sample_curve(ctx, &wire_edge->curve, &wire_samples);
                if (code < 0)
                {
                    if (wire_samples.points != NULL)
                    {
                        prc_free(ctx, wire_samples.points);
                    }
                    prc_error(ctx, code, "Error in prc_sample_curve\n");
                    return code;
                }
            }
            else if (topo->tag == PRC_TYPE_TOPO_Edge)
            {
                /* This is a confusing object. Not sure how the start
                   and end vertex are used and there is a curve. For now
                   check the curve. If it is no data use the vertices */
                prc_topo_edge *topo_edge = topo->topo_edge;

                if (topo_edge->wire_edge.ptr_curve.curve_type != PRC_TYPE_CRV_NONE)
                {
                    code = prc_sample_curve(ctx, &topo_edge->wire_edge, &wire_samples);
                    if (code < 0)
                    {
                        if (wire_samples.points != NULL)
                        {
                            prc_free(ctx, wire_samples.points);
                        }
                        prc_error(ctx, code, "Error in prc_sample_curve\n");
                        return code;
                    }
                }
                else
                {
                    prc_vec3 vertex1, vertex2;
                    code = prc_get_ptr_vertex(ctx, brep_ref_data,
                        &topo_edge->start_vertex, &vertex1);
                    if (code < 0)
                    {
                        prc_error(ctx, code, "Error in prc_get_ptr_vertex\n");
                        return code;
                    }

                    code = prc_get_ptr_vertex(ctx, brep_ref_data,
                        &topo_edge->end_vertex, &vertex2);
                    if (code < 0)
                    {
                        prc_error(ctx, code, "Error in prc_get_ptr_vertex\n");
                        return code;
                    }

                    /* If vertex1 == vertex2, we only need one point.  This
                       happens if we are clipping at a cone apex for example */
                    if (vertex1.x == vertex2.x && vertex1.y == vertex2.y &&
                        vertex1.z == vertex2.z)
                    {
                        wire_samples.number_of_points = 1;
                    }
                    else
                    {
                        wire_samples.number_of_points = 2;
                    }

                    wire_samples.points = (prc_vec3 *)prc_calloc(ctx,
                        wire_samples.number_of_points, sizeof(prc_vec3));
                    if (wire_samples.points == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Error in prc_sample_coedge\n");
                        return PRC_ERROR_MEMORY;
                    }
                    wire_samples.points[0] = vertex1;
                    if (wire_samples.number_of_points > 1)
                    {
                        wire_samples.points[1] = vertex2;
                    }
                }
            }
            else if (topo->tag == PRC_TYPE_TOPO_SingleWireBodyCompress)
            {
                /* This is a special case where we have an iso or ana surface */
                prc_compressed_curve *trim_curve;

                code = prc_get_compressed_curve(ctx,
                    &topo->topo_single_wire_compress->ref_or_compressed_curve,
                    &trim_curve, topo->topo_single_wire_compress->ref_data);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed to get trim curve by id in prc_get_compressed_curve\n");
                    return code;
                }

                /* This is the case where we are coming from the compressed surface */
                code = prc_sample_compressed_curve(ctx, NULL, trim_curve, 0,
                    &wire_samples, topo->topo_single_wire_compress->ref_data);
                if (code < 0)
                {
                    if (wire_samples.points != NULL)
                    {
                        prc_free(ctx, wire_samples.points);
                    }
                    prc_error(ctx, code, "Error in prc_sample_curve\n");
                    return code;
                }
#if PRC_DEBUG_TESSELLATION_TRACE
                /* Print the curve samples for debug */
                fprintf(stderr, "prc_sample_coedge: num_samples=%u\n", wire_samples.number_of_points);
                for (uint32_t i = 0; i < wire_samples.number_of_points; i++)
                {
                        prc_vec3 p = wire_samples.points[i];
                        fprintf(stderr, "prc_sample_coedge: point[%u] = (%f, %f, %f)\n", i, p.x, p.y, p.z);
                }
#endif
            }
            else
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "Error in prc_sample_coedge\n");
                return PRC_ERROR_INTERNAL;
            }

            /* The callers take the first and the last sample of a coedge, so there must be one */
            if (wire_samples.number_of_points == 0 || wire_samples.points == NULL)
            {
                if (wire_samples.points != NULL)
                    prc_free(ctx, wire_samples.points);
                prc_error(ctx, PRC_ERROR_INTERNAL, "A coedge gave no samples in prc_sample_coedge\n");
                return PRC_ERROR_INTERNAL;
            }

            /* coedge_orientation == 0 means this coedge is traversed opposite
               to its underlying edge curve's own direction; prc_sample_curve
               always samples in the curve's native direction, so reverse here
               to match the loop's actual boundary traversal (confirmed by a
               real file: without this, consecutive coedges' samples don't
               connect end-to-start, producing bogus discontinuities) */
            if (!actual_coedge->coedge_orientation && wire_samples.number_of_points > 1)
            {
                uint32_t lo = 0, hi = wire_samples.number_of_points - 1;

                while (lo < hi)
                {
                    prc_vec3 tmp = wire_samples.points[lo];

                    wire_samples.points[lo] = wire_samples.points[hi];
                    wire_samples.points[hi] = tmp;
                    lo++;
                    hi--;
                }
            }

            /* Transfer the samples to the coedge structure */
            coedge_samples->num_samples = wire_samples.number_of_points;
            coedge_samples->samples = wire_samples.points;
        }
        else
        {
            /* A coedge whose edge is some other kind of topology has no curve to sample, and gives no samples,
               which every caller takes the first of. */
            prc_error(ctx, PRC_ERROR_INTERNAL, "The topology of a coedge is not an edge in prc_sample_coedge\n");
            return PRC_ERROR_INTERNAL;
        }
    }
    return 0;
}

/* Whether the coedges of a loop meet end to start, within tol: each coedge but the last starts
   where the one before it ended, and the last ends where the first started. (The last coedge's own
   start is not compared with the one before it. A loop of one coedge always chains.) */
int
prc_loop_coedges_chain(const prc_coedge_samples *coedge_samples, uint32_t num_coedges, double tol)
{
    prc_vec3 first_prev, last_prev;
    uint32_t k;

    if (num_coedges == 0 || coedge_samples[0].num_samples == 0)
        return 1;
    first_prev = coedge_samples[0].samples[0];
    last_prev = coedge_samples[0].samples[coedge_samples[0].num_samples - 1];
    for (k = 1; k < num_coedges; k++)
    {
        prc_vec3 first = coedge_samples[k].samples[0];
        prc_vec3 last = coedge_samples[k].samples[coedge_samples[k].num_samples - 1];

        if (k < num_coedges - 1)
        {
            if (prc_vec_dist_between_two_points(first, last_prev) > tol)
                return 0;
            last_prev = last;
        }
        else if (prc_vec_dist_between_two_points(first_prev, last) > tol)
        {
            return 0;
        }
    }
    return 1;
}

static int
prc_sample_loop(prc_context *ctx, prc_nano_brep_ref_data *brep_ref_data,
    prc_topo_face *topo_face, prc_ptr_topology *loop,
    prc_loop_samples *loop_samples, uint8_t *loop_degenerate)
{
    /* Loops are made up of several co-edges which should be curves.
       Here we make our way through a sampling approximation of the loop */
    prc_topo_loop *topo_loop;
    uint32_t num_coedges;
    uint32_t k, j;
    int code;
    prc_coedge_samples *coedge_samples;
    uint32_t total_samples = 0;

    /* First get the loop that we need. What the file points at has to be a loop: the tag says so. */
    if (!loop->is_stored)
    {
        if (loop->topo == NULL || loop->topo->tag != PRC_TYPE_TOPO_Loop)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Loop is not a loop in prc_sample_loop\n");
            return PRC_ERROR_INTERNAL;
        }
        topo_loop = loop->topo->topo_loop;
    }
    else
    {
        prc_topo *stored;

        if (loop->topo_identifier > brep_ref_data->number_of_topo_refs ||
            loop->topo_identifier == 0)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid loop identifier in prc_sample_loop\n");
            return PRC_ERROR_INTERNAL;
        }
        /* These are biased I believe */
        stored = brep_ref_data->topo_refs[loop->topo_identifier - 1];
        if (stored == NULL || stored->tag != PRC_TYPE_TOPO_Loop)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Stored loop is not a loop in prc_sample_loop\n");
            return PRC_ERROR_INTERNAL;
        }
        topo_loop = stored->topo_loop;
    }
    if (topo_loop == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Loop has no data in prc_sample_loop\n");
        return PRC_ERROR_INTERNAL;
    }

    num_coedges = topo_loop->number_of_coedges;
    coedge_samples = (prc_coedge_samples *)prc_calloc(ctx, num_coedges, sizeof(prc_coedge_samples));
    if (coedge_samples == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_sample_loop\n");
        return PRC_ERROR_MEMORY;
    }

    /* We have to sample each of the coedges and concatenate them together. */
    for (k = 0; k < num_coedges; k++)
    {
        /* This method does fix the direction/orientation of the coedge */
        code = prc_sample_coedge(ctx, brep_ref_data, &topo_loop->coedge[k], &coedge_samples[k]);
        if (code < 0)
        {
            /* Clean up any coedges that did work */
            for (j = 0; j <= k; j++)
            {
                if (coedge_samples[j].samples != NULL)
                {
                    prc_free(ctx, coedge_samples[j].samples);
                }
            }
            prc_free(ctx, coedge_samples);
            prc_error(ctx, code, "Failed in prc_sample_coedge\n");
            return code;
        }
        total_samples += coedge_samples[k].num_samples;
    }

    /* Check that we don't have a degenerate loop. The edges of a loop of a compressed brep meet to within the
       brep's tolerance, which can be far above the fixed default: such a loop would otherwise be called degenerate,
       and a face whose loops were all called so would be drawn over its whole surface */
    if (!prc_loop_coedges_chain(coedge_samples, num_coedges,
            (topo_face->is_synthetic && topo_face->loop_chain_tolerance > LOOP_DEGENERACY_TEST) ?
                topo_face->loop_chain_tolerance : LOOP_DEGENERACY_TEST))
    {
        *loop_degenerate = 1;
    }

#if PRC_DEBUG_EARCLIP
    fprintf(stderr, "prc_sample_loop: num_coedges=%u\n", num_coedges);
    for (k = 0; k < num_coedges; k++)
    {
        prc_vec3 first = coedge_samples[k].samples[0];
        prc_vec3 last = coedge_samples[k].samples[coedge_samples[k].num_samples - 1];

        fprintf(stderr, "  coedge[%u]: num_samples=%u first=(%.9f,%.9f,%.9f) last=(%.9f,%.9f,%.9f)\n",
            k, coedge_samples[k].num_samples,
            first.x, first.y, first.z, last.x, last.y, last.z);
    }
#endif

    /* Now we have to combine the coedges into one loop */
    /* Each coedge begins with the end point of the previous coedge so
       we want to drop any of those points as we make our way around the loop.
       This includes the last point of the last coedge being the first point
       of the first coedge. We will maintain that point. */
       /* Each coedge has one redundant point. */

   /* A degenerate loop's edges do not chain, so an edge's end is not the
       next edge's start and dropping it would lose a corner: in a loop
       whose references read 0, 0, 0, 3 every edge starts at the same vertex
       and the others exist only as ends. Keep every sample of such a loop,
       ends included; it is never traced as an outline, only used for the
       points it references (prc_hull_loop_of_degenerate_plane). */
    if (*loop_degenerate)
    {
        uint32_t pos = 0;

        loop_samples->num_samples = total_samples;
        loop_samples->samples = (prc_vec3 *)prc_calloc(ctx, total_samples, sizeof(prc_vec3));
        if (loop_samples->samples != NULL)
        {
            for (j = 0; j < num_coedges; j++)
            {
                memcpy(&loop_samples->samples[pos], coedge_samples[j].samples,
                    sizeof(prc_vec3) * coedge_samples[j].num_samples);
                pos += coedge_samples[j].num_samples;
            }
        }
    }
    else
    {
        loop_samples->num_samples = total_samples - num_coedges + 1;
        loop_samples->samples = (prc_vec3 *)prc_calloc(ctx, loop_samples->num_samples, sizeof(prc_vec3));
    }
    /* A failed allocation is an error: the count was set before the array was made, and success with a count
       and no array gives the callers a loop to read that is not there */
    if (loop_samples->samples == NULL)
    {
        loop_samples->num_samples = 0;
        for (j = 0; j < num_coedges; j++)
        {
            if (coedge_samples[j].samples != NULL)
            {
                prc_free(ctx, coedge_samples[j].samples);
            }
        }
        prc_free(ctx, coedge_samples);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation of the loop samples in prc_sample_loop\n");
        return PRC_ERROR_MEMORY;
    }
    if (!*loop_degenerate)
    {
        uint32_t pos = 0;
        for (j = 0; j < num_coedges; j++)
        {
            /* Parens matter: this drops exactly the coedge's last (redundant)
               point, not one byte of it */
            memcpy(&loop_samples->samples[pos], coedge_samples[j].samples, sizeof(prc_vec3) * (coedge_samples[j].num_samples - 1));
            pos += (coedge_samples[j].num_samples - 1);
        }
        /* Duplicate the first point to complete the loop */
        loop_samples->samples[pos] = coedge_samples[0].samples[0];

        /* topo_loop->loop_orientation (Table 186) says this whole loop needs
           to be walked in the opposite overall direction to match its
           surface's orientation convention -- e.g. two of a cylinder's rim
           loops commonly need opposite net winding so
           prc_point_inside_trimmed_region's wind-sign AND test produces the
           band between them rather than rejecting it outright. Reverse the
           complete, already-concatenated sample array (a closed loop's
           first and last points are equal, so this preserves that
           invariant) rather than touching any individual coedge, since the
           coedges above are already correctly stitched to each other and
           only the loop's net direction is in question here.
           0 == needs flipping is a working assumption (the field is
           spec-documented only as a bare boolean, no stated polarity)
           matching the sibling coedge_orientation field's own "1 is
           correct, 0 is reversed" convention (see prc_sample_coedge);
           invert this condition if a loop comes out winding backwards
           against real files */
        if (!topo_loop->loop_orientation)
        {
            uint32_t lo = 0, hi = loop_samples->num_samples - 1;

            while (lo < hi)
            {
                prc_vec3 temp = loop_samples->samples[lo];

                loop_samples->samples[lo] = loop_samples->samples[hi];
                loop_samples->samples[hi] = temp;
                lo++;
                hi--;
            }
        }

        /* A loop trimmed down to a single point (e.g. a cone's apex) samples
           as every point coinciding with the first -- flag it so later
           stages can skip the angular uv mapping and hole/ear-clip bridging
           that only make sense for a loop enclosing real area */
        {
            uint32_t s;
            prc_vec3 first = loop_samples->samples[0];
            uint8_t all_coincide = 1;

            for (s = 1; s < loop_samples->num_samples; s++)
            {
                if (prc_vec_dist_between_two_points(first, loop_samples->samples[s]) > VERTEX_COINCIDENCE_TOLERANCE)
                {
                    all_coincide = 0;
                    break;
                }
            }
            loop_samples->is_point_loop = all_coincide;
        }
    }

    /* Free up the coedge samples */
    for (j = 0; j < num_coedges; j++)
    {
        if (coedge_samples[j].samples != NULL)
        {
            prc_free(ctx, coedge_samples[j].samples);
        }
    }
    prc_free(ctx, coedge_samples);

    return 0;
}

/* Stores count points (dropping any closing duplicate is the caller's job)
   into a circular ring starting at slot base, forcing the winding direction
   given by reverse */
static void
prc_tri_build_ring(prc_tri_vertex *verts, uint32_t base, uint32_t count,
    const prc_vec2 *pts, int reverse)
{
    uint32_t i;

    for (i = 0; i < count; i++)
    {
        uint32_t idx = base + i;

        verts[idx].uv = reverse ? pts[count - 1 - i] : pts[i];
        verts[idx].next = base + ((i + 1) % count);
        verts[idx].prev = base + ((i + count - 1) % count);
        verts[idx].removed = 0;
    }
}

static double
prc_tri_cross(prc_vec2 o, prc_vec2 a, prc_vec2 b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

static int
prc_tri_point_in_triangle(prc_vec2 p, prc_vec2 a, prc_vec2 b, prc_vec2 c)
{
    double d1 = (p.x - b.x) * (a.y - b.y) - (a.x - b.x) * (p.y - b.y);
    double d2 = (p.x - c.x) * (b.y - c.y) - (b.x - c.x) * (p.y - c.y);
    double d3 = (p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y);
    int has_neg = (d1 < 0.0) || (d2 < 0.0) || (d3 < 0.0);
    int has_pos = (d1 > 0.0) || (d2 > 0.0) || (d3 > 0.0);

    return !(has_neg && has_pos);
}

/* idx is an ear of a CCW ring if it turns convex and no other remaining
   vertex of the ring falls inside the candidate triangle */
static int
prc_tri_is_ear(const prc_tri_vertex *verts, uint32_t idx)
{
    uint32_t prev = verts[idx].prev;
    uint32_t next = verts[idx].next;
    prc_vec2 a = verts[prev].uv;
    prc_vec2 b = verts[idx].uv;
    prc_vec2 c = verts[next].uv;
    uint32_t k;

    if (prc_tri_cross(a, b, c) <= 0.0)
        return 0;

    for (k = verts[next].next; k != prev; k = verts[k].next)
    {
        prc_vec2 p = verts[k].uv;

        /* A bridged hole duplicates its entry/exit vertices elsewhere in the
           ring (see prc_tri_eliminate_hole); finding that duplicate here just
           means it coincides with one of this triangle's own corners (within
           floating-point projection precision), which is not a real obstruction */
        if ((fabs(p.x - a.x) < 1e-9 && fabs(p.y - a.y) < 1e-9) ||
            (fabs(p.x - b.x) < 1e-9 && fabs(p.y - b.y) < 1e-9) ||
            (fabs(p.x - c.x) < 1e-9 && fabs(p.y - c.y) < 1e-9))
            continue;

        if (prc_tri_point_in_triangle(p, a, b, c))
            return 0;
    }

    return 1;
}

/* Define PRC_DEBUG_EARCLIP to dump the ring state (each vertex's uv, whether
   it is reflex, and whichever other vertex is blocking it as an ear) when
   ear clipping cannot make progress */
#if PRC_DEBUG_EARCLIP
static void
prc_tri_debug_dump_ring(prc_context *ctx, const prc_tri_vertex *verts, uint32_t head, uint32_t ring_count)
{
    uint32_t cur = head;
    uint32_t i;

    (void)ctx;
    fprintf(stderr, "prc_tri_earclip: ring_count=%u\n", ring_count);
    for (i = 0; i < ring_count; i++)
    {
        uint32_t prev = verts[cur].prev;
        uint32_t next = verts[cur].next;
        double cross = prc_tri_cross(verts[prev].uv, verts[cur].uv, verts[next].uv);
        uint32_t blocker = (uint32_t)-1;
        uint32_t k;

        if (cross > 0.0)
        {
            prc_vec2 a = verts[prev].uv;
            prc_vec2 b = verts[cur].uv;
            prc_vec2 c = verts[next].uv;

            for (k = verts[next].next; k != prev; k = verts[k].next)
            {
                prc_vec2 p = verts[k].uv;

                if ((fabs(p.x - a.x) < 1e-9 && fabs(p.y - a.y) < 1e-9) ||
                    (fabs(p.x - b.x) < 1e-9 && fabs(p.y - b.y) < 1e-9) ||
                    (fabs(p.x - c.x) < 1e-9 && fabs(p.y - c.y) < 1e-9))
                    continue;

                if (prc_tri_point_in_triangle(p, a, b, c))
                {
                    blocker = k;
                    break;
                }
            }
        }

        fprintf(stderr, "  [%u] uv=(%.9f,%.9f) prev=%u next=%u cross=%.9g %s\n",
            cur, verts[cur].uv.x, verts[cur].uv.y, prev, next, cross,
            (cross <= 0.0) ? "REFLEX" : (blocker != (uint32_t)-1) ? "BLOCKED" : "EAR");

        if (cross > 0.0 && blocker != (uint32_t)-1)
        {
            fprintf(stderr, "      blocked by [%u] uv=(%.9f,%.9f)\n",
                blocker, verts[blocker].uv.x, verts[blocker].uv.y);
        }

        cur = next;
    }
}
#endif /* PRC_DEBUG_EARCLIP */

/* The signed area (times 2, counter-clockwise positive) of the ring of `count` vertices
   from head, and the square of its larger extent */
static void
prc_tri_ring_stats(const prc_tri_vertex *verts, uint32_t head, uint32_t count, double *area2_out, double *ext2_out)
{
    uint32_t cur = head;
    uint32_t i;
    double area2 = 0.0;
    double x0 = verts[head].uv.x, x1 = x0, y0 = verts[head].uv.y, y1 = y0;
    double ext;

    for (i = 0; i < count; i++)
    {
        prc_vec2 a = verts[cur].uv;
        prc_vec2 b = verts[verts[cur].next].uv;

        area2 += a.x * b.y - b.x * a.y;
        if (a.x < x0) x0 = a.x;
        if (a.x > x1) x1 = a.x;
        if (a.y < y0) y0 = a.y;
        if (a.y > y1) y1 = a.y;
        cur = verts[cur].next;
    }
    ext = (x1 - x0) > (y1 - y0) ? (x1 - x0) : (y1 - y0);
    *area2_out = area2;
    *ext2_out = ext * ext;
}

/* Standard ear-clipping triangulation of the ring starting at head, which
   must be CCW (prc_tri_eliminate_hole guarantees this even with holes
   bridged in). Allocates and returns the triangle index array */
static int
prc_tri_earclip(prc_context *ctx, prc_tri_vertex *verts, uint32_t head,
    uint32_t ring_count, uint32_t **triangles_out, uint32_t *num_triangles_out)
{
    uint32_t remaining = ring_count;
    uint32_t *triangles;
    uint32_t tri_index = 0;
    uint32_t cur = head;
    int clipped_to_nothing = 0;

    if (ring_count < 3)
    {
        *triangles_out = NULL;
        *num_triangles_out = 0;
        return 0;
    }

    triangles = (uint32_t *)prc_calloc(ctx, (ring_count - 2) * 3, sizeof(uint32_t));
    if (triangles == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate triangles in prc_tri_earclip\n");
        return PRC_ERROR_MEMORY;
    }

    while (remaining > 3)
    {
        /* Scan every remaining vertex for a valid ear and take whichever
           produces the "roundest" triangle (smallest longest-edge length),
           rather than just the first one found by a linear scan: a long run
           of exactly-collinear boundary samples (e.g. many points along one
           straight edge of a trimmed loop, or a curve's own dense sampling)
           otherwise lets ear clipping degenerate into one long fan from a
           single vertex -- harmless on a flat plane, but a bad
           approximation on a curved surface, and even on a thin fringe
           strip it still shows up as visible "spoke" triangles */
        uint32_t best = (uint32_t)-1;
        double best_score = 0.0;
        uint32_t start = cur;
        uint32_t scan = cur;

        do
        {
            if (prc_tri_is_ear(verts, scan))
            {
                uint32_t prev = verts[scan].prev;
                uint32_t next = verts[scan].next;
                prc_vec2 a = verts[prev].uv, b = verts[scan].uv, c = verts[next].uv;
                double e0 = (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
                double e1 = (b.x - c.x) * (b.x - c.x) + (b.y - c.y) * (b.y - c.y);
                double e2 = (c.x - a.x) * (c.x - a.x) + (c.y - a.y) * (c.y - a.y);
                double score = e0 > e1 ? e0 : e1;

                score = score > e2 ? score : e2;

                if (best == (uint32_t)-1 || score < best_score)
                {
                    best = scan;
                    best_score = score;
                }
            }
            scan = verts[scan].next;
        } while (scan != start);

        if (best == (uint32_t)-1)
        {
#if PRC_DEBUG_EARCLIP
            prc_tri_debug_dump_ring(ctx, verts, cur, remaining);
#endif
            /* The clipping can leave a few vertices that hold no area (repeated or
               collinear boundary samples, or a sliver wound the wrong way). When what
               is left encloses no positive area, all of the polygon is already
               triangulated and the rest is dropped */
            double area2, ext2;
            uint32_t drop = (uint32_t)-1;
            uint32_t scan2 = cur;
            uint32_t n2;

            prc_tri_ring_stats(verts, cur, remaining, &area2, &ext2);
            if (area2 <= 1e-9 * ext2)
            {
                clipped_to_nothing = 1;
                break;
            }

            /* Otherwise a vertex that lies on the line through its neighbours (a
               repeated sample, or a point on a straight run) has no corner to cut and
               can block its neighbours' ears; drop one without a triangle and go on */
            for (n2 = 0; n2 < remaining; n2++)
            {
                double cr = prc_tri_cross(verts[verts[scan2].prev].uv, verts[scan2].uv, verts[verts[scan2].next].uv);

                if (fabs(cr) <= 1e-12 * ext2)
                {
                    drop = scan2;
                    break;
                }
                scan2 = verts[scan2].next;
            }
            if (drop != (uint32_t)-1)
            {
                uint32_t pv = verts[drop].prev;
                uint32_t nx = verts[drop].next;

                verts[pv].next = nx;
                verts[nx].prev = pv;
                verts[drop].removed = 1;
                remaining--;
                cur = nx;
                continue;
            }

            /* Otherwise no ear anywhere in a full pass means the ring is degenerate
               or self-intersecting */
            prc_free(ctx, triangles);
            prc_error(ctx, PRC_ERROR_INTERNAL, "Failed to triangulate planar loop boundary\n");
            return PRC_ERROR_INTERNAL;
        }

        {
            uint32_t prev = verts[best].prev;
            uint32_t next = verts[best].next;

            triangles[tri_index++] = prev;
            triangles[tri_index++] = best;
            triangles[tri_index++] = next;

            verts[prev].next = next;
            verts[next].prev = prev;
            verts[best].removed = 1;
            remaining--;
            cur = next;
        }
    }

    if (!clipped_to_nothing)
    {
        triangles[tri_index++] = verts[cur].prev;
        triangles[tri_index++] = cur;
        triangles[tri_index++] = verts[cur].next;
    }

    *triangles_out = triangles;
    *num_triangles_out = tri_index / 3;

    return 0;
}

/* Whether the direction from ring vertex a toward point b starts inside the
   polygon, that is, lies within the corner the ring makes at a (the ring runs
   CCW, so the inside is on the left of prev -> a -> next) */
static int
prc_tri_locally_inside(const prc_tri_vertex *verts, uint32_t a, prc_vec2 b)
{
    prc_vec2 p = verts[verts[a].prev].uv;
    prc_vec2 v = verts[a].uv;
    prc_vec2 n = verts[verts[a].next].uv;

    if (prc_tri_cross(p, v, n) > 0.0)
        return prc_tri_cross(v, n, b) >= 0.0 && prc_tri_cross(p, v, b) >= 0.0;

    return prc_tri_cross(v, n, b) >= 0.0 || prc_tri_cross(p, v, b) >= 0.0;
}

/* Finds the outer-ring vertex mutually visible with hole_start's uv, so a
   hole can be bridged into the outer ring without crossing it. Classic
   hole-elimination technique: cast a rightward ray from hole_start, take
   the rightmost endpoint of the outer edge it crosses first, then fall back
   to whichever reflex vertex inside that candidate triangle is most aligned
   with the ray, since that one is guaranteed visible */
static int
prc_tri_find_hole_bridge(const prc_tri_vertex *verts, uint32_t outer_head,
    uint32_t hole_start, uint32_t *bridge_out)
{
    prc_vec2 h = verts[hole_start].uv;
    double best_x = 0.0;
    uint8_t have_bridge = 0;
    uint32_t bridge = outer_head;
    uint32_t cur = outer_head;
    prc_vec2 intersect;

    do
    {
        uint32_t nxt = verts[cur].next;
        prc_vec2 a = verts[cur].uv;
        prc_vec2 b = verts[nxt].uv;

        if ((a.y > h.y) != (b.y > h.y))
        {
            double x = a.x + (h.y - a.y) * (b.x - a.x) / (b.y - a.y);

            if (x >= h.x && (!have_bridge || x < best_x))
            {
                best_x = x;
                bridge = (a.x > b.x) ? cur : nxt;
                have_bridge = 1;
            }
        }
        else if (b.y == h.y && b.x >= h.x)
        {
            /* Ray hits vertex nxt directly at its exact y-coordinate: if the
               edge entering nxt (cur->nxt) or leaving nxt (nxt->nxt2) extends
               below h.y, the ray cannot pass through nxt without crossing it */
            uint32_t nxt2 = verts[nxt].next;
            prc_vec2 c = verts[nxt2].uv;

            if (a.y < h.y || c.y < h.y)
            {
                if (!have_bridge || b.x < best_x)
                {
                    best_x = b.x;
                    bridge = nxt;
                    have_bridge = 1;
                }
            }
        }

        cur = nxt;
    } while (cur != outer_head);

    if (!have_bridge)
        return -1;

    intersect.x = best_x;
    intersect.y = h.y;

    {
        prc_vec2 m_point = verts[bridge].uv;
        uint32_t best_vertex = bridge;
        double best_angle = atan2(fabs(m_point.y - h.y), fabs(m_point.x - h.x));

        cur = outer_head;
        do
        {
            prc_vec2 p = verts[cur].uv;

            if (p.x >= h.x && prc_tri_point_in_triangle(p, h, intersect, m_point))
            {
                double angle = atan2(fabs(p.y - h.y), fabs(p.x - h.x));

                if (angle < best_angle)
                {
                    best_angle = angle;
                    best_vertex = cur;
                }
            }

            cur = verts[cur].next;
        } while (cur != outer_head);

        bridge = best_vertex;
    }

    /* Once holes are bridged in, the ring can pass through the same point more
       than once (each bridge duplicates its outer vertex). Only the copy whose
       corner opens toward the hole gives a slit that crosses nothing, so when
       the chosen copy does not, take the one that does */
    if (!prc_tri_locally_inside(verts, bridge, h))
    {
        prc_vec2 m_point = verts[bridge].uv;

        cur = outer_head;
        do
        {
            if (cur != bridge && verts[cur].uv.x == m_point.x && verts[cur].uv.y == m_point.y &&
                prc_tri_locally_inside(verts, cur, h))
            {
                bridge = cur;
                break;
            }
            cur = verts[cur].next;
        } while (cur != outer_head);
    }

    *bridge_out = bridge;

    return 0;
}

/* Splices a hole ring (hole_head, hole_count vertices, CW) into the outer
   ring by duplicating the bridge vertex and the hole's own entry vertex,
   producing a single simple (if zero-width-slit) CCW ring */
static int
prc_tri_eliminate_hole(prc_context *ctx, prc_tri_vertex *verts, uint32_t *next_free_slot,
    uint32_t outer_head, uint32_t hole_head, uint32_t hole_count)
{
    uint32_t hole_start = hole_head;
    uint32_t cur = verts[hole_head].next;
    uint32_t k;
    uint32_t bridge;
    uint32_t h_dup, m_dup;
    uint32_t hole_last;
    uint32_t old_after_bridge;
    int code;

    /* The rightmost (and topmost on ties) hole vertex is the bridge entry point */
    for (k = 1; k < hole_count; k++)
    {
        if (verts[cur].uv.x > verts[hole_start].uv.x + 1e-9 ||
            (fabs(verts[cur].uv.x - verts[hole_start].uv.x) <= 1e-9 &&
                verts[cur].uv.y > verts[hole_start].uv.y))
        {
            hole_start = cur;
        }
        cur = verts[cur].next;
    }

    code = prc_tri_find_hole_bridge(verts, outer_head, hole_start, &bridge);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "No visible bridge to outer loop in prc_tri_eliminate_hole\n");
        return PRC_ERROR_INTERNAL;
    }

    h_dup = (*next_free_slot)++;
    m_dup = (*next_free_slot)++;
    verts[h_dup].uv = verts[hole_start].uv;
    verts[m_dup].uv = verts[bridge].uv;
    verts[h_dup].removed = 0;
    verts[m_dup].removed = 0;

    old_after_bridge = verts[bridge].next;
    hole_last = verts[hole_start].prev;

    verts[bridge].next = hole_start;
    verts[hole_start].prev = bridge;

    verts[hole_last].next = h_dup;
    verts[h_dup].prev = hole_last;
    verts[h_dup].next = m_dup;
    verts[m_dup].prev = h_dup;

    verts[m_dup].next = old_after_bridge;
    verts[old_after_bridge].prev = m_dup;

    return 0;
}

/* Builds one ear-clippable ring from the outer loop with every hole loop
   bridged in, triangulates it, and hands back the (u, v) vertex positions
   the triangle indices refer to. Caller owns and must free *verts_out and
   *triangles_out */
static int
prc_triangulate_planar_loops_once(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    prc_vec2 **verts_out, uint32_t *num_verts_out,
    uint32_t **triangles_out, uint32_t *num_triangles_out)
{
    uint32_t outer_index = num_loops;
    uint32_t outer_count = 0;
    uint32_t total_capacity = 0;
    uint32_t num_holes = 0;
    uint32_t k;
    prc_tri_vertex *verts;
    uint32_t next_free;
    uint32_t outer_head;
    uint32_t *hole_order = NULL;
    int code;

    for (k = 0; k < num_loops; k++)
    {
        uint32_t count = (loop_samples[k].num_samples > 0) ? (loop_samples[k].num_samples - 1) : 0;

        total_capacity += count;
        if (loop_samples[k].is_outer_loop)
        {
            outer_index = k;
            outer_count = count;
        }
        else
        {
            num_holes++;
        }
    }

    if (outer_index == num_loops || outer_count < 3)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "No usable outer loop in prc_triangulate_planar_loops\n");
        return PRC_ERROR_INTERNAL;
    }

    total_capacity += num_holes * 2;   /* two duplicate vertices per bridged hole */

    verts = (prc_tri_vertex *)prc_calloc(ctx, total_capacity, sizeof(prc_tri_vertex));
    if (verts == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate loop vertices in prc_triangulate_planar_loops\n");
        return PRC_ERROR_MEMORY;
    }

    prc_tri_build_ring(verts, 0, outer_count, loop_samples[outer_index].uv_samples,
        prc_uv_polygon_signed_area(outer_count, loop_samples[outer_index].uv_samples) < 0.0);
    outer_head = 0;
    next_free = outer_count;

    if (num_holes > 0)
    {
        uint32_t idx = 0;

        hole_order = (uint32_t *)prc_calloc(ctx, num_holes, sizeof(uint32_t));
        if (hole_order == NULL)
        {
            prc_free(ctx, verts);
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate hole order in prc_triangulate_planar_loops\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < num_loops; k++)
        {
            if (k != outer_index && !loop_samples[k].is_outer_loop)
                hole_order[idx++] = k;
        }

        /* Merge farthest-right holes first (breaking ties top-to-bottom)
           so bridge segments in the same vertical column cannot cross */
        for (k = 1; k < num_holes; k++)
        {
            uint32_t cand = hole_order[k];
            double cand_max_x = prc_uv_loop_max_x(&loop_samples[cand]);
            double cand_max_y = prc_uv_loop_max_y(&loop_samples[cand]);
            int m = (int)k - 1;

            while (m >= 0)
            {
                double prev_max_x = prc_uv_loop_max_x(&loop_samples[hole_order[m]]);
                double prev_max_y = prc_uv_loop_max_y(&loop_samples[hole_order[m]]);

                if (prev_max_x < cand_max_x - 1e-9 ||
                    (fabs(prev_max_x - cand_max_x) <= 1e-9 && prev_max_y < cand_max_y))
                {
                    hole_order[m + 1] = hole_order[m];
                    m--;
                }
                else
                {
                    break;
                }
            }
            hole_order[m + 1] = cand;
        }

        for (k = 0; k < num_holes; k++)
        {
            uint32_t li = hole_order[k];
            uint32_t count = (loop_samples[li].num_samples > 0) ? (loop_samples[li].num_samples - 1) : 0;
            uint32_t hole_head = next_free;

            if (count < 3)
                continue;   /* degenerate hole loop; skip rather than fail the whole face */

            prc_tri_build_ring(verts, hole_head, count, loop_samples[li].uv_samples,
                prc_uv_polygon_signed_area(count, loop_samples[li].uv_samples) > 0.0);
            next_free += count;

            code = prc_tri_eliminate_hole(ctx, verts, &next_free, outer_head, hole_head, count);
            if (code < 0)
            {
                prc_free(ctx, hole_order);
                prc_free(ctx, verts);
                return code;
            }
        }

        prc_free(ctx, hole_order);
    }

    code = prc_tri_earclip(ctx, verts, outer_head, next_free, triangles_out, num_triangles_out);
    if (code < 0)
    {
        prc_free(ctx, verts);
        return code;
    }

    *verts_out = (prc_vec2 *)prc_calloc(ctx, next_free, sizeof(prc_vec2));
    if (*verts_out == NULL)
    {
        prc_free(ctx, verts);
        prc_free(ctx, *triangles_out);
        *triangles_out = NULL;
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate output vertices in prc_triangulate_planar_loops\n");
        return PRC_ERROR_MEMORY;
    }
    for (k = 0; k < next_free; k++)
        (*verts_out)[k] = verts[k].uv;
    *num_verts_out = next_free;

    prc_free(ctx, verts);

    return 0;
}

/* Squared distance from p to the segment a-b */
static double
prc_uv_point_segment_dist2(prc_vec2 p, prc_vec2 a, prc_vec2 b)
{
    double dx = b.x - a.x, dy = b.y - a.y;
    double len2 = dx * dx + dy * dy;
    double t = 0.0;
    double ex, ey;

    if (len2 > 0.0)
    {
        t = ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2;
        if (t < 0.0)
            t = 0.0;
        else if (t > 1.0)
            t = 1.0;
    }
    ex = a.x + t * dx - p.x;
    ey = a.y + t * dy - p.y;
    return ex * ex + ey * ey;
}

/* Whether the segments a-b and c-d cross, or come within tol of each other */
static int
prc_uv_segments_meet(prc_vec2 a, prc_vec2 b, prc_vec2 c, prc_vec2 d, double tol)
{
    double d1 = prc_tri_cross(a, b, c);
    double d2 = prc_tri_cross(a, b, d);
    double d3 = prc_tri_cross(c, d, a);
    double d4 = prc_tri_cross(c, d, b);
    double tol2 = tol * tol;

    if (((d1 > 0.0 && d2 < 0.0) || (d1 < 0.0 && d2 > 0.0)) &&
        ((d3 > 0.0 && d4 < 0.0) || (d3 < 0.0 && d4 > 0.0)))
        return 1;

    return prc_uv_point_segment_dist2(c, a, b) <= tol2 ||
        prc_uv_point_segment_dist2(d, a, b) <= tol2 ||
        prc_uv_point_segment_dist2(a, c, d) <= tol2 ||
        prc_uv_point_segment_dist2(b, c, d) <= tol2;
}

/* Whether the sampled edges of two loops cross or come within tol of each other */
static int
prc_uv_loops_meet(const prc_loop_samples *la, const prc_loop_samples *lb, double tol)
{
    double amin_x, amin_y, amax_x, amax_y, bmin_x, bmin_y, bmax_x, bmax_y;
    uint32_t i, j;

    if (la->num_samples < 2 || lb->num_samples < 2)
        return 0;

    amin_x = amax_x = la->uv_samples[0].x;
    amin_y = amax_y = la->uv_samples[0].y;
    for (i = 1; i < la->num_samples; i++)
    {
        prc_vec2 p = la->uv_samples[i];

        amin_x = p.x < amin_x ? p.x : amin_x;
        amax_x = p.x > amax_x ? p.x : amax_x;
        amin_y = p.y < amin_y ? p.y : amin_y;
        amax_y = p.y > amax_y ? p.y : amax_y;
    }
    bmin_x = bmax_x = lb->uv_samples[0].x;
    bmin_y = bmax_y = lb->uv_samples[0].y;
    for (i = 1; i < lb->num_samples; i++)
    {
        prc_vec2 p = lb->uv_samples[i];

        bmin_x = p.x < bmin_x ? p.x : bmin_x;
        bmax_x = p.x > bmax_x ? p.x : bmax_x;
        bmin_y = p.y < bmin_y ? p.y : bmin_y;
        bmax_y = p.y > bmax_y ? p.y : bmax_y;
    }
    if (amax_x + tol < bmin_x || bmax_x + tol < amin_x || amax_y + tol < bmin_y || bmax_y + tol < amin_y)
        return 0;

    for (i = 0; i + 1 < la->num_samples; i++)
    {
        for (j = 0; j + 1 < lb->num_samples; j++)
        {
            if (prc_uv_segments_meet(la->uv_samples[i], la->uv_samples[i + 1],
                    lb->uv_samples[j], lb->uv_samples[j + 1], tol))
                return 1;
        }
    }

    return 0;
}

/* Triangulates the outer loop with its holes. If that fails, it tries once more
   without the hole loops whose edges touch or cross another loop: the joining of
   holes into the outer ring and the ear clipping both need loops that keep
   apart, and engraved lettering or a logo can give holes that touch along a
   stretch. The face then comes out whole over those holes instead of missing
   altogether. When the second try works, the errors from the first are cleared */
static int
prc_triangulate_planar_loops(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    prc_vec2 **verts_out, uint32_t *num_verts_out,
    uint32_t **triangles_out, uint32_t *num_triangles_out)
{
    prc_exception *saved_top = ctx->exception;
    uint32_t saved_repeat = (saved_top != NULL) ? saved_top->repeat_count : 0;
    prc_loop_samples *kept;
    uint32_t num_kept = 0;
    uint32_t num_dropped = 0;
    double min_x = 0.0, min_y = 0.0, max_x = 0.0, max_y = 0.0;
    double extent, tol;
    int have_extent = 0;
    uint32_t k, o, i;
    int code;

    code = prc_triangulate_planar_loops_once(ctx, num_loops, loop_samples,
        verts_out, num_verts_out, triangles_out, num_triangles_out);
    if (code != PRC_ERROR_INTERNAL || num_loops < 2)
        return code;

    for (k = 0; k < num_loops; k++)
    {
        for (i = 0; i < loop_samples[k].num_samples; i++)
        {
            prc_vec2 p = loop_samples[k].uv_samples[i];

            if (!have_extent)
            {
                min_x = max_x = p.x;
                min_y = max_y = p.y;
                have_extent = 1;
            }
            min_x = p.x < min_x ? p.x : min_x;
            max_x = p.x > max_x ? p.x : max_x;
            min_y = p.y < min_y ? p.y : min_y;
            max_y = p.y > max_y ? p.y : max_y;
        }
    }
    extent = (max_x - min_x) > (max_y - min_y) ? (max_x - min_x) : (max_y - min_y);
    tol = 1e-6 * extent;

    kept = (prc_loop_samples *)prc_calloc(ctx, num_loops, sizeof(prc_loop_samples));
    if (kept == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate loops in prc_triangulate_planar_loops\n");
        return PRC_ERROR_MEMORY;
    }

    for (k = 0; k < num_loops; k++)
    {
        int meets = 0;

        if (!loop_samples[k].is_outer_loop)
        {
            for (o = 0; o < num_loops && !meets; o++)
            {
                if (o != k)
                    meets = prc_uv_loops_meet(&loop_samples[k], &loop_samples[o], tol);
            }
        }
        if (meets)
            num_dropped++;
        else
            kept[num_kept++] = loop_samples[k];
    }

    if (num_dropped == 0)
    {
        prc_free(ctx, kept);
        return code;
    }

    code = prc_triangulate_planar_loops_once(ctx, num_kept, kept,
        verts_out, num_verts_out, triangles_out, num_triangles_out);
    prc_free(ctx, kept);
    if (code < 0)
        return code;

    while (ctx->exception != NULL && ctx->exception != saved_top)
        prc_error_pop(ctx);
    if (saved_top != NULL)
        saved_top->repeat_count = saved_repeat;

    return 0;
}

/* The most loop samples prc_planar_loops_cross will test. It compares every segment with every other, so
   its cost grows with the square of the count; above this it answers "no" without testing */
#define PRC_PLANAR_CROSS_MAX_SAMPLES 20000

static double
prc_planar_cross3(prc_vec2 o, prc_vec2 a, prc_vec2 b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

/* Whether two segments cross at a point inside both. Segments that only touch, share an end or lie along
   each other do not count */
static int
prc_planar_segments_cross(prc_vec2 p1, prc_vec2 p2, prc_vec2 p3, prc_vec2 p4)
{
    double d1 = prc_planar_cross3(p3, p4, p1);
    double d2 = prc_planar_cross3(p3, p4, p2);
    double d3 = prc_planar_cross3(p1, p2, p3);
    double d4 = prc_planar_cross3(p1, p2, p4);

    return d1 * d2 < 0.0 && d3 * d4 < 0.0;
}

/* Whether the boundary of a planar face, as its loops in uv, crosses itself: a segment of one loop crosses
   another segment of the same loop or of another loop. Such an outline bounds no region that can be
   triangulated as given. Each loop is closed (its last sample repeats the first). Loops with no uv samples
   are ignored; more than PRC_PLANAR_CROSS_MAX_SAMPLES samples in all are not tested and give 0 */
int
prc_planar_loops_cross(uint32_t num_loops, const prc_loop_samples *loop_samples)
{
    uint64_t total = 0;
    uint32_t a, b, i, j;

    for (a = 0; a < num_loops; a++)
    {
        if (loop_samples[a].uv_samples != NULL)
            total += loop_samples[a].num_samples;
    }
    if (total > PRC_PLANAR_CROSS_MAX_SAMPLES)
        return 0;

    for (a = 0; a < num_loops; a++)
    {
        const prc_loop_samples *la = &loop_samples[a];

        if (la->uv_samples == NULL || la->num_samples < 3)
            continue;
        for (i = 0; i + 1 < la->num_samples; i++)
        {
            for (b = a; b < num_loops; b++)
            {
                const prc_loop_samples *lb = &loop_samples[b];

                if (lb->uv_samples == NULL || lb->num_samples < 3)
                    continue;
                /* In its own loop a segment is compared with the ones after the next, and the last segment
                   shares the closing point with the first */
                for (j = (b == a) ? i + 2 : 0; j + 1 < lb->num_samples; j++)
                {
                    if (b == a && i == 0 && j + 2 == la->num_samples)
                        continue;
                    if (prc_planar_segments_cross(la->uv_samples[i], la->uv_samples[i + 1],
                            lb->uv_samples[j], lb->uv_samples[j + 1]))
                        return 1;
                }
            }
        }
    }
    return 0;
}

/* Tessellates a planar face directly from its loop boundaries instead of the
   regular parametric grid: the plane's own domain need not match the face at
   all, only the loops define its real outer edge and holes */
static int
prc_tessellate_planar_face_from_loops(prc_context *ctx, prc_data *data, uint32_t shell_index,
    uint32_t face_index, uint32_t geom_count, uint8_t orientation,
    surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info,
    uint32_t num_loops, prc_loop_samples *loop_samples)
{
    prc_vec2 *poly_verts = NULL;
    uint32_t poly_num_verts = 0;
    uint32_t *poly_triangles = NULL;
    uint32_t poly_num_triangles = 0;
    prc_exact_geom_tess_data *tess_data;
    prc_vec3 normal;
    uint32_t v, t;
    uint32_t k;
    uint32_t loops_with_area = 0;
    int code;

    /* A loop closed with its first point repeated bounds an area only with at least three distinct points.
       A face whose every loop has fewer is a sliver that has collapsed to a line: a loop of two coedges
       that are the same segment, from A to B and from B back to A. It has nothing to draw. Left alone,
       it makes the triangulation fail, and one such face failed the whole part. Mark it as a face with
       nothing to draw, as a face whose loops bound no area is marked elsewhere */
    for (k = 0; k < num_loops; k++)
    {
        if (loop_samples[k].num_samples > 3)
            loops_with_area++;
    }
    if (loops_with_area == 0)
    {
        data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
        return 0;
    }

    code = prc_triangulate_planar_regions(ctx, num_loops, loop_samples,
        &poly_verts, &poly_num_verts, &poly_triangles, &poly_num_triangles);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_triangulate_planar_regions\n");
        return code;
    }

    data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data =
        (prc_exact_geom_tess_data *)prc_calloc(ctx, 1, sizeof(prc_exact_geom_tess_data));
    if (data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data == NULL)
    {
        prc_free(ctx, poly_verts);
        prc_free(ctx, poly_triangles);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data in prc_tessellate_surface\n");
        return PRC_ERROR_MEMORY;
    }
    tess_data = data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data;

    tess_data->number_of_vertices = poly_num_verts;
    tess_data->vertices = (prc_exact_geom_vertex *)prc_calloc(ctx, poly_num_verts, sizeof(prc_exact_geom_vertex));
    if (tess_data->vertices == NULL)
    {
        prc_free(ctx, poly_verts);
        prc_free(ctx, poly_triangles);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data vertices in prc_tessellate_surface\n");
        return PRC_ERROR_MEMORY;
    }

    /* The face is flat, so one evaluation gives the normal for every vertex */
    code = prc_compute_surface_normal(ctx, surface_eval_func, surf_params,
        poly_verts[0].x, poly_verts[0].y, PRC_PLANE_NORMAL_STEP, PRC_PLANE_NORMAL_STEP,
        poly_verts[0].x - 1.0, poly_verts[0].x + 1.0,
        poly_verts[0].y - 1.0, poly_verts[0].y + 1.0,
        sampling_info, orientation, &normal);
    if (code < 0)
    {
        prc_free(ctx, poly_verts);
        prc_free(ctx, poly_triangles);
        return code;
    }

    for (v = 0; v < poly_num_verts; v++)
    {
        prc_vec3 position = surface_eval_func(ctx, surf_params, poly_verts[v].x, poly_verts[v].y);

        tess_data->vertices[v].position[0] = (float)position.x;
        tess_data->vertices[v].position[1] = (float)position.y;
        tess_data->vertices[v].position[2] = (float)position.z;
        tess_data->vertices[v].normal[0] = (float)normal.x;
        tess_data->vertices[v].normal[1] = (float)normal.y;
        tess_data->vertices[v].normal[2] = (float)normal.z;
    }

    tess_data->number_of_triangles = poly_num_triangles;
    tess_data->triangles = (uint32_t *)prc_calloc(ctx, poly_num_triangles * 3, sizeof(uint32_t));
    if (tess_data->triangles == NULL)
    {
        prc_free(ctx, poly_verts);
        prc_free(ctx, poly_triangles);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data triangles in prc_tessellate_surface\n");
        return PRC_ERROR_MEMORY;
    }

    /* Ear clipping walked the CCW ring, which is the winding orientation == 1 expects */
    for (t = 0; t < poly_num_triangles; t++)
    {
        uint32_t i0 = poly_triangles[t * 3 + 0];
        uint32_t i1 = poly_triangles[t * 3 + 1];
        uint32_t i2 = poly_triangles[t * 3 + 2];

        if (orientation == 0)
        {
            tess_data->triangles[t * 3 + 0] = i0;
            tess_data->triangles[t * 3 + 1] = i2;
            tess_data->triangles[t * 3 + 2] = i1;
        }
        else
        {
            tess_data->triangles[t * 3 + 0] = i0;
            tess_data->triangles[t * 3 + 1] = i1;
            tess_data->triangles[t * 3 + 2] = i2;
        }
    }

    prc_free(ctx, poly_verts);
    prc_free(ctx, poly_triangles);

    return 0;
}

/* Computes a per-vertex surface normal for a point produced by loop-based
   (rather than regular-grid) tessellation, where u/v may legitimately fall
   outside the surface's nominal [start_u,end_u]x[start_v,end_v] domain (loop
   samples are unwrapped, so a periodic axis can run past one period tile).
   Sidesteps prc_compute_surface_normal's domain clamping/wrapping by feeding
   it a synthetic wide range that never clips the finite-difference step,
   the same trick prc_tessellate_planar_face_from_loops uses */
static int
prc_compute_loop_vertex_normal(prc_context *ctx, surface_func surface_eval_func,
    void *surf_params, double u, double v, double precision_u, double precision_v,
    const prc_surface_sampling_info *sampling_info, uint8_t orientation, prc_vec3 *normal)
{
    prc_surface_sampling_info local_info = *sampling_info;

    local_info.u_periodic = 0;
    local_info.v_periodic = 0;

    return prc_compute_surface_normal(ctx, surface_eval_func, surf_params,
        u, v, precision_u, precision_v,
        u - 1.0, u + 1.0, v - 1.0, v + 1.0,
        &local_info, orientation, normal);
}

/* Recursively centroid-splits a curved triangle (given as 3 uv corners)
   until the true surface point at its centroid is within tolerance of the
   flat (linearly-interpolated) centroid, or max_depth is reached. A split
   only ever adds a new interior point private to that one triangle -- it
   never touches a shared edge -- so, unlike edge-midpoint subdivision,
   neighboring triangles independently refined to different depths can never
   open a crack between them. Leaf triangles are appended as a flat,
   non-indexed triangle soup (3 fresh vertices each) to the growable output
   arrays, doubling capacity via prc_realloc as needed. Caller owns and must
   free *out_verts *out_tris */
static int
prc_subdivide_curved_triangle(prc_context *ctx, surface_func surface_eval_func, void *surf_params,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, double tolerance, uint32_t depth, uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap)
{
    prc_vec3 p0, p1, p2, centroid_linear, centroid_true;
    prc_vec2 uvc;
    int code;

    p0 = surface_eval_func(ctx, surf_params, uv0.x, uv0.y);
    p1 = surface_eval_func(ctx, surf_params, uv1.x, uv1.y);
    p2 = surface_eval_func(ctx, surf_params, uv2.x, uv2.y);

    uvc.x = (uv0.x + uv1.x + uv2.x) / 3.0;
    uvc.y = (uv0.y + uv1.y + uv2.y) / 3.0;
    centroid_true = surface_eval_func(ctx, surf_params, uvc.x, uvc.y);
    centroid_linear.x = (p0.x + p1.x + p2.x) / 3.0;
    centroid_linear.y = (p0.y + p1.y + p2.y) / 3.0;
    centroid_linear.z = (p0.z + p1.z + p2.z) / 3.0;

    if (depth >= max_depth || prc_vec_dist_between_two_points(centroid_true, centroid_linear) <= tolerance)
    {
        if (*out_num_verts + 3 > *out_verts_cap)
        {
            uint32_t new_cap = (*out_verts_cap == 0) ? 64 : (*out_verts_cap * 2);
            prc_vec2 *new_verts;

            while (new_cap < *out_num_verts + 3)
                new_cap *= 2;
            new_verts = (prc_vec2 *)prc_realloc(ctx, *out_verts, new_cap * sizeof(prc_vec2));
            if (new_verts == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow vertices in prc_subdivide_curved_triangle\n");
                return PRC_ERROR_MEMORY;
            }
            *out_verts = new_verts;
            *out_verts_cap = new_cap;
        }
        if (*out_num_triangles + 1 > *out_tris_cap)
        {
            uint32_t new_cap = (*out_tris_cap == 0) ? 32 : (*out_tris_cap * 2);
            uint32_t *new_tris = (uint32_t *)prc_realloc(ctx, *out_tris, new_cap * 3 * sizeof(uint32_t));

            if (new_tris == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow triangles in prc_subdivide_curved_triangle\n");
                return PRC_ERROR_MEMORY;
            }
            *out_tris = new_tris;
            *out_tris_cap = new_cap;
        }

        (*out_verts)[*out_num_verts + 0] = uv0;
        (*out_verts)[*out_num_verts + 1] = uv1;
        (*out_verts)[*out_num_verts + 2] = uv2;
        (*out_tris)[*out_num_triangles * 3 + 0] = *out_num_verts + 0;
        (*out_tris)[*out_num_triangles * 3 + 1] = *out_num_verts + 1;
        (*out_tris)[*out_num_triangles * 3 + 2] = *out_num_verts + 2;
        *out_num_verts += 3;
        *out_num_triangles += 1;
        return 0;
    }

    code = prc_subdivide_curved_triangle(ctx, surface_eval_func, surf_params, uv0, uv1, uvc, tolerance, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);
    if (code < 0)
        return code;
    code = prc_subdivide_curved_triangle(ctx, surface_eval_func, surf_params, uv1, uv2, uvc, tolerance, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);
    if (code < 0)
        return code;
    code = prc_subdivide_curved_triangle(ctx, surface_eval_func, surf_params, uv2, uv0, uvc, tolerance, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);
    if (code < 0)
        return code;

    return 0;
}

/* Whether the edge a-b of a curved fringe triangle needs splitting: the surface at the edge's uv
   midpoint is further than tolerance from the midpoint of the straight edge, and the edge is
   longer than min_len2 (squared, in uv). It depends on the edge alone, not on the triangle or the
   order of its ends, so the two triangles that share an edge always agree on it */
static int
prc_curved_edge_needs_split(prc_context *ctx, surface_func surface_eval_func, void *surf_params,
    prc_vec2 a, prc_vec2 b, double tolerance, double min_len2)
{
    prc_vec3 pa, pb, pm, chord_mid;
    double du = b.x - a.x, dv = b.y - a.y;

    if (du * du + dv * dv <= min_len2)
        return 0;
    pa = surface_eval_func(ctx, surf_params, a.x, a.y);
    pb = surface_eval_func(ctx, surf_params, b.x, b.y);
    pm = surface_eval_func(ctx, surf_params, 0.5 * (a.x + b.x), 0.5 * (a.y + b.y));
    chord_mid.x = 0.5 * (pa.x + pb.x);
    chord_mid.y = 0.5 * (pa.y + pb.y);
    chord_mid.z = 0.5 * (pa.z + pb.z);
    return prc_vec_dist_between_two_points(pm, chord_mid) > tolerance;
}

/* Splits the edges of a curved fringe triangle at their uv midpoints until each lies within
   tolerance of the surface (or is no longer than min_len2, squared, in uv), then hands each piece
   to prc_subdivide_curved_triangle. Without this a long thin triangle, such as one of an
   ear-clipped fan across a narrow face, keeps its long edges: the surface bends away from them by
   more than the triangle is wide, and the flat triangle faces backwards. Each edge is split or not
   by prc_curved_edge_needs_split alone, so the two triangles on either side of it split it at the
   same points and stay joined. The pieces keep the winding of the triangle they came from.
   split_depth is 0 on the first call; past the quality level's curved_edge_split_max_depth levels nothing more is
   split, which only a triangle far beyond the tolerance would reach. Output as for
   prc_subdivide_curved_triangle */
int
prc_split_curved_triangle_edges(prc_context *ctx, surface_func surface_eval_func, void *surf_params,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t split_depth, double tolerance, double min_len2,
    uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap)
{
    int can_split = split_depth < prc_exact_geom_params_for(ctx)->curved_edge_split_max_depth;
    int s01 = can_split && prc_curved_edge_needs_split(ctx, surface_eval_func, surf_params, uv0, uv1, tolerance, min_len2);
    int s12 = can_split && prc_curved_edge_needs_split(ctx, surface_eval_func, surf_params, uv1, uv2, tolerance, min_len2);
    int s20 = can_split && prc_curved_edge_needs_split(ctx, surface_eval_func, surf_params, uv2, uv0, tolerance, min_len2);
    prc_vec2 m01, m12, m20;
    prc_vec2 t[4][3];
    int n, k, code;

    if (!s01 && !s12 && !s20)
        return prc_subdivide_curved_triangle(ctx, surface_eval_func, surf_params, uv0, uv1, uv2, tolerance, 0,
            max_depth, out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);

    m01.x = 0.5 * (uv0.x + uv1.x); m01.y = 0.5 * (uv0.y + uv1.y);
    m12.x = 0.5 * (uv1.x + uv2.x); m12.y = 0.5 * (uv1.y + uv2.y);
    m20.x = 0.5 * (uv2.x + uv0.x); m20.y = 0.5 * (uv2.y + uv0.y);

    /* Each case keeps the corners in the order of the triangle they came from */
    if (s01 && s12 && s20)
    {
        t[0][0] = uv0; t[0][1] = m01; t[0][2] = m20;
        t[1][0] = m01; t[1][1] = uv1; t[1][2] = m12;
        t[2][0] = m20; t[2][1] = m12; t[2][2] = uv2;
        t[3][0] = m01; t[3][1] = m12; t[3][2] = m20;
        n = 4;
    }
    else if (s01 && s12)
    {
        t[0][0] = m01; t[0][1] = uv1; t[0][2] = m12;
        t[1][0] = uv0; t[1][1] = m01; t[1][2] = m12;
        t[2][0] = uv0; t[2][1] = m12; t[2][2] = uv2;
        n = 3;
    }
    else if (s12 && s20)
    {
        t[0][0] = m12; t[0][1] = uv2; t[0][2] = m20;
        t[1][0] = uv1; t[1][1] = m12; t[1][2] = m20;
        t[2][0] = uv1; t[2][1] = m20; t[2][2] = uv0;
        n = 3;
    }
    else if (s20 && s01)
    {
        t[0][0] = m20; t[0][1] = uv0; t[0][2] = m01;
        t[1][0] = uv2; t[1][1] = m20; t[1][2] = m01;
        t[2][0] = uv2; t[2][1] = m01; t[2][2] = uv1;
        n = 3;
    }
    else if (s01)
    {
        t[0][0] = uv0; t[0][1] = m01; t[0][2] = uv2;
        t[1][0] = m01; t[1][1] = uv1; t[1][2] = uv2;
        n = 2;
    }
    else if (s12)
    {
        t[0][0] = uv1; t[0][1] = m12; t[0][2] = uv0;
        t[1][0] = m12; t[1][1] = uv2; t[1][2] = uv0;
        n = 2;
    }
    else
    {
        t[0][0] = uv2; t[0][1] = m20; t[0][2] = uv1;
        t[1][0] = m20; t[1][1] = uv0; t[1][2] = uv1;
        n = 2;
    }

    for (k = 0; k < n; k++)
    {
        code = prc_split_curved_triangle_edges(ctx, surface_eval_func, surf_params, t[k][0], t[k][1], t[k][2],
            split_depth + 1, tolerance, min_len2, max_depth, out_verts, out_num_verts, out_verts_cap,
            out_tris, out_num_triangles, out_tris_cap);
        if (code < 0)
            return code;
    }
    return 0;
}

static uint8_t
prc_surface_axis_wraps(double start_value, double end_value, uint8_t periodic, double period)
{
    double span;

    if (!periodic || period <= 0.0)
        return 0;

    span = fabs(end_value - start_value);
    return fabs(span - period) <= PRC_PERIOD_WRAP_TOLERANCE ? 1 : 0;
}

static double
prc_get_surface_param(double start_value, double end_value, uint32_t index,
    uint32_t sample_count, uint8_t wraps)
{
    double denominator;

    if (sample_count <= 1)
        return start_value;

    denominator = wraps ? (double)sample_count : (double)(sample_count - 1);
    return start_value + (end_value - start_value) * ((double)index / denominator);
}

/* The sag tolerance of a face for a level whose tolerance is relative (surface_tolerance_rel): that fraction of
   the diagonal of the box of the starting grid's points, or surface_tolerance_floor_rel times the body's
   diagonal if that is larger, or min_tolerance if that is. tolerance_scale (0 for 1) multiplies the fraction. */
static double
prc_exact_geom_face_tolerance(prc_context *ctx, const prc_exact_geom_params *qp, surface_func surface_eval_func,
    prc_surface_params *surf_params, double start_u, double end_u, double start_v, double end_v,
    uint32_t vertex_samples_u, uint32_t vertex_samples_v, uint8_t wrap_u, uint8_t wrap_v, double min_tolerance,
    double tolerance_scale)
{
    prc_vec3 lo, hi;
    uint32_t i, j;
    double diagonal, tolerance;

    lo.x = lo.y = lo.z = hi.x = hi.y = hi.z = 0.0;
    for (j = 0; j < vertex_samples_v; j++)
    {
        for (i = 0; i < vertex_samples_u; i++)
        {
            prc_vec3 p = surface_eval_func(ctx, surf_params,
                prc_get_surface_param(start_u, end_u, i, vertex_samples_u, wrap_u),
                prc_get_surface_param(start_v, end_v, j, vertex_samples_v, wrap_v));

            if (i == 0 && j == 0)
            {
                lo = p;
                hi = p;
            }
            if (p.x < lo.x) lo.x = p.x;
            if (p.y < lo.y) lo.y = p.y;
            if (p.z < lo.z) lo.z = p.z;
            if (p.x > hi.x) hi.x = p.x;
            if (p.y > hi.y) hi.y = p.y;
            if (p.z > hi.z) hi.z = p.z;
        }
    }
    diagonal = sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) + (hi.z - lo.z) * (hi.z - lo.z));
    /* A body whose size is not known is as large as the largest face seen so far, whose grid this is a part of
       (a face with no loops, such as an untrimmed patch, has no loops to take it from) */
    if (!ctx->exact_geom_body_diagonal_known && diagonal > ctx->exact_geom_body_diagonal && diagonal < 1e12)
        ctx->exact_geom_body_diagonal = diagonal;
    tolerance = qp->surface_tolerance_rel * (tolerance_scale > 0.0 ? tolerance_scale : 1.0) * diagonal;
    if (tolerance < qp->surface_tolerance_floor_rel * ctx->exact_geom_body_diagonal)
        tolerance = qp->surface_tolerance_floor_rel * ctx->exact_geom_body_diagonal;
    /* and never finer than the precision the surface's type has at every level (EXACT's): a body or a face
       that is tiny is not asked for a grid finer than the numbers it can be drawn with */
    if (tolerance < min_tolerance)
        tolerance = min_tolerance;
    return tolerance;
}

static int
prc_build_regular_grid_scaled(prc_context *ctx, surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info_in, uint8_t orientation, double tolerance_scale,
    prc_regular_grid *grid_out)
{
    prc_surface_sampling_info sampling_info = *sampling_info_in;
    uint32_t num_samples_u = sampling_info.num_samples_u;
    uint32_t num_samples_v = sampling_info.num_samples_v;
    double precision_u = sampling_info.precision_u;
    double precision_v = sampling_info.precision_v;
    uint32_t max_samples_u = sampling_info.max_samples_u;
    uint32_t max_samples_v = sampling_info.max_samples_v;
    double start_u = sampling_info.start_u;
    double start_v = sampling_info.start_v;
    double end_u = sampling_info.end_u;
    double end_v = sampling_info.end_v;
    uint8_t wrap_u, wrap_v;
    uint32_t vertex_samples_u, vertex_samples_v, cell_count_u, cell_count_v;
    uint8_t surface_approx_good = 0;
    const prc_exact_geom_params *qp = prc_exact_geom_params_for(ctx);
    int code;

    wrap_u = prc_surface_axis_wraps(start_u, end_u, sampling_info.u_periodic, sampling_info.u_period);
    wrap_v = prc_surface_axis_wraps(start_v, end_v, sampling_info.v_periodic, sampling_info.v_period);
    vertex_samples_u = wrap_u ? (num_samples_u - 1) : num_samples_u;
    vertex_samples_v = wrap_v ? (num_samples_v - 1) : num_samples_v;
    cell_count_u = wrap_u ? vertex_samples_u : (vertex_samples_u - 1);
    cell_count_v = wrap_v ? vertex_samples_v : (vertex_samples_v - 1);

    if (qp->surface_tolerance_rel > 0.0)
    {
        /* The sag tolerance is a fraction of the face's own size, measured on the starting grid, but not
           below a fraction of the body's size: a small face is not refined to the point of waste */
        double tolerance = prc_exact_geom_face_tolerance(ctx, qp, surface_eval_func, surf_params,
            start_u, end_u, start_v, end_v, vertex_samples_u, vertex_samples_v, wrap_u, wrap_v,
            precision_u > precision_v ? precision_u : precision_v, tolerance_scale);

        if (tolerance > 0.0)
        {
            precision_u = tolerance;
            precision_v = tolerance;
        }
    }

    while (!surface_approx_good)
    {
        uint32_t i, j;
        uint8_t refine_u = 0;
        uint8_t refine_v = 0;

        surface_approx_good = 1;

        if (!sampling_info.u_linear)
        {
            for (j = 0; j < vertex_samples_v; j++)
            {
                for (i = 0; i < cell_count_u; i++)
                {
                    /* The last cell of a wrapping axis ends at the end of the domain (where it meets the start
                       again), not at its start: measured to the start, the cell's midpoint would be half way
                       back across the whole axis and the sag huge at every sample count */
                    int last_u = (i + 1 == vertex_samples_u && wrap_u);
                    double u0 = prc_get_surface_param(start_u, end_u, i, vertex_samples_u, wrap_u);
                    double u1 = last_u ? end_u : prc_get_surface_param(start_u, end_u, i + 1, vertex_samples_u, wrap_u);
                    double v = prc_get_surface_param(start_v, end_v, j, vertex_samples_v, wrap_v);
                    prc_vec3 p0 = surface_eval_func(ctx, surf_params, u0, v);
                    prc_vec3 p1 = surface_eval_func(ctx, surf_params, u1, v);
                    prc_vec3 mid = surface_eval_func(ctx, surf_params, 0.5 * (u0 + u1), v);
                    prc_vec3 seg_mid;

                    seg_mid.x = 0.5 * (p0.x + p1.x);
                    seg_mid.y = 0.5 * (p0.y + p1.y);
                    seg_mid.z = 0.5 * (p0.z + p1.z);

                    if (prc_vec_dist_between_two_points(mid, seg_mid) > precision_u)
                    {
                        refine_u = 1;
                        break;
                    }
                }

                if (refine_u)
                    break;
            }
        }

        if (!sampling_info.v_linear)
        {
            for (i = 0; i < vertex_samples_u; i++)
            {
                for (j = 0; j < cell_count_v; j++)
                {
                    int last_v = (j + 1 == vertex_samples_v && wrap_v);
                    double u = prc_get_surface_param(start_u, end_u, i, vertex_samples_u, wrap_u);
                    double v0 = prc_get_surface_param(start_v, end_v, j, vertex_samples_v, wrap_v);
                    double v1 = last_v ? end_v : prc_get_surface_param(start_v, end_v, j + 1, vertex_samples_v, wrap_v);
                    prc_vec3 p0 = surface_eval_func(ctx, surf_params, u, v0);
                    prc_vec3 p1 = surface_eval_func(ctx, surf_params, u, v1);
                    prc_vec3 mid = surface_eval_func(ctx, surf_params, u, 0.5 * (v0 + v1));
                    prc_vec3 seg_mid;

                    seg_mid.x = 0.5 * (p0.x + p1.x);
                    seg_mid.y = 0.5 * (p0.y + p1.y);
                    seg_mid.z = 0.5 * (p0.z + p1.z);

                    if (prc_vec_dist_between_two_points(mid, seg_mid) > precision_v)
                    {
                        refine_v = 1;
                        break;
                    }
                }

                if (refine_v)
                    break;
            }
        }

        surface_approx_good = !(refine_u || refine_v);

        if (!surface_approx_good)
        {
            if ((refine_u && num_samples_u >= max_samples_u) ||
                (refine_v && num_samples_v >= max_samples_v))
            {
                surface_approx_good = 1;
                break;
            }

            if (refine_u)
                num_samples_u *= 2;
            if (refine_v)
                num_samples_v *= 2;

            vertex_samples_u = wrap_u ? (num_samples_u - 1) : num_samples_u;
            vertex_samples_v = wrap_v ? (num_samples_v - 1) : num_samples_v;
            cell_count_u = wrap_u ? vertex_samples_u : (vertex_samples_u - 1);
            cell_count_v = wrap_v ? vertex_samples_v : (vertex_samples_v - 1);
        }
    }

    grid_out->vertex_samples_u = vertex_samples_u;
    grid_out->vertex_samples_v = vertex_samples_v;
    grid_out->wrap_u = wrap_u;
    grid_out->wrap_v = wrap_v;
    grid_out->uv = (prc_vec2 *)prc_calloc(ctx, vertex_samples_u * vertex_samples_v, sizeof(prc_vec2));
    grid_out->verts = (prc_exact_geom_vertex *)prc_calloc(ctx, vertex_samples_u * vertex_samples_v, sizeof(prc_exact_geom_vertex));
    if (grid_out->uv == NULL || grid_out->verts == NULL)
    {
        prc_free(ctx, grid_out->uv);
        prc_free(ctx, grid_out->verts);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_build_regular_grid\n");
        return PRC_ERROR_MEMORY;
    }

    {
        uint32_t i, j;
        double du = (vertex_samples_u > 1) ? fabs(end_u - start_u) /
            (double)(wrap_u ? vertex_samples_u : (vertex_samples_u - 1)) : 1.0;
        double dv = (vertex_samples_v > 1) ? fabs(end_v - start_v) /
            (double)(wrap_v ? vertex_samples_v : (vertex_samples_v - 1)) : 1.0;

        for (j = 0; j < vertex_samples_v; j++)
        {
            for (i = 0; i < vertex_samples_u; i++)
            {
                uint32_t vertex_index = j * vertex_samples_u + i;
                prc_vec3 position;
                prc_vec3 normal;
                double u = prc_get_surface_param(start_u, end_u, i, vertex_samples_u, wrap_u);
                double v = prc_get_surface_param(start_v, end_v, j, vertex_samples_v, wrap_v);

                position = surface_eval_func(ctx, surf_params, u, v);

                code = prc_compute_surface_normal(ctx, surface_eval_func, surf_params,
                    u, v, du, dv, start_u, end_u, start_v, end_v, &sampling_info,
                    orientation, &normal);
                if (code < 0)
                {
                    prc_free(ctx, grid_out->uv);
                    prc_free(ctx, grid_out->verts);
                    return code;
                }

                grid_out->uv[vertex_index].x = u;
                grid_out->uv[vertex_index].y = v;
                grid_out->verts[vertex_index].position[0] = (float)position.x;
                grid_out->verts[vertex_index].position[1] = (float)position.y;
                grid_out->verts[vertex_index].position[2] = (float)position.z;
                grid_out->verts[vertex_index].normal[0] = (float)normal.x;
                grid_out->verts[vertex_index].normal[1] = (float)normal.y;
                grid_out->verts[vertex_index].normal[2] = (float)normal.z;
            }
        }
    }

    return 0;
}

int
prc_build_regular_grid(prc_context *ctx, surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info_in, uint8_t orientation, prc_regular_grid *grid_out)
{
    return prc_build_regular_grid_scaled(ctx, surface_eval_func, surf_params, sampling_info_in, orientation, 1.0,
        grid_out);
}

/* Emits the standard 2-triangles-per-cell tessellation of every cell in a
   regular grid (the untrimmed case, where every cell is kept) */
static int
prc_emit_grid_all_triangles(prc_context *ctx, const prc_regular_grid *grid, uint8_t orientation,
    uint32_t **triangles_out, uint32_t *num_triangles_out)
{
    uint32_t cell_count_u = grid->wrap_u ? grid->vertex_samples_u : (grid->vertex_samples_u - 1);
    uint32_t cell_count_v = grid->wrap_v ? grid->vertex_samples_v : (grid->vertex_samples_v - 1);
    uint32_t *triangles;
    uint32_t triangle_index = 0;
    uint32_t i, j;

    triangles = (uint32_t *)prc_calloc(ctx, cell_count_u * cell_count_v * 6, sizeof(uint32_t));
    if (triangles == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_emit_grid_all_triangles\n");
        return PRC_ERROR_MEMORY;
    }

    for (j = 0; j < cell_count_v; j++)
    {
        for (i = 0; i < cell_count_u; i++)
        {
            uint32_t next_i = (i + 1 == grid->vertex_samples_u && grid->wrap_u) ? 0 : (i + 1);
            uint32_t next_j = (j + 1 == grid->vertex_samples_v && grid->wrap_v) ? 0 : (j + 1);
            uint32_t i00 = j * grid->vertex_samples_u + i;
            uint32_t i10 = j * grid->vertex_samples_u + next_i;
            uint32_t i01 = next_j * grid->vertex_samples_u + i;
            uint32_t i11 = next_j * grid->vertex_samples_u + next_i;

            if (orientation == 0)
            {
                triangles[triangle_index++] = i00;
                triangles[triangle_index++] = i01;
                triangles[triangle_index++] = i10;
                triangles[triangle_index++] = i10;
                triangles[triangle_index++] = i01;
                triangles[triangle_index++] = i11;
            }
            else
            {
                triangles[triangle_index++] = i00;
                triangles[triangle_index++] = i10;
                triangles[triangle_index++] = i01;
                triangles[triangle_index++] = i10;
                triangles[triangle_index++] = i11;
                triangles[triangle_index++] = i01;
            }
        }
    }

    *triangles_out = triangles;
    *num_triangles_out = cell_count_u * cell_count_v * 2;
    return 0;
}

/* Whether a loop's winding counts as positive for the side it bounds: see side_by_axis */
static int
prc_wrapping_wind_is_positive(const prc_loop_samples *loop, uint8_t wrap_axis, int32_t wind)
{
    int positive = (wind > 0);

    if (loop->side_by_axis && wrap_axis == 1)
        positive = !positive;
    return positive;
}

/* Finds where a loop that winds once around uv axis wrap_axis crosses the
   query point's own coordinate on that axis, and reports whether the query
   point is on the loop's material side there (interior-on-the-left
   convention -- see prc_build_periodic_outer_loop) */
static int
prc_wrapping_loop_side(const prc_loop_samples *loop, uint8_t wrap_axis, int32_t wind, prc_vec2 q)
{
    uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;
    double a_first, a_last, period, mid, qa, qa_shifted, qb;
    uint32_t i;
    const double eps = 1e-7;

    if (count < 2)
        return 1;

    a_first = wrap_axis ? loop->uv_samples[0].y : loop->uv_samples[0].x;
    a_last = wrap_axis ? loop->uv_samples[count].y : loop->uv_samples[count].x;
    period = fabs(a_last - a_first);
    if (period <= 0.0)
        return 1;

    mid = (a_first + a_last) / 2.0;
    qa = wrap_axis ? q.y : q.x;
    qb = wrap_axis ? q.x : q.y;
    qa_shifted = qa + period * (double)lround((mid - qa) / period);

    for (i = 0; i < count; i++)
    {
        double ai = wrap_axis ? loop->uv_samples[i].y : loop->uv_samples[i].x;
        double bi = wrap_axis ? loop->uv_samples[i].x : loop->uv_samples[i].y;
        double ai1 = wrap_axis ? loop->uv_samples[i + 1].y : loop->uv_samples[i + 1].x;
        double bi1 = wrap_axis ? loop->uv_samples[i + 1].x : loop->uv_samples[i + 1].y;

        if ((ai <= qa_shifted && qa_shifted <= ai1) || (ai1 <= qa_shifted && qa_shifted <= ai))
        {
            double t = (ai1 != ai) ? (qa_shifted - ai) / (ai1 - ai) : 0.0;
            double b_curve = bi + t * (bi1 - bi);

            return prc_wrapping_wind_is_positive(loop, wrap_axis, wind) ? (qb >= b_curve - eps) : (qb <= b_curve + eps);
        }
    }

    /* No bracketing segment found (shouldn't happen for a loop spanning a
       full period) -- fall back to comparing against the nearest endpoint */
    {
        double b_curve = (fabs(qa_shifted - a_first) < fabs(qa_shifted - a_last)) ?
            (wrap_axis ? loop->uv_samples[0].x : loop->uv_samples[0].y) :
            (wrap_axis ? loop->uv_samples[count].x : loop->uv_samples[count].y);

        return prc_wrapping_wind_is_positive(loop, wrap_axis, wind) ? (qb >= b_curve - eps) : (qb <= b_curve + eps);
    }
}

/* Point-in-polygon test (even-odd / ray casting rule), used to determine
   which loop of a planar face encloses the others in uv space */
static int
prc_uv_point_in_polygon(prc_vec2 point, uint32_t num_verts, const prc_vec2 *verts)
{
    uint32_t i, j;
    int inside = 0;

    for (i = 0, j = num_verts - 1; i < num_verts; j = i++)
    {
        double xi = verts[i].x, yi = verts[i].y;
        double xj = verts[j].x, yj = verts[j].y;

        if (((yi > point.y) != (yj > point.y)) &&
            (point.x < (xj - xi) * (point.y - yi) / (yj - yi) + xi))
        {
            inside = !inside;
        }
    }

    return inside;
}


/* Whether the uv polygon of loop `outer` holds the first sample of loop `inner` */
static int
prc_planar_loop_holds(const prc_loop_samples *outer, const prc_loop_samples *inner)
{
    if (outer->num_samples < 4 || inner->num_samples == 0)
        return 0;
    return prc_uv_point_in_polygon(inner->uv_samples[0], outer->num_samples - 1, outer->uv_samples);
}

/* The index of the innermost outer loop (smallest area) that holds loop k, or
   num_loops if none does */
static uint32_t
prc_planar_hole_owner(uint32_t num_loops, const prc_loop_samples *loop_samples, uint32_t k)
{
    uint32_t o, owner = num_loops;
    double owner_area = 0.0;

    for (o = 0; o < num_loops; o++)
    {
        double area;

        if (o == k || !loop_samples[o].is_outer_loop || !prc_planar_loop_holds(&loop_samples[o], &loop_samples[k]))
            continue;
        area = fabs(prc_uv_polygon_signed_area(loop_samples[o].num_samples - 1, loop_samples[o].uv_samples));
        if (owner == num_loops || area < owner_area)
        {
            owner = o;
            owner_area = area;
        }
    }
    return owner;
}

/* Marks loops by how deeply they nest in uv: a loop that an even number of other loops
   hold is outer, one that an odd number hold is a hole in the loop just outside it.
   This is the rule for the polygons of a planar region, where an island inside a hole
   is a region of its own. */
void
prc_mark_loops_by_nesting_depth(uint32_t num_loops, prc_loop_samples *loop_samples)
{
    uint32_t k, o;

    for (k = 0; k < num_loops; k++)
    {
        uint32_t depth = 0;

        for (o = 0; o < num_loops; o++)
        {
            if (o != k && prc_planar_loop_holds(&loop_samples[o], &loop_samples[k]))
                depth++;
        }
        loop_samples[k].is_outer_loop = (depth % 2 == 0) ? 1 : 0;
    }
}

/* Triangulates a planar face whose loops make more than one region: each loop
   marked outer is triangulated with the loops inside it as its holes, and the
   pieces are joined. With a single outer loop this is prc_triangulate_planar_loops.
   A hole goes to the innermost outer loop that holds it, so an outer loop inside
   a hole (an island) is a region of its own. */
int
prc_triangulate_planar_regions(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    prc_vec2 **verts_out, uint32_t *num_verts_out,
    uint32_t **triangles_out, uint32_t *num_triangles_out)
{
    uint32_t num_outer = 0;
    uint32_t num_real_outer = 0;
    uint32_t o, k, r;
    prc_vec2 **region_verts;
    uint32_t *region_nv;
    uint32_t **region_tris;
    uint32_t *region_nt;
    prc_loop_samples *subset;
    uint32_t total_v = 0, total_t = 0, pos_v = 0, pos_t = 0;
    int code = 0;

    for (k = 0; k < num_loops; k++)
    {
        if (loop_samples[k].is_outer_loop)
        {
            num_outer++;
            if (loop_samples[k].num_samples > 3)
                num_real_outer++;
        }
    }
    if (num_outer <= 1)
        return prc_triangulate_planar_loops(ctx, num_loops, loop_samples,
            verts_out, num_verts_out, triangles_out, num_triangles_out);

    region_verts = (prc_vec2 **)prc_calloc(ctx, num_outer, sizeof(prc_vec2 *));
    region_nv = (uint32_t *)prc_calloc(ctx, num_outer, sizeof(uint32_t));
    region_tris = (uint32_t **)prc_calloc(ctx, num_outer, sizeof(uint32_t *));
    region_nt = (uint32_t *)prc_calloc(ctx, num_outer, sizeof(uint32_t));
    subset = (prc_loop_samples *)prc_calloc(ctx, num_loops, sizeof(prc_loop_samples));
    if (region_verts == NULL || region_nv == NULL || region_tris == NULL || region_nt == NULL || subset == NULL)
    {
        prc_free(ctx, region_verts);
        prc_free(ctx, region_nv);
        prc_free(ctx, region_tris);
        prc_free(ctx, region_nt);
        prc_free(ctx, subset);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate regions in prc_triangulate_planar_regions\n");
        return PRC_ERROR_MEMORY;
    }

    r = 0;
    for (o = 0; o < num_loops && code >= 0; o++)
    {
        uint32_t n = 1;

        if (!loop_samples[o].is_outer_loop)
            continue;

        subset[0] = loop_samples[o];
        for (k = 0; k < num_loops; k++)
        {
            /* A hole belongs to the innermost outer loop whose polygon holds its first sample */
            if (k == o || loop_samples[k].is_outer_loop || loop_samples[k].num_samples == 0)
                continue;
            if (prc_planar_hole_owner(num_loops, loop_samples, k) == o)
                subset[n++] = loop_samples[k];
        }
        /* A region that is a loop of fewer than three distinct points alone (a sliver that has collapsed to a
           line: two coedges that are the same segment, from A to B and from B back to A) has no area and
           nothing to draw. Left in, it fails the triangulation and with it the face and the part. It is
           left out when another region of the face has area; a face with none keeps the failure */
        if (n == 1 && loop_samples[o].num_samples <= 3 && num_real_outer > 0)
            continue;
        code = prc_triangulate_planar_loops(ctx, n, subset,
            &region_verts[r], &region_nv[r], &region_tris[r], &region_nt[r]);
        if (code >= 0)
        {
            total_v += region_nv[r];
            total_t += region_nt[r];
        }
        r++;
    }

    if (code >= 0)
    {
        *verts_out = (prc_vec2 *)prc_calloc(ctx, total_v, sizeof(prc_vec2));
        *triangles_out = (uint32_t *)prc_calloc(ctx, total_t * 3, sizeof(uint32_t));
        if (*verts_out == NULL || *triangles_out == NULL)
        {
            prc_free(ctx, *verts_out);
            prc_free(ctx, *triangles_out);
            *verts_out = NULL;
            *triangles_out = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate joined regions in prc_triangulate_planar_regions\n");
            code = PRC_ERROR_MEMORY;
        }
        else
        {
            for (k = 0; k < r; k++)
            {
                uint32_t i;

                memcpy(*verts_out + pos_v, region_verts[k], region_nv[k] * sizeof(prc_vec2));
                for (i = 0; i < region_nt[k] * 3; i++)
                    (*triangles_out)[pos_t * 3 + i] = region_tris[k][i] + pos_v;
                pos_v += region_nv[k];
                pos_t += region_nt[k];
            }
            *num_verts_out = total_v;
            *num_triangles_out = total_t;
            code = 0;
        }
    }

    for (k = 0; k < num_outer; k++)
    {
        prc_free(ctx, region_verts[k]);
        prc_free(ctx, region_tris[k]);
    }
    prc_free(ctx, region_verts);
    prc_free(ctx, region_nv);
    prc_free(ctx, region_tris);
    prc_free(ctx, region_nt);
    prc_free(ctx, subset);
    return code;
}

/* Whether uv point q lies inside the region a face's loop(s) bound.
   Non-wrapping loops use point-in-polygon nesting (inside an outer loop,
   outside every hole loop); a loop that winds once around a periodic axis
   instead divides the surface along that axis, classified via
   prc_wrapping_loop_side. Multiple loops simply AND together.

   Cost, and a decision not to optimise it (9 December 2026). A call walks every sample of every loop of the face,
   so its cost is the number of loop samples, and the callers below make several calls for each cell or
   triangle that touches the trim. Timed on the large files of the corpus, these scans (this one, the nearest-
   point and the crossing tests below) are 10 to 30 percent of the time of EXACT (301-105-pro-i 32 percent,
   dplp670 10 percent) and under 2 percent of FAST; most of the rest of EXACT is the evaluation of NURBS
   surfaces in the fringe. The one change that was tried: testing each grid vertex once instead of once for each
   of the four cells that share it, which is bit for bit the same result, made the classification of the grid
   3.3 to 3.6 times faster and the whole run 3 to 10 percent faster on large EXACT files (86 of 86 runs
   identical). It was decided that anything more is not worth the added code. If it is wanted: (1) skip a loop whose bounding box in v does not
   reach q.v, before its segments are walked (the same crossing test is then run on the loops that remain);
   (2) a table of the crossings of each grid row, built once for each loop, which gives the same answer if the
   same floating point expression is used for the crossing; (3) a cache of the fringe vertices, which are
   evaluated again for each triangle that shares them. */
static int
prc_point_inside_trimmed_region(uint32_t num_loops, const prc_loop_samples *loop_samples, prc_vec2 q)
{
    uint32_t k;

    for (k = 0; k < num_loops; k++)
    {
        const prc_loop_samples *loop = &loop_samples[k];
        uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;

        /* A loop collapsed to a single point (e.g. a cone's apex) bounds
           zero area -- it can never exclude a grid point, so skip it rather
           than running it through point-in-polygon */
        if (loop->is_point_loop)
            continue;

        if (loop->wind_u != 0 || loop->wind_v != 0)
        {
            uint8_t wrap_axis = (loop->wind_u != 0) ? 0 : 1;
            int32_t wind = wrap_axis ? loop->wind_v : loop->wind_u;

            if (!prc_wrapping_loop_side(loop, wrap_axis, wind, q))
                return 0;
        }
        else if (count >= 3)
        {
            int contains = prc_uv_point_in_polygon(q, count, loop->uv_samples);

            if (loop->is_outer_loop)
            {
                if (!contains)
                    return 0;
            }
            else if (contains)
            {
                return 0;
            }
        }
    }

    return 1;
}

static int32_t
prc_wrap_cell_index(int32_t idx, uint32_t cell_count, uint8_t wraps)
{
    if (wraps)
    {
        int32_t m = (int32_t)cell_count;

        return ((idx % m) + m) % m;
    }
    if (idx < 0 || idx >= (int32_t)cell_count)
        return -1;
    return idx;
}

/* Traces the boundary/boundaries of the "kept" (fully inside) cells of a
   classified regular grid, marching-squares style: any cell edge whose
   neighboring cell is either out of range (a true domain edge) or not kept
   is a boundary edge; those edges are stitched end-to-end into one or more
   closed polylines. Returns each traced polyline as a prc_loop_samples
   (caller owns and must free each entry's uv_samples, and the array itself) */
static int
prc_trace_kept_region_boundaries(prc_context *ctx, const uint8_t *cell_inside,
    uint32_t vertex_samples_u, uint32_t vertex_samples_v, uint8_t wrap_u, uint8_t wrap_v,
    const prc_vec2 *grid_uv, prc_loop_samples **out_loops, uint32_t *out_num_loops)
{
    uint32_t cell_count_u = wrap_u ? vertex_samples_u : (vertex_samples_u - 1);
    uint32_t cell_count_v = wrap_v ? vertex_samples_v : (vertex_samples_v - 1);
    uint32_t num_verts = vertex_samples_u * vertex_samples_v;
    uint32_t i, j, k;
    prc_uint32_pair *edges;
    uint32_t num_edges = 0, edges_cap;
    uint32_t *adj0, *adj1;
    uint8_t *visited;
    prc_loop_samples *loops = NULL;
    uint32_t num_loops = 0, loops_cap = 0;

    edges_cap = cell_count_u * cell_count_v * 4 + 4;
    edges = (prc_uint32_pair *)prc_calloc(ctx, edges_cap, sizeof(prc_uint32_pair));
    if (edges == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate edges in prc_trace_kept_region_boundaries\n");
        return PRC_ERROR_MEMORY;
    }

    for (j = 0; j < cell_count_v; j++)
    {
        for (i = 0; i < cell_count_u; i++)
        {
            uint32_t vnext_i, vnext_j;
            int32_t ni_left, ni_right, nj_below, nj_above;

            if (!cell_inside[j * cell_count_u + i])
                continue;

            vnext_i = (i + 1 == vertex_samples_u && wrap_u) ? 0 : (i + 1);
            vnext_j = (j + 1 == vertex_samples_v && wrap_v) ? 0 : (j + 1);

            nj_below = prc_wrap_cell_index((int32_t)j - 1, cell_count_v, wrap_v);
            if (nj_below < 0 || !cell_inside[(uint32_t)nj_below * cell_count_u + i])
            {
                edges[num_edges].a = j * vertex_samples_u + i;
                edges[num_edges].b = j * vertex_samples_u + vnext_i;
                num_edges++;
            }

            nj_above = prc_wrap_cell_index((int32_t)j + 1, cell_count_v, wrap_v);
            if (nj_above < 0 || !cell_inside[(uint32_t)nj_above * cell_count_u + i])
            {
                edges[num_edges].a = vnext_j * vertex_samples_u + vnext_i;
                edges[num_edges].b = vnext_j * vertex_samples_u + i;
                num_edges++;
            }

            ni_left = prc_wrap_cell_index((int32_t)i - 1, cell_count_u, wrap_u);
            if (ni_left < 0 || !cell_inside[j * cell_count_u + (uint32_t)ni_left])
            {
                edges[num_edges].a = vnext_j * vertex_samples_u + i;
                edges[num_edges].b = j * vertex_samples_u + i;
                num_edges++;
            }

            ni_right = prc_wrap_cell_index((int32_t)i + 1, cell_count_u, wrap_u);
            if (ni_right < 0 || !cell_inside[j * cell_count_u + (uint32_t)ni_right])
            {
                edges[num_edges].a = j * vertex_samples_u + vnext_i;
                edges[num_edges].b = vnext_j * vertex_samples_u + vnext_i;
                num_edges++;
            }
        }
    }

    if (num_edges == 0)
    {
        prc_free(ctx, edges);
        *out_loops = NULL;
        *out_num_loops = 0;
        return 0;
    }

    adj0 = (uint32_t *)prc_calloc(ctx, num_verts, sizeof(uint32_t));
    adj1 = (uint32_t *)prc_calloc(ctx, num_verts, sizeof(uint32_t));
    visited = (uint8_t *)prc_calloc(ctx, num_edges, sizeof(uint8_t));
    if (adj0 == NULL || adj1 == NULL || visited == NULL)
    {
        prc_free(ctx, edges);
        prc_free(ctx, adj0);
        prc_free(ctx, adj1);
        prc_free(ctx, visited);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate adjacency in prc_trace_kept_region_boundaries\n");
        return PRC_ERROR_MEMORY;
    }
    for (k = 0; k < num_verts; k++)
    {
        adj0[k] = (uint32_t)-1;
        adj1[k] = (uint32_t)-1;
    }
    for (k = 0; k < num_edges; k++)
    {
        uint32_t a = edges[k].a, b = edges[k].b;

        if (adj0[a] == (uint32_t)-1)
            adj0[a] = k;
        else
            adj1[a] = k;
        if (adj0[b] == (uint32_t)-1)
            adj0[b] = k;
        else
            adj1[b] = k;
    }

    for (k = 0; k < num_edges; k++)
    {
        uint32_t start, cur_vert, cur_edge;
        prc_vec2 *path = NULL;
        uint32_t path_len = 0, path_cap = 0;

        if (visited[k])
            continue;

        start = edges[k].a;
        cur_vert = edges[k].a;
        cur_edge = k;

        for (;;)
        {
            uint32_t other = (edges[cur_edge].a == cur_vert) ? edges[cur_edge].b : edges[cur_edge].a;
            uint32_t e0, e1, next_edge;

            visited[cur_edge] = 1;

            if (path_len + 1 > path_cap)
            {
                uint32_t new_cap = path_cap ? path_cap * 2 : 16;
                prc_vec2 *new_path = (prc_vec2 *)prc_realloc(ctx, path, new_cap * sizeof(prc_vec2));

                if (new_path == NULL)
                {
                    prc_free(ctx, path);
                    prc_free(ctx, edges);
                    prc_free(ctx, adj0);
                    prc_free(ctx, adj1);
                    prc_free(ctx, visited);
                    prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow traced path in prc_trace_kept_region_boundaries\n");
                    return PRC_ERROR_MEMORY;
                }
                path = new_path;
                path_cap = new_cap;
            }
            path[path_len++] = grid_uv[cur_vert];

            cur_vert = other;
            if (cur_vert == start)
                break;

            e0 = adj0[cur_vert];
            e1 = adj1[cur_vert];
            next_edge = (e0 != cur_edge && !visited[e0]) ? e0 :
                (e1 != (uint32_t)-1 && e1 != cur_edge && !visited[e1]) ? e1 : (uint32_t)-1;
            if (next_edge == (uint32_t)-1)
                break;   /* not a clean manifold boundary; stop this loop early rather than spin forever */
            cur_edge = next_edge;
        }

        if (path_len >= 3)
        {
            if (num_loops + 1 > loops_cap)
            {
                uint32_t new_cap = loops_cap ? loops_cap * 2 : 4;
                prc_loop_samples *new_loops = (prc_loop_samples *)prc_realloc(ctx, loops, new_cap * sizeof(prc_loop_samples));

                if (new_loops == NULL)
                {
                    prc_free(ctx, path);
                    prc_free(ctx, edges);
                    prc_free(ctx, adj0);
                    prc_free(ctx, adj1);
                    prc_free(ctx, visited);
                    prc_free(ctx, loops);
                    prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow traced loops in prc_trace_kept_region_boundaries\n");
                    return PRC_ERROR_MEMORY;
                }
                loops = new_loops;
                loops_cap = new_cap;
            }

            memset(&loops[num_loops], 0, sizeof(prc_loop_samples));
            loops[num_loops].num_samples = path_len + 1;
            loops[num_loops].uv_samples = (prc_vec2 *)prc_calloc(ctx, path_len + 1, sizeof(prc_vec2));
            if (loops[num_loops].uv_samples == NULL)
            {
                prc_free(ctx, path);
                prc_free(ctx, edges);
                prc_free(ctx, adj0);
                prc_free(ctx, adj1);
                prc_free(ctx, visited);
                prc_free(ctx, loops);
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate traced loop uv in prc_trace_kept_region_boundaries\n");
                return PRC_ERROR_MEMORY;
            }
            memcpy(loops[num_loops].uv_samples, path, path_len * sizeof(prc_vec2));
            loops[num_loops].uv_samples[path_len] = path[0];
            num_loops++;
        }

        prc_free(ctx, path);
    }

    prc_free(ctx, edges);
    prc_free(ctx, adj0);
    prc_free(ctx, adj1);
    prc_free(ctx, visited);

    *out_loops = loops;
    *out_num_loops = num_loops;

    return 0;
}

static void
prc_free_loop_array(prc_context *ctx, prc_loop_samples *loops, uint32_t count)
{
    uint32_t k;

    if (loops == NULL)
        return;
    for (k = 0; k < count; k++)
        prc_free(ctx, loops[k].uv_samples);
    prc_free(ctx, loops);
}

/* Assembles the outer boundary for a face whose loop(s) wind around a
   periodic uv axis (wrap_axis: 0 = u, 1 = v) into one flat, ordinary uv
   polygon by cutting a synthetic seam, so it can be handed to the same
   ear-clip machinery used for planar outer loops. Handles the two shapes
   this can take:
     - a single wrapping loop, closed off against the surface's own natural
       domain edge on the other axis (e.g. a cylinder trimmed at one rim
       only, still bounded by the surface's actual v extent on the other
       side)
     - two loops winding oppositely around the same axis, bridged directly
       to each other with no natural domain edge involved (a band trimmed
       by two rims, e.g. the middle section of a cylinder)
   The seam itself becomes a real (if thin) edge of the output mesh, the
   same trade-off the existing hole-bridging code already makes. Caller owns
   and must free outer_loop_out->uv_samples */
static int
prc_build_periodic_outer_loop(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    uint8_t wrap_axis, const prc_surface_sampling_info *sampling_info,
    prc_loop_samples *outer_loop_out)
{
    uint32_t k;
    uint32_t wrap_indices[2];
    uint32_t num_wrap = 0;
    uint32_t count_a;
    prc_vec2 *combined = NULL;
    uint32_t combined_count = 0;

    for (k = 0; k < num_loops; k++)
    {
        int32_t wind = wrap_axis ? loop_samples[k].wind_v : loop_samples[k].wind_u;

        if (wind != 0)
        {
            if (num_wrap >= 2)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "Too many wrapping loops in prc_build_periodic_outer_loop\n");
                return PRC_ERROR_INTERNAL;
            }
            wrap_indices[num_wrap++] = k;
        }
    }

    if (num_wrap == 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "No wrapping loop in prc_build_periodic_outer_loop\n");
        return PRC_ERROR_INTERNAL;
    }

    count_a = (loop_samples[wrap_indices[0]].num_samples > 0) ? (loop_samples[wrap_indices[0]].num_samples - 1) : 0;
    if (count_a < 2)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Degenerate wrapping loop in prc_build_periodic_outer_loop\n");
        return PRC_ERROR_INTERNAL;
    }

    if (num_wrap == 2)
    {
        uint32_t idx_b = wrap_indices[1];
        uint32_t count_b = (loop_samples[idx_b].num_samples > 0) ? (loop_samples[idx_b].num_samples - 1) : 0;
        double a_end_a, a_start_b, shift;
        uint32_t j;

        if (count_b < 2)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Degenerate wrapping loop in prc_build_periodic_outer_loop\n");
            return PRC_ERROR_INTERNAL;
        }

        a_end_a = wrap_axis ? loop_samples[wrap_indices[0]].uv_samples[count_a].y
            : loop_samples[wrap_indices[0]].uv_samples[count_a].x;
        a_start_b = wrap_axis ? loop_samples[idx_b].uv_samples[0].y : loop_samples[idx_b].uv_samples[0].x;
        shift = a_end_a - a_start_b;

        combined_count = count_a + count_b;
        combined = (prc_vec2 *)prc_calloc(ctx, combined_count + 1, sizeof(prc_vec2));
        if (combined == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate combined seam ring in prc_build_periodic_outer_loop\n");
            return PRC_ERROR_INTERNAL;
        }

        for (j = 0; j < count_a; j++)
            combined[j] = loop_samples[wrap_indices[0]].uv_samples[j];

        for (j = 0; j < count_b; j++)
        {
            prc_vec2 p = loop_samples[idx_b].uv_samples[j];

            if (wrap_axis)
                p.y += shift;
            else
                p.x += shift;
            combined[count_a + j] = p;
        }

        /* --- STRAY LINE REMOVAL PATCH ---
           Explicitly close the loop back onto Loop A's starting coordinate
           frame by matching its absolute period position. */
        if (combined_count > 0)
        {
            if (wrap_axis == 0) // Longitude wrapping
            {
                combined[combined_count - 1].x = combined[0].x;
            }
            else // Latitude wrapping
            {
                combined[combined_count - 1].y = combined[0].y;
            }
        }

        /* Explicitly link the duplicate final end cap */
        combined[combined_count] = combined[0];

#if PRC_DEBUG_TESSELLATION_TRACE
        /* === DUAL-WRAP PERIODIC SEAM CLOSURE DIAGNOSTIC === */
        fprintf(stderr, "=== CRITICAL SEAM DEBUG (num_wrap == 2) ===\n");
        fprintf(stderr, "Loop A Total Samples: %u, Loop B Total Samples: %u\n", count_a, count_b);
        fprintf(stderr, "Unroll Offset Shift Value: %.9f\n", shift);
        fprintf(stderr, "Loop A Start Point: (%.9f, %.9f)\n", combined[0].x, combined[0].y);
        fprintf(stderr, "Loop A End Point:   (%.9f, %.9f)\n", combined[count_a - 1].x, combined[count_a - 1].y);
        fprintf(stderr, "Loop B Start (Shifted):  (%.9f, %.9f)\n", combined[count_a].x, combined[count_a].y);
        fprintf(stderr, "Loop B End (Shifted):    (%.9f, %.9f)\n", combined[combined_count - 1].x, combined[combined_count - 1].y);
        fprintf(stderr, "Final Cap Ring Point:    (%.9f, %.9f)\n", combined[combined_count].x, combined[combined_count].y);
        /* ==================================================== */
#endif
    }
    else /* num_wrap == 1: close against the surface's natural domain edge */
    {
        int32_t wind = wrap_axis ? loop_samples[wrap_indices[0]].wind_v : loop_samples[wrap_indices[0]].wind_u;
        double edge_b, a_start, a_end;
        uint32_t j;
        uint8_t have_point_loop_edge = 0;
        double point_loop_edge = 0.0;

        /* A loop degenerated to a single point (e.g. a cone's apex) tells us
           definitively which domain edge the trimmed region closes against
           -- use it directly rather than the orientation-dependent guess
           below, which relies on loop sample direction matching the
           standard B-rep convention; prc_sample_coedge does not yet
           guarantee that (ignores coedge_orientation) */
        for (j = 0; j < num_loops; j++)
        {
            if (loop_samples[j].is_point_loop)
            {
                point_loop_edge = wrap_axis ? loop_samples[j].uv_samples[0].x : loop_samples[j].uv_samples[0].y;
                have_point_loop_edge = 1;
                break;
            }
        }

        /* Interior-on-left convention (walking the loop in its sampled
           direction, material is on the left in the uv plane): travelling
           in the increasing direction on the wrap axis puts the interior on
           the side of the larger-valued domain edge on the other axis, and
           vice versa. Following the fix in #140, prc_sample_coedge honors
           coedge_orientation, making this standard B-rep convention reliable. */
        edge_b = have_point_loop_edge ? point_loop_edge :
            (wind > 0) ? (wrap_axis ? sampling_info->end_u : sampling_info->end_v)
            : (wrap_axis ? sampling_info->start_u : sampling_info->start_v);

        a_start = wrap_axis ? loop_samples[wrap_indices[0]].uv_samples[0].y : loop_samples[wrap_indices[0]].uv_samples[0].x;
        a_end = wrap_axis ? loop_samples[wrap_indices[0]].uv_samples[count_a].y : loop_samples[wrap_indices[0]].uv_samples[count_a].x;

        combined_count = count_a + 2;
        combined = (prc_vec2 *)prc_calloc(ctx, combined_count, sizeof(prc_vec2));
        if (combined == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate combined seam ring in prc_build_periodic_outer_loop\n");
            return PRC_ERROR_MEMORY;
        }

        for (j = 0; j < count_a; j++)
            combined[j] = loop_samples[wrap_indices[0]].uv_samples[j];

        /* The two synthetic corners closing the ring against the domain edge */
        if (wrap_axis)
        {
            combined[count_a].x = edge_b;
            combined[count_a].y = a_end;
            combined[count_a + 1].x = edge_b;
            combined[count_a + 1].y = a_start;
        }
        else
        {
            combined[count_a].x = a_end;
            combined[count_a].y = edge_b;
            combined[count_a + 1].x = a_start;
            combined[count_a + 1].y = edge_b;
        }
    }

    memset(outer_loop_out, 0, sizeof(*outer_loop_out));
    outer_loop_out->num_samples = combined_count + 1;   /* +1 re-duplicates the closing point, matching prc_sample_loop's convention */
    outer_loop_out->uv_samples = (prc_vec2 *)prc_calloc(ctx, outer_loop_out->num_samples, sizeof(prc_vec2));
    if (outer_loop_out->uv_samples == NULL)
    {
        prc_free(ctx, combined);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate outer loop uv_samples in prc_build_periodic_outer_loop\n");
        return PRC_ERROR_MEMORY;
    }
    memcpy(outer_loop_out->uv_samples, combined, combined_count * sizeof(prc_vec2));
    outer_loop_out->uv_samples[combined_count] = combined[0];
    outer_loop_out->is_outer_loop = 1;

    prc_free(ctx, combined);

    return 0;
}

/* A cone's radius is affine in v (radius = base_radius + v*tan(semi_angle)),
   so for fixed u, moving along v traces a straight 3D line (a ruling) all
   the way to the apex -- a straight edge from the apex to any boundary
   sample therefore lies exactly on the surface, with no curvature error.
   When a cone face's only loops are the apex (a single-point loop) and one
   loop winding once around the full circumference, that means a plain fan
   of triangles from the apex to each boundary sample is an exact
   tessellation of the whole face, simpler and more faithful than running it
   through the general grid+clip machinery (which has to treat the apex as
   just another regular-grid row, producing a dense cluster of nearly
   degenerate triangles there).
   The apex vertex is duplicated once per triangle: a true cone's normal
   depends only on u, not v (so it's constant along a whole ruling, and
   evaluating it anywhere on the ruling other than exactly at the apex -
   where the radius is zero and the finite-difference tangent degenerates -
   gives the exact value for that ruling, including at the apex), and each
   fan triangle spans a different u, so sharing one apex vertex/normal
   across all of them would be wrong. Winding/normal convention mirrors
   prc_tessellate_planar_face_from_loops (orientation 1 keeps the loop's own
   sample order, 0 swaps the last two indices) */
/* The loop of a cone cut down to a sector (the apex as a point loop, and the arc of the base circle
   between the two edges that ran to it). When the apex detour was taken out, the arc was left
   closed by a straight jump from its last sample to its first, so the loop reads as a closed polygon
   of zero area in uv (every sample is at one v). This finds the arc: the loop's samples in order
   from the one after that jump, as an open arc in *arc_out (whose arrays are the caller's to free).
   Returns 1 if the loop is such an arc, whether open already (its ends are apart, and it is
   returned as it is, with no arrays allocated) or closed by one jump, and 0 if not. */
int
prc_cone_sector_arc(prc_context *ctx, const prc_loop_samples *loop, prc_loop_samples *arc_out, int *allocated)
{
    uint32_t n = loop->num_samples;
    uint32_t count, i, jump = 0, k;
    double biggest = 0.0, second = 0.0;

    *allocated = 0;
    if (n < 4 || loop->wind_u != 0 || loop->wind_v != 0 || loop->is_point_loop)
        return 0;

    if (prc_vec_dist_between_two_points(loop->samples[0], loop->samples[n - 1]) > VERTEX_COINCIDENCE_TOLERANCE)
    {
        *arc_out = *loop;
        return 1;
    }

    /* Closed: it must lie at one v, and have one jump in u much larger than every other step */
    count = n - 1;
    for (i = 1; i < count; i++)
    {
        if (fabs(loop->uv_samples[i].y - loop->uv_samples[0].y) > 1e-6)
            return 0;
    }
    for (i = 0; i < count; i++)
    {
        /* The loop's own segments, the last one running on to the repeated first sample */
        double step = fabs(loop->uv_samples[i + 1].x - loop->uv_samples[i].x);

        if (step > biggest)
        {
            second = biggest;
            biggest = step;
            jump = i;
        }
        else if (step > second)
        {
            second = step;
        }
    }
    if (biggest <= 4.0 * second)
        return 0;

    memset(arc_out, 0, sizeof *arc_out);
    arc_out->num_samples = count;
    arc_out->samples = (prc_vec3 *)prc_calloc(ctx, count, sizeof(prc_vec3));
    arc_out->uv_samples = (prc_vec2 *)prc_calloc(ctx, count, sizeof(prc_vec2));
    if (arc_out->samples == NULL || arc_out->uv_samples == NULL)
    {
        prc_free(ctx, arc_out->samples);
        prc_free(ctx, arc_out->uv_samples);
        return 0;
    }
    for (k = 0; k < count; k++)
    {
        uint32_t from = (jump + 1 + k) % count;

        arc_out->samples[k] = loop->samples[from];
        arc_out->uv_samples[k] = loop->uv_samples[from];
    }
    *allocated = 1;
    return 1;
}

int
prc_tessellate_cone_apex_fan_face(prc_context *ctx, prc_data *data, uint32_t shell_index,
    uint32_t face_index, uint32_t geom_count, uint8_t orientation,
    surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info,
    const prc_loop_samples *point_loop, const prc_loop_samples *wrap_loop, int open_arc)
{
    /* A loop that goes round the cone repeats its first sample at the end and the fan closes on
       itself. An open arc (a sector of the cone, whose two edges to the apex were taken out as
       the point loop) keeps every sample and the fan stops at the last one */
    uint32_t count = (wrap_loop->num_samples > 0) ? (wrap_loop->num_samples - (open_arc ? 0 : 1)) : 0;
    uint32_t num_fan_triangles = open_arc ? (count > 0 ? count - 1 : 0) : count;
    prc_exact_geom_tess_data *tess_data;
    prc_vec3 apex_position;
    uint32_t i;
    int code;

    if (count < 2)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Degenerate wrapping loop in prc_tessellate_cone_apex_fan_face\n");
        return PRC_ERROR_INTERNAL;
    }

    data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data =
        (prc_exact_geom_tess_data *)prc_calloc(ctx, 1, sizeof(prc_exact_geom_tess_data));
    tess_data = data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data;
    if (tess_data == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data in prc_tessellate_cone_apex_fan_face\n");
        return PRC_ERROR_MEMORY;
    }

    tess_data->number_of_vertices = count * 2;   /* shared boundary ring + one apex copy per triangle */
    tess_data->vertices = (prc_exact_geom_vertex *)prc_calloc(ctx, tess_data->number_of_vertices, sizeof(prc_exact_geom_vertex));
    tess_data->number_of_triangles = num_fan_triangles;
    tess_data->triangles = (uint32_t *)prc_calloc(ctx, num_fan_triangles * 3, sizeof(uint32_t));
    if (tess_data->vertices == NULL || tess_data->triangles == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_tessellate_cone_apex_fan_face\n");
        return PRC_ERROR_MEMORY;
    }

    apex_position = surface_eval_func(ctx, surf_params, point_loop->uv_samples[0].x, point_loop->uv_samples[0].y);

    for (i = 0; i < count; i++)
    {
        prc_vec3 position = surface_eval_func(ctx, surf_params, wrap_loop->uv_samples[i].x, wrap_loop->uv_samples[i].y);
        prc_vec3 normal;
        uint32_t apex_idx = count + i;
        uint32_t i_next = (i + 1 == count) ? 0 : (i + 1);

        code = prc_compute_loop_vertex_normal(ctx, surface_eval_func, surf_params,
            wrap_loop->uv_samples[i].x, wrap_loop->uv_samples[i].y,
            sampling_info->precision_u, sampling_info->precision_v,
            sampling_info, orientation, &normal);
        if (code < 0)
            return code;

        tess_data->vertices[i].position[0] = (float)position.x;
        tess_data->vertices[i].position[1] = (float)position.y;
        tess_data->vertices[i].position[2] = (float)position.z;
        tess_data->vertices[i].normal[0] = (float)normal.x;
        tess_data->vertices[i].normal[1] = (float)normal.y;
        tess_data->vertices[i].normal[2] = (float)normal.z;

        /* This ruling's normal (computed above, away from the degenerate
           apex) is exact for the apex copy too -- a cone's normal is
           constant along the whole ruling from base to apex */
        tess_data->vertices[apex_idx].position[0] = (float)apex_position.x;
        tess_data->vertices[apex_idx].position[1] = (float)apex_position.y;
        tess_data->vertices[apex_idx].position[2] = (float)apex_position.z;
        tess_data->vertices[apex_idx].normal[0] = (float)normal.x;
        tess_data->vertices[apex_idx].normal[1] = (float)normal.y;
        tess_data->vertices[apex_idx].normal[2] = (float)normal.z;

        if (i >= num_fan_triangles)
            continue;   /* the last sample of an open arc starts no triangle */

        if (orientation == 0)
        {
            tess_data->triangles[i * 3 + 0] = apex_idx;
            tess_data->triangles[i * 3 + 1] = i_next;
            tess_data->triangles[i * 3 + 2] = i;
        }
        else
        {
            tess_data->triangles[i * 3 + 0] = apex_idx;
            tess_data->triangles[i * 3 + 1] = i;
            tess_data->triangles[i * 3 + 2] = i_next;
        }
    }

    return 0;
}

/* The point nearest q on the boundary of the loops that bound a trimmed face in uv: each loop that is
   a polygon within one tile of the surface (not a point loop, not one that winds round a periodic
   axis), taken as closed. Returns 0, leaving *nearest alone, if there is no such loop.

   Like prc_point_inside_trimmed_region it walks every segment of every loop for each call: see the note on its
   cost and on what was measured, and the decision not to optimise it, there */
int
prc_nearest_point_on_trim_loops(uint32_t num_loops, const prc_loop_samples *loop_samples, prc_vec2 q,
    prc_vec2 *nearest)
{
    double best = -1.0;
    uint32_t k, i;

    for (k = 0; k < num_loops; k++)
    {
        const prc_loop_samples *loop = &loop_samples[k];
        uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;

        if (loop->is_point_loop || loop->wind_u != 0 || loop->wind_v != 0 || count < 2)
            continue;
        for (i = 0; i < count; i++)
        {
            prc_vec2 a = loop->uv_samples[i];
            prc_vec2 b = loop->uv_samples[(i + 1) % count];
            double dx = b.x - a.x, dy = b.y - a.y;
            double len2 = dx * dx + dy * dy;
            double t = 0.0, px, py, d2;

            if (len2 > 0.0)
            {
                t = ((q.x - a.x) * dx + (q.y - a.y) * dy) / len2;
                if (t < 0.0)
                    t = 0.0;
                else if (t > 1.0)
                    t = 1.0;
            }
            px = a.x + t * dx;
            py = a.y + t * dy;
            d2 = (q.x - px) * (q.x - px) + (q.y - py) * (q.y - py);
            if (best < 0.0 || d2 < best)
            {
                best = d2;
                nearest->x = px;
                nearest->y = py;
            }
        }
    }
    return best >= 0.0;
}

/* Whether v is a multiple of step from origin, to within a small fraction of the step */
static int
prc_on_lattice(double v, double origin, double step)
{
    double q = (v - origin) / step;

    return fabs(q - floor(q + 0.5)) < 1e-9;
}

typedef struct
{
    int64_t qu, qv;
    uint32_t index;
} prc_weld_key;

static int
prc_weld_key_cmp(const void *x, const void *y)
{
    const prc_weld_key *a = (const prc_weld_key *)x, *b = (const prc_weld_key *)y;

    if (a->qu != b->qu)
        return a->qu < b->qu ? -1 : 1;
    if (a->qv != b->qv)
        return a->qv < b->qv ? -1 : 1;
    return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

/* Puts every fringe vertex that is within tol_u, tol_v of another on the same uv, so that the thin or
   empty triangles a cut leaves where it passes next to a corner lose their area and can be dropped.
   A cluster takes the uv of a vertex on the lattice of the grid's cells split down to 2^-depth (the
   corners and midpoints that neighbouring cells share exactly), else of its first vertex. Two passes,
   the second on a grid shifted by half a tolerance, for clusters that straddle a boundary of the first.
   Returns how many vertices moved */
uint32_t
prc_weld_fringe_vertices(prc_context *ctx, prc_vec2 *verts, uint32_t num_verts, prc_vec2 lattice_origin, double step_u,
    double step_v, double tol_u, double tol_v)
{
    prc_weld_key *keys;
    uint32_t pass, i, j, moved = 0;

    if (num_verts < 2 || tol_u <= 0.0 || tol_v <= 0.0)
        return 0;
    keys = (prc_weld_key *)prc_malloc(ctx, (size_t)num_verts * sizeof(prc_weld_key));
    if (keys == NULL)
        return 0;
    for (pass = 0; pass < 2; pass++)
    {
        double off = pass == 0 ? 0.0 : 0.5;

        for (i = 0; i < num_verts; i++)
        {
            keys[i].qu = (int64_t)floor(verts[i].x / tol_u + off);
            keys[i].qv = (int64_t)floor(verts[i].y / tol_v + off);
            keys[i].index = i;
        }
        qsort(keys, num_verts, sizeof(prc_weld_key), prc_weld_key_cmp);
        for (i = 0; i < num_verts; i = j)
        {
            uint32_t rep = keys[i].index;
            int rep_on_lattice = 0;

            for (j = i; j < num_verts && keys[j].qu == keys[i].qu && keys[j].qv == keys[i].qv; j++)
            {
                uint32_t vi = keys[j].index;

                if (!rep_on_lattice && prc_on_lattice(verts[vi].x, lattice_origin.x, step_u) &&
                    prc_on_lattice(verts[vi].y, lattice_origin.y, step_v))
                {
                    rep = vi;
                    rep_on_lattice = 1;
                }
            }
            if (j - i > 1)
            {
                prc_vec2 target = verts[rep];
                uint32_t m;

                for (m = i; m < j; m++)
                {
                    uint32_t vi = keys[m].index;

                    if (verts[vi].x != target.x || verts[vi].y != target.y)
                    {
                        verts[vi] = target;
                        moved++;
                    }
                }
            }
        }
    }
    prc_free(ctx, keys);
    return moved;
}

static int
prc_fringe_append_triangle(prc_context *ctx, prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap)
{
    if (*out_num_verts + 3 > *out_verts_cap)
    {
        uint32_t new_cap = (*out_verts_cap == 0) ? 64 : (*out_verts_cap * 2);
        prc_vec2 *new_verts;

        while (new_cap < *out_num_verts + 3)
            new_cap *= 2;
        new_verts = (prc_vec2 *)prc_realloc(ctx, *out_verts, new_cap * sizeof(prc_vec2));
        if (new_verts == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow vertices in prc_subdivide_trim_boundary_triangle\n");
            return PRC_ERROR_MEMORY;
        }
        *out_verts = new_verts;
        *out_verts_cap = new_cap;
    }
    if (*out_num_triangles + 1 > *out_tris_cap)
    {
        uint32_t new_cap = (*out_tris_cap == 0) ? 32 : (*out_tris_cap * 2);
        uint32_t *new_tris = (uint32_t *)prc_realloc(ctx, *out_tris, new_cap * 3 * sizeof(uint32_t));

        if (new_tris == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow triangles in prc_subdivide_trim_boundary_triangle\n");
            return PRC_ERROR_MEMORY;
        }
        *out_tris = new_tris;
        *out_tris_cap = new_cap;
    }

    (*out_verts)[*out_num_verts + 0] = uv0;
    (*out_verts)[*out_num_verts + 1] = uv1;
    (*out_verts)[*out_num_verts + 2] = uv2;
    (*out_tris)[*out_num_triangles * 3 + 0] = *out_num_verts + 0;
    (*out_tris)[*out_num_triangles * 3 + 1] = *out_num_verts + 1;
    (*out_tris)[*out_num_triangles * 3 + 2] = *out_num_verts + 2;
    *out_num_verts += 3;
    *out_num_triangles += 1;
    return 0;
}

static double
prc_uv_triangle_signed_area(prc_vec2 a, prc_vec2 b, prc_vec2 c)
{
    return 0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
}

static int
prc_uv_segments_cross(prc_vec2 a, prc_vec2 b, prc_vec2 c, prc_vec2 d)
{
    double d1 = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    double d2 = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
    double d3 = (d.x - c.x) * (a.y - c.y) - (d.y - c.y) * (a.x - c.x);
    double d4 = (d.x - c.x) * (b.y - c.y) - (d.y - c.y) * (b.x - c.x);

    return ((d1 > 0.0) != (d2 > 0.0)) && ((d3 > 0.0) != (d4 > 0.0));
}

/* How the polygon loops of a trimmed face pass through uv triangle t0 t1 t2: 0 if not at all, 1 if
   one straight segment of one loop crosses it and no loop point lies inside it (that segment is
   then in *seg_a, *seg_b), 2 otherwise (more
   than one segment crosses it, or a loop point lies inside it). Corners alone can miss a loop: a
   triangle whose corners are all outside the region may still hold part of it, and one whose
   corners are all inside may hold a hole.

   Like prc_point_inside_trimmed_region it tests every segment of every loop for each triangle that has a
   corner outside the region or touches the trim: see the note on its cost and on what was measured, and the
   decision not to optimise it, there */
static int
prc_trim_loops_cross_triangle(uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 t0, prc_vec2 t1, prc_vec2 t2, prc_vec2 *seg_a, prc_vec2 *seg_b)
{
    double min_x = t0.x, max_x = t0.x, min_y = t0.y, max_y = t0.y;
    double area = (t1.x - t0.x) * (t2.y - t0.y) - (t2.x - t0.x) * (t1.y - t0.y);
    uint32_t k, i, crossing = 0;

    if (t1.x < min_x) min_x = t1.x;
    if (t1.x > max_x) max_x = t1.x;
    if (t2.x < min_x) min_x = t2.x;
    if (t2.x > max_x) max_x = t2.x;
    if (t1.y < min_y) min_y = t1.y;
    if (t1.y > max_y) max_y = t1.y;
    if (t2.y < min_y) min_y = t2.y;
    if (t2.y > max_y) max_y = t2.y;

    for (k = 0; k < num_loops; k++)
    {
        const prc_loop_samples *loop = &loop_samples[k];
        uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;

        if (loop->is_point_loop || loop->wind_u != 0 || loop->wind_v != 0 || count < 2)
            continue;
        for (i = 0; i < count; i++)
        {
            prc_vec2 a = loop->uv_samples[i];
            prc_vec2 b = loop->uv_samples[(i + 1) % count];

            if ((a.x < min_x && b.x < min_x) || (a.x > max_x && b.x > max_x) ||
                (a.y < min_y && b.y < min_y) || (a.y > max_y && b.y > max_y))
                continue;
            if (area != 0.0)
            {
                double w0 = ((t1.x - a.x) * (t2.y - a.y) - (t2.x - a.x) * (t1.y - a.y)) / area;
                double w1 = ((t2.x - a.x) * (t0.y - a.y) - (t0.x - a.x) * (t2.y - a.y)) / area;
                double w2 = 1.0 - w0 - w1;

                if (w0 > 0.0 && w1 > 0.0 && w2 > 0.0)
                    return 2;
            }
            if (prc_uv_segments_cross(a, b, t0, t1) || prc_uv_segments_cross(a, b, t1, t2) ||
                prc_uv_segments_cross(a, b, t2, t0))
            {
                if (++crossing > 1)
                    return 2;
                *seg_a = a;
                *seg_b = b;
            }
        }
    }
    return (int)crossing;
}

/* Exact clipping of a uv triangle against one chain of loop segments: the helpers of
   prc_subdivide_trim_boundary_triangle_impl when the quality level asks for it
   (prc_exact_geom_params.trim_boundary_exact_clip). */

static double
prc_trim_clip_cross(prc_vec2 o, prc_vec2 a, prc_vec2 b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

/* The part of segment a-b inside the triangle tri (orientation s: +1 counter-clockwise, -1 clockwise) as the
   parameters *t0..*t1 along it; 0 if it has none (or only a point) */
static int
prc_trim_clip_segment(prc_vec2 a, prc_vec2 b, const prc_vec2 *tri, double s, double *t0, double *t1)
{
    double lo = 0.0, hi = 1.0;
    int k;

    for (k = 0; k < 3; k++)
    {
        prc_vec2 p = tri[k], q = tri[(k + 1) % 3];
        double fa = s * prc_trim_clip_cross(p, q, a), fb = s * prc_trim_clip_cross(p, q, b);

        if (fa < 0.0 && fb < 0.0)
            return 0;
        if (fa < 0.0)
        {
            double t = fa / (fa - fb);

            if (t > lo)
                lo = t;
        }
        else if (fb < 0.0)
        {
            double t = fa / (fa - fb);

            if (t < hi)
                hi = t;
        }
        if (lo >= hi)
            return 0;
    }
    *t0 = lo;
    *t1 = hi;
    return (hi - lo) > 1e-12;
}

/* The edge of the triangle that pt lies on within tol (and how far along it, 0..1), or -1 if on none */
static int
prc_trim_clip_edge_of(const prc_vec2 *tri, prc_vec2 pt, double tol, double *param)
{
    int k, best = -1;
    double best_d = 1e300;

    for (k = 0; k < 3; k++)
    {
        prc_vec2 p = tri[k], q = tri[(k + 1) % 3];
        double ex = q.x - p.x, ey = q.y - p.y, ll = ex * ex + ey * ey, t, dx, dy, d;

        t = (ll > 0.0) ? ((pt.x - p.x) * ex + (pt.y - p.y) * ey) / ll : 0.0;
        if (t < 0.0)
            t = 0.0;
        if (t > 1.0)
            t = 1.0;
        dx = pt.x - (p.x + t * ex);
        dy = pt.y - (p.y + t * ey);
        d = sqrt(dx * dx + dy * dy);
        if (d < best_d)
        {
            best_d = d;
            best = k;
            *param = t;
        }
    }
    return best_d <= tol ? best : -1;
}

#define PRC_TRIM_CLIP_MAX_POLY 64

/* Ear clipping of a simple polygon of orientation s into at most max_tris triangles, written as corner
   indices (3 per triangle) to out. A corner that is collinear with its neighbours (within eps) is dropped
   without a triangle. Returns the number of triangles, or -1 if the polygon cannot be clipped (no ear) */
static int
prc_trim_clip_ear_clip(const prc_vec2 *poly, int n, double s, double eps, int *out, int max_tris)
{
    int idx[PRC_TRIM_CLIP_MAX_POLY], cnt = n, ntri = 0, guard = 0, i, j;

    if (n < 3 || n > PRC_TRIM_CLIP_MAX_POLY)
        return -1;
    for (i = 0; i < n; i++)
        idx[i] = i;
    while (cnt > 3 && guard++ < 8 * PRC_TRIM_CLIP_MAX_POLY)
    {
        int found = 0;

        for (i = 0; i < cnt && !found; i++)
        {
            int ip = idx[(i + cnt - 1) % cnt], ic = idx[i], in = idx[(i + 1) % cnt];
            double c = s * prc_trim_clip_cross(poly[ip], poly[ic], poly[in]);
            int ok = 1;

            if (c <= eps)
            {
                if (c >= -eps)
                {
                    for (j = i; j + 1 < cnt; j++)
                        idx[j] = idx[j + 1];
                    cnt--;
                    found = 1;
                }
                continue;
            }
            for (j = 0; j < cnt && ok; j++)
            {
                int ij = idx[j];

                if (ij == ip || ij == ic || ij == in)
                    continue;
                if (s * prc_trim_clip_cross(poly[ip], poly[ic], poly[ij]) > eps &&
                    s * prc_trim_clip_cross(poly[ic], poly[in], poly[ij]) > eps &&
                    s * prc_trim_clip_cross(poly[in], poly[ip], poly[ij]) > eps)
                    ok = 0;
            }
            if (ok)
            {
                if (ntri >= max_tris)
                    return -1;
                out[ntri * 3 + 0] = ip;
                out[ntri * 3 + 1] = ic;
                out[ntri * 3 + 2] = in;
                ntri++;
                for (j = i; j + 1 < cnt; j++)
                    idx[j] = idx[j + 1];
                cnt--;
                found = 1;
            }
        }
        if (!found)
            return -1;
    }
    if (cnt == 3)
    {
        if (s * prc_trim_clip_cross(poly[idx[0]], poly[idx[1]], poly[idx[2]]) > eps)
        {
            if (ntri >= max_tris)
                return -1;
            out[ntri * 3 + 0] = idx[0];
            out[ntri * 3 + 1] = idx[1];
            out[ntri * 3 + 2] = idx[2];
            ntri++;
        }
    }
    return ntri;
}

static double
prc_trim_clip_poly_area2(const prc_vec2 *p, int n)
{
    double a = 0.0;
    int i;

    for (i = 0; i < n; i++)
        a += p[i].x * p[(i + 1) % n].y - p[(i + 1) % n].x * p[i].y;
    return a;
}

/* Reverses poly in place if its orientation is not that of s */
static void
prc_trim_clip_orient(prc_vec2 *poly, int n, double s)
{
    int i;

    if ((prc_trim_clip_poly_area2(poly, n) > 0.0) == (s > 0.0))
        return;
    for (i = 0; i < n / 2; i++)
    {
        prc_vec2 t = poly[i];

        poly[i] = poly[n - 1 - i];
        poly[n - 1 - i] = t;
    }
}

/* A loop that lies wholly inside the triangle, with no other loop in it and the triangle's three corners outside
   the region: the region inside the triangle is the loop's own polygon. Appends it, ear clipped with the
   triangle's orientation, and sets *done to 1. (A hole inside the triangle, or a loop that is not the region's
   outer boundary, is left to the caller: the triangle is then not a polygon of one boundary.) */
static int
prc_trim_clip_whole_loop(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples, uint32_t loop_index,
    const prc_vec2 *tri, double s, double eps,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap, int *done)
{
    const prc_loop_samples *loop = &loop_samples[loop_index];
    uint32_t count = loop->num_samples - 1, li, si;
    prc_vec2 poly[PRC_TRIM_CLIP_MAX_POLY];
    int tris_idx[3 * PRC_TRIM_CLIP_MAX_POLY];
    int nt, i, k;

    if (!loop->is_outer_loop || count < 3 || count > PRC_TRIM_CLIP_MAX_POLY)
        return 0;
    for (k = 0; k < 3; k++)
        if (prc_point_inside_trimmed_region(num_loops, loop_samples, tri[k]))
            return 0;
    /* nothing else may touch the triangle */
    for (li = 0; li < num_loops; li++)
    {
        const prc_loop_samples *other = &loop_samples[li];
        uint32_t other_count = (other->num_samples > 0) ? (other->num_samples - 1) : 0;

        if (li == loop_index || other->is_point_loop || other->wind_u != 0 || other->wind_v != 0 || other_count < 2)
            continue;
        for (si = 0; si < other_count; si++)
        {
            double t0, t1;

            if (prc_trim_clip_segment(other->uv_samples[si], other->uv_samples[(si + 1) % other_count], tri, s, &t0, &t1))
                return 0;
        }
    }
    for (i = 0; i < (int)count; i++)
        poly[i] = loop->uv_samples[i];
    prc_trim_clip_orient(poly, (int)count, s);
    nt = prc_trim_clip_ear_clip(poly, (int)count, s, eps, tris_idx, PRC_TRIM_CLIP_MAX_POLY);
    if (nt <= 0)
        return 0;
    for (i = 0; i < nt; i++)
    {
        int code = prc_fringe_append_triangle(ctx, poly[tris_idx[i * 3]], poly[tris_idx[i * 3 + 1]], poly[tris_idx[i * 3 + 2]],
            out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);

        if (code < 0)
            return code;
    }
    *done = 1;
    return 0;
}

/* One chain of consecutive loop segments (and no other part of any loop) passes through the triangle,
   entering through one of its edges and leaving through one: the part of the triangle inside the trimmed
   region is then the polygon made by the chain and the triangle's own boundary, on the side the region
   is. Appends it, ear clipped with the triangle's orientation, and sets *done to 1. When the loops pass
   through the triangle any other way (a second chain, a chain that starts or ends inside it, one that touches
   a corner) nothing is appended and *done stays 0: the caller splits the triangle instead. A loop wholly
   inside it is the other case it takes (prc_trim_clip_whole_loop). */
static int
prc_trim_clip_single_chain(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap, int *done)
{
    prc_vec2 tri[3], chain[PRC_TRIM_CLIP_MAX_POLY], poly1[PRC_TRIM_CLIP_MAX_POLY], poly2[PRC_TRIM_CLIP_MAX_POLY];
    double area = prc_uv_triangle_signed_area(uv0, uv1, uv2), s, scale, tol, eps, tx = 0.0, ty = 0.0;
    double first_t0 = 0.0, last_t1 = 0.0;
    int tris_idx[3 * PRC_TRIM_CLIP_MAX_POLY];
    int nchain = 0, runs = 0, run_len = 0, ex, ey, n1 = 0, n2 = 0, k, i, nt, pick, nc;
    uint32_t run_loop = 0, run_first = 0, li, si;

    *done = 0;
    if (area == 0.0)
        return 0;
    s = (area > 0.0) ? 1.0 : -1.0;
    tri[0] = uv0;
    tri[1] = uv1;
    tri[2] = uv2;
    scale = fabs(uv1.x - uv0.x) + fabs(uv1.y - uv0.y) + fabs(uv2.x - uv0.x) + fabs(uv2.y - uv0.y);
    tol = 1e-9 * scale;
    eps = 1e-14 * scale * scale;

    /* Find the runs of consecutive segments that cut the triangle, loop by loop, starting each loop at a
       segment that does not, so that a run is never split by the loop's start */
    for (li = 0; li < num_loops; li++)
    {
        const prc_loop_samples *loop = &loop_samples[li];
        uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;
        uint32_t start = 0, steps;
        int found_start = 0, any = 0, in_run = 0, prev_t1_ok = 0;
        double t0, t1;

        if (loop->is_point_loop || loop->wind_u != 0 || loop->wind_v != 0 || count < 2)
            continue;
        for (si = 0; si < count; si++)
        {
            if (prc_trim_clip_segment(loop->uv_samples[si], loop->uv_samples[(si + 1) % count], tri, s, &t0, &t1))
                any = 1;
            else if (!found_start)
            {
                found_start = 1;
                start = si;
            }
        }
        if (!any)
            continue;
        if (!found_start)
        {
            /* every segment cuts it: the loop surrounds the triangle, fills it, or lies wholly inside it. Inside
               it, with the corners outside the region, the loop is the region. */
            int wholly_inside = 1;

            for (si = 0; si < count && wholly_inside; si++)
            {
                prc_trim_clip_segment(loop->uv_samples[si], loop->uv_samples[(si + 1) % count], tri, s, &t0, &t1);
                if (t0 > 1e-12 || t1 < 1.0 - 1e-12)
                    wholly_inside = 0;
            }
            if (wholly_inside)
                return prc_trim_clip_whole_loop(ctx, num_loops, loop_samples, li, tri, s, eps,
                    out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, done);
            return 0;
        }
        for (steps = 1; steps <= count; steps++)
        {
            uint32_t sj = (start + steps) % count;
            int hit = prc_trim_clip_segment(loop->uv_samples[sj], loop->uv_samples[(sj + 1) % count], tri, s, &t0, &t1);

            if (!hit)
            {
                in_run = 0;
                continue;
            }
            if (!in_run)
            {
                if (runs >= 1)
                    return 0;   /* a second chain */
                runs++;
                in_run = 1;
                run_loop = li;
                run_first = sj;
                run_len = 0;
                first_t0 = t0;
                prev_t1_ok = 1;
            }
            else if (!prev_t1_ok || t0 > 1e-12)
                return 0;       /* the chain leaves the triangle and comes back */
            prev_t1_ok = (t1 >= 1.0 - 1e-12);
            last_t1 = t1;
            run_len++;
            if (run_len > PRC_TRIM_CLIP_MAX_POLY - 4)
                return 0;
        }
    }
    if (runs != 1 || run_len < 1 || first_t0 <= 1e-12 || last_t1 >= 1.0 - 1e-12)
        return 0;
    {
        const prc_loop_samples *loop = &loop_samples[run_loop];
        uint32_t count = loop->num_samples - 1;
        uint32_t last = (run_first + (uint32_t)run_len - 1) % count;
        prc_vec2 a = loop->uv_samples[run_first], b = loop->uv_samples[(run_first + 1) % count];

        chain[nchain].x = a.x + first_t0 * (b.x - a.x);
        chain[nchain].y = a.y + first_t0 * (b.y - a.y);
        nchain++;
        for (k = 1; k < run_len; k++)
            chain[nchain++] = loop->uv_samples[(run_first + (uint32_t)k) % count];
        a = loop->uv_samples[last];
        b = loop->uv_samples[(last + 1) % count];
        chain[nchain].x = a.x + last_t1 * (b.x - a.x);
        chain[nchain].y = a.y + last_t1 * (b.y - a.y);
        nchain++;
    }
    ey = prc_trim_clip_edge_of(tri, chain[0], tol * 100.0, &ty);            /* where the chain enters */
    ex = prc_trim_clip_edge_of(tri, chain[nchain - 1], tol * 100.0, &tx);   /* where it leaves */
    if (ex < 0 || ey < 0)
        return 0;

    /* Polygon 1: the chain, then round the triangle forward from where it leaves to where it entered.
       Polygon 2: the chain, then round the other way. One of them is the part inside the region. */
    for (i = 0; i < nchain; i++)
    {
        poly1[n1++] = chain[i];
        poly2[n2++] = chain[i];
    }
    if (ex == ey)
        nc = (ty >= tx) ? 0 : 3;
    else
        nc = ((ey - ex - 1 + 3) % 3) + 1;
    for (k = 0; k < nc; k++)
        poly1[n1++] = tri[(ex + 1 + k) % 3];
    if (ex == ey)
        nc = (ty <= tx) ? 0 : 3;
    else
        nc = ((ex - (ey + 1) + 3) % 3) + 1;
    for (k = 0; k < nc; k++)
        poly2[n2++] = tri[((ex - k) % 3 + 3) % 3];
    prc_trim_clip_orient(poly1, n1, s);
    prc_trim_clip_orient(poly2, n2, s);

    nt = prc_trim_clip_ear_clip(poly1, n1, s, eps, tris_idx, PRC_TRIM_CLIP_MAX_POLY);
    if (nt < 0)
        return 0;
    pick = 2;
    if (nt > 0)
    {
        /* The region boundary inside the triangle is only the chain, so polygon 1 is wholly inside the
           region or wholly outside it: ask about the centre of its largest triangle */
        double best = -1.0;
        int bi = 0;
        prc_vec2 c;

        for (i = 0; i < nt; i++)
        {
            double ar = fabs(prc_trim_clip_cross(poly1[tris_idx[i * 3]], poly1[tris_idx[i * 3 + 1]], poly1[tris_idx[i * 3 + 2]]));

            if (ar > best)
            {
                best = ar;
                bi = i;
            }
        }
        c.x = (poly1[tris_idx[bi * 3]].x + poly1[tris_idx[bi * 3 + 1]].x + poly1[tris_idx[bi * 3 + 2]].x) / 3.0;
        c.y = (poly1[tris_idx[bi * 3]].y + poly1[tris_idx[bi * 3 + 1]].y + poly1[tris_idx[bi * 3 + 2]].y) / 3.0;
        if (prc_point_inside_trimmed_region(num_loops, loop_samples, c))
            pick = 1;
    }
    if (pick == 2)
    {
        nt = prc_trim_clip_ear_clip(poly2, n2, s, eps, tris_idx, PRC_TRIM_CLIP_MAX_POLY);
        if (nt < 0)
            return 0;
    }
    for (i = 0; i < nt; i++)
    {
        const prc_vec2 *pp = (pick == 1) ? poly1 : poly2;
        int code = prc_fringe_append_triangle(ctx, pp[tris_idx[i * 3]], pp[tris_idx[i * 3 + 1]], pp[tris_idx[i * 3 + 2]],
            out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);

        if (code < 0)
            return code;
    }
    *done = 1;
    return 0;
}

/* How many levels past trim_boundary_max_depth a piece is split while a loop still passes through it with all of its
   corners on one side, or with more than one chain of segments. A slot or a hole narrower than the pieces of the
   chosen depth is otherwise bridged (the piece is kept whole), or its corners are moved onto the loops, which leaves
   a fold across it. Only the pieces a loop crosses are split again. */
#define PRC_TRIM_EXTRA_DEPTH 1

/* Fills the part of a uv-space triangle that lies inside the trimmed region. Used for the grid cells
   the trim boundary crosses, on surfaces whose loops are mapped to uv numerically (NURBS/Blend02).
   The triangle is split at the midpoints of its edges into four, and only the pieces the boundary
   crosses (some corners inside the region, some outside) are split again, so the pieces keep the
   shape of the first and get smaller along the boundary. A piece wholly inside is kept. A piece
   that one straight segment of a loop crosses, with no loop point inside it, is cut along that
   segment, so the edge of the face lies on the trim curve rather than following the edges of
   whole pieces (a staircase), and pieces get only as small as the spacing of the loop's points. A
   piece the loop still crosses in more than one segment at max_depth has its outside corners
   moved to the nearest point of the loops. A piece whose corners are all on one side is kept whole or dropped
   whole, unless a loop passes through it (prc_trim_loops_cross_triangle), when it is split again
   above max_depth. No edge joins two distant loop points, so a noisy projected loop point cannot
   make a long spike. With exact_clip set, a piece that one chain of consecutive loop segments crosses (a loop
   corner may lie inside it) is cut out exactly, whatever the depth (prc_trim_clip_single_chain), which
   removes the hole where a piece with all its corners on one side was dropped and the fold where outside
   corners were moved onto the loops */
static int
prc_subdivide_trim_boundary_triangle_impl(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t depth, uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap, uint32_t exact_clip)
{
    int in0, in1, in2;
    prc_vec2 m01, m12, m20, seg_a, seg_b;
    int code;

    in0 = prc_point_inside_trimmed_region(num_loops, loop_samples, uv0);
    in1 = prc_point_inside_trimmed_region(num_loops, loop_samples, uv1);
    in2 = prc_point_inside_trimmed_region(num_loops, loop_samples, uv2);

    if (exact_clip && prc_trim_loops_cross_triangle(num_loops, loop_samples, uv0, uv1, uv2, &seg_a, &seg_b) == 2)
    {
        /* The loops pass through this piece in more than one segment, or with a corner inside it: where that is
           one chain, cut the piece exactly and stop, whatever the depth */
        int done = 0;

        code = prc_trim_clip_single_chain(ctx, num_loops, loop_samples, uv0, uv1, uv2,
            out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, &done);
        if (code < 0)
            return code;
        if (done)
            return 0;
    }

    if (in0 == in1 && in1 == in2)
    {
        /* All corners on one side: the whole triangle is, unless a loop passes through it */
        if (depth >= max_depth + PRC_TRIM_EXTRA_DEPTH ||
            prc_trim_loops_cross_triangle(num_loops, loop_samples, uv0, uv1, uv2, &seg_a, &seg_b) == 0)
        {
            if (!in0)
                return 0;
            return prc_fringe_append_triangle(ctx, uv0, uv1, uv2,
                out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);
        }
    }
    else if (prc_trim_loops_cross_triangle(num_loops, loop_samples, uv0, uv1, uv2, &seg_a, &seg_b) == 1)
    {
        /* One straight segment of a loop crosses the triangle: the part inside is the triangle cut
           by that segment's line, on the side of the inside corners, a polygon of 3 or 4 corners */
        prc_vec2 tri[3], poly[4];
        int inside_corner[3];
        double side[3], keep_sign;
        uint32_t n = 0, a, b;

        tri[0] = uv0; tri[1] = uv1; tri[2] = uv2;
        inside_corner[0] = in0; inside_corner[1] = in1; inside_corner[2] = in2;
        for (a = 0; a < 3; a++)
            side[a] = (seg_b.x - seg_a.x) * (tri[a].y - seg_a.y) - (seg_b.y - seg_a.y) * (tri[a].x - seg_a.x);
        keep_sign = 0.0;
        for (a = 0; a < 3; a++)
        {
            if (inside_corner[a] && side[a] != 0.0)
            {
                keep_sign = (side[a] > 0.0) ? 1.0 : -1.0;
                break;
            }
        }
        if (keep_sign == 0.0)
            return 0;
        for (a = 0; a < 3; a++)
        {
            double sa = side[a] * keep_sign, sb;

            b = (a + 1) % 3;
            sb = side[b] * keep_sign;
            if (sa >= 0.0 && n < 4)
                poly[n++] = tri[a];
            if (((sa > 0.0 && sb < 0.0) || (sa < 0.0 && sb > 0.0)) && n < 4)
            {
                double t = sa / (sa - sb);

                poly[n].x = tri[a].x + t * (tri[b].x - tri[a].x);
                poly[n].y = tri[a].y + t * (tri[b].y - tri[a].y);
                n++;
            }
        }
        for (a = 1; a + 1 < n; a++)
        {
            code = prc_fringe_append_triangle(ctx, poly[0], poly[a], poly[a + 1],
                out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);
            if (code < 0)
                return code;
        }
        return 0;
    }
    else if (depth >= max_depth + PRC_TRIM_EXTRA_DEPTH)
    {
        /* Still more than one segment of loop at max_depth: move the outside corners onto it */
        prc_vec2 s0 = uv0, s1 = uv1, s2 = uv2;
        double area = prc_uv_triangle_signed_area(uv0, uv1, uv2);
        double snapped;

        if (!in0)
            prc_nearest_point_on_trim_loops(num_loops, loop_samples, uv0, &s0);
        if (!in1)
            prc_nearest_point_on_trim_loops(num_loops, loop_samples, uv1, &s1);
        if (!in2)
            prc_nearest_point_on_trim_loops(num_loops, loop_samples, uv2, &s2);

        /* Two corners moved onto one point of the loop, or past each other, leave nothing to fill */
        snapped = prc_uv_triangle_signed_area(s0, s1, s2);
        if (area == 0.0 || snapped / area <= 1e-9)
            return 0;
        return prc_fringe_append_triangle(ctx, s0, s1, s2,
            out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap);
    }

    m01.x = 0.5 * (uv0.x + uv1.x);
    m01.y = 0.5 * (uv0.y + uv1.y);
    m12.x = 0.5 * (uv1.x + uv2.x);
    m12.y = 0.5 * (uv1.y + uv2.y);
    m20.x = 0.5 * (uv2.x + uv0.x);
    m20.y = 0.5 * (uv2.y + uv0.y);

    code = prc_subdivide_trim_boundary_triangle_impl(ctx, num_loops, loop_samples, uv0, m01, m20, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, exact_clip);
    if (code < 0)
        return code;
    code = prc_subdivide_trim_boundary_triangle_impl(ctx, num_loops, loop_samples, m01, uv1, m12, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, exact_clip);
    if (code < 0)
        return code;
    code = prc_subdivide_trim_boundary_triangle_impl(ctx, num_loops, loop_samples, m20, m12, uv2, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, exact_clip);
    if (code < 0)
        return code;
    return prc_subdivide_trim_boundary_triangle_impl(ctx, num_loops, loop_samples, m01, m12, m20, depth + 1, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, exact_clip);
}

int
prc_subdivide_trim_boundary_triangle_ex(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t depth, uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap, uint32_t exact_clip)
{
    return prc_subdivide_trim_boundary_triangle_impl(ctx, num_loops, loop_samples, uv0, uv1, uv2, depth, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, exact_clip);
}

int
prc_subdivide_trim_boundary_triangle(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t depth, uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap)
{
    return prc_subdivide_trim_boundary_triangle_impl(ctx, num_loops, loop_samples, uv0, uv1, uv2, depth, max_depth,
        out_verts, out_num_verts, out_verts_cap, out_tris, out_num_triangles, out_tris_cap, 0);
}

/* Evaluates the loop's curve coordinate b(a) at query coordinate q along
   wrap_axis (0 = u wraps, returns v; 1 = v wraps, returns u). */
   static double
       prc_eval_wrapping_loop_curve(const prc_loop_samples *loop, uint8_t wrap_axis, prc_vec2 q)
   {
       uint32_t count = (loop->num_samples > 0) ? (loop->num_samples - 1) : 0;
       double a_first, a_last, period, mid, qa, qa_shifted;
       uint32_t i;

       if (count < 2)
           return wrap_axis ? q.x : q.y;

       a_first = wrap_axis ? loop->uv_samples[0].y : loop->uv_samples[0].x;
       a_last = wrap_axis ? loop->uv_samples[count].y : loop->uv_samples[count].x;
       period = fabs(a_last - a_first);
       if (period <= 0.0)
           return wrap_axis ? loop->uv_samples[0].x : loop->uv_samples[0].y;

       mid = (a_first + a_last) / 2.0;
       qa = wrap_axis ? q.y : q.x;
       qa_shifted = qa + period * (double)lround((mid - qa) / period);

       for (i = 0; i < count; i++)
       {
           double ai = wrap_axis ? loop->uv_samples[i].y : loop->uv_samples[i].x;
           double bi = wrap_axis ? loop->uv_samples[i].x : loop->uv_samples[i].y;
           double ai1 = wrap_axis ? loop->uv_samples[i + 1].y : loop->uv_samples[i + 1].x;
           double bi1 = wrap_axis ? loop->uv_samples[i + 1].x : loop->uv_samples[i + 1].y;

           if ((ai <= qa_shifted && qa_shifted <= ai1) || (ai1 <= qa_shifted && qa_shifted <= ai))
           {
               double t = (ai1 != ai) ? (qa_shifted - ai) / (ai1 - ai) : 0.0;
               return bi + t * (bi1 - bi);
           }
       }

       return (fabs(qa_shifted - a_first) < fabs(qa_shifted - a_last)) ?
           (wrap_axis ? loop->uv_samples[0].x : loop->uv_samples[0].y) :
           (wrap_axis ? loop->uv_samples[count].x : loop->uv_samples[count].y);
   }

   /* Signed distance from UV point q to the material side of a wrapping loop
      (>= 0 is inside, < 0 is outside). */
   static double
       prc_wrapping_loop_signed_dist(const prc_loop_samples *loop, uint8_t wrap_axis, int32_t wind, prc_vec2 q)
   {
       double qb = wrap_axis ? q.x : q.y;
       double b_curve = prc_eval_wrapping_loop_curve(loop, wrap_axis, q);
       return prc_wrapping_wind_is_positive(loop, wrap_axis, wind) ? (qb - b_curve) : (b_curve - qb);
   }

   /* Clips one UV grid triangle against all wrapping loops using Sutherland-Hodgman
      polygon clipping and appends the resulting 1..3 triangles to the fringe buffers. */
   static int
       prc_clip_wrapping_triangle_to_loops(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
           prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2,
           prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
           uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap)
   {
       prc_vec2 poly[12];
       prc_vec2 next_poly[12];
       uint32_t poly_count = 3;
       uint32_t k, i;

       poly[0] = uv0;
       poly[1] = uv1;
       poly[2] = uv2;

       for (k = 0; k < num_loops; k++)
       {
           const prc_loop_samples *loop = &loop_samples[k];
           uint8_t wrap_axis;
           int32_t wind;
           uint32_t next_count = 0;

           if (loop->is_point_loop || (loop->wind_u == 0 && loop->wind_v == 0))
               continue;

           wrap_axis = (loop->wind_u != 0) ? 0 : 1;
           wind = wrap_axis ? loop->wind_v : loop->wind_u;

           for (i = 0; i < poly_count; i++)
           {
               prc_vec2 curr = poly[i];
               prc_vec2 prev = poly[(i + poly_count - 1) % poly_count];
               double d_curr = prc_wrapping_loop_signed_dist(loop, wrap_axis, wind, curr);
               double d_prev = prc_wrapping_loop_signed_dist(loop, wrap_axis, wind, prev);
               int curr_in = (d_curr >= 0.0);
               int prev_in = (d_prev >= 0.0);

               if (curr_in != prev_in)
               {
                   double denom = d_prev - d_curr;
                   double t = (fabs(denom) > 1e-15) ? (d_prev / denom) : 0.0;
                   prc_vec2 hit;

                   if (t < 0.0) t = 0.0;
                   if (t > 1.0) t = 1.0;
                   hit.x = prev.x + t * (curr.x - prev.x);
                   hit.y = prev.y + t * (curr.y - prev.y);
                   if (next_count < 12)
                       next_poly[next_count++] = hit;
               }
               if (curr_in && next_count < 12)
               {
                   next_poly[next_count++] = curr;
               }
           }

           poly_count = next_count;
           if (poly_count < 3)
               return 0;

           memcpy(poly, next_poly, poly_count * sizeof(prc_vec2));
       }

       /* Emit fan triangles from the clipped convex polygon (skipping degenerate slivers) */
       for (i = 1; i + 1 < poly_count; i++)
       {
           prc_vec2 a = poly[0];
           prc_vec2 b = poly[i];
           prc_vec2 c = poly[i + 1];
           double area2 = fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));

           if (area2 < 1e-14)
               continue;

           if (*out_num_verts + 3 > *out_verts_cap)
           {
               uint32_t new_cap = (*out_verts_cap == 0) ? 64 : (*out_verts_cap * 2);
               prc_vec2 *new_verts;

               while (new_cap < *out_num_verts + 3)
                   new_cap *= 2;
               new_verts = (prc_vec2 *)prc_realloc(ctx, *out_verts, new_cap * sizeof(prc_vec2));
               if (new_verts == NULL)
               {
                   prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow vertices in prc_clip_wrapping_triangle_to_loops\n");
                   return PRC_ERROR_MEMORY;
               }
               *out_verts = new_verts;
               *out_verts_cap = new_cap;
           }
           if (*out_num_triangles + 1 > *out_tris_cap)
           {
               uint32_t new_cap = (*out_tris_cap == 0) ? 32 : (*out_tris_cap * 2);
               uint32_t *new_tris = (uint32_t *)prc_realloc(ctx, *out_tris, new_cap * 3 * sizeof(uint32_t));

               if (new_tris == NULL)
               {
                   prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow triangles in prc_clip_wrapping_triangle_to_loops\n");
                   return PRC_ERROR_MEMORY;
               }
               *out_tris = new_tris;
               *out_tris_cap = new_cap;
           }

           (*out_verts)[*out_num_verts + 0] = a;
           (*out_verts)[*out_num_verts + 1] = b;
           (*out_verts)[*out_num_verts + 2] = c;
           (*out_tris)[*out_num_triangles * 3 + 0] = *out_num_verts + 0;
           (*out_tris)[*out_num_triangles * 3 + 1] = *out_num_verts + 1;
           (*out_tris)[*out_num_triangles * 3 + 2] = *out_num_verts + 2;
           *out_num_verts += 3;
           *out_num_triangles += 1;
       }

       return 0;
   }

/* Drops the triangles that have no area in uv, keeping the others in order, and returns how many are
   kept. Such a triangle covers none of the surface, but its corners can still be apart on it: three
   samples along a straight stretch of a loop in uv, which on a cone or cylinder is an arc of its rim.
   Its three corners then lie in the plane of the rim, and it shows as a sliver lying flat across the
   end face. A triangle counts as having no area when twice its area is at most 1e-9 times the square
   of its longest side, so the test does not depend on the size of the uv domain */
uint32_t
prc_drop_zero_uv_area_triangles(const prc_vec2 *uv, uint32_t *triangles, uint32_t num_triangles)
{
    uint32_t t, kept = 0;

    for (t = 0; t < num_triangles; t++)
    {
        prc_vec2 a = uv[triangles[t * 3]];
        prc_vec2 b = uv[triangles[t * 3 + 1]];
        prc_vec2 c = uv[triangles[t * 3 + 2]];
        double ab = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
        double bc = (c.x - b.x) * (c.x - b.x) + (c.y - b.y) * (c.y - b.y);
        double ca = (a.x - c.x) * (a.x - c.x) + (a.y - c.y) * (a.y - c.y);
        double longest = ab > bc ? (ab > ca ? ab : ca) : (bc > ca ? bc : ca);
        double area2 = fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));

        if (area2 <= 1e-9 * longest)
            continue;
        if (kept != t)
        {
            triangles[kept * 3] = triangles[t * 3];
            triangles[kept * 3 + 1] = triangles[t * 3 + 1];
            triangles[kept * 3 + 2] = triangles[t * 3 + 2];
        }
        kept++;
    }
    return kept;
}

/* An edge of a fringe triangle, keyed by the uv of its ends, so that the triangles on either side
   of it match even when each keeps its own copy of a shared corner */
typedef struct prc_uv_edge_ref_s
{
    prc_vec2 a, b;      /* ends, the lesser (by u, then v) first */
    uint32_t triangle;
    uint32_t slot;      /* 0 for corners 0-1, 1 for 1-2, 2 for 2-0 */
} prc_uv_edge_ref;

/* The triangle of a prc_uv_edge_ref whose edge a swap has removed */
#define PRC_FRINGE_EDGE_REMOVED 0xFFFFFFFFu

static int
prc_uv_less(prc_vec2 p, prc_vec2 q)
{
    return p.x < q.x || (p.x == q.x && p.y < q.y);
}

/* Whether two edge refs have the same ends */
static int
prc_uv_edge_same(const prc_uv_edge_ref *ea, const prc_uv_edge_ref *eb)
{
    return ea->a.x == eb->a.x && ea->a.y == eb->a.y && ea->b.x == eb->b.x && ea->b.y == eb->b.y;
}

/* One step of the splitmix64 mixer, folding in v */
static uint64_t
prc_mix64(uint64_t h, uint64_t v)
{
    uint64_t z = h ^ v;

    z += 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* The bits of d, with -0 taken as +0 since the two compare equal */
static uint64_t
prc_double_bits(double d)
{
    uint64_t b;

    if (d == 0.0)
        d = 0.0;
    memcpy(&b, &d, sizeof(b));
    return b;
}

/* The first slot to probe for an edge in a table of mask + 1 slots */
static uint32_t
prc_uv_edge_hash_start(const prc_uv_edge_ref *e, uint32_t mask)
{
    uint64_t h = prc_mix64(0, prc_double_bits(e->a.x));

    h = prc_mix64(h, prc_double_bits(e->a.y));
    h = prc_mix64(h, prc_double_bits(e->b.x));
    h = prc_mix64(h, prc_double_bits(e->b.y));
    return (uint32_t)h & mask;
}

/* Fills slots (mask + 1 of them, a power of 2 at least twice n) with refs 0 to n - 1, each slot
   holding a refs index plus 1, or 0 when empty. Linear probing: every ref with the same ends as
   another lies in the run of full slots that starts at their first slot */
static void
prc_uv_edge_hash_build(const prc_uv_edge_ref *refs, uint32_t n, uint32_t *slots, uint32_t mask)
{
    uint32_t i, h;

    memset(slots, 0, ((size_t)mask + 1) * sizeof(uint32_t));
    for (i = 0; i < n; i++)
    {
        h = prc_uv_edge_hash_start(&refs[i], mask);
        while (slots[h] != 0)
            h = (h + 1) & mask;
        slots[h] = i + 1;
    }
}

/* Puts in found the indices of up to max refs with the same ends as key, and returns how many */
static uint32_t
prc_uv_edge_hash_find(const prc_uv_edge_ref *refs, const uint32_t *slots, uint32_t mask,
    const prc_uv_edge_ref *key, uint32_t *found, uint32_t max)
{
    uint32_t h = prc_uv_edge_hash_start(key, mask), count = 0;

    while (slots[h] != 0 && count < max)
    {
        if (prc_uv_edge_same(&refs[slots[h] - 1], key))
            found[count++] = slots[h] - 1;
        h = (h + 1) & mask;
    }
    return count;
}

/* Twice the signed uv area of the triangle a, b, c: positive when it runs counter-clockwise */
static double
prc_uv_area2(const prc_vec2 *uv, uint32_t a, uint32_t b, uint32_t c)
{
    return (uv[b].x - uv[a].x) * (uv[c].y - uv[a].y) - (uv[c].x - uv[a].x) * (uv[b].y - uv[a].y);
}

/* Whether the triangle a, b, c runs counter-clockwise in uv with real area, by the test
   prc_drop_zero_uv_area_triangles uses */
static int
prc_uv_triangle_has_area(const prc_vec2 *uv, uint32_t a, uint32_t b, uint32_t c)
{
    double ab = (uv[b].x - uv[a].x) * (uv[b].x - uv[a].x) + (uv[b].y - uv[a].y) * (uv[b].y - uv[a].y);
    double bc = (uv[c].x - uv[b].x) * (uv[c].x - uv[b].x) + (uv[c].y - uv[b].y) * (uv[c].y - uv[b].y);
    double ca = (uv[a].x - uv[c].x) * (uv[a].x - uv[c].x) + (uv[a].y - uv[c].y) * (uv[a].y - uv[c].y);
    double longest = ab > bc ? (ab > ca ? ab : ca) : (bc > ca ? bc : ca);

    return prc_uv_area2(uv, a, b, c) > 1e-9 * longest;
}

/* Whether the triangle a, b, c (counter-clockwise in uv) faces the way the surface does: its
   normal in 3D against the sum of its corners' normals. sign is -1 when the face's triangles are
   written out in the reverse order, else 1 */
static int
prc_fringe_triangle_faces_out(const prc_exact_geom_vertex *verts, uint32_t a, uint32_t b, uint32_t c, double sign)
{
    const float *p0 = verts[a].position;
    const float *p1 = verts[b].position;
    const float *p2 = verts[c].position;
    double ux = (double)p1[0] - p0[0], uy = (double)p1[1] - p0[1], uz = (double)p1[2] - p0[2];
    double vx = (double)p2[0] - p0[0], vy = (double)p2[1] - p0[1], vz = (double)p2[2] - p0[2];
    double nx = (double)verts[a].normal[0] + verts[b].normal[0] + verts[c].normal[0];
    double ny = (double)verts[a].normal[1] + verts[b].normal[1] + verts[c].normal[1];
    double nz = (double)verts[a].normal[2] + verts[b].normal[2] + verts[c].normal[2];

    return sign * ((uy * vz - uz * vy) * nx + (uz * vx - ux * vz) * ny + (ux * vy - uy * vx) * nz) > 0.0;
}

/* Whether q lies inside the circle through a, b, c (counter-clockwise), in uv scaled by scale_u
   and scale_v so that lengths are near those on the surface */
static int
prc_uv_in_circumcircle(const prc_vec2 *uv, uint32_t a, uint32_t b, uint32_t c, uint32_t q,
    double scale_u, double scale_v)
{
    double ax = (uv[a].x - uv[q].x) * scale_u, ay = (uv[a].y - uv[q].y) * scale_v;
    double bx = (uv[b].x - uv[q].x) * scale_u, by = (uv[b].y - uv[q].y) * scale_v;
    double cx = (uv[c].x - uv[q].x) * scale_u, cy = (uv[c].y - uv[q].y) * scale_v;
    double a2 = ax * ax + ay * ay, b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
    double det = a2 * (bx * cy - by * cx) - b2 * (ax * cy - ay * cx) + c2 * (ax * by - ay * bx);
    double m = a2 + b2 + c2;

    return det > 1e-9 * m * m;
}

/* Swaps the diagonal of pairs of fringe triangles that share an edge. With verts NULL a pair is
   swapped when the far corner of one lies inside the circle through the other (in uv scaled by
   scale_u and scale_v), which turns the long thin fans an ear-clip leaves into triangles nearer
   even; else a triangle that faces backwards (see prc_fringe_triangle_faces_out, with sign) is
   swapped with a neighbour when both new triangles face the way the surface does. Either way
   both new triangles must run counter-clockwise in uv with real area.

   No corner is added or moved, and an edge that only one triangle has (the trim loop, and the
   edge of the kept grid cells) is never swapped, so no crack can open. The edges are matched by
   the uv of their ends, as the triangles may keep their own copies of a shared corner. Each pass
   swaps a triangle at most once; up to max_passes are made, stopping at the first that swaps
   nothing. *num_swaps_out gets the number of swaps made */
static int
prc_swap_fringe_diagonals(prc_context *ctx, const prc_vec2 *uv, const prc_exact_geom_vertex *verts,
    uint32_t *triangles, uint32_t num_triangles, double sign, double scale_u, double scale_v,
    uint32_t max_passes, uint32_t *num_swaps_out)
{
    int delaunay = verts == NULL;
    prc_uv_edge_ref *refs = NULL;
    uint32_t *where = NULL;
    uint32_t *slots = NULL;
    uint8_t *touched = NULL;
    uint32_t n = num_triangles * 3, t, k, pass, mask;

    *num_swaps_out = 0;
    if (num_triangles < 2)
        return 0;
    if (num_triangles > 0x0FFFFFFFu)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Too many fringe triangles in prc_swap_fringe_diagonals\n");
        return PRC_ERROR_MEMORY;
    }
    if (!delaunay)
    {
        for (t = 0; t < num_triangles; t++)
            if (!prc_fringe_triangle_faces_out(verts, triangles[t * 3], triangles[t * 3 + 1],
                triangles[t * 3 + 2], sign))
                break;
        if (t == num_triangles)
            return 0;
    }

    refs = (prc_uv_edge_ref *)prc_malloc(ctx, n * sizeof(prc_uv_edge_ref));
    where = (uint32_t *)prc_malloc(ctx, n * sizeof(uint32_t));
    touched = (uint8_t *)prc_malloc(ctx, num_triangles * sizeof(uint8_t));
    for (mask = 1; mask < 2 * n; mask <<= 1)
        ;
    mask--;
    slots = (uint32_t *)prc_malloc(ctx, ((size_t)mask + 1) * sizeof(uint32_t));
    if (refs == NULL || where == NULL || touched == NULL || slots == NULL)
    {
        prc_free(ctx, refs);
        prc_free(ctx, where);
        prc_free(ctx, touched);
        prc_free(ctx, slots);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_swap_fringe_diagonals\n");
        return PRC_ERROR_MEMORY;
    }

    for (pass = 0; pass < max_passes; pass++)
    {
        uint32_t swaps = 0;

        /* The index of edges by uv. Swapping towards Delaunay makes new diagonals that may need
           swapping in turn, so that mode builds it afresh each pass. Turning slivers round only
           needs the edges of triangles that still face backwards, and these never change: the
           index is built once, and kept up to date as triangles are swapped (below) */
        if (delaunay || pass == 0)
        {
            for (t = 0; t < num_triangles; t++)
            {
                for (k = 0; k < 3; k++)
                {
                    prc_vec2 p = uv[triangles[t * 3 + k]];
                    prc_vec2 q = uv[triangles[t * 3 + (k + 1) % 3]];
                    prc_uv_edge_ref *e = &refs[t * 3 + k];

                    e->a = prc_uv_less(q, p) ? q : p;
                    e->b = prc_uv_less(q, p) ? p : q;
                    e->triangle = t;
                    e->slot = k;
                }
            }
            for (k = 0; k < n; k++)
                where[k] = k;
            prc_uv_edge_hash_build(refs, n, slots, mask);
        }
        memset(touched, 0, num_triangles);

        for (t = 0; t < num_triangles; t++)
        {
            uint32_t *tri = &triangles[t * 3];
            uint32_t order[3], kk;

            if (touched[t] || (!delaunay && prc_fringe_triangle_faces_out(verts, tri[0], tri[1], tri[2], sign)))
                continue;

            /* try the longest edge in uv first: a sliver's long side */
            for (k = 0; k < 3; k++)
                order[k] = k;
            for (k = 0; k < 3; k++)
                for (kk = k + 1; kk < 3; kk++)
                {
                    prc_vec2 a0 = uv[tri[order[k]]], b0 = uv[tri[(order[k] + 1) % 3]];
                    prc_vec2 a1 = uv[tri[order[kk]]], b1 = uv[tri[(order[kk] + 1) % 3]];
                    double l0 = (b0.x - a0.x) * (b0.x - a0.x) + (b0.y - a0.y) * (b0.y - a0.y);
                    double l1 = (b1.x - a1.x) * (b1.x - a1.x) + (b1.y - a1.y) * (b1.y - a1.y);

                    if (l1 > l0)
                    {
                        uint32_t tmp = order[k];

                        order[k] = order[kk];
                        order[kk] = tmp;
                    }
                }

            for (kk = 0; kk < 3; kk++)
            {
                uint32_t slot = order[kk];
                uint32_t pos = where[t * 3 + slot], other_pos, t2, slot2;
                uint32_t x, y, z, qv, found[3];
                prc_uv_edge_ref probe;
                int better;

                /* the edge must be shared with exactly one other triangle (an edge a swap has
                   removed still counts, as it keeps its entry) */
                if (prc_uv_edge_hash_find(refs, slots, mask, &refs[pos], found, 3) != 2)
                    continue;
                other_pos = found[0] == pos ? found[1] : found[0];
                t2 = refs[other_pos].triangle;
                slot2 = refs[other_pos].slot;
                if (t2 == PRC_FRINGE_EDGE_REMOVED || t2 == t || touched[t2])
                    continue;

                /* this triangle is x, y, z; the other runs y, x, qv the other way along the edge */
                x = tri[slot];
                y = tri[(slot + 1) % 3];
                z = tri[(slot + 2) % 3];
                qv = triangles[t2 * 3 + (slot2 + 2) % 3];

                if (!prc_uv_triangle_has_area(uv, x, qv, z) || !prc_uv_triangle_has_area(uv, qv, y, z))
                    continue;
                if (delaunay)
                    better = prc_uv_in_circumcircle(uv, x, y, z, qv, scale_u, scale_v);
                else
                    better = prc_fringe_triangle_faces_out(verts, x, qv, z, sign) &&
                        prc_fringe_triangle_faces_out(verts, qv, y, z, sign);
                if (!better)
                    continue;

                /* the new diagonal must not be an edge already */
                probe.a = prc_uv_less(uv[qv], uv[z]) ? uv[qv] : uv[z];
                probe.b = prc_uv_less(uv[qv], uv[z]) ? uv[z] : uv[qv];
                if (prc_uv_edge_hash_find(refs, slots, mask, &probe, found, 1) != 0)
                    continue;

                if (!delaunay)
                {
                    /* Keep the index up to date. The four outer edges keep their places in it
                       (their ends are unchanged) and pass to their new triangle and slot. The
                       old diagonal is gone: only these two triangles had it, and both now face
                       out, so it is marked removed rather than moved. The new diagonal is
                       between two triangles that face out, so no later swap looks it up */
                    uint32_t xq = where[t2 * 3 + (slot2 + 1) % 3], qy = where[t2 * 3 + (slot2 + 2) % 3];
                    uint32_t yz = where[t * 3 + (slot + 1) % 3], zx = where[t * 3 + (slot + 2) % 3];
                    uint32_t d1 = where[t * 3 + slot], d2 = where[t2 * 3 + slot2];

                    refs[xq].triangle = t;  refs[xq].slot = 0; where[t * 3 + 0] = xq;
                    refs[zx].triangle = t;  refs[zx].slot = 2; where[t * 3 + 2] = zx;
                    refs[qy].triangle = t2; refs[qy].slot = 0; where[t2 * 3 + 0] = qy;
                    refs[yz].triangle = t2; refs[yz].slot = 1; where[t2 * 3 + 1] = yz;
                    refs[d1].triangle = PRC_FRINGE_EDGE_REMOVED; where[t * 3 + 1] = d1;
                    refs[d2].triangle = PRC_FRINGE_EDGE_REMOVED; where[t2 * 3 + 2] = d2;
                }
                tri[0] = x;
                tri[1] = qv;
                tri[2] = z;
                triangles[t2 * 3] = qv;
                triangles[t2 * 3 + 1] = y;
                triangles[t2 * 3 + 2] = z;
                touched[t] = 1;
                touched[t2] = 1;
                swaps++;
                break;
            }
        }
        *num_swaps_out += swaps;
        if (swaps == 0)
            break;
    }

    prc_free(ctx, refs);
    prc_free(ctx, where);
    prc_free(ctx, touched);
    prc_free(ctx, slots);
    return 0;
}

/* Swaps the diagonals of an ear-clipped fringe towards a Delaunay triangulation, in uv scaled by
   scale_u and scale_v (the lengths on the surface of a unit step in u and in v), so that its long
   thin fans become triangles nearer even. See prc_swap_fringe_diagonals */
int
prc_swap_fringe_diagonals_delaunay(prc_context *ctx, const prc_vec2 *uv, uint32_t *triangles,
    uint32_t num_triangles, double scale_u, double scale_v, uint32_t *num_swaps_out)
{
    return prc_swap_fringe_diagonals(ctx, uv, NULL, triangles, num_triangles, 1.0, scale_u, scale_v,
        PRC_FRINGE_DELAUNAY_MAX_PASSES, num_swaps_out);
}

/* A fringe triangle so thin that the surface bends across it by more than its width faces
   backwards in 3D, though it runs the right way in uv. Swaps the diagonal of each such triangle
   with a neighbour's, where both new triangles face the way the surface does. verts holds the
   evaluated corners, indexed as uv is; sign is -1 when the triangles are written out in the reverse
   order, else 1. See prc_swap_fringe_diagonals */
int
prc_swap_reversed_fringe_diagonals(prc_context *ctx, const prc_vec2 *uv, const prc_exact_geom_vertex *verts,
    uint32_t *triangles, uint32_t num_triangles, double sign, uint32_t *num_swaps_out)
{
    return prc_swap_fringe_diagonals(ctx, uv, verts, triangles, num_triangles, sign, 1.0, 1.0,
        PRC_FRINGE_SWAP_MAX_PASSES, num_swaps_out);
}

/* The lengths on the surface of a unit step in u and in v, from central differences at the middle
   of the domain; both 1 where either comes out zero */
static void
prc_surface_uv_scales(prc_context *ctx, surface_func surface_eval_func, void *surf_params,
    const prc_surface_sampling_info *sampling_info, double *scale_u, double *scale_v)
{
    double uc = 0.5 * (sampling_info->start_u + sampling_info->end_u);
    double vc = 0.5 * (sampling_info->start_v + sampling_info->end_v);
    double hu = 1e-3 * (sampling_info->end_u - sampling_info->start_u);
    double hv = 1e-3 * (sampling_info->end_v - sampling_info->start_v);

    *scale_u = 1.0;
    *scale_v = 1.0;
    if (hu > 0.0 && hv > 0.0)
    {
        prc_vec3 u0 = surface_eval_func(ctx, surf_params, uc - hu, vc);
        prc_vec3 u1 = surface_eval_func(ctx, surf_params, uc + hu, vc);
        prc_vec3 v0 = surface_eval_func(ctx, surf_params, uc, vc - hv);
        prc_vec3 v1 = surface_eval_func(ctx, surf_params, uc, vc + hv);
        double lu = prc_vec_dist_between_two_points(u0, u1) / (2.0 * hu);
        double lv = prc_vec_dist_between_two_points(v0, v1) / (2.0 * hv);

        if (lu > 0.0 && lv > 0.0)
        {
            *scale_u = lu;
            *scale_v = lv;
        }
    }
}

/* The normal of the surface for a vertex that the stitch adds */
typedef struct prc_stitch_normal_ctx_s
{
    prc_context *ctx;
    surface_func surface_eval_func;
    void *surf_params;
    const prc_surface_sampling_info *sampling_info;
    uint8_t orientation;
} prc_stitch_normal_ctx;

static int
prc_stitch_normal_at(void *user, double u, double v, prc_vec3 *normal)
{
    const prc_stitch_normal_ctx *nc = (const prc_stitch_normal_ctx *)user;

    return prc_compute_loop_vertex_normal(nc->ctx, nc->surface_eval_func, nc->surf_params, u, v,
        nc->sampling_info->precision_u, nc->sampling_info->precision_v, nc->sampling_info, nc->orientation, normal);
}

/* PRC_TRIM_OFF_SURFACE_SAMPLES samples of each loop are tried; a loop that lies further than this from its own
   surface is one the boundary warp will have to move onto, and it is on such a face that the coarse grid of a large
   face shows as slivers (a grid sag of 1e-2 of the face is far above the stitch distance) */
#define PRC_TRIM_OFF_SURFACE_SAMPLES 8
#define PRC_TRIM_OFF_SURFACE_TOLERANCE_SCALE 0.3

/* Whether a loop of the face lies further than limit from the surface at some of its samples (checked at a few
   evenly spaced ones, in the surface's frame, where the samples are). 0 if the loops have no uv */
static int
prc_loops_lie_off_surface(prc_context *ctx, surface_func surface_eval_func, prc_surface_params *surf_params,
    uint32_t num_loops, const prc_loop_samples *loops, double limit)
{
    uint32_t li, k;

    if (limit <= 0.0)
        return 0;
    for (li = 0; li < num_loops; li++)
    {
        uint32_t n = loops[li].num_samples;

        if (loops[li].samples == NULL || loops[li].uv_samples == NULL || n < 2 || loops[li].is_point_loop)
            continue;
        for (k = 0; k < PRC_TRIM_OFF_SURFACE_SAMPLES; k++)
        {
            uint32_t si = (uint32_t)(((uint64_t)k * (n - 1)) / PRC_TRIM_OFF_SURFACE_SAMPLES);
            prc_vec3 on = surface_eval_func(ctx, surf_params, loops[li].uv_samples[si].x, loops[li].uv_samples[si].y);

            if (prc_vec_dist_between_two_points(on, loops[li].samples[si]) > limit)
                return 1;
        }
    }
    return 0;
}

/* How far the stitch may move or add a point: a thousandth of the body's diagonal, or if that is not known, of
   the diagonal of the box of the face's loops */
static double
prc_stitch_max_distance(const prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loops)
{
    double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 }, d = 0.0;
    uint32_t li, si;
    int c;

    if (ctx->exact_geom_body_diagonal > 0.0)
        return 1e-3 * ctx->exact_geom_body_diagonal;
    for (li = 0; li < num_loops; li++)
        for (si = 0; loops[li].samples != NULL && si < loops[li].num_samples; si++)
        {
            double q[3];

            q[0] = loops[li].samples[si].x; q[1] = loops[li].samples[si].y; q[2] = loops[li].samples[si].z;
            for (c = 0; c < 3; c++)
            {
                if (q[c] < lo[c]) lo[c] = q[c];
                if (q[c] > hi[c]) hi[c] = q[c];
            }
        }
    for (c = 0; c < 3; c++)
        if (hi[c] >= lo[c])
            d += (hi[c] - lo[c]) * (hi[c] - lo[c]);
    return 1e-3 * sqrt(d);
}

/* A boundary vertex that the stitch moved onto its loop by more than the stitch distance (a loop that lies off
   its surface by a few millimetres) up to this many times the stitch distance is moved all the same, and the
   vertices round it follow (prc_warp_trim_boundary), so the face's edge meets its neighbour's. */
#define PRC_TRIM_WARP_FAR 30.0
/* The reach of that, in grid cells */
#define PRC_TRIM_WARP_CELLS 1.0

/* Carries the displacement of the boundary vertices over the vertices round them. The vertices are the grid's
   (grid_n, uv grid_uv) followed by the fringe's (fringe_n, uv fringe_uv), in one array; surface_pos holds the
   position each fringe vertex had on the surface, and moved says which of them were moved onto a loop (their
   displacement is their position less that). A vertex that is not itself on the boundary is displaced by the
   average displacement of the boundary vertices within reach, fading to nothing at the reach, so a triangle
   beside the boundary is sheared and not folded. Nothing is done unless some boundary vertex moved by more than
   near_distance, so a face whose loops lie on its surface is left as it was. */
void
prc_warp_trim_boundary(prc_context *ctx, const prc_vec2 *grid_uv, uint32_t grid_n, const prc_vec2 *fringe_uv,
    uint32_t fringe_n, prc_exact_geom_vertex *verts, const float *surface_pos, const uint8_t *moved,
    double near_distance, double step_u, double step_v)
{
    uint32_t v, ns = 0, nx, ny, cells, *start = NULL, *order = NULL, *src = NULL, i;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300, cu, cv, reach_u, reach_v;
    float (*disp)[3] = NULL;
    uint8_t big = 0;

    if (!(step_u > 0.0) || !(step_v > 0.0))
        return;
    for (v = 0; v < fringe_n; v++)
    {
        if (!moved[v])
            continue;
        {
            double dx = (double)verts[grid_n + v].position[0] - surface_pos[(size_t)v * 3 + 0];
            double dy = (double)verts[grid_n + v].position[1] - surface_pos[(size_t)v * 3 + 1];
            double dz = (double)verts[grid_n + v].position[2] - surface_pos[(size_t)v * 3 + 2];

            if (sqrt(dx * dx + dy * dy + dz * dz) > near_distance)
                big = 1;
        }
        ns++;
        if (fringe_uv[v].x < minx) minx = fringe_uv[v].x;
        if (fringe_uv[v].x > maxx) maxx = fringe_uv[v].x;
        if (fringe_uv[v].y < miny) miny = fringe_uv[v].y;
        if (fringe_uv[v].y > maxy) maxy = fringe_uv[v].y;
    }
    if (!big || ns == 0)
        return;

    reach_u = PRC_TRIM_WARP_CELLS * step_u;
    reach_v = PRC_TRIM_WARP_CELLS * step_v;
    cu = reach_u;
    cv = reach_v;
    /* the bucket grid has cells one reach wide, widened if the face is so large that there would be too many */
    while (((maxx - minx) / cu + 1.0) * ((maxy - miny) / cv + 1.0) > 4.0 * (double)ns + 16.0)
    {
        cu *= 2.0;
        cv *= 2.0;
    }
    nx = (uint32_t)((maxx - minx) / cu) + 1;
    ny = (uint32_t)((maxy - miny) / cv) + 1;
    cells = nx * ny;
    start = (uint32_t *)prc_calloc(ctx, (size_t)cells + 1, sizeof(uint32_t));
    order = (uint32_t *)prc_malloc(ctx, (size_t)ns * sizeof(uint32_t));
    src = (uint32_t *)prc_malloc(ctx, (size_t)ns * sizeof(uint32_t));
    disp = (float (*)[3])prc_malloc(ctx, (size_t)fringe_n * sizeof(*disp));
    if (start == NULL || order == NULL || src == NULL || disp == NULL)
        goto done;
    ns = 0;
    for (v = 0; v < fringe_n; v++)
    {
        uint32_t bx, by;
        int c;

        if (!moved[v])
            continue;
        for (c = 0; c < 3; c++)
            disp[v][c] = verts[grid_n + v].position[c] - surface_pos[(size_t)v * 3 + c];
        bx = (uint32_t)((fringe_uv[v].x - minx) / cu);
        by = (uint32_t)((fringe_uv[v].y - miny) / cv);
        if (bx >= nx) bx = nx - 1;
        if (by >= ny) by = ny - 1;
        src[ns++] = v;
        start[by * nx + bx + 1]++;
    }
    for (i = 0; i < cells; i++)
        start[i + 1] += start[i];
    {
        uint32_t *fill = (uint32_t *)prc_malloc(ctx, (size_t)cells * sizeof(uint32_t));

        if (fill == NULL)
            goto done;
        memcpy(fill, start, (size_t)cells * sizeof(uint32_t));
        for (i = 0; i < ns; i++)
        {
            uint32_t bx = (uint32_t)((fringe_uv[src[i]].x - minx) / cu), by = (uint32_t)((fringe_uv[src[i]].y - miny) / cv);

            if (bx >= nx) bx = nx - 1;
            if (by >= ny) by = ny - 1;
            order[fill[by * nx + bx]++] = src[i];
        }
        prc_free(ctx, fill);
    }
    for (v = 0; v < grid_n + fringe_n; v++)
    {
        prc_vec2 q = v < grid_n ? grid_uv[v] : fringe_uv[v - grid_n];
        double sum_w = 0.0, acc[3] = { 0.0, 0.0, 0.0 }, rmin = 1e300, fade;
        int64_t bx, by, ix, iy;
        int c;

        if (v >= grid_n && moved[v - grid_n])
            continue;
        if (q.x < minx - reach_u || q.x > maxx + reach_u || q.y < miny - reach_v || q.y > maxy + reach_v)
            continue;
        bx = (int64_t)floor((q.x - minx) / cu);
        by = (int64_t)floor((q.y - miny) / cv);
        for (iy = by - 1; iy <= by + 1; iy++)
            for (ix = bx - 1; ix <= bx + 1; ix++)
            {
                uint32_t k;

                if (ix < 0 || iy < 0 || ix >= (int64_t)nx || iy >= (int64_t)ny)
                    continue;
                for (k = start[iy * nx + ix]; k < start[iy * nx + ix + 1]; k++)
                {
                    uint32_t s = order[k];
                    double du = (q.x - fringe_uv[s].x) / step_u, dv = (q.y - fringe_uv[s].y) / step_v;
                    double r = sqrt(du * du + dv * dv), w;

                    if (r >= PRC_TRIM_WARP_CELLS)
                        continue;
                    w = 1.0 - r / PRC_TRIM_WARP_CELLS;
                    sum_w += w;
                    for (c = 0; c < 3; c++)
                        acc[c] += w * disp[s][c];
                    if (r < rmin)
                        rmin = r;
                }
            }
        if (sum_w <= 0.0)
            continue;
        fade = 1.0 - rmin / PRC_TRIM_WARP_CELLS;
        fade *= fade;
        for (c = 0; c < 3; c++)
            verts[v].position[c] += (float)(fade * acc[c] / sum_w);
    }
done:
    prc_free(ctx, start);
    prc_free(ctx, order);
    prc_free(ctx, src);
    prc_free(ctx, disp);
}

/* A triangle of a trimmed face is of no area when its corners lie on a line: the height of the longest edge's
   opposite corner above that edge is at most this fraction of the edge. Moving a boundary vertex onto its loop
   can bring the three corners of a triangle onto one line, or two of them together. */
#define PRC_TRIM_NO_AREA_HEIGHT 1e-6

/* Removes the triangles of a face's mesh that have no area: two corners on one vertex, or all three on a line
   (see PRC_TRIM_NO_AREA_HEIGHT). Keeps the order of the others. Returns the number removed.

   The triangles are removed, not collapsed. A triangle of no area covers none of the surface, so taking it out
   opens no gap in what is drawn: the neighbour across its long edge still meets the vertices on the other
   two. Collapsing it would instead move a vertex, and the vertices on a face's boundary are shared with the
   face next door and have been placed by the stitch and the warp (prc_warp_trim_boundary) so that the two
   faces meet; moving one again would undo that. What is left is a mesh that is not closed in the topological
   sense at those edges, which a mesh of separately tessellated faces is not anyway.

   A mesh in which every triangle has no area is left as it is, not emptied: the code that takes the mesh into the
   API expects a face to have a triangle, and drawing nothing for it is the same as drawing it.

   Triangles that are only small are kept. A tessellation that follows a tolerance in absolute terms is full of
   triangles of a micrometre or less on small faces, and removing a triangle that has area opens a gap that
   its size shows. */
uint32_t
prc_drop_degenerate_triangles(prc_exact_geom_tess_data *tess_data)
{
    uint32_t nv = tess_data->number_of_vertices, nt = tess_data->number_of_triangles, t, kept = 0;

    if (tess_data->vertices == NULL || tess_data->triangles == NULL || nv == 0 || nt == 0)
        return 0;
    for (t = 0; t < nt; t++)
    {
        const uint32_t *tri = tess_data->triangles + (size_t)t * 3;
        int degenerate = (tri[0] == tri[1] || tri[1] == tri[2] || tri[2] == tri[0]);

        if (!degenerate && tri[0] < nv && tri[1] < nv && tri[2] < nv)
        {
            const float *a = tess_data->vertices[tri[0]].position;
            const float *b = tess_data->vertices[tri[1]].position;
            const float *c = tess_data->vertices[tri[2]].position;
            double ab[3], ac[3], bc[3], cx, cy, cz, cross2, longest2;
            int k;

            for (k = 0; k < 3; k++)
            {
                ab[k] = (double)b[k] - (double)a[k];
                ac[k] = (double)c[k] - (double)a[k];
                bc[k] = (double)c[k] - (double)b[k];
            }
            cx = ab[1] * ac[2] - ab[2] * ac[1];
            cy = ab[2] * ac[0] - ab[0] * ac[2];
            cz = ab[0] * ac[1] - ab[1] * ac[0];
            cross2 = cx * cx + cy * cy + cz * cz;     /* (twice the area) squared */
            longest2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
            if (ac[0] * ac[0] + ac[1] * ac[1] + ac[2] * ac[2] > longest2)
                longest2 = ac[0] * ac[0] + ac[1] * ac[1] + ac[2] * ac[2];
            if (bc[0] * bc[0] + bc[1] * bc[1] + bc[2] * bc[2] > longest2)
                longest2 = bc[0] * bc[0] + bc[1] * bc[1] + bc[2] * bc[2];
            /* twice the area is the longest edge times the height; no area is a height of at most the limit */
            degenerate = (cross2 <= PRC_TRIM_NO_AREA_HEIGHT * PRC_TRIM_NO_AREA_HEIGHT * longest2 * longest2);
        }
        if (degenerate)
            continue;
        if (kept != t)
            memcpy(tess_data->triangles + (size_t)kept * 3, tri, 3 * sizeof(uint32_t));
        kept++;
    }
    if (kept == 0)
        return 0;     /* nothing was moved: a mesh of no area is left as it is, the callers do not expect none */
    tess_data->number_of_triangles = kept;
    return nt - kept;
}


/* Marks the cells of a uv grid that a loop passes through. A cell is kept whole when its four corners are inside
   the face, which is wrong for a cell that holds a loop between its corners: a slot narrower than a cell (the
   notch a groove cuts in the outline of a shell is a few hundredths of the width of the surface), or a hole
   smaller than one. The loops are followed in steps of half a cell, and the cell at each step marked. The grid
   has cells_u by cells_v cells from (start_u, start_v) to (end_u, end_v), the last cell of a wrapping axis
   joining the first. */
static void
prc_mark_cells_touched_by_loops(uint32_t num_loops, const prc_loop_samples *loops,
    double start_u, double end_u, double start_v, double end_v, uint32_t cells_u, uint32_t cells_v,
    uint8_t wrap_u, uint8_t wrap_v, uint8_t *touched)
{
    double span_u = end_u - start_u, span_v = end_v - start_v;
    double du, dv;
    uint32_t k, s;

    if (cells_u == 0 || cells_v == 0 || !(span_u > 0.0) || !(span_v > 0.0))
        return;
    du = span_u / (double)cells_u;
    dv = span_v / (double)cells_v;

    for (k = 0; k < num_loops; k++)
    {
        const prc_loop_samples *lp = &loops[k];
        uint32_t n = lp->num_samples;

        if (lp->uv_samples == NULL)
            continue;
        for (s = 0; s < n; s++)
        {
            prc_vec2 a = lp->uv_samples[s];
            prc_vec2 b = lp->uv_samples[(s + 1) % n];
            double cells_long = fmax(fabs(b.x - a.x) / du, fabs(b.y - a.y) / dv);
            uint32_t steps = (cells_long < 2048.0) ? (uint32_t)(cells_long * 2.0) + 1 : 4096;
            uint32_t t;

            for (t = 0; t <= steps; t++)
            {
                double f = (double)t / (double)steps;
                double x = a.x + (b.x - a.x) * f;
                double y = a.y + (b.y - a.y) * f;
                int64_t ci, cj;

                if (wrap_u)
                {
                    x = fmod(x - start_u, span_u);
                    if (x < 0.0)
                        x += span_u;
                    x += start_u;
                }
                if (wrap_v)
                {
                    y = fmod(y - start_v, span_v);
                    if (y < 0.0)
                        y += span_v;
                    y += start_v;
                }
                if (x < start_u || x > end_u || y < start_v || y > end_v)
                    continue;
                ci = (int64_t)floor((x - start_u) / du);
                cj = (int64_t)floor((y - start_v) / dv);
                if (ci >= (int64_t)cells_u)
                    ci = (int64_t)cells_u - 1;
                if (cj >= (int64_t)cells_v)
                    cj = (int64_t)cells_v - 1;
                touched[(size_t)cj * cells_u + (size_t)ci] = 1;
            }
        }
    }
}

/* The grid of a trimmed face for a level that adapts it to the trim (grid_narrow_to_loops, grid_width_cells).
   Starts from *sampling_info and returns the sampling to use in *out, or leaves *out alone and returns 0 if
   neither applies. Neither is done for a face whose loops go round the surface, except that its grid is refined
   in u where the loops have steps closer together than a cell (see below). */
static int
prc_adapt_sampling_to_trim(prc_context *ctx, const prc_exact_geom_params *qp, surface_func surface_eval_func,
    prc_surface_params *surf_params, const prc_surface_sampling_info *sampling_info,
    uint32_t num_loops, const prc_loop_samples *loop_samples, uint8_t has_wrapping_loop,
    prc_surface_sampling_info *out)
{
    prc_surface_sampling_info cur = *sampling_info;
    int changed = 0;
    uint32_t li, si;

    /* A face whose loops go round the surface in u, with steps in v that are closer together in u than a
       cell (the notches a tyre's lugs cut in the rim of its wheel: 4 degrees wide, on a grid of 11.6 degrees):
       the grid is refined in u, only as far as the closest pair of steps needs, to the type's maximum */
    if (has_wrapping_loop && num_loops > 0 && !cur.u_linear && cur.max_samples_u > cur.num_samples_u)
    {
        double span_u = cur.end_u - cur.start_u, span_v = cur.end_v - cur.start_v;
        double *pos = NULL;
        uint32_t npos = 0, cap = 0, a, b;

        if (span_u > 0.0 && span_v > 0.0)
        {
            for (li = 0; li < num_loops; li++)
            {
                const prc_loop_samples *lp = &loop_samples[li];

                if (lp->uv_samples == NULL || lp->num_samples < 4)
                    continue;
                for (si = 0; si < lp->num_samples; si++)
                {
                    prc_vec2 p0 = lp->uv_samples[si], p1 = lp->uv_samples[(si + 1) % lp->num_samples];

                    if (fabs(p1.y - p0.y) > 0.3 * span_v && fabs(p1.x - p0.x) < 0.01 * span_u)
                    {
                        double x = fmod(0.5 * (p0.x + p1.x) - cur.start_u, span_u);

                        if (x < 0.0)
                            x += span_u;
                        if (npos == cap)
                        {
                            double *np = (double *)prc_realloc(ctx, pos, (cap ? cap * 2 : 64) * sizeof(double));

                            if (np == NULL)
                                break;
                            pos = np;
                            cap = cap ? cap * 2 : 64;
                        }
                        pos[npos++] = x;
                    }
                }
            }
        }
        /* the sort below is a plain insertion sort: a loop with thousands of steps is left as it is */
        if (npos >= 2 && npos <= 4096)
        {
            double w = span_u;
            double prev;

            /* sorted, then the smallest gap between steps that are not the same step (a step of several
               samples at one place is one step) */
            for (a = 1; a < npos; a++)
                for (b = a; b > 0 && pos[b - 1] > pos[b]; b--)
                {
                    double t = pos[b];
                    pos[b] = pos[b - 1];
                    pos[b - 1] = t;
                }
            prev = pos[0];
            for (a = 1; a < npos; a++)
            {
                double gap = pos[a] - prev;

                if (gap > 1e-4 * span_u)
                {
                    if (gap < w)
                        w = gap;
                    prev = pos[a];
                }
            }
            if (w < span_u)
            {
                double need = 2.0 * span_u / w + 1.0;

                if (w < span_u / (double)cur.num_samples_u && need > cur.num_samples_u)
                {
                    cur.num_samples_u = (need > cur.max_samples_u) ? cur.max_samples_u : (uint32_t)need;
                    changed = 1;
                }
            }
        }
        prc_free(ctx, pos);
    }

    if (has_wrapping_loop || num_loops == 0)
    {
        if (changed)
            *out = cur;
        return changed;
    }

    if (qp->grid_narrow_to_loops)
    {
        /* The box of the loops in uv, with a margin of 5%. A loop that winds round the domain, or has no uv
           samples, means the whole domain is wanted. The box is only used if it is under half the domain
           in an axis. */
        double lo_u = 1e300, hi_u = -1e300, lo_v = 1e300, hi_v = -1e300;
        int ok = 1;

        for (li = 0; li < num_loops && ok; li++)
        {
            if (loop_samples[li].wind_u != 0 || loop_samples[li].wind_v != 0 || loop_samples[li].uv_samples == NULL)
                ok = 0;
            for (si = 0; ok && si < loop_samples[li].num_samples; si++)
            {
                prc_vec2 q = loop_samples[li].uv_samples[si];

                if (q.x < lo_u) lo_u = q.x;
                if (q.x > hi_u) hi_u = q.x;
                if (q.y < lo_v) lo_v = q.y;
                if (q.y > hi_v) hi_v = q.y;
            }
        }
        if (ok && hi_u > lo_u && hi_v > lo_v)
        {
            double mu = 0.05 * (hi_u - lo_u), mv = 0.05 * (hi_v - lo_v);
            double nu0 = lo_u - mu, nu1 = hi_u + mu, nv0 = lo_v - mv, nv1 = hi_v + mv;

            if (nu0 < cur.start_u) nu0 = cur.start_u;
            if (nu1 > cur.end_u) nu1 = cur.end_u;
            if (nv0 < cur.start_v) nv0 = cur.start_v;
            if (nv1 > cur.end_v) nv1 = cur.end_v;
            if (nu0 < nu1 && nv0 < nv1 &&
                (nu1 - nu0 < 0.5 * (cur.end_u - cur.start_u) || nv1 - nv0 < 0.5 * (cur.end_v - cur.start_v)))
            {
                prc_surface_sampling_info base = cur;

                if (nu1 - nu0 < 0.5 * (base.end_u - base.start_u))
                {
                    cur.start_u = nu0;
                    cur.end_u = nu1;
                    cur.u_periodic = 0;
                }
                if (nv1 - nv0 < 0.5 * (base.end_v - base.start_v))
                {
                    cur.start_v = nv0;
                    cur.end_v = nv1;
                    cur.v_periodic = 0;
                }
                changed = 1;
            }
        }
    }

    if (qp->grid_width_cells > 0.0)
    {
        /* Cells across the mean width of the region (twice its area over its perimeter, on the surface), so
           that a thin region is not left with a single row. Not more than the type's maximum. */
        double area_out = 0.0, area_hole = 0.0, perim = 0.0, scale_u = 1.0, scale_v = 1.0;
        int ok = 1;

        for (li = 0; li < num_loops; li++)
        {
            const prc_loop_samples *loop = &loop_samples[li];
            double twice_area = 0.0;

            if (loop->uv_samples == NULL || loop->samples == NULL || loop->num_samples < 3)
            {
                ok = 0;
                break;
            }
            for (si = 0; si < loop->num_samples; si++)
            {
                uint32_t sj = (si + 1) % loop->num_samples;

                twice_area += loop->uv_samples[si].x * loop->uv_samples[sj].y - loop->uv_samples[sj].x * loop->uv_samples[si].y;
                perim += prc_vec_dist_between_two_points(loop->samples[si], loop->samples[sj]);
            }
            twice_area = fabs(twice_area) * 0.5;
            if (loop->is_outer_loop)
                area_out += twice_area;
            else
                area_hole += twice_area;
        }
        if (ok && perim > 0.0 && area_out > area_hole)
        {
            double width, extent_u, extent_v;

            prc_surface_uv_scales(ctx, surface_eval_func, surf_params, &cur, &scale_u, &scale_v);
            width = 2.0 * (area_out - area_hole) * scale_u * scale_v / perim;
            extent_u = (cur.end_u - cur.start_u) * scale_u;
            extent_v = (cur.end_v - cur.start_v) * scale_v;
            if (width > 0.0)
            {
                double need_u = qp->grid_width_cells * extent_u / width + 1.0;
                double need_v = qp->grid_width_cells * extent_v / width + 1.0;

                /* a type with no room above its starting count (max_samples 0 or lower) is left as it is: it is
                   not refined, and its count is not to be lowered to its maximum */
                if (!cur.u_linear && cur.max_samples_u > cur.num_samples_u && need_u > cur.num_samples_u)
                {
                    cur.num_samples_u = (need_u > cur.max_samples_u) ? cur.max_samples_u : (uint32_t)need_u;
                    changed = 1;
                }
                if (!cur.v_linear && cur.max_samples_v > cur.num_samples_v && need_v > cur.num_samples_v)
                {
                    cur.num_samples_v = (need_v > cur.max_samples_v) ? cur.max_samples_v : (uint32_t)need_v;
                    changed = 1;
                }
            }
        }
    }
    if (changed)
        *out = cur;
    return changed;
}

/* Tessellates a curved (Cone/Cylinder/Sphere/Torus) face bounded by loop(s),
   whether a genuine simple closed trim polygon or a loop that winds around a
   periodic uv axis (degenerating to a line rather than an enclosed area in
   uv space, e.g. a circle around a cylinder's circumference). Rather than
   triangulating just the loop boundary (which can leave a few large
   ear-clip triangles cutting straight across a curved shape), this
   tessellates the FULL regular surface grid as usual, keeps whichever grid
   cells fall entirely inside the trimmed region, and ear-clip-fills only the
   thin fringe strip between the kept grid and the true trim boundary. The
   same building blocks (prc_build_regular_grid + prc_point_inside_trimmed_
   region) are general enough to later "cut" an already-tessellated surface,
   not just build a trimmed one from scratch.
   use_subdivision_fringe switches the fringe strip itself from that
   ear-clip method to prc_subdivide_trim_boundary_triangle -- used for
   surface types (NURBS/Blend02) whose loop uv mapping is numerically
   projected rather than closed-form, where ear-clip's boundary-conforming
   chords are prone to fan/spike artifacts at sharp corners or noisy
   projected points; Cone/Cylinder/Sphere/Torus keep the original ear-clip
   fringe unchanged.
   loop_to_mesh takes the loops' 3D samples, which have been moved into the surface's own frame, back to the
   frame of the mesh (NULL if they are in it); only the stitch (trim_boundary_stitch) uses it */
static int
prc_tessellate_trimmed_face(prc_context *ctx, prc_data *data, uint32_t shell_index,
    uint32_t face_index, uint32_t geom_count, uint8_t orientation,
    surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info,
    uint32_t num_loops, prc_loop_samples *loop_samples, uint8_t has_wrapping_loop, uint8_t wrap_axis,
    uint8_t use_subdivision_fringe, const prc_exact_geom_transform *loop_to_mesh)
{
    const prc_exact_geom_params *qp = prc_exact_geom_params_for(ctx);
    prc_loop_segment_index *stitch_index = NULL;
    float *surface_positions = NULL;
    uint8_t *pulled = NULL;
    uint8_t *warped = NULL;
    prc_vec2 *all_uv = NULL;
    uint32_t stitch_extra = 0;
    double stitch_distance = 0.0;
    prc_surface_sampling_info adapted_info;
    prc_regular_grid grid = { 0 };
    uint8_t *cell_inside = NULL;
    uint32_t cell_count_u, cell_count_v, i, j, k;
    uint32_t *kept_triangles = NULL;
    uint32_t num_kept_triangles = 0;
    prc_loop_samples *traced_loops = NULL;
    uint32_t num_traced = 0;
    prc_loop_samples true_outer_loop = { 0 };
    uint32_t true_outer_index = (uint32_t)-1;
    prc_loop_samples *combined_loops = NULL;
    uint32_t combined_num_loops;
    uint32_t idx;
    prc_vec2 *fringe_poly_verts = NULL;
    uint32_t fringe_poly_num_verts = 0;
    uint32_t *fringe_poly_triangles = NULL;
    uint32_t fringe_poly_num_triangles = 0;
    prc_vec2 *fringe_verts = NULL;
    uint32_t fringe_num_verts = 0, fringe_verts_cap = 0;
    uint32_t *fringe_triangles = NULL;
    uint32_t fringe_num_triangles = 0, fringe_tris_cap = 0;
    double tolerance;
    double fringe_min_len2;
    prc_exact_geom_tess_data *tess_data;
    uint32_t total_verts, total_triangles, grid_num_verts;
    uint32_t v, t;
    int code;
    uint8_t *cell_processed = NULL;

    /* A loop closed with its first point repeated bounds an area only with at least three distinct points,
       and a point loop stands for the whole surface. A face whose every loop is neither is a sliver that has
       collapsed to a line (or a surface that has collapsed to one: a cylinder of no radius): a loop of two
       coedges that are the same segment, from A to B and from B back to A. It has nothing to draw. Left
       alone, the triangulation of the fringe fails ("No usable outer loop"), and one such face failed the
       whole part. Mark it as a face with nothing to draw, as the planar path does */
    {
        uint32_t loops_with_area = 0;

        for (k = 0; k < num_loops; k++)
        {
            if (loop_samples[k].num_samples > 3 || loop_samples[k].is_point_loop)
                loops_with_area++;
        }
        if (num_loops > 0 && loops_with_area == 0)
        {
            data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
            return 0;
        }
    }

    if (prc_adapt_sampling_to_trim(ctx, prc_exact_geom_params_for(ctx), surface_eval_func, surf_params, sampling_info,
            num_loops, loop_samples, has_wrapping_loop, &adapted_info))
        sampling_info = &adapted_info;

    /* A face whose loops lie off its surface is stitched and warped onto them, which needs a grid whose sag is
       near the stitch distance: its tolerance is the finer one */
    code = prc_build_regular_grid_scaled(ctx, surface_eval_func, surf_params, sampling_info, orientation,
        (qp->trim_boundary_stitch && qp->surface_tolerance_rel > 0.0 &&
         prc_loops_lie_off_surface(ctx, surface_eval_func, surf_params, num_loops, loop_samples,
             prc_stitch_max_distance(ctx, num_loops, loop_samples))) ? PRC_TRIM_OFF_SURFACE_TOLERANCE_SCALE : 1.0,
        &grid);
    if (code < 0)
        return code;
    grid_num_verts = grid.vertex_samples_u * grid.vertex_samples_v;

    cell_count_u = grid.wrap_u ? grid.vertex_samples_u : (grid.vertex_samples_u - 1);
    cell_count_v = grid.wrap_v ? grid.vertex_samples_v : (grid.vertex_samples_v - 1);

    /* True outer boundary for the fringe fill: the surface's own trim loop
   (already flagged is_outer_loop) for the closed case, or a synthetic
   seam-cut ring folding the wrapping loop(s) into an ordinary polygon */
    if (has_wrapping_loop)
    {
        code = prc_build_periodic_outer_loop(ctx, num_loops, loop_samples, wrap_axis, sampling_info, &true_outer_loop);
        if (code < 0)
        {
            if (has_wrapping_loop)
                prc_free(ctx, true_outer_loop.uv_samples);
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_free(ctx, cell_inside);
            prc_free(ctx, kept_triangles);
            prc_free_loop_array(ctx, traced_loops, num_traced);
            return code;
        }
    }
    else
    {
        for (k = 0; k < num_loops; k++)
        {
            if (loop_samples[k].is_outer_loop)
            {
                true_outer_loop = loop_samples[k];
                true_outer_index = k;
                break;
            }
        }
        if (true_outer_index == (uint32_t)-1)
        {
            if (has_wrapping_loop)
                prc_free(ctx, true_outer_loop.uv_samples);
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_free(ctx, cell_inside);
            prc_free(ctx, kept_triangles);
            prc_free_loop_array(ctx, traced_loops, num_traced);
            prc_error(ctx, PRC_ERROR_INTERNAL, "No outer loop found in prc_tessellate_trimmed_face\n");
            return PRC_ERROR_INTERNAL;
        }
    }

#if PRC_DEBUG_TORUS_TRIM
    fprintf(stderr, "=== TRIMMED GRID DEBUG ===\n");
    fprintf(stderr, "Grid samples: u=%u (wrap=%u), v=%u (wrap=%u) | cells: u=%u, v=%u\n",
        grid.vertex_samples_u, grid.wrap_u, grid.vertex_samples_v, grid.wrap_v,
        cell_count_u, cell_count_v);
    fprintf(stderr, "Sampling domain: u=[%.4f, %.4f], v=[%.4f, %.4f]\n",
        sampling_info->start_u, sampling_info->end_u, sampling_info->start_v, sampling_info->end_v);
#endif

    {
        uint8_t *cell_inside_raw = (uint8_t *)prc_calloc(ctx, cell_count_u * cell_count_v, sizeof(uint8_t));
        uint8_t *trim_touched = NULL;
        cell_processed = (uint8_t *)prc_calloc(ctx, cell_count_u * cell_count_v, sizeof(uint8_t));

        cell_inside = (uint8_t *)prc_calloc(ctx, cell_count_u * cell_count_v, sizeof(uint8_t));
        kept_triangles = (uint32_t *)prc_calloc(ctx, cell_count_u * cell_count_v * 6, sizeof(uint32_t));
        if (cell_inside_raw == NULL || cell_inside == NULL || kept_triangles == NULL || cell_processed == NULL)
        {
            if (has_wrapping_loop)
                prc_free(ctx, true_outer_loop.uv_samples);
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_free(ctx, cell_inside_raw);
            prc_free(ctx, cell_inside);
            prc_free(ctx, cell_processed);
            prc_free(ctx, kept_triangles);
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_tessellate_trimmed_face\n");
            return PRC_ERROR_MEMORY;
        }

        /* DYNAMIC BOUNDS CALCULATION: Extract active limits from unrolled seam shape */
        double min_trim_u = true_outer_loop.uv_samples[0].x;
        double max_trim_u = true_outer_loop.uv_samples[0].x;
        double min_trim_v = true_outer_loop.uv_samples[0].y;
        double max_trim_v = true_outer_loop.uv_samples[0].y;

        for (k = 1; k < true_outer_loop.num_samples; k++)
        {
            if (true_outer_loop.uv_samples[k].x < min_trim_u) min_trim_u = true_outer_loop.uv_samples[k].x;
            if (true_outer_loop.uv_samples[k].x > max_trim_u) max_trim_u = true_outer_loop.uv_samples[k].x;
            if (true_outer_loop.uv_samples[k].y < min_trim_v) min_trim_v = true_outer_loop.uv_samples[k].y;
            if (true_outer_loop.uv_samples[k].y > max_trim_v) max_trim_v = true_outer_loop.uv_samples[k].y;
        }

        /* THE QUADRATIC SEARCH IN EXACT GEOMETRY TESSELLATION: HOW IT WORKS, WHAT IT COSTS, WHAT COULD REPLACE IT
           (written 10 December 2026; the measurements are those of 9 December 2026, on main with #359)

           Current design. A cell of the grid is kept only if all four of its corners lie inside the region the
           face's loops bound. Each corner is asked of prc_point_inside_trimmed_region, which walks every sample of
           every loop of the face (a ray-crossing test against each segment: see prc_uv_point_in_polygon). So one
           question costs S, the number of loop samples of the face, and this loop asks four of them for each of
           the N cells: about 4 * N * S segment tests for the face. N is the size of the grid and S the number of
           loop samples; both grow as the tolerances are made finer (a finer surface tolerance makes the grid
           larger, a finer curve precision makes the loops longer), and for a face with a long, finely sampled trim
           on a large grid they grow together, which is why the work is called quadratic. The same walk over all
           the segments is made again by prc_nearest_point_on_trim_loops and by prc_trim_loops_cross_triangle, for
           each triangle that touches the trim in the fringe; those calls are fewer than the ones here but each
           costs S in the same way. The grid corners are asked again and again: a corner shared by four cells is
           asked four times, once from each cell.

           What it costs, as measured. Timed on the large files of the corpus, these scans together (this
           classification, the nearest-point search and the crossing test) are 10 to 30 percent of the time of
           EXACT: 301-105-pro-i 32 percent, dplp670 10 percent. In FAST they are under 2 percent, because FAST's
           grid is small and its loops are short. The rest of the time of EXACT is mostly the evaluation of NURBS
           surfaces in the fringe, so this is not where the time is, and removing the scans entirely would make
           the large EXACT files at most about one third faster.

           What was tried. Classifying each grid vertex once and looking the result up for the four cells that
           share it gives exactly the same cells (bit for bit; 86 of 86 runs identical). It made the classification
           of the grid 3.3 to 3.6 times faster and the whole run 3 to 10 percent faster on large EXACT files.
           It is not in this loop, because it was judged not worth the added code for that gain.

           What could replace it, in order of how much it would save and how much code it needs:
           (1) before a loop's segments are walked, skip the loop if its bounding box in v does not reach the v of
               the point (the crossing test is then run only on the loops that remain);
           (2) build once for each loop a table of where it crosses each row of the grid, and answer each corner
               from the table: this gives the same answer only if the table uses the same floating point
               expression for the crossing as prc_uv_point_in_polygon does, so the cells kept do not change;
           (3) keep the fringe vertices of the trim boundary subdivision, which are now evaluated again for each
               triangle that shares them, so that each is evaluated once (this is not part of the quadratic
               search, but it is the larger share of the time of EXACT).
           Whatever is done must leave the EXACT output as it is, since EXACT is the level that is compared with
           other readers; test it by the hash of the output on the files of the corpus that do exact geometry
           work (46 of 617), as the vertex-once change was. See also the note at
           prc_point_inside_trimmed_region. */
        /* A surface whose fringe is subdivided (NURBS) sends every cell not kept whole to the subdivision, so a
           cell a loop passes through can simply not be kept, however its corners lie */
        if (use_subdivision_fringe && !has_wrapping_loop)
        {
            trim_touched = (uint8_t *)prc_calloc(ctx, (size_t)cell_count_u * cell_count_v, sizeof(uint8_t));
            if (trim_touched != NULL)
                prc_mark_cells_touched_by_loops(num_loops, loop_samples, sampling_info->start_u, sampling_info->end_u,
                    sampling_info->start_v, sampling_info->end_v, cell_count_u, cell_count_v, grid.wrap_u, grid.wrap_v,
                    trim_touched);
        }
        for (j = 0; j < cell_count_v; j++)
        {
            for (i = 0; i < cell_count_u; i++)
            {
                uint32_t vnext_i = (i + 1 == grid.vertex_samples_u && grid.wrap_u) ? 0 : (i + 1);
                uint32_t vnext_j = (j + 1 == grid.vertex_samples_v && grid.wrap_v) ? 0 : (j + 1);
                uint32_t i00 = j * grid.vertex_samples_u + i;
                uint32_t i10 = j * grid.vertex_samples_u + vnext_i;
                uint32_t i11 = vnext_j * grid.vertex_samples_u + vnext_i;
                uint32_t i01 = vnext_j * grid.vertex_samples_u + i;

                if (trim_touched != NULL && trim_touched[(size_t)j * cell_count_u + i])
                    continue;
                if (prc_point_inside_trimmed_region(num_loops, loop_samples, grid.uv[i00]) &&
                    prc_point_inside_trimmed_region(num_loops, loop_samples, grid.uv[i10]) &&
                    prc_point_inside_trimmed_region(num_loops, loop_samples, grid.uv[i11]) &&
                    prc_point_inside_trimmed_region(num_loops, loop_samples, grid.uv[i01]))
                {
                    cell_inside_raw[j * cell_count_u + i] = 1;
                }
            }
        }

        prc_free(ctx, trim_touched);
        trim_touched = NULL;

        /* Sync the erosion pass into cell_inside normally */
        /* Erode the raw classification by one cell in every direction (any
           cell touching a non-kept neighbor, or the true domain edge, is
           excluded) so the kept region's traced outline is always at least
           one cell away from both the true trim boundary and the surface's
           own natural domain edge. Without this, a face whose surface
           domain happens to already match its trim loop (common -- e.g. a
           1/8 torus authored with that as the surface's own domain box)
           leaves an almost-zero-width fringe: the traced outline and the
           true loop become nearly coincident, which is exactly the
           degenerate near-duplicate-collinear-point case that stalls
           ear-clipping. The subdivision fringe doesn't trace an outline or
           ear-clip at all, so it needs none of this -- it just subdivides
           every cell the raw classification didn't already accept whole */

        if (use_subdivision_fringe || has_wrapping_loop)
        {
            memcpy(cell_inside, cell_inside_raw, cell_count_u * cell_count_v * sizeof(uint8_t));
        }
        else
        {
            for (j = 0; j < cell_count_v; j++)
            {
                for (i = 0; i < cell_count_u; i++)
                {
                    if (!cell_inside_raw[j * cell_count_u + i])
                        continue;

                    int32_t ni_left = prc_wrap_cell_index((int32_t)i - 1, cell_count_u, grid.wrap_u);
                    int32_t ni_right = prc_wrap_cell_index((int32_t)i + 1, cell_count_u, grid.wrap_u);
                    int32_t nj_below = prc_wrap_cell_index((int32_t)j - 1, cell_count_v, grid.wrap_v);
                    int32_t nj_above = prc_wrap_cell_index((int32_t)j + 1, cell_count_v, grid.wrap_v);

                    /* A missing neighbor (index < 0) means this cell sits on a
                       non-wrapping axis's domain edge. That must erode just
                       like a non-kept neighbor would: the whole point of this
                       pass (see comment above) is to keep the traced outline
                       at least one cell away from the surface's own domain
                       edge as well as the true trim boundary, which matters
                       whenever a trim loop's edge coincides with that domain
                       edge (e.g. a sub-patch authored with its own surface
                       domain already tightened to its trim box) -- otherwise
                       that edge row/column is never eroded and the traced
                       outline doubles back on the coincident trim edge,
                       producing a zero-width degenerate ring. */
                    uint8_t u_valid = 1;
                    if (grid.wrap_u) {
                        if (ni_left < 0 || ni_right < 0 || !cell_inside_raw[j * cell_count_u + ni_left] || !cell_inside_raw[j * cell_count_u + ni_right]) {
                            u_valid = 0;
                        }
                    }
                    else {
                        if (ni_left < 0 || !cell_inside_raw[j * cell_count_u + ni_left])  u_valid = 0;
                        if (ni_right < 0 || !cell_inside_raw[j * cell_count_u + ni_right]) u_valid = 0;
                    }

                    uint8_t v_valid = 1;
                    if (grid.wrap_v) {
                        if (nj_below < 0 || nj_above < 0 || !cell_inside_raw[nj_below * cell_count_u + i] || !cell_inside_raw[nj_above * cell_count_u + i]) {
                            v_valid = 0;
                        }
                    }
                    else {
                        if (nj_below < 0 || !cell_inside_raw[nj_below * cell_count_u + i]) v_valid = 0;
                        if (nj_above < 0 || !cell_inside_raw[nj_above * cell_count_u + i]) v_valid = 0;
                    }

                    if (u_valid && v_valid)
                    {
                        cell_inside[j * cell_count_u + i] = 1;
                    }
                }
            }
        }

        /* Merge the flags so cell_processed tracks BOTH solid grid vertices and dead space */
        for (k = 0; k < cell_count_u * cell_count_v; k++)
        {
            if (cell_inside[k])
                cell_processed[k] = 1;
        }

        /* Set PRC_DIAG_TRIM_GRID=1 to dump the raw vs. eroded cell
           classification counts for this grid -- useful when a trimmed
           curved face's kept region looks like the wrong size/shape, or
           ear-clipping stalls on its traced boundary afterward */
        if (prc_diag_getenv("PRC_DIAG_TRIM_GRID") != NULL)
        {
            uint32_t raw_inside_count = 0;
            uint32_t eroded_inside_count = 0;
            uint32_t k_cell;

            for (k_cell = 0; k_cell < cell_count_u * cell_count_v; k_cell++) {
                if (cell_inside_raw[k_cell]) raw_inside_count++;
                if (cell_inside[k_cell]) eroded_inside_count++;
            }

            fprintf(stderr, "PRC_DIAG_TRIM_GRID: wrap_u=%u wrap_v=%u has_wrapping_loop=%u wrap_axis=%u "
                "cell_count_u=%u cell_count_v=%u raw_inside=%u eroded_inside=%u\n",
                grid.wrap_u, grid.wrap_v, has_wrapping_loop, wrap_axis,
                cell_count_u, cell_count_v, raw_inside_count, eroded_inside_count);
        }

#if PRC_DEBUG_TORUS_TRIM
        {
            uint32_t raw_cnt = 0, eroded_cnt = 0;
            for (uint32_t c = 0; c < cell_count_u * cell_count_v; c++) {
                if (cell_inside_raw[c]) raw_cnt++;
                if (cell_inside[c]) eroded_cnt++;
            }
            fprintf(stderr, "Cells inside: raw=%u / %u, after_erosion=%u\n",
                raw_cnt, cell_count_u * cell_count_v, eroded_cnt);
            fprintf(stderr, "==========================\n");
        }
#endif

        prc_free(ctx, cell_inside_raw);
    };

    for (j = 0; j < cell_count_v; j++)
    {
        for (i = 0; i < cell_count_u; i++)
        {
            if (cell_inside[j * cell_count_u + i])
            {
                uint32_t vnext_i = (i + 1 == grid.vertex_samples_u && grid.wrap_u) ? 0 : (i + 1);
                uint32_t vnext_j = (j + 1 == grid.vertex_samples_v && grid.wrap_v) ? 0 : (j + 1);
                uint32_t i00 = j * grid.vertex_samples_u + i;
                uint32_t i10 = j * grid.vertex_samples_u + vnext_i;
                uint32_t i11 = vnext_j * grid.vertex_samples_u + vnext_i;
                uint32_t i01 = vnext_j * grid.vertex_samples_u + i;

                if (orientation == 0)
                {
                    kept_triangles[num_kept_triangles * 3 + 0] = i00;
                    kept_triangles[num_kept_triangles * 3 + 1] = i01;
                    kept_triangles[num_kept_triangles * 3 + 2] = i10;
                    num_kept_triangles++;
                    kept_triangles[num_kept_triangles * 3 + 0] = i10;
                    kept_triangles[num_kept_triangles * 3 + 1] = i01;
                    kept_triangles[num_kept_triangles * 3 + 2] = i11;
                    num_kept_triangles++;
                }
                else
                {
                    kept_triangles[num_kept_triangles * 3 + 0] = i00;
                    kept_triangles[num_kept_triangles * 3 + 1] = i10;
                    kept_triangles[num_kept_triangles * 3 + 2] = i01;
                    num_kept_triangles++;
                    kept_triangles[num_kept_triangles * 3 + 0] = i10;
                    kept_triangles[num_kept_triangles * 3 + 1] = i11;
                    kept_triangles[num_kept_triangles * 3 + 2] = i01;
                    num_kept_triangles++;
                }
            }
        }
    }

    if (use_subdivision_fringe || has_wrapping_loop)
    {
        for (j = 0; j < cell_count_v; j++)
        {
            for (i = 0; i < cell_count_u; i++)
            {
                uint32_t vnext_i, vnext_j, i00, i10, i11, i01;
                prc_vec2 uv00, uv10, uv11, uv01;

                if (cell_processed[j * cell_count_u + i])
                    continue;

                vnext_i = (i + 1 == grid.vertex_samples_u && grid.wrap_u) ? 0 : (i + 1);
                vnext_j = (j + 1 == grid.vertex_samples_v && grid.wrap_v) ? 0 : (j + 1);
                i00 = j * grid.vertex_samples_u + i;
                i10 = j * grid.vertex_samples_u + vnext_i;
                i11 = vnext_j * grid.vertex_samples_u + vnext_i;
                i01 = vnext_j * grid.vertex_samples_u + i;

                uv00 = grid.uv[i00];
                uv10 = grid.uv[i10];
                uv11 = grid.uv[i11];
                uv01 = grid.uv[i01];

                /* Prevent backward UV interpolation across the periodic seam */
                if (grid.wrap_u && i + 1 == cell_count_u)
                {
                    uv10.x = sampling_info->end_u;
                    uv11.x = sampling_info->end_u;
                }
                if (grid.wrap_v && j + 1 == cell_count_v)
                {
                    uv01.y = sampling_info->end_v;
                    uv11.y = sampling_info->end_v;
                }

                if (has_wrapping_loop)
                {
                    code = prc_clip_wrapping_triangle_to_loops(ctx, num_loops, loop_samples,
                        uv00, uv10, uv11,
                        &fringe_verts, &fringe_num_verts, &fringe_verts_cap,
                        &fringe_triangles, &fringe_num_triangles, &fringe_tris_cap);
                    if (code >= 0)
                        code = prc_clip_wrapping_triangle_to_loops(ctx, num_loops, loop_samples,
                            uv00, uv11, uv01,
                            &fringe_verts, &fringe_num_verts, &fringe_verts_cap,
                            &fringe_triangles, &fringe_num_triangles, &fringe_tris_cap);
                }
                else
                {
                    code = prc_subdivide_trim_boundary_triangle_ex(ctx, num_loops, loop_samples,
                        uv00, uv10, uv11, 0, prc_exact_geom_params_for(ctx)->trim_boundary_max_depth,
                        &fringe_verts, &fringe_num_verts, &fringe_verts_cap,
                        &fringe_triangles, &fringe_num_triangles, &fringe_tris_cap, prc_exact_geom_params_for(ctx)->trim_boundary_exact_clip);
                    if (code >= 0)
                        code = prc_subdivide_trim_boundary_triangle_ex(ctx, num_loops, loop_samples,
                            uv00, uv11, uv01, 0, prc_exact_geom_params_for(ctx)->trim_boundary_max_depth,
                            &fringe_verts, &fringe_num_verts, &fringe_verts_cap,
                            &fringe_triangles, &fringe_num_triangles, &fringe_tris_cap, prc_exact_geom_params_for(ctx)->trim_boundary_exact_clip);
                }

                if (code < 0)
                {
                    if (has_wrapping_loop)
                        prc_free(ctx, true_outer_loop.uv_samples);
                    prc_free(ctx, grid.uv);
                    prc_free(ctx, grid.verts);
                    prc_free(ctx, cell_inside);
                    prc_free(ctx, kept_triangles);
                    prc_free(ctx, fringe_verts);
                    prc_free(ctx, fringe_triangles);
                    return code;
                }
            }
        }
        goto fringe_done;
    }


    code = prc_trace_kept_region_boundaries(ctx, cell_inside, grid.vertex_samples_u, grid.vertex_samples_v,
        grid.wrap_u, grid.wrap_v, grid.uv, &traced_loops, &num_traced);
    if (code < 0)
    {
        if (has_wrapping_loop)
            prc_free(ctx, true_outer_loop.uv_samples);
        prc_free(ctx, grid.uv);
        prc_free(ctx, grid.verts);
        prc_free(ctx, cell_inside);
        prc_free(ctx, kept_triangles);
        return code;
    }

#if PRC_DEBUG_TESSELLATION_TRACE
    if (has_wrapping_loop)
    {
        uint32_t count_a = (loop_samples[0].num_samples > 0) ? (loop_samples[0].num_samples - 1) : 0;
        fprintf(stderr, "=== SEAM TRANSITION DIAGNOSTIC ===\n");
        fprintf(stderr, "Outer Loop End [Index %u]: UV = (%.6f, %.6f)\n",
            count_a - 1, true_outer_loop.uv_samples[count_a - 1].x, true_outer_loop.uv_samples[count_a - 1].y);
        fprintf(stderr, "Seam Jump Start [Index %u]: UV = (%.6f, %.6f)\n",
            count_a, true_outer_loop.uv_samples[count_a].x, true_outer_loop.uv_samples[count_a].y);
        fprintf(stderr, "Inner Loop Start [Index %u]: UV = (%.6f, %.6f)\n",
            count_a + 1, true_outer_loop.uv_samples[count_a + 1].x, true_outer_loop.uv_samples[count_a + 1].y);
        fprintf(stderr, "==================================\n");
    }

#endif

#if PRC_DEBUG_TESSELLATION_TRACE
    /* ====================================================================
    DIAGNOSTIC DEBUG: Print the unrolled polygon shape right before ear-clipping
    ==================================================================== */
    if (has_wrapping_loop)
    {
        uint32_t sample_count = true_outer_loop.num_samples;
        fprintf(stderr, "=== DIAGNOSTIC: UNROLLED PERIODIC OUTER LOOP POLYGON ===\n");
        fprintf(stderr, "Total vertices in unrolled ring: %u\n", sample_count);
        for (uint32_t d = 0; d < sample_count; d++)
        {
            fprintf(stderr, "  Vertex [%u]: UV = (%.6f, %.6f)\n",
                d, true_outer_loop.uv_samples[d].x, true_outer_loop.uv_samples[d].y);
        }
        fprintf(stderr, "========================================================\n");
    }

#endif

    /* Assemble: [true outer ring] + [traced kept-grid outline(s), holes] +
       [any additional non-wrapping loop not already the outer boundary,
       also a hole -- e.g. a drilled hole inside the trimmed region] */
    if (has_wrapping_loop)
    {
        combined_num_loops = 1;
    }
    else
    {
        combined_num_loops = 1 + num_traced;
    }

    for (k = 0; k < num_loops; k++)
    {
        if (loop_samples[k].wind_u != 0 || loop_samples[k].wind_v != 0 || k == true_outer_index ||
            loop_samples[k].is_point_loop)
            continue;
        combined_num_loops++;
    }

    combined_loops = (prc_loop_samples *)prc_calloc(ctx, combined_num_loops, sizeof(prc_loop_samples));
    if (combined_loops == NULL)
    {
        prc_free(ctx, grid.uv);
        prc_free(ctx, grid.verts);
        prc_free(ctx, cell_inside);
        prc_free(ctx, kept_triangles);
        prc_free_loop_array(ctx, traced_loops, num_traced);
        if (has_wrapping_loop)
            prc_free(ctx, true_outer_loop.uv_samples);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate combined loops in prc_tessellate_trimmed_face\n");
        return PRC_ERROR_MEMORY;
    }

    combined_loops[0] = true_outer_loop;
    combined_loops[0].is_outer_loop = 1;
    idx = 1;
    if (!has_wrapping_loop)
    {
        for (k = 0; k < num_traced; k++)
        {
            combined_loops[idx] = traced_loops[k];
            combined_loops[idx].is_outer_loop = 0;
            idx++;
        }
    }
    for (k = 0; k < num_loops; k++)
    {
        if (loop_samples[k].wind_u != 0 || loop_samples[k].wind_v != 0 || k == true_outer_index ||
            loop_samples[k].is_point_loop)
            continue;
        combined_loops[idx] = loop_samples[k];
        combined_loops[idx].is_outer_loop = 0;
        idx++;
    }

    /* The outline the grid leaves round a trimmed region, and the outline of any hole in
       it, nest inside the face's outer loop and inside each other: the fringe polygons are
       the rings between consecutive levels, not one outer loop with every other loop a hole */
    if (!has_wrapping_loop)
        prc_mark_loops_by_nesting_depth(combined_num_loops, combined_loops);

    code = prc_triangulate_planar_regions(ctx, combined_num_loops, combined_loops,
        &fringe_poly_verts, &fringe_poly_num_verts, &fringe_poly_triangles, &fringe_poly_num_triangles);
    prc_free(ctx, combined_loops);
    prc_free_loop_array(ctx, traced_loops, num_traced);
    if (has_wrapping_loop)
    {
        prc_free(ctx, true_outer_loop.uv_samples);
        true_outer_loop.uv_samples = NULL;
    }
    if (code < 0)
    {
        prc_free(ctx, grid.uv);
        prc_free(ctx, grid.verts);
        prc_free(ctx, cell_inside);
        prc_free(ctx, kept_triangles);
        prc_error(ctx, code, "Failed in prc_triangulate_planar_regions\n");
        return code;
    }

    /* Even out the ear-clip's long thin fans before the edges are split */
    {
        double scale_u, scale_v;
        uint32_t num_swaps = 0;

        prc_surface_uv_scales(ctx, surface_eval_func, surf_params, sampling_info, &scale_u, &scale_v);
        code = prc_swap_fringe_diagonals_delaunay(ctx, fringe_poly_verts, fringe_poly_triangles,
            fringe_poly_num_triangles, scale_u, scale_v, &num_swaps);
        if (code < 0)
        {
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_free(ctx, cell_inside);
            prc_free(ctx, kept_triangles);
            prc_free(ctx, fringe_poly_verts);
            prc_free(ctx, fringe_poly_triangles);
            return code;
        }
    }

#if PRC_DEBUG_TESSELLATION_TRACE
    fprintf(stderr, "=== MESH CONFIGURATION VERIFICATION ===\n");
    fprintf(stderr, "Number of kept regular grid triangles: %u\n", num_kept_triangles);
    fprintf(stderr, "Number of boundary loop vertices for ear-clipping: %u\n", fringe_poly_num_verts);
    fprintf(stderr, "========================================\n");

#endif

    tolerance = (sampling_info->precision_u > sampling_info->precision_v) ?
        sampling_info->precision_u : sampling_info->precision_v;
    /* An edge shorter than 1e-4 of the face's larger uv span is not split, however far the surface
       bends from it, so the splitting stops even where the tolerance cannot be met */
    {
        double span_u = sampling_info->end_u - sampling_info->start_u;
        double span_v = sampling_info->end_v - sampling_info->start_v;
        double span = span_u > span_v ? span_u : span_v;

        fringe_min_len2 = (span * 1e-4) * (span * 1e-4);
    }

    for (t = 0; t < fringe_poly_num_triangles; t++)
    {
        uint32_t i0 = fringe_poly_triangles[t * 3 + 0];
        uint32_t i1 = fringe_poly_triangles[t * 3 + 1];
        uint32_t i2 = fringe_poly_triangles[t * 3 + 2];

        code = prc_split_curved_triangle_edges(ctx, surface_eval_func, surf_params,
            fringe_poly_verts[i0], fringe_poly_verts[i1], fringe_poly_verts[i2], 0, tolerance, fringe_min_len2,
            prc_exact_geom_params_for(ctx)->curved_loop_max_depth,
            &fringe_verts, &fringe_num_verts, &fringe_verts_cap,
            &fringe_triangles, &fringe_num_triangles, &fringe_tris_cap);
        if (code < 0)
        {
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_free(ctx, cell_inside);
            prc_free(ctx, kept_triangles);
            prc_free(ctx, fringe_poly_verts);
            prc_free(ctx, fringe_poly_triangles);
            prc_free(ctx, fringe_verts);
            prc_free(ctx, fringe_triangles);
            return code;
        }
    }
    prc_free(ctx, fringe_poly_verts);
    prc_free(ctx, fringe_poly_triangles);

fringe_done:

    fringe_num_triangles = prc_drop_zero_uv_area_triangles(fringe_verts, fringe_triangles, fringe_num_triangles);
    if (use_subdivision_fringe && fringe_num_triangles > 0 && grid.vertex_samples_u > 1 && grid.vertex_samples_v > 1)
    {
        /* The cell-lattice step at the deepest split: a point this close to another is a cut next to a corner */
        double lat_u = (grid.uv[1].x - grid.uv[0].x) / (double)(1u << prc_exact_geom_params_for(ctx)->trim_boundary_max_depth);
        double lat_v = (grid.uv[grid.vertex_samples_u].y - grid.uv[0].y) / (double)(1u << prc_exact_geom_params_for(ctx)->trim_boundary_max_depth);

        if (lat_u > 0.0 && lat_v > 0.0)
        {
            prc_weld_fringe_vertices(ctx, fringe_verts, fringe_num_verts, grid.uv[0], lat_u, lat_v,
                2e-3 * lat_u, 2e-3 * lat_v);
            fringe_num_triangles = prc_drop_zero_uv_area_triangles(fringe_verts, fringe_triangles, fringe_num_triangles);
        }
    }

    /* Even out the subdivision fringe's thin pieces the way the ear-clip fringe's are (a cut that passes close to
       a corner leaves them), before the vertices are placed on the surface */
    if (use_subdivision_fringe && fringe_num_triangles > 0)
    {
        double sub_scale_u, sub_scale_v;
        uint32_t sub_swaps = 0;

        prc_surface_uv_scales(ctx, surface_eval_func, surf_params, sampling_info, &sub_scale_u, &sub_scale_v);
        code = prc_swap_fringe_diagonals_delaunay(ctx, fringe_verts, fringe_triangles,
            fringe_num_triangles, sub_scale_u, sub_scale_v, &sub_swaps);
        if (code < 0)
        {
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_free(ctx, kept_triangles);
            prc_free(ctx, fringe_verts);
            prc_free(ctx, fringe_triangles);
            return code;
        }
    }


    if (has_wrapping_loop && true_outer_loop.uv_samples != NULL)
    {
        prc_free(ctx, true_outer_loop.uv_samples);
        true_outer_loop.uv_samples = NULL;
    }

    prc_free(ctx, cell_processed);
    prc_free(ctx, cell_inside);

    total_verts = grid_num_verts + fringe_num_verts;
    total_triangles = num_kept_triangles + fringe_num_triangles;
    if (total_triangles == 0)
    {
        /* A region smaller than the level's cells can come out with nothing to draw. The face is left with no
           tessellation (the caller makes it an empty face), which is not an error. */
        prc_free(ctx, grid.uv);
        prc_free(ctx, grid.verts);
        prc_free(ctx, kept_triangles);
        prc_free(ctx, fringe_verts);
        prc_free(ctx, fringe_triangles);
        return 0;
    }

    data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data =
        (prc_exact_geom_tess_data *)prc_calloc(ctx, 1, sizeof(prc_exact_geom_tess_data));
    if (data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data == NULL)
    {
        prc_free(ctx, grid.uv);
        prc_free(ctx, grid.verts);
        prc_free(ctx, kept_triangles);
        prc_free(ctx, fringe_verts);
        prc_free(ctx, fringe_triangles);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data in prc_tessellate_trimmed_face\n");
        return PRC_ERROR_MEMORY;
    }
    tess_data = data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data;

    tess_data->number_of_vertices = total_verts;
    tess_data->vertices = (prc_exact_geom_vertex *)prc_calloc(ctx, total_verts, sizeof(prc_exact_geom_vertex));
    if (tess_data->vertices == NULL)
    {
        prc_free(ctx, grid.uv);
        prc_free(ctx, grid.verts);
        prc_free(ctx, kept_triangles);
        prc_free(ctx, fringe_verts);
        prc_free(ctx, fringe_triangles);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data vertices in prc_tessellate_trimmed_face\n");
        return PRC_ERROR_MEMORY;
    }
    memcpy(tess_data->vertices, grid.verts, grid_num_verts * sizeof(prc_exact_geom_vertex));
    prc_free(ctx, grid.verts);

    if (qp->trim_boundary_stitch)
    {
        stitch_distance = prc_stitch_max_distance(ctx, num_loops, loop_samples);
        if (fringe_num_verts > 0)
        {
            stitch_index = prc_loop_segment_index_new(ctx, num_loops, loop_samples, loop_to_mesh);
            surface_positions = (float *)prc_malloc(ctx, (size_t)fringe_num_verts * 3 * sizeof(float));
            pulled = (uint8_t *)prc_calloc(ctx, fringe_num_verts, sizeof(uint8_t));
            warped = (uint8_t *)prc_calloc(ctx, fringe_num_verts, sizeof(uint8_t));
            if (stitch_index == NULL || surface_positions == NULL || pulled == NULL || warped == NULL)
            {
                /* not stitched; the face is still drawn */
                prc_loop_segment_index_free(ctx, stitch_index);
                prc_free(ctx, surface_positions);
                prc_free(ctx, pulled);
                prc_free(ctx, warped);
                warped = NULL;
                stitch_index = NULL;
                surface_positions = NULL;
                pulled = NULL;
            }
        }
    }

    for (v = 0; v < fringe_num_verts; v++)
    {
        prc_vec3 position = surface_eval_func(ctx, surf_params, fringe_verts[v].x, fringe_verts[v].y);
        prc_vec3 normal;

        if (stitch_index != NULL)
        {
            /* Pull: a vertex on a loop segment goes onto the loop's own polyline (undone below where it turns a
               triangle round) */
            prc_vec3 on_loop;

            surface_positions[(size_t)v * 3 + 0] = (float)position.x;
            surface_positions[(size_t)v * 3 + 1] = (float)position.y;
            surface_positions[(size_t)v * 3 + 2] = (float)position.z;
            if (prc_loop_segment_index_pull(stitch_index, fringe_verts[v], &on_loop))
            {
                double off = prc_vec_dist_between_two_points(on_loop, position);

                if (off <= stitch_distance)
                {
                    position = on_loop;
                    pulled[v] = 1;
                }
                else if (off <= PRC_TRIM_WARP_FAR * stitch_distance)
                {
                    position = on_loop;
                    warped[v] = 1;
                }
            }
        }

        code = prc_compute_loop_vertex_normal(ctx, surface_eval_func, surf_params,
            fringe_verts[v].x, fringe_verts[v].y,
            sampling_info->precision_u, sampling_info->precision_v,
            sampling_info, orientation, &normal);
        if (code < 0)
        {
            prc_loop_segment_index_free(ctx, stitch_index);
            prc_free(ctx, surface_positions);
            prc_free(ctx, pulled);
            prc_free(ctx, warped);
            prc_free(ctx, grid.uv);
            prc_free(ctx, kept_triangles);
            prc_free(ctx, fringe_verts);
            prc_free(ctx, fringe_triangles);
            return code;
        }

        idx = grid_num_verts + v;
        tess_data->vertices[idx].position[0] = (float)position.x;
        tess_data->vertices[idx].position[1] = (float)position.y;
        tess_data->vertices[idx].position[2] = (float)position.z;
        tess_data->vertices[idx].normal[0] = (float)normal.x;
        tess_data->vertices[idx].normal[1] = (float)normal.y;
        tess_data->vertices[idx].normal[2] = (float)normal.z;
    }

    if (stitch_index != NULL)
    {
        (void)prc_stitch_revert_bad_pulls(tess_data->vertices + grid_num_verts, surface_positions, pulled,
            fringe_triangles, fringe_num_triangles);
        prc_loop_segment_index_free(ctx, stitch_index);
        stitch_index = NULL;
        if (warped != NULL && grid.vertex_samples_u > 1 && grid.vertex_samples_v > 1)
        {
            /* A boundary vertex that had to move far, and those round it that follow */
            for (v = 0; v < fringe_num_verts; v++)
                if (pulled[v])
                    warped[v] = 1;
            prc_warp_trim_boundary(ctx, grid.uv, grid_num_verts, fringe_verts, fringe_num_verts, tess_data->vertices,
                surface_positions, warped, stitch_distance, grid.uv[1].x - grid.uv[0].x,
                grid.uv[grid.vertex_samples_u].y - grid.uv[0].y);
        }
    }
    prc_free(ctx, surface_positions);
    prc_free(ctx, pulled);
    prc_free(ctx, warped);
    surface_positions = NULL;
    pulled = NULL;
    warped = NULL;

    /* Turn round the slivers that face backwards, now their corners are on the surface */
    {
        uint32_t num_swaps = 0;

        code = prc_swap_reversed_fringe_diagonals(ctx, fringe_verts, tess_data->vertices + grid_num_verts,
            fringe_triangles, fringe_num_triangles, orientation == 0 ? -1.0 : 1.0, &num_swaps);
        if (code < 0)
        {
            prc_free(ctx, grid.uv);
            prc_free(ctx, kept_triangles);
            prc_free(ctx, fringe_verts);
            prc_free(ctx, fringe_triangles);
            return code;
        }
    }
    if (qp->trim_boundary_stitch)
    {
        /* The uv of every vertex, with room for the loop points the stitch adds */
        uint32_t extra = 0, li;

        for (li = 0; li < num_loops; li++)
            if (loop_samples[li].uv_samples != NULL && loop_samples[li].samples != NULL && loop_samples[li].num_samples > 1)
                extra += loop_samples[li].num_samples - 1;
        all_uv = (prc_vec2 *)prc_calloc(ctx, (size_t)total_verts + extra, sizeof(prc_vec2));
        if (all_uv != NULL)
        {
            memcpy(all_uv, grid.uv, (size_t)grid_num_verts * sizeof(prc_vec2));
            memcpy(all_uv + grid_num_verts, fringe_verts, (size_t)fringe_num_verts * sizeof(prc_vec2));
        }
        stitch_extra = extra;
    }
    prc_free(ctx, grid.uv);
    prc_free(ctx, fringe_verts);

    tess_data->number_of_triangles = total_triangles;
    tess_data->triangles = (uint32_t *)prc_calloc(ctx, total_triangles > 0 ? (size_t)total_triangles * 3 : 1, sizeof(uint32_t));
    if (tess_data->triangles == NULL)
    {
        prc_free(ctx, all_uv);
        prc_free(ctx, kept_triangles);
        prc_free(ctx, fringe_triangles);
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data triangles in prc_tessellate_trimmed_face\n");
        return PRC_ERROR_MEMORY;
    }
    memcpy(tess_data->triangles, kept_triangles, num_kept_triangles * 3 * sizeof(uint32_t));
    prc_free(ctx, kept_triangles);

    for (t = 0; t < fringe_num_triangles; t++)
    {
        uint32_t i0 = fringe_triangles[t * 3 + 0] + grid_num_verts;
        uint32_t i1 = fringe_triangles[t * 3 + 1] + grid_num_verts;
        uint32_t i2 = fringe_triangles[t * 3 + 2] + grid_num_verts;
        uint32_t out_idx = (num_kept_triangles + t) * 3;

        if (orientation == 0)
        {
            tess_data->triangles[out_idx + 0] = i0;
            tess_data->triangles[out_idx + 1] = i2;
            tess_data->triangles[out_idx + 2] = i1;
        }
        else
        {
            tess_data->triangles[out_idx + 0] = i0;
            tess_data->triangles[out_idx + 1] = i1;
            tess_data->triangles[out_idx + 2] = i2;
        }
    }
    prc_free(ctx, fringe_triangles);

    if (all_uv != NULL)
    {
        /* Insert: every loop point becomes a vertex of the mesh */
        prc_stitch_normal_ctx nc;
        uint32_t inserted = 0;

        nc.ctx = ctx;
        nc.surface_eval_func = surface_eval_func;
        nc.surf_params = surf_params;
        nc.sampling_info = sampling_info;
        nc.orientation = orientation;
        code = prc_stitch_insert_loop_points(ctx, num_loops, loop_samples, loop_to_mesh, stitch_distance,
            prc_stitch_normal_at, &nc, all_uv, total_verts + stitch_extra, tess_data, &inserted);
        prc_free(ctx, all_uv);
        if (code < 0)
            return code;
    }
    if (qp->trim_boundary_stitch)
        (void)prc_drop_degenerate_triangles(tess_data);

    return 0;
}


/* The transform a surface carries (the one its evaluation applies last), or NULL if it has none or is of a type
   that does not */
static prc_exact_geom_transform *
prc_surface_exact_transform(prc_type_surf *surface)
{
    switch (surface->surface_type)
    {
    case PRC_TYPE_SURF_FromCurves:
        return &surface->surf_fromcurves->exact_geom_transform;
    case PRC_TYPE_SURF_Cone:
        return &surface->surf_cone->exact_geom_transform;
    case PRC_TYPE_SURF_Cylinder:
        return &surface->surf_cylinder->exact_geom_transform;
    case PRC_TYPE_SURF_Sphere:
        return &surface->surf_sphere->exact_geom_transform;
    case PRC_TYPE_SURF_Torus:
        return &surface->surf_torus->exact_geom_transform;
    case PRC_TYPE_SURF_Cylindrical:
        return &surface->surf_cylindrical->exact_geom_transform;
    case PRC_TYPE_SURF_Extrusion:
        return &surface->surf_extrusion->exact_geom_transform;
    case PRC_TYPE_SURF_Revolution:
        return &surface->surf_revolution->exact_geom_transform;
    case PRC_TYPE_SURF_Plane:
        return &surface->surf_plane->exact_geom_transform;
    case PRC_TYPE_SURF_Offset:
        return &surface->surf_offset->exact_geom_transform;
    case PRC_TYPE_SURF_Blend02:
        return &surface->surf_blend02->exact_geom_transform;
    case PRC_TYPE_SURF_Blend01:
        return &surface->surf_blend01->exact_geom_transform;
    case PRC_TYPE_SURF_Blend03:
        return &surface->surf_blend03->exact_geom_transform;
    default:
        return NULL;
    }
}

static int
prc_get_surface_transform_inverse(prc_context *ctx, prc_type_surf *surface,
    prc_exact_geom_transform *inverse_transform)
{
    prc_exact_geom_transform *exact_transform = prc_surface_exact_transform(surface);
    int code;

    inverse_transform->is_identity = 1;

    if (exact_transform != NULL && !exact_transform->is_identity)
    {
        /* First compute the inverse matrix */
        code = prc_invert_exact_transform(ctx, exact_transform, inverse_transform);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_invert_exact_transform\n");
            return code;
        }
    }
    return 0;
}

/* The transform that takes the loops' 3D samples, once prc_map_loops_to_surface has moved them into the
   surface's own frame, back to the frame of the mesh. NULL if they are in it. */
static const prc_exact_geom_transform *
prc_get_surface_forward_transform(prc_type_surf *surface)
{
    prc_exact_geom_transform *exact_transform = prc_surface_exact_transform(surface);

    return (exact_transform != NULL && !exact_transform->is_identity) ? exact_transform : NULL;
}

/* A cone's single trim loop can itself detour out to the apex and back
   (e.g. one loop built from a full circumference circle, a line down to
   the apex, a degenerate zero-radius "circle" sampled entirely at the
   apex, then a line back to the circle) instead of the apex being its own
   dedicated loop -- this samples as one combined loop with a long run of
   coincident apex points buried in the middle, which is_point_loop (a
   whole-loop check) does not catch. atan2 is exactly as meaningless there
   as for a whole-loop point loop, and unwrapping straight through that run
   corrupts the whole loop's wind_u. Detect any such embedded run by local
   (post-inverse-transform) radius and split it out into its own point
   loop, leaving the remaining samples as a clean circumference loop -- the
   same shape the dedicated-point-loop case already handles via
   prc_tessellate_cone_apex_fan_face. Reallocates *loop_samples_ptr and
   updates *num_loops_ptr in place only when a split actually happens. */
static int
prc_split_cone_apex_runs(prc_context *ctx, prc_type_surf *surface, uint32_t *num_loops_ptr, prc_loop_samples **loop_samples_ptr)
{
    uint32_t orig_num_loops = *num_loops_ptr;
    prc_loop_samples *loops = *loop_samples_ptr;
    prc_exact_geom_transform inverse_transform;
    uint32_t *run_start_arr = NULL, *run_end_arr = NULL;
    prc_vec3 *apex_point_arr = NULL;
    uint32_t num_splits = 0;
    uint32_t k;
    int code;

    if (surface->surface_type != PRC_TYPE_SURF_Cone || orig_num_loops == 0 || loops == NULL)
        return 0;

    code = prc_get_surface_transform_inverse(ctx, surface, &inverse_transform);
    if (code < 0)
        return code;

    run_start_arr = (uint32_t *)prc_calloc(ctx, orig_num_loops, sizeof(uint32_t));
    run_end_arr = (uint32_t *)prc_calloc(ctx, orig_num_loops, sizeof(uint32_t));
    apex_point_arr = (prc_vec3 *)prc_calloc(ctx, orig_num_loops, sizeof(prc_vec3));
    if (run_start_arr == NULL || run_end_arr == NULL || apex_point_arr == NULL)
    {
        prc_free(ctx, run_start_arr);
        prc_free(ctx, run_end_arr);
        prc_free(ctx, apex_point_arr);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_split_cone_apex_runs\n");
        return PRC_ERROR_MEMORY;
    }

    for (k = 0; k < orig_num_loops; k++)
    {
        prc_loop_samples *loop = &loops[k];
        uint32_t n = loop->num_samples;
        uint32_t run_start = (uint32_t)-1, run_end = (uint32_t)-1;
        double max_radius = 0.0;
        uint32_t i;

        run_start_arr[k] = (uint32_t)-1;

        if (loop->is_point_loop || n < 6)
            continue;

        for (i = 0; i < n; i++)
        {
            prc_vec3 p = inverse_transform.is_identity ? loop->samples[i] :
                prc_exact_geom_apply_transform(ctx, &inverse_transform, loop->samples[i]);
            double radius = sqrt(p.x * p.x + p.y * p.y);

            if (radius > max_radius)
                max_radius = radius;
        }

        {
            double tol = fmax(max_radius * 1e-6, 1e-9);

            for (i = 0; i < n; i++)
            {
                prc_vec3 p = inverse_transform.is_identity ? loop->samples[i] :
                    prc_exact_geom_apply_transform(ctx, &inverse_transform, loop->samples[i]);
                double radius = sqrt(p.x * p.x + p.y * p.y);

                if (radius <= tol)
                {
                    if (run_start == (uint32_t)-1)
                        run_start = i;
                    run_end = i;
                }
                else if (run_start != (uint32_t)-1)
                {
                    break;   /* only ever expect one embedded apex run */
                }
            }
        }

        /* Require a genuine interior run: not the whole loop, and not
           touching either end (a run touching the start/end would mean the
           apex coincides with the loop's own closing point, a shape this
           scan is not built to split) */
        if (run_start == (uint32_t)-1 || run_start == 0 || run_end >= n - 1)
            continue;

        run_start_arr[k] = run_start;
        run_end_arr[k] = run_end;
        apex_point_arr[k] = loop->samples[run_start];
        num_splits++;
    }

    if (num_splits == 0)
    {
        prc_free(ctx, run_start_arr);
        prc_free(ctx, run_end_arr);
        prc_free(ctx, apex_point_arr);
        return 0;
    }

    {
        prc_loop_samples *new_loops = (prc_loop_samples *)prc_calloc(ctx, orig_num_loops + num_splits, sizeof(prc_loop_samples));
        uint32_t next_new_loop = orig_num_loops;

        if (new_loops == NULL)
        {
            prc_free(ctx, run_start_arr);
            prc_free(ctx, run_end_arr);
            prc_free(ctx, apex_point_arr);
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate split loops in prc_split_cone_apex_runs\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(new_loops, loops, orig_num_loops * sizeof(prc_loop_samples));
        prc_free(ctx, loops);

        /* The old array is gone, so the caller is handed the new one now, with its full count (the entries not
           yet made are zero, and have no samples to release). If one of the allocations below fails, the caller
           releases the loops from the array it holds, and must not be left holding the one that was freed. */
        *loop_samples_ptr = new_loops;
        *num_loops_ptr = orig_num_loops + num_splits;

        for (k = 0; k < orig_num_loops; k++)
        {
            prc_loop_samples *loop;
            prc_loop_samples *point_loop;
            uint32_t run_start = run_start_arr[k], run_end = run_end_arr[k];
            uint32_t n, kept_count, pos, i;
            prc_vec3 *kept;

            if (run_start == (uint32_t)-1)
                continue;

            loop = &new_loops[k];
            n = loop->num_samples;
            kept_count = n - (run_end - run_start + 1);
            kept = (prc_vec3 *)prc_calloc(ctx, kept_count, sizeof(prc_vec3));
            if (kept == NULL)
            {
                prc_free(ctx, run_start_arr);
                prc_free(ctx, run_end_arr);
                prc_free(ctx, apex_point_arr);
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate reduced loop in prc_split_cone_apex_runs\n");
                return PRC_ERROR_MEMORY;
            }
            pos = 0;
            for (i = 0; i < run_start; i++)
                kept[pos++] = loop->samples[i];
            for (i = run_end + 1; i < n; i++)
                kept[pos++] = loop->samples[i];

            prc_free(ctx, loop->samples);
            loop->samples = kept;
            loop->num_samples = kept_count;

            point_loop = &new_loops[next_new_loop++];
            memset(point_loop, 0, sizeof(*point_loop));
            point_loop->num_samples = 2;
            point_loop->samples = (prc_vec3 *)prc_calloc(ctx, 2, sizeof(prc_vec3));
            if (point_loop->samples == NULL)
            {
                prc_free(ctx, run_start_arr);
                prc_free(ctx, run_end_arr);
                prc_free(ctx, apex_point_arr);
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate apex point loop in prc_split_cone_apex_runs\n");
                return PRC_ERROR_MEMORY;
            }
            point_loop->samples[0] = apex_point_arr[k];
            point_loop->samples[1] = apex_point_arr[k];
            point_loop->is_point_loop = 1;
        }

        *loop_samples_ptr = new_loops;
        *num_loops_ptr = orig_num_loops + num_splits;
    }

    prc_free(ctx, run_start_arr);
    prc_free(ctx, run_end_arr);
    prc_free(ctx, apex_point_arr);
    return 0;
}

/* Finds the loop whose uv polygon contains a sample point from every other
   loop and marks it as the outer one (the rest are holes). Only meaningful
   when every loop is a genuine simple closed polygon in uv space (i.e. none
   of them wind around a periodic axis -- see wind_u/wind_v).

   When no loop contains all the others and allow_regions is set (a planar
   face), the face is taken to be several separate regions, as when a writer
   merges coplanar end caps into one face: every loop that no other loop
   contains is marked outer, and prc_triangulate_planar_regions gives each
   its own holes */
/* A loop whose samples are all one point in uv (the edge of a degenerate vertex loop) has no
   interior: it is neither the outer loop nor inside another */
static int
prc_loop_is_uv_point(const prc_loop_samples *loop)
{
    uint32_t i;

    if (loop->num_samples == 0 || loop->uv_samples == NULL)
        return 0;
    for (i = 1; i < loop->num_samples; i++)
    {
        if (fabs(loop->uv_samples[i].x - loop->uv_samples[0].x) > 1e-12 ||
            fabs(loop->uv_samples[i].y - loop->uv_samples[0].y) > 1e-12)
            return 0;
    }
    return 1;
}

/* On a surface that closes on itself the loops of a face are mapped to uv one at a time, so a hole
   can come out a whole period away from the outer loop that contains it (u = -1.3 for a hole in a
   sector that runs from u = 1.57 to 2 pi). Shifts each loop whose first sample is outside the
   largest loop by a whole period (0 = not periodic in that direction) when that puts it inside */
void
prc_shift_loops_into_largest(uint32_t num_loops, prc_loop_samples *loop_samples, double period_u,
    double period_v)
{
    uint32_t k, i, ref = num_loops;
    double best_area = -1.0;

    for (k = 0; k < num_loops; k++)
    {
        double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300, area;

        if (loop_samples[k].num_samples < 4 || loop_samples[k].uv_samples == NULL)
            continue;
        for (i = 0; i < loop_samples[k].num_samples; i++)
        {
            prc_vec2 p = loop_samples[k].uv_samples[i];

            if (p.x < u0) u0 = p.x;
            if (p.x > u1) u1 = p.x;
            if (p.y < v0) v0 = p.y;
            if (p.y > v1) v1 = p.y;
        }
        area = (u1 - u0) * (v1 - v0);
        if (area > best_area)
        {
            best_area = area;
            ref = k;
        }
    }
    if (ref == num_loops)
        return;

    for (k = 0; k < num_loops; k++)
    {
        int su, sv;

        if (k == ref || loop_samples[k].num_samples == 0 || loop_samples[k].uv_samples == NULL)
            continue;
        if (prc_uv_point_in_polygon(loop_samples[k].uv_samples[0], loop_samples[ref].num_samples,
                loop_samples[ref].uv_samples))
            continue;

        for (su = -1; su <= 1; su++)
        {
            for (sv = -1; sv <= 1; sv++)
            {
                prc_vec2 p = loop_samples[k].uv_samples[0];
                double du = su * period_u, dv = sv * period_v;

                if ((su != 0 && period_u == 0.0) || (sv != 0 && period_v == 0.0) || (su == 0 && sv == 0))
                    continue;
                p.x += du;
                p.y += dv;
                if (prc_uv_point_in_polygon(p, loop_samples[ref].num_samples, loop_samples[ref].uv_samples))
                {
                    for (i = 0; i < loop_samples[k].num_samples; i++)
                    {
                        loop_samples[k].uv_samples[i].x += du;
                        loop_samples[k].uv_samples[i].y += dv;
                    }
                    su = 2;
                    break;
                }
            }
        }
    }
}

int
prc_assign_outer_loop_by_nesting(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    int allow_regions)
{
    uint32_t candidate, other;
    int outer_found = 0;

    for (candidate = 0; candidate < num_loops && !outer_found; candidate++)
    {
        int contains_all = 1;

        if (prc_loop_is_uv_point(&loop_samples[candidate]))
            continue;

        for (other = 0; other < num_loops; other++)
        {
            if (other == candidate)
                continue;

            if (prc_loop_is_uv_point(&loop_samples[other]))
                continue;

            if (loop_samples[other].num_samples == 0 ||
                !prc_uv_point_in_polygon(loop_samples[other].uv_samples[0],
                    loop_samples[candidate].num_samples, loop_samples[candidate].uv_samples))
            {
                contains_all = 0;
                break;
            }
        }

        if (contains_all)
        {
            loop_samples[candidate].is_outer_loop = 1;
            outer_found = 1;
        }
    }

    if (!outer_found && allow_regions)
    {
        uint32_t depth_zero = 0;

        for (candidate = 0; candidate < num_loops; candidate++)
        {
            int contained = 0;

            for (other = 0; other < num_loops && !contained; other++)
            {
                if (other == candidate || loop_samples[candidate].num_samples == 0)
                    continue;
                if (loop_samples[other].num_samples > 3 &&
                    prc_uv_point_in_polygon(loop_samples[candidate].uv_samples[0],
                        loop_samples[other].num_samples, loop_samples[other].uv_samples))
                    contained = 1;
            }
            if (!contained)
            {
                loop_samples[candidate].is_outer_loop = 1;
                depth_zero++;
            }
        }
        outer_found = depth_zero > 0;
    }

    if (!outer_found)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "Could not determine outer loop in prc_assign_outer_loop_by_nesting\n");
        return PRC_ERROR_INTERNAL;
    }

    return 0;
}

/* An interval end that stands for infinity: 10000 (the interval a file gives an infinite cylinder) or
   infinite_param */
static int
prc_is_infinite_bound(double bound)
{
    return fabs(fabs(bound) - 10000.0) < 1e-6 || fabs(fabs(bound) - PRC_INFINITE_PARAM) < 1e-6;
}

/* Whether a face has no outline and no end to it: a plane, cylinder or cone with no loop at all and a
   domain that ends at 10000 or 12345 (a file gives an infinite cylinder the interval of 10000, and a plane
   12345). Such a face is the size of the interval, many times the part, and is not drawn.

   A face that does have loops is drawn from them, whatever their coordinates. In a compressed brep a line
   stores its ends as points, and infinite_param, the value that stands for infinity in an interval, is then
   only a coordinate like any other: a plane bounded by lines out to 12345 is a plane 24,690 across, and the
   readers that have been checked draw it as that. (An earlier test here, for loop points 12345 from the
   origin, left such a plane out.) */
static int
prc_face_reaches_infinity(uint32_t surface_type, uint32_t num_loops, const prc_loop_samples *loop_samples,
    const prc_surface_sampling_info *sampling_info)
{
    if (num_loops != 0 && loop_samples != NULL)
        return 0;
    if (surface_type != PRC_TYPE_SURF_Plane && surface_type != PRC_TYPE_SURF_Cylinder &&
        surface_type != PRC_TYPE_SURF_Cone)
        return 0;
    return prc_is_infinite_bound(sampling_info->start_u) || prc_is_infinite_bound(sampling_info->end_u) ||
        prc_is_infinite_bound(sampling_info->start_v) || prc_is_infinite_bound(sampling_info->end_v);
}

/* Here if we have multiple loops we may need to assign them as inner or outer
   loops. This seems very messy in the specification so this may need some work
   here */
static int
prc_assign_loop_inner_outer(prc_context *ctx, prc_topo_face *topo_face, uint8_t orientation,
    uint8_t topo_context_behavior, uint32_t num_loops, prc_loop_samples *loop_samples,
    uint32_t surface_type)
{
    uint8_t first_loop_is_outer = topo_context_behavior & PRC_CONTEXT_OuterLoopsFirst;

    if (num_loops == 0)
        return 0;

    /* If number of loops is one then that is the outer loop and there
       are no inner loops or if first_loop_is_outer is true */
    if (num_loops == 1 || first_loop_is_outer == 1)
    {
        loop_samples->is_outer_loop = 1;
        return 0;
    }

    /* The spec is a little funny with respect to index_of_output_loop description
       for the face. In one spot it says . If PRC_CONTEXT_OuterLoopsFirst
       is set to TRUE in the topological context the face is contained in,
       the index of the outer loop shall be defined. But if PRC_CONTEXT_OuterLoopsFirst
       then I would think 0 would be the index as that one is first.... */
    if (topo_face->index_of_outer_loop != -1 && topo_face->index_of_outer_loop < num_loops)
    {
        loop_samples[topo_face->index_of_outer_loop].is_outer_loop = 1;
    }
    else
    {
        uint32_t k;
        uint8_t any_wraps = 0;

        /* Now we have to figure out the outer loop by brute force. This is
           going to depend upon the surface type.  For some surfaces, the loop
           may actually be a straight line on the surface. Think of a loop going
           around the circumference of a cylinder. In this case, this loop is
           really just a boundary edge. If you have two of these you have two edges */
        for (k = 0; k < num_loops; k++)
        {
            if (loop_samples[k].wind_u != 0 || loop_samples[k].wind_v != 0)
            {
                any_wraps = 1;
                break;
            }
        }

        switch (surface_type)
        {
        case PRC_TYPE_SURF_FromCurves:
        {
            break;
        }

        /* A wrapping loop divides the surface along a periodic axis
           rather than nesting inside another loop's polygon, so the
           nesting test below does not apply to it -- that case is
           instead handled directly by prc_tessellate_surface via each
           loop's wind_u/wind_v (see prc_tessellate_periodic_face_from_loops) */
        case PRC_TYPE_SURF_Cone:
        case PRC_TYPE_SURF_Cylinder:
        {
            if (any_wraps)
                break;

            /* A cone trimmed to a sector has the apex as a point loop, which lies in no polygon,
               and an open arc, which encloses nothing: the arc is the outer loop and the
               tessellation (prc_tessellate_cone_apex_fan_face) fans it from the apex */
            if (surface_type == PRC_TYPE_SURF_Cone && num_loops == 2 &&
                loop_samples[0].is_point_loop != loop_samples[1].is_point_loop)
            {
                loop_samples[loop_samples[0].is_point_loop ? 1 : 0].is_outer_loop = 1;
                break;
            }

            prc_shift_loops_into_largest(num_loops, loop_samples, 6.283185307179586, 0.0);
            return prc_assign_outer_loop_by_nesting(ctx, num_loops, loop_samples, 0);
        }

        /* For a Torus or the sphere we could have concentric wrapping rings. We must
           set the outer loop role to the larger bounding domain or greater
           radius profile */
        case PRC_TYPE_SURF_Torus:
        case PRC_TYPE_SURF_Sphere:
        {
            if (any_wraps)
            {
                uint32_t outer_idx = 0;
                uint32_t k;

                // 1. DYNAMIC AXIS DETECTION: Check if loops wrap V (1) or U (0)
                // We check loop 0 as a representative baseline sample
                uint8_t active_wrap_axis = (loop_samples[0].wind_v != 0) ? 1 : 0;

                if (active_wrap_axis == 0)
                {
                    /* For U-wrapping loops: the loop closer to V = 0
                        defines the wide outer radius footprint of the tube */
                    double min_v_val = loop_samples[0].uv_samples[0].y;
                    uint32_t s_count0 = (loop_samples[0].num_samples > 0) ? (loop_samples[0].num_samples - 1) : 0;

                    for (uint32_t i = 1; i < s_count0; i++)
                    {
                        if (loop_samples[0].uv_samples[i].y < min_v_val)
                            min_v_val = loop_samples[0].uv_samples[i].y;
                    }

                    for (k = 1; k < num_loops; k++)
                    {
                        uint32_t s_count_k = (loop_samples[k].num_samples > 0) ? (loop_samples[k].num_samples - 1) : 0;
                        if (s_count_k == 0) continue;

                        double test_min_v = loop_samples[k].uv_samples[0].y;
                        for (uint32_t i = 1; i < s_count_k; i++)
                        {
                            if (loop_samples[k].uv_samples[i].y < test_min_v)
                                test_min_v = loop_samples[k].uv_samples[i].y;
                        }

                        if (test_min_v < min_v_val)
                        {
                            min_v_val = test_min_v;
                            outer_idx = k;
                        }
                    }
                }
                else
                {
                    /* For V-wrapping loops: the loop closer to U = 0
                        defines the outer bounding base anchor */
                    double min_u_val = loop_samples[0].uv_samples[0].x;
                    uint32_t s_count0 = (loop_samples[0].num_samples > 0) ? (loop_samples[0].num_samples - 1) : 0;

                    for (uint32_t i = 1; i < s_count0; i++)
                    {
                        if (loop_samples[0].uv_samples[i].x < min_u_val)
                            min_u_val = loop_samples[0].uv_samples[i].x;
                    }

                    for (k = 1; k < num_loops; k++)
                    {
                        uint32_t s_count_k = (loop_samples[k].num_samples > 0) ? (loop_samples[k].num_samples - 1) : 0;
                        if (s_count_k == 0) continue;

                        double test_min_u = loop_samples[k].uv_samples[0].x;
                        for (uint32_t i = 1; i < s_count_k; i++)
                        {
                            if (loop_samples[k].uv_samples[i].x < test_min_u)
                                test_min_u = loop_samples[k].uv_samples[i].x;
                        }

                        if (test_min_u < min_u_val)
                        {
                            min_u_val = test_min_u;
                            outer_idx = k;
                        }
                    }
                }

                // 2. ASSIGN OUTER FLAG: Inform the tessellator who the base anchor is
                loop_samples[outer_idx].is_outer_loop = 1;

                // 3. ENFORCE OPPOSITE WINDING: Flip the inner loop if it runs parallel
                if (num_loops == 2)
                {
                    uint32_t inner_idx = (outer_idx == 0) ? 1 : 0;
                    int32_t wind_outer = active_wrap_axis ? loop_samples[outer_idx].wind_v : loop_samples[outer_idx].wind_u;
                    int32_t wind_inner = active_wrap_axis ? loop_samples[inner_idx].wind_v : loop_samples[inner_idx].wind_u;

                    if (wind_outer == wind_inner)
                    {
                        // 1. EXTRACT THE BODY COUNT: Isolate the unique vertices by ignoring the end slot
                        uint32_t body_count = loop_samples[inner_idx].num_samples - 1;

                        // 2. REVERSE THE 3D WORLD COORDINATE BODY ELEMENTS
                        for (uint32_t i = 0; i < body_count / 2; i++)
                        {
                            prc_vec3 temp = loop_samples[inner_idx].samples[i];
                            loop_samples[inner_idx].samples[i] = loop_samples[inner_idx].samples[body_count - 1 - i];
                            loop_samples[inner_idx].samples[body_count - 1 - i] = temp;
                        }

                        // 3. REVERSE THE 2D UV PARAMETRIC COORDINATE BODY ELEMENTS
                        for (uint32_t i = 0; i < body_count / 2; i++)
                        {
                            prc_vec2 temp = loop_samples[inner_idx].uv_samples[i];
                            loop_samples[inner_idx].uv_samples[i] = loop_samples[inner_idx].uv_samples[body_count - 1 - i];
                            loop_samples[inner_idx].uv_samples[body_count - 1 - i] = temp;
                        }

                        // 4. SYNCHRONIZE THE END CAP DUPLICATE: 
                        // Re-copy the newly assigned start point back to the very last index slot
                        uint32_t last_slot_idx = loop_samples[inner_idx].num_samples - 1;
                        loop_samples[inner_idx].samples[last_slot_idx] = loop_samples[inner_idx].samples[0];
                        loop_samples[inner_idx].uv_samples[last_slot_idx] = loop_samples[inner_idx].uv_samples[0];

                        // 5. Update the winding states natively
                        loop_samples[inner_idx].wind_u = -loop_samples[inner_idx].wind_u;
                        loop_samples[inner_idx].wind_v = -loop_samples[inner_idx].wind_v;
                    }
                }
                break;
            }
            prc_shift_loops_into_largest(num_loops, loop_samples, 6.283185307179586,
                surface_type == PRC_TYPE_SURF_Torus ? 6.283185307179586 : 0.0);
            return prc_assign_outer_loop_by_nesting(ctx, num_loops, loop_samples, 0);
        }

        case PRC_TYPE_SURF_Cylindrical:
        {
            break;
        }

        case PRC_TYPE_SURF_Extrusion:
        {
            break;
        }

        case PRC_TYPE_SURF_Revolution:
        {
            break;
        }

        case PRC_TYPE_SURF_Plane:
        {
            /* In the case of a plane, there is one loop that is the outer
               boundary and all the others are holes, unless the loops are
               disjoint regions of one face (see prc_assign_outer_loop_by_nesting) */
            return prc_assign_outer_loop_by_nesting(ctx, num_loops, loop_samples, 1);
        }

        case PRC_TYPE_SURF_Offset:
        {
            break;
        }

        case PRC_TYPE_SURF_NURBS:
        {
            /* A NURBS surface that closes on itself (see prc_nurbs_surface_is_closed)
               has loops that wind round it, like a cylinder's; those divide the
               surface along the closed axis rather than nesting, and are handled
               by prc_tessellate_surface via each loop's wind_u/wind_v. Otherwise,
               like Plane, this is plain point-in-polygon nesting. */
            if (any_wraps)
                break;

            return prc_assign_outer_loop_by_nesting(ctx, num_loops, loop_samples, 0);
        }

        case PRC_TYPE_SURF_Blend02:
        {
            break;
        }

        case PRC_TYPE_SURF_Blend01:
        {
            break;
        }

        default:
            return 0;
        }
    }

    return 0;
}


/* Rewrites one coordinate (x if use_y_component is 0, else y) of a closed
   loop's uv samples into a continuous unwrapped polyline, undoing the 2*pi
   branch cuts atan2 introduces between consecutive samples, and reports how
   many full turns the loop winds around that axis before closing back up (0
   if it does not wrap, i.e. it is a genuine simple polygon on this axis) */
static int32_t
prc_unwrap_angular_component(prc_vec2 *pts, uint32_t count, uint8_t use_y_component)
{
    uint32_t j;
    double total;

    if (count < 2)
        return 0;

    for (j = 1; j < count; j++)
    {
        double prev = use_y_component ? pts[j - 1].y : pts[j - 1].x;
        double curr = use_y_component ? pts[j].y : pts[j].x;
        double delta = curr - prev;

        delta -= (2.0 * PRC_PI) * floor((delta + PRC_PI) / (2.0 * PRC_PI));
        if (use_y_component)
            pts[j].y = prev + delta;
        else
            pts[j].x = prev + delta;
    }

    total = (use_y_component ? pts[count - 1].y : pts[count - 1].x) -
        (use_y_component ? pts[0].y : pts[0].x);

    return (int32_t)lround(total / (2.0 * PRC_PI));
}

static double
prc_map_to_two_pi(double angle)
{
    if (angle < 0.0)
    {
        angle += 2.0 * PRC_PI;
    }
    return angle;
}

/* Ensure that the periodic curves are mapped to the proper range (e.g. 0 to 2pi) */
static void
prc_normalize_periodic_loop_phase(prc_loop_samples *loop_samples, uint32_t loop_idx,
    uint8_t use_y_component)
{
    prc_loop_samples *curr_loop = &loop_samples[loop_idx];
    uint32_t num_samples = curr_loop->num_samples;
    int32_t wind = use_y_component ? curr_loop->wind_v : curr_loop->wind_u;
    uint32_t j;

    if (num_samples == 0 || wind != 0)
        return;

    if (loop_idx == 0)
    {
        double min_val = use_y_component ? curr_loop->uv_samples[0].y : curr_loop->uv_samples[0].x;
        for (j = 1; j < num_samples; j++)
        {
            double val = use_y_component ? curr_loop->uv_samples[j].y : curr_loop->uv_samples[j].x;
            if (val < min_val)
                min_val = val;
        }

        if (min_val < 0.0 || min_val >= 2.0 * PRC_PI)
        {
            double shift = 2.0 * PRC_PI * floor(min_val / (2.0 * PRC_PI));
            for (j = 0; j < num_samples; j++)
            {
                if (use_y_component)
                    curr_loop->uv_samples[j].y -= shift;
                else
                    curr_loop->uv_samples[j].x -= shift;
            }
        }
    }
    else
    {
        uint32_t mid_idx = num_samples / 2;
        uint32_t base_mid_idx = loop_samples[0].num_samples / 2;
        double base_mid = use_y_component ?
            loop_samples[0].uv_samples[base_mid_idx].y : loop_samples[0].uv_samples[base_mid_idx].x;
        double curr_mid = use_y_component ?
            curr_loop->uv_samples[mid_idx].y : curr_loop->uv_samples[mid_idx].x;
        double shifts = lround((curr_mid - base_mid) / (2.0 * PRC_PI));

        if (shifts != 0.0)
        {
            for (j = 0; j < num_samples; j++)
            {
                if (use_y_component)
                    curr_loop->uv_samples[j].y -= shifts * (2.0 * PRC_PI);
                else
                    curr_loop->uv_samples[j].x -= shifts * (2.0 * PRC_PI);
            }
        }
    }
}

/* The unwrap and phase code above works in angles with a period of 2*pi. A NURBS surface
   closed along one parameter has the period (hi - lo) in that parameter, so a loop's samples
   are rescaled to an angle, unwrapped there (which sets the loop's wind count), and scaled
   back. */
static void
prc_unwrap_closed_nurbs_loop(prc_loop_samples *loop_samples, uint32_t loop_idx,
    uint8_t use_y_component, double lo, double hi)
{
    prc_loop_samples *curr_loop = &loop_samples[loop_idx];
    double to_angle;
    uint32_t j;

    if (hi <= lo)
        return;
    to_angle = (2.0 * PRC_PI) / (hi - lo);

    for (j = 0; j < curr_loop->num_samples; j++)
    {
        double *c = use_y_component ? &curr_loop->uv_samples[j].y : &curr_loop->uv_samples[j].x;
        *c = (*c - lo) * to_angle;
    }

    if (use_y_component)
        curr_loop->wind_v = prc_unwrap_angular_component(curr_loop->uv_samples, curr_loop->num_samples, 1);
    else
        curr_loop->wind_u = prc_unwrap_angular_component(curr_loop->uv_samples, curr_loop->num_samples, 0);
    prc_normalize_periodic_loop_phase(loop_samples, loop_idx, use_y_component);

    for (j = 0; j < curr_loop->num_samples; j++)
    {
        double *c = use_y_component ? &curr_loop->uv_samples[j].y : &curr_loop->uv_samples[j].x;
        *c = lo + *c / to_angle;
    }
}

/* A band of a surface that is periodic on both axes (a torus) is bounded by two loops that
   each wind once round the same axis, one winding the opposite way to the other. The side test
   (prc_wrapping_loop_side) takes the positive one to bound the band from below on the other
   axis and the negative one from above, when the loops wind in u; when they wind in v it is the
   other way round, the positive one is the upper edge (see side_by_axis), so the band is the
   stretch from one to the other, and
   the two must be written as one stretch of that axis, inside the grid's domain [0, period).
   Each loop's other-axis coordinate was reduced on its own, so one can come out below 0 and
   the other at 0, which is not a stretch of the domain at all and keeps no grid point. This
   moves the lower loop into [0, period) and lifts the upper one by whole periods until it is
   not below it. Only a pair is handled; any other number of such loops is left as it is.
   loops_wind_u says which axis the loops wind round; period is that of the other axis. */
static void
prc_lift_wrapping_band(prc_loop_samples *loop_samples, uint32_t num_loops, int loops_wind_u, double period)
{
    uint32_t k, j;
    uint32_t lower = num_loops, upper = num_loops;
    uint32_t count = 0;
    double b_lower, b_upper, shift_lower, shift_upper;

    if (period <= 0.0)
        return;

    for (k = 0; k < num_loops; k++)
    {
        int32_t along = loops_wind_u ? loop_samples[k].wind_u : loop_samples[k].wind_v;
        int32_t across = loops_wind_u ? loop_samples[k].wind_v : loop_samples[k].wind_u;

        if (along == 0 || across != 0 || loop_samples[k].num_samples == 0)
            continue;
        count++;
        if ((along > 0) == (loops_wind_u != 0))
            lower = k;
        else
            upper = k;
    }
    if (count != 2 || lower == num_loops || upper == num_loops)
        return;

    /* A pair of loops that wind in v bound the band between them, which is on the side of each that
       is the reverse of the one that a pair winding in u has */
    if (!loops_wind_u)
    {
        loop_samples[lower].side_by_axis = 1;
        loop_samples[upper].side_by_axis = 1;
    }

    b_lower = loops_wind_u ? loop_samples[lower].uv_samples[0].y : loop_samples[lower].uv_samples[0].x;
    b_upper = loops_wind_u ? loop_samples[upper].uv_samples[0].y : loop_samples[upper].uv_samples[0].x;

    /* A loop at the seam can come out a hair below the period (3e-14 in one file, from the wrapping of the
       angle) and not at 0; floor would leave it at the far end, the band would lie wholly in the next period,
       and no grid point would be inside it. A tolerance puts it at the start of the domain, a hair below 0 */
    shift_lower = -period * floor((b_lower + 1e-9 * period) / period);
    b_lower += shift_lower;
    shift_upper = period * ceil((b_lower - b_upper - 1e-9) / period);
    if (shift_lower == 0.0 && shift_upper == 0.0)
        return;

    for (j = 0; j < loop_samples[lower].num_samples; j++)
    {
        if (loops_wind_u)
            loop_samples[lower].uv_samples[j].y += shift_lower;
        else
            loop_samples[lower].uv_samples[j].x += shift_lower;
    }
    for (j = 0; j < loop_samples[upper].num_samples; j++)
    {
        if (loops_wind_u)
            loop_samples[upper].uv_samples[j].y += shift_upper;
        else
            loop_samples[upper].uv_samples[j].x += shift_upper;
    }
}

/* Based upon surface type, map the 3D points to the UV surface storing
   the values in loop_samples structure. At this point, the loops are samples of
   the path in 3D space on the surface. We will move this to the uv parametric
   space. The loops at this point have the same start and end point and are
   sampled at a sufficient approximation with all the coedge samples placed in
   a single loop */
int
prc_map_loops_to_surface(prc_context *ctx, prc_topo_face *topo_face, uint8_t orientation,
    prc_type_surf *surface, uint32_t num_loops, prc_loop_samples *loop_samples)
{
    int code;
    uint32_t k, j;
    prc_exact_geom_transform *exact_transform;
    prc_exact_geom_transform inverse_transform;
    prc_loop_samples *curr_loop;
    uint32_t num_samples;

    code = prc_get_surface_transform_inverse(ctx, surface, &inverse_transform);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_get_surface_transform_inverse\n");
        return code;
    }

    /* Lets map the loop values using the inverse transform if needed */
    if (!inverse_transform.is_identity)
    {
        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                curr_loop->samples[j] = prc_exact_geom_apply_transform(ctx,
                    &inverse_transform, curr_loop->samples[j]);
            }
        }
    }

    /* At this point all the loops should be in the uv base space for the surface */

    /* Allocate space for the uv values of the loops */
    for (k = 0; k < num_loops; k++)
    {
        loop_samples[k].uv_samples = (prc_vec2 *)prc_calloc(ctx, loop_samples[k].num_samples, sizeof(prc_vec2));
        if (loop_samples[k].uv_samples == NULL)
        {
            /* The loops before this one, k of them (k - 1 wraps for the first, and leaves the one before this) */
            for (j = 0; j < k; j++)
            {
                prc_free(ctx, loop_samples[j].uv_samples);
                loop_samples[j].uv_samples = NULL;
            }
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed in prc_map_loops_to_surface\n");
            return PRC_ERROR_MEMORY;
        }
    }

    /* Now actually map from the 3D base space to the uv surface space */
    switch (surface->surface_type)
    {
    case PRC_TYPE_SURF_FromCurves:
    {
        /* Use numerical projection */
        prc_surf_fromcurves *from_curves = surface->surf_fromcurves;
        prc_surface_params curve_eval_params = { 0 };
        prc_curve_sampling_info curve1_sampling_info;
        prc_curve_sampling_info curve2_sampling_info;
        prc_vec3 test_xyz;

        prc_get_curve_sample_info(ctx, &from_curves->first_curve, &curve1_sampling_info);
        prc_get_curve_sample_info(ctx, &from_curves->second_curve, &curve2_sampling_info);

        double min_u = curve1_sampling_info.start;
        double max_u = curve1_sampling_info.end;
        double min_v = curve2_sampling_info.start;
        double max_v = curve2_sampling_info.end;
        double u = 0, v = 0;
        double u_coeff_a = (from_curves->parameterization.u_param_coeff_a != 0.0) ? from_curves->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (from_curves->parameterization.v_param_coeff_a != 0.0) ? from_curves->parameterization.v_param_coeff_a : 1.0;

        curve_eval_params.surface_params = (void *)from_curves;
        if (min_v >= max_v)
        {
            min_v = 0;
            max_v = 1;
        }

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_fromcurves, &curve_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_fromcurves, &curve_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_fromcurves(ctx, &curve_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_fromcurves, &curve_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_fromcurves(ctx, &curve_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_FromCurves projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Cone:
    {
        /* Use analytical projection */
        prc_surf_cone *cone = surface->surf_cone;
        double u_coeff_a = (cone->parameterization.u_param_coeff_a != 0.0) ? cone->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (cone->parameterization.v_param_coeff_a != 0.0) ? cone->parameterization.v_param_coeff_a : 1.0;
        double u, v;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            /* A loop collapsed to the cone's apex has x=y=0 (within
               tolerance) at every sample, so atan2(y, x) there is just
               amplifying floating-point noise into an arbitrary angle --
               skip it and park every sample at a single, stable u since
               the loop bounds no area and no actual u value matters */
            if (curr_loop->is_point_loop)
            {
                v = curr_loop->samples[0].z;
                for (j = 0; j < num_samples; j++)
                {
                    curr_loop->uv_samples[j].x = (0.0 - cone->parameterization.u_param_coeff_b) / u_coeff_a;
                    curr_loop->uv_samples[j].y = (v - cone->parameterization.v_param_coeff_b) / v_coeff_a;
                }
                curr_loop->wind_u = 0;
                curr_loop->wind_v = 0;
            }
            else
            {
                for (j = 0; j < num_samples; j++)
                {
                    double x = curr_loop->samples[j].x;
                    double y = curr_loop->samples[j].y;

                    v = curr_loop->samples[j].z;

                    /* x = radius(v)*cos(u), y = radius(v)*sin(u): wherever
                       this cone's linear radius(v) = radius + v*tan(semi_angle)
                       is negative (common away from the apex -- a cone's
                       bottom_radius/semi_angle pair can put the whole usable
                       v range on the negative side), atan2(y, x) recovers
                       u + pi instead of u, since negating radius is the same
                       as rotating u by pi. Negate x,y first to undo that so
                       the recovered u matches the surface's own u = atan2(y,x)
                       convention used by prc_evaluate_surf_cone. */
                    if (cone->radius + v * tan(cone->semi_angle) < 0.0)
                    {
                        x = -x;
                        y = -y;
                    }
                    u = atan2(y, x);
                    u = prc_map_to_two_pi(u);

                    /* Store the raw angle/height for now; unwrap before the
                       affine parameterization map so the 2*pi period used to
                       detect wraparound isn't distorted by u_coeff_a */
                    curr_loop->uv_samples[j].x = u;
                    curr_loop->uv_samples[j].y = v;
                }
                curr_loop->wind_u = prc_unwrap_angular_component(curr_loop->uv_samples, num_samples, 0);
                curr_loop->wind_v = 0;
                prc_normalize_periodic_loop_phase(loop_samples, k, 0);
            }

            for (j = 0; j < num_samples; j++)
            {
                curr_loop->uv_samples[j].x = (curr_loop->uv_samples[j].x - cone->parameterization.u_param_coeff_b) / u_coeff_a;
                curr_loop->uv_samples[j].y = (curr_loop->uv_samples[j].y - cone->parameterization.v_param_coeff_b) / v_coeff_a;
#if CHECK_SURFACE_PROJECTION
                prc_vec3 test_xyz, test2_xyz;
                prc_surface_params cone_eval_params = { 0 };
                cone_eval_params.surface_params = (void *)cone;
                // Reconstruct the actual u and v that the surface expects after tuning:
                double eval_u = (curr_loop->uv_samples[j].x * u_coeff_a) + cone->parameterization.u_param_coeff_b;
                double eval_v = (curr_loop->uv_samples[j].y * v_coeff_a) + cone->parameterization.v_param_coeff_b;
                test_xyz = prc_evaluate_surf_cone(ctx, &cone_eval_params, eval_u, eval_v);

                /* We need to apply the transformation to curve xyz as test_xyz does have that applied it */
                if (cone->has_transform && !cone->exact_geom_transform.is_identity)
                {
                    test2_xyz = prc_exact_geom_apply_transform(ctx, &cone->exact_geom_transform, curr_loop->samples[j]);
                }
                else
                {
                    test2_xyz = curr_loop->samples[j];
                }
                fprintf(stderr, " PRC_TYPE_SURF_Cone projection: curve_sample=%u KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f)\n",
                    j, test2_xyz.x, test2_xyz.y, test2_xyz.z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z, test2_xyz.x - test_xyz.x, test2_xyz.y - test_xyz.y, test2_xyz.z - test_xyz.z);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Cylinder:
    {
        /* Use analytical projection */
        prc_surf_cylinder *cylinder = surface->surf_cylinder;
        double u_coeff_a = (cylinder->parameterization.u_param_coeff_a != 0.0) ? cylinder->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (cylinder->parameterization.v_param_coeff_a != 0.0) ? cylinder->parameterization.v_param_coeff_a : 1.0;
        double u, v;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                u = atan2(curr_loop->samples[j].y, curr_loop->samples[j].x);
                u = prc_map_to_two_pi(u);
                v = curr_loop->samples[j].z;

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;
            }

            curr_loop->wind_u = prc_unwrap_angular_component(curr_loop->uv_samples, num_samples, 0);
            curr_loop->wind_v = 0;
            prc_normalize_periodic_loop_phase(loop_samples, k, 0);

            for (j = 0; j < num_samples; j++)
            {
                curr_loop->uv_samples[j].x = (curr_loop->uv_samples[j].x - cylinder->parameterization.u_param_coeff_b) / u_coeff_a;
                curr_loop->uv_samples[j].y = (curr_loop->uv_samples[j].y - cylinder->parameterization.v_param_coeff_b) / v_coeff_a;
#if CHECK_SURFACE_PROJECTION
                prc_vec3 test_xyz, test2_xyz;
                prc_surface_params cylinder_eval_params = { 0 };
                cylinder_eval_params.surface_params = (void *)cylinder;
                // Reconstruct the actual u and v that the surface expects after tuning:
                double eval_u = (curr_loop->uv_samples[j].x * u_coeff_a) + cylinder->parameterization.u_param_coeff_b;
                double eval_v = (curr_loop->uv_samples[j].y * v_coeff_a) + cylinder->parameterization.v_param_coeff_b;
                test_xyz = prc_evaluate_surf_cylinder(ctx, &cylinder_eval_params, eval_u, eval_v);

                /* We need to apply the transformation to curve xyz as test_xyz does have that applied it */
                if (cylinder->has_transform && !cylinder->exact_geom_transform.is_identity)
                {
                    test2_xyz = prc_exact_geom_apply_transform(ctx, &cylinder->exact_geom_transform, curr_loop->samples[j]);
                }
                else
                {
                    test2_xyz = curr_loop->samples[j];
                }
                fprintf(stderr, " PRC_TYPE_SURF_Cylinder projection: curve_sample=%u KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f)\n",
                    j, test2_xyz.x, test2_xyz.y, test2_xyz.z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z, test2_xyz.x - test_xyz.x, test2_xyz.y - test_xyz.y, test2_xyz.z - test_xyz.z);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Sphere:
    {
        /* Use analytical projection */
        prc_surf_sphere *sphere = surface->surf_sphere;
        double u_coeff_a = (sphere->parameterization.u_param_coeff_a != 0.0) ? sphere->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (sphere->parameterization.v_param_coeff_a != 0.0) ? sphere->parameterization.v_param_coeff_a : 1.0;
        double u, v;
        double horizontal_radius;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                /* Points are already in local coordinate space via the inverse matrix step above */
                double local_x = curr_loop->samples[j].x;
                double local_y = curr_loop->samples[j].y;
                double local_z = curr_loop->samples[j].z;

                u = atan2(local_y, local_x);
                u = prc_map_to_two_pi(u);
                horizontal_radius = sqrt(local_y * local_y + local_x * local_x);
                v = atan2(local_z, horizontal_radius);

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;
            }

            /* v is latitude and does not wrap a full 2*pi (it runs pole
               to pole), so only u (longitude) is ever unwrapped here */
            curr_loop->wind_u = prc_unwrap_angular_component(curr_loop->uv_samples, num_samples, 0);
            curr_loop->wind_v = 0;
            /* Normalize non-wrapping loops into the [0, 2*PI) primary domain */
            prc_normalize_periodic_loop_phase(loop_samples, k, 0);

            for (j = 0; j < num_samples; j++)
            {
                curr_loop->uv_samples[j].x = (curr_loop->uv_samples[j].x - sphere->parameterization.u_param_coeff_b) / u_coeff_a;
                curr_loop->uv_samples[j].y = (curr_loop->uv_samples[j].y - sphere->parameterization.v_param_coeff_b) / v_coeff_a;

#if CHECK_SURFACE_PROJECTION
                prc_vec3 test_xyz;
                prc_surface_params sphere_eval_params = { 0 };
                sphere_eval_params.surface_params = (void *)sphere;
                double eval_u = (curr_loop->uv_samples[j].x * u_coeff_a) + sphere->parameterization.u_param_coeff_b;
                double eval_v = (curr_loop->uv_samples[j].y * v_coeff_a) + sphere->parameterization.v_param_coeff_b;
                test_xyz = prc_evaluate_surf_sphere(ctx, &sphere_eval_params, eval_u, eval_v);

                fprintf(stderr, " PRC_TYPE_SURF_Sphere projection: curve_sample=%u LocalSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f)\n",
                    j, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z, curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Torus:
    {
        /* Use analytical projection */
        prc_surf_torus *torus = surface->surf_torus;
        double u_coeff_a = (torus->parameterization.u_param_coeff_a != 0.0) ? torus->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (torus->parameterization.v_param_coeff_a != 0.0) ? torus->parameterization.v_param_coeff_a : 1.0;
        double minor_radius = torus->minor_radius;
        double major_radius = torus->major_radius;
        double u, v, current_radius;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                u = atan2(curr_loop->samples[j].y, curr_loop->samples[j].x);
                u = prc_map_to_two_pi(u);
                current_radius =
                    sqrt(curr_loop->samples[j].y * curr_loop->samples[j].y + curr_loop->samples[j].x * curr_loop->samples[j].x);
                v = atan2(curr_loop->samples[j].z, current_radius - major_radius);
                v = prc_map_to_two_pi(v);

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;
            }

            /* Both axes are angular on a torus, so a loop can wind
               around either (or, in principle, both -- not yet handled
               by the tessellation dispatch below) */
            curr_loop->wind_u = prc_unwrap_angular_component(curr_loop->uv_samples, num_samples, 0);
            curr_loop->wind_v = prc_unwrap_angular_component(curr_loop->uv_samples, num_samples, 1);

            /* Normalize non-wrapping loops into the [0, 2*PI) primary domain */
            prc_normalize_periodic_loop_phase(loop_samples, k, 0);
            prc_normalize_periodic_loop_phase(loop_samples, k, 1);

            /* If this loop wraps U (wind_u != 0) on a torus, its V coordinate is periodic
               in [0, 2*PI). If noise near V=0 pushed the unwrapped V curve to ~2*PI,
               shift it back by -2*PI so it sits at V=0 inside the grid's [0, 2*PI] domain. */
            if (curr_loop->wind_u != 0 && curr_loop->wind_v == 0 && num_samples > 0)
            {
                double sum_v = 0.0;
                for (j = 0; j < num_samples; j++)
                    sum_v += curr_loop->uv_samples[j].y;
                double mean_v = sum_v / (double)num_samples;

                if (mean_v > 2.0 * PRC_PI - 0.05)
                {
                    for (j = 0; j < num_samples; j++)
                        curr_loop->uv_samples[j].y -= 2.0 * PRC_PI;
                }
            }
            if (curr_loop->wind_v != 0 && curr_loop->wind_u == 0 && num_samples > 0)
            {
                double sum_u = 0.0;
                for (j = 0; j < num_samples; j++)
                    sum_u += curr_loop->uv_samples[j].x;
                double mean_u = sum_u / (double)num_samples;

                if (mean_u > 2.0 * PRC_PI - 0.05)
                {
                    for (j = 0; j < num_samples; j++)
                        curr_loop->uv_samples[j].x -= 2.0 * PRC_PI;
                }
            }

            for (j = 0; j < num_samples; j++)
            {
                curr_loop->uv_samples[j].x = (curr_loop->uv_samples[j].x - torus->parameterization.u_param_coeff_b) / u_coeff_a;
                curr_loop->uv_samples[j].y = (curr_loop->uv_samples[j].y - torus->parameterization.v_param_coeff_b) / v_coeff_a;

#if CHECK_SURFACE_PROJECTION
                prc_vec3 test_xyz, test2_xyz;
                prc_surface_params torus_eval_params = { 0 };
                torus_eval_params.surface_params = (void *)torus;
                // Reconstruct the actual u and v that the surface expects after tuning:
                double eval_u = (curr_loop->uv_samples[j].x * u_coeff_a) + torus->parameterization.u_param_coeff_b;
                double eval_v = (curr_loop->uv_samples[j].y * v_coeff_a) + torus->parameterization.v_param_coeff_b;

                test_xyz = prc_evaluate_surf_torus(ctx, &torus_eval_params, eval_u, eval_v);

                /* We need to apply the transformation to curve xyz as test_xyz does have that applied it */
                if (torus->has_transform && !torus->exact_geom_transform.is_identity)
                {
                    test2_xyz = prc_exact_geom_apply_transform(ctx, &torus->exact_geom_transform, curr_loop->samples[j]);
                }
                else
                {
                    test2_xyz = curr_loop->samples[j];
                }
                fprintf(stderr, " PRC_TYPE_SURF_Torus projection: curve_sample=%u KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f)\n",
                    j, test2_xyz.x, test2_xyz.y, test2_xyz.z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z, test2_xyz.x - test_xyz.x, test2_xyz.y - test_xyz.y, test2_xyz.z - test_xyz.z);
#endif
            }
        }

        /* Two loops that each go once round the torus bound a band of it */
        prc_lift_wrapping_band(loop_samples, num_loops, 1, 2.0 * PRC_PI / fabs(v_coeff_a));
        prc_lift_wrapping_band(loop_samples, num_loops, 0, 2.0 * PRC_PI / fabs(u_coeff_a));
#if PRC_DEBUG_TORUS_TRIM
        fprintf(stderr, "=== TORUS UV MAPPING DEBUG ===\n");
        fprintf(stderr, "Torus major_radius=%.6f, minor_radius=%.6f, has_transform=%u, is_identity=%u\n",
            major_radius, minor_radius, torus->has_transform, torus->exact_geom_transform.is_identity);
        fprintf(stderr, "Param coeffs: u_a=%.6f, u_b=%.6f, v_a=%.6f, v_b=%.6f\n",
            torus->parameterization.u_param_coeff_a, torus->parameterization.u_param_coeff_b,
            torus->parameterization.v_param_coeff_a, torus->parameterization.v_param_coeff_b);
        for (k = 0; k < num_loops; k++) {
            fprintf(stderr, "Loop[%u]: num_samples=%u, wind_u=%d, wind_v=%d\n",
                k, loop_samples[k].num_samples, loop_samples[k].wind_u, loop_samples[k].wind_v);
            for (j = 0; j < loop_samples[k].num_samples; j += 8) { // print every 8th sample + endpoints
                fprintf(stderr, "  pt[%u]: local_xyz=(%.4f, %.4f, %.4f) -> uv=(%.4f, %.4f)\n",
                    j, loop_samples[k].samples[j].x, loop_samples[k].samples[j].y, loop_samples[k].samples[j].z,
                    loop_samples[k].uv_samples[j].x, loop_samples[k].uv_samples[j].y);
            }
        }
        fprintf(stderr, "==============================\n");
#endif
        break;
    }

    case PRC_TYPE_SURF_Extrusion:
    {
        /* Use numerical projection */
        prc_surf_extrusion *extrusion = surface->surf_extrusion;
        prc_surface_params extrusion_eval_params = { 0 };
        prc_curve_sampling_info curve_sampling_info;
        prc_vec3 test_xyz;

        code = prc_get_curve_sample_info(ctx, &extrusion->base_curve, &curve_sampling_info);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_curve_sample_info\n");
            return code;
        }
        double min_u = curve_sampling_info.start;
        double max_u = curve_sampling_info.end;
        double min_v = extrusion->parameterization.surface_domain.min_uv.y;
        double max_v = extrusion->parameterization.surface_domain.max_uv.y;

        double u = 0, v = 0;
        double u_coeff_a = (extrusion->parameterization.u_param_coeff_a != 0.0) ? extrusion->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (extrusion->parameterization.v_param_coeff_a != 0.0) ? extrusion->parameterization.v_param_coeff_a : 1.0;

        extrusion_eval_params.surface_params = (void *)extrusion;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_extrusion, &extrusion_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_extrusion, &extrusion_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_extrusion(ctx, &extrusion_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_extrusion, &extrusion_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_extrusion(ctx, &extrusion_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Extrusion projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Revolution:
    {
        /* Use numerical projection */
        prc_surf_revolution *revolution = surface->surf_revolution;
        prc_surface_params revolution_eval_params = { 0 };
        prc_curve_sampling_info revolution_sampling_info;
        prc_vec3 test_xyz;

        code = prc_get_curve_sample_info(ctx, &revolution->base_curve, &revolution_sampling_info);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_curve_sample_info\n");
            return code;
        }

        double min_u = 0;
        double max_u = 2 * PRC_PI;
        double min_v = revolution_sampling_info.start;
        double max_v = revolution_sampling_info.end;

        double u = 0, v = 0;
        double u_coeff_a = (revolution->parameterization.u_param_coeff_a != 0.0) ? revolution->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (revolution->parameterization.v_param_coeff_a != 0.0) ? revolution->parameterization.v_param_coeff_a : 1.0;

        revolution_eval_params.surface_params = (void *)revolution;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_revolution, &revolution_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_revolution, &revolution_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_revolution(ctx, &revolution_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_revolution, &revolution_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_revolution(ctx, &revolution_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Revolution projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Offset:
    {
        /* Use numerical projection */
        prc_surf_offset *offset = surface->surf_offset;
        prc_surface_params offset_eval_params = { 0 };
        prc_surface_sampling_info offset_sampling_info;
        prc_vec3 test_xyz;

        code = prc_get_surface_data(ctx, &offset->base_surface.surface, &offset_sampling_info);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_surface_data\n");
            return code;
        }

        double min_u = offset_sampling_info.start_u;
        double max_u = offset_sampling_info.end_u;
        double min_v = offset_sampling_info.start_v;
        double max_v = offset_sampling_info.end_v;

        double u = 0, v = 0;
        double u_coeff_a = (offset->parameterization.u_param_coeff_a != 0.0) ? offset->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (offset->parameterization.v_param_coeff_a != 0.0) ? offset->parameterization.v_param_coeff_a : 1.0;

        offset_eval_params.surface_params = (void *)offset;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                /* Use warm start approach. Otherwise trimloop-cylindrical.pdf fails */
                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_offset, &offset_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_offset, &offset_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_offset(ctx, &offset_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_offset, &offset_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_offset(ctx, &offset_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Offset projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Transform:
    {
        /* Use numerical projection */
        prc_surf_transform *transform = surface->surf_transform;
        prc_surface_params transform_eval_params = { 0 };
        prc_surface_sampling_info transform_sampling_info;
        prc_vec3 test_xyz;

        code = prc_get_surface_data(ctx, &transform->base_surface.surface, &transform_sampling_info);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_surface_data\n");
            return code;
        }
        double min_u = transform_sampling_info.start_u;
        double max_u = transform_sampling_info.end_u;
        double min_v = transform_sampling_info.start_v;
        double max_v = transform_sampling_info.end_v;
        double u = 0, v = 0;
        double u_coeff_a = (transform->parameterization.u_param_coeff_a != 0.0) ? transform->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (transform->parameterization.v_param_coeff_a != 0.0) ? transform->parameterization.v_param_coeff_a : 1.0;

        transform_eval_params.surface_params = (void *)transform;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_transform, &transform_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_transform, &transform_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_transform(ctx, &transform_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_transform, &transform_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_transform(ctx, &transform_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Transform projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Cylindrical:
    {
        /* Use numerical projection */
        prc_surf_cylindrical *cylindrical = surface->surf_cylindrical;
        prc_surface_params cylindrical_eval_params = { 0 };
        prc_surface_sampling_info cylindrical_sampling_info;
        prc_vec3 test_xyz;

        /* prc_evaluate_surf_cylindrical takes (u, v) in THIS surface's own
           declared parameterization and converts to the base surface's
           implicit parameter internally -- so the domain to solve/search
           within is this surface's own declared domain, not the base
           surface's (they differ whenever u/v_param_coeff_a != 1, e.g. a
           base surface with a full 0..2*pi domain declared here as
           0..pi with coeff_a 2 to recover the full circle) */
        code = prc_get_surface_data(ctx, surface, &cylindrical_sampling_info);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_surface_data\n");
            return code;
        }

        double min_u = cylindrical_sampling_info.start_u;
        double max_u = cylindrical_sampling_info.end_u;
        double min_v = cylindrical_sampling_info.start_v;
        double max_v = cylindrical_sampling_info.end_v;

        double u = 0, v = 0;

        cylindrical_eval_params.surface_params = (void *)cylindrical;

#if CHECK_SURFACE_PROJECTION
        {
            surface_func base_eval_func_dbg = NULL;
            void *base_params_dbg = NULL;
            int base_code_dbg = prc_get_surface_eval_func(ctx, &cylindrical->base_surface.surface, &base_eval_func_dbg, &base_params_dbg);

            fprintf(stderr, " PRC_TYPE_SURF_Cylindrical: base_surface.surface_type=%u (code=%d) domain u=[%.9f,%.9f] v=[%.9f,%.9f] u_coeff_a=%.9f u_coeff_b=%.9f v_coeff_a=%.9f v_coeff_b=%.9f\n",
                cylindrical->base_surface.surface.surface_type, base_code_dbg, min_u, max_u, min_v, max_v,
                cylindrical->parameterization.u_param_coeff_a, cylindrical->parameterization.u_param_coeff_b,
                cylindrical->parameterization.v_param_coeff_a, cylindrical->parameterization.v_param_coeff_b);
        }
#endif

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                /* Use warm start approach. Otherwise trimloop-cylindrical.pdf fails */
                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_cylindrical, &cylindrical_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* Seed from (u, v), still holding the previous sample's
                       solved value: prc_evaluate_surf_cylindrical now applies
                       the UVParameterization coeffs itself, so the solver
                       already works entirely in this surface's own declared
                       (u, v) space and no separate remap is needed below */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_cylindrical, &cylindrical_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_cylindrical(ctx, &cylindrical_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_cylindrical, &cylindrical_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_cylindrical(ctx, &cylindrical_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Cylindrical projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Plane:
    {
        /* Use analytial projection */
        /* The Z = 0 plane which these samples should already be mapped to
           with the inverse transform is local (x, y) space, not (u, v):
           prc_evaluate_surf_plane maps x = u * coeff_a + coeff_b (same for
           v/y), so that affine map has to be inverted here to recover the
           true surface parameters the tessellator evaluates against */
        prc_surf_plane *plane = surface->surf_plane;
        double u_coeff_a = (plane->u_parameter_coeff_a != 0.0) ? plane->u_parameter_coeff_a : 1.0;
        double v_coeff_a = (plane->v_parameter_coeff_a != 0.0) ? plane->v_parameter_coeff_a : 1.0;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                curr_loop->uv_samples[j].x = (curr_loop->samples[j].x - plane->u_parameter_coeff_b) / u_coeff_a;
                curr_loop->uv_samples[j].y = (curr_loop->samples[j].y - plane->v_parameter_coeff_b) / v_coeff_a;
            }
        }
        break;
    }

    case PRC_TYPE_SURF_NURBS:
    {
        /* Use numerical projection */
        /* No closed-form inverse like the analytic surfaces above (cone/
           cylinder/sphere/torus can recover u,v directly from x,y,z via
           atan2/etc.) -- each 3D sample is instead projected back onto
           the surface numerically (coarse grid search + Gauss-Newton,
           prc_project_point_onto_surface), the same machinery already
           used to invert points for the Blend01/02 bound surfaces */
        prc_surf_nurbs *nurbs = surface->surf_nurbs;
        prc_surface_params nurbs_eval_params = { 0 };
        double min_u = nurbs->knot_vector_u[nurbs->du];
        double max_u = nurbs->knot_vector_u[nurbs->highest_index_of_knots_u - nurbs->du];
        double min_v = nurbs->knot_vector_v[nurbs->dv];
        double max_v = nurbs->knot_vector_v[nurbs->highest_index_of_knots_v - nurbs->dv];
        prc_vec3 test_xyz;
        double u, v;
        int closed_u = prc_nurbs_surface_is_closed(ctx, nurbs, 0);
        int closed_v = prc_nurbs_surface_is_closed(ctx, nurbs, 1);
        double refine_min_u, refine_max_u, refine_min_v, refine_max_v;
        /* A thread or coil winds many times along one direction; the grid needs
           several samples per control point there, or the nearest sample lies
           on the wrong turn. Never fewer than the 32 used for other surfaces. */
        uint32_t coarse_u = 4 * (nurbs->highest_index_of_control_points_u + 1);
        uint32_t coarse_v = 4 * (nurbs->highest_index_of_control_points_v + 1);

        if (coarse_u < 32) coarse_u = 32;
        if (coarse_v < 32) coarse_v = 32;
        if (coarse_u > 2048) coarse_u = 2048;
        if (coarse_v > 2048) coarse_v = 2048;

        nurbs_eval_params.surface_params = (void *)nurbs;

        /* On a surface that closes on itself, a loop that crosses the seam has points just past the end of the
           domain, and holding the refinement to the domain stopped it there: the point was left on the seam,
           a long way from where it is (the sample did not reach the surface point, so the coarse search below
           replaced it). The evaluation takes a parameter past the end back into the domain, so the refinement
           may go on past it, by up to half a period, and the loop comes out continuous. */
        if (closed_u)
        {
            nurbs_eval_params.wrap_period_u = max_u - min_u;
            nurbs_eval_params.wrap_start_u = min_u;
        }
        if (closed_v)
        {
            nurbs_eval_params.wrap_period_v = max_v - min_v;
            nurbs_eval_params.wrap_start_v = min_v;
        }
        refine_min_u = closed_u ? min_u - 0.5 * (max_u - min_u) : min_u;
        refine_max_u = closed_u ? max_u + 0.5 * (max_u - min_u) : max_u;
        refine_min_v = closed_v ? min_v - 0.5 * (max_v - min_v) : min_v;
        refine_max_v = closed_v ? max_v + 0.5 * (max_v - min_v) : max_v;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;
            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface_grid(ctx, prc_evaluate_surf_nurbs, &nurbs_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], coarse_u, coarse_v, &u, &v);
                    /* the refinement inside the grid search is held to the domain: go on past its end */
                    if (closed_u || closed_v)
                        prc_refine_point_on_surface(ctx, prc_evaluate_surf_nurbs, &nurbs_eval_params,
                            refine_min_u, refine_max_u, refine_min_v, refine_max_v, curr_loop->samples[j], u, v, &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_nurbs, &nurbs_eval_params,
                        refine_min_u, refine_max_u, refine_min_v, refine_max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_nurbs(ctx, &nurbs_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface_grid(ctx, prc_evaluate_surf_nurbs, &nurbs_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], coarse_u, coarse_v, &u, &v);
                        if (closed_u || closed_v)
                            prc_refine_point_on_surface(ctx, prc_evaluate_surf_nurbs, &nurbs_eval_params,
                                refine_min_u, refine_max_u, refine_min_v, refine_max_v, curr_loop->samples[j], u, v, &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_nurbs(ctx, &nurbs_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_NURBS projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }

            /* On a surface that closes on itself the loop may cross the seam, or go once
               round it; unwrap it the way the analytic periodic surfaces are */
            if (closed_u)
                prc_unwrap_closed_nurbs_loop(loop_samples, k, 0, min_u, max_u);
            if (closed_v)
                prc_unwrap_closed_nurbs_loop(loop_samples, k, 1, min_v, max_v);
        }
        /* The loops were projected one at a time, so a loop that does not wind round a closed axis can be a
           whole period away from the loop that contains it: bring it back inside */
        if ((closed_u || closed_v) && num_loops > 1)
            prc_shift_loops_into_largest(num_loops, loop_samples, closed_u ? max_u - min_u : 0.0,
                closed_v ? max_v - min_v : 0.0);
        break;
    }

    case PRC_TYPE_SURF_Blend03:
    {
        /* Use numerical projection */
        prc_surf_blend03 *blend = surface->surf_blend03;
        prc_surface_params blend_eval_params = { 0 };
        curve_func center_eval_func = NULL;
        void *center_params = NULL;
        double min_u = blend->parameters[0];
        double max_u = blend->parameters[blend->number_of_elements - 1];
        double min_v = blend->trim_v_min;
        double max_v = blend->trim_v_max;
        double u = 0, v = 0;
        double u_coeff_a = (blend->parameterization.u_param_coeff_a != 0.0) ? blend->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (blend->parameterization.v_param_coeff_a != 0.0) ? blend->parameterization.v_param_coeff_a : 1.0;
        prc_vec3 test_xyz;

        blend_eval_params.surface_params = (void *)blend;
        if (min_v >= max_v)
        {
            min_v = 0;
            max_v = 1;
        }

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_blend03, &blend_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_blend03, &blend_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_blend03(ctx, &blend_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_blend03, &blend_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_blend03(ctx, &blend_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Blend03 projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Ruled:
    {
        prc_surf_ruled *ruled = surface->surf_ruled;
        prc_surface_params ruled_eval_params = { 0 };
        double min_u = 0.0;
        double max_u = 1.0;
        double min_v = 0.0;
        double max_v = 1.0;
        double u = 0, v = 0;
        double u_coeff_a = (ruled->parameterization.u_param_coeff_a != 0 ? ruled->parameterization.u_param_coeff_a : 1.0);
        double v_coeff_a = (ruled->parameterization.v_param_coeff_a != 0 ? ruled->parameterization.v_param_coeff_a : 1.0);
        curve_func curve1_eval_func = NULL;
        void *curve1_params = NULL;
        prc_vec3 test_xyz;

        code = prc_get_curve_eval_func(ctx, &ruled->first_curve, &curve1_eval_func,
            &curve1_params, &min_v, &max_v);
        if (code < 0)
        {
            prc_error(ctx, code, "Invalid center curve type in prc_map_loops_to_surface (Blend02)\n");
            return code;
        }
        ruled_eval_params.surface_params = (void *)ruled;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_ruled, &ruled_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_ruled, &ruled_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_ruled(ctx, &ruled_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_ruled, &ruled_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_ruled(ctx, &ruled_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Ruled projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Blend02:
    {
        /* Use numerical projection */
        prc_surf_blend02 *blend = surface->surf_blend02;
        prc_surface_params blend_eval_params = { 0 };
        curve_func center_eval_func = NULL;
        void *center_params = NULL;
        double min_u = 0.0, max_u = 0.0;
        double min_v = 0.0;
        double max_v = (blend->parameterization_type == 0) ? 1.0 : (2.0 * PRC_PI);
        double u = 0, v = 0;
        double u_coeff_a = (blend->parameterization.u_param_coeff_a != 0.0) ? blend->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (blend->parameterization.v_param_coeff_a != 0.0) ? blend->parameterization.v_param_coeff_a : 1.0;
        prc_vec3 test_xyz;

        code = prc_get_curve_eval_func(ctx, &blend->center_curve, &center_eval_func,
            &center_params, &min_u, &max_u);
        if (code < 0)
        {
            prc_error(ctx, code, "Invalid center curve type in prc_map_loops_to_surface (Blend02)\n");
            return code;
        }

        blend_eval_params.surface_params = (void *)blend;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_blend02, &blend_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_blend02, &blend_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_blend02(ctx, &blend_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_blend02, &blend_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_blend02(ctx, &blend_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Blend02 projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    case PRC_TYPE_SURF_Blend01:
    {
        /* Use numerical projection */
        prc_surf_blend01 *blend = surface->surf_blend01;
        prc_surface_params blend_eval_params = { 0 };
        curve_func center_eval_func = NULL;
        void *center_params = NULL;
        double min_u = 0.0, max_u = 2.0 * PRC_PI;
        double min_v = 0.0, max_v = 1;
        double u = 0, v = 0;
        double u_coeff_a = (blend->parameterization.u_param_coeff_a != 0.0) ? blend->parameterization.u_param_coeff_a : 1.0;
        double v_coeff_a = (blend->parameterization.v_param_coeff_a != 0.0) ? blend->parameterization.v_param_coeff_a : 1.0;
        prc_vec3 test_xyz;

        /* u is the angle around the pipe; v is the center curve parameter */
        code = prc_get_curve_eval_func(ctx, &blend->center_curve, &center_eval_func,
            &center_params, &min_v, &max_v);
        if (code < 0)
        {
            prc_error(ctx, code, "Invalid center curve type in prc_get_surface_data (Blend01)\n");
            return code;
        }

        blend_eval_params.surface_params = (void *)blend;

        for (k = 0; k < num_loops; k++)
        {
            curr_loop = &loop_samples[k];
            num_samples = curr_loop->num_samples;

            for (j = 0; j < num_samples; j++)
            {
                uint8_t used_fallback = 0;

                if (j == 0)
                {
                    prc_project_point_onto_surface(ctx, prc_evaluate_surf_blend01, &blend_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                }
                else
                {
                    /* There is a question about the uv parameterization here...  */
                    prc_refine_point_on_surface(ctx, prc_evaluate_surf_blend01, &blend_eval_params,
                        min_u, max_u, min_v, max_v, curr_loop->samples[j], u, v, &u, &v);

                    /* Check that this is a valid point. If not, then fallback onto course sample */
                    test_xyz = prc_evaluate_surf_blend01(ctx, &blend_eval_params, u, v);
                    if (prc_vec_dist_between_two_points(test_xyz, curr_loop->samples[j]) > 1e-6)
                    {
                        used_fallback = 1;
                        prc_project_point_onto_surface(ctx, prc_evaluate_surf_blend01, &blend_eval_params,
                            min_u, max_u, min_v, max_v, curr_loop->samples[j], &u, &v);
                    }
                }

                curr_loop->uv_samples[j].x = u;
                curr_loop->uv_samples[j].y = v;

#if CHECK_SURFACE_PROJECTION
                test_xyz = prc_evaluate_surf_blend01(ctx, &blend_eval_params, u, v);
                fprintf(stderr, " PRC_TYPE_SURF_Blend01 projection: curve_sample=%u raw_uv_from_solve=(%.9f,%.9f) KnownSurface_xyz = (%.3f,%.3f,%.3f) Surface_uv_from_projection = (%.3f,%.3f) Surface_XYZ_from_uv = (%.3f,%.3f,%.3f) (delta=(%.3f,%.3f,%.3f) used_fallback=%u\n",
                    j, u, v, curr_loop->samples[j].x, curr_loop->samples[j].y, curr_loop->samples[j].z, curr_loop->uv_samples[j].x, curr_loop->uv_samples[j].y,
                    test_xyz.x, test_xyz.y, test_xyz.z,
                    curr_loop->samples[j].x - test_xyz.x, curr_loop->samples[j].y - test_xyz.y, curr_loop->samples[j].z - test_xyz.z,
                    used_fallback);
#endif
            }
        }
        break;
    }

    default:
        return 0;
    }
    return 0;
}

/* The convex hull of every sample of a face's loops, as one closed loop, in
   the plane's own frame. Used for a compressed AnaPlane face whose loops are
   all degenerate (their edges do not chain into a closed outline): an
   AnaPlane stores no extent of its own, only its normal and its loops, so
   the plane untrimmed has no bounds at all. Adobe Acrobat draws the convex
   hull of the points such a loop references, discarding the edges and their
   order; the hull of the samples is the same shape, since straight edges
   sample only at their ends. Returns the number of hull points written into
   *out (closed: the first point repeated at the end), or 0 when the points
   are collinear and bound no area. */
static int
prc_hull_loop_of_degenerate_plane(prc_context *ctx, const prc_surf_plane *plane,
    const prc_loop_samples *loops, uint32_t num_loops, prc_loop_samples *out)
{
    prc_vec3 origin = plane->transform.translation;
    prc_vec3 ax = plane->transform.rotation[0];
    prc_vec3 ay = plane->transform.rotation[1];
    uint32_t total = 0, n = 0, i, k, h = 0, lower;
    prc_vec2 *pts, *hull;

    memset(out, 0, sizeof(*out));
    for (k = 0; k < num_loops; k++)
        total += loops[k].num_samples;
    if (total < 3)
        return 0;

    pts = (prc_vec2 *)prc_calloc(ctx, total, sizeof(prc_vec2));
    hull = (prc_vec2 *)prc_calloc(ctx, 2 * total + 1, sizeof(prc_vec2));
    if (pts == NULL || hull == NULL)
    {
        prc_free(ctx, pts);
        prc_free(ctx, hull);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_hull_loop_of_degenerate_plane\n");
        return PRC_ERROR_MEMORY;
    }
    for (k = 0; k < num_loops; k++)
    {
        for (i = 0; i < loops[k].num_samples; i++)
        {
            prc_vec3 d;
            d.x = loops[k].samples[i].x - origin.x;
            d.y = loops[k].samples[i].y - origin.y;
            d.z = loops[k].samples[i].z - origin.z;
            pts[n].x = d.x * ax.x + d.y * ax.y + d.z * ax.z;
            pts[n].y = d.x * ay.x + d.y * ay.y + d.z * ay.z;
            n++;
        }
    }

    /* Andrew's monotone chain: sort by x then y, then build the lower and
       upper chains; the result runs anticlockwise in the plane's frame */
    for (i = 1; i < n; i++)
    {
        prc_vec2 p = pts[i];
        k = i;
        while (k > 0 && (pts[k - 1].x > p.x || (pts[k - 1].x == p.x && pts[k - 1].y > p.y)))
        {
            pts[k] = pts[k - 1];
            k--;
        }
        pts[k] = p;
    }
    for (i = 0; i < n; i++)
    {
        while (h >= 2 &&
            (hull[h - 1].x - hull[h - 2].x) * (pts[i].y - hull[h - 2].y) -
            (hull[h - 1].y - hull[h - 2].y) * (pts[i].x - hull[h - 2].x) <= 0.0)
            h--;
        hull[h++] = pts[i];
    }
    lower = h + 1;
    for (i = n - 1; i-- > 0;)
    {
        while (h >= lower &&
            (hull[h - 1].x - hull[h - 2].x) * (pts[i].y - hull[h - 2].y) -
            (hull[h - 1].y - hull[h - 2].y) * (pts[i].x - hull[h - 2].x) <= 0.0)
            h--;
        hull[h++] = pts[i];
    }
    prc_free(ctx, pts);

    /* h counts the first point twice (it closes the chain); fewer than four
       means fewer than three distinct corners, which bound no area */
    if (h < 4)
    {
        prc_free(ctx, hull);
        return 0;
    }

    out->samples = (prc_vec3 *)prc_calloc(ctx, h, sizeof(prc_vec3));
    if (out->samples == NULL)
    {
        prc_free(ctx, hull);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_hull_loop_of_degenerate_plane\n");
        return PRC_ERROR_MEMORY;
    }
    for (i = 0; i < h; i++)
    {
        out->samples[i].x = origin.x + hull[i].x * ax.x + hull[i].y * ay.x;
        out->samples[i].y = origin.y + hull[i].x * ax.y + hull[i].y * ay.y;
        out->samples[i].z = origin.z + hull[i].x * ax.z + hull[i].y * ay.z;
    }
    out->num_samples = h;
    out->is_outer_loop = 1;
    prc_free(ctx, hull);
    return (int)h;
}

/* True when every loop of a face is a path in uv that is walked out and back,
   such as a closed sphere's seam stored as one meridian and then the same meridian
   reversed: the loops enclose no area, so there is no region to keep inside them.
   Adobe Acrobat and ODA draw the whole surface for such a face (spherefull-loop-ref,
   6 and 4 December 2026), so the face is not trimmed. A point loop does not count:
   it is a vertex loop, handled elsewhere. A loop that winds round a periodic axis
   is not retraced either, whatever its area */
static int
prc_loops_enclose_no_area(uint32_t num_loops, const prc_loop_samples *loop_samples,
    const prc_surface_sampling_info *sampling_info)
{
    uint32_t k, i;
    double domain = (sampling_info->end_u - sampling_info->start_u) *
        (sampling_info->end_v - sampling_info->start_v);

    if (num_loops == 0 || loop_samples == NULL || domain <= 0.0)
        return 0;

    for (k = 0; k < num_loops; k++)
    {
        const prc_loop_samples *lp = &loop_samples[k];
        double twice_area = 0.0;

        if (lp->num_samples < 3 || lp->uv_samples == NULL || lp->is_point_loop ||
            lp->wind_u != 0 || lp->wind_v != 0)
            return 0;
        for (i = 0; i + 1 < lp->num_samples; i++)
            twice_area += lp->uv_samples[i].x * lp->uv_samples[i + 1].y -
                lp->uv_samples[i + 1].x * lp->uv_samples[i].y;
        if (fabs(twice_area) > 2e-9 * domain)
            return 0;
    }
    return 1;
}

/* True when every loop of a face is a vertex loop (a degenerate loop at one point). Such a face has no
   boundary to trim to, and is drawn over the whole of its surface: ISO 14739-1 asks for this
   (TWG PR 139), and it is what spherefull-loop-ref and torusfull-loop-ref show for a loop that encloses
   no area. A vertex loop beside another loop is not covered: that is a cone's apex, handled before this. */
static int
prc_loops_are_all_vertex_loops(uint32_t num_loops, const prc_loop_samples *loop_samples)
{
    uint32_t k;

    if (num_loops == 0 || loop_samples == NULL)
        return 0;
    for (k = 0; k < num_loops; k++)
        if (!loop_samples[k].is_point_loop)
            return 0;
    return 1;
}

/* For a body whose size the file does not give (a compressed body carries no box): raises the size the
   levels that are relative to it work from to the diagonal of the box of this face's loops, if that is larger.
   The size is then the largest face's so far, which keeps a tiny face from being refined to a precision no
   larger face asked for. */
static void
prc_raise_body_diagonal(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples)
{
    double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 }, d = 0.0;
    uint32_t k, j;
    int a;

    if (ctx->exact_geom_body_diagonal_known || prc_exact_geom_params_for(ctx)->curve_precision_rel <= 0.0)
        return;
    for (k = 0; k < num_loops; k++)
        for (j = 0; loop_samples[k].samples != NULL && j < loop_samples[k].num_samples; j++)
        {
            double c[3];

            c[0] = loop_samples[k].samples[j].x;
            c[1] = loop_samples[k].samples[j].y;
            c[2] = loop_samples[k].samples[j].z;
            for (a = 0; a < 3; a++)
            {
                if (c[a] < lo[a]) lo[a] = c[a];
                if (c[a] > hi[a]) hi[a] = c[a];
            }
        }
    for (a = 0; a < 3; a++)
        if (hi[a] >= lo[a])
            d += (hi[a] - lo[a]) * (hi[a] - lo[a]);
    d = sqrt(d);
    if (d > ctx->exact_geom_body_diagonal)
        ctx->exact_geom_body_diagonal = d;
}

/* A face on a NURBS surface that closes on itself along an axis can have an outline that leaves the domain
   of that axis: it crosses the seam, or lies wholly past it (its loops were unwrapped by
   prc_unwrap_closed_nurbs_loop, so they run on past the end of the domain, or start at the end of it and run
   on). Narrowing the grid to the domain, as is done for a surface that does not close, cut such a face off at
   the seam, and left one whose outline is wholly past it with an empty grid. Here the grid of that axis is
   made the extent of the loops instead, and the surface is evaluated with the parameter taken back into the
   domain by whole periods (the wrap fields of prc_surface_params).

   Only when no loop winds round the axis (those divide the surface, and are handled with the whole domain)
   and the loops' extent is under one period. The wrap is turned on only where the loops leave the domain, so
   that a face inside it is evaluated as before. The grid of an axis whose outline lies inside the domain is
   narrowed to it as well, as for a surface that does not close: a narrow notch in the outline is otherwise
   missed by a grid made for the whole domain. Sets *window_u / *window_v where it has set the grid of an axis. */
static void
prc_window_closed_nurbs(prc_context *ctx, prc_surf_nurbs *nurbs, uint32_t num_loops,
    const prc_loop_samples *loop_samples, prc_surface_sampling_info *info, prc_surface_params *params,
    double lo_u, double hi_u, double lo_v, double hi_v, uint8_t *window_u, uint8_t *window_v)
{
    uint32_t k;
    int winds_u = 0, winds_v = 0;

    *window_u = 0;
    *window_v = 0;
    for (k = 0; k < num_loops; k++)
    {
        if (loop_samples[k].is_point_loop)
            continue;
        if (loop_samples[k].wind_u != 0)
            winds_u = 1;
        if (loop_samples[k].wind_v != 0)
            winds_v = 1;
    }

    if (!winds_u && !info->u_linear && hi_u > lo_u)
    {
        double period = info->end_u - info->start_u;
        double eps = 1e-9 * period;

        if (period > 0.0 && hi_u - lo_u < period && prc_nurbs_surface_is_closed(ctx, nurbs, 0))
        {
            if (lo_u < info->start_u - eps || hi_u > info->end_u + eps)
            {
                params->wrap_period_u = period;
                params->wrap_start_u = info->start_u;
            }
            info->start_u = lo_u;
            info->end_u = hi_u;
            info->u_periodic = 0;
            *window_u = 1;
        }
    }
    if (!winds_v && !info->v_linear && hi_v > lo_v)
    {
        double period = info->end_v - info->start_v;
        double eps = 1e-9 * period;

        if (period > 0.0 && hi_v - lo_v < period && prc_nurbs_surface_is_closed(ctx, nurbs, 1))
        {
            if (lo_v < info->start_v - eps || hi_v > info->end_v + eps)
            {
                params->wrap_period_v = period;
                params->wrap_start_v = info->start_v;
            }
            info->start_v = lo_v;
            info->end_v = hi_v;
            info->v_periodic = 0;
            *window_v = 1;
        }
    }
}

int
prc_tessellate_surface(prc_context *ctx, prc_data *data, uint32_t shell_index,
    uint32_t face_index, prc_topo_face *topo_face,
    uint8_t orientation, prc_nano_brep_ref_data *brep_ref_data,
    prc_topo_context *topo_context)
{
    int code;
    uint32_t k, j;
    prc_surface_params surf_params = { 0 };
    surface_func surface_eval_func = NULL;
    uint32_t geom_count = data->exact_geom_tess_part_count;
    prc_surface_sampling_info sampling_info = { 0 };
    double start_u = 0.0;
    double start_v = 0.0;
    double end_u = 0.0;
    double end_v = 0.0;
    prc_exact_geom_transform exact_geom_trans;
    prc_type_surf surface = topo_face->surface_geometry.surface;
    uint32_t num_loops = topo_face->number_of_loops;
    prc_ptr_topology *loops = topo_face->loops;
    prc_loop_samples *loop_samples = NULL;
    uint8_t topo_context_behavior = 0;
    uint8_t *loop_degenerate = NULL;
    uint32_t num_degenerate_loops = 0;

    if (topo_context != NULL)
    {
        topo_context_behavior = topo_context->behavior;
    }

    /* A face may name its surface instead of carrying it: the identifier is the
       1-based position of an earlier surface in this body's table of surfaces
       (the same numbering the topology references use). Without this the
       surface read here is the empty one of the by-reference form and has
       type 0 */
    if (topo_face->surface_geometry.is_referenced)
    {
        uint32_t surface_id = topo_face->surface_geometry.surface_identifier;

        if (brep_ref_data == NULL || surface_id == 0 ||
            surface_id > brep_ref_data->number_of_surface_refs ||
            brep_ref_data->surface_refs[surface_id - 1] == NULL)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid surface identifier in prc_tessellate_surface\n");
            return PRC_ERROR_INTERNAL;
        }
        surface = *brep_ref_data->surface_refs[surface_id - 1];
    }

    /* Orientation is either 0 (opposite direction), 1 (same direction), or 2 (unknown.
       If unknown it is needed to do geometric tests to determine the correct orientation.
       The normal should point outside the material of the shell if the shell is closed
       This also sets the transformation */
    code = prc_get_surface_data(ctx, &surface, &sampling_info);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Failed to get surface data in prc_tessellate_surface\n");
        return code;
    }
    start_u = sampling_info.start_u;
    start_v = sampling_info.start_v;
    end_u = sampling_info.end_u;
    end_v = sampling_info.end_v;

    /* Lets get any loops that may be associated with the surface. Loops
        are curves (or vertices -- e.g. the tip of a cone) that make cuts
        on the parametric surface. I would expect to see them primarily used
        with planar surfaces to cut things like a washer for example. These have
        to be PRC_TYPE_TOPO_Loop a vertex type is supposed to be a line with
        the same starting and ending position */
        /* Lets to a sanity check that indeed they are PRC_TYPE_TOPO_Loop. We will
            not check the is stored values as we should have already tested those */
    for (k = 0; k < num_loops; k++)
    {
        if (!loops[k].is_stored)
        {
            if (loops[k].topo->tag != PRC_TYPE_TOPO_Loop)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "Surface loop is of wrong type\n");
                return PRC_ERROR_INTERNAL;
            }
        }
    }

    /* For each of these loops we will need to get a set of samples that
        are sufficient for us to approximate them before we can make use of them.
        Lets do that first and store the loops in a sampled form */
    if (num_loops > 0)
    {
        loop_degenerate = (uint8_t *)prc_calloc(ctx, num_loops, sizeof(uint8_t));
        if (loop_degenerate == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_tessellate_surface\n");
            return PRC_ERROR_MEMORY;
        }
        loop_samples = (prc_loop_samples *)prc_calloc(ctx, num_loops, sizeof(prc_loop_samples));
        if (loop_samples == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_tessellate_surface\n");
            return PRC_ERROR_MEMORY;
        }
        for (k = 0; k < num_loops; k++)
        {
            code = prc_sample_loop(ctx, brep_ref_data, topo_face, &loops[k],
                &loop_samples[k], &loop_degenerate[k]);
            if (code < 0)
            {
                for (j = 0; j <= k; j++)
                {
                    if (loop_samples[j].samples != NULL)
                    {
                        prc_free(ctx, loop_samples[j].samples);
                    }
                }
                prc_free(ctx, loop_samples);
                prc_error(ctx, PRC_ERROR_INTERNAL, "Failed in prc_sample_loop\n");
                return PRC_ERROR_INTERNAL;
            }
            if (loop_degenerate[k])
            {
                num_degenerate_loops++;
            }
        }

        /* Remove any degenerate loops */
        if (num_degenerate_loops > 0)
        {
            uint32_t new_num_loops = num_loops - num_degenerate_loops;

            if (new_num_loops > 0)
            {
                prc_loop_samples *new_loop_samples = (prc_loop_samples *)prc_calloc(ctx, new_num_loops, sizeof(prc_loop_samples));
                if (new_loop_samples == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation prc_tessellate_surface\n");
                    return PRC_ERROR_MEMORY;
                }
                uint32_t new_index = 0;
                for (k = 0; k < num_loops; k++)
                {
                    if (!loop_degenerate[k])
                    {
                        new_loop_samples[new_index] = loop_samples[k];
                        new_index++;
                    }
                    else
                    {
                        if (loop_samples[k].samples != NULL)
                        {
                            prc_free(ctx, loop_samples[k].samples);
                        }
                        if (loop_samples[k].uv_samples != NULL)
                        {
                            prc_free(ctx, loop_samples[k].uv_samples);
                        }
                    }
                }
                prc_free(ctx, loop_samples);
                loop_samples = new_loop_samples;
                num_loops = new_num_loops;
            }
            else if (topo_face->hull_if_loops_degenerate &&
                surface.surface_type == PRC_TYPE_SURF_Plane && surface.surf_plane != NULL)
            {
                /* Every loop of a compressed AnaPlane face is degenerate: trim by
                   the convex hull of their points, or draw nothing if they bound
                   no area, never the plane untrimmed */
                prc_loop_samples hull_loop;
                int hull_count = prc_hull_loop_of_degenerate_plane(ctx, surface.surf_plane,
                    loop_samples, num_loops, &hull_loop);
                for (k = 0; k < num_loops; k++)
                {
                    if (loop_samples[k].samples != NULL)
                        prc_free(ctx, loop_samples[k].samples);
                    if (loop_samples[k].uv_samples != NULL)
                        prc_free(ctx, loop_samples[k].uv_samples);
                }
                if (hull_count <= 0)
                {
                    prc_free(ctx, loop_samples);
                    prc_free(ctx, loop_degenerate);
                    if (hull_count < 0)
                        return hull_count;
                    /* No area: the face draws nothing, as an unknown surface does */
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }
                loop_samples[0] = hull_loop;
                num_loops = 1;
            }
            else
            {
                /* All the loops were degenerate */
                for (k = 0; k < num_loops; k++)
                {
                    if (loop_samples[k].samples != NULL)
                    {
                        prc_free(ctx, loop_samples[k].samples);
                    }
                    if (loop_samples[k].uv_samples != NULL)
                    {
                        prc_free(ctx, loop_samples[k].uv_samples);
                    }
                }
                prc_free(ctx, loop_samples);
                loop_samples = NULL;
                num_loops = 0;

                /* A plane of a compressed brep has no extent of its own (the domain given it is a placeholder, a
                   square 2490 across): with no loop to trim it, it would be drawn as that square, far larger
                   than the part. Such a face whose loops are all degenerate bounds no area and has nothing to
                   draw, as for an AnaPlane above */
                if (surface.surface_type == PRC_TYPE_SURF_Plane && topo_face->is_synthetic)
                {
                    prc_free(ctx, loop_degenerate);
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }
            }
        }
        prc_free(ctx, loop_degenerate);

        /* A cone's single trim loop can detour out to the apex and back
            (full circumference, line to apex, degenerate point, line
            back) instead of the apex being its own loop -- split any such
            embedded run out into its own point loop before the uv
            mapping below, which would otherwise try to atan2 straight
            through it. No-op (and cheap) for every other case */
        code = prc_split_cone_apex_runs(ctx, &surface, &num_loops, &loop_samples);
        if (code < 0)
        {
            for (j = 0; j < num_loops; j++)
            {
                if (loop_samples[j].samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].samples);
                }
            }
            prc_free(ctx, loop_samples);
            prc_error(ctx, code, "Failed in prc_split_cone_apex_runs\n");
            return code;
        }

        prc_raise_body_diagonal(ctx, num_loops, loop_samples);

        /* Now lets get the loops onto the parametric surface so they can
            be used as a edge boundary in the tessellation process */
        code = prc_map_loops_to_surface(ctx, topo_face, orientation, &surface,
            num_loops, loop_samples);
        if (code < 0)
        {
            for (j = 0; j < num_loops; j++)
            {
                if (loop_samples[j].samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].samples);
                }
                if (loop_samples[j].uv_samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].uv_samples);
                }
            }
            prc_free(ctx, loop_samples);
            prc_error(ctx, code, "Failed in prc_map_loops_to_surface\n");
            return code;
        }

        /* Now lets see if we can figure out which of these is an outer
            and which is an inner loop */
        {
            prc_exception *saved_top = ctx->exception;
            uint32_t saved_repeat = (saved_top != NULL) ? saved_top->repeat_count : 0;

            code = prc_assign_loop_inner_outer(ctx, topo_face, orientation,
                topo_context_behavior, num_loops, loop_samples, surface.surface_type);

            /* The loops of a cone or cylinder face that lie side by side, none of them inside another (the
               outline of half of the surface and a hole that is in the other half), do not describe a region
               that can be drawn. One such face failed the exact geometry of the whole part: it has nothing
               to draw, as a face whose outline crosses itself has, and the part keeps its other faces */
            if (code == PRC_ERROR_INTERNAL &&
                (surface.surface_type == PRC_TYPE_SURF_Cone || surface.surface_type == PRC_TYPE_SURF_Cylinder))
            {
                while (ctx->exception != NULL && ctx->exception != saved_top)
                    prc_error_pop(ctx);
                if (saved_top != NULL)
                    saved_top->repeat_count = saved_repeat;
                for (j = 0; j < num_loops; j++)
                {
                    if (loop_samples[j].samples != NULL)
                        prc_free(ctx, loop_samples[j].samples);
                    if (loop_samples[j].uv_samples != NULL)
                        prc_free(ctx, loop_samples[j].uv_samples);
                }
                prc_free(ctx, loop_samples);
                data->exact_geom_tess_part[data->exact_geom_tess_part_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
                return 0;
            }
        }
        if (code < 0)
        {
            for (j = 0; j < num_loops; j++)
            {
                if (loop_samples[j].samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].samples);
                }
                if (loop_samples[j].uv_samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].uv_samples);
                }
            }
            prc_free(ctx, loop_samples);
            prc_error(ctx, code, "Failed in prc_assign_loop_inner_outer\n");
            return code;
        }
    }
    surf_params.loop_samples = loop_samples;
    surf_params.num_loops = num_loops;

    /* --- SWAP_UV ROBUST UNIVERSAL BOUNDS FIX --- */
    if (num_loops > 0 && loop_samples != NULL)
    {
        double min_trim_u = loop_samples[0].uv_samples[0].x;
        double max_trim_u = loop_samples[0].uv_samples[0].x;
        double min_trim_v = loop_samples[0].uv_samples[0].y;
        double max_trim_v = loop_samples[0].uv_samples[0].y;
        uint8_t window_u = 0, window_v = 0;

        for (k = 0; k < num_loops; k++) {
            if (loop_samples[k].is_point_loop) continue;

            uint32_t s_count = loop_samples[k].num_samples;
            for (j = 0; j < s_count; j++) {
                if (loop_samples[k].uv_samples[j].x < min_trim_u) min_trim_u = loop_samples[k].uv_samples[j].x;
                if (loop_samples[k].uv_samples[j].x > max_trim_u) max_trim_u = loop_samples[k].uv_samples[j].x;
                if (loop_samples[k].uv_samples[j].y < min_trim_v) min_trim_v = loop_samples[k].uv_samples[j].y;
                if (loop_samples[k].uv_samples[j].y > max_trim_v) max_trim_v = loop_samples[k].uv_samples[j].y;
            }
        }

        if (surface.surface_type == PRC_TYPE_SURF_NURBS && surface.surf_nurbs != NULL)
            prc_window_closed_nurbs(ctx, surface.surf_nurbs, num_loops, loop_samples, &sampling_info, &surf_params,
                min_trim_u, max_trim_u, min_trim_v, max_trim_v, &window_u, &window_v);

        /* 1. Handle Grid U Axis:
            If U is the linear axis (either natively or due to swap_uv),
            force it safely to the trim extent boundaries. */
        if (sampling_info.u_linear) {
            sampling_info.start_u = min_trim_u;
            sampling_info.end_u = max_trim_u;
        }
        /* a closed NURBS axis was set above */
        else if (window_u) {
        }
        /* Otherwise, if U is non-periodic, safely tighten the boundaries */
        else if (!sampling_info.u_periodic) {
            sampling_info.start_u = fmax(sampling_info.start_u, min_trim_u);
            sampling_info.end_u = fmin(sampling_info.end_u, max_trim_u);
        }

        /* 2. Handle Grid V Axis:
            If V is the linear axis (either natively or due to swap_uv),
            force it safely to the trim extent boundaries. */
        if (sampling_info.v_linear) {
            sampling_info.start_v = min_trim_v;
            sampling_info.end_v = max_trim_v;
        }
        else if (window_v) {
        }
        /* Otherwise, if V is non-periodic, safely tighten the boundaries */
        else if (!sampling_info.v_periodic) {
            sampling_info.start_v = fmax(sampling_info.start_v, min_trim_v);
            sampling_info.end_v = fmin(sampling_info.end_v, max_trim_v);
        }
    }
    /* ------------------------------------------- */

    switch (surface.surface_type)
    {
    case PRC_TYPE_SURF_FromCurves:
    {
        prc_surf_fromcurves *from_curves = surface.surf_fromcurves;
        prc_uv_parameterization params = from_curves->parameterization;

        surf_params.surface_params = (void *)from_curves;
        surface_eval_func = prc_evaluate_surf_fromcurves;
        break;
    }

    case PRC_TYPE_SURF_Cone:
    {
        prc_surf_cone *cone = surface.surf_cone;
        prc_uv_parameterization params = cone->parameterization;

        surf_params.surface_params = (void *)cone;
        surface_eval_func = prc_evaluate_surf_cone;
        break;
    }

    case PRC_TYPE_SURF_Cylinder:
    {
        prc_surf_cylinder *cylinder = surface.surf_cylinder;
        prc_uv_parameterization params = cylinder->parameterization;

        surf_params.surface_params = (void *)cylinder;
        surface_eval_func = prc_evaluate_surf_cylinder;
        break;
    }

    case PRC_TYPE_SURF_Sphere:
    {
        prc_surf_sphere *sphere = surface.surf_sphere;
        prc_uv_parameterization params = sphere->parameterization;

        surf_params.surface_params = (void *)sphere;
        surface_eval_func = prc_evaluate_surf_sphere;
        break;
    }

    case PRC_TYPE_SURF_Torus:
    {
        prc_surf_torus *torus = surface.surf_torus;
        prc_uv_parameterization params = torus->parameterization;

        surf_params.surface_params = (void *)torus;
        surface_eval_func = prc_evaluate_surf_torus;
        break;
    }

    case PRC_TYPE_SURF_Cylindrical:
    {
        prc_surf_cylindrical *cylindrical = surface.surf_cylindrical;
        prc_uv_parameterization params = cylindrical->parameterization;

        surf_params.surface_params = (void *)cylindrical;
        surface_eval_func = prc_evaluate_surf_cylindrical;
        break;
    }

    case PRC_TYPE_SURF_Extrusion:
    {
        prc_surf_extrusion *extrusion = surface.surf_extrusion;
        prc_uv_parameterization params = extrusion->parameterization;

        surf_params.surface_params = (void *)extrusion;
        surface_eval_func = prc_evaluate_surf_extrusion;
        break;
    }

    case PRC_TYPE_SURF_Revolution:
    {
        prc_surf_revolution *revolution = surface.surf_revolution;
        prc_uv_parameterization params = revolution->parameterization;

        surf_params.surface_params = (void *)revolution;
        surface_eval_func = prc_evaluate_surf_revolution;
        break;
    }

    case PRC_TYPE_SURF_Plane:
    {
        prc_surf_plane *plane = surface.surf_plane;
        prc_domain params = plane->domain;

        surf_params.surface_params = (void *)plane;
        surface_eval_func = prc_evaluate_surf_plane;
        break;
    }

    case PRC_TYPE_SURF_Offset:
    {
        prc_surf_offset *offset = surface.surf_offset;

        surf_params.surface_params = (void *)offset;
        surface_eval_func = prc_evaluate_surf_offset;
        break;
    }

    case PRC_TYPE_SURF_NURBS:
    {
        prc_surf_nurbs *nurbs = surface.surf_nurbs;

        surf_params.surface_params = (void *)nurbs;
        surface_eval_func = prc_evaluate_surf_nurbs;
        break;
    }

    case PRC_TYPE_SURF_Blend02:
    {
        prc_surf_blend02 *blend = surface.surf_blend02;

        surf_params.surface_params = (void *)blend;
        surface_eval_func = prc_evaluate_surf_blend02;
        break;
    }

    case PRC_TYPE_SURF_Blend01:
    {
        prc_surf_blend01 *blend = surface.surf_blend01;

        surf_params.surface_params = (void *)blend;
        surface_eval_func = prc_evaluate_surf_blend01;
        break;
    }

    case PRC_TYPE_SURF_Blend03:
    {
        prc_surf_blend03 *blend = surface.surf_blend03;

        surf_params.surface_params = (void *)blend;
        surface_eval_func = prc_evaluate_surf_blend03;
        break;
    }

    case PRC_TYPE_SURF_Transform:
    {
        prc_surf_transform *transform = surface.surf_transform;

        surf_params.surface_params = (void *)transform;
        surface_eval_func = prc_evaluate_surf_transform;
        break;
    }

    case PRC_TYPE_SURF_Ruled:
    {
        prc_surf_ruled *ruled = surface.surf_ruled;

        surf_params.surface_params = (void *)ruled;
        surface_eval_func = prc_evaluate_surf_ruled;
        break;
    }
    default:
        for (j = 0; j < num_loops; j++)
        {
            if (loop_samples[j].samples != NULL)
            {
                prc_free(ctx, loop_samples[j].samples);
            }
            if (loop_samples[j].uv_samples != NULL)
            {
                prc_free(ctx, loop_samples[j].uv_samples);
            }
        }
        prc_free(ctx, loop_samples);
        data->exact_geom_tess_part[data->exact_geom_tess_part_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
        return 0;
    }

    if (surface_eval_func == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid surface evaluation function in prc_tessellate_surface\n");
        return PRC_ERROR_INTERNAL;
    }

    /* A face that reaches infinity has nothing to draw */
    if (prc_face_reaches_infinity(surface.surface_type, num_loops, loop_samples, &sampling_info))
    {
        for (j = 0; loop_samples != NULL && j < num_loops; j++)
        {
            if (loop_samples[j].samples != NULL)
            {
                prc_free(ctx, loop_samples[j].samples);
            }
            if (loop_samples[j].uv_samples != NULL)
            {
                prc_free(ctx, loop_samples[j].uv_samples);
            }
        }
        prc_free(ctx, loop_samples);
        data->exact_geom_tess_part[data->exact_geom_tess_part_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
        return 0;
    }

    /* A planar face bounded by loops is tessellated straight from those loop
       boundaries (ear-clipped, holes bridged in) instead of the regular grid
       below: the plane's own schema domain need not match the face at all,
       only the loops define its real outer edge and holes */
    if ((surface.surface_type == PRC_TYPE_SURF_Plane || surface.surface_type == PRC_TYPE_SURF_Ruled) &&
        num_loops > 0 && loop_samples != NULL)
    {
        prc_exception *saved_top = ctx->exception;
        uint32_t saved_repeat = (saved_top != NULL) ? saved_top->repeat_count : 0;

        code = prc_tessellate_planar_face_from_loops(ctx, data, shell_index, face_index,
            geom_count, orientation, surface_eval_func, &surf_params, &sampling_info,
            num_loops, loop_samples);
        /* A face whose outline crosses itself (for example the outline of a thread cut out of a plane, seen in
           smallBMS of prc-db) cannot be triangulated as given, and one such face failed the exact geometry
           of the whole part. When the triangulation fails before anything is stored for the face and the
           loops are confirmed to cross, the face has nothing to draw: it is marked so, the errors of the
           failed attempt are cleared, and the part keeps its other faces. Any other failure stays one */
        if (code == PRC_ERROR_INTERNAL &&
            data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data == NULL &&
            prc_planar_loops_cross(num_loops, loop_samples))
        {
            while (ctx->exception != NULL && ctx->exception != saved_top)
                prc_error_pop(ctx);
            if (saved_top != NULL)
                saved_top->repeat_count = saved_repeat;
            data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].type = PRC_EXACT_GEOM_UNKNOWN;
            code = 0;
        }
        for (j = 0; j < num_loops; j++)
        {
            if (loop_samples[j].samples != NULL)
            {
                prc_free(ctx, loop_samples[j].samples);
            }
            if (loop_samples[j].uv_samples != NULL)
            {
                prc_free(ctx, loop_samples[j].uv_samples);
            }
        }
        prc_free(ctx, loop_samples);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_planar_face_from_loops\n");
        }
        return code;
    }

    /* A cone trimmed down to exactly its apex (a single-point loop) plus one
       loop winding once around the full circumference: an exact fan of
       rulings from the apex, see prc_tessellate_cone_apex_fan_face. Anything
       more complex (extra holes, more than one wrapping loop, etc.) falls
       through to the general grid+clip path below like before */
    if (surface.surface_type == PRC_TYPE_SURF_Cone && num_loops == 2 && loop_samples != NULL)
    {
        uint32_t point_idx = (uint32_t)-1, wrap_idx = (uint32_t)-1, arc_idx = (uint32_t)-1;

        for (k = 0; k < num_loops; k++)
        {
            if (loop_samples[k].is_point_loop)
                point_idx = k;
            else if (loop_samples[k].wind_u != 0)
                wrap_idx = k;
            else
                arc_idx = k;
        }

        /* The other loop goes round the cone, or is an arc of it: a sector, with its two
           edges to the apex taken out as the point loop (prc_split_cone_apex_runs) */
        prc_loop_samples sector_arc = { 0 };
        int sector_arc_allocated = 0;

        if (wrap_idx == (uint32_t)-1 && arc_idx != (uint32_t)-1 &&
            prc_cone_sector_arc(ctx, &loop_samples[arc_idx], &sector_arc, &sector_arc_allocated))
            wrap_idx = arc_idx;
        else
            arc_idx = (uint32_t)-1;

        if (point_idx != (uint32_t)-1 && wrap_idx != (uint32_t)-1)
        {
            code = prc_tessellate_cone_apex_fan_face(ctx, data, shell_index, face_index,
                geom_count, orientation, surface_eval_func, &surf_params, &sampling_info,
                &loop_samples[point_idx], arc_idx != (uint32_t)-1 ? &sector_arc : &loop_samples[wrap_idx],
                arc_idx != (uint32_t)-1);
            if (sector_arc_allocated)
            {
                prc_free(ctx, sector_arc.samples);
                prc_free(ctx, sector_arc.uv_samples);
            }
            for (j = 0; j < num_loops; j++)
            {
                if (loop_samples[j].samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].samples);
                }
                if (loop_samples[j].uv_samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].uv_samples);
                }
            }
            prc_free(ctx, loop_samples);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_tessellate_cone_apex_fan_face\n");
            }
            return code;
        }
    }

    /* Curved periodic surfaces (Cone/Cylinder/Sphere/Torus) bounded by loops:
       classify each loop by how many times it winds around a periodic uv
       axis before closing up (0 = a genuine simple polygon in uv space, e.g.
       a hole or a self-contained trim region; nonzero = the loop is itself a
       cut across the periodic direction, e.g. a circle around a cylinder's
       circumference, which degenerates to a line rather than an enclosed
       area in uv space). NURBS is included here too -- it is never periodic
       (see prc_get_surface_data), so every loop's wind_u/wind_v is always 0
       and it always takes the num_wrapping == 0 closed-loop branch below,
       the same grid+clip machinery already used for the non-wrapping
       Cone/Cylinder/Sphere/Torus case */
    if (num_loops > 0 && loop_samples != NULL &&
        !((surface.surface_type == PRC_TYPE_SURF_Cone || surface.surface_type == PRC_TYPE_SURF_Cylinder ||
            surface.surface_type == PRC_TYPE_SURF_Sphere || surface.surface_type == PRC_TYPE_SURF_Torus) &&
            (prc_loops_enclose_no_area(num_loops, loop_samples, &sampling_info) ||
                prc_loops_are_all_vertex_loops(num_loops, loop_samples))) &&
        (surface.surface_type == PRC_TYPE_SURF_Cone || surface.surface_type == PRC_TYPE_SURF_Cylinder ||
            surface.surface_type == PRC_TYPE_SURF_Sphere || surface.surface_type == PRC_TYPE_SURF_Torus ||
            surface.surface_type == PRC_TYPE_SURF_NURBS || surface.surface_type == PRC_TYPE_SURF_Blend03 ||
            surface.surface_type == PRC_TYPE_SURF_Blend02 || surface.surface_type == PRC_TYPE_SURF_Blend01 ||
            surface.surface_type == PRC_TYPE_SURF_Extrusion || surface.surface_type == PRC_TYPE_SURF_FromCurves ||
            surface.surface_type == PRC_TYPE_SURF_Revolution || surface.surface_type == PRC_TYPE_SURF_Offset ||
            surface.surface_type == PRC_TYPE_SURF_Cylindrical || surface.surface_type == PRC_TYPE_SURF_Transform))
    {
        uint32_t num_wrapping = 0;
        uint8_t wrap_axis = 0;
        uint8_t mixed_axes = 0;
        uint8_t bad_winding = 0;

        for (k = 0; k < num_loops; k++)
        {
            int32_t wu = loop_samples[k].wind_u;
            int32_t wv = loop_samples[k].wind_v;

            if (wu != 0 && wv != 0)
            {
                mixed_axes = 1;
            }
            else if (wu != 0)
            {
                if (num_wrapping > 0 && wrap_axis != 0)
                    mixed_axes = 1;
                wrap_axis = 0;
                if (wu != 1 && wu != -1)
                    bad_winding = 1;
                num_wrapping++;
            }
            else if (wv != 0)
            {
                if (num_wrapping > 0 && wrap_axis != 1)
                    mixed_axes = 1;
                wrap_axis = 1;
                if (wv != 1 && wv != -1)
                    bad_winding = 1;
                num_wrapping++;
            }
        }

        if (num_wrapping == 0 || (!mixed_axes && !bad_winding && num_wrapping <= 2))
        {
            code = prc_tessellate_trimmed_face(ctx, data, shell_index, face_index,
                geom_count, orientation, surface_eval_func, &surf_params, &sampling_info,
                num_loops, loop_samples, num_wrapping > 0, wrap_axis,
                surface.surface_type == PRC_TYPE_SURF_NURBS, prc_get_surface_forward_transform(&surface));
            for (j = 0; j < num_loops; j++)
            {
                if (loop_samples[j].samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].samples);
                }
                if (loop_samples[j].uv_samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].uv_samples);
                }
            }
            prc_free(ctx, loop_samples);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_tessellate_trimmed_face\n");
            }
            return code;
        }
        /* Anything else (wraps both axes, winds more than once, more than
           two wrapping loops) isn't handled yet -- fall through to the
           regular parametric grid below, same as before this loop support
           existed */
    }

    {
        prc_regular_grid grid = { 0 };
        prc_exact_geom_tess_data *tess_data;

        code = prc_build_regular_grid(ctx, surface_eval_func, &surf_params, &sampling_info, orientation, &grid);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_trimmed_face\n");
            for (j = 0; j < num_loops; j++)
            {
                if (loop_samples[j].samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].samples);
                }
                if (loop_samples[j].uv_samples != NULL)
                {
                    prc_free(ctx, loop_samples[j].uv_samples);
                }
            }
            prc_free(ctx, loop_samples);
            return code;
        }

        /* Per-surface developer trace. Gated, and on stderr rather than stdout:
           it fired 7171 times over a 310-file corpus, and being on stdout it
           corrupts any consumer that emits machine-readable output there -- it
           was found by it landing in the middle of a generated CSV. The env
           lookup is cached so the hot path pays one getenv for the whole run,
           mirroring prc_debug_hooks_init in prc_decode_compressed_tess.c, and
           the whole hook compiles out when PRC_ENABLE_DIAG_ENV is OFF.
           Set PRC_DIAG_TESSELLATE_SURFACE=1 to get the old always-on output. */
        {
            static int surf_trace_read = 0;
            static int surf_trace_on = 0;

            if (!surf_trace_read)
            {
                const char *v = prc_diag_getenv("PRC_DIAG_TESSELLATE_SURFACE");
                surf_trace_read = 1;
                surf_trace_on = (v != NULL && v[0] != 0 && v[0] != '0');
            }

            if (surf_trace_on)
                fprintf(stderr, "prc_tessellate_surface: surface_type=%u orientation=%u wrap_u=%u wrap_v=%u vertex_samples_u=%u vertex_samples_v=%u start_u=%f end_u=%f start_v=%f end_v=%f\n",
                    surface.surface_type,
                    orientation,
                    grid.wrap_u,
                    grid.wrap_v,
                    grid.vertex_samples_u,
                    grid.vertex_samples_v,
                    start_u,
                    end_u,
                    start_v,
                    end_v);
        }

        data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data =
            (prc_exact_geom_tess_data *)prc_calloc(ctx, 1, sizeof(prc_exact_geom_tess_data));
        if (data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data == NULL)
        {
            prc_free(ctx, grid.uv);
            prc_free(ctx, grid.verts);
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of tess_data in prc_tessellate_surface\n");
            return PRC_ERROR_MEMORY;
        }
        tess_data = data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index].tess_data;

        tess_data->number_of_vertices = grid.vertex_samples_u * grid.vertex_samples_v;
        tess_data->vertices = grid.verts;
        prc_free(ctx, grid.uv);

        for (j = 0; j < num_loops; j++)
        {
            if (loop_samples[j].samples != NULL)
            {
                prc_free(ctx, loop_samples[j].samples);
            }
            if (loop_samples[j].uv_samples != NULL)
            {
                prc_free(ctx, loop_samples[j].uv_samples);
            }
        }
        prc_free(ctx, loop_samples);

        code = prc_emit_grid_all_triangles(ctx, &grid, orientation, &tess_data->triangles, &tess_data->number_of_triangles);
        if (code < 0)
            return code;
    }
    return 0;
}
