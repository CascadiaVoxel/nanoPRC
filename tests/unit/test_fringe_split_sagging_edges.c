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

/* An ear-clipped fringe across a narrow cone or cylinder face can be long thin triangles whose
   edges run a long way round the axis: the surface bends away from such an edge by more than the
   triangle is wide. prc_split_curved_triangle_edges splits each edge at its uv midpoint until it
   lies within tolerance of the surface, deciding per edge. The test takes a thin strip of a
   cylinder of radius 1, 1.5 radians round and 0.05 high, as two triangles sharing a diagonal,
   and checks that:
   - every edge of the output is within tolerance of the surface (or too short to split);
   - each piece keeps the winding of its triangle, and the pieces cover the triangle's uv area;
   - both triangles split their shared diagonal at the same points, so no crack opens;
   - a triangle already within tolerance comes back as it was. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define TOL 1e-3
#define MIN_LEN2 (1.5e-4 * 1.5e-4)

static prc_vec3 cylinder(prc_context *ctx, void *params, double u, double v)
{
    prc_vec3 p;

    (void)ctx;
    (void)params;
    p.x = cos(u);
    p.y = sin(u);
    p.z = v;
    return p;
}

static double edge_sag(prc_vec2 a, prc_vec2 b)
{
    prc_vec3 pa = cylinder(NULL, NULL, a.x, a.y), pb = cylinder(NULL, NULL, b.x, b.y);
    prc_vec3 pm = cylinder(NULL, NULL, 0.5 * (a.x + b.x), 0.5 * (a.y + b.y));
    double dx = pm.x - 0.5 * (pa.x + pb.x), dy = pm.y - 0.5 * (pa.y + pb.y), dz = pm.z - 0.5 * (pa.z + pb.z);

    return sqrt(dx * dx + dy * dy + dz * dz);
}

static double area2(prc_vec2 a, prc_vec2 b, prc_vec2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
}

/* Whether p lies on the segment a-c (in uv) */
static int on_segment(prc_vec2 p, prc_vec2 a, prc_vec2 c)
{
    double cr = (c.x - a.x) * (p.y - a.y) - (c.y - a.y) * (p.x - a.x);
    double dt = (p.x - a.x) * (c.x - a.x) + (p.y - a.y) * (c.y - a.y);
    double len2 = (c.x - a.x) * (c.x - a.x) + (c.y - a.y) * (c.y - a.y);

    return fabs(cr) <= 1e-12 && dt >= -1e-12 && dt <= len2 + 1e-12;
}

static int cmp_double(const void *pa, const void *pb)
{
    double a = *(const double *)pa, b = *(const double *)pb;

    return a < b ? -1 : (a > b ? 1 : 0);
}

/* The distinct positions along a-c (as a fraction of its length) of the output vertices on it */
static uint32_t points_on_diagonal(const prc_vec2 *verts, uint32_t num_verts, prc_vec2 a, prc_vec2 c, double *out)
{
    uint32_t i, n = 0, m = 0;
    double len2 = (c.x - a.x) * (c.x - a.x) + (c.y - a.y) * (c.y - a.y);

    for (i = 0; i < num_verts; i++)
        if (on_segment(verts[i], a, c))
            out[n++] = ((verts[i].x - a.x) * (c.x - a.x) + (verts[i].y - a.y) * (c.y - a.y)) / len2;
    qsort(out, n, sizeof(double), cmp_double);
    for (i = 0; i < n; i++)
        if (m == 0 || out[i] - out[m - 1] > 1e-12)
            out[m++] = out[i];
    return m;
}

static int check_split(prc_context *ctx, prc_vec2 a, prc_vec2 b, prc_vec2 c,
    prc_vec2 **verts, uint32_t *num_verts, uint32_t **tris, uint32_t *num_tris)
{
    uint32_t verts_cap = 0, tris_cap = 0, t, k;
    double area = 0.0;
    int code;

    *verts = NULL;
    *tris = NULL;
    *num_verts = 0;
    *num_tris = 0;
    code = prc_split_curved_triangle_edges(ctx, cylinder, NULL, a, b, c, 0, TOL, MIN_LEN2, 0,
        verts, num_verts, &verts_cap, tris, num_tris, &tris_cap);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT(*num_tris > 1);
    for (t = 0; t < *num_tris; t++)
    {
        prc_vec2 p[3];
        double s;

        for (k = 0; k < 3; k++)
            p[k] = (*verts)[(*tris)[t * 3 + k]];
        s = area2(p[0], p[1], p[2]);
        PRC_ASSERT(s > 0.0);
        area += s;
        for (k = 0; k < 3; k++)
        {
            prc_vec2 q = p[k], r = p[(k + 1) % 3];
            double len2 = (r.x - q.x) * (r.x - q.x) + (r.y - q.y) * (r.y - q.y);

            PRC_ASSERT(edge_sag(q, r) <= TOL || len2 <= MIN_LEN2);
        }
    }
    PRC_ASSERT_NEAR(area, area2(a, b, c), 1e-12);
    return 0;
}

int main(void)
{
    prc_context *ctx;
    prc_vec2 a, b, c, d;
    prc_vec2 *v1, *v2;
    uint32_t *t1, *t2, nv1, nv2, nt1, nt2, n1, n2, i;
    double *on1, *on2;

    PRC_TEST_BEGIN("fringe_split_sagging_edges");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    a.x = 0.0; a.y = 0.0;
    b.x = 1.5; b.y = 0.0;
    c.x = 1.5; c.y = 0.05;
    d.x = 0.0; d.y = 0.05;

    /* the strip's long edges are well beyond the tolerance to start with */
    PRC_ASSERT(edge_sag(a, b) > 100.0 * TOL);
    PRC_ASSERT(edge_sag(a, c) > 100.0 * TOL);

    PRC_ASSERT_EQ(check_split(ctx, a, b, c, &v1, &nv1, &t1, &nt1), 0);
    PRC_ASSERT_EQ(check_split(ctx, a, c, d, &v2, &nv2, &t2, &nt2), 0);

    /* the shared diagonal a-c is split at the same points by both */
    on1 = (double *)malloc((nv1 + 1) * sizeof(double));
    on2 = (double *)malloc((nv2 + 1) * sizeof(double));
    PRC_ASSERT(on1 != NULL && on2 != NULL);
    n1 = points_on_diagonal(v1, nv1, a, c, on1);
    n2 = points_on_diagonal(v2, nv2, a, c, on2);
    PRC_ASSERT(n1 > 2);
    PRC_ASSERT_EQ(n1, n2);
    for (i = 0; i < n1; i++)
        PRC_ASSERT_NEAR(on1[i], on2[i], 1e-12);
    free(on1);
    free(on2);
    prc_free(ctx, v1);
    prc_free(ctx, t1);
    prc_free(ctx, v2);
    prc_free(ctx, t2);

    /* a small triangle already within tolerance comes back as it was */
    {
        prc_vec2 *v = NULL, p, q, r;
        uint32_t *t = NULL, nv = 0, nt = 0, vcap = 0, tcap = 0;

        p.x = 0.2; p.y = 0.0;
        q.x = 0.23; q.y = 0.0;
        r.x = 0.21; r.y = 0.04;
        PRC_ASSERT_EQ(prc_split_curved_triangle_edges(ctx, cylinder, NULL, p, q, r, 0, TOL, MIN_LEN2, 0,
            &v, &nv, &vcap, &t, &nt, &tcap), 0);
        PRC_ASSERT_EQ(nt, 1);
        PRC_ASSERT_EQ(nv, 3);
        PRC_ASSERT(v[t[0]].x == p.x && v[t[0]].y == p.y);
        PRC_ASSERT(v[t[1]].x == q.x && v[t[1]].y == q.y);
        PRC_ASSERT(v[t[2]].x == r.x && v[t[2]].y == r.y);
        prc_free(ctx, v);
        prc_free(ctx, t);
    }

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
