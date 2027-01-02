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

/* Joining the mesh of a trimmed face to its loops (prc_exact_geom_params.trim_boundary_stitch).

   Two faces that share an edge each sample it into the same loop points, but each draws its own boundary
   between them: at the coarser levels the fringe cuts a grid cell along a straight chord of the loop in uv,
   so the mesh's boundary is a different inscribed polyline of the same curve on each side, and the two do not
   meet. Two rules, both local to one face, put the loop's own points into the mesh:

   - Pull: a fringe vertex that lies on a loop segment (in uv) is moved onto the loop's 3D polyline, at the same
     place along the segment, instead of the surface's point. If that turns a triangle round or tilts it, the
     move is undone.
   - Insert: every loop point that is not yet a vertex of the mesh becomes one, by splitting the triangle that
     owns the boundary edge nearest to it: (a, b, c) becomes (a, P, c) and (P, b, c). A split that would turn a
     triangle round is not made.

   The searches are done through a uniform grid over the segments (of the loops in uv for the pull, of the mesh's
   boundary edges in uv for the insert), so a face of a million triangles is not a million-by-thousand loop. */

#include "prc_tessellation_exact_geom.h"
#include <stdlib.h>
#include <math.h>
#include <string.h>

/* How near, in uv, a fringe vertex must be to a loop segment to be on it */
#define PRC_STITCH_ON_SEGMENT_UV 1e-6
/* A loop point this near, in 3D, to an end of the boundary edge nearest to it already is a vertex */
#define PRC_STITCH_COINCIDENT 1e-5
/* A triangle may be turned by the stitch only until its normal against the vertex normals is worse than this
   (cosine); one that was no better than this before is left alone. A fold is a triangle whose normal changes
   sign against them, which this covers. */
#define PRC_STITCH_FOLD_COS 0.1
/* ... and a triangle that faced them well (cosine at least this) must not be tilted past 30 degrees */
#define PRC_STITCH_TILT_COS 0.866
#define PRC_STITCH_REVERT_PASSES 6

/* ---- A uniform grid over 2D segments ---- */

typedef struct prc_stitch_grid_s
{
    double ox, oy, cell;
    uint32_t nx, ny;
    int32_t *head;          /* nx * ny: first node of each cell, -1 if none */
    int32_t *node_next;     /* the node pool */
    uint32_t *node_seg;
    uint32_t num_nodes, node_cap;
    double *ax, *ay, *bx, *by;   /* the segments */
    uint32_t num_segs, seg_cap;
} prc_stitch_grid;

/* How many rings of cells out from a point's own the nearest-segment search goes. A point that has no segment
   within this many cells is not near the mesh's boundary (its loop was unrolled past the mesh's uv, say), and
   searching the whole grid for it would cost as much as the grid has cells. */
#define PRC_STITCH_MAX_RINGS 8
#define PRC_STITCH_MAX_NODES 8388608u    /* entries in the grid of segments (prc_stitch_grid_put) */

static void
prc_stitch_grid_free(prc_context *ctx, prc_stitch_grid *g)
{
    prc_free(ctx, g->head);
    prc_free(ctx, g->node_next);
    prc_free(ctx, g->node_seg);
    prc_free(ctx, g->ax);
    prc_free(ctx, g->ay);
    prc_free(ctx, g->bx);
    prc_free(ctx, g->by);
    memset(g, 0, sizeof *g);
}

/* A grid over the box, sized for about expected segments. */
static int
prc_stitch_grid_init(prc_context *ctx, prc_stitch_grid *g, double minx, double miny, double maxx, double maxy,
    uint32_t expected)
{
    double w = maxx - minx, h = maxy - miny, cell, tiny;
    uint32_t i;

    memset(g, 0, sizeof *g);
    tiny = 1e-12;
    if (w < tiny) w = tiny;
    if (h < tiny) h = tiny;
    if (expected < 1)
        expected = 1;
    cell = sqrt(w * h / (double)expected);
    /* a very thin box: keep the number of cells along it bounded */
    if (w / cell > 4096.0)
        cell = w / 4096.0;
    if (h / cell > 4096.0)
        cell = h / 4096.0;
    if (cell < tiny)
        cell = tiny;
    g->ox = minx;
    g->oy = miny;
    g->cell = cell;
    g->nx = (uint32_t)(w / cell) + 1;
    g->ny = (uint32_t)(h / cell) + 1;
    g->head = (int32_t *)prc_malloc(ctx, (size_t)g->nx * g->ny * sizeof(int32_t));
    if (g->head == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_stitch_grid_init\n");
        return PRC_ERROR_MEMORY;
    }
    for (i = 0; i < g->nx * g->ny; i++)
        g->head[i] = -1;
    return 0;
}

static uint32_t
prc_stitch_cell_index(double v, double origin, double cell, uint32_t count)
{
    double c = floor((v - origin) / cell);

    if (c < 0.0)
        return 0;
    if (c >= (double)count)
        return count - 1;
    return (uint32_t)c;
}

/* Puts segment id into one cell */
static int
prc_stitch_grid_put(prc_context *ctx, prc_stitch_grid *g, int64_t cx, int64_t cy, uint32_t id)
{
    /* Each segment is entered in every cell it crosses, and the grid has up to 4096 cells along each side, so the
       number of entries is not limited by the number of segments. The entries are 8 bytes each, and are limited
       to 2^23 (64 MiB). The largest number of entries in a model of the prc-db corpus is 963,918, so the
       limit is about 8.7 times that. */
    if (g->num_nodes >= PRC_STITCH_MAX_NODES)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "More than %u entries in the stitching grid\n", (unsigned)PRC_STITCH_MAX_NODES);
        return PRC_ERROR_MEMORY;
    }
    if (g->num_nodes == g->node_cap)
    {
        uint32_t cap = g->node_cap ? g->node_cap * 2 : 1024;
        int32_t *nn = (int32_t *)prc_realloc(ctx, g->node_next, (size_t)cap * sizeof(int32_t));
        uint32_t *ns;

        if (nn == NULL)
            goto fail;
        g->node_next = nn;
        ns = (uint32_t *)prc_realloc(ctx, g->node_seg, (size_t)cap * sizeof(uint32_t));
        if (ns == NULL)
            goto fail;
        g->node_seg = ns;
        g->node_cap = cap;
    }
    g->node_seg[g->num_nodes] = id;
    g->node_next[g->num_nodes] = g->head[(size_t)cy * g->nx + (size_t)cx];
    g->head[(size_t)cy * g->nx + (size_t)cx] = (int32_t)g->num_nodes;
    g->num_nodes++;
    return 0;
fail:
    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_stitch_grid_put\n");
    return PRC_ERROR_MEMORY;
}

/* Registers segment id in every cell it passes through (an end outside the grid is taken to its edge). A long
   segment costs its length in cells, not the area of its box. */
static int
prc_stitch_grid_register(prc_context *ctx, prc_stitch_grid *g, uint32_t id)
{
    double top_x = (double)g->nx - 1e-9, top_y = (double)g->ny - 1e-9;
    double x0 = (g->ax[id] - g->ox) / g->cell, y0 = (g->ay[id] - g->oy) / g->cell;
    double x1 = (g->bx[id] - g->ox) / g->cell, y1 = (g->by[id] - g->oy) / g->cell;
    double dx, dy, t_max_x, t_max_y, t_delta_x, t_delta_y;
    int64_t cx, cy, ex, ey, step_x, step_y, guard;
    int code;

    if (x0 < 0.0) x0 = 0.0;
    if (y0 < 0.0) y0 = 0.0;
    if (x1 < 0.0) x1 = 0.0;
    if (y1 < 0.0) y1 = 0.0;
    if (x0 > top_x) x0 = top_x;
    if (y0 > top_y) y0 = top_y;
    if (x1 > top_x) x1 = top_x;
    if (y1 > top_y) y1 = top_y;
    cx = (int64_t)floor(x0);
    cy = (int64_t)floor(y0);
    ex = (int64_t)floor(x1);
    ey = (int64_t)floor(y1);
    dx = x1 - x0;
    dy = y1 - y0;
    step_x = dx > 0.0 ? 1 : -1;
    step_y = dy > 0.0 ? 1 : -1;
    t_delta_x = dx != 0.0 ? 1.0 / fabs(dx) : 1e300;
    t_delta_y = dy != 0.0 ? 1.0 / fabs(dy) : 1e300;
    t_max_x = dx != 0.0 ? ((step_x > 0 ? (double)(cx + 1) - x0 : x0 - (double)cx) / fabs(dx)) : 1e300;
    t_max_y = dy != 0.0 ? ((step_y > 0 ? (double)(cy + 1) - y0 : y0 - (double)cy) / fabs(dy)) : 1e300;
    for (guard = (int64_t)g->nx + (int64_t)g->ny + 4; guard > 0; guard--)
    {
        code = prc_stitch_grid_put(ctx, g, cx, cy, id);
        if (code < 0)
            return code;
        if (cx == ex && cy == ey)
            break;
        if (t_max_x < t_max_y)
        {
            cx += step_x;
            t_max_x += t_delta_x;
        }
        else
        {
            cy += step_y;
            t_max_y += t_delta_y;
        }
        if (cx < 0 || cy < 0 || cx >= (int64_t)g->nx || cy >= (int64_t)g->ny)
            break;
    }
    return 0;
}

/* Adds a segment, returns its id, or a negative error */
static int
prc_stitch_grid_add(prc_context *ctx, prc_stitch_grid *g, double ax, double ay, double bx, double by)
{
    int code;

    if (g->num_segs == g->seg_cap)
    {
        uint32_t cap = g->seg_cap ? g->seg_cap * 2 : 256;
        double *p;

        p = (double *)prc_realloc(ctx, g->ax, (size_t)cap * sizeof(double));
        if (p == NULL) goto fail;
        g->ax = p;
        p = (double *)prc_realloc(ctx, g->ay, (size_t)cap * sizeof(double));
        if (p == NULL) goto fail;
        g->ay = p;
        p = (double *)prc_realloc(ctx, g->bx, (size_t)cap * sizeof(double));
        if (p == NULL) goto fail;
        g->bx = p;
        p = (double *)prc_realloc(ctx, g->by, (size_t)cap * sizeof(double));
        if (p == NULL) goto fail;
        g->by = p;
        g->seg_cap = cap;
    }
    g->ax[g->num_segs] = ax;
    g->ay[g->num_segs] = ay;
    g->bx[g->num_segs] = bx;
    g->by[g->num_segs] = by;
    code = prc_stitch_grid_register(ctx, g, g->num_segs);
    if (code < 0)
        return code;
    return (int)g->num_segs++;
fail:
    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure in prc_stitch_grid_add\n");
    return PRC_ERROR_MEMORY;
}

/* Gives segment id new ends (its box may now touch other cells) */
static int
prc_stitch_grid_move(prc_context *ctx, prc_stitch_grid *g, uint32_t id, double ax, double ay, double bx, double by)
{
    g->ax[id] = ax;
    g->ay[id] = ay;
    g->bx[id] = bx;
    g->by[id] = by;
    return prc_stitch_grid_register(ctx, g, id);
}

/* The squared distance from a point to segment id, and how far along it the nearest point is */
static double
prc_stitch_seg_dist2(const prc_stitch_grid *g, uint32_t id, double px, double py, double *t_out)
{
    double bx = g->bx[id] - g->ax[id], by = g->by[id] - g->ay[id];
    double qx = px - g->ax[id], qy = py - g->ay[id];
    double bb = bx * bx + by * by, t, dx, dy;

    t = (bb > 0.0) ? (qx * bx + qy * by) / bb : 0.0;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    dx = qx - t * bx;
    dy = qy - t * by;
    if (t_out != NULL)
        *t_out = t;
    return dx * dx + dy * dy;
}

/* The segment nearest to the point: its id, or -1 if there is none within max_dist (max_dist < 0: any). The
   cells are searched in rings out from the point's own until no cell not yet seen can hold a nearer one. Of
   two equally near, the one added first. */
static int
prc_stitch_grid_nearest(const prc_stitch_grid *g, double px, double py, double max_dist, double *dist2_out)
{
    double outx = 0.0, outy = 0.0, out_d, best = 1e300;
    int best_id = -1;
    uint32_t cx = prc_stitch_cell_index(px, g->ox, g->cell, g->nx), cy = prc_stitch_cell_index(py, g->oy, g->cell, g->ny);
    uint32_t r, max_r = g->nx > g->ny ? g->nx : g->ny;

    if (max_r > PRC_STITCH_MAX_RINGS)
        max_r = PRC_STITCH_MAX_RINGS;

    if (px < g->ox) outx = g->ox - px;
    else if (px > g->ox + g->nx * g->cell) outx = px - (g->ox + g->nx * g->cell);
    if (py < g->oy) outy = g->oy - py;
    else if (py > g->oy + g->ny * g->cell) outy = py - (g->oy + g->ny * g->cell);
    out_d = sqrt(outx * outx + outy * outy);

    for (r = 0; r <= max_r; r++)
    {
        int64_t x0 = (int64_t)cx - (int64_t)r, x1 = (int64_t)cx + (int64_t)r;
        int64_t y0 = (int64_t)cy - (int64_t)r, y1 = (int64_t)cy + (int64_t)r, y, x;

        for (y = y0; y <= y1; y++)
        {
            int64_t step = (y == y0 || y == y1 || r == 0) ? 1 : (x1 - x0);

            if (y < 0 || y >= (int64_t)g->ny)
                continue;
            /* the top and bottom rows of the ring in full, the rows between only at their two ends */
            for (x = x0; x <= x1; x += step)
            {
                int32_t n;

                if (x < 0 || x >= (int64_t)g->nx)
                    continue;
                for (n = g->head[(size_t)y * g->nx + (size_t)x]; n >= 0; n = g->node_next[n])
                {
                    uint32_t id = g->node_seg[n];
                    double d2 = prc_stitch_seg_dist2(g, id, px, py, NULL);

                    if (d2 < best || (d2 == best && (int)id < best_id))
                    {
                        best = d2;
                        best_id = (int)id;
                    }
                }
            }
        }
        /* After ring r, what is not yet seen is at least r cells from the point's own cell */
        if (best_id >= 0 && (double)r * g->cell > sqrt(best) + out_d)
            break;
        if (max_dist >= 0.0 && (double)r * g->cell > max_dist + out_d)
            break;
    }
    if (best_id >= 0 && max_dist >= 0.0 && best > max_dist * max_dist)
        return -1;
    if (dist2_out != NULL)
        *dist2_out = best;
    return best_id;
}

/* ---- The loops in uv, with their 3D polylines, for the pull ---- */

struct prc_loop_segment_index_s
{
    prc_stitch_grid grid;
    prc_vec3 *a3, *b3;      /* the 3D ends of each segment, in the frame of the mesh */
    uint32_t num;
};

static prc_vec3
prc_stitch_to_mesh_frame(prc_context *ctx, const prc_exact_geom_transform *to_mesh, prc_vec3 p)
{
    if (to_mesh == NULL || to_mesh->is_identity)
        return p;
    return prc_exact_geom_apply_transform(ctx, to_mesh, p);
}

prc_loop_segment_index *
prc_loop_segment_index_new(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loops,
    const prc_exact_geom_transform *loop_to_mesh)
{
    prc_loop_segment_index *idx;
    uint32_t li, si, total = 0;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;

    for (li = 0; li < num_loops; li++)
    {
        if (loops[li].uv_samples == NULL || loops[li].samples == NULL || loops[li].num_samples < 2)
            continue;
        for (si = 0; si < loops[li].num_samples; si++)
        {
            prc_vec2 q = loops[li].uv_samples[si];

            if (q.x < minx) minx = q.x;
            if (q.x > maxx) maxx = q.x;
            if (q.y < miny) miny = q.y;
            if (q.y > maxy) maxy = q.y;
        }
        total += loops[li].num_samples - 1;
    }
    if (total == 0)
        return NULL;
    idx = (prc_loop_segment_index *)prc_calloc(ctx, 1, sizeof *idx);
    if (idx == NULL)
        return NULL;
    idx->a3 = (prc_vec3 *)prc_malloc(ctx, (size_t)total * sizeof(prc_vec3));
    idx->b3 = (prc_vec3 *)prc_malloc(ctx, (size_t)total * sizeof(prc_vec3));
    if (idx->a3 == NULL || idx->b3 == NULL ||
        prc_stitch_grid_init(ctx, &idx->grid, minx, miny, maxx, maxy, total) < 0)
    {
        prc_loop_segment_index_free(ctx, idx);
        return NULL;
    }
    for (li = 0; li < num_loops; li++)
    {
        if (loops[li].uv_samples == NULL || loops[li].samples == NULL || loops[li].num_samples < 2)
            continue;
        for (si = 0; si + 1 < loops[li].num_samples; si++)
        {
            int id = prc_stitch_grid_add(ctx, &idx->grid, loops[li].uv_samples[si].x, loops[li].uv_samples[si].y,
                loops[li].uv_samples[si + 1].x, loops[li].uv_samples[si + 1].y);

            if (id < 0)
            {
                prc_loop_segment_index_free(ctx, idx);
                return NULL;
            }
            idx->a3[id] = prc_stitch_to_mesh_frame(ctx, loop_to_mesh, loops[li].samples[si]);
            idx->b3[id] = prc_stitch_to_mesh_frame(ctx, loop_to_mesh, loops[li].samples[si + 1]);
            idx->num++;
        }
    }
    return idx;
}

void
prc_loop_segment_index_free(prc_context *ctx, prc_loop_segment_index *idx)
{
    if (idx == NULL)
        return;
    prc_stitch_grid_free(ctx, &idx->grid);
    prc_free(ctx, idx->a3);
    prc_free(ctx, idx->b3);
    prc_free(ctx, idx);
}

int
prc_loop_segment_index_pull(const prc_loop_segment_index *idx, prc_vec2 uv, prc_vec3 *pulled)
{
    double t, d2;
    int id = prc_stitch_grid_nearest(&idx->grid, uv.x, uv.y, PRC_STITCH_ON_SEGMENT_UV, &d2);

    if (id < 0)
        return 0;
    (void)prc_stitch_seg_dist2(&idx->grid, (uint32_t)id, uv.x, uv.y, &t);
    pulled->x = idx->a3[id].x + t * (idx->b3[id].x - idx->a3[id].x);
    pulled->y = idx->a3[id].y + t * (idx->b3[id].y - idx->a3[id].y);
    pulled->z = idx->a3[id].z + t * (idx->b3[id].z - idx->a3[id].z);
    return 1;
}

/* ---- Undoing a pull that turns or tilts a triangle ---- */

static void
prc_stitch_cross3(const double *u, const double *w, double *n)
{
    n[0] = u[1] * w[2] - u[2] * w[1];
    n[1] = u[2] * w[0] - u[0] * w[2];
    n[2] = u[0] * w[1] - u[1] * w[0];
}

/* The cosine of the angle between a triangle's geometric normal and the sum of its vertex normals (0 if either
   has no length) */
static double
prc_stitch_facing(const double p[3][3], const double nsum[3])
{
    double u[3], w[3], n[3], ln, lm;
    int c;

    for (c = 0; c < 3; c++)
    {
        u[c] = p[1][c] - p[0][c];
        w[c] = p[2][c] - p[0][c];
    }
    prc_stitch_cross3(u, w, n);
    ln = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    lm = sqrt(nsum[0] * nsum[0] + nsum[1] * nsum[1] + nsum[2] * nsum[2]);
    if (ln <= 0.0 || lm <= 0.0)
        return 0.0;
    return (n[0] * nsum[0] + n[1] * nsum[1] + n[2] * nsum[2]) / (ln * lm);
}

uint32_t
prc_stitch_revert_bad_pulls(prc_exact_geom_vertex *fringe_vertices, const float *surface_positions,
    uint8_t *pulled, const uint32_t *triangles, uint32_t num_triangles)
{
    uint32_t pass, t, reverted = 0;

    /* Repeats, because undoing one pull can change the test of a neighbour. A triangle is spoilt when its
       normal, against the vertex normals, has gone from facing them (at least 0.1 either side) to not, or
       from facing them well to tilted by more than 30 degrees. The sign that was right on the surface is the
       sign of its facing there, so the winding of the triangle does not matter. */
    for (pass = 0; pass < PRC_STITCH_REVERT_PASSES; pass++)
    {
        uint32_t changed = 0;

        for (t = 0; t < num_triangles; t++)
        {
            const uint32_t *ti = triangles + (size_t)t * 3;
            double pn[3][3], po[3][3], nsum[3] = { 0.0, 0.0, 0.0 }, cn, co;
            int k, c, any = 0;

            for (k = 0; k < 3; k++)
                if (pulled[ti[k]])
                    any = 1;
            if (!any)
                continue;
            for (k = 0; k < 3; k++)
            {
                const prc_exact_geom_vertex *vv = &fringe_vertices[ti[k]];

                for (c = 0; c < 3; c++)
                {
                    pn[k][c] = vv->position[c];
                    po[k][c] = surface_positions[(size_t)ti[k] * 3 + c];
                    nsum[c] += vv->normal[c];
                }
            }
            if (nsum[0] == 0.0 && nsum[1] == 0.0 && nsum[2] == 0.0)
                continue;
            cn = prc_stitch_facing(pn, nsum);
            co = prc_stitch_facing(po, nsum);
            {
                double s_cn = co >= 0.0 ? cn : -cn, a_co = co >= 0.0 ? co : -co;

                if ((s_cn < PRC_STITCH_FOLD_COS && a_co >= PRC_STITCH_FOLD_COS) ||
                    (a_co >= PRC_STITCH_TILT_COS && s_cn < PRC_STITCH_TILT_COS))
                {
                    for (k = 0; k < 3; k++)
                    {
                        if (pulled[ti[k]])
                        {
                            for (c = 0; c < 3; c++)
                                fringe_vertices[ti[k]].position[c] = surface_positions[(size_t)ti[k] * 3 + c];
                            pulled[ti[k]] = 0;
                            reverted++;
                            changed = 1;
                        }
                    }
                }
            }
        }
        if (!changed)
            break;
    }
    return reverted;
}

/* ---- Inserting the loop points ---- */

static int
prc_stitch_key_cmp(const void *p, const void *q)
{
    uint64_t a = *(const uint64_t *)p, b = *(const uint64_t *)q;

    return a < b ? -1 : (a > b ? 1 : 0);
}

static double
prc_stitch_point_segment_dist3(const double *p, const float *a, const float *b)
{
    double ab[3], ap[3], bb = 0.0, t = 0.0, d = 0.0;
    int c;

    for (c = 0; c < 3; c++)
    {
        ab[c] = (double)b[c] - a[c];
        ap[c] = p[c] - a[c];
        bb += ab[c] * ab[c];
        t += ab[c] * ap[c];
    }
    t = bb > 0.0 ? t / bb : 0.0;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    for (c = 0; c < 3; c++)
    {
        double e = ap[c] - t * ab[c];

        d += e * e;
    }
    return sqrt(d);
}

/* The normal of the triangle (a, b, c), not normalised */
static void
prc_stitch_tri_normal(const float *a, const float *b, const float *c, double *n)
{
    double u[3], w[3];
    int k;

    for (k = 0; k < 3; k++)
    {
        u[k] = (double)b[k] - a[k];
        w[k] = (double)c[k] - a[k];
    }
    prc_stitch_cross3(u, w, n);
}

int
prc_stitch_insert_loop_points(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loops,
    const prc_exact_geom_transform *loop_to_mesh, double max_distance,
    prc_stitch_normal_func normal_at, void *normal_user,
    prc_vec2 *vertex_uv, uint32_t uv_capacity, prc_exact_geom_tess_data *tess_data, uint32_t *num_inserted)
{
    uint32_t nt = tess_data->number_of_triangles, nv = tess_data->number_of_vertices;
    uint32_t li, si, i, k, extra = 0, nb = 0, edge_cap;
    uint64_t *keys = NULL;
    uint32_t *ea = NULL, *eb = NULL, *et = NULL;     /* the boundary edges: ends and owner triangle */
    int32_t *tri_edge = NULL;                        /* for each corner of each triangle, its boundary edge or -1 */
    prc_exact_geom_vertex *new_vertices = NULL;
    uint32_t *new_triangles = NULL;
    prc_stitch_grid grid;
    int grid_ready = 0, code = 0;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;

    *num_inserted = 0;
    for (li = 0; li < num_loops; li++)
        if (loops[li].uv_samples != NULL && loops[li].samples != NULL && loops[li].num_samples > 1)
            extra += loops[li].num_samples - 1;
    if (extra == 0 || nt == 0 || uv_capacity < nv + extra)
        return 0;

    /* The boundary edges: a directed edge whose reverse no triangle has */
    keys = (uint64_t *)prc_malloc(ctx, (size_t)nt * 3 * sizeof(uint64_t));
    edge_cap = nt * 3 + 2 * extra + 1;
    ea = (uint32_t *)prc_malloc(ctx, (size_t)edge_cap * sizeof(uint32_t));
    eb = (uint32_t *)prc_malloc(ctx, (size_t)edge_cap * sizeof(uint32_t));
    et = (uint32_t *)prc_malloc(ctx, (size_t)edge_cap * sizeof(uint32_t));
    tri_edge = (int32_t *)prc_malloc(ctx, ((size_t)nt + extra) * 3 * sizeof(int32_t));
    if (keys == NULL || ea == NULL || eb == NULL || et == NULL || tri_edge == NULL)
    {
        code = PRC_ERROR_MEMORY;
        goto done;
    }
    for (i = 0; i < nt; i++)
        for (k = 0; k < 3; k++)
        {
            keys[(size_t)i * 3 + k] = ((uint64_t)tess_data->triangles[(size_t)i * 3 + k] << 32) |
                tess_data->triangles[(size_t)i * 3 + (k + 1) % 3];
            tri_edge[(size_t)i * 3 + k] = -1;
        }
    qsort(keys, (size_t)nt * 3, sizeof(uint64_t), prc_stitch_key_cmp);
    for (i = 0; i < nt; i++)
        for (k = 0; k < 3; k++)
        {
            uint32_t a = tess_data->triangles[(size_t)i * 3 + k], b = tess_data->triangles[(size_t)i * 3 + (k + 1) % 3];
            uint64_t rev = ((uint64_t)b << 32) | a;

            if (a == b || bsearch(&rev, keys, (size_t)nt * 3, sizeof(uint64_t), prc_stitch_key_cmp) == NULL)
            {
                ea[nb] = a;
                eb[nb] = b;
                et[nb] = i;
                tri_edge[(size_t)i * 3 + k] = (int32_t)nb;
                nb++;
            }
        }
    if (nb == 0)
        goto done;

    for (i = 0; i < nb; i++)
    {
        prc_vec2 pa = vertex_uv[ea[i]], pb = vertex_uv[eb[i]];

        if (pa.x < minx) minx = pa.x;
        if (pb.x < minx) minx = pb.x;
        if (pa.x > maxx) maxx = pa.x;
        if (pb.x > maxx) maxx = pb.x;
        if (pa.y < miny) miny = pa.y;
        if (pb.y < miny) miny = pb.y;
        if (pa.y > maxy) maxy = pa.y;
        if (pb.y > maxy) maxy = pb.y;
    }
    code = prc_stitch_grid_init(ctx, &grid, minx, miny, maxx, maxy, nb + extra);
    if (code < 0)
        goto done;
    grid_ready = 1;
    for (i = 0; i < nb; i++)
    {
        int id = prc_stitch_grid_add(ctx, &grid, vertex_uv[ea[i]].x, vertex_uv[ea[i]].y, vertex_uv[eb[i]].x, vertex_uv[eb[i]].y);

        if (id < 0)
        {
            code = id;
            goto done;
        }
    }

    new_vertices = (prc_exact_geom_vertex *)prc_calloc(ctx, (size_t)nv + extra, sizeof(prc_exact_geom_vertex));
    new_triangles = (uint32_t *)prc_calloc(ctx, ((size_t)nt + extra) * 3, sizeof(uint32_t));
    if (new_vertices == NULL || new_triangles == NULL)
    {
        code = PRC_ERROR_MEMORY;
        goto done;
    }
    memcpy(new_vertices, tess_data->vertices, (size_t)nv * sizeof(prc_exact_geom_vertex));
    memcpy(new_triangles, tess_data->triangles, (size_t)nt * 3 * sizeof(uint32_t));

    for (li = 0; li < num_loops; li++)
    {
        const prc_loop_samples *loop = &loops[li];

        if (loop->uv_samples == NULL || loop->samples == NULL)
            continue;
        for (si = 0; si + 1 < loop->num_samples; si++)
        {
            double pu = loop->uv_samples[si].x, pv = loop->uv_samples[si].y, p3[3], d2;
            prc_vec3 world = prc_stitch_to_mesh_frame(ctx, loop_to_mesh, loop->samples[si]);
            int be = prc_stitch_grid_nearest(&grid, pu, pv, -1.0, &d2);
            uint32_t a, b, c = 0, t, n, P, kk, kab = 0;
            uint32_t *tr;
            double dd, n0[3], n1[3], n2[3];
            int found = 0;
            const float *pa, *pb, *pc, *pp;
            prc_vec3 normal;

            p3[0] = world.x; p3[1] = world.y; p3[2] = world.z;
            if (be < 0)
                continue;
            a = ea[be];
            b = eb[be];
            pa = new_vertices[a].position;
            pb = new_vertices[b].position;
            /* Already a vertex of the mesh */
            if ((p3[0] - pa[0]) * (p3[0] - pa[0]) + (p3[1] - pa[1]) * (p3[1] - pa[1]) + (p3[2] - pa[2]) * (p3[2] - pa[2]) <
                    PRC_STITCH_COINCIDENT * PRC_STITCH_COINCIDENT ||
                (p3[0] - pb[0]) * (p3[0] - pb[0]) + (p3[1] - pb[1]) * (p3[1] - pb[1]) + (p3[2] - pb[2]) * (p3[2] - pb[2]) <
                    PRC_STITCH_COINCIDENT * PRC_STITCH_COINCIDENT)
                continue;
            dd = prc_stitch_point_segment_dist3(p3, pa, pb);
            if (dd > max_distance)
                continue;
            t = et[be];
            tr = new_triangles + (size_t)t * 3;
            for (kk = 0; kk < 3; kk++)
                if (tr[kk] == a && tr[(kk + 1) % 3] == b)
                {
                    c = tr[(kk + 2) % 3];
                    kab = kk;
                    found = 1;
                    break;
                }
            if (!found)
                continue;
            pc = new_vertices[c].position;
            P = nv;
            new_vertices[P].position[0] = (float)p3[0];
            new_vertices[P].position[1] = (float)p3[1];
            new_vertices[P].position[2] = (float)p3[2];
            pp = new_vertices[P].position;
            /* The two new triangles must face the way the one they replace faced */
            prc_stitch_tri_normal(pa, pb, pc, n0);
            prc_stitch_tri_normal(pa, pp, pc, n1);
            prc_stitch_tri_normal(pp, pb, pc, n2);
            if (n0[0] * n1[0] + n0[1] * n1[1] + n0[2] * n1[2] <= 0.0 || n0[0] * n2[0] + n0[1] * n2[1] + n0[2] * n2[2] <= 0.0)
                continue;
            if (normal_at == NULL || normal_at(normal_user, pu, pv, &normal) < 0)
            {
                normal.x = 0.0;
                normal.y = 0.0;
                normal.z = 1.0;
            }
            new_vertices[P].normal[0] = (float)normal.x;
            new_vertices[P].normal[1] = (float)normal.y;
            new_vertices[P].normal[2] = (float)normal.z;
            vertex_uv[P].x = pu;
            vertex_uv[P].y = pv;

            /* (a, b, c) becomes (a, P, c) in place, and (P, b, c) is appended */
            n = nt;
            {
                int32_t e_bc = tri_edge[(size_t)t * 3 + (kab + 1) % 3];
                int32_t e_ca = tri_edge[(size_t)t * 3 + (kab + 2) % 3];
                int new_edge;

                tr[0] = a;
                tr[1] = P;
                tr[2] = c;
                new_triangles[(size_t)n * 3 + 0] = P;
                new_triangles[(size_t)n * 3 + 1] = b;
                new_triangles[(size_t)n * 3 + 2] = c;
                tri_edge[(size_t)t * 3 + 0] = be;
                tri_edge[(size_t)t * 3 + 1] = -1;
                tri_edge[(size_t)t * 3 + 2] = e_ca;
                tri_edge[(size_t)n * 3 + 0] = -1;
                tri_edge[(size_t)n * 3 + 1] = e_bc;
                tri_edge[(size_t)n * 3 + 2] = -1;
                if (e_bc >= 0)
                    et[e_bc] = n;
                /* the edge (a, b) of the owner is now (a, P), and (P, b) is a new boundary edge */
                eb[be] = P;
                code = prc_stitch_grid_move(ctx, &grid, (uint32_t)be, vertex_uv[a].x, vertex_uv[a].y, pu, pv);
                if (code < 0)
                    goto done;
                ea[nb] = P;
                eb[nb] = b;
                et[nb] = n;
                new_edge = prc_stitch_grid_add(ctx, &grid, pu, pv, vertex_uv[b].x, vertex_uv[b].y);
                if (new_edge < 0)
                {
                    code = new_edge;
                    goto done;
                }
                tri_edge[(size_t)n * 3 + 0] = (int32_t)nb;
                nb++;
            }
            nt++;
            nv++;
            (*num_inserted)++;
        }
    }

    prc_free(ctx, tess_data->vertices);
    prc_free(ctx, tess_data->triangles);
    tess_data->vertices = new_vertices;
    tess_data->triangles = new_triangles;
    tess_data->number_of_vertices = nv;
    tess_data->number_of_triangles = nt;
    new_vertices = NULL;
    new_triangles = NULL;

done:
    if (grid_ready)
        prc_stitch_grid_free(ctx, &grid);
    prc_free(ctx, keys);
    prc_free(ctx, ea);
    prc_free(ctx, eb);
    prc_free(ctx, et);
    prc_free(ctx, tri_edge);
    prc_free(ctx, new_vertices);
    prc_free(ctx, new_triangles);
    return code;
}
