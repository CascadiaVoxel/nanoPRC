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

/* Methods to create wire and tessellation structures from exact geometry */

#include "prc_tessellation_exact_geom.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

/* The numbers of one quality level. PRC_API_QUALITY_EXACT keeps the numbers that were fixed #defines before
   the quality setting (prc_api_set_exact_geom_quality) existed, so its output is what it was: every field
   that FAST and MEDIUM add is 0 (off) for it. The arguments are the ones that differ between the levels. */
#define PRC_EXACT_GEOM_PARAMS(curve_samples_, curve_rel, surf_samples, ana_init, tol_rel, floor_rel,\
                              trim_depth, clip, width_k, narrow, stitch)\
    {\
        (curve_samples_), 1e-1, (curve_rel), /* curve_samples, curve_precision, curve_precision_rel */\
        (surf_samples), 1e-4, 1024, /* surface_samples, surface_precision, surface_max_samples */\
        (ana_init), /* initial_samples_cap */\
        (tol_rel), (floor_rel), /* surface_tolerance_rel, surface_tolerance_floor_rel */\
        (width_k), (narrow), /* grid_width_cells, grid_narrow_to_loops */\
        1e-2, 128, /* cylinder */\
        1e-2, 128, /* cone */\
        1e-2, 128, /* sphere */\
        1e-2, 128, /* torus */\
        1e-2, 128, /* cylindrical */\
        1e-1, 128, /* extrusion */\
        1e-1, 128, /* ruled */\
        1e-1, 128, /* revolution */\
        1e-2, 4, /* plane */\
        1e-4, 1024, /* nurbs */\
        (trim_depth), /* trim_boundary_max_depth */\
        (clip), /* trim_boundary_exact_clip */\
        (stitch), /* trim_boundary_stitch */\
        3, /* curved_loop_max_depth */\
        12 /* curved_edge_split_max_depth */\
    }

/* Indexed by prc_api_quality: FAST, MEDIUM, EXACT */
static const prc_exact_geom_params prc_exact_geom_params_table[3] =
{
    /* FAST: curves 16 samples to 1e-3 of the body's diagonal; surfaces start from 8 samples and are refined
       to 1e-2 of the face's diagonal (not finer than 1e-4 of the body's); a trimmed face's grid is narrowed
       to its loops and given 4 cells across its mean width; the trim boundary is split once, cut exactly,
       and stitched to the loops */
    PRC_EXACT_GEOM_PARAMS(16, 1e-3, 8, 8, 1e-2, 1e-4, 1, 1, 4, 1, 1),
    /* MEDIUM: as FAST, with 32 curve samples to 2e-4, surfaces from 16 samples refined to 3e-3 (not finer
       than 5e-5) */
    PRC_EXACT_GEOM_PARAMS(32, 2e-4, 16, 16, 3e-3, 5e-5, 1, 1, 4, 1, 1),
    /* EXACT: what it was before the quality setting */
    PRC_EXACT_GEOM_PARAMS(32, 0.0, 32, 0, 0.0, 0.0, 7, 0, 0, 0, 0)
};

const prc_exact_geom_params *
prc_exact_geom_params_of_level(int quality_level)
{
    if (quality_level < 0 || quality_level > 2)
        quality_level = 0;
    return &prc_exact_geom_params_table[quality_level];
}

const prc_exact_geom_params *
prc_exact_geom_params_for(const prc_context *ctx)
{
    return prc_exact_geom_params_of_level(ctx != NULL ? (int)ctx->exact_geom_quality : 0);
}

double
prc_exact_geom_curve_precision(const prc_context *ctx)
{
    const prc_exact_geom_params *qp = prc_exact_geom_params_for(ctx);

    if (ctx != NULL && qp->curve_precision_rel > 0.0 && ctx->exact_geom_body_diagonal > 0.0)
        return qp->curve_precision_rel * ctx->exact_geom_body_diagonal;
    return qp->curve_precision;
}

uint32_t
prc_exact_geom_curve_max_samples(const prc_context *ctx)
{
    return prc_exact_geom_params_for(ctx)->curve_precision_rel > 0.0 ? 256u : 0u;
}

/* The diagonal of the box that holds a body: for a B-rep, the bounding box it carries; for a compressed
   B-rep, the box of the vertices it stores (a stored vertex has a bit count). 0 if there is none or it
   has no extent, in which case the levels that are relative to it use their absolute numbers. */
double
prc_exact_geom_body_diagonal(const prc_topo *topo)
{
    double lo[3], hi[3], d = 0.0;
    uint32_t i, n = 0;
    int a;

    if (topo == NULL)
        return 0.0;
    if (topo->tag == PRC_TYPE_TOPO_BrepData && topo->topo_brep_data != NULL)
    {
        const prc_bounding_box *bb = &topo->topo_brep_data->bounding_box;

        lo[0] = bb->minimum_corner.x; lo[1] = bb->minimum_corner.y; lo[2] = bb->minimum_corner.z;
        hi[0] = bb->maximum_corner.x; hi[1] = bb->maximum_corner.y; hi[2] = bb->maximum_corner.z;
        n = 1;
    }
    else if (topo->tag == PRC_TYPE_TOPO_BrepDataCompress && topo->topo_brep_data_compress != NULL &&
        topo->topo_brep_data_compress->ref_data != NULL)
    {
        const prc_nano_brep_compressed_data *rd = topo->topo_brep_data_compress->ref_data;
        uint32_t count = rd->current_vertex_index < rd->vertices_capacity ? rd->current_vertex_index : rd->vertices_capacity;

        for (i = 0; rd->vertices != NULL && i < count; i++)
        {
            const prc_compressed_point *cp = &rd->vertices[i].point_data;
            double c[3];

            if (cp->uNbBits == 0)
                continue;
            c[0] = cp->point.x; c[1] = cp->point.y; c[2] = cp->point.z;
            for (a = 0; a < 3; a++)
            {
                if (n == 0 || c[a] < lo[a]) lo[a] = c[a];
                if (n == 0 || c[a] > hi[a]) hi[a] = c[a];
            }
            n++;
        }
    }
    if (n == 0)
        return 0.0;
    for (a = 0; a < 3; a++)
    {
        if (!(hi[a] >= lo[a]))
            return 0.0;
        d += (hi[a] - lo[a]) * (hi[a] - lo[a]);
    }
    d = sqrt(d);
    return (d > 0.0 && d < 1e300) ? d : 0.0;
}

int
prc_get_surface_data(prc_context *ctx, prc_type_surf *surface,
                     prc_surface_sampling_info *sampling_info)
{
    prc_uv_parameterization params;
    prc_domain domain;
    uint8_t has_transform = 0;
    prc_trans_3d *prc_trans = NULL;
    prc_exact_geom_transform *exact_geom_trans = NULL;
    int code;
    const prc_exact_geom_params *qp = prc_exact_geom_params_for(ctx);

    /* Initialize parameters to quiet compiler */
    memset(&params, 0, sizeof(prc_uv_parameterization));

    switch (surface->surface_type)
    {
        case PRC_TYPE_SURF_Cone:
        {
            prc_surf_cone *cone = surface->surf_cone;
            params = cone->parameterization;
            has_transform = cone->has_transform;
            prc_trans = &cone->transform;
            exact_geom_trans = &cone->exact_geom_transform;

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = 2;

            sampling_info->u_periodic = params.swap_uv ? 0 : 1;
            sampling_info->v_periodic = params.swap_uv ? 1 : 0;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = params.swap_uv ? 0 : 1;
            sampling_info->u_period = params.swap_uv ? 0.0 : 2.0 * PRC_PI;
            sampling_info->v_period = params.swap_uv ? 2.0 * PRC_PI : 0.0;
            sampling_info->precision_u = qp->cone_precision;
            sampling_info->precision_v = qp->surface_precision;
            sampling_info->max_samples_u = qp->cone_max_samples;
            sampling_info->max_samples_v = 2;
            if (params.swap_uv)
            {
                sampling_info->u_linear = 1;
                sampling_info->v_linear = 0;
                sampling_info->num_samples_u = 2;
                sampling_info->num_samples_v = qp->surface_samples;
                sampling_info->precision_u = qp->surface_precision;
                sampling_info->precision_v = qp->cone_precision;
                sampling_info->max_samples_u = 2;
                sampling_info->max_samples_v = qp->cone_max_samples;
            }
            break;
        }
        case PRC_TYPE_SURF_Cylinder:
        {
            prc_surf_cylinder *cylinder = surface->surf_cylinder;
            params = cylinder->parameterization;
            has_transform = cylinder->has_transform;
            prc_trans = &cylinder->transform;
            exact_geom_trans = &cylinder->exact_geom_transform;

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = 2;
            sampling_info->u_periodic = params.swap_uv ? 0 : 1;
            sampling_info->v_periodic = params.swap_uv ? 1 : 0;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = params.swap_uv ? 0 : 1;
            sampling_info->u_period = params.swap_uv ? 0.0 : 2.0 * PRC_PI;
            sampling_info->v_period = params.swap_uv ? 2.0 * PRC_PI : 0.0;
            sampling_info->precision_u = qp->cylinder_precision;
            sampling_info->precision_v = qp->surface_precision;
            sampling_info->max_samples_u = qp->cylinder_max_samples;
            sampling_info->max_samples_v = 2;
            if (params.swap_uv)
            {
                sampling_info->u_linear = 1;
                sampling_info->v_linear = 0;
                sampling_info->num_samples_u = 2;
                sampling_info->num_samples_v = qp->surface_samples;
                sampling_info->precision_u = qp->surface_precision;
                sampling_info->precision_v = qp->cylinder_precision;
                sampling_info->max_samples_u = 2;
                sampling_info->max_samples_v = qp->cylinder_max_samples;
            }
            break;
        }
        case PRC_TYPE_SURF_Blend01:
        {
            prc_surf_blend01 *blend = surface->surf_blend01;
            curve_func center_eval_func = NULL;
            void *center_params = NULL;
            double center_min_u = 0.0, center_max_u = 0.0;

            has_transform = blend->has_transform;
            prc_trans = &blend->transform;
            exact_geom_trans = &blend->exact_geom_transform;

            /* u is the angle around the pipe; v is the center curve parameter */
            code = prc_get_curve_eval_func(ctx, &blend->center_curve, &center_eval_func,
                &center_params, &center_min_u, &center_max_u);
            if (code < 0)
            {
                prc_error(ctx, code, "Invalid center curve type in prc_get_surface_data (Blend01)\n");
                return code;
            }

            /* The surface's own u and v domain is used as stored, whatever the curves' ranges are: where v
               lies beyond a curve's range the evaluator holds that curve at its end point (this is what
               Adobe Acrobat draws, Datalogics' blenddom files, 13 December 2026). Only a domain that is
               empty or is not given in the order of the evaluator (swap_uv) falls back to a full turn in u
               and the centre curve's range in v */
            if (blend->parameterization.swap_uv == 0 &&
                blend->parameterization.surface_domain.max_uv.x > blend->parameterization.surface_domain.min_uv.x &&
                blend->parameterization.surface_domain.max_uv.y > blend->parameterization.surface_domain.min_uv.y)
            {
                domain = blend->parameterization.surface_domain;
            }
            else
            {
                domain.min_uv.x = 0.0;
                domain.max_uv.x = 2.0 * PRC_PI;
                domain.min_uv.y = center_min_u;
                domain.max_uv.y = center_max_u;
            }

            /* Past the end of every one of its curves a section is held where it was at that end, so the
               surface has no area there: v is kept to the range the curves cover together, which is the
               picture of the whole stored domain without sampling the part that is empty */
            {
                curve_func range_eval_func = NULL;
                void *range_params = NULL;
                double v_lo = center_min_u, v_hi = center_max_u, c_min = 0.0, c_max = 0.0;

                if (prc_get_curve_eval_func(ctx, &blend->origin_curve, &range_eval_func,
                        &range_params, &c_min, &c_max) >= 0)
                {
                    if (c_min < v_lo) v_lo = c_min;
                    if (c_max > v_hi) v_hi = c_max;
                    if (!blend->tangent_curve.is_referenced && blend->tangent_curve.curve_type != PRC_TYPE_ROOT)
                    {
                        if (prc_get_curve_eval_func(ctx, &blend->tangent_curve, &range_eval_func,
                                &range_params, &c_min, &c_max) >= 0)
                        {
                            if (c_min < v_lo) v_lo = c_min;
                            if (c_max > v_hi) v_hi = c_max;
                        }
                        else
                        {
                            v_lo = -1e300;
                            v_hi = 1e300;
                        }
                    }
                    if (v_lo < v_hi && domain.min_uv.y < v_hi && domain.max_uv.y > v_lo)
                    {
                        if (domain.min_uv.y < v_lo) domain.min_uv.y = v_lo;
                        if (domain.max_uv.y > v_hi) domain.max_uv.y = v_hi;
                    }
                }
            }

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = qp->surface_samples;
            sampling_info->u_periodic = 1;
            sampling_info->v_periodic = 0;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = 0;
            sampling_info->u_period = 2.0 * PRC_PI;
            sampling_info->v_period = 0;
            sampling_info->precision_u = qp->surface_precision;
            sampling_info->precision_v = qp->surface_precision;
            sampling_info->max_samples_u = qp->surface_max_samples;
            sampling_info->max_samples_v = qp->surface_max_samples;
            break;
        }
        case PRC_TYPE_SURF_Blend02:
        {
            prc_surf_blend02 *blend = surface->surf_blend02;
            curve_func center_eval_func = NULL;
            void *center_params = NULL;
            double center_min_u = 0.0, center_max_u = 0.0;

            has_transform = blend->has_transform;
            prc_trans = &blend->transform;
            exact_geom_trans = &blend->exact_geom_transform;

            /* u is the center curve parameter; v's range depends on parameterization_type */
            code = prc_get_curve_eval_func(ctx, &blend->center_curve, &center_eval_func,
                &center_params, &center_min_u, &center_max_u);
            if (code < 0)
            {
                prc_error(ctx, code, "Invalid center curve type in prc_get_surface_data (Blend02)\n");
                return code;
            }

            domain.min_uv.x = center_min_u;
            domain.max_uv.x = center_max_u;
            domain.min_uv.y = 0.0;
            domain.max_uv.y = (blend->parameterization_type == 0) ? 1.0 : 2.0 * PRC_PI;

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = qp->surface_samples;
            sampling_info->u_periodic = 0;
            sampling_info->v_periodic = 0;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = 0;
            sampling_info->u_period = 0;
            sampling_info->v_period = 0;
            sampling_info->precision_u = qp->surface_precision;
            sampling_info->precision_v = qp->surface_precision;
            sampling_info->max_samples_u = qp->surface_max_samples;
            sampling_info->max_samples_v = qp->surface_max_samples;
            break;
        }
        case PRC_TYPE_SURF_Blend03:
        {   
            prc_surf_blend03 *blend = surface->surf_blend03;
            params = blend->parameterization;
            has_transform = blend->has_transform;
            prc_trans = &blend->transform;
            exact_geom_trans = &blend->exact_geom_transform;

            /* The domain in u runs from the first parameter to the last, so there must be one */
            if (blend->number_of_elements == 0 || blend->parameters == NULL)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "A Blend03 surface with no elements has no domain\n");
                return PRC_ERROR_PARSE;
            }

            domain.min_uv.x = blend->parameters[0];
            domain.max_uv.x = blend->parameters[blend->number_of_elements - 1];
            domain.min_uv.y = blend->trim_v_min;
            domain.max_uv.y = blend->trim_v_max;

            if (domain.min_uv.y >= domain.max_uv.y)
            {
                domain.min_uv.y = 0;
                domain.max_uv.y = 1;
            }

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = qp->surface_samples;
            sampling_info->u_periodic = 0;
            sampling_info->v_periodic = 0;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = 0;
            sampling_info->u_period = 0;
            sampling_info->v_period = 0;
            sampling_info->precision_u = qp->surface_precision;
            sampling_info->precision_v = qp->surface_precision;
            sampling_info->max_samples_u = qp->surface_max_samples;
            sampling_info->max_samples_v = qp->surface_max_samples;

            break;
        }
        case PRC_TYPE_SURF_NURBS:
        {
            prc_surf_nurbs *nurbs = surface->surf_nurbs;

            /* Valid parameter range excludes the clamped end knot multiplicities */
            domain.min_uv.x = nurbs->knot_vector_u[nurbs->du];
            domain.max_uv.x = nurbs->knot_vector_u[nurbs->highest_index_of_knots_u - nurbs->du];
            domain.min_uv.y = nurbs->knot_vector_v[nurbs->dv];
            domain.max_uv.y = nurbs->knot_vector_v[nurbs->highest_index_of_knots_v - nurbs->dv];

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = qp->surface_samples;
            sampling_info->u_periodic = 0;
            sampling_info->v_periodic = 0;
            sampling_info->u_linear = (nurbs->du <= 1) ? 1 : 0;
            sampling_info->v_linear = (nurbs->dv <= 1) ? 1 : 0;
            sampling_info->u_period = 0;
            sampling_info->v_period = 0;
            /* A surface that closes on itself wraps: its period is the whole domain */
            if (prc_nurbs_surface_is_closed(ctx, nurbs, 0))
            {
                sampling_info->u_periodic = 1;
                sampling_info->u_period = domain.max_uv.x - domain.min_uv.x;
            }
            if (prc_nurbs_surface_is_closed(ctx, nurbs, 1))
            {
                sampling_info->v_periodic = 1;
                sampling_info->v_period = domain.max_uv.y - domain.min_uv.y;
            }
            sampling_info->precision_u = qp->nurbs_precision;
            sampling_info->precision_v = qp->nurbs_precision;
            sampling_info->max_samples_u = qp->nurbs_max_samples;
            sampling_info->max_samples_v = qp->nurbs_max_samples;
            break;
        }

        case PRC_TYPE_SURF_Transform:
        {
            prc_surf_transform *transform = surface->surf_transform;
            prc_surface_sampling_info base_sampling_info = { 0 };
            params = transform->parameterization;

            has_transform = transform->has_transform;
            prc_trans = &transform->transform;
            exact_geom_trans = &transform->exact_geom_transform;

            /* The implicit parameterization matches the base surface's UV domain */
            if (transform->base_surface.is_referenced)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid base surface case in prc_get_surface_data (Transform)\n");
                return PRC_ERROR_INTERNAL;
            }

            code = prc_get_surface_data(ctx, &transform->base_surface.surface, &base_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_surface_data for Transform base surface\n");
                return code;
            }

            *sampling_info = base_sampling_info;
            sampling_info->start_u = params.surface_domain.min_uv.x;
            sampling_info->start_v = params.surface_domain.min_uv.y;
            sampling_info->end_u = params.surface_domain.max_uv.x;
            sampling_info->end_v = params.surface_domain.max_uv.y;
            break;
        }

        case PRC_TYPE_SURF_Cylindrical:
        {
            prc_surf_cylindrical *cylindrical = surface->surf_cylindrical;
            params = cylindrical->parameterization;
            has_transform = cylindrical->has_transform;
            prc_trans = &cylindrical->transform;
            exact_geom_trans = &cylindrical->exact_geom_transform;

            sampling_info->num_samples_u = qp->cylindrical_max_samples;
            sampling_info->num_samples_v = qp->cylindrical_max_samples;
            sampling_info->u_periodic = 0;
            sampling_info->v_periodic = 0;
            sampling_info->u_linear = 1;
            sampling_info->v_linear = 1;
            sampling_info->u_period = 0;
            sampling_info->v_period = 0;
            sampling_info->precision_u = qp->cylindrical_precision;
            sampling_info->precision_v = qp->cylindrical_precision;
            break;
        }
        case PRC_TYPE_SURF_Offset:
        {
            prc_surf_offset *offset = surface->surf_offset;
            prc_surface_sampling_info base_sampling_info = { 0 };
            params = offset->parameterization;

            has_transform = offset->has_transform;
            prc_trans = &offset->transform;
            exact_geom_trans = &offset->exact_geom_transform;

            /* The implicit parameterization matches the base surface's UV domain */
            if (offset->base_surface.is_referenced)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL, "Invalid base surface case in prc_get_surface_data (Offset)\n");
                return PRC_ERROR_INTERNAL;
            }

            code = prc_get_surface_data(ctx, &offset->base_surface.surface, &base_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_surface_data for Offset base surface\n");
                return code;
            }

            *sampling_info = base_sampling_info;
            sampling_info->start_u = params.surface_domain.min_uv.x;
            sampling_info->start_v = params.surface_domain.min_uv.y;
            sampling_info->end_u = params.surface_domain.max_uv.x;
            sampling_info->end_v = params.surface_domain.max_uv.y;
            break;
        }
        case PRC_TYPE_SURF_Pipe:
        {
            /* Currenntly not supported */
            prc_surf_pipe *pipe = surface->surf_pipe;
            params = pipe->parameterization;
            has_transform = pipe->has_transform;
            prc_trans = &pipe->transform;
            exact_geom_trans = &pipe->exact_geom_transform;
            break;
        }
        case PRC_TYPE_SURF_Plane:
        {
            /* This one does not have the has_transform bit*/
            prc_surf_plane *plane = surface->surf_plane;
            domain = plane->domain;
            has_transform = 1; /* Always has a transform */
            prc_trans = &plane->transform;
            exact_geom_trans = &plane->exact_geom_transform;
            sampling_info->num_samples_u = qp->plane_max_samples;
            sampling_info->num_samples_v = qp->plane_max_samples;
            sampling_info->u_periodic = 0;
            sampling_info->v_periodic = 0;
            sampling_info->u_linear = 1;
            sampling_info->v_linear = 1;
            sampling_info->u_period = 0;
            sampling_info->v_period = 0;
            sampling_info->precision_u = qp->plane_precision;
            sampling_info->precision_v = qp->plane_precision;
            break;
        }
        case PRC_TYPE_SURF_Ruled:
        {
            prc_surf_ruled *ruled = surface->surf_ruled;
            params = ruled->parameterization;
            has_transform = ruled->has_transform;
            prc_trans = &ruled->transform;
            exact_geom_trans = &ruled->exact_geom_transform;
            prc_curve_sampling_info curve_sampling_info;

            code = prc_get_curve_sample_info(ctx, &ruled->first_curve, &curve_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_curve_sample_info for Extrusion base curve\n");
                return code;
            }

            sampling_info->start_u = 0;
            sampling_info->start_v = curve_sampling_info.start;
            sampling_info->end_u = 1;
            sampling_info->end_v = curve_sampling_info.end;

            {
                uint8_t curve_periodic = 0;
                double curve_period = 0.0;

                prc_get_curve_periodicity(ctx, &ruled->first_curve, &curve_periodic, &curve_period);

                /* u runs along the ruling, a straight line between the two
                   curves; v runs along the curves. Without these the sample
                   counts stayed zero and the grid asked for a 0 x 0 allocation. */
                sampling_info->num_samples_u = qp->ruled_max_samples;
                sampling_info->num_samples_v = qp->ruled_max_samples;
                sampling_info->u_periodic = params.swap_uv ? curve_periodic : 0;
                sampling_info->v_periodic = params.swap_uv ? 0 : curve_periodic;
                sampling_info->u_linear = params.swap_uv ? 0 : 1;
                sampling_info->v_linear = params.swap_uv ? 1 : 0;
                sampling_info->u_period = params.swap_uv ? curve_period : 0.0;
                sampling_info->v_period = params.swap_uv ? 0.0 : curve_period;
                sampling_info->precision_u = qp->ruled_precision;
                sampling_info->precision_v = qp->ruled_precision;
            }
            break;
        }

        case PRC_TYPE_SURF_Sphere:
        {
            prc_surf_sphere *sphere = surface->surf_sphere;
            params = sphere->parameterization;
            has_transform = sphere->has_transform;
            prc_trans = &sphere->transform;
            exact_geom_trans = &sphere->exact_geom_transform;
            sampling_info->num_samples_u = qp->sphere_max_samples;
            sampling_info->num_samples_v = qp->sphere_max_samples;
            sampling_info->u_periodic = 1;
            sampling_info->v_periodic = 1;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = 0;
            sampling_info->u_period = 2.0 * PRC_PI;
            sampling_info->v_period = 2.0 * PRC_PI;
            sampling_info->precision_u = qp->sphere_precision;
            sampling_info->precision_v = qp->sphere_precision;
            break;
        }
        case PRC_TYPE_SURF_Revolution:
        {
            prc_surf_revolution *revolution = surface->surf_revolution;
            uint8_t curve_periodic = 0;
            double curve_period = 0.0;
            prc_curve_sampling_info curve_sampling_info;

            params = revolution->parameterization;
            has_transform = revolution->has_transform;
            prc_trans = &revolution->transform;
            exact_geom_trans = &revolution->exact_geom_transform;

            code = prc_get_curve_sample_info(ctx, &revolution->base_curve, &curve_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_curve_sample_info for Extrusion base curve\n");
                return code;
            }

            /* Goes with v unless swapped */
            prc_get_curve_periodicity(ctx, &revolution->base_curve,
                &curve_periodic, &curve_period);

            /* u is 0 to 2pi  v is base curve */
            domain.min_uv.x = 0;
            domain.max_uv.x = 2 * PRC_PI;
            domain.min_uv.y = curve_sampling_info.start;
            domain.max_uv.y = curve_sampling_info.end;

            /* TODO Finish the period here */
            sampling_info->num_samples_u = qp->revolution_max_samples;
            sampling_info->num_samples_v = qp->revolution_max_samples;

            /* This is a tricky one in terms of the period */
            sampling_info->u_periodic = params.swap_uv ? curve_periodic : 1;
            sampling_info->v_periodic = params.swap_uv ? 1 : curve_periodic;
            sampling_info->u_linear = params.swap_uv ? 0 : 1;
            sampling_info->v_linear = params.swap_uv ? 1 : 0;
            sampling_info->u_period = params.swap_uv ? 2.0 * PRC_PI : curve_period;
            sampling_info->v_period = params.swap_uv ? curve_period : 2.0 * PRC_PI;
            sampling_info->precision_u = qp->revolution_precision;
            sampling_info->precision_v = qp->revolution_precision;
            break;
        }
        case PRC_TYPE_SURF_Extrusion:
        {
            prc_surf_extrusion *extrusion = surface->surf_extrusion;
            params = extrusion->parameterization;
            has_transform = extrusion->has_transform;
            uint8_t curve_periodic = 0;
            double curve_period = 0.0;
            prc_curve_sampling_info curve_sampling_info;

            prc_trans = &extrusion->transform;
            exact_geom_trans = &extrusion->exact_geom_transform;

            prc_get_curve_periodicity(ctx, &extrusion->base_curve,
                &curve_periodic, &curve_period);

            code = prc_get_curve_sample_info(ctx, &extrusion->base_curve, &curve_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_curve_sample_info for Extrusion base curve\n");
                return code;
            }

            domain.min_uv.x = curve_sampling_info.start;
            domain.max_uv.x = curve_sampling_info.end;
            domain.min_uv.y = extrusion->parameterization.surface_domain.min_uv.y;
            domain.max_uv.y = extrusion->parameterization.surface_domain.max_uv.y;

            sampling_info->num_samples_u = qp->extrusion_max_samples;
            sampling_info->num_samples_v = qp->extrusion_max_samples;

            sampling_info->u_periodic = params.swap_uv ? 0 : curve_periodic;
            sampling_info->v_periodic = params.swap_uv ? curve_periodic : 0;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = params.swap_uv ? 0 : 1;
            sampling_info->u_period = params.swap_uv ? 0.0 : curve_period;
            sampling_info->v_period = params.swap_uv ? curve_period : 0.0;

            sampling_info->precision_u = qp->extrusion_precision;
            sampling_info->precision_v = qp->extrusion_precision;
            break;
        }
        case PRC_TYPE_SURF_FromCurves:
        {
            prc_surf_fromcurves *from_curves = surface->surf_fromcurves;
            uint8_t curve1_periodic, curve2_periodic;
            double curve1_period, curve2_period;
            prc_curve_sampling_info curve1_sampling_info = { 0 };
            prc_curve_sampling_info curve2_sampling_info = { 0 };

            params = from_curves->parameterization;
            has_transform = from_curves->has_transform;
            prc_trans = &from_curves->transform;
            exact_geom_trans = &from_curves->exact_geom_transform;

            prc_get_curve_periodicity(ctx, &from_curves->first_curve,
                &curve1_periodic, &curve1_period);
            prc_get_curve_periodicity(ctx, &from_curves->second_curve,
                &curve2_periodic, &curve2_period);

            /* The range of each curve is what makes the domain, so a curve that cannot be resolved is an error
               and not a domain made of whatever was in the variables */
            code = prc_get_curve_sample_info(ctx, &from_curves->first_curve, &curve1_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_curve_sample_info for the first curve of a surface from curves\n");
                return code;
            }
            code = prc_get_curve_sample_info(ctx, &from_curves->second_curve, &curve2_sampling_info);
            if (code < 0)
            {
                prc_error(ctx, code, "Error in prc_get_curve_sample_info for the second curve of a surface from curves\n");
                return code;
            }

            domain.min_uv.x = curve1_sampling_info.start;
            domain.max_uv.x = curve1_sampling_info.end;
            domain.min_uv.y = curve2_sampling_info.start;
            domain.max_uv.y = curve2_sampling_info.end;

            sampling_info->num_samples_u = qp->surface_samples;
            sampling_info->num_samples_v = qp->surface_samples;
            sampling_info->u_periodic = params.swap_uv ? curve2_periodic : curve1_periodic;
            sampling_info->v_periodic = params.swap_uv ? curve1_periodic : curve2_periodic;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = 0;
            sampling_info->u_period = params.swap_uv ? curve2_period : curve1_period;
            sampling_info->v_period = params.swap_uv ? curve1_period : curve2_period;
            sampling_info->precision_u = qp->surface_precision;
            sampling_info->precision_v = qp->surface_precision;
            sampling_info->max_samples_u = qp->surface_max_samples;
            sampling_info->max_samples_v = qp->surface_max_samples;
            break;
        }
        case PRC_TYPE_SURF_Torus:
        {
            prc_surf_torus *torus = surface->surf_torus;
            params = torus->parameterization;
            has_transform = torus->has_transform;
            prc_trans = &torus->transform;
            exact_geom_trans = &torus->exact_geom_transform;

            sampling_info->num_samples_u = qp->torus_max_samples;
            sampling_info->num_samples_v = qp->torus_max_samples;
            sampling_info->u_periodic = 1;
            sampling_info->v_periodic = 1;
            sampling_info->u_linear = 0;
            sampling_info->v_linear = 0;
            sampling_info->u_period = 2.0 * PRC_PI;
            sampling_info->v_period = 2.0 * PRC_PI;
            sampling_info->precision_u = qp->torus_precision;
            sampling_info->precision_v = qp->torus_precision;
            sampling_info->max_samples_u = qp->torus_max_samples;
            sampling_info->max_samples_v = qp->torus_max_samples;
            break;
        }
        case PRC_TYPE_SURF_Blend04:
        {
            /* UNDEFINED */
            break;
        }
        default:
            return PRC_ERROR_INTERNAL;
    }

    if (qp->initial_samples_cap != 0)
    {
        if (!sampling_info->u_linear && sampling_info->num_samples_u > qp->initial_samples_cap)
            sampling_info->num_samples_u = qp->initial_samples_cap;
        if (!sampling_info->v_linear && sampling_info->num_samples_v > qp->initial_samples_cap)
            sampling_info->num_samples_v = qp->initial_samples_cap;
    }

    if (has_transform && prc_trans != NULL && exact_geom_trans != NULL)
    {
        code = prc_exact_geom_set_transform(ctx, exact_geom_trans, prc_trans);
        if (code < 0)
        {
            return code;
        }
    }
    else if (exact_geom_trans != NULL)
    {
        exact_geom_trans->is_identity = 1;
    }

    if (surface->surface_type == PRC_TYPE_SURF_Plane || surface->surface_type == PRC_TYPE_SURF_NURBS ||
        surface->surface_type == PRC_TYPE_SURF_Blend01 || surface->surface_type == PRC_TYPE_SURF_Blend02 ||
        surface->surface_type == PRC_TYPE_SURF_FromCurves)
    {
        sampling_info->start_u = domain.min_uv.x;
        sampling_info->start_v = domain.min_uv.y;
        sampling_info->end_u = domain.max_uv.x;
        sampling_info->end_v = domain.max_uv.y;
    }
    else
    {
        sampling_info->start_u = params.surface_domain.min_uv.x;
        sampling_info->start_v = params.surface_domain.min_uv.y;
        sampling_info->end_u = params.surface_domain.max_uv.x;
        sampling_info->end_v = params.surface_domain.max_uv.y;

        if (params.swap_uv)
        {
            double temp = sampling_info->start_u;
            sampling_info->start_u = sampling_info->start_v;
            sampling_info->start_v = temp;
            temp = sampling_info->end_u;
            sampling_info->end_u = sampling_info->end_v;
            sampling_info->end_v = temp;
        }
    }
    return 0;
}

/* The first connex of a brep, or NULL if it is stored elsewhere, missing, or not a connex. What a file points
   at has to be checked by its tag before it is read as that type. */
static prc_topo_connex *
prc_brep_first_connex(prc_topo_brep_data *brep_data)
{
    prc_topo *topo;

    if (brep_data == NULL || brep_data->number_of_connex == 0 || brep_data->connex == NULL ||
        brep_data->connex[0].is_stored)
        return NULL;
    topo = brep_data->connex[0].topo;
    if (topo == NULL || topo->tag != PRC_TYPE_TOPO_Connex)
        return NULL;
    return topo->topo_connex;
}

/* The index-th shell of a connex, or NULL on the same terms */
static prc_topo_shell *
prc_connex_shell_at(prc_topo_connex *connex, uint32_t index)
{
    prc_topo *topo;

    if (connex == NULL || connex->shells == NULL || index >= connex->number_of_shells ||
        connex->shells[index].is_stored)
        return NULL;
    topo = connex->shells[index].topo;
    if (topo == NULL || topo->tag != PRC_TYPE_TOPO_Shell)
        return NULL;
    return topo->topo_shell;
}

static uint32_t
prc_count_faces_in_shell(prc_context *ctx, prc_topo_shell *shell)
{
    if (shell != NULL && shell->tag == PRC_TYPE_TOPO_Shell)
    {
        return shell->number_of_faces;
    }
    return 0;
}

static void
prc_count_shells_faces_in_topo(prc_context *ctx, prc_topo *topo,
    uint32_t *num_shells, uint32_t *num_faces)
{
    *num_shells = 0;
    *num_faces = 0;

    if (topo->tag == PRC_TYPE_TOPO_BrepData)
    {
        prc_topo_brep_data *brep_data = topo->topo_brep_data;
        if (brep_data->number_of_connex > 0)
        {
            /* Do we need to worry about multiple connex here? */
            prc_topo_connex *connex = prc_brep_first_connex(brep_data);

            if (connex != NULL && connex->shells != NULL)
            {
                *num_shells = connex->number_of_shells;
                for (uint32_t i = 0; i < connex->number_of_shells; i++)
                {
                    *num_faces += prc_count_faces_in_shell(ctx, prc_connex_shell_at(connex, i));
                }
            }
        }
    }
    else if (topo->tag == PRC_TYPE_TOPO_BrepDataCompress)
    {
        /* The number of faces in the compressed brep is calculated as the
           number of faces in all of the shells in all of the connex entities.*/
        prc_topo_brep_data_compress *brep_data_comp = topo->topo_brep_data_compress;

        /* One shell for a single connex; for several, every shell of every
           connex, in the order they are stored (see prc_compressed_body_shell) */
        if (brep_data_comp->single_connex_test)
        {
            *num_shells = 1;
        }
        else
        {
            uint32_t c;

            for (c = 0; c < brep_data_comp->multi_connex.number_of_connex; c++)
                *num_shells += brep_data_comp->multi_connex.connex[c].number_of_shells;
        }
        (void)ctx;
        *num_faces = brep_data_comp->number_of_faces;
    }
}

/* The shell_index-th compressed shell of a compressed brep: the single connex's
   shell, or, with several connexes, the shells of all of them in the order
   they are stored. Faces are tessellated in that order, which is also the
   order they were read in, so a reference to a curve always finds it stored
   by an earlier face. NULL if there is no such shell */
static prc_compressed_shell *
prc_compressed_body_shell(prc_topo_brep_data_compress *brep_data_comp, uint32_t shell_index)
{
    uint32_t c;

    if (brep_data_comp->single_connex_test)
        return shell_index == 0 ? &brep_data_comp->single_connex : NULL;

    for (c = 0; c < brep_data_comp->multi_connex.number_of_connex; c++)
    {
        prc_compressed_connex *connex = &brep_data_comp->multi_connex.connex[c];

        if (shell_index < connex->number_of_shells)
            return &connex->shells[shell_index];
        shell_index -= connex->number_of_shells;
    }
    return NULL;
}

static uint32_t
prc_count_wires_in_topo(prc_context *ctx, prc_topo *topo)
{   
    if (topo->tag == PRC_TYPE_TOPO_SingleWireBody)
    {
        prc_topo_single_wire_body *body = topo->topo_single_wire_body;
        /* This one could be referenced... */
        if (body->wire_body.is_stored == 0)
        {
            if (body->wire_body.topo->tag == PRC_TYPE_TOPO_WireEdge)
            {
                return 1;
            }
        }
    }
    else if (topo->tag == PRC_TYPE_TOPO_SingleWireBodyCompress)
    {
        /* I *think* this is never referenced */
        return 1;
    }
    return 0;
}

/* Tessellates the exact geometry of one part, in the coordinates of its
   topological context */
static int
prc_approximate_objects_exact_geom_in_context(prc_context *ctx, prc_api_data data_in, uint32_t *num_tessellations)
{
    prc_data *data = (prc_data *)data_in;
    uint32_t geom_count = data->exact_geom_tess_part_count;
    uint32_t file_index = data->exact_geom_tess_part[geom_count].file_index;
    uint32_t topo_index = data->exact_geom_tess_part[geom_count].topo_context_index;
    uint32_t body_index = data->exact_geom_tess_part[geom_count].body_index;
    int code;
    uint32_t num_shells, num_faces, num_wires;
    uint32_t i, j;

    *num_tessellations = 0;

    /* Lets figure out if we are doing a curve or a triangle tessellation */
    prc_topo *topo = &data->file_struct[file_index].geometry->exact_geometry.topo_contexts[topo_index].bodies[body_index];

    /* Find out how many shells and how many faces we are dealing with here */
    prc_count_shells_faces_in_topo(ctx, topo, &num_shells, &num_faces);
    //num_faces = 3; /* For debug testing */
    num_wires = prc_count_wires_in_topo(ctx, topo);

    /* I *think* we do not have wires AND faces */
    if (num_wires > 0 && num_faces > 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "Error: Found both wires and faces in the same topo. This is not supported.\n");
        return PRC_ERROR_INTERNAL;
    }

    /* If we have faces and shells allocate accordingly. If we have a wire also
       allocate */
    if (num_wires == 1)
    {
        num_faces = 1;
        num_shells = 1;
    }

    if (num_shells == 0)
    {
        return 0; /* Nothing to do */
    }

    /* Allocate shells and faces */
    data->exact_geom_tess_part[geom_count].shells = (prc_exact_geom_shell *)prc_calloc(ctx, num_shells, sizeof(prc_exact_geom_shell));
    if (data->exact_geom_tess_part[geom_count].shells == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of shells in prc_approximate_objects_exact_geom\n");
        return PRC_ERROR_MEMORY;
    }
    data->exact_geom_tess_part[geom_count].number_of_shells = num_shells;
    for (i = 0; i < num_shells; i++)
    {
        uint32_t num_faces_in_shell = 0;

        if (topo->tag == PRC_TYPE_TOPO_BrepData)
        {
            num_faces_in_shell = (num_wires == 1) ? 1 : prc_count_faces_in_shell(ctx, prc_connex_shell_at(prc_brep_first_connex(topo->topo_brep_data), i));
        }
        else if (topo->tag == PRC_TYPE_TOPO_BrepDataCompress)
        {
            prc_compressed_shell *comp_shell = prc_compressed_body_shell(topo->topo_brep_data_compress, i);

            num_faces_in_shell = (comp_shell != NULL) ? comp_shell->number_of_faces : 0;
        }
        else if (topo->tag == PRC_TYPE_TOPO_SingleWireBodyCompress || topo->tag == PRC_TYPE_TOPO_SingleWireBody)
        {
            num_faces_in_shell = 1;
        }
        /* Each shell gets an array of its own faces. It was given the faces of all the shells, which with many
           shells and many faces asked for their product. A shell with no faces has no array. */
        if (num_faces_in_shell == 0)
            continue;
        data->exact_geom_tess_part[geom_count].shells[i].faces = (prc_exact_geom_face *)prc_calloc(ctx, num_faces_in_shell, sizeof(prc_exact_geom_face));
        if (data->exact_geom_tess_part[geom_count].shells[i].faces == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of faces in prc_approximate_objects_exact_geom\n");
            return PRC_ERROR_MEMORY;
        }
        //num_faces_in_shell = num_faces; /* For debug testing */
        data->exact_geom_tess_part[geom_count].shells[i].number_of_faces = num_faces_in_shell;
    }

    /* Now loop on the shells and the faces */
    for (i = 0; i < num_shells; i++)
    {
        for (j = 0; j < data->exact_geom_tess_part[geom_count].shells[i].number_of_faces; j++)
        {
            switch (topo->tag)
            {
            case PRC_TYPE_TOPO_SingleWireBodyCompress:
            {
                /* Single wire should not be storing vertex data I don't believe hence
                   the NULL in the call to prc_sample_compressed_curve_store_in_body */
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_WIRE;
                prc_topo_single_wire_compress *body = topo->topo_single_wire_compress;
                code = prc_sample_compressed_curve_store_in_body(ctx, data, i, j,
                                    &body->compressed_curve, body->curve_tolerance, NULL);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_sample_compressed_curve\n");
                    return code;
                }
                (*num_tessellations)++;
                break;
            }
            case PRC_TYPE_TOPO_SingleWireBody:
            {
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_WIRE;

                prc_topo_single_wire_body *body = topo->topo_single_wire_body;
                if (body->wire_body.is_stored == 1)
                {
                    /* We have to find this one. For now we skip this case */
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }

                /* Get the type of topo that this is. For now we just do wire edge.. */
                switch (body->wire_body.topo->tag)
                {
                case PRC_TYPE_TOPO_WireEdge:
                {
                    prc_topo_wire_edge *wire_edge = body->wire_body.topo->topo_wire_edge;
                    prc_exact_geom_wire_data *wire_data =
                        (prc_exact_geom_wire_data *)prc_calloc(ctx, 1, sizeof(prc_exact_geom_wire_data));
                    if (wire_data == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation failure of wire_data\n");
                        return PRC_ERROR_MEMORY;
                    }
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].wire_data = wire_data;
                    code = prc_sample_curve(ctx, &wire_edge->curve, wire_data);
                    if (code < 0)
                    {
                        /* Clean up wire data */
                        if (wire_data->points != NULL)
                        {
                            prc_free(ctx, wire_data->points);
                            prc_free(ctx, wire_data);
                            data->exact_geom_tess_part[geom_count].shells[i].faces[j].wire_data = NULL;
                        }
                        prc_error(ctx, code, "Failed in prc_sample_curve\n");
                        return code;
                    }

                    (*num_tessellations)++;
                    break;
                }
                default:
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }
                break;
            }
            case PRC_TYPE_TOPO_BrepData:
            {
                /* Lets get all the way to the surface geometry that we need to tessellate */
                /* But we need to handle multiple faces */
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_3D;
                prc_topo_brep_data *brep_data = topo->topo_brep_data;
                uint8_t orientation;

                /* Skip a number of cases as we learn to walk before running */
                if (brep_data->number_of_connex > 1 ||
                    brep_data->number_of_connex == 0)
                {
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }
                /* A connex or shell that is stored elsewhere, missing, or not what its tag says is not read */
                prc_topo_shell *topo_shell = prc_connex_shell_at(prc_brep_first_connex(brep_data), i);

                if (topo_shell == NULL || topo_shell->faces == NULL || j >= topo_shell->number_of_faces)
                {
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }
                if (topo_shell->faces[j].face.is_stored == 1 || topo_shell->faces[j].face.topo == NULL ||
                    topo_shell->faces[j].face.topo->tag != PRC_TYPE_TOPO_Face)
                {
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                    return 0;
                }
                orientation = topo_shell->faces[j].orientation;
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].orientation = orientation;
                prc_topo_face *topo_face = topo_shell->faces[j].face.topo->topo_face;
                prc_topo_context *topo_context = brep_data->connex[0].topo->topo_context; /* Not sure which topo context I should use for loop information */
                ctx->internal.nano_brep_ref_current = topo->brep_ref_data;
                code = prc_tessellate_surface(ctx, data, i, j, topo_face, orientation, topo->brep_ref_data, topo_context);
                ctx->internal.nano_brep_ref_current = NULL;
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_sample_curve\n");
                    return code;
                }
                /* A face can come out with nothing to draw (a region smaller than the cells of a coarse level):
                   an empty face, as for a compressed one below, not an error */
                if (data->exact_geom_tess_part[geom_count].shells[i].faces[j].tess_data == NULL)
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                (*num_tessellations)++;
                break;
            }
            case PRC_TYPE_TOPO_WireEdge:
            case PRC_TYPE_TOPO_Edge:
            case PRC_TYPE_TOPO_CoEdge:
            case PRC_TYPE_TOPO_Loop:
            case PRC_TYPE_TOPO_WireBody:
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                break;

            case PRC_TYPE_TOPO_BrepDataCompress:
            {
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_3D;
                prc_topo_brep_data_compress *brep_data_comp = topo->topo_brep_data_compress;
                uint8_t orientation = 0;
                prc_compressed_face *compressed_face;
                prc_compressed_shell *comp_shell = prc_compressed_body_shell(brep_data_comp, i);

                if (comp_shell == NULL || j >= comp_shell->number_of_faces)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL, "No such compressed face in prc_approximate_objects_exact_geom\n");
                    return PRC_ERROR_INTERNAL;
                }

                data->exact_geom_tess_part[geom_count].shells[i].faces[j].orientation = orientation;
                compressed_face = &comp_shell->faces[j];
                code = prc_tessellate_compressed_face(ctx, data, i, j,
                                    compressed_face, brep_data_comp->ref_data);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_sample_curve\n");
                    return code;
                }
                /* A face can be read without being drawn (an IsoNURBS face is only
                   used for the trim curves of its neighbours, and a face whose
                   loops bound no area is skipped). Mark it as a face with nothing
                   to draw, so the caller gets an empty face instead of an error */
                if (data->exact_geom_tess_part[geom_count].shells[i].faces[j].tess_data == NULL)
                    data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                (*num_tessellations)++;
                break;
            }
            case PRC_TYPE_TOPO_Body:
            case PRC_TYPE_TOPO_Face:
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
                break;

            default:
                data->exact_geom_tess_part[geom_count].shells[i].faces[j].type = PRC_EXACT_GEOM_UNKNOWN;
            }
        }
    }

    return 0;
}

/* Main entry point for tessellation of exact geometry objects. A topological
   context may give a scale (ISO 14739-1 "PRC_TYPE_TOPO_Context": its values
   times the scale are in the part's units, and with no scale none is applied),
   so the tessellation's positions are multiplied by it. Normals keep their
   direction under a uniform scale */
int
prc_approximate_objects_exact_geom(prc_context *ctx, prc_api_data data_in, uint32_t *num_tessellations)
{
    prc_data *data = (prc_data *)data_in;
    prc_exact_geom_tess *part = &data->exact_geom_tess_part[data->exact_geom_tess_part_count];
    prc_topo_context *topo_context =
        &data->file_struct[part->file_index].geometry->exact_geometry.topo_contexts[part->topo_context_index];
    double scale;
    uint32_t i, j, k;
    int code;

    /* From here the quality level is in use: prc_api_set_exact_geom_quality refuses to change it */
    ctx->exact_geom_approximated = 1;

    /* The levels whose tolerances are a fraction of the body's size read it from the context */
    ctx->exact_geom_body_diagonal = prc_exact_geom_body_diagonal(
        &data->file_struct[part->file_index].geometry->exact_geometry.topo_contexts[part->topo_context_index].bodies[part->body_index]);
    ctx->exact_geom_body_diagonal_known = ctx->exact_geom_body_diagonal > 0.0;

    code = prc_approximate_objects_exact_geom_in_context(ctx, data_in, num_tessellations);
    ctx->exact_geom_body_diagonal = 0.0;
    ctx->exact_geom_body_diagonal_known = 0;
    if (code < 0)
        return code;

    if (!topo_context->has_scale || topo_context->scale == 1.0 || !(topo_context->scale > 0.0))
        return code;
    scale = topo_context->scale;

    for (i = 0; i < part->number_of_shells; i++)
    {
        for (j = 0; j < part->shells[i].number_of_faces; j++)
        {
            prc_exact_geom_face *face = &part->shells[i].faces[j];

            if (face->tess_data != NULL && face->tess_data->vertices != NULL)
            {
                for (k = 0; k < face->tess_data->number_of_vertices; k++)
                {
                    face->tess_data->vertices[k].position[0] = (float)(face->tess_data->vertices[k].position[0] * scale);
                    face->tess_data->vertices[k].position[1] = (float)(face->tess_data->vertices[k].position[1] * scale);
                    face->tess_data->vertices[k].position[2] = (float)(face->tess_data->vertices[k].position[2] * scale);
                }
            }
            if (face->wire_data != NULL && face->wire_data->points != NULL)
            {
                for (k = 0; k < face->wire_data->number_of_points; k++)
                {
                    face->wire_data->points[k].x *= scale;
                    face->wire_data->points[k].y *= scale;
                    face->wire_data->points[k].z *= scale;
                }
            }
        }
    }
    return code;
}