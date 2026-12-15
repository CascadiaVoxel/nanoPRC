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

/* PRC_TYPE_CRV_Intersection and PRC_TYPE_CRV_Blend02Boundary through the
   sampling information the exact-geometry tessellator uses.

   Intersection: the curve is the piecewise linear approximation given by its
   crossing points, taken at each point's stored parameter. Checked at a
   crossing point, between two whose parameters are unevenly spaced, and
   outside the range they cover (the end point).

   Blend02Boundary: the Blend02 surface at its V minimum (bound 0) or maximum
   (bound 1). The blend here has a straight centre curve along x at z = 1, a
   bound surface that is the plane z = 0 and a bound curve that is the line
   y = 2, z = 1, radius 0.5, so for centre point (t, 0, 1) the first bound's
   rail runs down to (t, 0, 0.5) and the second's runs to (t, 0.5, 1). The
   bound curve is also given by reference to the body's table, as a blend
   does in real files, and must give the same points. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_tessellation_exact_geom.h"

#define EPS 1e-9

static prc_vec3
eval_at(prc_context *ctx, prc_ptr_curve *curve, double t, double *start, double *end, uint32_t *num)
{
    prc_curve_sampling_info info;

    memset(&info, 0, sizeof(info));
    PRC_ASSERT_EQ(prc_get_curve_sample_info(ctx, curve, &info), 0);
    PRC_ASSERT_NOT_NULL(info.curve_eval_func);
    if (start != NULL)
        *start = info.start;
    if (end != NULL)
        *end = info.end;
    if (num != NULL)
        *num = info.num_samples;
    return info.curve_eval_func(ctx, info.curve_params, t);
}

static void
test_intersection(void)
{
    prc_crv_crossing_points_intersection cp[4];
    prc_crv_intersection inter;
    prc_ptr_curve curve;
    prc_vec3 p;
    double start, end;
    uint32_t num;

    memset(cp, 0, sizeof(cp));
    memset(&inter, 0, sizeof(inter));
    memset(&curve, 0, sizeof(curve));

    /* Parameters 0, 1, 3, 4: the middle segment is twice as long in parameter */
    cp[0].parameter = 0.0; cp[0].position.x = 0.0;  cp[0].position.y = 0.0; cp[0].position.z = 0.0;
    cp[1].parameter = 1.0; cp[1].position.x = 10.0; cp[1].position.y = 0.0; cp[1].position.z = 0.0;
    cp[2].parameter = 3.0; cp[2].position.x = 10.0; cp[2].position.y = 20.0; cp[2].position.z = 0.0;
    cp[3].parameter = 4.0; cp[3].position.x = 10.0; cp[3].position.y = 20.0; cp[3].position.z = 5.0;
    inter.crossing_points = cp;
    inter.number_of_crossings = 4;
    inter.parameterization.interval.min_value = 0.0;
    inter.parameterization.interval.max_value = 4.0;
    curve.curve_type = PRC_TYPE_CRV_Intersection;
    curve.crv_intersection = &inter;

    /* At a crossing point: that point */
    p = eval_at(NULL, &curve, 1.0, &start, &end, &num);
    PRC_ASSERT_NEAR(p.x, 10.0, EPS);
    PRC_ASSERT_NEAR(p.y, 0.0, EPS);
    PRC_ASSERT_NEAR(start, 0.0, EPS);
    PRC_ASSERT_NEAR(end, 4.0, EPS);
    PRC_ASSERT_EQ(num, 4u);

    /* Half way through the first segment, and a quarter through the long middle one (parameter 1.5) */
    p = eval_at(NULL, &curve, 0.5, NULL, NULL, NULL);
    PRC_ASSERT_NEAR(p.x, 5.0, EPS);
    p = eval_at(NULL, &curve, 1.5, NULL, NULL, NULL);
    PRC_ASSERT_NEAR(p.x, 10.0, EPS);
    PRC_ASSERT_NEAR(p.y, 5.0, EPS);

    /* Outside the covered range: the end points */
    p = eval_at(NULL, &curve, -3.0, NULL, NULL, NULL);
    PRC_ASSERT_NEAR(p.x, 0.0, EPS);
    p = eval_at(NULL, &curve, 9.0, NULL, NULL, NULL);
    PRC_ASSERT_NEAR(p.z, 5.0, EPS);

    /* An interval wider than the crossing points cover is held inside them */
    inter.parameterization.interval.min_value = -5.0;
    inter.parameterization.interval.max_value = 99.0;
    (void)eval_at(NULL, &curve, 0.0, &start, &end, &num);
    PRC_ASSERT_NEAR(start, 0.0, EPS);
    PRC_ASSERT_NEAR(end, 4.0, EPS);

    /* A curve that runs the other way: implicit parameter = coeff_a x parameter + coeff_b (6.3.4.3), here
       4 - parameter, so the curve starts at the last crossing point and ends at the first */
    inter.parameterization.interval.min_value = 0.0;
    inter.parameterization.interval.max_value = 4.0;
    inter.parameterization.coeff_a = -1.0;
    inter.parameterization.coeff_b = 4.0;
    p = eval_at(NULL, &curve, 4.0, &start, &end, &num);
    PRC_ASSERT_NEAR(start, 4.0, EPS);
    PRC_ASSERT_NEAR(end, 0.0, EPS);
    PRC_ASSERT_NEAR(p.z, 5.0, EPS);
    p = eval_at(NULL, &curve, 0.0, NULL, NULL, NULL);
    PRC_ASSERT_NEAR(p.x, 0.0, EPS);
    inter.parameterization.coeff_a = 0.0;
    inter.parameterization.coeff_b = 0.0;

    /* No crossing points: an error, not a crash */
    inter.number_of_crossings = 0;
    {
        prc_curve_sampling_info info;
        prc_context *ctx = prc_api_new_context(NULL);

        PRC_ASSERT_NOT_NULL(ctx);
        memset(&info, 0, sizeof(info));
        PRC_ASSERT(prc_get_curve_sample_info(ctx, &curve, &info) < 0);
        prc_api_release_context(ctx);
    }
}

static void
make_line(prc_crv_line *line, prc_ptr_curve *curve, double ty, double tz, double min_u, double max_u)
{
    memset(line, 0, sizeof(*line));
    memset(curve, 0, sizeof(*curve));
    line->tag = PRC_TYPE_CRV_Line;
    line->has_transform = 1;
    line->transform.behavior = PRC_TRANSFORMATION_Translate;
    line->transform.translation.y = ty;
    line->transform.translation.z = tz;
    PRC_ASSERT_EQ(prc_exact_geom_set_transform(NULL, &line->exact_geom_transform, &line->transform), 0);
    line->parameterization.interval.min_value = min_u;
    line->parameterization.interval.max_value = max_u;
    line->parameterization.coeff_a = 1.0;
    curve->curve_type = PRC_TYPE_CRV_Line;
    curve->crv_line = line;
}

static void
test_blend02_boundary(void)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_crv_line centre_line, bound_line;
    prc_ptr_curve centre, bound;
    prc_surf_plane plane;
    prc_surf_blend02 blend;
    prc_crv_blend02_boundary boundary;
    prc_ptr_curve boundary_curve;
    prc_ptr_curve *curve_refs[2];
    prc_type_surf *surface_refs[1];
    prc_type_surf blend_surf;
    prc_nano_brep_ref_data refs;
    prc_vec3 p;
    double start, end;
    uint32_t num;
    int pass;

    PRC_ASSERT_NOT_NULL(ctx);

    make_line(&centre_line, &centre, 0.0, 1.0, 0.0, 10.0);
    make_line(&bound_line, &bound, 2.0, 1.0, -100.0, 100.0);

    memset(&plane, 0, sizeof(plane));
    plane.tag = PRC_TYPE_SURF_Plane;
    plane.u_parameter_coeff_a = 1.0;
    plane.v_parameter_coeff_a = 1.0;
    plane.exact_geom_transform.is_identity = 1;
    plane.domain.min_uv.x = -100.0;
    plane.domain.max_uv.x = 100.0;
    plane.domain.min_uv.y = -100.0;
    plane.domain.max_uv.y = 100.0;

    memset(&refs, 0, sizeof(refs));
    curve_refs[0] = &bound;
    curve_refs[1] = &centre;
    refs.curve_refs = curve_refs;
    refs.number_of_curve_refs = 2;
    memset(&blend_surf, 0, sizeof(blend_surf));
    surface_refs[0] = &blend_surf;
    refs.surface_refs = surface_refs;
    refs.number_of_surface_refs = 1;

    for (pass = 0; pass < 3; pass++)
    {
        int bound_index;

        memset(&blend, 0, sizeof(blend));
        blend.tag = PRC_TYPE_SURF_Blend02;
        blend.center_curve = centre;
        /* Pass 2: the centre curve is also named by its place in the table (number 2) */
        if (pass == 2)
        {
            memset(&blend.center_curve, 0, sizeof(blend.center_curve));
            blend.center_curve.is_referenced = 1;
            blend.center_curve.curve_identifier = 2;
        }
        blend.radius0 = 0.5;
        blend.radius1 = 0.5;
        blend.parameterization_type = 0;
        /* Bound 0: the plane z = 0, carried by the blend */
        blend.bound_surface0.surface.surface_type = PRC_TYPE_SURF_Plane;
        blend.bound_surface0.surface.surf_plane = &plane;
        /* Bound 1: the line y = 2, z = 1, carried (pass 0) or named by its place in the body's table (pass 1) */
        if (pass == 0)
        {
            blend.bound_curve1 = bound;
            ctx->internal.nano_brep_ref_current = NULL;
        }
        else
        {
            blend.bound_curve1.is_referenced = 1;
            blend.bound_curve1.curve_identifier = 1;
            ctx->internal.nano_brep_ref_current = &refs;
        }

        for (bound_index = 0; bound_index < 2; bound_index++)
        {
            memset(&boundary, 0, sizeof(boundary));
            memset(&boundary_curve, 0, sizeof(boundary_curve));
            boundary.tag = PRC_TYPE_CRV_Blend02Boundary;
            blend_surf.surface_type = PRC_TYPE_SURF_Blend02;
            blend_surf.surf_blend02 = &blend;
            if (pass == 2)
            {
                /* The blend itself is named by its place in the table (number 1) */
                boundary.surface.is_referenced = 1;
                boundary.surface.surface_identifier = 1;
            }
            else
            {
                boundary.surface.surface.surface_type = PRC_TYPE_SURF_Blend02;
                boundary.surface.surface.surf_blend02 = &blend;
            }
            boundary.bound = bound_index;
            boundary.parameterization.interval.min_value = 0.0;
            boundary.parameterization.interval.max_value = 10.0;
            /* implicit parameter = coeff_a x parameter + coeff_b (6.3.4.3): the parameter 6 is the centre
               point at x = 4, as it was before the reparameterization was added */
            boundary.parameterization.coeff_a = 0.5;
            boundary.parameterization.coeff_b = 1.0;
            boundary_curve.curve_type = PRC_TYPE_CRV_Blend02Boundary;
            boundary_curve.crv_blend02_boundary = &boundary;

            p = eval_at(ctx, &boundary_curve, 6.0, &start, &end, &num);
            PRC_ASSERT_NEAR(start, 0.0, EPS);
            PRC_ASSERT_NEAR(end, 10.0, EPS);
            PRC_ASSERT(num >= 2u);
            PRC_ASSERT_NEAR(p.x, 4.0, 1e-6);
            if (bound_index == 0)
            {
                /* The rail toward the plane z = 0: down by the radius */
                PRC_ASSERT_NEAR(p.y, 0.0, 1e-6);
                PRC_ASSERT_NEAR(p.z, 0.5, 1e-6);
            }
            else
            {
                /* The rail toward the line y = 2, z = 1: out along y by the radius */
                PRC_ASSERT_NEAR(p.y, 0.5, 1e-6);
                PRC_ASSERT_NEAR(p.z, 1.0, 1e-6);
            }
        }
    }
    ctx->internal.nano_brep_ref_current = NULL;
    prc_api_release_context(ctx);
}

int
main(void)
{
    test_intersection();
    test_blend02_boundary();
    return 0;
}
