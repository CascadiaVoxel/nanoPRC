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

/* Segment of exact tessellation work that converts ana and iso surfaces
   to non-compressed forms */

#include "prc_tessellation_exact_geom.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

static double
prc_get_hcg_circle_radius(const prc_hcg_circle_information *info)
{
    prc_vec3 center_to_point;
    double radius = 0.0;

    if (!info->has_center)
    {
        return 0.0;
    }

    if (info->has_start_end_points)
    {
        prc_vec_sub(info->start_point, info->center, &center_to_point);
        radius = prc_vec_length_sqrt(center_to_point);
        if (radius > 0.0)
        {
            return radius;
        }
        prc_vec_sub(info->end_point, info->center, &center_to_point);
        radius = prc_vec_length_sqrt(center_to_point);
        if (radius > 0.0)
        {
            return radius;
        }
    }

    if (info->has_middle_of_arc_point)
    {
        prc_vec_sub(info->middle_of_arc_point, info->center, &center_to_point);
        radius = prc_vec_length_sqrt(center_to_point);
        if (radius > 0.0)
        {
            return radius;
        }
    }

    return 0.0;
}

static int
prc_build_iso_cylinder_from_circle_data(prc_context *ctx,
    const prc_hcg_circle_information *circle_info,
    const prc_vec3 *line_start,
    const prc_vec3 *line_end,
    const prc_vec3 *common_vertex,
    prc_surf_cylinder *cylinder)
{
    prc_vec3 axis;
    prc_vec3 center;
    prc_vec3 radial_vec;
    prc_vec3 x_axis;
    prc_vec3 y_axis;
    prc_vec3 ref_axis;
    prc_vec3 line_dir;
    double radius = 0.0;
    int code;

    if (circle_info == NULL || cylinder == NULL)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Invalid cylinder circle data in prc_build_iso_cylinder_from_circle_data\n");
        return PRC_ERROR_PARSE;
    }
    if (!circle_info->has_center)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "Missing cylinder circle center in prc_build_iso_cylinder_from_circle_data\n");
        return PRC_ERROR_PARSE;
    }

    memset(cylinder, 0, sizeof(*cylinder));
    center = circle_info->center;

    if (circle_info->has_normal)
    {
        axis = circle_info->normal;
    }
    else if (line_start != NULL && line_end != NULL)
    {
        prc_vec_sub(*line_end, *line_start, &line_dir);
        axis = line_dir;
    }
    else
    {
        axis.x = 0.0;
        axis.y = 0.0;
        axis.z = 1.0;
    }
    code = prc_vec_normalize_sqrt(&axis);
    if (code < 0)
    {
        prc_error(ctx, code, "Degenerate cylinder axis in prc_build_iso_cylinder_from_circle_data\n");
        return code;
    }

    if (common_vertex != NULL)
    {
        prc_vec_sub(*common_vertex, center, &radial_vec);
    }
    else if (line_start != NULL && line_end != NULL)
    {
        prc_vec3 line_mid;
        prc_vec_avg(*line_start, *line_end, &line_mid);
        prc_vec_sub(line_mid, center, &radial_vec);
    }
    else if (circle_info->has_start_end_points)
    {
        prc_vec_sub(circle_info->start_point, center, &radial_vec);
    }
    else
    {
        radial_vec.x = 1.0;
        radial_vec.y = 0.0;
        radial_vec.z = 0.0;
    }

    if (prc_vec_length_sqrt(radial_vec) > 0.0)
    {
        double axial_component = prc_vec_dot_product(radial_vec, axis);
        prc_vec3 axial_vec = axis;
        prc_vec_scale(axial_component, &axial_vec);
        prc_vec_sub(radial_vec, axial_vec, &radial_vec);
        radius = prc_vec_length_sqrt(radial_vec);
    }
    if (radius <= 0.0 && circle_info->has_start_end_points)
    {
        prc_vec_sub(circle_info->start_point, center, &radial_vec);
        if (prc_vec_length_sqrt(radial_vec) > 0.0)
        {
            double axial_component = prc_vec_dot_product(radial_vec, axis);
            prc_vec3 axial_vec = axis;
            prc_vec_scale(axial_component, &axial_vec);
            prc_vec_sub(radial_vec, axial_vec, &radial_vec);
            radius = prc_vec_length_sqrt(radial_vec);
        }
    }
    if (radius <= 0.0 && circle_info->has_middle_of_arc_point)
    {
        prc_vec_sub(circle_info->middle_of_arc_point, center, &radial_vec);
        if (prc_vec_length_sqrt(radial_vec) > 0.0)
        {
            double axial_component = prc_vec_dot_product(radial_vec, axis);
            prc_vec3 axial_vec = axis;
            prc_vec_scale(axial_component, &axial_vec);
            prc_vec_sub(radial_vec, axial_vec, &radial_vec);
            radius = prc_vec_length_sqrt(radial_vec);
        }
    }
    if (radius <= 0.0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Invalid cylinder radius in prc_build_iso_cylinder_from_circle_data\n");
        return PRC_ERROR_PARSE;
    }

    if (prc_vec_length_sqrt(radial_vec) > 0.0)
    {
        prc_vec_scale(1.0 / prc_vec_length_sqrt(radial_vec), &radial_vec);
        x_axis = radial_vec;
    }
    else
    {
        if (fabs(axis.z) > 0.9)
        {
            ref_axis.x = 1.0;
            ref_axis.y = 0.0;
            ref_axis.z = 0.0;
        }
        else
        {
            ref_axis.x = 0.0;
            ref_axis.y = 0.0;
            ref_axis.z = 1.0;
        }
        prc_vec_cross(ref_axis, axis, &x_axis);
        code = prc_vec_normalize_sqrt(&x_axis);
        if (code < 0)
        {
            x_axis.x = 1.0;
            x_axis.y = 0.0;
            x_axis.z = 0.0;
        }
    }

    prc_vec_cross(axis, x_axis, &y_axis);
    code = prc_vec_normalize_sqrt(&y_axis);
    if (code < 0)
    {
        y_axis.x = 0.0;
        y_axis.y = 1.0;
        y_axis.z = 0.0;
    }

    cylinder->tag = PRC_TYPE_SURF_Cylinder;
    cylinder->has_transform = 1;
    cylinder->transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
    cylinder->transform.translation = center;
    cylinder->transform.rotation[0] = x_axis;
    cylinder->transform.rotation[1] = y_axis;
    cylinder->transform.scale = 1.0;
    cylinder->radius = radius;
    cylinder->parameterization.swap_uv = 0;
    cylinder->parameterization.surface_domain.min_uv.x = 0.0;
    cylinder->parameterization.surface_domain.min_uv.y = 0.0;
    cylinder->parameterization.surface_domain.max_uv.x = 2.0 * PRC_PI;
    cylinder->parameterization.surface_domain.max_uv.y = 1.0;

    if (prc_exact_geom_set_transform(ctx, &cylinder->exact_geom_transform, &cylinder->transform) < 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Failed to initialize cylinder transform in prc_build_iso_cylinder_from_circle_data\n");
        return PRC_ERROR_INTERNAL;
    }

    return 0;
}

static int
prc_compute_circle_angle_basis(prc_context *ctx, const prc_vec3 *plane_normal,
    prc_vec3 *u_axis, prc_vec3 *v_axis)
{
    prc_vec3 ref_axis;
    prc_vec3 normal = *plane_normal;
    int code;

    if (fabs(normal.z) > 0.9)
    {
        ref_axis.x = 1.0;
        ref_axis.y = 0.0;
        ref_axis.z = 0.0;
    }
    else
    {
        ref_axis.x = 0.0;
        ref_axis.y = 0.0;
        ref_axis.z = 1.0;
    }

    prc_vec_cross(ref_axis, normal, u_axis);
    code = prc_vec_normalize_sqrt(u_axis);
    if (code < 0)
    {
        prc_error(ctx, code, "Degenerate u_axis in prc_compute_circle_angle_basis\n");
        return code;
    }
    prc_vec_cross(normal, *u_axis, v_axis);
    code = prc_vec_normalize_sqrt(v_axis);
    if (code < 0)
    {
        prc_error(ctx, code, "Degenerate v_axis in prc_compute_circle_angle_basis\n");
        return code;
    }
    return 0;
}

static double
prc_compute_circle_angle(prc_context *ctx, const prc_vec3 *center, const prc_vec3 *plane_normal,
    const prc_vec3 *point)
{
    prc_vec3 u_axis;
    prc_vec3 v_axis;
    prc_vec3 rel;
    double x;
    double y;
    int code;

    code = prc_compute_circle_angle_basis(ctx, plane_normal, &u_axis, &v_axis);
    if (code < 0)
    {
        return 0; /* Degenerate case */
    }
    prc_vec_sub(*point, *center, &rel);
    x = prc_vec_dot_product(rel, u_axis);
    y = prc_vec_dot_product(rel, v_axis);
    return atan2(y, x);
}

static void
prc_normalize_angle_range(double *min_angle, double *max_angle)
{
    double span = *max_angle - *min_angle;

    if (span < 0.0)
    {
        span += 2.0 * PRC_PI;
        *max_angle = *min_angle + span;
    }
    if (span <= 0.0)
    {
        *max_angle = *min_angle + 2.0 * PRC_PI;
    }
}

static int
prc_build_iso_torus_from_circle_data(prc_context *ctx,
    const prc_hcg_circle_information *major_radius_circle_info,
    const prc_hcg_circle_information *minor_radius_circle_info,
    const prc_vec3 *common_vertex, prc_surf_torus *torus)
{
    prc_vec3 torus_center;
    prc_vec3 torus_axis;
    prc_vec3 minor_center_to_major_center;
    prc_vec3 major_center_to_common;
    prc_vec3 torus_reference;
    prc_vec3 x_axis;
    prc_vec3 y_axis;
    double major_radius;
    double minor_radius;
    double u_min = 0.0;
    double u_max = 2.0 * PRC_PI;
    double v_min = 0.0;
    double v_max = 2.0 * PRC_PI;
    int code;

    if (major_radius_circle_info == NULL || minor_radius_circle_info == NULL || torus == NULL)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Invalid torus circle data in prc_build_iso_torus_from_circle_data\n");
        return PRC_ERROR_PARSE;
    }
    if (!major_radius_circle_info->has_center || !minor_radius_circle_info->has_center)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "Missing torus circle center: a zero/PI/2PI compressed circle cannot define a torus without a resolvable center\n");
        return PRC_ERROR_PARSE;
    }

    memset(torus, 0, sizeof(*torus));
    torus_center = major_radius_circle_info->center;
    torus->tag = PRC_TYPE_SURF_Torus;
    torus->has_transform = 1;
    torus->transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
    torus->transform.translation = torus_center;
    torus->transform.scale = 1.0;

    if (major_radius_circle_info->has_normal)
    {
        torus_axis = major_radius_circle_info->normal;
    }
    else if (common_vertex != NULL)
    {
        prc_vec_sub(minor_radius_circle_info->center, major_radius_circle_info->center, &minor_center_to_major_center);
        prc_vec_sub(*common_vertex, major_radius_circle_info->center, &major_center_to_common);
        prc_vec_cross(minor_center_to_major_center, major_center_to_common, &torus_axis);
    }
    else
    {
        torus_axis.x = 0.0;
        torus_axis.y = 0.0;
        torus_axis.z = 1.0;
    }
    code = prc_vec_normalize_sqrt(&torus_axis);
    if (code < 0)
    {
        prc_error(ctx, code, "Degenerate torus axis in prc_build_iso_torus_from_circle_data\n");
        return code;
    }

    major_radius = prc_get_hcg_circle_radius(major_radius_circle_info);
    minor_radius = prc_get_hcg_circle_radius(minor_radius_circle_info);
    if (major_radius <= 0.0 || minor_radius <= 0.0)
    {
        if (common_vertex != NULL)
        {
            prc_vec_sub(*common_vertex, torus_center, &major_center_to_common);
            if (prc_vec_length_sqrt(major_center_to_common) > 0.0)
            {
                major_radius = prc_vec_length_sqrt(major_center_to_common);
            }
        }
        if (major_radius <= 0.0 || minor_radius <= 0.0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Invalid torus radii in prc_build_iso_torus_from_circle_data\n");
            return PRC_ERROR_PARSE;
        }
    }
    torus->major_radius = major_radius;
    torus->minor_radius = minor_radius;

    if (common_vertex != NULL)
    {
        prc_vec_sub(minor_radius_circle_info->center, torus_center, &minor_center_to_major_center);
        if (prc_vec_length_sqrt(minor_center_to_major_center) > 0.0)
        {
            prc_vec_scale(1.0 / prc_vec_length_sqrt(minor_center_to_major_center), &minor_center_to_major_center);
            x_axis = minor_center_to_major_center;
        }
        else
        {
            prc_vec_sub(*common_vertex, torus_center, &major_center_to_common);
            if (prc_vec_length_sqrt(major_center_to_common) > 0.0)
            {
                prc_vec_scale(1.0 / prc_vec_length_sqrt(major_center_to_common), &major_center_to_common);
                x_axis = major_center_to_common;
            }
            else
            {
                x_axis.x = 1.0;
                x_axis.y = 0.0;
                x_axis.z = 0.0;
            }
        }
    }
    else
    {
        x_axis.x = 1.0;
        x_axis.y = 0.0;
        x_axis.z = 0.0;
    }

    if (fabs(torus_axis.z) > 0.9)
    {
        torus_reference.x = 1.0;
        torus_reference.y = 0.0;
        torus_reference.z = 0.0;
    }
    else
    {
        torus_reference.x = 0.0;
        torus_reference.y = 0.0;
        torus_reference.z = 1.0;
    }

    prc_vec_cross(torus_reference, torus_axis, &x_axis);
    code = prc_vec_normalize_sqrt(&x_axis);
    if (code < 0)
    {
        x_axis.x = 1.0;
        x_axis.y = 0.0;
        x_axis.z = 0.0;
        code = prc_vec_normalize_sqrt(&x_axis);
        if (code < 0)
        {
            return code;
        }
    }
    prc_vec_cross(torus_axis, x_axis, &y_axis);
    code = prc_vec_normalize_sqrt(&y_axis);
    if (code < 0)
    {
        y_axis.x = 0.0;
        y_axis.y = 1.0;
        y_axis.z = 0.0;
    }

    torus->transform.rotation[0] = x_axis;
    torus->transform.rotation[1] = y_axis;
    torus->parameterization.swap_uv = 0;

    if (major_radius_circle_info->has_start_end_points && major_radius_circle_info->has_center)
    {
        double theta_start = prc_compute_circle_angle(ctx, &major_radius_circle_info->center, &torus_axis,
            &major_radius_circle_info->start_point);
        double theta_end = prc_compute_circle_angle(ctx, &major_radius_circle_info->center, &torus_axis,
            &major_radius_circle_info->end_point);
        u_min = theta_start;
        u_max = theta_end;
        prc_normalize_angle_range(&u_min, &u_max);
    }
    if (minor_radius_circle_info->has_start_end_points && minor_radius_circle_info->has_center)
    {
        double theta_start = prc_compute_circle_angle(ctx, &minor_radius_circle_info->center, &torus_axis,
            &minor_radius_circle_info->start_point);
        double theta_end = prc_compute_circle_angle(ctx, &minor_radius_circle_info->center, &torus_axis,
            &minor_radius_circle_info->end_point);
        v_min = theta_start;
        v_max = theta_end;
        prc_normalize_angle_range(&v_min, &v_max);
    }
    if (major_radius_circle_info->is_full_circle)
    {
        u_min = 0.0;
        u_max = 2.0 * PRC_PI;
    }
    if (minor_radius_circle_info->is_full_circle)
    {
        v_min = 0.0;
        v_max = 2.0 * PRC_PI;
    }

    torus->parameterization.surface_domain.min_uv.x = u_min;
    torus->parameterization.surface_domain.min_uv.y = v_min;
    torus->parameterization.surface_domain.max_uv.x = u_max;
    torus->parameterization.surface_domain.max_uv.y = v_max;

    if (prc_exact_geom_set_transform(ctx, &torus->exact_geom_transform, &torus->transform) < 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Failed to initialize torus transform in prc_build_iso_torus_from_circle_data\n");
        return PRC_ERROR_INTERNAL;
    }

    return 0;
}

/* In the ISO surface case add the compressed curve as a coedge */
static int
prc_convert_comp_curve_to_coedge(prc_context *ctx,
    prc_compressed_curve *comp_curve, prc_coedge_in_loop *coedge,
    uint8_t coedge_orientation, uint8_t curve_deduced,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code;
    prc_topo_coedge *topo_coedge = NULL;
    prc_topo_single_wire_compress *topo_single_wire_compress = NULL;

    coedge->next_coedge.is_stored = 0;
    coedge->next_coedge.topo = (prc_topo *)prc_calloc(ctx, 1, sizeof(prc_topo));
    if (coedge->next_coedge.topo == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for coedge->next_coedge.topo\n");
        return PRC_ERROR_MEMORY;
    }
    coedge->next_coedge.topo->tag = PRC_TYPE_TOPO_CoEdge;
    coedge->next_coedge.topo->topo_coedge = (prc_topo_coedge *)prc_calloc(ctx, 1, sizeof(prc_topo_coedge));
    if (coedge->next_coedge.topo->topo_coedge == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for coedge->next_coedge.topo->topo_coedge\n");
        return PRC_ERROR_MEMORY;
    }

    topo_coedge = coedge->next_coedge.topo->topo_coedge;
    topo_coedge->tag = PRC_TYPE_TOPO_CoEdge;
    topo_coedge->coedge_orientation = coedge_orientation; /* 1 means it is correct. 0 is reversed */
    topo_coedge->ptr_topology.is_stored = 0;
    topo_coedge->ptr_topology.topo = (prc_topo *)prc_calloc(ctx, 1, sizeof(prc_topo));
    if (topo_coedge->ptr_topology.topo == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for topo_coedge->ptr_topology.topo\n");
        return PRC_ERROR_MEMORY;
    }

    /* Set this one to the compressed wire type. This should be enough. No need
       to convert this to a non-compressed form as we already support the compressed
       curve sampling */
    topo_coedge->ptr_topology.topo->tag = PRC_TYPE_TOPO_SingleWireBodyCompress;

    topo_coedge->ptr_topology.topo->topo_single_wire_compress =
        (prc_topo_single_wire_compress *)prc_calloc(ctx, 1, sizeof(prc_topo_single_wire_compress));
    if (topo_coedge->ptr_topology.topo->topo_single_wire_compress == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for topo_single_wire_compress\n");
        return PRC_ERROR_MEMORY;
    }
    topo_single_wire_compress = topo_coedge->ptr_topology.topo->topo_single_wire_compress;
    topo_single_wire_compress->tag = PRC_TYPE_TOPO_SingleWireBodyCompress;
    topo_single_wire_compress->ref_or_compressed_curve.curve_is_not_already_stored = 1;

    if (curve_deduced)
    {
        /* In this case the incoming curve was on the stack and we need to allocate
           copy and then free later */
        prc_compressed_curve *new_curve = (prc_compressed_curve *)prc_calloc(ctx, 1, sizeof(prc_compressed_curve));
        if (new_curve == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for prc_compressed_curve\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(new_curve, comp_curve, sizeof(prc_compressed_curve));
        topo_single_wire_compress->ref_or_compressed_curve.compressed_curve = new_curve;
        topo_single_wire_compress->ref_or_compressed_curve.is_deduced_curve = 1;
    }
    else
    {
        topo_single_wire_compress->ref_or_compressed_curve.compressed_curve = comp_curve;
        topo_single_wire_compress->ref_or_compressed_curve.is_deduced_curve = 0;
    }
    topo_single_wire_compress->ref_data = compressed_data;

    return 0;
}

/* In the ANA surface case add the compressed curve as a coedge */
static int
prc_convert_compref_curve_to_coedge(prc_context *ctx,
    prc_ref_or_compressed_curve *comp_curve, prc_coedge_in_loop *coedge,
    prc_nano_brep_compressed_data *compressed_data, prc_exact_geom_wire_data *wire_data)
{
    int code;
    prc_compressed_curve *curve = NULL;
    prc_topo_coedge *topo_coedge = NULL;
    prc_topo_single_wire_compress *topo_single_wire_compress = NULL;

    coedge->next_coedge.is_stored = 0;
    coedge->next_coedge.topo = (prc_topo *)prc_calloc(ctx, 1, sizeof(prc_topo));
    if (coedge->next_coedge.topo == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for coedge->next_coedge.topo\n");
        return PRC_ERROR_MEMORY;
    }
    coedge->next_coedge.topo->tag = PRC_TYPE_TOPO_CoEdge;
    coedge->next_coedge.topo->topo_coedge = (prc_topo_coedge *)prc_calloc(ctx, 1, sizeof(prc_topo_coedge));
    if (coedge->next_coedge.topo->topo_coedge == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for coedge->next_coedge.topo->topo_coedge\n");
        return PRC_ERROR_MEMORY;
    }

    topo_coedge = coedge->next_coedge.topo->topo_coedge;
    topo_coedge->tag = PRC_TYPE_TOPO_CoEdge;
    /* A curve named by index was stored by the face that shares it, and runs the
       other way round in this one, as in the iso case below */
    topo_coedge->coedge_orientation = (comp_curve->curve_is_not_already_stored ||
                                       comp_curve->is_deduced_curve) ? 1 : 0;
    topo_coedge->ptr_topology.is_stored = 0;
    topo_coedge->ptr_topology.topo = (prc_topo *)prc_calloc(ctx, 1, sizeof(prc_topo));
    if (topo_coedge->ptr_topology.topo == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for topo_coedge->ptr_topology.topo\n");
        return PRC_ERROR_MEMORY;
    }

    /* Set this one to the compressed wire type. This should be enough. No need
       to convert this to a non-compressed form as we already support the compressed
       curve sampling */
    topo_coedge->ptr_topology.topo->tag = PRC_TYPE_TOPO_SingleWireBodyCompress;

    topo_coedge->ptr_topology.topo->topo_single_wire_compress =
        (prc_topo_single_wire_compress *)prc_calloc(ctx, 1, sizeof(prc_topo_single_wire_compress));
    if (topo_coedge->ptr_topology.topo->topo_single_wire_compress == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for topo_single_wire_compress\n");
        return PRC_ERROR_MEMORY;
    }
    topo_single_wire_compress = topo_coedge->ptr_topology.topo->topo_single_wire_compress;
    topo_single_wire_compress->tag = PRC_TYPE_TOPO_SingleWireBodyCompress;
    topo_single_wire_compress->ref_or_compressed_curve = *comp_curve;
    topo_single_wire_compress->ref_data = compressed_data;

    if (wire_data != NULL)
    {
        code = prc_get_compressed_curve(ctx, comp_curve, &curve, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get compressed curve in prc_convert_comp_curve_to_coedge\n");
            return code;
        }

        /* We are creating a loop of samples from multiple curves. We need to
           allocate more data and the */
        prc_exact_geom_wire_data wire_data_new;
        uint8_t discard_endpoint = 1;
        uint8_t reverse_curve = 0;

        code = prc_sample_compressed_curve(ctx, NULL, curve, 0, &wire_data_new, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to sample compressed curve in prc_convert_comp_curve_to_coedge\n");
            return code;
        }

        if (wire_data->points != NULL && wire_data->number_of_points > 0)
        {
            /* Check that the last point of the existing wire_data matches the first point of the new data */
            if (prc_vec_dist_between_two_points(wire_data->points[wire_data->number_of_points - 1], wire_data_new.points[0]) > 1e-6)
            {
                /* Plan to reverse the next curve */
                reverse_curve = 1;
            }
        }
        else
        {
            discard_endpoint = 0; /* No existing points, so we don't need to discard the first point of the new data */
        }

        /* Realloc the points in wire_data and combine with the new data with
           an edge sanity check */
        if (wire_data->points ==  NULL)
        {
            wire_data->points = (prc_vec3 *)prc_calloc(ctx, wire_data_new.number_of_points, sizeof(prc_vec3));
            if (wire_data->points == NULL)
            {
                prc_free(ctx, wire_data_new.points);
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for wire_data->points\n");
                return PRC_ERROR_MEMORY;
            }
        }
        else
        {
            wire_data->points = (prc_vec3 *)prc_realloc(ctx, wire_data->points,
                (wire_data->number_of_points + wire_data_new.number_of_points - 1) * sizeof(prc_vec3));
            if (wire_data->points == NULL)
            {
                prc_free(ctx, wire_data_new.points);
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for wire_data->points\n");
                return PRC_ERROR_MEMORY;
            }
        }
        if (discard_endpoint)
        {
            memmove(&wire_data_new.points[0], &wire_data_new.points[1],
                (wire_data_new.number_of_points - 1) * sizeof(prc_vec3));
            wire_data_new.number_of_points -= 1;
        }
        if (reverse_curve)
        {
            for (uint32_t i = 0; i < wire_data_new.number_of_points / 2; ++i)
            {
                prc_vec3 temp = wire_data_new.points[i];
                wire_data_new.points[i] = wire_data_new.points[wire_data_new.number_of_points - 1 - i];
                wire_data_new.points[wire_data_new.number_of_points - 1 - i] = temp;
            }
        }
        memcpy(&wire_data->points[wire_data->number_of_points], wire_data_new.points,
               wire_data_new.number_of_points * sizeof(prc_vec3));
        wire_data->number_of_points = wire_data->number_of_points + wire_data_new.number_of_points;
        prc_free(ctx, wire_data_new.points);
    }

    return 0;
}

static void prc_orient_ana_loop_coedges(prc_context *ctx, prc_ana_face_trim_loop *ana_loop,
    prc_topo_loop *topo_loop, prc_nano_brep_compressed_data *compressed_data);

/* In the ISO surface case, add the four curves to a loop */
static int
prc_convert_iso_curves_to_std_loop(prc_context *ctx, prc_compressed_curve **curves,
    prc_ptr_topology *synthetic_loop, uint8_t *coedge_orientation, uint8_t *curve_deduced,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code;
    uint32_t curve_count = 4;
    uint32_t j;

    synthetic_loop->is_stored = 0;
    synthetic_loop->topo = (prc_topo *)prc_calloc(ctx, 1, sizeof(prc_topo));
    if (synthetic_loop->topo == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for synthetic_loop->topo\n");
        return PRC_ERROR_MEMORY;
    }

    synthetic_loop->topo->tag = PRC_TYPE_TOPO_Loop;
    synthetic_loop->topo->topo_loop = (prc_topo_loop *)prc_calloc(ctx, 1, sizeof(prc_topo_loop));
    if (synthetic_loop->topo->topo_loop == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for synthetic_loop->topo->topo_loop\n");
        return PRC_ERROR_MEMORY;
    }

    synthetic_loop->topo->topo_loop->number_of_coedges = curve_count;
    synthetic_loop->topo->topo_loop->coedge = (prc_coedge_in_loop *)prc_calloc(ctx, curve_count, sizeof(prc_coedge_in_loop));
    if (synthetic_loop->topo->topo_loop->coedge == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for synthetic_loop->topo->topo_loop->coedge\n");
        return PRC_ERROR_MEMORY;
    }

    for (j = 0; j < curve_count; j++)
    {
        prc_coedge_in_loop *coedge = &synthetic_loop->topo->topo_loop->coedge[j];
        code = prc_convert_comp_curve_to_coedge(ctx, curves[j], coedge,
            coedge_orientation[j], curve_deduced[j], compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to convert ana loop to std loop in prc_convert_comp_curve_to_coedge\n");
            return code;
        }
    }
    return 0;
}

static int
prc_convert_compressed_loop_to_std_loop(prc_context *ctx, prc_ana_face_trim_loop *ana_loop,
    prc_ptr_topology *synthetic_loop,
    prc_nano_brep_compressed_data *compressed_data, prc_exact_geom_wire_data *wire_data)
{
    int code;
    uint32_t j;
    uint32_t curve_count = ana_loop->curve_count;

    synthetic_loop->is_stored = 0;
    synthetic_loop->topo = (prc_topo *)prc_calloc(ctx, 1, sizeof(prc_topo));
    if (synthetic_loop->topo == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for synthetic_loop->topo\n");
        return PRC_ERROR_MEMORY;
    }

    synthetic_loop->topo->tag = PRC_TYPE_TOPO_Loop;
    synthetic_loop->topo->topo_loop = (prc_topo_loop *)prc_calloc(ctx, 1, sizeof(prc_topo_loop));
    if (synthetic_loop->topo->topo_loop == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for synthetic_loop->topo->topo_loop\n");
        return PRC_ERROR_MEMORY;
    }

    synthetic_loop->topo->topo_loop->number_of_coedges = curve_count;
    synthetic_loop->topo->topo_loop->coedge = (prc_coedge_in_loop *)prc_calloc(ctx, curve_count, sizeof(prc_coedge_in_loop));
    if (synthetic_loop->topo->topo_loop->coedge == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for synthetic_loop->topo->topo_loop->coedge\n");
        return PRC_ERROR_MEMORY;
    }

    for (j = 0; j < curve_count; j++)
    {
        prc_coedge_in_loop *coedge = &synthetic_loop->topo->topo_loop->coedge[j];
        prc_ref_or_compressed_curve *comp_curve = &ana_loop->trim_curves[j];
        code = prc_convert_compref_curve_to_coedge(ctx, comp_curve, coedge,
            compressed_data, wire_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to convert ana loop to std loop in prc_convert_compref_curve_to_coedge\n");
            return code;
        }
    }

    prc_orient_ana_loop_coedges(ctx, ana_loop, synthetic_loop->topo->topo_loop, compressed_data);

    /* loop_surface_orientation (Table 231 AnaFaceTrimLoop, spec-documented
       only as a bare "Orientation of loop with surface" boolean, no stated
       polarity) says whether this whole loop needs to be walked in the
       opposite overall direction to match this surface's orientation
       convention -- e.g. a cylinder's two rim loops commonly need opposite
       net winding so prc_point_inside_trimmed_region's wind-sign AND test
       produces the band between them rather than rejecting it outright.
       This is forwarded into the standard (non-ana-specific) loop_orientation
       field Table 186 already reserves for exactly this; prc_sample_loop
       reverses the loop's fully concatenated sample array once it is built
       if that field says to, which also fixes this same gap for ordinary
       (non-ana) B-rep loops that carry the same bit */
    synthetic_loop->topo->topo_loop->loop_orientation = ana_loop->loop_surface_orientation;

#if PRC_DEBUG_TESSELLATION_TRACE
    printf("=== ANA LOOP DEBUG (curve_count=%u, loop_orient=%u) ===\n",
        curve_count, ana_loop->loop_surface_orientation);
    for (j = 0; j < curve_count; j++)
    {
        prc_compressed_curve *dbg_curve = NULL;
        prc_get_compressed_curve(ctx, &ana_loop->trim_curves[j], &dbg_curve, compressed_data);
        printf("  curve[%u]: not_stored=%u, deduced=%u, type=%d\n",
            j,
            ana_loop->trim_curves[j].curve_is_not_already_stored,
            ana_loop->trim_curves[j].is_deduced_curve,
            dbg_curve ? (int)dbg_curve->curve_type : -1);
    }
    if (wire_data != NULL)
    {
        printf("  wire_data: num_points=%u", wire_data->number_of_points);
        if (wire_data->number_of_points > 0)
        {
            prc_vec3 p_first = wire_data->points[0];
            prc_vec3 p_last = wire_data->points[wire_data->number_of_points - 1];
            printf(", first=(%.4f, %.4f, %.4f), last=(%.4f, %.4f, %.4f), gap=%.6f",
                p_first.x, p_first.y, p_first.z,
                p_last.x, p_last.y, p_last.z,
                prc_vec_dist_between_two_points(p_first, p_last));
        }
        printf("\n");
    }

#endif

    return 0;
}

static int
prc_convert_ana_loops_to_std_loops(prc_context *ctx, prc_topo_face *synthetic_face,
    prc_content_compressed_ana_face *ana_face,
    prc_nano_brep_compressed_data *compressed_data, prc_exact_geom_wire_data *wire_data)
{
    int code;
    uint32_t j;
    uint32_t num_loops = ana_face->trim_loop_count;

    synthetic_face->loops = (prc_ptr_topology *)prc_calloc(ctx, ana_face->trim_loop_count, sizeof(prc_ptr_topology));
    if (synthetic_face->loops == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Failed to allocate memory for synthetic_face.loops\n");
        return PRC_ERROR_INTERNAL;
    }

    if (wire_data == NULL)
    {
        for (j = 0; j < num_loops; j++)
        {
            code = prc_convert_compressed_loop_to_std_loop(ctx, &ana_face->trim_loop[j],
                &synthetic_face->loops[j], compressed_data, NULL);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed to convert ana loop to std loop in prc_convert_compressed_loop_to_std_loop\n");
                return code;
            }
        }
    }
    else
    {
        for (j = 0; j < num_loops; j++)
        {
            code = prc_convert_compressed_loop_to_std_loop(ctx, &ana_face->trim_loop[j],
                &synthetic_face->loops[j], compressed_data, &wire_data[j]);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed to convert ana loop to std loop in prc_convert_compressed_loop_to_std_loop\n");
                return code;
            }
        }
    }
    return 0;
}

/* Stored control-net numbers (the corner-to-neighbour steps and the interior
 * offsets) are integers in units of PRC_NURBS_NET_UNIT_FACTOR x NURBS_tolerance,
 * where NURBS_tolerance = brep_data_compressed_tolerance / 5.  The factor is
 * measured, not stated by the text (07-base-entities.adoc names the tolerance
 * only): it keeps the radius/weight ratio of a rational circle constant across
 * every row of a real file's net, and it matches the corner-assignment test on
 * the IsoNURBS faces of prc-db. */
#define PRC_NURBS_NET_UNIT_FACTOR 100.0

/* Decompress the compressed NURBs control points.  Rational points are
 * returned weighted (x*w, y*w, z*w, w), the form the evaluator expects. */
int
prc_decompress_control_points(prc_context *ctx, uint32_t num_ctrl_u,
    uint32_t num_ctrl_v, prc_compressed_control_points *comp_cp,
    uint8_t is_rational, prc_compressed_weights *comp_weights,
    double nurbs_tolerance, prc_control_points_nurbs_surf *output_p)
{
    uint32_t i, j;
    const double net_unit = PRC_NURBS_NET_UNIT_FACTOR * nurbs_tolerance;

    /* Step 1: Initialize baseline starting pointer corner cell matrix index */
    output_p[0].x = comp_cp->p00.x;
    output_p[0].y = comp_cp->p00.y;
    output_p[0].z = comp_cp->p00.z;

    /* Step 2: Accumulate the first V row data points (i = 0, j > 0) */
    for (j = 1; j < num_ctrl_v; j++)
    {
        output_p[j].x = output_p[j - 1].x + comp_cp->ccpt_in_v[j - 1].x * net_unit;
        output_p[j].y = output_p[j - 1].y + comp_cp->ccpt_in_v[j - 1].y * net_unit;
        output_p[j].z = output_p[j - 1].z + comp_cp->ccpt_in_v[j - 1].z * net_unit;
    }

    /* Step 3: Accumulate the first U column data points (i > 0, j = 0) */
    for (i = 1; i < num_ctrl_u; i++)
    {
        uint32_t curr_idx = i * num_ctrl_v;
        uint32_t prev_idx = (i - 1) * num_ctrl_v;
        output_p[curr_idx].x = output_p[prev_idx].x + comp_cp->ccpt_in_u[i - 1].x * net_unit;
        output_p[curr_idx].y = output_p[prev_idx].y + comp_cp->ccpt_in_u[i - 1].y * net_unit;
        output_p[curr_idx].z = output_p[prev_idx].z + comp_cp->ccpt_in_u[i - 1].z * net_unit;
    }

    /* Step 4: Core Matrix Loop - Evaluate types on localized tangent surfaces */
    uint32_t interior_idx = 0;
    for (i = 1; i < num_ctrl_u; i++)
    {
        for (j = 1; j < num_ctrl_v; j++)
        {
            uint32_t idx_ij = i * num_ctrl_v + j;
            uint32_t idx_im1j = (i - 1) * num_ctrl_v + j;
            uint32_t idx_ijm1 = i * num_ctrl_v + (j - 1);
            uint32_t idx_prev = (i - 1) * num_ctrl_v + (j - 1);

            /* Local coordinate calculation vectors mapping */
            prc_vec3 V, U, N, PlaneOrigin;
            V.x = output_p[idx_im1j].x - output_p[idx_prev].x;
            V.y = output_p[idx_im1j].y - output_p[idx_prev].y;
            V.z = output_p[idx_im1j].z - output_p[idx_prev].z;

            U.x = output_p[idx_ijm1].x - output_p[idx_prev].x;
            U.y = output_p[idx_ijm1].y - output_p[idx_prev].y;
            U.z = output_p[idx_ijm1].z - output_p[idx_prev].z;

            PlaneOrigin.x = output_p[idx_prev].x + V.x + U.x;
            PlaneOrigin.y = output_p[idx_prev].y + V.y + U.y;
            PlaneOrigin.z = output_p[idx_prev].z + V.z + U.z;

            prc_vec_cross(U, V, &N);

            double len_u = prc_vec_length_sqrt(U);
            double len_v = prc_vec_length_sqrt(V);
            double len_n = prc_vec_length_sqrt(N);

            prc_interior_compressed_control_points *cp_int = &comp_cp->ccpt_interior[interior_idx++];
            uint32_t type = cp_int->type;

            /* If one of U, V or N is too short to give a local frame (a collapsed
               edge of the net, as in a Bezier patch with a degenerate side), the
               frame cannot be built: dividing by that length gave NaN control
               points. The stored values (none for type 0, else the three of
               type 3) are then plain x, y, z. */
            if (len_u < 1e-12 || len_v < 1e-12 || len_n < 1e-12)
            {
                output_p[idx_ij].x = PlaneOrigin.x;
                output_p[idx_ij].y = PlaneOrigin.y;
                output_p[idx_ij].z = PlaneOrigin.z;
                if (type != 0)
                {
                    output_p[idx_ij].x += (double)cp_int->Pijx * net_unit;
                    output_p[idx_ij].y += (double)cp_int->Pijy * net_unit;
                    output_p[idx_ij].z += (double)cp_int->Pijz * net_unit;
                }
                continue;
            }

            if (type == 0)
            {
                /* Type 0: Explicit node point matches baseline plane prediction directly */
                output_p[idx_ij].x = PlaneOrigin.x;
                output_p[idx_ij].y = PlaneOrigin.y;
                output_p[idx_ij].z = PlaneOrigin.z;
            }
            else if (type == 3)
            {
                /* Type 3: x, y, z in the world axes, added to the plane
                 * prediction.  Types 1 and 2 are in the local frame below, but
                 * the type-3 values of real files (mower_carb, teapot of
                 * prc-db) are world-axis offsets; this is also why a
                 * degenerate frame, which has no local axes, always uses it. */
                output_p[idx_ij].x = PlaneOrigin.x + (double)cp_int->Pijx * net_unit;
                output_p[idx_ij].y = PlaneOrigin.y + (double)cp_int->Pijy * net_unit;
                output_p[idx_ij].z = PlaneOrigin.z + (double)cp_int->Pijz * net_unit;
            }
            else
            {
                /* Types 1 and 2: offsets in the local frame (x along U,
                 * y along N x U, z along N) */
                prc_vec3 unit_u = { U.x / len_u, U.y / len_u, U.z / len_u };
                prc_vec3 unit_n = { N.x / len_n, N.y / len_n, N.z / len_n };
                prc_vec3 cross_nu;
                prc_vec_cross(unit_n, unit_u, &cross_nu);

                double local_x = 0.0, local_y = 0.0, local_z = 0.0;

                if (type == 1)
                {
                    /* Type 1: Planar deviation matches plane, unpack only vertical Z vector */
                    local_z = (double)cp_int->Pijz * net_unit;
                }
                else if (type == 2)
                {
                    /* Type 2: Unpack explicit localized X and Y shifts */
                    local_x = (double)cp_int->Pijx * net_unit;
                    local_y = (double)cp_int->Pijy * net_unit;
                }

                /* Project local coordinate coordinates back into world 3D space configuration mapping */
                output_p[idx_ij].x = PlaneOrigin.x + (local_x * unit_u.x) + (local_y * cross_nu.x) + (local_z * unit_n.x);
                output_p[idx_ij].y = PlaneOrigin.y + (local_x * unit_u.y) + (local_y * cross_nu.y) + (local_z * unit_n.y);
                output_p[idx_ij].z = PlaneOrigin.z + (local_x * unit_u.z) + (local_y * cross_nu.z) + (local_z * unit_n.z);
            }
        }
    }

    /* Step 5: Unpack Rational Weights Sequence Configuration Matrix */
    uint32_t total_points = num_ctrl_u * num_ctrl_v;
    for (i = 0; i < total_points; i++)
    {
        if (is_rational && comp_weights) {
            /* Decode using uncompressed array or unpack with weight variable metrics tolerances */
            if (comp_weights->number_bit_weight > 30 && comp_weights->weights != NULL)
            {
                output_p[i].w = comp_weights->weights[i];
            }
            else if (comp_weights->number_bit_weight <= 30 && comp_weights->compressed_weights != NULL)
            {
                output_p[i].w = comp_weights->compressed_weights[i];
            }
            else
            {
                /* No weights stored (0 bits per weight): all of them are 1, as for a non-rational NURBS */
                output_p[i].w = 1.0;
            }
        }
        else
        {
            output_p[i].w = 1.0; /* Non-rational implicit fallback state boundary */
        }
    }

    /* Step 6: the stored points are unweighted; the evaluator divides by
     * sum(basis * w) and so needs weighted points. */
    if (is_rational && comp_weights)
    {
        for (i = 0; i < total_points; i++)
        {
            output_p[i].x *= output_p[i].w;
            output_p[i].y *= output_p[i].w;
            output_p[i].z *= output_p[i].w;
        }
    }
    return 0;
}


/* Decompress NURBS knot vectors */
static int
prc_decompress_knot_vector(prc_context *ctx, uint32_t degree, uint32_t num_control_points,
    uint32_t number_stored_knots, prc_compressed_multiplicities *mult_array,
    prc_compressed_knot_vector *comp_knot_vector, double *output_knot_vector)
{
    uint32_t total_knots = degree + num_control_points + 1;
    uint32_t i, j;

    if (comp_knot_vector->is_uniform)
    {
        /* Uniform: the distinct knots are equally spaced from 0.0 to 1.0, and each
           is repeated by its stored multiplicity (4 3 4 on 7 control points of
           degree 3 gives 0 0 0 0 .5 .5 .5 1 1 1 1, the knots of a circle in
           two cubic arcs; ignoring the multiplicities gave a uniform B-spline
           with the same control points, which is not a circle). */
        uint32_t knot_pos = 0;

        if (number_stored_knots < 2)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Invalid number of stored knots in decompression\n");
            return PRC_ERROR_PARSE;
        }
        for (i = 0; i < number_stored_knots; i++)
        {
            double value = (double)i / (double)(number_stored_knots - 1);

            for (j = 0; j < mult_array[i].multiplicity && knot_pos < total_knots; j++)
            {
                output_knot_vector[knot_pos++] = value;
            }
        }
        while (knot_pos < total_knots)
        {
            output_knot_vector[knot_pos++] = 1.0;
        }
        return 0;
    }

    /* Non-Uniform / Pseudo-Uniform Knot Vector Reconstruction */
    uint32_t knot_idx = 0;

    if (number_stored_knots < 2)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Invalid number of stored knots in decompression\n");
        return PRC_ERROR_PARSE;
    }

    /* This needs to be reviewed. We are running into this in some files */
    if (comp_knot_vector->knots.is_pseudo_uniform)
    {
        /* Intermediate pseudo-uniform knot reconstruction:
           prc_parse_compressed_knots read the 2 extremity step values into
           compressed_knots[0] and compressed_knots[1]. Place K[0] = 0.0,
           K[N-1] = 1.0, K[1] = delta_start, K[N-2] = 1.0 - delta_end, and
           distribute any remaining interior distinct knots uniformly between
           K[1] and K[N-2] (falling back to uniform [0, 1] spacing if the
           stored extremity values do not form an increasing sub-interval). */
        double k_first_int = comp_knot_vector->knots.compressed_knots[0].knot;
        double k_last_int = 1.0 - comp_knot_vector->knots.compressed_knots[1].knot;
        uint8_t valid_bounds = (number_stored_knots >= 3 &&
            k_first_int > 0.0 && k_last_int < 1.0 &&
            k_first_int <= k_last_int + 1e-12);

        if (number_stored_knots == 3 && comp_knot_vector->knots.compressed_knots[0].knot > 0.0 &&
            comp_knot_vector->knots.compressed_knots[0].knot < 1.0)
        {
            k_first_int = comp_knot_vector->knots.compressed_knots[0].knot;
            k_last_int = k_first_int;
            valid_bounds = 1;
        }

        for (i = 0; i < number_stored_knots; i++)
        {
            double val;
            if (i == 0)
            {
                val = 0.0;
            }
            else if (i == number_stored_knots - 1)
            {
                val = 1.0;
            }
            else if (!valid_bounds)
            {
                /* Fallback: uniform spacing across [0.0, 1.0] */
                val = (double)i / (double)(number_stored_knots - 1);
            }
            else if (number_stored_knots == 3)
            {
                val = k_first_int;
            }
            else
            {
                /* i in [1 .. number_stored_knots - 2] */
                double t = (double)(i - 1) / (double)(number_stored_knots - 3);
                val = k_first_int + t * (k_last_int - k_first_int);
            }

            uint32_t multiplicity = mult_array[i].multiplicity;
            for (j = 0; j < multiplicity; j++)
            {
                if (knot_idx < total_knots)
                {
                    output_knot_vector[knot_idx++] = val;
                }
            }
        }

        while (knot_idx < total_knots)
        {
            output_knot_vector[knot_idx++] = 1.0;
        }
        return 0;
    }

    double current_knot_value = 0.0;

    /* General Non-Uniform Form Loop */
    for (i = 0; i < number_stored_knots; i++)
    {
        /* 1. Determine the knot's value */
        if (i == 0)
        {
            /* First knot is implicitly 0.0 */
            current_knot_value = 0.0;
        }
        else if (i == number_stored_knots - 1)
        {
            /* Last knot is implicitly 1.0 */
            current_knot_value = 1.0;
        }
        else
        {
            /* Interior knots accumulate the increments stored in the array.
               Index shifted by -1 because array only holds the (number_stored_knots - 2) interior elements */
            double compressed_delta = comp_knot_vector->knots.compressed_knots[i - 1].knot;
            current_knot_value += compressed_delta;
        }

        /* 2. Retrieve the multiplicity directly */
        uint32_t multiplicity = mult_array[i].multiplicity;

        /* 3. Write the value 'multiplicity' times to the output vector */
        for (j = 0; j < multiplicity; j++)
        {
            if (knot_idx < total_knots)
            {
                output_knot_vector[knot_idx++] = current_knot_value;
            }
            else
            {
                break;
            }
        }
    }

    /* Safety fallback padding if the total count wasn't met */
    while (knot_idx < total_knots)
    {
        output_knot_vector[knot_idx++] = 1.0;
    }

    return 0;
}

static int
prc_create_nurbs_from_compressed_nurbs(prc_context *ctx,
    prc_compressed_nurbs *compressed_nurbs, prc_surf_nurbs *nurbs, double tolerance)
{
    int code = 0;
    uint32_t i;

    /* Get all the data from the compressed nurbs */
    uint32_t degree_in_u = compressed_nurbs->degree_in_u;
    uint32_t degree_in_v = compressed_nurbs->degree_in_v;
    uint32_t number_stored_knots_in_u = compressed_nurbs->number_stored_knots_in_u;
    uint32_t number_stored_knots_in_v = compressed_nurbs->number_stored_knots_in_v;
    uint8_t is_closed_in_u = compressed_nurbs->is_closed_in_u;
    uint8_t is_closed_in_v = compressed_nurbs->is_closed_in_v;
    uint8_t is_rational = compressed_nurbs->is_rational;
    prc_compressed_multiplicities *mult_v = compressed_nurbs->mult_v;
    prc_compressed_multiplicities *mult_u = compressed_nurbs->mult_u;
    prc_compressed_control_points comp_control_points = compressed_nurbs->compressed_control_points;
    prc_compressed_knot_vector comp_knot_vector_u = compressed_nurbs->knot_vector_u;
    prc_compressed_knot_vector comp_knot_vector_v = compressed_nurbs->knot_vector_v;
    prc_compressed_weights comp_weights = compressed_nurbs->compressed_weights;

    /* Make sure all the control points, knot vectors, multiplicities, and weights are uncompressed */
    nurbs->tag = PRC_TYPE_SURF_NURBS;
    nurbs->is_rational = is_rational;
    nurbs->surface_form = KEPRCBsplineSurfaceFormUnspecified;
    nurbs->closed_in_u = is_closed_in_u;
    nurbs->closed_in_v = is_closed_in_v;

    /* COMPUTE THESE FROM THE COMPRESSED NURBS DATA */
    nurbs->du = degree_in_u; /* Restricted to range 1 <= degree <= 25 */
    nurbs->dv = degree_in_v; /* Restricted to range 1 <= degree <= 25 */

    /* 1. Calculate explicit total knot vector counts by summing the multiplicity arrays */
    uint32_t total_knots_u = 0;
    for (i = 0; i < number_stored_knots_in_u; i++)
    {
        total_knots_u += mult_u[i].multiplicity;
    }

    uint32_t total_knots_v = 0;
    for (i = 0; i < number_stored_knots_in_v; i++)
    {
        total_knots_v += mult_v[i].multiplicity;
    }

    /* Safety validation check for underflow or sizing anomalies. A degree d needs more control points than d,
       so at least 2d + 2 knots: with fewer the evaluators read the knot vector and the points out of range. */
    if ((uint64_t)total_knots_u < 2 * (uint64_t)degree_in_u + 2 || (uint64_t)total_knots_v < 2 * (uint64_t)degree_in_v + 2)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Invalid accumulated knot count vs surface degree configuration.\n");
        return PRC_ERROR_PARSE;
    }

    nurbs->highest_index_of_knots_u = total_knots_u - 1;
    nurbs->highest_index_of_knots_v = total_knots_v - 1;

    /* 2. Solve for control point counts using the standard NURBS structural constraint equation */
    uint32_t num_ctrl_u = total_knots_u - degree_in_u - 1;
    uint32_t num_ctrl_v = total_knots_v - degree_in_v - 1;

    nurbs->highest_index_of_control_points_u = num_ctrl_u - 1;
    nurbs->highest_index_of_control_points_v = num_ctrl_v - 1;

    /* 3. Allocate Uncompressed NURBS Arrays */
    nurbs->p = (prc_control_points_nurbs_surf *)prc_calloc(ctx, num_ctrl_u * num_ctrl_v, sizeof(prc_control_points_nurbs_surf));
    nurbs->knot_vector_u = (double *)prc_calloc(ctx, total_knots_u, sizeof(double));
    nurbs->knot_vector_v = (double *)prc_calloc(ctx, total_knots_v, sizeof(double));
    nurbs->knot_type = KEPRCKnotTypeUnspecified;

    if (!nurbs->p || !nurbs->knot_vector_u || !nurbs->knot_vector_v)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Memory allocation failed for uncompressed NURBS arrays.\n");
        /* The arrays are released at the label, which returns code: it is still the 0 of the steps before, and
           the failure was reported as a success. */
        code = PRC_ERROR_MEMORY;
        goto free_nurbs_error;
    }

    /* 4. Decompress U and V Knot Vectors */
    code = prc_decompress_knot_vector(ctx, degree_in_u, num_ctrl_u,
        number_stored_knots_in_u, mult_u, &comp_knot_vector_u, nurbs->knot_vector_u);
    if (code < 0)
    {
        prc_error(ctx, code, "Error in prc_decompress_knot_vector.\n");
        goto free_nurbs_error;
    }

    code = prc_decompress_knot_vector(ctx, degree_in_v, num_ctrl_v,
        number_stored_knots_in_v, mult_v, &comp_knot_vector_v, nurbs->knot_vector_v);
    if (code < 0)
    {
        prc_error(ctx, code, "Error in prc_decompress_knot_vector.\n");
        goto free_nurbs_error;
    }

    /* 5. Decompress Control Points Matrix & Optional Weights */
    code = prc_decompress_control_points(ctx, num_ctrl_u, num_ctrl_v,
        &comp_control_points, is_rational, &comp_weights, tolerance, nurbs->p);
    if (code < 0)
    {
        prc_error(ctx, code, "Error in prc_decompress_control_points.\n");
        goto free_nurbs_error;
    }

    return 0;

free_nurbs_error:
    if (nurbs->p != NULL)
    {
        prc_free(ctx, nurbs->p);
        nurbs->p = NULL;
    }
    if (nurbs->knot_vector_u != NULL)
    {
        prc_free(ctx, nurbs->knot_vector_u);
        nurbs->knot_vector_u = NULL;
    }
    if (nurbs->knot_vector_v != NULL)
    {
        prc_free(ctx, nurbs->knot_vector_v);
        nurbs->knot_vector_v = NULL;
    }
    return code;
}

/* We can use this method in every case even when we are dealing with
   the curve that moves along the minor radius of the torus. For spheres,
   cylinders, cones the circles will be co-planar and this allows us
   to compute curve3 from curve1 and curve4 from curve2. For the minor
   torus circle we need information about the major axis, hence we have
   the struct is_torus_minor_axis which either saves or uses torus_major_center
   and torus_major_normal */
static int
prc_create_deduced_curve(prc_context *ctx, prc_compressed_curve *src_curve,
    uint8_t src_reversed, prc_iso_torus_circle *torus_data,
    prc_compressed_curve *des_curve, prc_vec3 des_start,
    prc_vec3 des_end, uint32_t curve_index,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;

    /* Set des_curve to same type as src_curve */
    des_curve->curve_type = src_curve->curve_type;

    /* Now special handling for each type */
    switch (des_curve->curve_type)
    {
    case PRC_HCG_Line:
        /* Line is easy.  We just add the points */
        des_curve->hcg_line.type = PRC_HCG_Line;
        des_curve->hcg_line.start_end_data.is_vertex = 0;
        des_curve->hcg_line.start_end_data.start_point.point = des_start;
        des_curve->hcg_line.start_end_data.end_point.point = des_end;
        break;

    case PRC_HCG_Circle:
    {
        prc_hcg_circle_information info;
        code = prc_get_hcg_circle_data(ctx, &src_curve->hcg_circle, &info, compressed_data);
        if (code < 0)
        {
            return code;
        }

        des_curve->hcg_circle.type = PRC_HCG_Circle;
        des_curve->hcg_circle.is_particular_circle = src_curve->hcg_circle.is_particular_circle;

        /* Special handling ONLY when the source circle is a collapsed zero-length arc */
        double src_chord_len = prc_vec_dist_between_two_points(info.start_point, info.end_point);
        if (src_chord_len < VERTEX_COINCIDENCE_TOLERANCE && !info.is_full_circle)
        {
            prc_vec3 chord, chord_mid, src_rad_vec = { 0 };
            prc_vec_sub(des_end, des_start, &chord);
            prc_vec_avg(des_start, des_end, &chord_mid);

            double src_radius = 0.0;
            if (info.has_center)
            {
                prc_vec_sub(info.start_point, info.center, &src_rad_vec);
                src_radius = prc_vec_length_sqrt(src_rad_vec);
            }

            prc_vec3 des_normal = { 0 };
            if (info.has_normal)
            {
                des_normal = info.normal;
            }
            else if (info.has_center && src_radius > VERTEX_COINCIDENCE_TOLERANCE)
            {
                prc_vec_cross(src_rad_vec, chord, &des_normal);
            }

            if (prc_vec_normalize_sqrt(&des_normal) < 0)
            {
                des_curve->curve_type = PRC_HCG_Line;
                des_curve->hcg_line.type = PRC_HCG_Line;
                des_curve->hcg_line.start_end_data.is_vertex = 0;
                des_curve->hcg_line.start_end_data.start_point.point = des_start;
                des_curve->hcg_line.start_end_data.end_point.point = des_end;
                break;
            }

            prc_vec3 des_center = des_start;
            double radius = prc_vec_length_sqrt(chord) / 2.0;
            if (info.has_center)
            {
                prc_vec3 v_to_start;
                prc_vec_sub(des_start, info.center, &v_to_start);
                double t = prc_vec_dot_product(v_to_start, des_normal);
                prc_vec3 axis_offset = des_normal;
                prc_vec_scale(t, &axis_offset);
                prc_vec_add(info.center, axis_offset, &des_center);

                prc_vec3 new_rad_vec;
                prc_vec_sub(des_start, des_center, &new_rad_vec);
                radius = prc_vec_length_sqrt(new_rad_vec);
            }

            if (src_curve->hcg_circle.is_particular_circle)
            {
                prc_particular_circle *p_circle_des = &des_curve->hcg_circle.particular_circle;
                p_circle_des->full_circle = 0;
                p_circle_des->start_end_data.is_vertex = 0;
                p_circle_des->start_end_data.start_point.point = des_start;
                p_circle_des->start_end_data.end_point.point = des_end;

                prc_vec3 mid_arc_offset;
                prc_vec_sub(chord_mid, des_center, &mid_arc_offset);
                if (prc_vec_normalize_sqrt(&mid_arc_offset) < 0)
                {
                    prc_vec_cross(chord, des_normal, &mid_arc_offset);
                    if (prc_vec_normalize_sqrt(&mid_arc_offset) < 0)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE, "Degenerate vectors in prc_create_deduced_curve\n");
                        return PRC_ERROR_PARSE;
                    }
                }
                prc_vec_scale(radius, &mid_arc_offset);
                prc_vec_add(des_center, mid_arc_offset, &p_circle_des->middle_of_arc.point);
            }
            else
            {
                prc_general_circle *g_circle_des = &des_curve->hcg_circle.general_circle;
                g_circle_des->start_end_data.is_vertex = 0;
                g_circle_des->start_end_data.start_point.point = des_start;
                g_circle_des->start_end_data.end_point.point = des_end;
                g_circle_des->center.point = des_center;
                g_circle_des->circle_angle = 0;
            }

            if (torus_data->type == PRC_MAJOR_ISO_TORUS_CIRCLE)
            {
                torus_data->normal = des_normal;
                torus_data->center = des_center;
            }
            break;
        }

        /* Calculate source circle radius */
        prc_vec3 src_rad_vec;
        prc_vec_sub(info.start_point, info.center, &src_rad_vec);
        double radius = prc_vec_length_sqrt(src_rad_vec);

        /* Establish the Base Normal Vector */
        prc_vec3 des_normal;

        if (torus_data->type == PRC_MINOR_ISO_TORUS_CIRCLE)
        {
            /* [TORUS MINOR AXIS ONLY]: Normal rotates around the donut */
            prc_vec3 radial_vec;
            prc_vec_sub(des_start, torus_data->center, &radial_vec);
            prc_vec_cross(torus_data->normal, radial_vec, &des_normal);
        }
        else
        {
            /* For Cylinders, Cones, Spheres, and Torus Major rings.
               The normal plane is parallel to the source curve plane. */
            if (info.has_normal)
            {
                des_normal = info.normal;
            }
            else
            {
                prc_vec3 v1, v2;
                prc_vec_sub(info.start_point, info.center, &v1);
                prc_vec_sub(info.end_point, info.center, &v2);
                prc_vec_cross(v1, v2, &des_normal);
            }
        }
        code = prc_vec_normalize_sqrt(&des_normal);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Zero vector for normal\n");
            /* Do we need to throw an error here? */
        }

        /* Save original raw normal direction for geometric reference */
        prc_vec3 raw_normal = des_normal;

        if (!src_reversed)
        {
            prc_vec_negate(&des_normal);
        }

        /* Compute fundamental chord geometry first to check tracking bounds */
        prc_vec3 chord, chord_mid;
        prc_vec_sub(des_end, des_start, &chord);
        prc_vec_avg(des_start, des_end, &chord_mid);
        double half_chord_len = prc_vec_length_sqrt(chord) / 2.0;

        prc_vec3 des_center;
        int use_negative_offset = 0;

        /* Determine if this is a Coaxial Varying-Radius surface (Cone, Sphere Latitudes, Torus Major) */
        int is_coaxial_varying = 0;
        if (torus_data->type == PRC_MAJOR_ISO_TORUS_CIRCLE)
        {
            is_coaxial_varying = 1;
        }
        else if (torus_data->type != PRC_MINOR_ISO_TORUS_CIRCLE)
        {
            /* Check 1: Is the new chord too wide to fit the old radius? (Expanding Cone/Sphere) */
            if (radius <= half_chord_len)
            {
                is_coaxial_varying = 1;
            }
            else
            {
                /* Check 2: Has the plane shifted along the axis normal? (Shrinking Cone/Sphere)
                   If the vector from the old center to the new chord midpoint points along
                   the normal axis, the circles are parallel but non-coplanar. */
                prc_vec3 center_to_mid;
                prc_vec_sub(chord_mid, info.center, &center_to_mid);
                double axial_shift = fabs(prc_vec_dot_product(center_to_mid, raw_normal));

                /* If the shift along the axis is non-trivial, it's a cone or sphere latitude */
                if (axial_shift > 1e-5)
                {
                    is_coaxial_varying = 1;
                }
            }
        }

        if (is_coaxial_varying)
        {
            /* --- IAN'S AXIAL PROJECTION RULE ---
               Find the foot of the perpendicular from des_start onto the source axis line.
               The axis line passes through info.center along the direction of raw_normal. */
            prc_vec3 v_to_start;
            prc_vec_sub(des_start, info.center, &v_to_start);
            double t = prc_vec_dot_product(v_to_start, raw_normal);

            prc_vec3 axis_offset = raw_normal;
            prc_vec_scale(t, &axis_offset);
            prc_vec_add(info.center, axis_offset, &des_center);

            /* Recalculate true radius for this height/level */
            prc_vec3 new_rad_vec;
            prc_vec_sub(des_start, des_center, &new_rad_vec);
            radius = prc_vec_length_sqrt(new_rad_vec);
        }
        else
        {
            /* --- STANDARD CHORD BISECTOR RULE --- (Cylinders, Sphere Meridians, Torus Minors) */
            prc_vec3 bisector_dir;
            prc_vec_cross(chord, des_normal, &bisector_dir);
            code = prc_vec_normalize_sqrt(&bisector_dir);
            if (code < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Zero vector for bisector_dir\n");
                /* Do we need to throw an error here? */
            }

            double dist_to_center = 0.0;
            if (radius > half_chord_len)
            {
                dist_to_center = sqrt((radius * radius) - (half_chord_len * half_chord_len));
            }

            prc_vec3 offset_vec = bisector_dir;
            prc_vec_scale(dist_to_center, &offset_vec);

            /* Generate both prospective center points */
            prc_vec3 center_pos, center_neg;
            prc_vec_add(chord_mid, offset_vec, &center_pos);
            prc_vec_sub(chord_mid, offset_vec, &center_neg);

            /* Dot-product loop sign selection logic */
            prc_vec3 src_chord, src_chord_mid, src_to_center;
            prc_vec_sub(info.end_point, info.start_point, &src_chord);
            prc_vec_avg(info.start_point, info.end_point, &src_chord_mid);
            prc_vec_sub(info.center, src_chord_mid, &src_to_center);

            if (prc_vec_dot_product(bisector_dir, src_to_center) < 0.0) {
                use_negative_offset = 1;
            }

            if (use_negative_offset)
            {
                des_center = center_neg;
            }
            else
            {
                des_center = center_pos;
            }
        }

        /* Assign results back to destination structures */
        if (src_curve->hcg_circle.is_particular_circle)
        {
            prc_particular_circle *p_circle_des = &des_curve->hcg_circle.particular_circle;
            prc_particular_circle *p_circle_src = &src_curve->hcg_circle.particular_circle;

            p_circle_des->full_circle = p_circle_src->full_circle;
            p_circle_des->start_end_data.is_vertex = 0;
            p_circle_des->start_end_data.start_point.point = des_start;
            p_circle_des->start_end_data.end_point.point = des_end;
            if (p_circle_des->full_circle)
            {
                p_circle_des->center.point = des_center;
                p_circle_des->normal_plane.point = des_normal;
            }
            else
            {
                /* Compute middle of arc point */
                prc_vec3 mid_arc_offset;

                if (is_coaxial_varying)
                {
                    /* For axial projection, compute mid - arc directly outward from center to chord midpoint */
                    prc_vec_sub(chord_mid, des_center, &mid_arc_offset);
                    code = prc_vec_normalize_sqrt(&mid_arc_offset);
                    if (code < 0 && info.has_middle_of_arc_point && info.has_center)
                    {
                        /* A half circle: its chord passes through the center, so
                           the chord gives no direction. The deduced arc covers the
                           same angles about the axis as the source arc, so take the
                           direction of the source arc's middle point, with its part
                           along the axis removed */
                        prc_vec3 axial = raw_normal;
                        prc_vec_sub(info.middle_of_arc_point, info.center, &mid_arc_offset);
                        prc_vec_scale(prc_vec_dot_product(mid_arc_offset, raw_normal), &axial);
                        prc_vec_sub(mid_arc_offset, axial, &mid_arc_offset);
                        code = prc_vec_normalize_sqrt(&mid_arc_offset);
                    }
                    if (code < 0)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE, "Zero vector for mid_arc_offset\n");
                        /* Do we need to throw an error here? */
                    }
                }
                else
                {
                    mid_arc_offset = raw_normal; /* base reference fallback */
                }

                prc_vec_scale(radius, &mid_arc_offset);
                prc_vec_add(des_center, mid_arc_offset, &p_circle_des->middle_of_arc.point);
            }
        }
        else
        {
            /* General circle case */
            prc_general_circle *g_circle_des = &des_curve->hcg_circle.general_circle;
            prc_general_circle *g_circle_src = &src_curve->hcg_circle.general_circle;
            g_circle_des->start_end_data.is_vertex = 0;
            g_circle_des->start_end_data.start_point.point = des_start;
            g_circle_des->start_end_data.end_point.point = des_end;
            g_circle_des->center.point = des_center;
            g_circle_des->circle_angle = g_circle_src->circle_angle;
        }
        /* Get the major torus axis information so we have it when we do the minor */
        if (torus_data->type == PRC_MAJOR_ISO_TORUS_CIRCLE)
        {
            torus_data->normal = raw_normal;
            torus_data->center = des_center;
        }
        break;
    }
    case  PRC_HCG_BsplineHermiteCurve:
        prc_error(ctx, PRC_ERROR_PARSE, "Unsupported curve type in prc_get_compressed_curve_start_end\n");
        return PRC_ERROR_PARSE;
        break;
    case PRC_HCG_CompositeCurve:
        prc_error(ctx, PRC_ERROR_PARSE, "Unsupported curve type in prc_get_compressed_curve_start_end\n");
        return PRC_ERROR_PARSE;
        break;
    default:
        prc_error(ctx, PRC_ERROR_PARSE, "Unsupported curve type in prc_get_compressed_curve_start_end\n");
        return PRC_ERROR_PARSE;
    }

    /* Now that we have created the deduced curve, we need to update the place holder
       in compressed_data in case this deduced curve is later referenced. It should
       always be that the place holder exists and is of type PRC_HCG_Deduced otherwise
       there is something very wrong. Check this as a sanity check */
    if (curve_index < compressed_data->current_curve_index &&
        compressed_data->curves[curve_index]->curve_type == PRC_HCG_Deduced)
    {
        /* Replace the contents of the one that we have there */
        *compressed_data->curves[curve_index] = *des_curve;
    }
    else
    {
        /* We really should not be in this situation, as two different deduced
           curves are referencing the same index on the same exact geom object.
           But I have seen a file for which this occurs. Make the best of it. I
           have it separated out here to catch as a break point of odd things */
        if (curve_index >= compressed_data->current_curve_index)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Invalid deduced curve index\n");
            return PRC_ERROR_PARSE;
        }
    }
    return 0;
}

/* Helper for ISO surfaces as we contruct the loop */
static uint8_t
prc_compressed_curve_is_ref(prc_context *ctx, prc_ref_or_compressed_curve *ref_or_comp_curve)
{
    if (ref_or_comp_curve->curve_is_not_already_stored ||
        ref_or_comp_curve->is_deduced_curve)
    {
        return 0;
    }
    return 1;
}

/* Helper for ISO surfaces as we contruct the loop. */
static int
prc_get_compressed_curve_start_end(prc_context *ctx, prc_compressed_curve *comp_curve,
    prc_vec3 *start, prc_vec3 *end, prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;

    switch (comp_curve->curve_type)
    {
    case PRC_HCG_Line:
        code = prc_get_start_end_data(ctx, &comp_curve->hcg_line.start_end_data,
            start, end, compressed_data);
        break;
    case PRC_HCG_Circle:
    {
        prc_hcg_circle_information info;
        code = prc_get_hcg_circle_data(ctx, &comp_curve->hcg_circle, &info, compressed_data);
        *start = info.start_point;
        *end = info.end_point;
        break;
    }
    case  PRC_HCG_BsplineHermiteCurve:
        code = prc_get_start_end_data(ctx, &comp_curve->hcg_bspline_hermite_curve.start_end_data,
            start, end, compressed_data);
        break;
    case PRC_HCG_CompositeCurve:
        code = prc_get_start_end_data(ctx, &comp_curve->hcg_composite_curve.start_end_data,
            start, end, compressed_data);
        break;
    case PRC_HCG_SurfaceBoundary:
        if (comp_curve->hcg_surface_boundary.nurbs == NULL)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "A side of an IsoNURBS face was used before the face was tessellated\n");
            return PRC_ERROR_PARSE;
        }
        *start = comp_curve->hcg_surface_boundary.start;
        *end = comp_curve->hcg_surface_boundary.end;
        break;
    default:
        prc_error(ctx, PRC_ERROR_PARSE, "Unsupported curve type in prc_get_compressed_curve_start_end\n");
        return PRC_ERROR_PARSE;
    }

    return code;
}

/* How many of the joints of a closed loop of count curves meet. Curve k is
   walked from its start to its end, or from its end to its start when
   reversed[k] is set; the joint after curve k is between the end of that walk
   and the start of the walk of curve k + 1, and the last joint closes the loop */
static uint32_t
prc_count_closed_joints(const prc_vec3 *start, const prc_vec3 *end,
    const uint8_t *reversed, uint32_t count, double tolerance)
{
    uint32_t k, closed = 0;

    for (k = 0; k < count; k++)
    {
        uint32_t next = (k + 1) % count;
        prc_vec3 walked_to = reversed[k] ? start[k] : end[k];
        prc_vec3 walked_from = reversed[next] ? end[next] : start[next];

        if (prc_vec_dist_between_two_points(walked_to, walked_from) <= tolerance)
            closed++;
    }
    return closed;
}

/* Walk the curves in order, taking each one in whichever direction meets the
   end the loop has reached, and the first one as given by first_reversed. A
   curve with neither end at the point reached is taken as stored. */
static void
prc_walk_loop_meeting_ends(const prc_vec3 *start, const prc_vec3 *end, uint32_t count,
    double tolerance, uint8_t first_reversed, uint8_t *reversed_out)
{
    uint32_t k;
    prc_vec3 reached;

    reversed_out[0] = first_reversed;
    reached = first_reversed ? start[0] : end[0];
    for (k = 1; k < count; k++)
    {
        if (prc_vec_dist_between_two_points(start[k], reached) <= tolerance)
            reversed_out[k] = 0;
        else if (prc_vec_dist_between_two_points(end[k], reached) <= tolerance)
            reversed_out[k] = 1;
        else
            reversed_out[k] = 0;
        reached = reversed_out[k] ? start[k] : end[k];
    }
}

/* Choose which way to walk each curve of a loop of count curves, given the
   direction each would be walked by default (default_reversed, 1 = from its
   end to its start). The default is kept when it closes every joint. Otherwise
   the loop is walked taking each curve in whichever direction meets the end
   the loop has reached, once starting with the first curve as stored and once
   starting with it reversed, and a walk that closes every joint is used in
   place of the default; of the two, the one that differs from the default in
   fewer curves. If no walk closes every joint the default is kept.
   Returns 1 if reversed_out differs from default_reversed. */
int
prc_choose_loop_curve_directions(const prc_vec3 *start, const prc_vec3 *end,
    const uint8_t *default_reversed, uint32_t count, uint8_t *reversed_out)
{
    double lo[3] = { 1e300, 1e300, 1e300 };
    double hi[3] = { -1e300, -1e300, -1e300 };
    double diagonal, tolerance;
    uint32_t k, diff[2];
    uint8_t walk[2][64];
    int use = -1, w;

    memcpy(reversed_out, default_reversed, count);
    if (count < 2 || count > 64)
        return 0;

    for (k = 0; k < count; k++)
    {
        const double *pt[2];
        int e, a;

        pt[0] = &start[k].x;
        pt[1] = &end[k].x;
        for (e = 0; e < 2; e++)
            for (a = 0; a < 3; a++)
            {
                if (pt[e][a] < lo[a]) lo[a] = pt[e][a];
                if (pt[e][a] > hi[a]) hi[a] = pt[e][a];
            }
    }
    diagonal = sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                    (hi[2] - lo[2]) * (hi[2] - lo[2]));
    if (diagonal <= 0.0)
        return 0;
    tolerance = 1e-5 * diagonal;
    /* A small loop can meet a curve whose end was evaluated from a surface
       corner rather than read from the file, and the two differ by the file's
       rounding; do not ask for a closer join than that */
    if (tolerance < 10.0 * VERTEX_COINCIDENCE_TOLERANCE)
        tolerance = 10.0 * VERTEX_COINCIDENCE_TOLERANCE;

    if (prc_count_closed_joints(start, end, default_reversed, count, tolerance) == count)
        return 0;

    for (w = 0; w < 2; w++)
    {
        prc_walk_loop_meeting_ends(start, end, count, tolerance, (uint8_t)w, walk[w]);
        diff[w] = 0;
        for (k = 0; k < count; k++)
            if (walk[w][k] != default_reversed[k])
                diff[w]++;
        if (prc_count_closed_joints(start, end, walk[w], count, tolerance) != count)
            continue;
        if (use < 0 || diff[w] < diff[use])
            use = w;
    }
    if (use < 0)
        return 0;

    memcpy(reversed_out, walk[use], count);
    return 1;
}

/* A curve of an analytic face's loop that the loop names by index was stored
   by the face that shares it. In the files of some writers every such curve
   runs the other way round in this face; in others (Bracket with PMI, the
   Landing Gear and pmi_sample of prc-db) the file has them running either
   way. The coedges are made with the first, which is right for the loops that
   it closes. Where it leaves the loop open and walking each curve in whichever
   direction meets the end the loop has reached closes it, that walk is used. */
static void
prc_orient_ana_loop_coedges(prc_context *ctx, prc_ana_face_trim_loop *ana_loop,
    prc_topo_loop *topo_loop, prc_nano_brep_compressed_data *compressed_data)
{
    uint32_t count = ana_loop->curve_count;
    uint32_t j;
    prc_vec3 start[64], end[64];
    uint8_t default_reversed[64], reversed[64];

    if (count < 2 || count > 64 || topo_loop->number_of_coedges != count)
        return;

    for (j = 0; j < count; j++)
    {
        prc_compressed_curve *curve = NULL;
        prc_topo_coedge *topo_coedge = topo_loop->coedge[j].next_coedge.topo->topo_coedge;

        if (prc_get_compressed_curve(ctx, &ana_loop->trim_curves[j], &curve, compressed_data) < 0 ||
            curve == NULL)
            return;
        /* Other curve types have no end points here: leave the loop as it is */
        if (curve->curve_type != PRC_HCG_Line && curve->curve_type != PRC_HCG_Circle &&
            curve->curve_type != PRC_HCG_BsplineHermiteCurve &&
            curve->curve_type != PRC_HCG_CompositeCurve &&
            curve->curve_type != PRC_HCG_SurfaceBoundary)
            return;
        if (prc_get_compressed_curve_start_end(ctx, curve, &start[j], &end[j], compressed_data) < 0)
            return;
        default_reversed[j] = !topo_coedge->coedge_orientation;
    }

    if (!prc_choose_loop_curve_directions(start, end, default_reversed, count, reversed))
        return;

    for (j = 0; j < count; j++)
        topo_loop->coedge[j].next_coedge.topo->topo_coedge->coedge_orientation = !reversed[j];
}

/* Helper to deduce a single ISO trim curve, handling torus major/minor axis dependencies */
static int
prc_deduce_iso_trim_curve(prc_context *ctx,
    prc_compressed_curve *src_curve, uint8_t src_reversed,
    prc_compressed_curve *ref_torus_major_curve,
    uint8_t is_torus, uint8_t is_torus_major,
    prc_iso_torus_circle *torus_data,
    prc_compressed_curve *dst_curve_storage,
    prc_vec3 des_start, prc_vec3 des_end,
    uint32_t curve_index,
    prc_nano_brep_compressed_data *compressed_data)
{
    if (is_torus)
    {
        if (is_torus_major)
        {
            torus_data->type = PRC_MAJOR_ISO_TORUS_CIRCLE;
        }
        else
        {
            torus_data->type = PRC_MINOR_ISO_TORUS_CIRCLE;

            /* If the major circle was already loaded by reference (rather than
               deduced earlier in this loop), extract its center and normal now. */
            if (ref_torus_major_curve != NULL)
            {
                prc_hcg_circle_information maj_info;
                int code = prc_get_hcg_circle_data(ctx, &ref_torus_major_curve->hcg_circle,
                    &maj_info, compressed_data);
                if (code < 0)
                {
                    return code;
                }

                torus_data->center = maj_info.center;
                if (maj_info.has_normal)
                {
                    torus_data->normal = maj_info.normal;
                }
                else
                {
                    prc_vec3 v1, v2;
                    prc_vec_sub(maj_info.start_point, maj_info.center, &v1);
                    prc_vec_sub(maj_info.end_point, maj_info.center, &v2);
                    prc_vec_cross(v1, v2, &torus_data->normal);
                }
                code = prc_vec_normalize_sqrt(&torus_data->normal);
                if (code < 0)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Zero vector for torus_data->normal\n");
                    /* Do we need to throw an error here? */
                }
            }
        }
    }
    else
    {
        torus_data->type = 0;
    }

    return prc_create_deduced_curve(ctx, src_curve, src_reversed,
        torus_data, dst_curve_storage, des_start, des_end,
        curve_index, compressed_data);
}

/* A curve that bounds a PRC_HCG_IsoNURBS face is stored without its start and
   end points (7.9.21.9.2 "PRC_HCG_Line", Table 234; 7.9.21.9.3.2
   "ParticularCircle", Table 236; 7.9.21.9.3.3 "GeneralCircle", Table 237), and
   the reader returns (0, 0, 0) for both until the IsoNURBS face is tessellated
   and fills them in (prc_fill_iso_nurbs_trim_curve_ends). A face that shares
   such a curve before then cannot be built from it */
static uint8_t
prc_compressed_curve_ends_not_stored(const prc_compressed_curve *comp_curve)
{
    switch (comp_curve->curve_type)
    {
    case PRC_HCG_Line:
        return comp_curve->hcg_line.start_end_data.ends_not_stored;
    case PRC_HCG_Circle:
        if (comp_curve->hcg_circle.is_particular_circle)
            return comp_curve->hcg_circle.particular_circle.compressed_iso_spline;
        return comp_curve->hcg_circle.general_circle.compressed_iso_spline;
    case PRC_HCG_BsplineHermiteCurve:
        return comp_curve->hcg_bspline_hermite_curve.start_end_data.ends_not_stored;
    case PRC_HCG_CompositeCurve:
        return comp_curve->hcg_composite_curve.start_end_data.ends_not_stored;
    default:
        return 0;
    }
}

static uint8_t
prc_is_degenerate_iso_curve(prc_context *ctx, prc_compressed_curve *comp_curve,
    prc_vec3 start_pt, prc_vec3 end_pt,
    prc_nano_brep_compressed_data *compressed_data)
{
    if (prc_vec_dist_between_two_points(start_pt, end_pt) >= VERTEX_COINCIDENCE_TOLERANCE)
        return 0;

    if (comp_curve->curve_type == PRC_HCG_Circle)
    {
        prc_hcg_circle_information info;
        if (prc_get_hcg_circle_data(ctx, &comp_curve->hcg_circle, &info, compressed_data) == 0 &&
            info.is_full_circle)
        {
            return 0; /* Full 360-degree circle has start == end */
        }
    }

    return 1;
}

/* In the case of the ISO surfaces we have 4 curves, two of which are given
   and two that are given by ref or deduced from the first two and a vertex.
   Here we assemble these into a single loop making sure to add any information
   about the direction of the curves as we add them. For example referenced
   curves will always be reversed. We label the curves 0, 1, 2, 3 here. */
static int
prc_construct_loop_from_iso_curves(prc_context *ctx, prc_content_compressed_face *face,
    prc_topo_face *synthetic_face, uint8_t is_torus, uint8_t first_curve_is_torus_major,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code;
    prc_compressed_curve *curve[4] = { 0 };
    uint8_t coedge_orientation[4] = { 0 };
    uint8_t curve_deduced[4] = { 0 };
    prc_compressed_curve curve3_deduced = { 0 };
    prc_compressed_curve curve4_deduced = { 0 };
    prc_vec3 start_curve0, end_curve0, start_curve1, end_curve1;
    prc_vec3 start_curve2, end_curve2, start_curve3, end_curve3;
    prc_vec3 common_vertex;
    uint8_t reverse_curve0 = 0;
    uint8_t reverse_curve1 = 0;
    prc_iso_torus_circle torus_data = { 0 };

    uint8_t deduce_curve3 = face->iso_face.third_trim_curve_is_not_yet_saved;
    uint8_t deduce_curve4 = face->iso_face.fourth_trim_curve_is_not_yet_saved;
    uint8_t is_degenerate_face = 0;

    /* 1. Load the first two curves (always explicitly provided or referenced) */
    code = prc_get_compressed_curve(ctx, &face->iso_face.first_trim_curve,
        &curve[0], compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get first trim curve by id in prc_construct_loop_from_iso_curves\n");
        return code;
    }
    reverse_curve0 = prc_compressed_curve_is_ref(ctx, &face->iso_face.first_trim_curve);
    code = prc_get_compressed_curve_start_end(ctx, curve[0], &start_curve0,
                                              &end_curve0, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get start and end points of first trim curve in prc_construct_loop_from_iso_curves\n");
        return code;
    }

    code = prc_get_compressed_curve(ctx, &face->iso_face.second_trim_curve,
                                    &curve[1], compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get second trim curve by id in prc_construct_loop_from_iso_curves\n");
        return code;
    }
    reverse_curve1 = prc_compressed_curve_is_ref(ctx, &face->iso_face.second_trim_curve);
    code = prc_get_compressed_curve_start_end(ctx, curve[1], &start_curve1,
                                              &end_curve1, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get start and end points of second trim curve in prc_construct_loop_from_iso_curves\n");
        return code;
    }

    if (prc_is_degenerate_iso_curve(ctx, curve[0], start_curve0, end_curve0, compressed_data) ||
        prc_is_degenerate_iso_curve(ctx, curve[1], start_curve1, end_curve1, compressed_data))
    {
        /* Ends that the file left out read as (0, 0, 0) and so look like a
           curve of zero length. Skipping the face would leave its deduced
           curves unset for the faces that use them later */
        if (prc_compressed_curve_ends_not_stored(curve[0]) ||
            prc_compressed_curve_ends_not_stored(curve[1]))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "IsoNURBS trim curve used before its IsoNURBS face gave it ends\n");
            return PRC_ERROR_PARSE;
        }
        /* The face has no area and is not drawn, but it still owns the placeholders of
           its third and fourth curves, and a face later in the file may reference one of
           them. Go on to deduce them, and signal the skip after that */
        is_degenerate_face = 1;
    }

    /* A referenced curve normally runs against its stored direction, but one
       whose ends were filled in from an IsoNURBS face can come the other way
       round. Curve 1 must start where curve 0 ends: when the usual directions
       do not meet there and flipping one curve makes them meet, flip it */
    {
        prc_vec3 s0 = reverse_curve0 ? end_curve0 : start_curve0;
        prc_vec3 e0 = reverse_curve0 ? start_curve0 : end_curve0;
        prc_vec3 s1 = reverse_curve1 ? end_curve1 : start_curve1;
        prc_vec3 e1 = reverse_curve1 ? start_curve1 : end_curve1;

        if (prc_vec_dist_between_two_points(e0, s1) > LOOP_DEGENERACY_TEST)
        {
            if (prc_vec_dist_between_two_points(e0, e1) <= LOOP_DEGENERACY_TEST)
                reverse_curve1 = !reverse_curve1;
            else if (prc_vec_dist_between_two_points(s0, s1) <= LOOP_DEGENERACY_TEST)
                reverse_curve0 = !reverse_curve0;
            else if (prc_vec_dist_between_two_points(s0, e1) <= LOOP_DEGENERACY_TEST)
            {
                reverse_curve0 = !reverse_curve0;
                reverse_curve1 = !reverse_curve1;
            }
        }
    }

    /* 2. Load any referenced curves among 3 & 4, and resolve common_vertex */
    if (!deduce_curve3)
    {
        code = prc_get_compressed_curve(ctx, &face->iso_face.third_trim_curve,
                                        &curve[2], compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get third trim curve in prc_construct_loop_from_iso_curves\n");
            return code;
        }
        if (!prc_compressed_curve_is_ref(ctx, &face->iso_face.third_trim_curve))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Third trim curve should be a reference\n");
            return PRC_ERROR_PARSE;
        }
        coedge_orientation[2] = 0; /* Reversed since it comes from another face */
    }

    if (!deduce_curve4)
    {
        code = prc_get_compressed_curve(ctx, &face->iso_face.fourth_trim_curve,
                                        &curve[3], compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get fourth trim curve in prc_construct_loop_from_iso_curves\n");
            return code;
        }
        if (!prc_compressed_curve_is_ref(ctx, &face->iso_face.fourth_trim_curve))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Fourth trim curve should be a reference\n");
            return PRC_ERROR_PARSE;
        }
        coedge_orientation[3] = 0; /* Reversed since it comes from another face */
    }

    prc_vec3 loop_end_of_1 = reverse_curve1 ? start_curve1 : end_curve1;
    prc_vec3 loop_start_of_0 = reverse_curve0 ? end_curve0 : start_curve0;

    if (deduce_curve3 && deduce_curve4)
    {
        code = prc_get_compressed_vertex(ctx, &face->iso_face.common_third_fourth_vertex,
            &common_vertex, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get common vertex in prc_construct_loop_from_iso_curves\n");
            return code;
        }
    }
    else if (!deduce_curve3)
    {
        /* Curve 3 (index 2) is referenced: one of its endpoints connects to loop_end_of_1,
           and the other endpoint is common_vertex. */
        code = prc_get_compressed_curve_start_end(ctx, curve[2], &start_curve2, &end_curve2, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get start and end points of third trim curve in prc_construct_loop_from_iso_curves\n");
            return code;
        }

        double d_start = prc_vec_dist_between_two_points(start_curve2, loop_end_of_1);
        double d_end = prc_vec_dist_between_two_points(end_curve2, loop_end_of_1);
        if (d_start <= d_end)
        {
            /* Curve 3 runs forward: loop_end_of_1 -> common_vertex */
            common_vertex = end_curve2;
            coedge_orientation[2] = 1;
        }
        else
        {
            /* Curve 3 runs reversed: common_vertex -> loop_end_of_1 */
            common_vertex = start_curve2;
            coedge_orientation[2] = 0;
        }

        /* When curve 4 is referenced too, it runs from common_vertex to the
           start of curve 1: take the direction that ends there */
        if (!deduce_curve4)
        {
            code = prc_get_compressed_curve_start_end(ctx, curve[3], &start_curve3, &end_curve3, compressed_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed to get start and end points of fourth trim curve in prc_construct_loop_from_iso_curves\n");
                return code;
            }
            coedge_orientation[3] =
                prc_vec_dist_between_two_points(end_curve3, loop_start_of_0) <
                prc_vec_dist_between_two_points(start_curve3, loop_start_of_0) ? 1 : 0;
        }
    }
    else /* !deduce_curve4 */
    {
        /* Curve 4 (index 3) is referenced: one of its endpoints connects to loop_start_of_0,
           and the other endpoint is common_vertex. */
        code = prc_get_compressed_curve_start_end(ctx, curve[3], &start_curve3, &end_curve3, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get start and end points of fourth trim curve in prc_construct_loop_from_iso_curves\n");
            return code;
        }

        double d_start = prc_vec_dist_between_two_points(start_curve3, loop_start_of_0);
        double d_end = prc_vec_dist_between_two_points(end_curve3, loop_start_of_0);
        if (d_end <= d_start)
        {
            /* Curve 4 runs forward: common_vertex -> loop_start_of_0 */
            common_vertex = start_curve3;
            coedge_orientation[3] = 1;
        }
        else
        {
            /* Curve 4 runs reversed: loop_start_of_0 -> common_vertex */
            common_vertex = end_curve3;
            coedge_orientation[3] = 0;
        }
    }

    /* 3. Deduce whichever of curves 3 & 4 were not yet saved */
    if (deduce_curve3 || deduce_curve4)
    {
        /* Curve 3 (index 2) runs from end of Curve 2 (index 1) to common_vertex */
        start_curve2 = reverse_curve1 ? start_curve1 : end_curve1;
        end_curve2 = common_vertex;

        /* Curve 4 (index 3) runs from common_vertex to start of Curve 1 (index 0) */
        start_curve3 = common_vertex;
        end_curve3 = reverse_curve0 ? end_curve0 : start_curve0;

        /* On a torus, if both curves are deduced and curve 4 is the major axis,
           deduce curve 4 first so torus_data gets populated for curve 3. */
        if (deduce_curve3 && deduce_curve4 && is_torus && !first_curve_is_torus_major)
        {
            /* Deduce Curve 4 (Major) first */
            curve[3] = &curve4_deduced;
            code = prc_deduce_iso_trim_curve(ctx, curve[1], reverse_curve1,
                NULL, is_torus, 1, &torus_data, curve[3],
                start_curve3, end_curve3,
                face->iso_face.fourth_trim_curve.index_compressed_curve,
                compressed_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed to create deduced fourth curve in prc_construct_loop_from_iso_curves\n");
                return code;
            }
            coedge_orientation[3] = 1;
            curve_deduced[3] = 1;

            /* Deduce Curve 3 (Minor) using torus_data populated above */
            curve[2] = &curve3_deduced;
            code = prc_deduce_iso_trim_curve(ctx, curve[0], reverse_curve0,
                NULL, is_torus, 0, &torus_data, curve[2],
                start_curve2, end_curve2,
                face->iso_face.third_trim_curve.index_compressed_curve,
                compressed_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed to create deduced third curve in prc_construct_loop_from_iso_curves\n");
                return code;
            }
            coedge_orientation[2] = 1;
            curve_deduced[2] = 1;
        }
        else
        {
            if (deduce_curve3)
            {
                /* If curve 4 is referenced and curve 3 is torus minor, curve[3] is the major circle */
                prc_compressed_curve *ref_major = (!deduce_curve4 && is_torus && !first_curve_is_torus_major)
                    ? curve[3] : NULL;

                curve[2] = &curve3_deduced;
                code = prc_deduce_iso_trim_curve(ctx, curve[0], reverse_curve0,
                    ref_major, is_torus, first_curve_is_torus_major, &torus_data,
                    curve[2], start_curve2, end_curve2,
                    face->iso_face.third_trim_curve.index_compressed_curve,
                    compressed_data);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed to create deduced third curve in prc_construct_loop_from_iso_curves\n");
                    return code;
                }
                coedge_orientation[2] = 1;
                curve_deduced[2] = 1;
            }
            if (deduce_curve4)
            {
                /* If curve 3 is referenced and curve 4 is torus minor, curve[2] is the major circle */
                prc_compressed_curve *ref_major = (!deduce_curve3 && is_torus && first_curve_is_torus_major)
                    ? curve[2] : NULL;
                curve[3] = &curve4_deduced;
                code = prc_deduce_iso_trim_curve(ctx, curve[1], reverse_curve1,
                    ref_major, is_torus, !first_curve_is_torus_major, &torus_data,
                    curve[3], start_curve3, end_curve3,
                    face->iso_face.fourth_trim_curve.index_compressed_curve,
                    compressed_data);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed to create deduced fourth curve in prc_construct_loop_from_iso_curves\n");
                    return code;
                }
                coedge_orientation[3] = 1;
                curve_deduced[3] = 1;
            }
        }
    }

    if (is_degenerate_face)
    {
        return 1; /* Degenerate zero-area ISO face: signal caller to skip */
    }

    /* 4. Assemble the synthetic loop */
    synthetic_face->loops = (prc_ptr_topology *)prc_calloc(ctx, 1, sizeof(prc_ptr_topology));
    if (synthetic_face->loops == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Failed to allocate memory for synthetic_face.loops\n");
        return PRC_ERROR_INTERNAL;
    }
    coedge_orientation[0] = !reverse_curve0;
    coedge_orientation[1] = !reverse_curve1;
    code = prc_convert_iso_curves_to_std_loop(ctx, curve, synthetic_face->loops,
        coedge_orientation, curve_deduced, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to convert iso curves to std loop in prc_construct_loop_from_iso_curves\n");
        return code;
    }
    return 0;
}

static prc_compressed_curve*
prc_get_compressed_curve_from_iso_loop(prc_context *ctx, prc_ptr_topology *loop,
    uint8_t index, uint8_t *is_reversed)
{
    prc_coedge_in_loop *coedge = &loop->topo->topo_loop->coedge[index];
    prc_topo_coedge *topo_coedge = coedge->next_coedge.topo->topo_coedge;
    prc_topo *topo = topo_coedge->ptr_topology.topo;
    *is_reversed = !topo_coedge->coedge_orientation;
    return topo->topo_single_wire_compress->ref_or_compressed_curve.compressed_curve;
}

/* From the iso curve data figure out the planar transform
   so that we can represent the ISO surface with the uncompressed one */
static int
prc_get_plane_data_from_iso_curves(prc_context *ctx, prc_ptr_topology *loop,
    uint8_t positive_z, prc_trans_3d *transform,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;
    prc_compressed_curve *curves[4];
    uint8_t is_reversed[4];
    prc_vec3 pts[4];
    prc_hcg_circle_information circle_info;
    uint8_t have_circle_normal = 0;
    prc_vec3 circle_normal = { 0 };
    prc_vec3 vec_v, plane_normal;

    for (uint8_t i = 0; i < 4; i++)
    {
        prc_vec3 s, e;
        curves[i] = prc_get_compressed_curve_from_iso_loop(ctx, loop, i, &is_reversed[i]);

        if (curves[i]->curve_type == PRC_HCG_Circle)
        {
            code = prc_get_hcg_circle_data(ctx, &curves[i]->hcg_circle, &circle_info, compressed_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_get_hcg_circle_data\n");
                return code;
            }
            s = circle_info.start_point;
            e = circle_info.end_point;

            if (!have_circle_normal && circle_info.has_normal)
            {
                circle_normal = circle_info.normal;
                have_circle_normal = 1;
            }
        }
        else if (curves[i]->curve_type == PRC_HCG_Line)
        {
            code = prc_get_compressed_curve_start_end(ctx, curves[i], &s, &e, compressed_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed to get line endpoints in prc_get_plane_data_from_iso_curves\n");
                return code;
            }
        }
        else
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Unsupported curve type in ISO plane\n");
            return PRC_ERROR_PARSE;
        }

        /* Oriented start corner of edge i */
        pts[i] = is_reversed[i] ? e : s;
    }

    *transform = (prc_trans_3d){ 0 };
    transform->behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
    transform->translation = pts[0];

    /* 1. Find a non-degenerate X-axis along the loop edges */
    uint8_t found_x = 0;
    for (uint8_t i = 0; i < 4; i++)
    {
        prc_vec_sub(pts[(i + 1) % 4], pts[i], &transform->rotation[0]);
        if (prc_vec_length_sqrt(transform->rotation[0]) > 1e-9)
        {
            /* Code can't be negative here due to the above test */
            code = prc_vec_normalize_sqrt(&transform->rotation[0]);
            found_x = 1;
            break;
        }
    }
    if (!found_x)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Degenerate ISO plane loop\n");
        return PRC_ERROR_PARSE;
    }

    /* 2. Determine plane normal: prefer explicit circle normal if available,
          otherwise cross X with a non-collinear corner vector */
    if (have_circle_normal)
    {
        plane_normal = circle_normal;
        code = prc_vec_normalize_sqrt(&plane_normal);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to normalize circle normal in prc_get_plane_data_from_iso_curves\n");
            return code;
        }
    }
    else
    {
        uint8_t found_normal = 0;
        for (uint8_t i = 1; i < 4; i++)
        {
            prc_vec_sub(pts[i], pts[0], &vec_v);
            prc_vec_cross(transform->rotation[0], vec_v, &plane_normal);
            if (prc_vec_length_sqrt(plane_normal) > 1e-9)
            {
                /* code can't be negative due to the above test */
                code = prc_vec_normalize_sqrt(&plane_normal);
                found_normal = 1;
                break;
            }
        }
        if (!found_normal)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Collinear vertices in ISO plane loop\n");
            return PRC_ERROR_PARSE;
        }
    }

    /* 3. Enforce the positive_z condition on the normal vector */
    if ((positive_z && plane_normal.z < 0.0) || (!positive_z && plane_normal.z > 0.0))
    {
        prc_vec_negate(&plane_normal);
    }

    /* 4. Re-orthogonalize X against plane_normal (in case circle_normal was used)
          and compute Y = Z x X */
    double dot_xz = prc_vec_dot_product(transform->rotation[0], plane_normal);
    transform->rotation[0].x -= dot_xz * plane_normal.x;
    transform->rotation[0].y -= dot_xz * plane_normal.y;
    transform->rotation[0].z -= dot_xz * plane_normal.z;
    code = prc_vec_normalize_sqrt(&transform->rotation[0]);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to normalize transform->rotation[0] in prc_get_plane_data_from_iso_curves\n");
        return code;
    }

    prc_vec_cross(plane_normal, transform->rotation[0], &transform->rotation[1]);
    code = prc_vec_normalize_sqrt(&transform->rotation[1]);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to normalize transform->rotation[1] in prc_get_plane_data_from_iso_curves\n");
        return code;
    }

    return 0;
}

/* From the iso curve data figure out the cylinder radius and the transform
   so that we can represent the ISO surface with the uncompressed one */
static int
prc_get_cylinder_data_from_iso_curves(prc_context *ctx, prc_ptr_topology *loop,
    double *radius, prc_trans_3d *transform, uint8_t *has_transform,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;
    prc_compressed_curve *curve1, *curve2;
    uint8_t is_reversed1, is_reversed2;
    prc_compressed_curve *line, *circle;
    uint8_t is_line_reversed, is_circle_reversed;
    uint8_t line_is_curve1 = 0;
    prc_vec3 line_start, line_end, line_dir, temp_vec;
    prc_hcg_circle_information circle_info;

    /* Lets dig in and get curve1 and curve2. One should be circle the other
       a line. */
    curve1 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 0, &is_reversed1);
    curve2 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 1, &is_reversed2);

    /* One of these is a line and one is a circle */
    if (curve1->curve_type == PRC_HCG_Circle)
    {
        circle = curve1;
        line = curve2;
        is_circle_reversed = is_reversed1;
        is_line_reversed = is_reversed2;
        line_is_curve1 = 0;
    }
    else
    {
        circle = curve2;
        line = curve1;
        is_circle_reversed = is_reversed2;
        is_line_reversed = is_reversed1;
    }

    /* Get the normal of the cylinder */
    prc_get_compressed_curve_start_end(ctx, line, &line_start, &line_end, compressed_data);
    prc_vec_sub(line_end, line_start, &line_dir);
    if (is_line_reversed)
    {
        prc_vec_negate(&line_dir);
    }
    code = prc_vec_normalize_sqrt(&line_dir);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to normalize line direction in prc_get_cylinder_data_from_iso_curves\n");
        return code;
    }

    /* Now get the center point of the circle as this will define the
       center of the cylinder and get the radius of the circle */
    code = prc_get_hcg_circle_data(ctx, &circle->hcg_circle, &circle_info, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get HCG circle data in prc_get_cylinder_data_from_iso_curves\n");
        return code;
    }

    prc_vec_sub(circle_info.start_point, circle_info.center, &temp_vec);
    double axial_comp = prc_vec_dot_product(temp_vec, line_dir);
    temp_vec.x -= axial_comp * line_dir.x;
    temp_vec.y -= axial_comp * line_dir.y;
    temp_vec.z -= axial_comp * line_dir.z;
    *radius = prc_vec_length_sqrt(temp_vec);

    /* Now we have the radius and the direction of the cylinder. We need to
       create a transform that will take the cylinder from its default position
       to the position defined by the line and circle. The default cylinder is
       along the Z axis with center at origin. So we need to rotate it so that
       Z axis aligns with line_dir and then translate it to circle_info.center. */
    *transform = (prc_trans_3d){ 0 };

    /* If direction is 0 0 1 and center is at 0 0 X then there is no transform */
    if (line_dir.x == 0 && line_dir.y == 0 && line_dir.z == 1 &&
        circle_info.center.x == 0 && circle_info.center.y == 0)
    {
        *has_transform = 0;
    }
    else
    {
        *has_transform = 1;
        transform->behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;

        /*  Set the translation directly to the circle's center */
        transform->translation = circle_info.center;

        /* Build the rotation frame where the new Z-axis is line_dir */
        /* We need an arbitrary, non-parallel vector to seed the cross product.
           If line_dir is mostly aligned with Z, we use X; otherwise, we use Z. */
        prc_vec3 temp_axis = { 0.0, 0.0, 1.0 };
        if (fabs(line_dir.x) < 0.1 && fabs(line_dir.y) < 0.1)
        {
            temp_axis.x = 1.0;
            temp_axis.z = 0.0;
        }

        /* Generate the new X-axis (rotation[0]) perpendicular to line_dir */
        prc_vec_cross(temp_axis, line_dir, &transform->rotation[0]);
        code = prc_vec_normalize_sqrt(&transform->rotation[0]);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_vec_normalize_sqrt\n");
            return code;
        }

        /* Generate the new Y-axis (rotation[1]) perpendicular to both X and Z */
        prc_vec_cross(line_dir, transform->rotation[0], &transform->rotation[1]);
        code = prc_vec_normalize_sqrt(&transform->rotation[1]);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_vec_normalize_sqrt\n");
            return code;
        }
    }
    return 0;
}

/* From the iso curve data figure out the cone radius, semi_angle, and the transform
   so that we can represent the ISO surface with the uncompressed one. It is
   easier to make use of all the curves in this method */
static int
prc_get_cone_data_from_iso_curves(prc_context *ctx, prc_ptr_topology *loop,
    double *radius, double *semi_angle, prc_trans_3d *transform, uint8_t *has_transform,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;
    prc_compressed_curve *curve1, *curve2, *curve3, *curve4;
    uint8_t is_reversed1, is_reversed2, is_reversed3, is_reversed4;
    prc_compressed_curve *line1, *circle1, *line2, *circle2;
    uint8_t is_line_reversed, is_circle_reversed;
    prc_vec3 line_start, line_end, line_dir, temp_vec;
    prc_hcg_circle_information circle_info1, circle_info2;
    double radius1, radius2;

    /* Lets dig in and get curve1 and curve2. One should be circle the other a line. */
    curve1 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 0, &is_reversed1);
    curve2 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 1, &is_reversed2);
    curve3 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 2, &is_reversed3);
    curve4 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 3, &is_reversed4);

    /* One of these is a line and one is a circle */
    if (curve1->curve_type == PRC_HCG_Circle)
    {
        circle1 = curve1;
        line1 = curve2;
        circle2 = curve3;
        line2 = curve4;
    }
    else
    {
        circle1 = curve2;
        line1 = curve1;
        circle2 = curve4;
        line2 = curve3;
    }

    /* Figure out which of the circles is the smaller radius. Note that one
       of these could even be the apex (zero radius) */
    code = prc_get_hcg_circle_data(ctx, &circle1->hcg_circle, &circle_info1, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get HCG circle data in prc_get_cone_data_from_iso_curves\n");
        return code;
    }
    code = prc_get_hcg_circle_data(ctx, &circle2->hcg_circle, &circle_info2, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get HCG circle data in prc_get_cone_data_from_iso_curves\n");
        return code;
    }

    prc_vec_sub(circle_info1.start_point, circle_info1.center, &temp_vec);
    radius1 = prc_vec_length_sqrt(temp_vec);
    prc_vec_sub(circle_info2.start_point, circle_info2.center, &temp_vec);
    radius2 = prc_vec_length_sqrt(temp_vec);

    /* The base cone has its radius defined at z = 0 and then goes up from
       there towards its apex. Lets create a cone that is like this and
       then we will transform via translation and rotation to what we have
       defined with these curves.  Use the larger radius as the z = 0 base */

    /* Figure out which circle is the base (larger radius) and which is the top (smaller radius) */
    prc_hcg_circle_information *base_circle, *top_circle;
    double r_base, r_top;

    if (radius1 >= radius2)
    {
        base_circle = &circle_info1;
        top_circle = &circle_info2;
        r_base = radius1;
        r_top = radius2;
    }
    else
    {
        base_circle = &circle_info2;
        top_circle = &circle_info1;
        r_base = radius2;
        r_top = radius1;
    }

    /* 1. Calculate the central axis direction vector (Z-axis of the cone)
          It points from the base circle center toward the top circle center */
    prc_vec_sub(top_circle->center, base_circle->center, &line_dir);
    double delta_v = prc_vec_length_sqrt(line_dir);

    if (delta_v > 1e-12)
    {
        code = prc_vec_normalize_sqrt(&line_dir);
        if (code < 0) return code;

        /* 2. Compute the semi-angle
              As v increases by delta_v, the radius shrinks from r_base to r_top */
        *semi_angle = atan((r_top - r_base) / delta_v);
    }
    else
    {
        *semi_angle = 0.0; /* Degenerate case */
    }

    /* 3. Assign the bottom radius at z = 0 */
    *radius = r_base;

    /* 4. Construct the 3D local coordinate transform matrix */
    *transform = (prc_trans_3d){ 0 };
    transform->behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
    transform->translation = base_circle->center;

    /* X-Axis (rotation[0]) must line up with the u = 0 starting point of the boundary.
       We project the base circle's start point onto the circle's plane to get the true X-axis. */
    prc_vec3 radial_vec;
    prc_vec_sub(base_circle->start_point, base_circle->center, &radial_vec);

    /* Remove any component along line_dir to ensure it is perfectly orthogonal */
    double dot_proj = prc_vec_dot_product(radial_vec, line_dir);
    transform->rotation[0].x = radial_vec.x - (dot_proj * line_dir.x);
    transform->rotation[0].y = radial_vec.y - (dot_proj * line_dir.y);
    transform->rotation[0].z = radial_vec.z - (dot_proj * line_dir.z);

    code = prc_vec_normalize_sqrt(&transform->rotation[0]);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get normalize vector in prc_get_cone_data_from_iso_curves\n");
        return code;
    }

    /* Y-Axis (rotation[1]) is determined using the cross product of the Z and X axes */
    prc_vec_cross(line_dir, transform->rotation[0], &transform->rotation[1]);
    code = prc_vec_normalize_sqrt(&transform->rotation[1]);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get normalize vector in prc_get_cone_data_from_iso_curves\n");
        return code;
    }

    const double eps = 1e-12;
    if (fabs(base_circle->center.x) < eps &&
        fabs(base_circle->center.y) < eps &&
        fabs(base_circle->center.z) < eps &&
        fabs(line_dir.x) < eps &&
        fabs(line_dir.y) < eps &&
        fabs(line_dir.z - 1.0) < eps &&
        fabs(transform->rotation[0].x - 1.0) < eps &&
        fabs(transform->rotation[0].y) < eps &&
        fabs(transform->rotation[0].z) < eps)
    {
            /* Complete geometry matches canonical alignment exactly; no transform needed */
            *transform = (prc_trans_3d){ 0 };
            *has_transform = 0;
    }
    else
    {
        *has_transform = 1;
    }
    return 0;
}

/* From the iso curve data figure out the torus major/minor radius and the transform
   so that we can represent the ISO surface with the uncompressed one */
static int
prc_get_torus_data_from_iso_curves(prc_context *ctx, prc_ptr_topology *loop,
    uint8_t first_curve_is_major, double *major_radius, double *minor_radius,
    prc_trans_3d *transform, uint8_t *has_transform,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;
    prc_compressed_curve *curve1, *curve2, *curve3, *curve4;
    uint8_t is_reversed1, is_reversed2, is_reversed3, is_reversed4;
    prc_compressed_curve *c_maj1, *c_maj2, *c_min1, *c_min2;
    prc_hcg_circle_information maj_info1, maj_info2, min_info1, min_info2;
    prc_vec3 axis_dir, mid_minor, w_vec, torus_center, radial_vec;
    double t_param, r_min1, r_min2;

    /* 1. Extract the 4 compressed curves from the ISO loop */
    curve1 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 0, &is_reversed1);
    curve2 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 1, &is_reversed2);
    curve3 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 2, &is_reversed3);
    curve4 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 3, &is_reversed4);

    /* Categorize into major and minor pairs depending on first_curve_is_major flag */
    if (first_curve_is_major)
    {
        c_maj1 = curve1;
        c_min1 = curve2;
        c_maj2 = curve3;
        c_min2 = curve4;
    }
    else
    {
        c_min1 = curve1;
        c_maj1 = curve2;
        c_min2 = curve3;
        c_maj2 = curve4;
    }

    /* 2. Unpack geometry info for all 4 circles */
    code = prc_get_hcg_circle_data(ctx, &c_maj1->hcg_circle, &maj_info1, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_get_hcg_circle_data\n");
        return code;
    }
    code = prc_get_hcg_circle_data(ctx, &c_maj2->hcg_circle, &maj_info2, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_get_hcg_circle_data\n");
        return code;
    }
    code = prc_get_hcg_circle_data(ctx, &c_min1->hcg_circle, &min_info1, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_get_hcg_circle_data\n");
        return code;
    }
    code = prc_get_hcg_circle_data(ctx, &c_min2->hcg_circle, &min_info2, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_get_hcg_circle_data\n");
        return code;
    }

    /* 3. Determine the central axis direction vector (Z-axis of the torus) */
    prc_vec_sub(maj_info2.center, maj_info1.center, &axis_dir);
    code = prc_vec_normalize_sqrt(&axis_dir);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to normalize torus axis direction\n");
        return code;
    }

    /* 4. Find Torus Center using Line-Plane intersection
          The line passes through maj_info1.center with direction axis_dir.
          The plane passes through the midpoint of the minor circle centers. */
    mid_minor.x = 0.5 * (min_info1.center.x + min_info2.center.x);
    mid_minor.y = 0.5 * (min_info1.center.y + min_info2.center.y);
    mid_minor.z = 0.5 * (min_info1.center.z + min_info2.center.z);

    prc_vec_sub(mid_minor, maj_info1.center, &w_vec);
    t_param = prc_vec_dot_product(w_vec, axis_dir);

    torus_center.x = maj_info1.center.x + (t_param * axis_dir.x);
    torus_center.y = maj_info1.center.y + (t_param * axis_dir.x);
    torus_center.z = maj_info1.center.z + (t_param * axis_dir.z);

    // Correcting component extraction for safety:
    torus_center.y = maj_info1.center.y + (t_param * axis_dir.y);

    /* 5. Compute Radii
          Minor radius is the radius of the minor circles */
    prc_vec_sub(min_info1.start_point, min_info1.center, &w_vec);
    r_min1 = prc_vec_length_sqrt(w_vec);
    prc_vec_sub(min_info2.start_point, min_info2.center, &w_vec);
    r_min2 = prc_vec_length_sqrt(w_vec);
    *minor_radius = 0.5 * (r_min1 + r_min2);

    /* Major radius is the distance from the torus center to a minor circle center */
    prc_vec_sub(min_info1.center, torus_center, &w_vec);
    *major_radius = prc_vec_length_sqrt(w_vec);

    /* 6. Construct the 3D Coordinate Transform Matrix */
    *transform = (prc_trans_3d){ 0 };
    transform->behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
    transform->translation = torus_center;

    /* X-Axis: We can define the local X-axis by projecting the vector from
       the torus center to the first minor circle center onto the equatorial plane */
    prc_vec_sub(min_info1.center, torus_center, &radial_vec);
    double dot_proj = prc_vec_dot_product(radial_vec, axis_dir);
    transform->rotation[0].x = radial_vec.x - (dot_proj * axis_dir.x);
    transform->rotation[0].y = radial_vec.y - (dot_proj * axis_dir.y);
    transform->rotation[0].z = radial_vec.z - (dot_proj * axis_dir.z);

    code = prc_vec_normalize_sqrt(&transform->rotation[0]);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to normalize local X-axis for torus transform\n");
        return code;
    }

    /* Y-Axis: Computed via the cross product of the Z-axis (axis_dir) and local X-axis */
    prc_vec_cross(axis_dir, transform->rotation[0], &transform->rotation[1]);
    code = prc_vec_normalize_sqrt(&transform->rotation[1]);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to normalize local Y-axis for torus transform\n");
        return code;
    }

    /* Check if the canonical geometry aligns exactly with standard global orientation */
    const double eps = 1e-12;
    if (fabs(torus_center.x) < eps &&
        fabs(torus_center.y) < eps &&
        fabs(torus_center.z) < eps &&
        fabs(axis_dir.x) < eps &&
        fabs(axis_dir.y) < eps &&
        fabs(axis_dir.z - 1.0) < eps &&
        fabs(transform->rotation[0].x - 1.0) < eps &&
        fabs(transform->rotation[0].y) < eps &&
        fabs(transform->rotation[0].z) < eps)
    {
        *transform = (prc_trans_3d){ 0 };
        *has_transform = 0;
    }
    else
    {
        *has_transform = 1;
    }

    return 0;
}

/* From the iso curve data figure out the sphere radius and the transform
   so that we can represent the ISO surface with the uncompressed one */
static int
prc_get_sphere_data_from_iso_curves(prc_context *ctx, prc_ptr_topology *loop,
    double *radius, prc_trans_3d *transform, uint8_t *has_transform,
    prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;
    prc_compressed_curve *curve1, *curve2;
    uint8_t is_reversed1, is_reversed2;
    prc_hcg_circle_information circle1_info, circle2_info;
    prc_vec3 sphere_center = { 0 };

    /* Lets dig in and get curve1 and curve2. They should both be circles */
    curve1 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 0, &is_reversed1);
    curve2 = prc_get_compressed_curve_from_iso_loop(ctx, loop, 1, &is_reversed2);

    /* Now get the circle information for each of the curves */
    code = prc_get_hcg_circle_data(ctx, &curve1->hcg_circle, &circle1_info, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get HCG circle data in prc_get_sphere_data_from_iso_curves\n");
        return code;
    }
    code = prc_get_hcg_circle_data(ctx, &curve2->hcg_circle, &circle2_info, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed to get HCG circle data in prc_get_sphere_data_from_iso_curves\n");
        return code;
    }

    /* From the above circle information, we can determine the sphere center
       and its radius */
    /* Every iso curve on a sphere is a circle of latitude or longitude. The
      center of the sphere is the intersection of the normals of these circles.
      here curve1 and curve2 are never the parallel case since they must intersect */

     /* 1. Calculate the sphere center by finding the intersection of the two normal axes:
           L1 = C1 + t*N1  and  L2 = C2 + s*N2 */
    prc_vec3 cross_normals;
    prc_vec_cross(circle1_info.normal, circle2_info.normal, &cross_normals);

    double cross_len_sq = (cross_normals.x * cross_normals.x) +
        (cross_normals.y * cross_normals.y) +
        (cross_normals.z * cross_normals.z);

    prc_vec3 c2_minus_c1;
    prc_vec_sub(circle2_info.center, circle1_info.center, &c2_minus_c1);

    prc_vec3 c2_minus_c1_cross_n2;
    prc_vec_cross(c2_minus_c1, circle2_info.normal, &c2_minus_c1_cross_n2);

    /* Dot product of (C2-C1)xN2 and N1xN2 determines the scale factor 't' for Line 1 */
    double dot_numerator;
    dot_numerator = prc_vec_dot_product(c2_minus_c1_cross_n2, cross_normals);
    double t = dot_numerator / cross_len_sq;

    /* Sphere center = C1 + t * N1 */
    sphere_center.x = circle1_info.center.x + (t * circle1_info.normal.x);
    sphere_center.y = circle1_info.center.y + (t * circle1_info.normal.y);
    sphere_center.z = circle1_info.center.z + (t * circle1_info.normal.z);

    /* 2. Compute the sphere radius.
          The radius is the direct 3D distance from the sphere center to the circle's perimeter. */
    prc_vec3 radius_vec;
    prc_vec_sub(circle1_info.start_point, sphere_center, &radius_vec);
    *radius = prc_vec_length_sqrt(radius_vec);

    /* Now that we have the center of the sphere. We need to
       create a transform that will take the sphere from its default position
       to the position defined by the sphere center */
    *transform = (prc_trans_3d){ 0 };

    if (sphere_center.x == 0 && sphere_center.y == 0 && sphere_center.z == 0)
    {
        *has_transform = 0;
    }
    else
    {
        *has_transform = 1;
        transform->behavior = PRC_TRANSFORMATION_Translate;

        /*  Set the translation directly to the circle's center */
        transform->translation = sphere_center;
    }
    return 0;
}

/* The natural boundaries of an IsoNURBS face's surface, in the order the
   sense array steps through them */
#define PRC_ISO_SIDE_UMIN 0
#define PRC_ISO_SIDE_VMIN 1
#define PRC_ISO_SIDE_UMAX 2
#define PRC_ISO_SIDE_VMAX 3

/* The side of the surface that trim curve i of an IsoNURBS face lies on.
   The first two values of the sense array give the side of the first curve,
   as sense_array[0] + 2 * sense_array[1], and the last value gives the
   direction: TRUE steps Umin, Vmin, Umax, Vmax, FALSE steps the other way.
   This is measured, not taken from the text: the text of PRC_HCG_IsoNURBS
   reads the two values in the other order, and gives the last one the other
   meaning, but across prc-db and a private set this rule puts 13,265 of the
   13,277 stored loop vertices on the surface corner between their two curves
   (the other 12 are on faces where two corners coincide, or nearly so), and
   the text's rule puts 2,860 there */
static uint32_t
prc_iso_nurbs_side(const uint8_t *sense_array, uint32_t i)
{
    uint32_t first = (uint32_t)sense_array[0] + 2 * (uint32_t)sense_array[1];
    uint32_t step = sense_array[2] ? 1 : 3; /* 3 steps back by one, modulo 4 */

    return (first + step * i) % 4;
}

/* The point of the surface where two of its sides meet */
static int
prc_iso_nurbs_corner(prc_context *ctx, prc_surf_nurbs *nurbs,
    uint32_t side_a, uint32_t side_b, prc_vec3 *corner)
{
    prc_surface_params surf_params = { 0 };
    uint32_t num_ctrl_u = nurbs->highest_index_of_control_points_u + 1;
    uint32_t num_ctrl_v = nurbs->highest_index_of_control_points_v + 1;
    uint8_t at_umax, at_vmax;
    double u, v;

    /* One side must be a U side and the other a V side */
    if ((side_a & 1) == (side_b & 1))
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Sides %u and %u of an IsoNURBS face do not meet\n",
            side_a, side_b);
        return PRC_ERROR_INTERNAL;
    }
    at_umax = side_a == PRC_ISO_SIDE_UMAX || side_b == PRC_ISO_SIDE_UMAX;
    at_vmax = side_a == PRC_ISO_SIDE_VMAX || side_b == PRC_ISO_SIDE_VMAX;

    /* The ends of the parameter range: knots du and num_ctrl_u (likewise v) */
    u = nurbs->knot_vector_u[at_umax ? num_ctrl_u : nurbs->du];
    v = nurbs->knot_vector_v[at_vmax ? num_ctrl_v : nurbs->dv];
    surf_params.surface_params = nurbs;
    *corner = prc_evaluate_surf_nurbs(ctx, &surf_params, u, v);
    return 0;
}

/* Whether a curve in the curve table has its ends yet. A circle or line that
   trims an IsoNURBS face has none until that face fills them in, and a
   deduced curve has none until the face that deduces it is tessellated */
static uint8_t
prc_compressed_curve_has_ends(prc_compressed_curve *comp_curve)
{
    switch (comp_curve->curve_type)
    {
    case PRC_HCG_Line:
        return !comp_curve->hcg_line.compressed_iso_spline;
    case PRC_HCG_Circle:
        if (comp_curve->hcg_circle.is_particular_circle)
            return !comp_curve->hcg_circle.particular_circle.compressed_iso_spline;
        return !comp_curve->hcg_circle.general_circle.compressed_iso_spline;
    case PRC_HCG_BsplineHermiteCurve:
    case PRC_HCG_CompositeCurve:
        return 1;
    case PRC_HCG_SurfaceBoundary:
        return comp_curve->hcg_surface_boundary.nurbs != NULL;
    default:
        return 0;
    }
}

/* The NURBS curve along one side of a NURBS surface. The surface at a fixed
   value of one parameter is a NURBS curve in the other, whose control points
   are the surface's, in homogeneous form, combined with the basis functions of
   the fixed parameter at that value; so this is exact whether or not the knot
   vector is clamped at that end. The surface's control points carry their
   weight already (see prc_evaluate_surf_nurbs) and a curve's do not, so each
   is divided by its weight */
static int
prc_create_nurbs_surface_side(prc_context *ctx, const prc_surf_nurbs *surf,
    uint32_t side, prc_crv_nurbs **side_curve)
{
    uint32_t num_ctrl_u = surf->highest_index_of_control_points_u + 1;
    uint32_t num_ctrl_v = surf->highest_index_of_control_points_v + 1;
    /* A U side (Umin, Umax) has u fixed and runs along v */
    uint8_t along_v = (side & 1) == 0;
    uint32_t fixed_degree = along_v ? surf->du : surf->dv;
    uint32_t fixed_count = along_v ? num_ctrl_u : num_ctrl_v;
    const double *fixed_knots = along_v ? surf->knot_vector_u : surf->knot_vector_v;
    uint32_t count = along_v ? num_ctrl_v : num_ctrl_u;
    uint32_t num_knots = along_v ? surf->highest_index_of_knots_v + 1 : surf->highest_index_of_knots_u + 1;
    const double *knots = along_v ? surf->knot_vector_v : surf->knot_vector_u;
    double N[PRC_BSPLINE_MAX_DEGREE + 1];
    double fixed;
    uint32_t span, k, a;
    prc_crv_nurbs *curve;

    *side_curve = NULL;
    if (surf->du > PRC_BSPLINE_MAX_DEGREE || surf->dv > PRC_BSPLINE_MAX_DEGREE)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "NURBS surface degree exceeds supported maximum\n");
        return PRC_ERROR_INTERNAL;
    }

    fixed = fixed_knots[side >= 2 ? fixed_count : fixed_degree];
    span = prc_bspline_find_span(fixed_degree, fixed_count, fixed, fixed_knots);
    prc_bspline_basis_funs(span, fixed, fixed_degree, fixed_knots, N);

    curve = (prc_crv_nurbs *)prc_calloc(ctx, 1, sizeof(prc_crv_nurbs));
    if (curve == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Memory allocation failed in prc_create_nurbs_surface_side\n");
        return PRC_ERROR_MEMORY;
    }
    curve->p = (prc_control_points_nurbs_crv *)prc_calloc(ctx, count, sizeof(prc_control_points_nurbs_crv));
    curve->u = (double *)prc_calloc(ctx, num_knots, sizeof(double));
    if (curve->p == NULL || curve->u == NULL)
    {
        prc_free(ctx, curve->p);
        prc_free(ctx, curve->u);
        prc_free(ctx, curve);
        prc_error(ctx, PRC_ERROR_MEMORY, "Memory allocation failed in prc_create_nurbs_surface_side\n");
        return PRC_ERROR_MEMORY;
    }

    for (k = 0; k < count; k++)
    {
        double x = 0.0, y = 0.0, z = 0.0, w = 0.0;

        for (a = 0; a <= fixed_degree; a++)
        {
            uint32_t f = span - fixed_degree + a;
            const prc_control_points_nurbs_surf *cp =
                &surf->p[along_v ? f * num_ctrl_v + k : k * num_ctrl_v + f];

            x += N[a] * cp->x;
            y += N[a] * cp->y;
            z += N[a] * cp->z;
            w += N[a] * (surf->is_rational ? cp->w : 1.0);
        }
        if (w == 0.0)
        {
            prc_free(ctx, curve->p);
            prc_free(ctx, curve->u);
            prc_free(ctx, curve);
            prc_error(ctx, PRC_ERROR_PARSE, "Zero weight on a side of a NURBS surface\n");
            return PRC_ERROR_PARSE;
        }
        curve->p[k].x = x / w;
        curve->p[k].y = y / w;
        curve->p[k].z = z / w;
        curve->p[k].w = w;
    }
    memcpy(curve->u, knots, num_knots * sizeof(double));

    curve->tag = PRC_TYPE_CRV_NURBS;
    curve->is_rational = surf->is_rational;
    curve->d = along_v ? surf->dv : surf->du;
    curve->highest_index_of_control_points = count - 1;
    curve->highest_index_of_knots = num_knots - 1;
    curve->knot_type = KEPRCKnotTypeUnspecified;
    curve->curve_form = PRC_KEPRCBSplineCurveFormUnspecified;
    *side_curve = curve;
    return 0;
}

/* Fill the curve table slots of an IsoNURBS face's trim curves that have
   iso_boundary set: each is the side of the surface that the sense array
   gives, running from where it meets curve i - 1 to where it meets curve
   i + 1. A face tessellated more than once keeps what it built the first
   time */
static int
prc_build_iso_nurbs_boundary_curves(prc_context *ctx, prc_hcg_iso_nurbs *iso_nurbs,
    prc_surf_nurbs *nurbs)
{
    uint32_t i;
    int code;

    for (i = 0; i < 4; i++)
    {
        prc_iso_nurbs_trim_curve *trim_curve = &iso_nurbs->curves[i];
        prc_hcg_surface_boundary *boundary;
        uint32_t side, side_before, side_after;
        prc_vec3 start, end;

        if (trim_curve->is_referenced || !trim_curve->trim_curve.iso_boundary ||
            trim_curve->stored_curve == NULL ||
            trim_curve->stored_curve->curve_type != PRC_HCG_SurfaceBoundary)
            continue;
        boundary = &trim_curve->stored_curve->hcg_surface_boundary;
        if (boundary->nurbs != NULL)
            continue;

        side = prc_iso_nurbs_side(iso_nurbs->sense_array, i);
        side_before = prc_iso_nurbs_side(iso_nurbs->sense_array, (i + 3) % 4);
        side_after = prc_iso_nurbs_side(iso_nurbs->sense_array, (i + 1) % 4);
        code = prc_iso_nurbs_corner(ctx, nurbs, side, side_before, &start);
        if (code < 0)
            return code;
        code = prc_iso_nurbs_corner(ctx, nurbs, side, side_after, &end);
        if (code < 0)
            return code;
        code = prc_create_nurbs_surface_side(ctx, nurbs, side, &boundary->nurbs);
        if (code < 0)
            return code;

        /* The curve's parameter runs from the Umin or Vmin end of the side; the
           loop starts it at the side it meets first */
        boundary->reversed = side_before == PRC_ISO_SIDE_UMAX || side_before == PRC_ISO_SIDE_VMAX;
        boundary->start = start;
        boundary->end = end;
    }
    return 0;
}

/* The circles and lines that trim an IsoNURBS face are stored without their
   ends, so a face that references one of them has no ends to work with. Each
   end is where the curve meets its neighbour in the face's loop: the face
   stores that point as a loop vertex when neither curve is a reference;
   otherwise it is taken from the neighbour, the end of it nearer the surface
   corner, or, when the neighbour has no ends either, the surface corner
   itself. Curve i runs from its meeting with curve i - 1 to its meeting with
   curve i + 1 */
static int
prc_fill_iso_nurbs_trim_curve_ends(prc_context *ctx, prc_hcg_iso_nurbs *iso_nurbs,
    prc_surf_nurbs *nurbs, prc_nano_brep_compressed_data *compressed_data)
{
    prc_compressed_vertex *loop_vertex[4];
    uint32_t i, e;
    int code;

    /* loop_vertex[k] is where curve k meets curve k + 1 */
    loop_vertex[0] = &iso_nurbs->loop_vertex0;
    loop_vertex[1] = &iso_nurbs->loop_vertex1;
    loop_vertex[2] = &iso_nurbs->loop_vertex2;
    loop_vertex[3] = &iso_nurbs->loop_vertex3;

    for (i = 0; i < 4; i++)
    {
        prc_iso_nurbs_trim_curve *trim_curve = &iso_nurbs->curves[i];
        prc_start_end_data ends = { 0 };

        if (trim_curve->is_referenced || trim_curve->trim_curve.iso_boundary ||
            trim_curve->stored_curve == NULL)
            continue;

        ends.is_vertex = 1;
        for (e = 0; e < 2; e++)
        {
            /* e = 0 is the start, where curve i meets curve i - 1; e = 1 is
               the end, where it meets curve i + 1 */
            uint32_t neighbour = e == 0 ? (i + 3) % 4 : (i + 1) % 4;
            uint32_t meeting = e == 0 ? neighbour : i;
            prc_compressed_vertex *vertex = e == 0 ? &ends.start_vertex : &ends.end_vertex;
            prc_iso_nurbs_trim_curve *other = &iso_nurbs->curves[neighbour];
            prc_compressed_curve *other_curve = NULL;
            prc_vec3 corner;

            if (!other->is_referenced)
            {
                *vertex = *loop_vertex[meeting];
                continue;
            }

            code = prc_iso_nurbs_corner(ctx, nurbs, prc_iso_nurbs_side(iso_nurbs->sense_array, i),
                prc_iso_nurbs_side(iso_nurbs->sense_array, neighbour), &corner);
            if (code < 0)
                return code;

            vertex->not_already_stored = 1;
            vertex->point_data.point = corner;

            if (other->trim_curve_index < compressed_data->current_curve_index)
                other_curve = compressed_data->curves[other->trim_curve_index];
            if (other_curve != NULL && prc_compressed_curve_has_ends(other_curve))
            {
                prc_vec3 start, end;

                code = prc_get_compressed_curve_start_end(ctx, other_curve, &start, &end,
                    compressed_data);
                if (code < 0)
                    return code;
                vertex->point_data.point =
                    prc_vec_dist_between_two_points(start, corner) <=
                    prc_vec_dist_between_two_points(end, corner) ? start : end;
            }
        }

        /* Fill the face's own copy, then the copy in the curve table */
        if (trim_curve->trim_curve.is_a_circle)
        {
            prc_hcg_circle *circle = &trim_curve->trim_curve.compressed_circle;

            if (circle->is_particular_circle)
            {
                circle->particular_circle.start_end_data = ends;
                circle->particular_circle.compressed_iso_spline = 0;
            }
            else
            {
                circle->general_circle.start_end_data = ends;
                circle->general_circle.compressed_iso_spline = 0;
            }
            trim_curve->stored_curve->hcg_circle = *circle;
        }
        else
        {
            prc_hcg_line *line = &trim_curve->trim_curve.compressed_line;

            line->start_end_data = ends;
            line->compressed_iso_spline = 0;
            trim_curve->stored_curve->hcg_line = *line;
        }
    }
    return 0;
}

/* Whether an IsoNURBS face covers the whole of its surface: each of its four
   curves lies on a line of constant u or v, so when every curve ends at the
   two corners of the side it is on, the curves are the surface's own sides.
   Sets *whole to 1 in that case */
static int
prc_iso_nurbs_face_is_whole_surface(prc_context *ctx, prc_hcg_iso_nurbs *iso_nurbs,
    prc_surf_nurbs *nurbs, prc_nano_brep_compressed_data *compressed_data, uint8_t *whole)
{
    /* A stored end and a corner evaluated from the surface differ by the file's
       rounding, which can be more than the file's own tolerance */
    double tolerance = compressed_data->tolerance > 10.0 * VERTEX_COINCIDENCE_TOLERANCE ?
        compressed_data->tolerance : 10.0 * VERTEX_COINCIDENCE_TOLERANCE;
    uint32_t i;
    int code;

    *whole = 0;
    for (i = 0; i < 4; i++)
    {
        prc_iso_nurbs_trim_curve *trim_curve = &iso_nurbs->curves[i];
        prc_compressed_curve *curve;
        uint32_t side = prc_iso_nurbs_side(iso_nurbs->sense_array, i);
        prc_vec3 corner_before, corner_after, start, end;
        double d_before, d_after, side_tolerance;

        if (!trim_curve->is_referenced && trim_curve->trim_curve.iso_boundary)
            continue;
        if (trim_curve->is_referenced)
        {
            if (trim_curve->trim_curve_index >= compressed_data->current_curve_index)
                return 0;
            curve = compressed_data->curves[trim_curve->trim_curve_index];
        }
        else
        {
            curve = trim_curve->stored_curve;
        }
        if (curve == NULL || !prc_compressed_curve_has_ends(curve))
            return 0;

        code = prc_iso_nurbs_corner(ctx, nurbs, side,
            prc_iso_nurbs_side(iso_nurbs->sense_array, (i + 3) % 4), &corner_before);
        if (code < 0)
            return code;
        code = prc_iso_nurbs_corner(ctx, nurbs, side,
            prc_iso_nurbs_side(iso_nurbs->sense_array, (i + 1) % 4), &corner_after);
        if (code < 0)
            return code;
        code = prc_get_compressed_curve_start_end(ctx, curve, &start, &end, compressed_data);
        if (code < 0)
            return code;

        /* Ends stored with less precision than the surface (mower_carb in prc-db:
           about 2% of the side's length) still mark the corners, while a curve
           that trims the surface ends a good part of the side away from them */
        side_tolerance = 0.05 * prc_vec_dist_between_two_points(corner_before, corner_after);
        if (side_tolerance < tolerance)
            side_tolerance = tolerance;

        /* Either end may be at either corner: a referenced curve can run either way */
        d_before = prc_vec_dist_between_two_points(start, corner_before);
        d_after = prc_vec_dist_between_two_points(end, corner_after);
        if (d_before > side_tolerance || d_after > side_tolerance)
        {
            d_before = prc_vec_dist_between_two_points(end, corner_before);
            d_after = prc_vec_dist_between_two_points(start, corner_after);
            if (d_before > side_tolerance || d_after > side_tolerance)
                return 0;
        }
    }
    *whole = 1;
    return 0;
}

/* Builds the one loop that trims an IsoNURBS face from its four curves: a side
   of the surface, a stored circle or line, or a reference to a curve stored
   earlier. A stored curve already runs the way the loop goes (its ends were
   filled in that way); a referenced curve normally runs the other way round,
   and the direction that joins the loop is taken when that does not */
static int
prc_build_iso_nurbs_loop(prc_context *ctx, prc_hcg_iso_nurbs *iso_nurbs,
    prc_topo_face *synthetic_face, prc_nano_brep_compressed_data *compressed_data)
{
    prc_compressed_curve *curves[4];
    uint8_t default_reversed[4], reversed[4], orientation[4];
    uint8_t deduced[4] = { 0 };
    prc_vec3 start[4], end[4];
    uint32_t i;
    int code;

    for (i = 0; i < 4; i++)
    {
        prc_iso_nurbs_trim_curve *trim_curve = &iso_nurbs->curves[i];

        if (trim_curve->is_referenced)
        {
            if (trim_curve->trim_curve_index >= compressed_data->current_curve_index ||
                compressed_data->curves[trim_curve->trim_curve_index] == NULL)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "IsoNURBS trim curve references a curve not yet stored\n");
                return PRC_ERROR_PARSE;
            }
            curves[i] = compressed_data->curves[trim_curve->trim_curve_index];
            default_reversed[i] = 1;
        }
        else
        {
            if (trim_curve->stored_curve == NULL)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "IsoNURBS trim curve has no stored curve\n");
                return PRC_ERROR_INTERNAL;
            }
            curves[i] = trim_curve->stored_curve;
            default_reversed[i] = 0;
        }

        code = prc_get_compressed_curve_start_end(ctx, curves[i], &start[i], &end[i], compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to get the ends of an IsoNURBS trim curve\n");
            return code;
        }
    }

    prc_choose_loop_curve_directions(start, end, default_reversed, 4, reversed);
    for (i = 0; i < 4; i++)
        orientation[i] = !reversed[i];

    synthetic_face->number_of_loops = 1;
    synthetic_face->loops = (prc_ptr_topology *)prc_calloc(ctx, 1, sizeof(prc_ptr_topology));
    if (synthetic_face->loops == NULL)
    {
        synthetic_face->number_of_loops = 0;
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate the loop in prc_build_iso_nurbs_loop\n");
        return PRC_ERROR_MEMORY;
    }

    code = prc_convert_iso_curves_to_std_loop(ctx, curves, synthetic_face->loops,
        orientation, deduced, compressed_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_convert_iso_curves_to_std_loop\n");
        return code;
    }

    /* As for an analytic face's loop (Table 231), the face says whether the
       loop is walked the other way round to suit the surface */
    synthetic_face->loops->topo->topo_loop->loop_orientation = iso_nurbs->orientation_loop_with_surface;
    return 0;
}

int
prc_tessellate_compressed_face(prc_context *ctx, prc_data *data, uint32_t shell_index, uint32_t face_index,
    prc_compressed_face *topo_face, prc_nano_brep_compressed_data *compressed_data)
{
    int code = 0;
    uint8_t free_loops = 0;
    prc_topo_face synthetic_face = { 0 };
    prc_type_surf synthetic_surface = { 0 };
    prc_exact_geom_wire_data *wire_data;

    synthetic_face.is_synthetic = 1;
    /* the brep's tolerance: the compressed tolerance is stored as a hundredth of it */
    synthetic_face.loop_chain_tolerance = compressed_data->tolerance * 100.0;

    switch (topo_face->tag)
    {

    case PRC_HCG_IsoPlane:
    {
        /* The origin of the plane is the first vertex of the loop */
        prc_hcg_iso_plane *hcg_iso_plane = &topo_face->hcg_iso_plane;
        prc_content_compressed_face *face = &hcg_iso_plane->face;
        prc_surf_plane plane = { 0 };
        uint8_t is_an_iso_face = face->is_an_iso_face;
        uint8_t positive_z = hcg_iso_plane->positive_z; /*  TRUE if Z coordinate of unit plane normal is greater than 0; otherwise, it is FALSE */

        free_loops = 1;
        if (!is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "ISO face is an Analytical face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        synthetic_surface.surface_type = PRC_TYPE_SURF_Plane;
        plane.tag = PRC_TYPE_SURF_Plane;
        synthetic_surface.surf_plane = &plane;
        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = 1;
        plane.domain.max_uv.x = 1245;
        plane.domain.max_uv.y = 1245;
        plane.domain.min_uv.x = -1245;
        plane.domain.min_uv.y = -1245;
        plane.u_parameter_coeff_a = 1;
        plane.u_parameter_coeff_b = 0;
        plane.v_parameter_coeff_a = 1;
        plane.v_parameter_coeff_b = 0;

        code = prc_construct_loop_from_iso_curves(ctx, face, &synthetic_face,
                                                  0, 0, compressed_data);
        if (code != 0)
        {
            if (code < 0)
                prc_error(ctx, code, "Failed to construct loop in prc_tessellate_compressed_face\n");
            goto free_loops;
        }

        code = prc_get_plane_data_from_iso_curves(ctx, synthetic_face.loops, positive_z,
                                                  &plane.transform, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_plane_data_from_iso_curves for compressed ISO plane\n");
            goto free_loops;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for compressed ISO plane\n");
            goto free_loops;
        }

        break;
    }

    case PRC_HCG_IsoCylinder:
    {
        prc_hcg_iso_cylinder *hcg_iso_cylinder = &topo_face->hcg_iso_cylinder;
        prc_content_compressed_face *face = &hcg_iso_cylinder->face;
        prc_surf_cylinder cylinder = { 0 };
        uint8_t is_an_iso_face = face->is_an_iso_face;

        free_loops = 1;
        if (!is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "ISO face is an Analytical face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        synthetic_surface.surface_type = PRC_TYPE_SURF_Cylinder;
        cylinder.tag = PRC_TYPE_SURF_Cylinder;
        synthetic_surface.surf_cylinder = &cylinder;
        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = 1;
        cylinder.parameterization.u_param_coeff_a = 1;
        cylinder.parameterization.v_param_coeff_a = 1;
        cylinder.parameterization.u_param_coeff_b = 0;
        cylinder.parameterization.v_param_coeff_b = 0;
        cylinder.parameterization.swap_uv = 0;
        cylinder.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        cylinder.parameterization.surface_domain.max_uv.y = 2 * PRC_PI;
        cylinder.parameterization.surface_domain.min_uv.x = 0;
        cylinder.parameterization.surface_domain.min_uv.y = 0;

        code = prc_construct_loop_from_iso_curves(ctx, face, &synthetic_face,
            0, 0, compressed_data);
        if (code != 0)
        {
            if (code < 0)
                prc_error(ctx, code, "Failed to construct loop in prc_tessellate_compressed_face\n");
            goto free_loops;
        }

        /* From the loop we need to get the parameters of the cylinder so
           that we can determine the transformation as well the radius */
        code = prc_get_cylinder_data_from_iso_curves(ctx, synthetic_face.loops,
            &cylinder.radius, &cylinder.transform, &cylinder.has_transform, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_cylinder_data_from_iso_curves for compressed ISO cylinder\n");
            goto free_loops;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for compressed ISO cylinder\n");
            goto free_loops;
        }

        break;
    }

    case PRC_HCG_IsoTorus:
    {
        /* is_major_radius TRUE indicates if the first serialized circle defines
           the major radius. */
        prc_hcg_iso_torus *hcg_iso_torus = &topo_face->hcg_iso_torus;
        prc_content_compressed_face *face = &hcg_iso_torus->face;
        prc_surf_torus torus = { 0 };
        uint8_t is_an_iso_face = face->is_an_iso_face;

        free_loops = 1;
        if (!is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "ISO face is an Analytical face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        synthetic_surface.surface_type = PRC_TYPE_SURF_Torus;
        torus.tag = PRC_TYPE_SURF_Torus;
        synthetic_surface.surf_torus = &torus;
        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = 1;
        torus.parameterization.u_param_coeff_a = 1;
        torus.parameterization.v_param_coeff_a = 1;
        torus.parameterization.u_param_coeff_b = 0;
        torus.parameterization.v_param_coeff_b = 0;
        torus.parameterization.swap_uv = 0;
        torus.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        torus.parameterization.surface_domain.max_uv.y = 2 * PRC_PI;
        torus.parameterization.surface_domain.min_uv.x = 0;
        torus.parameterization.surface_domain.min_uv.y = 0;

        /* hcg_iso_torus->is_major_radius is true if first curve is the major
           radius */
        code = prc_construct_loop_from_iso_curves(ctx, face, &synthetic_face,
                                                  1, hcg_iso_torus->is_major_radius,
                                                  compressed_data);
        if (code != 0)
        {
            if (code < 0)
                prc_error(ctx, code, "Failed to construct loop in prc_tessellate_compressed_face\n");
            goto free_loops;
        }

        /* From the loop we need to get the parameters of the torus so
            that we can determine the transformation as well the major and minor
            radius */
        code = prc_get_torus_data_from_iso_curves(ctx, synthetic_face.loops,
            hcg_iso_torus->is_major_radius, &torus.major_radius,
            &torus.minor_radius, &torus.transform, &torus.has_transform,
            compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_torus_data_from_iso_curves for compressed ISO torus\n");
            goto free_loops;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for compressed ISO torus\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_IsoSphere:
    {
        prc_hcg_iso_sphere *hcg_iso_sphere = &topo_face->hcg_iso_sphere;
        prc_content_compressed_face *face = &hcg_iso_sphere->face;
        prc_surf_sphere sphere = { 0 };
        uint8_t is_an_iso_face = face->is_an_iso_face;

        free_loops = 1;
        if (!is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "ISO face is an Analytical face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        synthetic_surface.surface_type = PRC_TYPE_SURF_Sphere;
        sphere.tag = PRC_TYPE_SURF_Sphere;
        synthetic_surface.surf_sphere = &sphere;
        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = 1;
        sphere.parameterization.u_param_coeff_a = 1;
        sphere.parameterization.v_param_coeff_a = 1;
        sphere.parameterization.u_param_coeff_b = 0;
        sphere.parameterization.v_param_coeff_b = 0;
        sphere.parameterization.swap_uv = 0;
        sphere.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        sphere.parameterization.surface_domain.max_uv.y = PRC_PI / 2;
        sphere.parameterization.surface_domain.min_uv.x = 0;
        sphere.parameterization.surface_domain.min_uv.y = -PRC_PI / 2;

        code = prc_construct_loop_from_iso_curves(ctx, face, &synthetic_face,
            0, 0, compressed_data);
        if (code != 0)
        {
            if (code < 0)
                prc_error(ctx, code, "Failed to construct loop in prc_tessellate_compressed_face\n");
            goto free_loops;
        }

        /* From the loop we need to get the parameters of the sphere so
            that we can determine the transformation as well the radius */
        code = prc_get_sphere_data_from_iso_curves(ctx, synthetic_face.loops,
            &sphere.radius, &sphere.transform, &sphere.has_transform, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_sphere_data_from_iso_curves for compressed ISO sphere\n");
            goto free_loops;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for compressed ISO sphere\n");
            goto free_loops;
        }

        break;
    }

    case PRC_HCG_IsoCone:
    {
        prc_hcg_iso_cone *hcg_iso_cone = &topo_face->hcg_iso_cone;
        prc_content_compressed_face *face = &hcg_iso_cone->face;
        prc_surf_cone cone = { 0 };
        uint8_t is_an_iso_face = face->is_an_iso_face;

        free_loops = 1;
        if (!is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "ISO face is an Analytical face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        synthetic_surface.surface_type = PRC_TYPE_SURF_Cone;
        cone.tag = PRC_TYPE_SURF_Cone;
        synthetic_surface.surf_cone = &cone;
        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = 1;
        cone.parameterization.u_param_coeff_a = 1;
        cone.parameterization.v_param_coeff_a = 1;
        cone.parameterization.u_param_coeff_b = 0;
        cone.parameterization.v_param_coeff_b = 0;
        cone.parameterization.swap_uv = 0;
        cone.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        cone.parameterization.surface_domain.max_uv.y = 12345;
        cone.parameterization.surface_domain.min_uv.x = 0;
        cone.parameterization.surface_domain.min_uv.y = -12345;

        code = prc_construct_loop_from_iso_curves(ctx, face, &synthetic_face,
            0, 0, compressed_data);
        if (code != 0)
        {
            if (code < 0)
                prc_error(ctx, code, "Failed to construct loop in prc_tessellate_compressed_face\n");
            goto free_loops;
        }

        /* From the loop we need to get the parameters of the cone so
            that we can determine the transformation as well the radius and semi-angle */
        code = prc_get_cone_data_from_iso_curves(ctx, synthetic_face.loops,
            &cone.radius, &cone.semi_angle, &cone.transform, &cone.has_transform,
            compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_get_cone_data_from_iso_curves for compressed ISO cone\n");
            goto free_loops;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for compressed ISO cone\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_AnaPlane:
    {
        prc_hcg_ana_plane hcg_ana_plane = topo_face->hcg_ana_plane;
        double x_unit_plane_normal = hcg_ana_plane.x;
        double y_unit_plane_normal = hcg_ana_plane.y;
        uint8_t positive_z = hcg_ana_plane.positive_z; /* True if z normal is > 0.0 */
        prc_content_compressed_face *face = &hcg_ana_plane.face;
        uint8_t orientation_surface_with_shell = face->orientation_surface_with_shell;
        uint8_t is_an_iso_face = face->is_an_iso_face;
        prc_surf_plane plane = { 0 };

        free_loops = 1;
        if (is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic plane face is an ISO face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        prc_content_compressed_ana_face *ana_face = &face->ana_face;

        /* Now we need to build a synthetic uncompressed plane with loops */
        uint32_t num_loop = 0;

        synthetic_surface.surface_type = PRC_TYPE_SURF_Plane;
        synthetic_surface.surf_plane = &plane;

        plane.domain.max_uv.x = 1245;
        plane.domain.max_uv.y = 1245;
        plane.domain.min_uv.x = -1245;
        plane.domain.min_uv.y = -1245;

        plane.tag = PRC_TYPE_SURF_Plane;

        plane.u_parameter_coeff_a = 1.0;
        plane.u_parameter_coeff_b = 0.0;
        plane.v_parameter_coeff_a = 1.0;
        plane.v_parameter_coeff_b = 0.0;

        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = ana_face->trim_loop_count;
        synthetic_face.hull_if_loops_degenerate = 1;

        /* The plane is stored as its unit normal alone; its origin is the
           first vertex of the loop (ISO 14739-1, PRC_HCG_AnaPlane), so the
           loops are read first. Without this the plane lay through the
           origin with normal +z whatever the file said: a face at z = -5
           was drawn at z = 0, and a tilted face flat in the xy plane. */
        if (!ana_face->is_trimmed || ana_face->trim_loop_count == 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic plane face has no loop to place it in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }
        wire_data = (prc_exact_geom_wire_data *)prc_calloc(ctx,
            ana_face->trim_loop_count, sizeof(prc_exact_geom_wire_data));
        if (wire_data == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for wire_data in prc_tessellate_compressed_face\n");
            return PRC_ERROR_MEMORY;
        }
        code = prc_convert_ana_loops_to_std_loops(ctx, &synthetic_face,
            ana_face, compressed_data, wire_data);
        if (code < 0 || wire_data[0].number_of_points == 0)
        {
            if (code >= 0)
            {
                code = PRC_ERROR_PARSE;
                prc_error(ctx, code, "Analytic plane face loop has no vertex in prc_tessellate_compressed_face\n");
            }
            else
                prc_error(ctx, code, "Failed in prc_convert_ana_loops_to_std_loops\n");
            for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
                prc_free(ctx, wire_data[i].points);
            prc_free(ctx, wire_data);
            goto free_loops;
        }
        {
            prc_vec3 origin = wire_data[0].points[0];
            prc_vec3 z_basis, x_basis, y_basis;
            prc_vec3 arb_vec = { 1.0, 0.0, 0.0 };
            double zz = 1.0 - x_unit_plane_normal * x_unit_plane_normal - y_unit_plane_normal * y_unit_plane_normal;
            double len;

            z_basis.x = x_unit_plane_normal;
            z_basis.y = y_unit_plane_normal;
            z_basis.z = zz > 0.0 ? sqrt(zz) : 0.0;
            if (!positive_z)
                z_basis.z = -z_basis.z;
            len = sqrt(z_basis.x * z_basis.x + z_basis.y * z_basis.y + z_basis.z * z_basis.z);
            if (len > 1e-9)
            {
                z_basis.x /= len;
                z_basis.y /= len;
                z_basis.z /= len;
            }
            else
            {
                z_basis.x = 0.0;
                z_basis.y = 0.0;
                z_basis.z = 1.0;
            }

            /* Any x and y that complete a right-handed frame: the plane's
               own parameterization has no preferred direction in the file. */
            if (fabs(z_basis.x) > 0.9)
            {
                arb_vec.x = 0.0;
                arb_vec.y = 1.0;
            }
            prc_vec_cross(arb_vec, z_basis, &x_basis);
            len = sqrt(x_basis.x * x_basis.x + x_basis.y * x_basis.y + x_basis.z * x_basis.z);
            x_basis.x /= len;
            x_basis.y /= len;
            x_basis.z /= len;
            prc_vec_cross(z_basis, x_basis, &y_basis);

            plane.transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
            plane.transform.translation = origin;
            plane.transform.rotation[0] = x_basis;
            plane.transform.rotation[1] = y_basis;
            plane.transform.scale = 1.0;
        }
        for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
            prc_free(ctx, wire_data[i].points);
        prc_free(ctx, wire_data);
        wire_data = NULL;

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_AnaPlane\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_AnaCylinder:
    {
        prc_hcg_ana_cylinder hcg_ana_cylinder = topo_face->hcg_ana_cylinder;
        prc_vec3 point_on_axis, cylinder_axis_direction;
        prc_content_compressed_face *face = &hcg_ana_cylinder.face;
        uint8_t orientation_surface_with_shell = face->orientation_surface_with_shell;
        uint8_t is_an_iso_face = face->is_an_iso_face;
        prc_surf_cylinder cylinder = { 0 };
        prc_vec3 curve_points[ANA_CURVE_SAMPLE];

        free_loops = 1;
        if (is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic plane face is an ISO face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        prc_content_compressed_ana_face *ana_face = &face->ana_face;

        /* Now we need to build a synthetic uncompressed torus with loops */
        uint32_t num_loop = 0;

        synthetic_surface.surface_type = PRC_TYPE_SURF_Cylinder;
        cylinder.tag = PRC_TYPE_SURF_Cylinder;
        synthetic_surface.surf_cylinder = &cylinder;
        prc_get_compressed_point(ctx, &hcg_ana_cylinder.point, &point_on_axis);
        prc_get_compressed_point(ctx, &hcg_ana_cylinder.direction, &cylinder_axis_direction);

        /* The radius of the cylinder is found by looking at the curves
           and obtain an average radius when projected onto the axis */
        cylinder.parameterization.u_param_coeff_a = 1;
        cylinder.parameterization.v_param_coeff_a = 1;
        cylinder.parameterization.u_param_coeff_b = 0;
        cylinder.parameterization.v_param_coeff_b = 0;
        cylinder.parameterization.swap_uv = 0;
        cylinder.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        cylinder.parameterization.surface_domain.max_uv.y = 2 * PRC_PI;
        cylinder.parameterization.surface_domain.min_uv.x = 0;
        cylinder.parameterization.surface_domain.min_uv.y = 0;

        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = ana_face->trim_loop_count;

        /* Compute translation and rotation data to get map from a z-axis
           to the point_on_axis, cylinder_axis_direction form (this will be
           encoded).  Also compute the inverse of this, so that we can apply
           this to the curve data points to figure out the radius. We only sample
           one curve at 4 points to get an idea of the radius. */
        prc_vec3 z_basis = cylinder_axis_direction;

        // Normalize z_basis
        double len_z = sqrt(z_basis.x * z_basis.x + z_basis.y * z_basis.y + z_basis.z * z_basis.z);
        if (len_z > 1e-9)
        {
            z_basis.x /= len_z;
            z_basis.y /= len_z;
            z_basis.z /= len_z;
        }
        else
        {
            z_basis.x = 0.0;
            z_basis.y = 0.0;
            z_basis.z = 1.0;
        }

        // Find an arbitrary non-collinear vector to cross with z_basis to find x_basis
        prc_vec3 arb_vec = { 1.0, 0.0, 0.0 };
        if (fabs(z_basis.x) > 0.9)
        {
            arb_vec.x = 0.0; arb_vec.y = 1.0; arb_vec.z = 0.0;
        }

        prc_vec3 x_basis, y_basis;
        // x_basis = arb_vec X z_basis
        prc_vec_cross(arb_vec, z_basis, &x_basis);
        double len_x = sqrt(x_basis.x * x_basis.x + x_basis.y * x_basis.y + x_basis.z * x_basis.z);
        x_basis.x /= len_x;
        x_basis.y /= len_x;
        x_basis.z /= len_x;

        // y_basis = z_basis X x_basis
        prc_vec_cross(z_basis, x_basis, &y_basis);

        // Populate the standard geometry transformation matrix (Canonical -> Model Space)
        // matching the matrix format expected by prc_exact_geom_set_transform
        cylinder.has_transform = 1;
        cylinder.transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
        cylinder.transform.translation = point_on_axis;

        // Populate the 2-vector rotation matrix array (X and Y basis vectors)
        cylinder.transform.rotation[0] = x_basis;
        cylinder.transform.rotation[1] = y_basis;
        cylinder.transform.scale = 1.0;

        /* =================================================================
           POPULATE THE INVERSE TRANSFORMATION (Model Space -> Canonical Z-Axis)
           ================================================================= */
        prc_trans_3d inv_transform = { 0 };
        inv_transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
        inv_transform.scale = 1.0;

        // 1. Inverse Rotation: Transpose of the forward rotation matrix
        // Row 0 of R^T is Column 0 of R (which is x_basis)
        inv_transform.rotation[0].x = x_basis.x;
        inv_transform.rotation[0].y = y_basis.x;
        inv_transform.rotation[0].z = z_basis.x;

        // Row 1 of R^T is Column 1 of R (which is y_basis)
        inv_transform.rotation[1].x = x_basis.y;
        inv_transform.rotation[1].y = y_basis.y;
        inv_transform.rotation[1].z = z_basis.y;

        // 2. Inverse Translation: T_inv = -R^T * point_on_axis
        inv_transform.translation.x = -(point_on_axis.x * x_basis.x + point_on_axis.y * x_basis.y + point_on_axis.z * x_basis.z);
        inv_transform.translation.y = -(point_on_axis.x * y_basis.x + point_on_axis.y * y_basis.y + point_on_axis.z * y_basis.z);
        inv_transform.translation.z = -(point_on_axis.x * z_basis.x + point_on_axis.y * z_basis.y + point_on_axis.z * z_basis.z);

        // 3. Generate the 4x4 inverse matrix
        prc_exact_geom_transform inv_geom_matrix;
        prc_exact_geom_set_transform(ctx, &inv_geom_matrix, &inv_transform);

        /* Now the trimming data */
        if (ana_face->is_trimmed)
        {
            wire_data = (prc_exact_geom_wire_data *)prc_calloc(ctx,
                ana_face->trim_loop_count, sizeof(prc_exact_geom_wire_data));
            if (wire_data == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for wire_data in prc_tessellate_compressed_face\n");
                return PRC_ERROR_MEMORY;
            }
            code = prc_convert_ana_loops_to_std_loops(ctx, &synthetic_face,
                ana_face, compressed_data, wire_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_convert_ana_loops_to_std_loops\n");
                goto free_loops;
            }
            /* Take the data in wire_data, apply the transform to get us to
               our cylinder at the z-axis and then compute the mean of the
               sample distance from the z axis to get the radius just use
               loop 0 */
            uint32_t num_samples = wire_data[0].number_of_points;
            double radius_sum = 0.0;
            for (uint32_t i = 0; i < num_samples; ++i)
            {
                prc_vec3 transformed_point;
                prc_vec3 point = wire_data[0].points[i];
                /* TODO Apply the inverse transform to get to the z-axis cylinder */

                // Apply inverse rotation
                transformed_point = prc_exact_geom_apply_transform(ctx, &inv_geom_matrix, point);

                /* The radius is the distance from the z-axis (x=0,y=0) */
                double radius = sqrt(transformed_point.x * transformed_point.x + transformed_point.y * transformed_point.y);
                radius_sum += radius;
            }
            cylinder.radius = radius_sum / num_samples;
            for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
            {
                prc_free(ctx, wire_data[i].points);
            }
            prc_free(ctx, wire_data);
        }
        else
        {
            /* If the face is not trimmed, this is an error because the cylinder
              must have trimming data to define its extent. */
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic cylinder face is not trimmed in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_AnaPlane\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_AnaTorus:
    {
        prc_hcg_ana_torus hcg_ana_torus = topo_face->hcg_ana_torus;
        prc_vec3 torus_center, x_axis, y_axis;
        prc_content_compressed_face *face = &hcg_ana_torus.face;
        uint8_t orientation_surface_with_shell = face->orientation_surface_with_shell;
        uint8_t is_an_iso_face = face->is_an_iso_face;
        prc_surf_torus torus = { 0 };

        free_loops = 1;
        if (is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic plane face is an ISO face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        prc_content_compressed_ana_face *ana_face = &face->ana_face;

        /* Now we need to build a synthetic uncompressed torus with loops */
        uint32_t num_loop = 0;

        synthetic_surface.surface_type = PRC_TYPE_SURF_Torus;
        torus.tag = PRC_TYPE_SURF_Torus;
        synthetic_surface.surf_torus = &torus;
        prc_get_compressed_point(ctx, &hcg_ana_torus.center, &torus_center);
        prc_get_compressed_point(ctx, &hcg_ana_torus.x_axis, &x_axis);
        y_axis = hcg_ana_torus.y_axis;

        torus.major_radius = prc_vec_length_sqrt(x_axis);
        torus.minor_radius = prc_vec_length_sqrt(y_axis);

        /* Normalize x_axis and y_axis to form the local orthonormal rotation frame */
        prc_vec3 x_basis = x_axis;
        prc_vec3 y_basis = y_axis;
        prc_vec3 z_basis;

        if (prc_vec_normalize_sqrt(&x_basis) < 0)
        {
            x_basis.x = 1.0; x_basis.y = 0.0; x_basis.z = 0.0;
        }
        if (prc_vec_normalize_sqrt(&y_basis) < 0)
        {
            y_basis.x = 0.0; y_basis.y = 1.0; y_basis.z = 0.0;
        }

        /* Re-orthogonalize y_basis via z_basis = x_basis x y_basis so the frame is strictly right-handed */
        prc_vec_cross(x_basis, y_basis, &z_basis);
        if (prc_vec_normalize_sqrt(&z_basis) < 0)
        {
            z_basis.x = 0.0; z_basis.y = 0.0; z_basis.z = 1.0;
        }
        prc_vec_cross(z_basis, x_basis, &y_basis);

        const double eps = 1e-12;
        if (prc_vec_length_sqrt(torus_center) < eps &&
            fabs(x_basis.x - 1.0) < eps && fabs(x_basis.y) < eps && fabs(x_basis.z) < eps &&
            fabs(y_basis.x) < eps && fabs(y_basis.y - 1.0) < eps && fabs(y_basis.z) < eps)
        {
            torus.has_transform = 0;
            torus.transform.behavior = 0;
            torus.exact_geom_transform.is_identity = 1;
        }
        else
        {
            torus.has_transform = 1;
            torus.transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
            torus.transform.translation = torus_center;
            torus.transform.rotation[0] = x_basis;
            torus.transform.rotation[1] = y_basis;
            torus.transform.scale = 1.0;
        }

        torus.parameterization.u_param_coeff_a = 1;
        torus.parameterization.v_param_coeff_a = 1;
        torus.parameterization.u_param_coeff_b = 0;
        torus.parameterization.v_param_coeff_b = 0;
        torus.parameterization.swap_uv = 0;
        torus.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        torus.parameterization.surface_domain.max_uv.y = 2 * PRC_PI;
        torus.parameterization.surface_domain.min_uv.x = 0;
        torus.parameterization.surface_domain.min_uv.y = 0;

        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = ana_face->trim_loop_count;

        /* Now the trimming data */
        if (ana_face->is_trimmed)
        {
            code = prc_convert_ana_loops_to_std_loops(ctx, &synthetic_face,
                ana_face, compressed_data, NULL);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_convert_ana_loops_to_std_loops\n");
                goto free_loops;
            }
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_AnaPlane\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_AnaSphere:
    {
        prc_hcg_ana_sphere hcg_ana_sphere = topo_face->hcg_ana_sphere;
        prc_vec3 sphere_center;
        prc_content_compressed_face *face = &hcg_ana_sphere.face;
        uint8_t orientation_surface_with_shell = face->orientation_surface_with_shell;
        uint8_t is_an_iso_face = face->is_an_iso_face;
        prc_surf_sphere sphere = { 0 };
        prc_vec3 curve_points[ANA_CURVE_SAMPLE];

        free_loops = 1;
        if (is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic face is an ISO face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        prc_content_compressed_ana_face *ana_face = &face->ana_face;

        /* Now we need to build a synthetic uncompressed torus with loops */
        uint32_t num_loop = 0;

        synthetic_surface.surface_type = PRC_TYPE_SURF_Sphere;
        sphere.tag = PRC_TYPE_SURF_Sphere;
        synthetic_surface.surf_sphere = &sphere;
        prc_get_compressed_point(ctx, &hcg_ana_sphere.sphere_center, &sphere_center);

        /* The radius of the sphere is found by looking at the first point of
           the curve and getting its distance from the center */
        sphere.parameterization.u_param_coeff_a = 1;
        sphere.parameterization.v_param_coeff_a = 1;
        sphere.parameterization.u_param_coeff_b = 0;
        sphere.parameterization.v_param_coeff_b = 0;
        sphere.parameterization.swap_uv = 0;
        sphere.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        sphere.parameterization.surface_domain.max_uv.y = PRC_HALF_PI;
        sphere.parameterization.surface_domain.min_uv.x = 0;
        sphere.parameterization.surface_domain.min_uv.y = -PRC_HALF_PI;

        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = ana_face->trim_loop_count;

        /* If the center is anything other than [0, 0, 0] then we need
           to add a translation here */
        if (prc_vec_length_sqrt(sphere_center) > 1e-9)
        {
            sphere.has_transform = 1;
            sphere.transform.behavior = PRC_TRANSFORMATION_Translate;
            sphere.transform.translation = sphere_center;
        }
        else
        {
            sphere.has_transform = 0;
        }

        /* Now the trimming data */
        if (ana_face->is_trimmed)
        {
            wire_data = (prc_exact_geom_wire_data *)prc_calloc(ctx,
                ana_face->trim_loop_count, sizeof(prc_exact_geom_wire_data));
            if (wire_data == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for wire_data in prc_tessellate_compressed_face\n");
                return PRC_ERROR_MEMORY;
            }
            code = prc_convert_ana_loops_to_std_loops(ctx, &synthetic_face,
                ana_face, compressed_data, wire_data);
            if (code < 0)
            {
                for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
                {
                    prc_free(ctx, wire_data[i].points);
                }
                prc_free(ctx, wire_data);
                prc_error(ctx, code, "Failed in prc_convert_ana_loops_to_std_loops\n");
                goto free_loops;
            }

            /* Just the first point to compute the radius */
            prc_vec3 diff;
            prc_vec_sub(wire_data[0].points[0], sphere_center, &diff);
            sphere.radius = prc_vec_length_sqrt(diff);

            for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
            {
                prc_free(ctx, wire_data[i].points);
            }
            prc_free(ctx, wire_data);
        }
        else
        {
            /* If the face is not trimmed, this is an error because the cylinder
              must have trimming data to define its extent. */
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic cylinder face is not trimmed in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_AnaPlane\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_AnaCone:
    {
        prc_hcg_ana_cone hcg_ana_cone = topo_face->hcg_ana_cone;
        prc_vec3 axis_point, apex_point;
        prc_content_compressed_face *face = &hcg_ana_cone.face;
        uint8_t orientation_surface_with_shell = face->orientation_surface_with_shell;
        uint8_t is_an_iso_face = face->is_an_iso_face;
        prc_surf_cone cone = { 0 };
        prc_vec3 curve_points[ANA_CURVE_SAMPLE];

        free_loops = 1;
        if (is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic face is an ISO face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        prc_content_compressed_ana_face *ana_face = &face->ana_face;

        synthetic_surface.surface_type = PRC_TYPE_SURF_Cone;
        cone.tag = PRC_TYPE_SURF_Cone;
        synthetic_surface.surf_cone = &cone;
        prc_get_compressed_point(ctx, &hcg_ana_cone.axis_point, &axis_point);
        prc_get_compressed_point(ctx, &hcg_ana_cone.apex_point, &apex_point);

        cone.parameterization.u_param_coeff_a = 1;
        cone.parameterization.v_param_coeff_a = 1;
        cone.parameterization.u_param_coeff_b = 0;
        cone.parameterization.v_param_coeff_b = 0;
        cone.parameterization.swap_uv = 0;
        cone.parameterization.surface_domain.max_uv.x = 2 * PRC_PI;
        cone.parameterization.surface_domain.max_uv.y = 1245;
        cone.parameterization.surface_domain.min_uv.x = 0;
        cone.parameterization.surface_domain.min_uv.y = -1245;

        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = ana_face->trim_loop_count;

        /* =================================================================
           1. COMPUTE FORWARD TRANSFORMATION BASIS VECTORS
           ================================================================= */
        prc_vec3 z_basis;
        prc_vec_sub(apex_point, axis_point, &z_basis);
        double len_z = sqrt(z_basis.x * z_basis.x + z_basis.y * z_basis.y + z_basis.z * z_basis.z);
        if (len_z > 1e-9)
        {
            z_basis.x /= len_z;
            z_basis.y /= len_z;
            z_basis.z /= len_z;
        }
        else
        {
            z_basis.x = 0.0; z_basis.y = 0.0; z_basis.z = 1.0;
        }

        prc_vec3 arb_vec = { 1.0, 0.0, 0.0 };
        if (fabs(z_basis.x) > 0.9)
        {
            arb_vec.x = 0.0; arb_vec.y = 1.0; arb_vec.z = 0.0;
        }

        prc_vec3 x_basis, y_basis;
        prc_vec_cross(arb_vec, z_basis, &x_basis);
        double len_x = sqrt(x_basis.x * x_basis.x + x_basis.y * x_basis.y + x_basis.z * x_basis.z);
        x_basis.x /= len_x; x_basis.y /= len_x; x_basis.z /= len_x;

        prc_vec_cross(z_basis, x_basis, &y_basis);

        /* Forward transform mapping Canonical space -> Model space */
        cone.has_transform = 1;
        cone.transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
        cone.transform.translation = axis_point;
        cone.transform.rotation[0] = x_basis;
        cone.transform.rotation[1] = y_basis;
        cone.transform.scale = 1.0;

        if (prc_exact_geom_set_transform(ctx, &cone.exact_geom_transform, &cone.transform) < 0)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "Failed forward transform generation for cone\n");
            return PRC_ERROR_INTERNAL;
        }

        /* =================================================================
           2. BUILD INVERSE MATRIX SYSTEM (Model space -> Canonical space)
           ================================================================= */
        prc_trans_3d inv_transform = { 0 };
        inv_transform.behavior = PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Rotate;
        inv_transform.scale = 1.0;

        inv_transform.rotation[0].x = x_basis.x;
        inv_transform.rotation[0].y = y_basis.x;
        inv_transform.rotation[0].z = z_basis.x;

        inv_transform.rotation[1].x = x_basis.y;
        inv_transform.rotation[1].y = y_basis.y;
        inv_transform.rotation[1].z = z_basis.y;

        inv_transform.translation.x = -(axis_point.x * x_basis.x + axis_point.y * x_basis.y + axis_point.z * x_basis.z);
        inv_transform.translation.y = -(axis_point.x * y_basis.x + axis_point.y * y_basis.y + axis_point.z * y_basis.z);
        inv_transform.translation.z = -(axis_point.x * z_basis.x + axis_point.y * z_basis.y + axis_point.z * z_basis.z);

        prc_exact_geom_transform inv_geom_matrix;
        prc_exact_geom_set_transform(ctx, &inv_geom_matrix, &inv_transform);

        /* =================================================================
           3. RESOLVE CONE PARAMETERS USING THE STRIP LOOP AND APEX COORDS
           ================================================================= */
        if (ana_face->is_trimmed)
        {
            wire_data = (prc_exact_geom_wire_data *)prc_calloc(ctx,
                ana_face->trim_loop_count, sizeof(prc_exact_geom_wire_data));
            if (wire_data == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate memory for wire_data in prc_tessellate_compressed_face\n");
                return PRC_ERROR_MEMORY;
            }
            code = prc_convert_ana_loops_to_std_loops(ctx, &synthetic_face,
                ana_face, compressed_data, wire_data);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_convert_ana_loops_to_std_loops\n");
                goto free_loops;
            }

            /* Find the one with the largest radius */
            uint32_t loop_index = 0;
            uint32_t num_samples = wire_data[0].number_of_points;
            double best_max_r = -1.0;

            for (uint32_t i = 0; i < ana_face->trim_loop_count; i++)
            {
                if (wire_data[i].number_of_points < 2)
                    continue;

                double loop_max_r = 0.0;
                for (uint32_t j = 0; j < wire_data[i].number_of_points; j++)
                {
                    prc_vec3 canonical_pt = prc_exact_geom_apply_transform(ctx,
                        &inv_geom_matrix, wire_data[i].points[j]);
                    double r = sqrt(canonical_pt.x * canonical_pt.x + canonical_pt.y * canonical_pt.y);
                    if (r > loop_max_r)
                        loop_max_r = r;
                }

                if (loop_max_r > best_max_r)
                {
                    best_max_r = loop_max_r;
                    loop_index = i;
                    num_samples = wire_data[i].number_of_points;
                }
            }

            if (num_samples >= 2)
            {
                /* A. Project the global model space apex point into canonical space */
                prc_vec3 canonical_apex = prc_exact_geom_apply_transform(ctx,
                    &inv_geom_matrix, apex_point);
                double v_apex = canonical_apex.z;

                /* B. Compute average radius and height from the un-collapsed boundary circle */
                double r_sum = 0.0;
                double v_sum = 0.0;

                for (uint32_t i = 0; i < num_samples; ++i)
                {
                    prc_vec3 canonical_pt = prc_exact_geom_apply_transform(ctx,
                        &inv_geom_matrix, wire_data[loop_index].points[i]);
                    r_sum += sqrt(canonical_pt.x * canonical_pt.x + canonical_pt.y * canonical_pt.y);
                    v_sum += canonical_pt.z;
                }
                double r_sample = r_sum / (double)num_samples;
                double v_sample = v_sum / (double)num_samples;

                /* C. Calculate properties cleanly using the apex height offset distance */
                double dv = v_sample - v_apex;
                if (fabs(dv) > 1e-9)
                {
                    double tan_alpha = r_sample / dv;
                    cone.semi_angle = atan(tan_alpha);
                    cone.radius = r_sample - (v_sample * tan_alpha);
                }
                else
                {
                    /* Fallback to cylinder geometry if loops flatten entirely */
                    cone.radius = r_sample;
                    cone.semi_angle = 0.0;
                }
            }
            else
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Insufficient trimming loop samples to resolve cone coefficients\n");
                for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
                {
                    prc_free(ctx, wire_data[i].points);
                }
                prc_free(ctx, wire_data);
                return PRC_ERROR_PARSE;
            }

            for (uint32_t i = 0; i < ana_face->trim_loop_count; ++i)
            {
                prc_free(ctx, wire_data[i].points);
            }
            prc_free(ctx, wire_data);
        }
        else
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic cone face is not trimmed in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index,
            &synthetic_face, face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_AnaCone\n");
            goto free_loops;
        }
        break;
    }

    case PRC_HCG_IsoNURBS:
    {
        prc_hcg_iso_nurbs hcg_iso_nurbs = topo_face->hcg_iso_nurbs;
        uint8_t orientation_surface_with_shell = hcg_iso_nurbs.orientation_surface_with_shell;
        uint8_t orientation_curve_with_surface = hcg_iso_nurbs.orientation_loop_with_surface;
        uint8_t *sense_array = hcg_iso_nurbs.sense_array;
        prc_compressed_nurbs *compressed_nurbs = &hcg_iso_nurbs.surface;
        prc_surf_nurbs nurbs = { 0 };
        double nurbs_tolerance = compressed_data->tolerance / 5.0;
        uint8_t whole_surface = 0;

        /* First just do the nurbs conversion then we have the curve insanity */
        code = prc_create_nurbs_from_compressed_nurbs(ctx, compressed_nurbs,
            &nurbs, nurbs_tolerance);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_create_nurbs_from_compressed_nurbs\n");
            return code;
        }

        /* Give this face's circles and lines their ends, and build the sides
           of its surface, before any later face references them. Faces are
           tessellated in the order they are stored, and a reference is always
           to a curve stored earlier */
        code = prc_fill_iso_nurbs_trim_curve_ends(ctx, &topo_face->hcg_iso_nurbs,
            &nurbs, compressed_data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_fill_iso_nurbs_trim_curve_ends\n");
            goto free_iso_nurbs;
        }
        code = prc_build_iso_nurbs_boundary_curves(ctx, &topo_face->hcg_iso_nurbs, &nurbs);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_build_iso_nurbs_boundary_curves\n");
            goto free_iso_nurbs;
        }

        synthetic_surface.surface_type = PRC_TYPE_SURF_NURBS;
        synthetic_surface.surf_nurbs = &nurbs;
        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.hull_if_loops_degenerate = 0;

        /* A face whose curves are its surface's own sides is the whole surface,
           drawn untrimmed. Otherwise it is trimmed by one loop of its four curves */
        code = prc_iso_nurbs_face_is_whole_surface(ctx, &topo_face->hcg_iso_nurbs, &nurbs,
            compressed_data, &whole_surface);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_iso_nurbs_face_is_whole_surface\n");
            goto free_iso_nurbs;
        }
        if (whole_surface)
        {
            synthetic_face.number_of_loops = 0;
            synthetic_face.loops = NULL;
        }
        else
        {
            code = prc_build_iso_nurbs_loop(ctx, &topo_face->hcg_iso_nurbs, &synthetic_face,
                compressed_data);
            free_loops = 1;
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_build_iso_nurbs_loop\n");
                goto free_iso_nurbs;
            }
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_IsoNURBS\n");

    free_iso_nurbs:
        prc_free(ctx, nurbs.p);
        prc_free(ctx, nurbs.knot_vector_u);
        prc_free(ctx, nurbs.knot_vector_v);
        break;
    }

    case PRC_HCG_AnaNURBS:
    {
        /* Convert to a non-compressed nurbs */
        prc_hcg_ana_nurbs hcg_ana_nurbs = topo_face->hcg_ana_nurbs;
        prc_content_compressed_face *face = &hcg_ana_nurbs.face;
        uint8_t orientation_surface_with_shell = face->orientation_surface_with_shell;
        uint8_t is_an_iso_face = face->is_an_iso_face;
        prc_surf_nurbs nurbs = { 0 };
        prc_vec3 curve_points[ANA_CURVE_SAMPLE];
        double nurbs_tolerance = compressed_data->tolerance / 5.0;

        free_loops = 1;
        if (is_an_iso_face)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Analytic face is an ISO face in prc_tessellate_compressed_face\n");
            return PRC_ERROR_PARSE;
        }

        prc_content_compressed_ana_face *ana_face = &face->ana_face;

        synthetic_surface.surface_type = PRC_TYPE_SURF_NURBS;
        synthetic_surface.surf_nurbs = &nurbs;
        synthetic_face.hull_if_loops_degenerate = 0; /* Disable this for now. Adobe does do some type of hull though */

        code = prc_create_nurbs_from_compressed_nurbs(ctx,
            &hcg_ana_nurbs.compressed_surface, &nurbs, nurbs_tolerance);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_create_nurbs_from_compressed_nurbs\n");
            goto free_loops;
        }

        synthetic_face.has_tolerance = 0;
        synthetic_face.surface_geometry.is_referenced = 0;
        synthetic_face.surface_geometry.surface = synthetic_surface;
        synthetic_face.is_trimmed = 0;
        synthetic_face.tag = PRC_TYPE_TOPO_Face;
        synthetic_face.index_of_outer_loop = -1;
        synthetic_face.number_of_loops = ana_face->trim_loop_count;

        /* Now the trimming data */
        if (ana_face->is_trimmed)
        {
            code = prc_convert_ana_loops_to_std_loops(ctx, &synthetic_face,
                ana_face, compressed_data, NULL);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_convert_ana_loops_to_std_loops\n");
                goto free_nurbs;
            }
        }

        code = prc_tessellate_surface(ctx, data, shell_index, face_index, &synthetic_face,
            face->orientation_surface_with_shell, NULL, NULL);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_tessellate_surface for PRC_HCG_AnaPlane\n");
            goto free_nurbs;
        }

    free_nurbs:
        if (nurbs.p != NULL)
        {
            prc_free(ctx, nurbs.p);
            nurbs.p = NULL;
        }
        if (nurbs.knot_vector_u != NULL)
        {
            prc_free(ctx, nurbs.knot_vector_u);
            nurbs.knot_vector_u = NULL;
        }
        if (nurbs.knot_vector_v != NULL)
        {
            prc_free(ctx, nurbs.knot_vector_v);
            nurbs.knot_vector_v = NULL;
        }

        break;
    }

    case PRC_HCG_AnaGenericFace:
    {
        prc_hcg_ana_generic_face hcg_ana_generic_face = topo_face->hcg_ana_generic_face;
        break;
    }
    default:
        /* topo_face->tag is what this switch dispatches on; `entity_type`
           named nothing in this scope and only compiled because the old
           prc_error macro discarded its arguments without evaluating them. */
        prc_error(ctx, PRC_ERROR_PARSE,
            "Unknown entity type in prc_tessellate_compressed_face: %u\n",
            (unsigned)topo_face->tag);
        return PRC_ERROR_PARSE;
    }

free_loops:
    if (free_loops)
    {
        if (synthetic_face.number_of_loops > 0 && synthetic_face.loops != NULL)
        {
            uint32_t j, k;

            for (j = 0; j < synthetic_face.number_of_loops; j++)
            {
                prc_ptr_topology *loop = &synthetic_face.loops[j];
                if (loop != NULL)
                {
                    if (loop->topo != NULL)
                    {
                        if (loop->topo->topo_loop != NULL)
                        {
                            uint32_t num_coedges = loop->topo->topo_loop->number_of_coedges;
                            for (k = 0; k < num_coedges; k++)
                            {
                                prc_ptr_topology *next_coedge = &loop->topo->topo_loop->coedge[k].next_coedge;
                                if (next_coedge->topo != NULL)
                                {
                                    if (next_coedge->topo->topo_coedge != NULL)
                                    {
                                        if (next_coedge->topo->topo_coedge->ptr_topology.topo != NULL)
                                        {
                                            if (next_coedge->topo->topo_coedge->ptr_topology.topo->topo_single_wire_compress != NULL)
                                            {
                                                /* Check for deduced curve case (iso curve 3 and 4 only) */
                                                if (next_coedge->topo->topo_coedge->ptr_topology.topo->topo_single_wire_compress->ref_or_compressed_curve.is_deduced_curve)
                                                {
                                                    prc_free(ctx, next_coedge->topo->topo_coedge->ptr_topology.topo->topo_single_wire_compress->ref_or_compressed_curve.compressed_curve);
                                                }
                                                prc_free(ctx, next_coedge->topo->topo_coedge->ptr_topology.topo->topo_single_wire_compress);
                                            }
                                            prc_free(ctx, next_coedge->topo->topo_coedge->ptr_topology.topo);
                                        }
                                        prc_free(ctx, next_coedge->topo->topo_coedge);
                                    }
                                    prc_free(ctx, next_coedge->topo);
                                }
                            }
                            prc_free(ctx, loop->topo->topo_loop->coedge);
                            prc_free(ctx, loop->topo->topo_loop);
                        }
                        prc_free(ctx, loop->topo);
                    }
                }
            }
            prc_free(ctx, synthetic_face.loops);
        }
    }
    return code;
}
