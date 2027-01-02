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

#include "prc_internal_api.h"
#include "prc_api_debug.h"
#include "prc_data.h"
#include "prc_app_id.h"
#include "prc_bit.h"
#include <stdio.h>
#include <float.h>

/* Whether exact geometry that has no stored tessellation is tessellated. CMake sets it from the option
   PRC_ENABLE_EXACT_GEOM_TESS (default ON). A build that does not go through CMake gets it ON as well. */
#ifndef PRC_ENABLE_EXACT_GEOM_TESS
#define PRC_ENABLE_EXACT_GEOM_TESS 1
#endif
#include <string.h>
#include <stdint.h> /* for UINT32_MAX */

/* Reasonable guard to avoid unbounded allocations. Tune as needed. */
#define PRC_STYLE_POOL_MAX_CAPACITY (1000000u)

#define PARTS_DETAIL_INIT_SIZE 100

#define PRC_WALK_REMOVED_BYTE2 0x20

/* Iterative (not recursive): the style tree's depth follows the assembly/RI
   tree nesting in the file, which is attacker-controlled and could otherwise
   drive unbounded C-stack recursion. Uses an explicit heap-allocated work
   list instead of the call stack. Visit order doesn't matter here -- each
   node only frees its own children array, independent of sibling/descendant
   state -- so a simple stack (LIFO) work list is sufficient. */
void
prc_api_release_style_tree(prc_context *ctx, prc_api_object_style *node)
{
    prc_api_object_style **worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity;

    if (node == NULL)
        return;

    worklist_capacity = 64;
    worklist = (prc_api_object_style **)prc_malloc(ctx,
        worklist_capacity * sizeof(prc_api_object_style *));
    if (worklist == NULL)
        return;
    worklist[worklist_size++] = node;

    while (worklist_size > 0)
    {
        prc_api_object_style *curr;
        uint32_t k;

        curr = worklist[--worklist_size];
        if (curr == NULL)
            continue;

        for (k = 0; k < curr->num_children; k++)
        {
            if (worklist_size >= worklist_capacity)
            {
                prc_api_object_style **new_worklist;
                worklist_capacity *= 2;
                new_worklist = (prc_api_object_style **)prc_realloc(ctx, worklist,
                    worklist_capacity * sizeof(prc_api_object_style *));
                if (new_worklist == NULL)
                {
                    prc_free(ctx, worklist);
                    return;
                }
                worklist = new_worklist;
            }
            worklist[worklist_size++] = curr->children[k];
        }

        if (curr->children != NULL)
        {
            prc_free(ctx, curr->children);
            curr->children = NULL;
        }
        curr->num_children = 0;
    }

    prc_free(ctx, worklist);
}

PRC_EXPORT prc_context*
prc_api_new_context(const prc_hooks *hooks)
{
    return prc_new_context(hooks);
}

PRC_EXPORT int
prc_api_release_context(prc_context *ctx)
{
    int release_code = 0;
    prc_release_context(ctx);
#if PRC_DEBUG_MEMORY
    if (ctx != NULL)
    {
        uint8_t has_leak = 0;
        size_t k;
        for (k = 0; k < ctx->current_memory_index; k++)
        {
            if (ctx->debug_memory[k].is_free == 0)
            {
                has_leak = 1;
                fprintf(stderr, "Memory leak at debug_index=%zu alloc_index=%zu ptr=%p\n",
                    k,
                    ctx->debug_memory[k].index,
                    ctx->debug_memory[k].data);
            }
        }

        if (ctx->debug_memory_untracked_alloc_count > 0)
        {
            fprintf(stderr,
                "Warning: PRC_DEBUG_MEMORY table saturated; %zu allocation(s) were untracked. "
                "Leak scan is incomplete.\n",
                ctx->debug_memory_untracked_alloc_count);
        }

        if (has_leak)
            release_code = PRC_API_MEMORY_LEAK_DETECTED;
    }
#endif
     return release_code;
}

PRC_EXPORT prc_api_data
prc_api_open_contents(prc_context *ctx, const char *infile)
{
    return prc_open_contents(ctx, infile);
}

PRC_EXPORT prc_api_data
prc_api_open_buffer(prc_context *ctx, const uint8_t *buf, size_t size)
{
    return prc_open_buffer(ctx, buf, size);
}

/* PRC_VERSION_STRING is set for the library targets by CMakeLists.txt, from
   the same git describe as the generated prc_version.h. */
#ifndef PRC_VERSION_STRING
#define PRC_VERSION_STRING "unknown"
#endif

PRC_EXPORT const char *
prc_api_get_version(void)
{
    return PRC_VERSION_STRING;
}

static void
prc_api_helper_release_attributes(prc_context *ctx, prc_api_attributes *attribute)
{
    uint32_t k, j;

    if (attribute->num_base_attributes == 0)
    {
        return;
    }

    for (k = 0; k < attribute->num_base_attributes; k++)
    {
        prc_api_attribute_base *attr = &attribute->base_attributes[k];

        if (attr->attribute_base_title != NULL)
        {
            prc_free(ctx, attr->attribute_base_title);
            attr->attribute_base_title = NULL;
        }

        for (j = 0; j < attr->num_attributes; j++)
        {
            prc_api_attribute_entry *entry = &attr->attributes[j];
            if (entry->entry_title != NULL)
                prc_free(ctx, entry->entry_title);
            if (entry->type == PRC_API_STRING_ATTRIBUTE)
            {
                if (entry->value_string != NULL)
                    prc_free(ctx, entry->value_string);
            }
        }
        prc_free(ctx, attr->attributes);
    }
    prc_free(ctx, attribute->base_attributes);
}

/* Here we release the API visible data that was created. Not the parsed objects. */
void
prc_api_release_data_internal(prc_context *ctx, prc_api_data data_in, prc_api_tess *tess_in,
    uint32_t num_tess, prc_api_tess *line_tess, uint32_t num_line_tess,
    prc_api_tess *exact_tess, uint32_t num_exact_tess,
    prc_api_product *product_tree, uint8_t release_data_handle)
{
    prc_data *data = (prc_data *)data_in;
    prc_tess *tess;
    uint32_t k, j;
    prc_api_child_reserve *reserve;

    if (product_tree != NULL)
    {
        if (product_tree->reserved != NULL)
        {
            reserve = (prc_api_child_reserve *)product_tree->reserved;

            if (reserve->style_tree_root != NULL)
            {
                prc_api_release_style_tree(ctx, reserve->style_tree_root);
                reserve->style_tree_root = NULL;
            }

            if (reserve->style_pool != NULL)
            {
                prc_free(ctx, reserve->style_pool);
                reserve->style_pool = NULL;
            }
            reserve->style_pool_capacity = 0;
            reserve->style_pool_index = 0;

            for (k = 0; k < reserve->num_parts; k++)
            {
                if (reserve->parts[k].name != NULL)
                {
                    prc_free(ctx, reserve->parts[k].name);
                }
                prc_api_helper_release_attributes(ctx,
                    &reserve->parts[k].attributes);
            }
            if (reserve)
                prc_free(ctx, reserve->parts);

            for (k = 0; k < reserve->num_products; k++)
            {
                if (reserve->products[k].name != NULL)
                {
                    prc_free(ctx, reserve->products[k].name);
                }
                prc_api_helper_release_attributes(ctx,
                    &reserve->products[k].attributes);
            }
            if (reserve->products != NULL)
                prc_free(ctx, reserve->products);

            for (k = 0; k < reserve->num_markups; k++)
            {
                if (reserve->markups[k].name != NULL)
                    prc_free(ctx, reserve->markups[k].name);
            }
            if (reserve->markups != NULL)
                prc_free(ctx, reserve->markups);
            prc_free(ctx, reserve);
        }
    }

    for (j = 0; j < data->file_structure_count; j++)
    {
        prc_filestructure *file_struct = &data->file_struct[j];
        /* A file structure with no tessellation section has no tessellation record at all */
        uint32_t num_tess_prc = file_struct->tessellation != NULL ? file_struct->tessellation->tess_count : 0;

        for (k = 0; k < num_tess_prc; k++)
        {
            tess = &file_struct->tessellation->tess[k];

            if (tess->tess_type == PRC_TYPE_TESS_3D ||
                tess->tess_type == PRC_TYPE_TESS_3D_Compressed)
            {
                if (tess->vertices_internal != NULL)
                {
                    prc_free(ctx, tess->vertices_internal);
                    tess->vertices_internal = NULL;
                }
                if (tess->normals_internal != NULL)
                {
                    prc_free(ctx, tess->normals_internal);
                    tess->normals_internal = NULL;
                }
                /* tess->position_normal_lut is used only by the uncompressed
                   (PRC_TYPE_TESS_3D) branch of prc_api_get_tessellation_vertices,
                   which builds and frees its own use of this field within
                   every call -- so this is normally already NULL by the
                   time release runs; kept as a defensive catch-all in case
                   a call fails partway through. The compressed-tessellation
                   branch's equivalent cache is scoped per api_tess instance
                   (api_tess->reserved, see prc_tess_internal_position_normal_lookup
                   in prc_internal_api.h) and freed below, in the per-api_tess
                   loop -- NOT here, since this prc_tess-level struct is
                   shared by every api_tess instance that references the
                   same underlying tessellation (e.g. reused/instanced
                   hardware in an assembly), and each such instance owns an
                   independent copy of its own dedup cache. */
                if (tess->position_normal_lut.position_normal_pair != NULL)
                {
                    size_t pn;
                    for (pn = 0; pn < tess->position_normal_lut.number_values; pn++)
                    {
                        prc_internal_api_position_normal_pair *pn_current =
                            tess->position_normal_lut.position_normal_pair[pn].next;
                        while (pn_current != NULL)
                        {
                            prc_internal_api_position_normal_pair *pn_temp = pn_current;
                            pn_current = pn_current->next;
                            prc_free(ctx, pn_temp);
                        }
                    }
                    prc_free(ctx, tess->position_normal_lut.position_normal_pair);
                    tess->position_normal_lut.position_normal_pair = NULL;
                    tess->position_normal_lut.number_values = 0;
                }
            }
            if (tess->tess_type == PRC_TYPE_TESS_3D_Wire ||
                tess->tess_type == PRC_TYPE_TESS_MarkUp)
            {
                if (tess->vertices_internal != NULL)
                    prc_free(ctx, tess->vertices_internal);
            }
        }
    }

    for (k = 0; k < num_line_tess; k++)
    {
        if (line_tess[k].tess_faces != NULL)
        {
            for (j = 0; j < line_tess[k].num_faces; j++)
            {
                if (line_tess[k].tess_faces[j].face_vertices.vertices != NULL)
                    prc_free(ctx, line_tess[k].tess_faces[j].face_vertices.vertices);
                prc_internal_api_wire *wire = prc_face_internal_wire(&line_tess[k].tess_faces[j]);
                if (wire != NULL)
                {
                    uint32_t num_graphic_primitives = line_tess[k].tess_faces[j].num_graphic_primitives;
                    for (int i = 0; i < num_graphic_primitives; i++)
                    {
                        if (wire[i].vertex_indices != NULL)
                            prc_free(ctx, wire[i].vertex_indices);
                    }
                    prc_free(ctx, wire);
                }
            }
            //prc_free(ctx, line_tess[k].tess_faces);
        }
    }

    for (k = 0; k < num_tess; k++)
    {
        if (tess_in[k].type == PRC_API_TESS_3D ||
            tess_in[k].type == PRC_API_TESS_3D_Compressed)
        {
            if (tess_in[k].tess_faces != NULL)
            {
                for (j = 0; j < tess_in[k].num_faces; j++)
                {
                    if (tess_in[k].tess_faces[j].reserved != NULL)
                    {
                        prc_internal_api_face *face_out_reserved =
                            prc_face_internal_face(&tess_in[k].tess_faces[j]);
                        /* owns_vertex_indices == 0 means `vertex_indices`
                           is a borrowed pointer into the per-instance
                           vertex_indices_cache (api_tess->reserved,
                           compressed tessellations only) -- freeing it
                           here would corrupt that cache for any other face
                           of this same instance still to be released, or
                           double-free once the cache cleanup below runs.
                           Same convention/reasoning as owns_style just
                           below. Freed once, with the cache. */
                        if (face_out_reserved->vertex_indices != NULL && face_out_reserved->owns_vertex_indices)
                            prc_free(ctx, face_out_reserved->vertex_indices);
                        if (face_out_reserved->single_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->single_norm.fan_offsets);
                        if (face_out_reserved->single_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->single_norm.strip_offsets);
                        if (face_out_reserved->multi_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->multi_norm.fan_offsets);
                        if (face_out_reserved->multi_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->multi_norm.strip_offsets);
                        if (face_out_reserved->texture_single_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_single_norm.fan_offsets);
                        if (face_out_reserved->texture_single_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_single_norm.strip_offsets);
                        if (face_out_reserved->texture_multi_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_multi_norm.fan_offsets);
                        if (face_out_reserved->texture_multi_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_multi_norm.strip_offsets);
                        /* owns_style == 0 means `style` is a borrowed pointer
                           into a per-api_tess-instance cache shared by every
                           face of a compressed tessellation (see the
                           face_style_cache cleanup below, near the
                           tess_in[k].reserved release) -- freeing it here,
                           once per face, would double-free after the first
                           face. */
                        if (face_out_reserved->style != NULL && face_out_reserved->owns_style)
                        {
                            /* Deal with any texture pipelines */
                            uint8_t done = 0;
                            prc_internal_texture *next = face_out_reserved->style->texture.next_texture;
                            while (!done)
                            {
                                prc_internal_texture *next2;
                                if (next != NULL)
                                {
                                    next2 = next->next_texture;
                                    prc_free(ctx, next);
                                    next = next2;
                                }
                                else
                                {
                                    done = 1;
                                }
                            }
                            prc_free(ctx, face_out_reserved->style);
                        }
                        prc_free(ctx, face_out_reserved);
                    }
                    if (tess_in[k].type == PRC_API_TESS_3D)
                    {
                        if (tess_in[k].tess_faces[j].face_vertices.vertices != NULL)
                            prc_free(ctx, tess_in[k].tess_faces[j].face_vertices.vertices);
                    }
                }
                //prc_free(ctx, tess_in[k].tess_faces);
            }
            if (tess_in[k].type == PRC_API_TESS_3D_Compressed &&
                tess_in[k].reserved != NULL)
            {
                /* Per-instance dedup cache built by the compressed branch
                   of prc_api_get_tessellation_vertices, scoped to THIS
                   api_tess (see prc_tess_internal_position_normal_lookup
                   in prc_internal_api.h) -- not shared with any other
                   instance that may reference the same underlying
                   tess_index, so it is freed here, once per instance,
                   rather than once per underlying tessellation. */
                prc_internal_api_position_normal_lookup *tess_cache =
                    prc_tess_internal_position_normal_lookup(&tess_in[k]);
                if (tess_cache->position_normal_pair != NULL)
                {
                    size_t pn;
                    for (pn = 0; pn < tess_cache->number_values; pn++)
                    {
                        prc_internal_api_position_normal_pair *pn_current =
                            tess_cache->position_normal_pair[pn].next;
                        while (pn_current != NULL)
                        {
                            prc_internal_api_position_normal_pair *pn_temp = pn_current;
                            pn_current = pn_current->next;
                            prc_free(ctx, pn_temp);
                        }
                    }
                    prc_free(ctx, tess_cache->position_normal_pair);
                }
                /* Per-face style table (face_style_cache_count entries),
                   shared by every face_out_reserved->style in this
                   instance's tess_faces (owns_style == 0 there, so none of
                   them free it themselves -- see the per-face release loop
                   above). Each entry can carry its own texture pipeline,
                   same as the single-entry uncompressed case. */
                if (tess_cache->face_style_cache != NULL)
                {
                    uint32_t si;
                    for (si = 0; si < tess_cache->face_style_cache_count; si++)
                    {
                        prc_internal_texture *next = tess_cache->face_style_cache[si].texture.next_texture;
                        while (next != NULL)
                        {
                            prc_internal_texture *next2 = next->next_texture;
                            prc_free(ctx, next);
                            next = next2;
                        }
                    }
                    prc_free(ctx, tess_cache->face_style_cache);
                }
                /* Whole-tessellation index list (vertex_indices_cache_count
                   entries), shared by every face_out_reserved->vertex_indices
                   in this instance's tess_faces (owns_vertex_indices == 0
                   there, so none of them free it themselves -- see the
                   per-face release loop above). */
                if (tess_cache->vertex_indices_cache != NULL)
                    prc_free(ctx, tess_cache->vertex_indices_cache);
                prc_free(ctx, tess_cache);
                tess_in[k].reserved = NULL;
            }
            if (tess_in[k].tess_vertices.vertices != NULL)
                prc_free(ctx, tess_in[k].tess_vertices.vertices);
        }

        if (tess_in[k].type == PRC_API_TESS_3D_Wire)
        {
            prc_internal_api_wire *wire = prc_tess_internal_wire(&tess_in[k]);

            if (wire != NULL)
            {
                for (j = 0; j < tess_in[k].num_line_primitives; j++)
                {
                    if (wire[j].vertex_indices != NULL)
                        prc_free(ctx, wire[j].vertex_indices);
                }
                prc_free(ctx, wire);
            }
            if (tess_in[k].tess_vertices.vertices != NULL)
                prc_free(ctx, tess_in[k].tess_vertices.vertices);
        }
        if (tess_in[k].type == PRC_API_TESS_MarkUp)
        {
            prc_internal_api_wire *markup = prc_tess_internal_wire(&tess_in[k]);
            if (markup != NULL)
            {
                for (j = 0; j < tess_in[k].num_line_primitives; j++)
                {
                    if (markup[j].vertex_indices != NULL)
                        prc_free(ctx, markup[j].vertex_indices);
                }
                prc_free(ctx, markup);
            }
            if (tess_in[k].tess_vertices.vertices != NULL)
                prc_free(ctx, tess_in[k].tess_vertices.vertices);
        }
        if (tess_in[k].text_primitives != NULL)
        {
            prc_free(ctx, tess_in[k].text_primitives);
        }
    }

    for (k = 0; k < num_exact_tess; k++)
    {
        prc_api_release_exact_geometry_tessellation(ctx, &exact_tess[k]);
    }

    if (data->part_details != NULL)
    {
        prc_free(ctx, data->part_details);
        data->part_details = NULL;
    }

    if (data->markup_details != NULL)
    {
        prc_free(ctx, data->markup_details);
        data->markup_details = NULL;
    }

    if (release_data_handle)
    {
        prc_release_data(ctx, (prc_data *)data);
    }
}

PRC_EXPORT void
prc_api_release_data(prc_context *ctx, prc_api_data data_in, prc_api_tess *tess_in,
    uint32_t num_tess, prc_api_tess *line_tess, uint32_t num_line_tess,
    prc_api_tess *exact_tess, uint32_t num_exact_tess,
    prc_api_product *product_tree)
{
    prc_api_release_data_internal(ctx, data_in, tess_in, num_tess, line_tess,
        num_line_tess, exact_tess, num_exact_tess, product_tree, 1);
}

static void
prc_api_matrix_identity_check(prc_context *ctx, prc_api_transform *transform)
{
    if (transform->matrix[0] == 1.0 &&
        transform->matrix[1] == 0.0 &&
        transform->matrix[2] == 0.0 &&
        transform->matrix[3] == 0.0 &&
        transform->matrix[4] == 0.0 &&
        transform->matrix[5] == 1.0 &&
        transform->matrix[6] == 0.0 &&
        transform->matrix[7] == 0.0 &&
        transform->matrix[8] == 0.0 &&
        transform->matrix[9] == 0.0 &&
        transform->matrix[10] == 1.0 &&
        transform->matrix[11] == 0.0 &&
        transform->matrix[12] == 0.0 &&
        transform->matrix[13] == 0.0 &&
        transform->matrix[14] == 0.0 &&
        transform->matrix[15] == 1.0)
    {
        transform->is_identity = 1;
    }
}

/* Matrix elements are stored in column first order assuming we are multiplying
   on the right of the matrix by the column position vector.

   M00 M01 M02 M03
   M10 M11 M12 M13
   M20 M21 M22 M23
   0   0   0   1

   where the element indices are as given in the PRC spec. So data is stored
   in memory as M00, M10, M20, 0, M01, M11, ... */

static int
prc_api_set_transform(prc_context *ctx, prc_api_transform *location,
    const prc_misc_transformation *prc_trans)
{
    if (location == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "location is NULL in prc_api_set_transform\n");
        return PRC_ERROR_MEMORY;
    }

    double *matrix = location->matrix;
    location->is_identity = 0;

    if (prc_trans->transformation_type == PRC_TYPE_MISC_GeneralTransformation)
    {
        memcpy(matrix, &prc_trans->general_transformation.general_transform,
               sizeof(double) * 16);
    }
    else if (prc_trans->transformation_type == PRC_TYPE_MISC_CartesianTransformation)
    {
        char behavior = prc_trans->cartesian.behavior;
        memset(matrix, 0, sizeof(double) * 16);

        /* Identity */
        matrix[0] = 1.0;
        matrix[5] = 1.0;
        matrix[10] = 1.0;
        matrix[15] = 1.0;

        if (behavior == 0)
        {
            prc_api_matrix_identity_check(ctx, location);
            return 0;
        }

        if (behavior & PRC_TRANSFORMATION_Translate)
        {
            matrix[12] = prc_trans->cartesian.translation.x;
            matrix[13] = prc_trans->cartesian.translation.y;
            matrix[14] = prc_trans->cartesian.translation.z;
        }

        if (behavior & PRC_TRANSFORMATION_NonOrtho)
        {
            /* TODO Check this. */
            matrix[0] = prc_trans->cartesian.non_ortho_matrix[0].x;
            matrix[1] = prc_trans->cartesian.non_ortho_matrix[0].y;
            matrix[2] = prc_trans->cartesian.non_ortho_matrix[0].z;

            matrix[4] = prc_trans->cartesian.non_ortho_matrix[1].x;
            matrix[5] = prc_trans->cartesian.non_ortho_matrix[1].y;
            matrix[6] = prc_trans->cartesian.non_ortho_matrix[1].z;

            matrix[8] = prc_trans->cartesian.non_ortho_matrix[2].x;
            matrix[9] = prc_trans->cartesian.non_ortho_matrix[2].y;
            matrix[10] = prc_trans->cartesian.non_ortho_matrix[2].z;
        }

        if (behavior & PRC_TRANSFORMATION_Rotate)
        {
            /* TODO. Check this. Table 87 -- 3D Transformation */
            prc_vec3 z_axis;

            if (behavior & PRC_TRANSFORMATION_Mirror)
            {
                /* Z is cross product of Y and X */
                prc_vec_cross(prc_trans->cartesian.rotation[1],
                    prc_trans->cartesian.rotation[0], &z_axis);
            }
            else
            {
                prc_vec_cross(prc_trans->cartesian.rotation[0],
                    prc_trans->cartesian.rotation[1], &z_axis);
            }
            /* Now load the matrix */
            matrix[0] = prc_trans->cartesian.rotation[0].x;
            matrix[1] = prc_trans->cartesian.rotation[0].y;
            matrix[2] = prc_trans->cartesian.rotation[0].z;
            matrix[4] = prc_trans->cartesian.rotation[1].x;
            matrix[5] = prc_trans->cartesian.rotation[1].y;
            matrix[6] = prc_trans->cartesian.rotation[1].z;
            matrix[8] = z_axis.x;
            matrix[9] = z_axis.y;
            matrix[10] = z_axis.z;
        }

        if (behavior & PRC_TRANSFORMATION_NonUniformScale)
        {
            /* Each column of the 3x3 part is multiplied by its factor: mat(i,0) is x, mat(i,1) is y and
               mat(i,2) is z, for i in 0..2. matrix[] is column-major, so column c is matrix[4 * c + i].
               Scaling only the diagonal, as this once did, leaves the rest of each column unscaled when a
               rotation or a non-orthogonal matrix is also present. */
            for (int i = 0; i < 3; i++)
            {
                matrix[i] *= prc_trans->cartesian.non_uniform_scale.x;
                matrix[4 + i] *= prc_trans->cartesian.non_uniform_scale.y;
                matrix[8 + i] *= prc_trans->cartesian.non_uniform_scale.z;
            }
        }

        if (behavior & PRC_TRANSFORMATION_Homogeneous)
        {
            /* This is an odd one */
            matrix[3] = prc_trans->cartesian.homogeneous[0];
            matrix[7] = prc_trans->cartesian.homogeneous[1];
            matrix[11] = prc_trans->cartesian.homogeneous[2];
            matrix[15] = prc_trans->cartesian.homogeneous[3];
        }

        if (behavior & PRC_TRANSFORMATION_Scale)
        {
            /* The 3x3 submatrix only; the bottom row is the homogeneous coordinate, which is not scaled */
            for (int c = 0; c < 3; c++)
            {
                for (int i = 0; i < 3; i++)
                    matrix[4 * c + i] *= prc_trans->cartesian.scale;
            }
        }
    }
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Parsing error in prc_api_set_transform\n");
        return PRC_ERROR_PARSE;
    }

    prc_api_matrix_identity_check(ctx, location);

    return 0;
}

PRC_EXPORT int
prc_api_get_local_coordinate_system(prc_context *ctx, prc_api_data data_in, uint32_t file_index,
    uint32_t biased_index, prc_api_transform *transform)
{
    prc_data *data = (prc_data *)data_in;
    prc_file_struct_internal_global_data *global_data;

    if (data == NULL || transform == NULL || file_index >= data->file_structure_count ||
        data->file_struct[file_index].globals == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "No such file structure in prc_api_get_local_coordinate_system\n");
        return PRC_API_ERROR_PARAMETER;
    }
    global_data = &data->file_struct[file_index].globals->global_data;
    if (biased_index == 0 || biased_index > global_data->ref_coord_count || global_data->ref_coords == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "No such coordinate system in prc_api_get_local_coordinate_system\n");
        return PRC_API_ERROR_PARAMETER;
    }
    return prc_api_set_transform(ctx, transform, &global_data->ref_coords[biased_index - 1].transform);
}

static int
prc_api_set_transform_to_identity(prc_context *ctx, prc_api_transform *transform)
{
    if (transform == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "transform is NULL in prc_api_set_transform_to_identity\n");
        return PRC_ERROR_MEMORY;
    }

    double *matrix = transform->matrix;
    transform->is_identity = 1;

    matrix[0] = 1.0;
    matrix[1] = 0.0;
    matrix[2] = 0.0;
    matrix[3] = 0.0;
    matrix[4] = 0.0;
    matrix[5] = 1.0;
    matrix[6] = 0.0;
    matrix[7] = 0.0;
    matrix[8] = 0.0;
    matrix[9] = 0.0;
    matrix[10] = 1.0;
    matrix[11] = 0.0;
    matrix[12] = 0.0;
    matrix[13] = 0.0;
    matrix[14] = 0.0;
    matrix[15] = 1.0;

    return 0;
}

PRC_EXPORT int
prc_api_get_item_placement(prc_context *ctx, prc_api_data data, const prc_api_part *item,
    prc_api_transform *transform)
{
    prc_api_transform part;
    int code = 0;

    if (transform == NULL || item == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "NULL argument in prc_api_get_item_placement\n");
        return PRC_API_ERROR_PARAMETER;
    }
    prc_api_set_transform_to_identity(ctx, transform);
    /* The coordinate system of an entity reference that names the item places the item instead
       of the item's own: not the two one after the other, in either order (Adobe Acrobat, on four
       files made for the purpose by Datalogics, 8 December 2026; pdf-issues #872) */
    if (item->has_entity_ref && item->entity_ref.biased_local_coordinate_index != 0)
    {
        if (prc_api_get_local_coordinate_system(ctx, data, item->entity_ref.file_index,
                item->entity_ref.biased_local_coordinate_index, &part) == 0)
            prc_api_update_transform(ctx, transform, &part);
        else
            code = PRC_API_ERROR_PARAMETER;
    }
    else if (item->biased_local_coordinate_index != 0)
    {
        if (prc_api_get_local_coordinate_system(ctx, data, item->tess_file_index,
                item->biased_local_coordinate_index, &part) == 0)
            prc_api_update_transform(ctx, transform, &part);
        else
            code = PRC_API_ERROR_PARAMETER;
    }
    return code;
}

/* The tree is built from arrays sized by a first pass that counts what the second will use. The two passes
   follow the file's references by different rules and can disagree, so every take from the arrays is
   checked against the size they were given. */
#define PRC_API_RESERVE_FIT(used, n, total) \
    ((uint64_t)(used) + (uint64_t)(n) <= (uint64_t)(total))
#define PRC_API_RESERVE_OVERRUN(ctx, what) \
    prc_error((ctx), PRC_ERROR_PARSE, "The tree needs more %s than the counting pass reserved\n", (what))

static int
prc_api_allocate_reserve(prc_context *ctx, uint32_t num_parts, uint32_t num_products,
    uint32_t num_markups, prc_api_child_reserve *reserve)
{
    if (num_parts > 0)
    {
        reserve->parts = (prc_api_part *)prc_calloc(ctx, sizeof(prc_api_part), num_parts);
        if (reserve->parts == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_allocate_reserve\n");
            return PRC_ERROR_MEMORY;
        }
    }
    else
    {
        reserve->parts = NULL;
    }

    if (num_products > 0)
    {
        reserve->products = (prc_api_product *)prc_calloc(ctx, sizeof(prc_api_product), num_products);
        if (reserve->products == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_allocate_reserve\n");
            return PRC_ERROR_MEMORY;
        }
    }
    else
    {
        reserve->products = NULL;
    }

    if (num_markups > 0)
    {
        reserve->markups = (prc_api_markup *)prc_calloc(ctx, sizeof(prc_api_markup), num_markups);
        if (reserve->markups == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_allocate_reserve\n");
            return PRC_ERROR_MEMORY;
        }
    }
    else
    {
        reserve->markups = NULL;
    }

    reserve->num_parts = num_parts;
    reserve->num_products = num_products;
    reserve->num_markups = num_markups;
    reserve->part_index = 0;
    reserve->product_index = 0;
    reserve->markup_index = 0;

    reserve->style_tree_root = NULL;

    return 0;
}

static int
prc_api_set_rep_item_name(prc_context *ctx, prc_api_part *rep_item,
    unsigned char *rep_item_name)
{
    unsigned char name_rep_item[] = "node";

    if (rep_item_name != NULL)
    {
        rep_item->name = (char*)prc_calloc(ctx,
            strlen((const char*) rep_item_name) + 1, sizeof(unsigned char));
        if (rep_item->name == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_set_rep_item_name\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(rep_item->name, rep_item_name, strlen((const char *)rep_item_name));
    }
    else
    {   /* Set name to name_rep_item */
        rep_item->name = (char*)prc_calloc(ctx,
            strlen((const char *)name_rep_item) + 1, sizeof(unsigned char));
        if (rep_item->name == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_set_rep_item_name\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(rep_item->name, name_rep_item, strlen((const char *)name_rep_item));
    }
    return 0;
}

static int
prc_api_set_part_name(prc_context *ctx, prc_api_part *part,
                      const unsigned char *name_in)
{
    unsigned char name_part[] = "part";

    if (name_in != NULL)
    {
        part->name = (char*)prc_calloc(ctx,
            strlen((const char*) name_in) + 1, sizeof(unsigned char));
        if (part->name == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_set_part_name\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(part->name, name_in, strlen((const char*) name_in));
    }
    else
    {   /* Set name to name_part */
        part->name = (char*)prc_calloc(ctx, strlen((const char *)name_part) + 1, sizeof(unsigned char));
        if (part->name == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_set_part_name\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(part->name, name_part, strlen((const char *)name_part));
    }
    return 0;
}

static uint8_t
prc_api_helper_ri_items_all_brep(prc_context *ctx, uint32_t num_refs,
    prc_ri *rep_items)
{
    uint32_t k;

    for (k = 0; k < num_refs; k++)
    {
        if (!(rep_items[k].representation_type == PRC_TYPE_RI_BrepModel
            || rep_items[k].representation_type == PRC_TYPE_RI_PolyBrepModel))
            return 0;
    }
    return 1;
}

/* Used in creation of PDF node path name */
static void
prc_pdf_node_path_push(prc_context *ctx, prc_pdf_node_path *path,
    uint32_t entity_type, uint32_t entity_id)
{
    if (!path->valid)
        return;

    if ((path->depth + 2) > PRC_PDF_MAX_NODE_PATH)
    {
        path->valid = 0;
        return;
    }
    path->entity_ids[path->depth++] = entity_type;
    path->entity_ids[path->depth++] = entity_id;
}

typedef struct
{
    uint32_t num_rep_items;
    prc_ri_set *ri_set;
    prc_api_part *api_rep;
} prc_api_add_ri_to_ri_work;

static int
prc_api_add_ri_to_ri_push(prc_context *ctx, prc_api_add_ri_to_ri_work **worklist,
    uint32_t *worklist_size, uint32_t *worklist_capacity, uint32_t num_rep_items,
    prc_ri_set *ri_set, prc_api_part *api_rep)
{
    if (*worklist_size >= *worklist_capacity)
    {
        prc_api_add_ri_to_ri_work *new_worklist;
        uint32_t new_capacity = (*worklist_capacity) * 2;
        new_worklist = (prc_api_add_ri_to_ri_work *)prc_realloc(ctx, *worklist,
            new_capacity * sizeof(prc_api_add_ri_to_ri_work));
        if (new_worklist == NULL)
            return -1;
        *worklist = new_worklist;
        *worklist_capacity = new_capacity;
    }
    (*worklist)[*worklist_size].num_rep_items = num_rep_items;
    (*worklist)[*worklist_size].ri_set = ri_set;
    (*worklist)[*worklist_size].api_rep = api_rep;
    (*worklist_size)++;
    return 0;
}

/* Adds RIs to RIs. Only valid if parent is PRC_TYPE_RI_Set. Iterative (not
   recursive): RI_Set nesting follows the file's structure, which is
   attacker-controlled and could otherwise drive unbounded C-stack recursion.
   Uses an explicit heap-allocated work list instead. */
static int32_t
prc_api_helper_add_ri_to_ri(prc_context *ctx,
    prc_api_tess *tessellations, prc_api_child_reserve *reserve,
    uint32_t num_rep_items, prc_ri_set *ri_set, prc_api_part *api_rep)
{
    prc_api_add_ri_to_ri_work *worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;
    int32_t result = 0;

    worklist = (prc_api_add_ri_to_ri_work *)prc_malloc(ctx,
        worklist_capacity * sizeof(prc_api_add_ri_to_ri_work));
    if (worklist == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri_to_ri\n");
        return PRC_ERROR_MEMORY;
    }
    worklist[worklist_size].num_rep_items = num_rep_items;
    worklist[worklist_size].ri_set = ri_set;
    worklist[worklist_size].api_rep = api_rep;
    worklist_size++;

    while (worklist_size > 0)
    {
        prc_api_add_ri_to_ri_work item = worklist[--worklist_size];
        uint32_t k;

        for (k = 0; k < item.num_rep_items; k++)
        {
            if (item.ri_set->rep_items[k].representation_type == PRC_TYPE_RI_BrepModel ||
                item.ri_set->rep_items[k].representation_type == PRC_TYPE_RI_PolyBrepModel)
            {
                uint32_t tess_index_ri = item.ri_set->rep_items[k].item_content.biased_index_tessellation;
                if (tess_index_ri > 0)
                {
                    int32_t code;

                    item.api_rep[k].tess = &tessellations[tess_index_ri - 1];
                    code = prc_api_set_rep_item_name(ctx, &item.api_rep[k],
                        item.ri_set->rep_items[k].item_content.base.base.name.name.string);
                    if (code < 0)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri_items\n");
                        result = PRC_ERROR_MEMORY;
                        goto cleanup;
                    }
                    /* This one has no children */
                    item.api_rep[k].num_rep_items = 0;
                    item.api_rep[k].rep_items = 0;
                }
            }
            else if (item.ri_set->rep_items[k].representation_type == PRC_TYPE_RI_Set)
            {
                /* In this case we need to add a rep type to a rep type */
                item.api_rep[k].num_rep_items = item.ri_set->rep_items[k].ri_set->number_of_items;
                if (!PRC_API_RESERVE_FIT(reserve->part_index, item.api_rep[k].num_rep_items, reserve->num_parts))
                {
                    PRC_API_RESERVE_OVERRUN(ctx, "parts");
                    result = PRC_ERROR_PARSE;
                    goto cleanup;
                }
                item.api_rep[k].rep_items = &reserve->parts[reserve->part_index];
                reserve->part_index += item.api_rep[k].num_rep_items;

                if (prc_api_add_ri_to_ri_push(ctx, &worklist, &worklist_size, &worklist_capacity,
                        item.api_rep[k].num_rep_items, item.ri_set->rep_items[k].ri_set,
                        &item.api_rep[k]) < 0)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri_items\n");
                    result = PRC_ERROR_MEMORY;
                    goto cleanup;
                }
            }
        }
    }

cleanup:
    prc_free(ctx, worklist);
    return result;
}

typedef struct
{
    uint32_t num_rep_items;
    prc_ri *rep_items;
    prc_api_part *parent;
} prc_api_add_ri_items_work;

static int
prc_api_add_ri_items_push(prc_context *ctx, prc_api_add_ri_items_work **worklist,
    uint32_t *worklist_size, uint32_t *worklist_capacity, uint32_t num_rep_items,
    prc_ri *rep_items, prc_api_part *parent)
{
    if (*worklist_size >= *worklist_capacity)
    {
        prc_api_add_ri_items_work *new_worklist;
        uint32_t new_capacity = (*worklist_capacity) * 2;
        new_worklist = (prc_api_add_ri_items_work *)prc_realloc(ctx, *worklist,
            new_capacity * sizeof(prc_api_add_ri_items_work));
        if (new_worklist == NULL)
            return -1;
        *worklist = new_worklist;
        *worklist_capacity = new_capacity;
    }
    (*worklist)[*worklist_size].num_rep_items = num_rep_items;
    (*worklist)[*worklist_size].rep_items = rep_items;
    (*worklist)[*worklist_size].parent = parent;
    (*worklist_size)++;
    return 0;
}

/* Adds the representative items. Iterative (not recursive): RI_Set nesting
   follows the file's structure, which is attacker-controlled and could
   otherwise drive unbounded C-stack recursion. Uses an explicit
   heap-allocated work list instead. */
static int32_t
prc_api_helper_add_ri_items(prc_context *ctx,prc_api_child_reserve *reserve,
    uint32_t num_rep_items, prc_ri *rep_items, prc_api_part *parent)
{
    prc_api_add_ri_items_work *worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;
    int32_t result = 0;

    worklist = (prc_api_add_ri_items_work *)prc_malloc(ctx,
        worklist_capacity * sizeof(prc_api_add_ri_items_work));
    if (worklist == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri_items\n");
        return PRC_ERROR_MEMORY;
    }
    worklist[worklist_size].num_rep_items = num_rep_items;
    worklist[worklist_size].rep_items = rep_items;
    worklist[worklist_size].parent = parent;
    worklist_size++;

    while (worklist_size > 0)
    {
        prc_api_add_ri_items_work item = worklist[--worklist_size];
        uint32_t k;

        if (!PRC_API_RESERVE_FIT(reserve->part_index, item.num_rep_items, reserve->num_parts))
        {
            PRC_API_RESERVE_OVERRUN(ctx, "parts");
            result = PRC_ERROR_PARSE;
            goto cleanup;
        }
        item.parent->rep_items = &reserve->parts[reserve->part_index];
        item.parent->num_rep_items = item.num_rep_items;
        reserve->part_index += item.num_rep_items;

        for (k = 0; k < item.num_rep_items; k++)
        {
            if (item.rep_items[k].representation_type == PRC_TYPE_RI_BrepModel ||
                item.rep_items[k].representation_type == PRC_TYPE_RI_PolyBrepModel ||
                item.rep_items[k].representation_type == PRC_TYPE_RI_PointSet)
            {
                uint32_t tess_index_ri = item.rep_items[k].item_content.biased_index_tessellation;
                if (tess_index_ri > 0)
                {
                    int32_t code;

                    /* Add a NULL check for 'part->rep_items' before dereferencing it */
                    if (item.parent->rep_items == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "rep_items is NULL in prc_api_initialize_node\n");
                        result = PRC_ERROR_MEMORY;
                        goto cleanup;
                    }
                    code = prc_api_set_rep_item_name(ctx, &item.parent->rep_items[k],
                        item.rep_items[k].item_content.base.base.name.name.string);
                    if (code < 0)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_set_rep_item_name\n");
                        result = PRC_ERROR_MEMORY;
                        goto cleanup;
                    }
                    /* This one has no children (as it has no sets) */
                    item.parent->rep_items[k].num_rep_items = 0;
                    item.parent->rep_items[k].rep_items = NULL;
                    item.parent->rep_items[k].biased_tess_index = tess_index_ri;
                    item.parent->rep_items[k].biased_style_index =
                        item.rep_items[k].item_content.base.graphics_content.biased_index_of_line_style;
                }
            }
            else if (item.rep_items[k].representation_type == PRC_TYPE_RI_Set)
            {
                /* In this case we need to add a rep type to a rep type */
                prc_ri_set *ri_set = (item.rep_items[k]).ri_set;
                uint32_t set_num_rep_items = ri_set->number_of_items;
                prc_ri *set_ri_items = ri_set->rep_items;
                int32_t code;

                /* First we need to add the name of the RI set */
                code = prc_api_set_rep_item_name(ctx, &item.parent->rep_items[k],
                    item.rep_items[k].item_content.base.base.name.name.string);
                if (code < 0)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_set_rep_item_name\n");
                    result = PRC_ERROR_MEMORY;
                    goto cleanup;
                }
                if (prc_api_add_ri_items_push(ctx, &worklist, &worklist_size, &worklist_capacity,
                        set_num_rep_items, set_ri_items, &item.parent->rep_items[k]) < 0)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri_items\n");
                    result = PRC_ERROR_MEMORY;
                    goto cleanup;
                }
            }
        }
    }

cleanup:
    prc_free(ctx, worklist);
    return result;
 }

static void
prc_api_get_exact_geom_information(prc_context *ctx, prc_ri *ri,
    uint32_t *topo_context_index, uint32_t *body_index)
{
    *topo_context_index = 0;
    *body_index = 0;

    switch (ri->representation_type)
    {
        case PRC_TYPE_RI_BrepModel:
            if (ri->ri_brep_model->exact_geometry)
            {
                *topo_context_index = ri->ri_brep_model->index_topological_context;
                *body_index = ri->ri_brep_model->index_body;
            }
            break;
        case PRC_TYPE_RI_Curve:
            if (ri->ri_curve->exact_geometry)
            {
                *topo_context_index = ri->ri_curve->index_topological_context;
                *body_index = ri->ri_curve->index_body;
            }
            break;
        case PRC_TYPE_RI_Plane:
            if (ri->ri_plane->exact_geometry)
            {
                *topo_context_index = ri->ri_plane->index_topological_context;
                *body_index = ri->ri_plane->index_body;
            }
            break;
        default:
            *topo_context_index = 0;
            *body_index = 0;
            break;
    }
}

/* biased_index_part and biased_index_prototype are read from the file and
   index the tree of the file structure named by file_index. A value past the
   end of that tree's parts or products is refused rather than followed. */
static int
prc_api_helper_tree_index_ok(const prc_data *data, uint32_t file_index,
    uint32_t biased_index, uint8_t is_part)
{
    const prc_asm_file_structure_tree *tree;

    if (biased_index == 0 || file_index >= data->file_structure_count)
        return 0;
    tree = data->file_struct[file_index].tree;
    if (tree == NULL)
        return 0;
    return biased_index <= (is_part ? tree->parts_count : tree->product_count);
}

PRC_EXPORT uint32_t
prc_api_model_item_number_of_markups(prc_context *ctx, prc_api_product *api_product)
{
    return api_product->num_markups;
}

PRC_EXPORT uint8_t
prc_api_model_item_is_part(prc_context* ctx, prc_api_product* product)
{
    if (product->part == NULL)
        return 0;

    if (product->part->tess != NULL)
    {
        if (product->part->tess->type == PRC_API_TESS_3D ||
            product->part->tess->type == PRC_API_TESS_3D_Compressed ||
            product->part->tess->type == PRC_API_TESS_3D_Wire)
        {
            return 1;
        }
    }
    return 0;
}

PRC_EXPORT uint32_t
prc_api_get_number_of_view(prc_context *ctx, prc_api_data data)
{
    prc_data *data_in = (prc_data *)data;

    if (data == NULL)
    {
        return 0;
    }
    return data_in->view_count;
}

PRC_EXPORT int
prc_api_get_view(prc_context *ctx, prc_api_data data, uint32_t view_index, prc_api_view *view_data)
{
    prc_data *data_in = (prc_data *)data;

    if (view_index >= data_in->view_count)
    {
        prc_error(ctx, PRC_API_INDEX, "view_index is out of range in prc_api_get_view\n");
        return PRC_API_INDEX;
    }

    memcpy(view_data, &data_in->views[view_index], sizeof(prc_api_view));

    return 0;
}

PRC_EXPORT void
prc_api_set_transform_identity(prc_context* ctx, prc_api_transform* transform)
{
    prc_api_set_transform_to_identity(ctx, transform);
}

PRC_EXPORT void
prc_api_update_transform(prc_context *ctx, prc_api_transform *concate_transform, prc_api_transform *new_transform)
{
    /* Real column-major 4x4 concatenation (see the column-first-order note
       above prc_api_set_transform): concate_transform = concate_transform *
       new_transform, i.e. new_transform's effect is applied to a point
       FIRST, then whatever concate_transform already represented -- the
       standard scene-graph accumulation a caller walking a tree root-to-leaf
       needs (concate_transform = parent's accumulated world transform,
       new_transform = this node's own local transform).

       FIXED 2026-08-12: the previous implementation only handled composing
       identity with a single real transform (a straight copy) and silently
       did nothing whenever concate_transform was ALREADY non-identity --
       meaning any 2+-level chain of real transforms was never actually
       composed, only ever capturing the deepest node's own local transform
       in isolation. This is the root cause of nanoPRC's read-side API never
       exposing correct per-instance world-space placement for multi-level
       assemblies. */
    double result[16];
    int col, row, k;
    (void)ctx;

    if (new_transform->is_identity)
        return;

    if (concate_transform->is_identity)
    {
        memcpy(concate_transform->matrix, new_transform->matrix, sizeof(double) * 16);
        concate_transform->is_identity = 0;
        return;
    }

    for (col = 0; col < 4; col++)
    {
        for (row = 0; row < 4; row++)
        {
            double sum = 0.0;
            for (k = 0; k < 4; k++)
                sum += concate_transform->matrix[k * 4 + row] * new_transform->matrix[col * 4 + k];
            result[col * 4 + row] = sum;
        }
    }
    memcpy(concate_transform->matrix, result, sizeof(double) * 16);
    concate_transform->is_identity = 0;
}

PRC_EXPORT void
prc_api_transform_point(const prc_api_transform *transform, const double in[3], double out[3])
{
    const double *m;

    if (transform == NULL || transform->is_identity)
    {
        out[0] = in[0];
        out[1] = in[1];
        out[2] = in[2];
        return;
    }

    m = transform->matrix;
    out[0] = m[0] * in[0] + m[4] * in[1] + m[8]  * in[2] + m[12];
    out[1] = m[1] * in[0] + m[5] * in[1] + m[9]  * in[2] + m[13];
    out[2] = m[2] * in[0] + m[6] * in[1] + m[10] * in[2] + m[14];
}

PRC_EXPORT prc_api_tess*
prc_api_get_model_tessellation(prc_context *ctx, prc_api_product* product)
{
    return product->part->tess;
}

PRC_EXPORT prc_api_tess*
prc_api_get_ri_tessellation(prc_context *ctx, prc_api_part *part,
                            uint32_t rep_item_index)
{
    return part->rep_items[rep_item_index].tess;
}

PRC_EXPORT prc_api_tess *
prc_api_get_ri_line_tessellation(prc_context *ctx, prc_api_part *part,
    uint32_t rep_item_index)
{
    return part->rep_items[rep_item_index].tess_line;
}

PRC_EXPORT prc_api_tess*
prc_api_get_markup_tessellation(prc_context *ctx, prc_api_product *product, uint32_t markup_index)
{
    return product->markup[markup_index].tess;
}

static void
prc_api_initialize_model_tree_parent(prc_context *ctx, prc_api_product *parent,
    uint32_t file_index)
{
    parent->is_model = 0;
    parent->reserved = NULL;
    parent->name = NULL;
    parent->behavior_bit_field1 = 0;
    parent->behavior_bit_field2 = 0;
    parent->behavior_is_set = 0;
    parent->type = PRC_API_NODE_PRODUCT;
    parent->num_children = 0;
    parent->children = NULL;
    parent->part = NULL;
    parent->num_markups = 0;
    parent->markup = NULL;
    parent->location.is_identity = 1;
    parent->file_index = file_index;
}

static void
prc_api_copy_node(prc_context *ctx, prc_api_product *des, prc_api_product *src)
{
    des->name = src->name;
    des->behavior_bit_field1 = src->behavior_bit_field1;
    des->behavior_bit_field2 = src->behavior_bit_field2;
    des->behavior_is_set = src->behavior_is_set;
    des->type = src->type;
    des->num_children = src->num_children;
    des->children = src->children;
    des->part = src->part;
    des->num_markups = src->num_markups;
    des->markup = src->markup;
    des->location.is_identity = src->location.is_identity;
    memcpy(des->location.matrix, src->location.matrix, sizeof(double) * 16);
    des->file_index = src->file_index;
    des->is_model = src->is_model;
}

/* Work-list entry for the iterative has-tessellations walk below: either a
   product-tree node or an RI (part) node, tagged so both can share one
   heap-allocated stack. */
typedef struct
{
    uint8_t is_product; /* 1 = node is prc_api_product*, 0 = node is prc_api_part* */
    void *node;
} prc_api_tess_check_item;

static int
prc_api_tess_check_push(prc_context *ctx, prc_api_tess_check_item **worklist,
    uint32_t *worklist_size, uint32_t *worklist_capacity, uint8_t is_product, void *node)
{
    if (*worklist_size >= *worklist_capacity)
    {
        prc_api_tess_check_item *new_worklist;
        uint32_t new_capacity = (*worklist_capacity) * 2;
        new_worklist = (prc_api_tess_check_item *)prc_realloc(ctx, *worklist,
            new_capacity * sizeof(prc_api_tess_check_item));
        if (new_worklist == NULL)
            return -1;
        *worklist = new_worklist;
        *worklist_capacity = new_capacity;
    }
    (*worklist)[*worklist_size].is_product = is_product;
    (*worklist)[*worklist_size].node = node;
    (*worklist_size)++;
    return 0;
}

/* Searches the product/RI tree for any tessellation. Iterative (not
   recursive): both the assembly tree and RI (representation item) nesting
   follow the file's structure, which is attacker-controlled and could
   otherwise drive unbounded C-stack recursion. Uses an explicit
   heap-allocated work list instead; short-circuits as soon as one is found,
   same as the original recursive search. */
static uint8_t
prc_api_tree_has_tessellations(prc_context *ctx, prc_api_product *tree)
{
    prc_api_tess_check_item *worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;
    uint8_t found = 0;

    worklist = (prc_api_tess_check_item *)prc_malloc(ctx,
        worklist_capacity * sizeof(prc_api_tess_check_item));
    if (worklist == NULL)
        return 0;
    worklist[worklist_size].is_product = 1;
    worklist[worklist_size].node = tree;
    worklist_size++;

    while (worklist_size > 0 && !found)
    {
        prc_api_tess_check_item item = worklist[--worklist_size];
        uint32_t k;

        if (item.is_product)
        {
            prc_api_product *node = (prc_api_product *)item.node;

            if (node->part != NULL && node->part->tess != NULL)
            {
                found = 1;
                break;
            }

            if (node->markup != NULL)
            {
                for (k = 0; k < node->num_markups; k++)
                {
                    if (node->markup[k].tess != NULL)
                    {
                        found = 1;
                        break;
                    }
                }
                if (found)
                    break;
            }

            if (node->part != NULL && node->part->rep_items != NULL)
            {
                for (k = 0; k < node->part->num_rep_items; k++)
                {
                    if (prc_api_tess_check_push(ctx, &worklist, &worklist_size,
                            &worklist_capacity, 0, &node->part->rep_items[k]) < 0)
                    {
                        prc_free(ctx, worklist);
                        return 0;
                    }
                }
            }

            if (node->num_children > 0)
            {
                for (k = 0; k < node->num_children; k++)
                {
                    if (prc_api_tess_check_push(ctx, &worklist, &worklist_size,
                            &worklist_capacity, 1, &node->children[k]) < 0)
                    {
                        prc_free(ctx, worklist);
                        return 0;
                    }
                }
            }
        }
        else
        {
            prc_api_part *ri = (prc_api_part *)item.node;

            if (ri->tess != NULL)
            {
                found = 1;
                break;
            }

            if (ri->rep_items != NULL)
            {
                for (k = 0; k < ri->num_rep_items; k++)
                {
                    if (prc_api_tess_check_push(ctx, &worklist, &worklist_size,
                            &worklist_capacity, 0, &ri->rep_items[k]) < 0)
                    {
                        prc_free(ctx, worklist);
                        return 0;
                    }
                }
            }
        }
    }

    prc_free(ctx, worklist);
    return found;
}

static void
prc_api_helper_init_unique_id(prc_context *ctx, prc_unique_id *unique_id)
{
    unique_id->unique_id0 = 0;
    unique_id->unique_id1 = 0;
    unique_id->unique_id2 = 0;
    unique_id->unique_id3 = 0;
}

uint32_t
prc_api_helper_get_biased_file_index_from_unique_id(prc_context *ctx, prc_api_data data,
                                                    prc_unique_id unique_id)
{
    prc_data *data_in = (prc_data *)data;
    uint32_t k;

    for (k = 0; k < data_in->file_structure_count; k++)
    {
        if (data_in->file_struct[k].header->unique_id_file.unique_id0 == unique_id.unique_id0 &&
            data_in->file_struct[k].header->unique_id_file.unique_id1 == unique_id.unique_id1 &&
            data_in->file_struct[k].header->unique_id_file.unique_id2 == unique_id.unique_id2 &&
            data_in->file_struct[k].header->unique_id_file.unique_id3 == unique_id.unique_id3)
        {
            return k + 1;
        }
    }
    return 0;
}

/* Used in exact geometry to find the shell and face indices given a flat
   index that goes through all the faces that lie in the shell */
int
prc_api_helper_exact_geom_flat_face_to_shell_face(prc_context *ctx,
    const prc_api_tess *input_tess, uint32_t flat_face_index,
    uint32_t *shell_index_out, uint32_t *face_index_out)
{
    uint32_t shell_index;
    uint32_t running_face_count = 0;

    if (input_tess == NULL || shell_index_out == NULL || face_index_out == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER,
            "Invalid input in prc_api_helper_exact_geom_flat_face_to_shell_face\n");
        return PRC_API_ERROR_PARAMETER;
    }

    for (shell_index = 0; shell_index < input_tess->num_shells; shell_index++)
    {
        uint32_t shell_face_count = input_tess->shells[shell_index].num_faces;

        if (UINT32_MAX - running_face_count < shell_face_count)
        {
            prc_error(ctx, PRC_API_ERROR_PARAMETER,
                "Face count overflow in prc_api_helper_exact_geom_flat_face_to_shell_face\n");
            return PRC_API_ERROR_PARAMETER;
        }

        if (flat_face_index < running_face_count + shell_face_count)
        {
            *shell_index_out = shell_index;
            *face_index_out = flat_face_index - running_face_count;
            return 0;
        }
        running_face_count += shell_face_count;
    }

    prc_error(ctx, PRC_API_ERROR_PARAMETER,
        "Flat face index out of range in prc_api_helper_exact_geom_flat_face_to_shell_face\n");
    return PRC_API_ERROR_PARAMETER;
}

/*
 * Style pool helpers - allocate a contiguous pool of prc_api_object_style
 * nodes, hand out nodes by index, and free the pool.
 *
 * Design:
 *  - Capacity = num_products + num_parts + num_markups (clamped by a safe cap).
 *  - prc_internal_api_style_pool_alloc returns NULL on OOM or if the pool
 *    is exhausted.
 *  - Pool memory is owned by the reserve and freed with prc_internal_api_style_pool_free.
 *
 * Uses existing allocator wrappers: prc_calloc / prc_realloc / prc_free.
 */

static int
prc_internal_api_style_pool_init(prc_context *ctx, prc_api_child_reserve *reserve,
    uint32_t num_products, uint32_t num_parts, uint32_t num_markups)
{
    uint64_t requested = (uint64_t)num_products + (uint64_t)num_parts + (uint64_t)num_markups;
    uint32_t capacity;

    if (reserve == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "reserve is NULL in prc_internal_api_style_pool_init\n");
        return PRC_ERROR_INTERNAL;
    }

    if (requested == 0)
    {
        /* ensure a small pool so callers may still allocate a node */
        capacity = 1;
    }
    else if (requested > PRC_STYLE_POOL_MAX_CAPACITY)
    {
        capacity = PRC_STYLE_POOL_MAX_CAPACITY;
    }
    else if (requested > UINT32_MAX)
    {
        capacity = PRC_STYLE_POOL_MAX_CAPACITY;
    }
    else
    {
        capacity = (uint32_t)requested;
    }

    reserve->style_pool = (prc_api_object_style *)prc_calloc(ctx, sizeof(prc_api_object_style), capacity);
    if (reserve->style_pool == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_internal_api_style_pool_init\n");
        reserve->style_pool_capacity = 0;
        reserve->style_pool_index = 0;
        return PRC_ERROR_MEMORY;
    }

    reserve->style_pool_capacity = capacity;
    reserve->style_pool_index = 0;

    return 0;
}

static prc_api_object_style *
prc_internal_api_style_pool_alloc(prc_context *ctx, prc_api_child_reserve *reserve)
{
    prc_api_object_style *node;

    if (reserve == NULL || reserve->style_pool == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "reserve or style_pool is NULL in prc_internal_api_style_pool_alloc\n");
        return NULL;
    }

    if (reserve->style_pool_index >= reserve->style_pool_capacity)
    {
        /* pool exhausted */
        prc_error(ctx, PRC_ERROR_INTERNAL, "Style pool exhausted (capacity=%u)\n", reserve->style_pool_capacity);
        return NULL;
    }

    node = &reserve->style_pool[reserve->style_pool_index++];
    /* Clear/initialize fields to safe defaults in case node was reused */
    node->file_index = UINT32_MAX;
    node->base_with_graphics = NULL;
    node->num_entity_references = 0;
    node->entity_references = NULL;
    node->parent = NULL;
    node->children = NULL;
    node->num_children = 0;

    return node;
}

static void
prc_api_helper_set_inheritance_detail(prc_context *ctx,
    prc_internal_detail_inheritance *inheritance, uint32_t biased_index, uint32_t file_index)
{
    inheritance->has_inheritance = 1;
    inheritance->inherited_file_index = file_index;
    inheritance->inherited_value = biased_index;
}

/* Deal with the inheritence, product to product, product to part, part to RI,
   RI to RI */
static void
prc_api_helper_set_inheritance_data(prc_context *ctx,
    prc_internal_inheritance *parent_inherit, prc_graphics_content *parent_graphics,
    prc_internal_inheritance *child_inherit, uint32_t file_index)
{
    /* We deal with each of these separately since they could trickle through
       on their own with transparency not being inherited but color being
       inherited for example. We also have to deal with inheriting the current
       value vs something that was previously inherited */
    if (parent_graphics->behavior_bit_field1 & PRC_GRAPHICS_ChildHeritColor)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->color,
            parent_graphics->biased_index_of_line_style, file_index);
        child_inherit->has_any_inheritance = 1;
    }
    else if (parent_inherit->has_any_inheritance && parent_inherit->color.has_inheritance)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->color,
            parent_inherit->color.inherited_value,
            parent_inherit->color.inherited_file_index);
        child_inherit->has_any_inheritance = 1;
    }

    if (parent_graphics->behavior_bit_field1 & PRC_GRAPHICS_ChildHeritTransparency)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->transparency,
            parent_graphics->biased_index_of_line_style, file_index);
        child_inherit->has_any_inheritance = 1;
    }
    else if (parent_inherit->has_any_inheritance && parent_inherit->transparency.has_inheritance)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->transparency,
            parent_inherit->transparency.inherited_value,
            parent_inherit->transparency.inherited_file_index);
        child_inherit->has_any_inheritance = 1;
    }

    if (parent_graphics->behavior_bit_field1 & PRC_GRAPHICS_ChildHeritLinePattern)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->line_pattern,
            parent_graphics->biased_index_of_line_style, file_index);
        child_inherit->has_any_inheritance = 1;
    }
    else if (parent_inherit->has_any_inheritance && parent_inherit->line_pattern.has_inheritance)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->line_pattern,
            parent_inherit->line_pattern.inherited_value,
            parent_inherit->line_pattern.inherited_file_index);
        child_inherit->has_any_inheritance = 1;
    }

    if (parent_graphics->behavior_bit_field1 & PRC_GRAPHICS_ChildHeritLineWidth)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->line_width,
            parent_graphics->biased_index_of_line_style, file_index);
        child_inherit->has_any_inheritance = 1;
    }
    else if (parent_inherit->has_any_inheritance && parent_inherit->line_width.has_inheritance)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->line_width,
            parent_inherit->line_width.inherited_value,
            parent_inherit->line_width.inherited_file_index);
        child_inherit->has_any_inheritance = 1;
    }

    if (parent_graphics->behavior_bit_field1 & PRC_GRAPHICS_ChildHeritShow)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->show,
            parent_graphics->biased_index_of_line_style, file_index);
        child_inherit->has_any_inheritance = 1;
    }
    else if (parent_inherit->has_any_inheritance && parent_inherit->show.has_inheritance)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->show,
            parent_inherit->show.inherited_value,
            parent_inherit->show.inherited_file_index);
        child_inherit->has_any_inheritance = 1;
    }

    if (parent_graphics->behavior_bit_field1 & PRC_GRAPHICS_ChildHeritLayer)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->layer,
            parent_graphics->biased_index_of_line_style, file_index);
        child_inherit->has_any_inheritance = 1;
    }
    else if (parent_inherit->has_any_inheritance && parent_inherit->layer.has_inheritance)
    {
        prc_api_helper_set_inheritance_detail(ctx, &child_inherit->layer,
            parent_inherit->layer.inherited_value,
            parent_inherit->layer.inherited_file_index);
        child_inherit->has_any_inheritance = 1;
    }
}

/* Adds n to one of the counts that prc_api_prep_model_tree gives, which size the arrays of the
   tree. A count is a uint32_t, and the pass adds the same product occurrence's numbers again
   for each route that reaches it, so on a file that fans out it can run past the largest
   value; wrapped, the arrays would be sized short of what is needed. Returns 0, or -1 and
   leaves the count as it was when the sum would not fit. */
static int
prc_api_count_add(uint32_t *total, uint32_t n)
{
    if (n > UINT32_MAX - *total)
        return -1;
    *total += n;
    return 0;
}

/* Counts the item types in the representation items. Iterative (not
   recursive): RI_Set nesting follows the file's structure, which is
   attacker-controlled and could otherwise drive unbounded C-stack recursion.
   Uses an explicit heap-allocated work list instead. Returns 0 on success,
   PRC_ERROR_MEMORY if the work list couldn't grow -- unlike a void return,
   this lets the caller (which uses the resulting count to size later
   allocations) abort rather than silently proceed with an undercount. */
static int
prc_api_helper_get_ri_items(prc_context *ctx, prc_ri *ri, uint32_t *num_rep_items,
                            uint32_t file_index)
{
    prc_ri **worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;

    worklist = (prc_ri **)prc_malloc(ctx, worklist_capacity * sizeof(prc_ri *));
    if (worklist == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_get_ri_items\n");
        return PRC_ERROR_MEMORY;
    }
    worklist[worklist_size++] = ri;

    while (worklist_size > 0)
    {
        prc_ri *curr = worklist[--worklist_size];

        if (curr->representation_type == PRC_TYPE_RI_Set)
        {
            uint32_t k;
            if (prc_api_count_add(num_rep_items, 1) < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Count of parts too large in prc_api_helper_get_ri_items\n");
                prc_free(ctx, worklist);
                return PRC_ERROR_PARSE;
            }
            for (k = 0; k < curr->ri_set->number_of_items; k++)
            {
                prc_api_helper_set_inheritance_data(ctx, &curr->item_content.style_inheritance,
                    &curr->item_content.base.graphics_content,
                    &curr->ri_set->rep_items[k].item_content.style_inheritance, file_index);

                if (worklist_size >= worklist_capacity)
                {
                    prc_ri **new_worklist;
                    worklist_capacity *= 2;
                    new_worklist = (prc_ri **)prc_realloc(ctx, worklist,
                        worklist_capacity * sizeof(prc_ri *));
                    if (new_worklist == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_get_ri_items\n");
                        prc_free(ctx, worklist);
                        return PRC_ERROR_MEMORY;
                    }
                    worklist = new_worklist;
                }
                worklist[worklist_size++] = &curr->ri_set->rep_items[k];
            }
        }
        else
        {
            if (prc_api_count_add(num_rep_items, 1) < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Count of parts too large in prc_api_helper_get_ri_items\n");
                prc_free(ctx, worklist);
                return PRC_ERROR_PARSE;
            }
        }
    }

    prc_free(ctx, worklist);
    return 0;
}

/* The deepest product occurrence the counting pass will follow, counting each step
   to a prototype or to a child as one level.

   The tree is read from the file, which can name a product occurrence as its own
   prototype or as a child of one of its descendants. Followed, that never ends. A
   product occurrence reached by more than one route is a different matter and is
   allowed: one prototype used by many occurrences is ordinary, and each use counts as
   its own product, so a record of what had been visited would be wrong. What a cycle
   cannot do is stay shallow, so the depth is limited.

   This limit is a choice made by this library; ISO 14739-1 does not state one. It comes
   from a measurement (29 December 2026): of 2803 files in the corpus, 2527 have a
   product tree, and the deepest was 19 levels (ENGINE-TYPE-01-2-LITER_3D.stream-496.prc
   in the prc-db collection). The limit is about 200 times that. A model deeper than
   this is refused, not counted. Raise it if a real model needs more. */
#define PRC_API_MAX_PRODUCT_DEPTH 4096u

/* A recusive method that goes through all the trees and figures out what we
   need to allocate node wise. It also looks at the bit behavior fields as
   we traverse the tree, looking at the ChildHerit settings to catch cases
   where the RI leaves (children) inherit the style, transparency of a parent.
   The spec is not clear on this. There is also a ParentHerit case which makes
   no sense and would involve going through the tree backwards. We will ignore
   that for now. */
typedef struct
{
    uint32_t file_index;
    uint32_t depth;
    prc_asm_product_occurrence *product;
} prc_api_count_items_work;

static int
prc_api_count_items_push(prc_context *ctx, prc_api_count_items_work **worklist,
    uint32_t *worklist_size, uint32_t *worklist_capacity, uint32_t file_index,
    uint32_t depth, prc_asm_product_occurrence *product)
{
    if (*worklist_size >= *worklist_capacity)
    {
        prc_api_count_items_work *new_worklist;
        uint32_t new_capacity = (*worklist_capacity) * 2;
        new_worklist = (prc_api_count_items_work *)prc_realloc(ctx, *worklist,
            new_capacity * sizeof(prc_api_count_items_work));
        if (new_worklist == NULL)
            return -1;
        *worklist = new_worklist;
        *worklist_capacity = new_capacity;
    }
    (*worklist)[*worklist_size].file_index = file_index;
    (*worklist)[*worklist_size].depth = depth;
    (*worklist)[*worklist_size].product = product;
    (*worklist_size)++;
    return 0;
}

/* The product occurrence that supplies this one's content, as an index into the
   product array of the file structure the reference names (biased, 0 for none).
   Normally that is its prototype. An occurrence that has neither a part nor a
   prototype but names external data is an empty stand-in for the product in the
   other file structure: the Pump's assemblies (3D_PDF_Pump_Maintenance_Manual.
   stream-359) are 81 such stand-ins, and the parts are all in the products they
   name, so without this none of them is reached. */
static uint32_t
prc_api_helper_content_source_index(const prc_references_of_product_occurrence *refs)
{
    if (refs->biased_index_prototype != 0)
        return refs->biased_index_prototype;
    if (refs->biased_index_part == 0 && refs->biased_index_external_data != 0)
        return refs->biased_index_external_data;
    return 0;
}

/* Whether an MKP_AnnotationItem of the markup data, or of an MKP_AnnotationSet in it, names the markup
   whose unique_id is given. */
static uint8_t
prc_api_helper_annotation_names_markup(const prc_annotation_entity *entities, uint32_t count,
    uint32_t markup_unique_id, uint32_t depth)
{
    uint32_t k;

    for (k = 0; k < count && entities != NULL; k++)
    {
        if (entities[k].tag == PRC_TYPE_MKP_AnnotationItem)
        {
            if (entities[k].item.unique_id.unique_id == markup_unique_id)
                return 1;
        }
        else if (entities[k].tag == PRC_TYPE_MKP_AnnotationSet && depth < 8)
        {
            if (prc_api_helper_annotation_names_markup(entities[k].set.annotations,
                    entities[k].set.number_of_annotations, markup_unique_id, depth + 1))
                return 1;
        }
    }
    return 0;
}

/* The number of markups of the markup data of a part definition that an MKP_AnnotationItem names (by
   unique_id). Adobe Acrobat draws the markup of a part definition only where an item names it: in the
   Datalogics mkpgate files (10 December 2026) the file with an item shows the markup and the file without
   one shows none, and no node in its model tree. This is the number of markups of the part definition
   that the tree and the counts take. */
static uint32_t
prc_api_helper_named_markup_count(const prc_markup_data *markups)
{
    uint32_t k, named = 0;

    for (k = 0; k < markups->number_of_markups; k++)
    {
        if (prc_api_helper_annotation_names_markup(markups->annotation_entities,
                markups->number_of_annotation_entities, markups->markups[k].base.base.unique_id, 0))
            named++;
    }
    return named;
}

/* A method that goes through all the trees and figures out what we need to
   allocate node wise. It also looks at the bit behavior fields as we traverse
   the tree, looking at the ChildHerit settings to catch cases where the RI
   leaves (children) inherit the style, transparency of a parent. The spec is
   not clear on this. There is also a ParentHerit case which makes no sense
   and would involve going through the tree backwards. We will ignore that
   for now.

   Iterative (not recursive): the product-occurrence tree (prototypes and
   children) follows the file's assembly structure, which is
   attacker-controlled and could otherwise drive unbounded C-stack recursion.
   Uses an explicit heap-allocated work list instead. Traversal order differs
   from the original strict pre-order recursion (this is a LIFO stack), but
   every node is still visited exactly once and each style_inheritance write
   still happens on the parent before the child is ever popped/processed, so
   the resulting counts and inheritance data are unaffected. */
static int
prc_api_helper_count_items(prc_context *ctx, prc_api_data data, uint32_t num_files,
    uint32_t curr_file_index, prc_asm_product_occurrence *product, uint32_t *num_parts,
    uint32_t *num_products, uint32_t *num_markups)
{
    prc_data *data_in = (prc_data *)data;
    prc_api_count_items_work *worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;
    int result = 0;

    worklist = (prc_api_count_items_work *)prc_malloc(ctx,
        worklist_capacity * sizeof(prc_api_count_items_work));
    if (worklist == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_count_items\n");
        return PRC_ERROR_MEMORY;
    }
    worklist[worklist_size].file_index = curr_file_index;
    worklist[worklist_size].depth = 0;
    worklist[worklist_size].product = product;
    worklist_size++;

    while (worklist_size > 0)
    {
        prc_api_count_items_work item = worklist[--worklist_size];
        uint32_t work_curr_file_index = item.file_index;

        if (item.depth > PRC_API_MAX_PRODUCT_DEPTH)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Product occurrences nested deeper than PRC_API_MAX_PRODUCT_DEPTH in prc_api_helper_count_items\n");
            result = PRC_ERROR_PARSE;
            goto cleanup;
        }
        prc_asm_product_occurrence *work_product = item.product;
        uint32_t number_of_child_product_occurrences =
            work_product->references_product_occurrence.number_of_child_product_occurrences;
        prc_references_of_product_occurrence *product_refs =
            &work_product->references_product_occurrence;
        prc_unique_id file_id;
        uint32_t k;
        prc_asm_product_occurrence *child_product;
        int code;
        prc_asm_parts_definition *part;
        uint32_t biased_file_index;
        uint32_t file_index = work_curr_file_index;
        prc_asm_product_occurrence *prototype_product;
        uint8_t wants_cross_file_ref = 0;

        prc_api_helper_init_unique_id(ctx, &file_id);

        /* Include this product. Each count is added to through prc_api_count_add, which
           refuses a sum that would not fit. */
        if (prc_api_count_add(num_products, 1) < 0)
            goto count_too_large;

        /* Check if it has any markups */
        if (work_product->markups.number_of_markups > 0)
        {
            /* For the 3D PMI child that contains all the markups */
            if (prc_api_count_add(num_products, 1) < 0 ||
                prc_api_count_add(num_markups, work_product->markups.number_of_markups) < 0)
                goto count_too_large;
        }

        if (product_refs->biased_index_prototype != 0 && product_refs->prototype_in_same_file_structure.flag == 0)
        {
            file_id = product_refs->prototype_in_same_file_structure.unique_id;
            wants_cross_file_ref = 1;
        }

        if (product_refs->biased_index_external_data != 0 && product_refs->external_data_in_same_file_structure.flag == 0)
        {
            file_id = product_refs->external_data_in_same_file_structure.unique_id;
            wants_cross_file_ref = 1;
        }

        biased_file_index = wants_cross_file_ref
            ? prc_api_helper_get_biased_file_index_from_unique_id(ctx, data, file_id) : 0;
        if (biased_file_index != 0)
        {
            file_index = biased_file_index - 1;
        }

        /* biased_index_part/biased_index_prototype below are indices into
           the file structure named by file_id, not necessarily the current
           product's own file. If that file structure was requested but
           isn't among the ones currently loaded (e.g. a deliberately-
           isolated single-file-structure slice of a larger assembly, or any
           file missing an external reference target), file_index is still
           whatever it defaulted to above (the current product's own file) --
           using it would walk that file's part/product arrays with an index
           meant for a different, absent file. Skip both blocks below rather
           than reading out of range. */
        if (wants_cross_file_ref && biased_file_index == 0)
        {
            /* leave part/prototype unprocessed for this product */
        }
        else if (product_refs->biased_index_part != 0)
        {
            if (!prc_api_helper_tree_index_ok(data_in, file_index, product_refs->biased_index_part, 1))
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Part index past the end of the tree\n");
                result = PRC_ERROR_PARSE;
                goto cleanup;
            }
            part = &data_in->file_struct[file_index].tree->parts[product_refs->biased_index_part - 1];

            /* Include this part */
            if (prc_api_count_add(num_parts, 1) < 0)
                goto count_too_large;

            /* Markup held by the part definition, which carries the same markup
               data as an occurrence: it gets a 3D PMI node under the occurrence,
               as the occurrence's own does. Counted whether or not the occurrence
               has its own, so that the reserve is never short; the pass that
               builds the tree takes the occurrence's own markup first and the
               part's where it has none. In the Datalogics mkpstipple files
               (10 December 2026) all the markup is on the part definition. */
            if (prc_api_helper_named_markup_count(&part->markups) > 0)
            {
                if (prc_api_count_add(num_products, 1) < 0 ||
                    prc_api_count_add(num_markups, prc_api_helper_named_markup_count(&part->markups)) < 0)
                    goto count_too_large;
            }

            /* Do any inheritence */
            prc_api_helper_set_inheritance_data(ctx, &work_product->style_inheritance,
                &work_product->base.graphics_content, &part->style_inheritance, file_index);

            /* Now count through all its rep items. These effect the parts count */
            for (k = 0; k < part->num_rep_items; k++)
            {
                prc_api_helper_set_inheritance_data(ctx, &part->style_inheritance,
                    &part->base.graphics_content, &part->rep_items[k].item_content.style_inheritance,
                    file_index);
                code = prc_api_helper_get_ri_items(ctx, &part->rep_items[k], num_parts, file_index);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_api_helper_get_ri_items\n");
                    result = code;
                    goto cleanup;
                }
            }
        }

        /* These are refs to the product. Continue to drill. Product is added in
            this call so don't add it here. Guarded by the same
            wants_cross_file_ref/biased_file_index check as the part block
            above -- see its comment. */
        if (!(wants_cross_file_ref && biased_file_index == 0) &&
            prc_api_helper_content_source_index(product_refs) != 0)
        {
            uint32_t source_index = prc_api_helper_content_source_index(product_refs);

            if (!prc_api_helper_tree_index_ok(data_in, file_index, source_index, 0))
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Prototype index past the end of the tree\n");
                result = PRC_ERROR_PARSE;
                goto cleanup;
            }
            prototype_product =
                &data_in->file_struct[file_index].tree->products[source_index - 1];
            prc_api_helper_set_inheritance_data(ctx, &work_product->style_inheritance,
                &prototype_product->base.graphics_content, &prototype_product->style_inheritance,
                file_index);
            if (prc_api_count_items_push(ctx, &worklist, &worklist_size, &worklist_capacity,
                    file_index, item.depth + 1, prototype_product) < 0)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_count_items\n");
                result = PRC_ERROR_MEMORY;
                goto cleanup;
            }
        }

        if (number_of_child_product_occurrences > 0)
        {
            /* Note that these are in the curr_file_index. It is a little confusing
               because the parent may be referencing another file. But we treat
               this parents children as being in the current file. */
            for (k = 0; k < number_of_child_product_occurrences; k++)
            {
                if (product_refs->index_child_occurrence[k] >= (data_in->file_struct[work_curr_file_index].tree->product_count - 1))
                {
                    prc_error(ctx, PRC_API_INDEX, "Child reference index out of range in prc_api_helper_add_items\n");
                    result = PRC_API_INDEX;
                    goto cleanup;
                }
                child_product = &data_in->file_struct[work_curr_file_index].tree->products[product_refs->index_child_occurrence[k]];

                /* Check if we need to set any of the inheritance data in the child
                   based upon what is in the parent */
                prc_api_helper_set_inheritance_data(ctx, &work_product->style_inheritance,
                    &work_product->base.graphics_content, &child_product->style_inheritance,
                    file_index);

                /* Product is added in this call, so don't do it here */
                if (prc_api_count_items_push(ctx, &worklist, &worklist_size, &worklist_capacity,
                        work_curr_file_index, item.depth + 1, child_product) < 0)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_count_items\n");
                    result = PRC_ERROR_MEMORY;
                    goto cleanup;
                }
            }
        }
    }

    goto cleanup;

count_too_large:
    prc_error(ctx, PRC_ERROR_PARSE, "Count of parts, products or markups too large in prc_api_helper_count_items\n");
    result = PRC_ERROR_PARSE;

cleanup:
    prc_free(ctx, worklist);
    return result;
}

/* Reworked version which starts out with the last product in the last file and
   recursively works its way through the data. This is the first call in
   and we have to start at a special place (last product in last file). */
/* The most roots the model tree takes from a ModelFile; further ones are left out. */
#define PRC_API_MAX_MODEL_ROOTS 64

/* The most faces of exact geometry that all the parts of a file may hold together, counted once for each part that
   names the body. The most in any file of the test corpus is 17,545. Each is 160 bytes, so this is 160 MB. This
   is a limit of the library, not of the format. */
#define PRC_API_MAX_EXACT_GEOM_FACE_RECORDS 1000000u

/* The roots of the model tree: the product occurrences the ModelFile lists
   (Table 36), each found by the unique identifier of its file structure and
   its biased index among that structure's product occurrences. Adobe Acrobat
   draws every one: 3D_PDF_Mounted_Airless_Sprayer_Maintenance.stream-154 in
   the public prc-db collection lists two, the assembly in file structure 75
   and, in 76, a second assembly that holds a removed copy of the first and a
   handle, and Acrobat draws both. A file whose ModelFile lists none that can
   be found has the one root it had before, the last product occurrence of
   the last file structure. Returns the number of roots. */
static uint32_t
prc_api_helper_model_roots(prc_context *ctx, prc_api_data data, uint32_t *root_files,
    prc_asm_product_occurrence **root_products)
{
    prc_data *data_in = (prc_data *)data;
    uint32_t last_file_index;
    const prc_type_asm_modelfile *model;
    prc_asm_file_structure_tree *last_tree;
    uint32_t n = 0, k;

    /* A file with no file structures has no roots. Without this the index below wraps. */
    if (data_in->file_structure_count == 0 || data_in->file_struct == NULL)
        return 0;
    last_file_index = data_in->file_structure_count - 1;
    model = data_in->file_struct[last_file_index].model;
    last_tree = data_in->file_struct[last_file_index].tree;

    if (model != NULL && model->product_occurences != NULL)
    {
        for (k = 0; k < model->number_of_root_product_occurrences && n < PRC_API_MAX_MODEL_ROOTS; k++)
        {
            const prc_product_occurrence_reference *ref = &model->product_occurences[k];
            uint32_t biased_file = prc_api_helper_get_biased_file_index_from_unique_id(ctx, data,
                ref->unique_id);
            prc_asm_file_structure_tree *tree;

            if (biased_file == 0 || ref->root_index == 0)
                continue;
            tree = data_in->file_struct[biased_file - 1].tree;
            if (tree == NULL || tree->products == NULL || ref->root_index > tree->product_count)
                continue;
            root_files[n] = biased_file - 1;
            root_products[n++] = &tree->products[ref->root_index - 1];
        }
    }
    if (n == 0 && last_tree != NULL && last_tree->products != NULL && last_tree->product_count > 0)
    {
        root_files[0] = last_file_index;
        root_products[0] = &last_tree->products[last_tree->product_count - 1];
        n = 1;
    }
    /* A last file structure whose sections gave no tree (a count of sections of zero is read as
       an empty structure) has no root: the model then has no products, and is not dereferenced. */
    return n;
}

PRC_EXPORT int
prc_api_prep_model_tree(prc_context *ctx, prc_api_data data, uint32_t *num_parts,
                        uint32_t *num_products, uint32_t *num_markups)
{
    prc_data *data_in = (prc_data *)data;
    prc_asm_product_occurrence *root_products[PRC_API_MAX_MODEL_ROOTS];
    uint32_t root_files[PRC_API_MAX_MODEL_ROOTS];
    uint32_t num_roots, k;
    int code;
    uint32_t num_files;

    num_files = data_in->file_structure_count;
    num_roots = prc_api_helper_model_roots(ctx, data, root_files, root_products);

    *num_parts = 0;
    *num_markups = 0;
    *num_products = 1;
    /* We start with 1 for the model node; prc_api_helper_count_items counts
       each root it starts from */

   /* This is a recursive method to count the parts, products and markups
      so that we can allocate the proper amount of space. */
    for (k = 0; k < num_roots; k++)
    {
        code = prc_api_helper_count_items(ctx, data, num_files, root_files[k],
                                          root_products[k], num_parts, num_products,
                                          num_markups);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_api_helper_add_items\n");
            return code;
        }
    }
    return 0;
}

/* Get the attributes and copy them into the api product type which will be
   in the model tree. */
static int
prc_api_helper_get_attributes(prc_context *ctx, prc_api_attributes *api_attributes,
    prc_attribute_data *attribute_data_in)
{
    uint32_t k, j;
    uint32_t num_base_attributes = attribute_data_in->attribute_count;

    if (num_base_attributes > 0)
    {
        api_attributes->num_base_attributes = num_base_attributes;
        api_attributes->base_attributes = (prc_api_attribute_base *)prc_calloc(ctx,
            num_base_attributes, sizeof(prc_api_attribute_base));
        if (api_attributes->base_attributes == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
            return PRC_ERROR_MEMORY;
        }

        for (j = 0; j < num_base_attributes; j++)
        {
            prc_misc_attribute *attribute_data = &attribute_data_in->attributes[j];
            prc_api_attribute_base *api_base_attr = &api_attributes->base_attributes[j];

            /* Deal with the title for the base attributes */
            if (attribute_data->attribute_title.string_title.string != NULL)
            {
                api_base_attr->attribute_base_title = (char *)prc_calloc(ctx,
                    strlen((const char *)attribute_data->attribute_title.string_title.string) + 1, sizeof(char));
                if (api_base_attr->attribute_base_title == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
                    return PRC_ERROR_MEMORY;
                }
                memcpy(api_base_attr->attribute_base_title,
                    attribute_data->attribute_title.string_title.string,
                    strlen((const char *)attribute_data->attribute_title.string_title.string));
            }
            else
            {
                /* It may be one of the integer type titles */
                uint32_t title_int = attribute_data->attribute_title.integer_title;
                if (title_int >= prc_misc_attribute_TITLE && title_int < prc_misc_attribute_MAX)
                {
                    api_base_attr->attribute_base_title = (char *)prc_calloc(ctx,
                        strlen(prc_misc_attribute_NAMES[title_int]) + 1, sizeof(char));
                    if (api_base_attr->attribute_base_title == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
                        return PRC_ERROR_MEMORY;
                    }
                    memcpy(api_base_attr->attribute_base_title,
                        prc_misc_attribute_NAMES[title_int],
                        strlen(prc_misc_attribute_NAMES[title_int]) + 1);
                }
                else
                    api_base_attr->attribute_base_title = NULL;
            }

            /* Now all the sub attributes of this one. This is almost always 1 */
            if (attribute_data->number_attributes > 0)
            {
                api_base_attr->num_attributes = attribute_data->number_attributes;
                api_base_attr->attributes = (prc_api_attribute_entry *)prc_calloc(ctx,
                    attribute_data->number_attributes, sizeof(prc_api_attribute_entry));
                if (api_base_attr->attributes == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
                    return PRC_ERROR_MEMORY;
                }

                /* Now step through all the sub attributes */
                for (k = 0; k < attribute_data->number_attributes; k++)
                {
                    prc_api_attribute_entry *api_attr = &api_base_attr->attributes[k];
                    prc_attribute_key_value *prc_attr = &attribute_data->attributes[k];

                    if (prc_attr->title.string_title.string != NULL)
                    {
                        api_attr->entry_title = (char *)prc_calloc(ctx,
                            strlen((const char *)prc_attr->title.string_title.string) + 1, sizeof(char));
                        if (api_attr->entry_title == NULL)
                        {
                            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
                            return PRC_ERROR_MEMORY;
                        }
                        memcpy(api_attr->entry_title, prc_attr->title.string_title.string,
                            strlen((const char *)prc_attr->title.string_title.string));
                    }
                    else
                    {
                        api_attr->entry_title = NULL;
                    }

                    switch (prc_attr->type)
                    {
                    case PRC_ATTRIBUTE_TYPE_INT:
                        api_attr->type = PRC_API_INTEGER_ATTRIBUTE;
                        api_attr->value_integer = prc_attr->value_integer;
                        break;
                    case PRC_ATTRIBUTE_TYPE_DOUBLE:
                        api_attr->type = PRC_API_DOUBLE_ATTRIBUTE;
                        api_attr->value_double = prc_attr->value_double;
                        break;
                    case PRC_ATTRIBUTE_TYPE_TIME32:
                        api_attr->type = PRC_API_VALUE_SECS_INTEGER_ATTRIBUTE;
                        api_attr->value_secs_integer = prc_attr->value_secs_integer;
                        break;
                    case PRC_ATTRIBUTE_TYPE_CHAR_UTF8:
                        api_attr->type = PRC_API_STRING_ATTRIBUTE;
                        /* val_string.string is NULL whenever null_flag is set
                           (no string value at all, e.g. an empty CHAR_UTF8
                           attribute) -- confirmed the hard way via a crash
                           (strlen on NULL) reading a real-world file with
                           exactly this attribute shape. Produce an empty
                           string instead of dereferencing NULL. */
                        if (prc_attr->val_string.null_flag || prc_attr->val_string.string == NULL)
                        {
                            api_attr->value_string = (char *)prc_calloc(ctx, 1, sizeof(char));
                            if (api_attr->value_string == NULL)
                            {
                                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
                                return PRC_ERROR_MEMORY;
                            }
                            break;
                        }
                        api_attr->value_string = (char *)prc_calloc(ctx,
                            strlen((const char *)prc_attr->val_string.string) + 1, sizeof(char));
                        if (api_attr->value_string == NULL)
                        {
                            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper _get_attributes\n");
                            return PRC_ERROR_MEMORY;
                        }
                        memcpy(api_attr->value_string, prc_attr->val_string.string,
                            strlen((const char *)prc_attr->val_string.string));
                        break;

                    case PRC_ATTRIBUTE_TYPE_TIME64:
                        api_attr->type = PRC_API_VALUE_TIME_ATTRIBUTE;
                        api_attr->value_time = ((uint64_t)prc_attr->value_time_msp) << 32 | prc_attr->value_time_lsp;
                        break;

                    default:
                        prc_error(ctx, PRC_ERROR_INTERNAL, "Unknown attribute type in prc_api_helper _get_attributes\n");
                        return PRC_ERROR_INTERNAL;
                    }
                }
            }
            else
            {
                api_base_attr->num_attributes = 0;
                api_base_attr->attributes = NULL;
            }
        }
    }
    else
    {
        api_attributes->num_base_attributes = 0;
        api_attributes->base_attributes = NULL;
    }
    return 0;
}

static int
prc_api_helper_init_model_node(prc_context *ctx, prc_api_product *product,
    const prc_type_asm_modelfile *model_in)
{
    static const char default_model_name[] = "Model";
    const unsigned char *file_name = NULL;
    size_t len_name;

    /* Prefer the name actually stored in the PRC_TYPE_ASM_ModelFile's own
       ContentPRCBase (same == 0 means a name follows), falling back to the
       generic "Model" placeholder only when the file carries none -- most
       PRC producers never set this field, hence the fallback. --
       Oddly Adobe always seems to set this to Model so lets do the same */
    if (model_in != NULL && model_in->base.name.same == 0 &&
        model_in->base.name.name.string != NULL && 0)
    {
        file_name = model_in->base.name.name.string;
    }

    product->is_model = 1;
    product->behavior_bit_field1 = 0;
    product->behavior_bit_field2 = 0;
    product->behavior_is_set = 0;
    len_name = (file_name != NULL) ? strlen((const char *)file_name)
                                    : strlen(default_model_name);
    product->name = (char *)prc_calloc(ctx, len_name + 1, sizeof(char));
    if (product->name == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_initialize_node\n");
        return PRC_ERROR_MEMORY;
    }
    memcpy(product->name, (file_name != NULL) ? (const char *)file_name : default_model_name, len_name);
    product->type = PRC_API_NODE_PRODUCT;
    product->num_children = 1;
    product->part = NULL;
    product->num_markups = 0;
    product->markup = NULL;
    product->file_index = 0;
    product->reserved = NULL;
    product->location.is_identity = 1;

    return 0;
}

/* Modified: create and attach style nodes for parts and RIs.
   - prc_api_helper_add_part now accepts reserve and parent_style.
   - prc_api_helper_add_ri now accepts parent_style and creates an RI style node,
     recursing with that node as parent so RI->RI chains become style children.
   - Caller updated in prc_api_helper_add_product to pass reserve and product_style.
*/

/* Forward declaration so callers above the definition don't get an implicit-int.
   This prevents MSVC treating prc_add_style_data as returning int. */
static prc_api_object_style *
prc_add_style_data(prc_context *ctx, prc_api_child_reserve *reserve,
    void *product_part_RI, prc_internal_api_object_type object_type, uint32_t file_index,
    prc_api_object_style *parent);

/* Adjusted: return the created style pointer so callers can pass it to RIs.
   Returns NULL on error. */
static prc_api_object_style *
prc_api_helper_add_part(prc_context *ctx, char *parent_name, int32_t file_index,
    prc_api_part *api_part, prc_asm_parts_definition *prc_part,
    uint32_t parent_biased_style_index,
    uint32_t parent_biased_style_file_index,
    prc_api_child_reserve *reserve,
    prc_api_object_style *parent_style)
{
    char part_name[] = "Unnamed Part";
    char *name;
    int code;
    prc_api_object_style *part_style = NULL;

    if (prc_part->base.base.name.name.string == NULL)
    {
        api_part->name_same_as_product = 1;
        if (parent_name != NULL)
        {
            name = parent_name;
        }
        else
        {
            name = part_name;
        }
    }
    else
    {
        api_part->name_same_as_product = 0;
        name = (char*) prc_part->base.base.name.name.string;
    }

    api_part->name = (char *)prc_calloc(ctx, strlen((const char*) name) + 1, sizeof(char));
    if (api_part->name == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_part\n");
        return NULL;
    }
    memcpy(api_part->name, name, strlen(name));

    api_part->num_rep_items = prc_part->num_rep_items;
    api_part->rep_items = NULL;
    api_part->biased_style_index = prc_part->base.graphics_content.biased_index_of_line_style;
    api_part->tess = NULL;
    api_part->tess_file_index = file_index;

    code = prc_api_helper_get_attributes(ctx, &api_part->attributes,
        &prc_part->base.base.attribute_data);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in prc_api_helper_get_attributes\n");
        return NULL;
    }

    /* Create style node for this part and attach to parent_style (if provided). */
    if (reserve != NULL)
    {
        part_style = prc_add_style_data(ctx, reserve, prc_part,
            PRC_INTERNAL_API_OBJECT_TYPE_PART, file_index, parent_style);
        if (part_style == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate style node for part in prc_api_helper_add_part\n");
            return NULL;
        }
    }

    return part_style;
}
typedef struct
{
    uint32_t file_index;
    prc_api_part *api_part;
    prc_ri *prc_ri;
    uint32_t parent_biased_style_index;
    uint32_t parent_biased_style_file_index;
    prc_api_object_style *parent_style;
    prc_pdf_node_path node_path;
} prc_api_add_ri_work;

static int
prc_api_add_ri_push(prc_context *ctx, prc_api_add_ri_work **worklist,
    uint32_t *worklist_size, uint32_t *worklist_capacity, uint32_t file_index,
    prc_api_part *api_part, prc_ri *prc_ri, uint32_t parent_biased_style_index,
    uint32_t parent_biased_style_file_index, prc_api_object_style *parent_style,
    prc_pdf_node_path node_path)
{
    if (*worklist_size >= *worklist_capacity)
    {
        prc_api_add_ri_work *new_worklist;
        uint32_t new_capacity = (*worklist_capacity) * 2;
        new_worklist = (prc_api_add_ri_work *)prc_realloc(ctx, *worklist,
            new_capacity * sizeof(prc_api_add_ri_work));
        if (new_worklist == NULL)
            return -1;
        *worklist = new_worklist;
        *worklist_capacity = new_capacity;
    }
    (*worklist)[*worklist_size].file_index = file_index;
    (*worklist)[*worklist_size].api_part = api_part;
    (*worklist)[*worklist_size].prc_ri = prc_ri;
    (*worklist)[*worklist_size].parent_biased_style_index = parent_biased_style_index;
    (*worklist)[*worklist_size].parent_biased_style_file_index = parent_biased_style_file_index;
    (*worklist)[*worklist_size].parent_style = parent_style;
    (*worklist)[*worklist_size].node_path = node_path;
    (*worklist_size)++;
    return 0;
}

/* It accepts parent_style and passes it down when recursing so RI->RI style
   parent/child relationships are created.

   Iterative (not recursive): RI_Set nesting follows the file's structure,
   which is attacker-controlled and could otherwise drive unbounded C-stack
   recursion. Uses an explicit heap-allocated work list instead. Each node's
   field assignments only depend on its own prc_ri/parent parameters (not on
   whether its children have been processed yet), so processing order across
   the tree doesn't affect the result. */
static int
prc_api_helper_add_ri(prc_context *ctx, uint32_t file_index, prc_api_part *api_part,
    prc_ri *prc_ri, uint32_t parent_biased_style_index,
    uint32_t parent_biased_style_file_index, prc_api_child_reserve *reserve,
    prc_api_object_style *parent_style, prc_pdf_node_path incoming_node_path)
{
    prc_api_add_ri_work *worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;
    int result = 0;
    int code;

    worklist = (prc_api_add_ri_work *)prc_malloc(ctx, worklist_capacity * sizeof(prc_api_add_ri_work));
    if (worklist == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri\n");
        return PRC_ERROR_MEMORY;
    }
    if (prc_api_add_ri_push(ctx, &worklist, &worklist_size, &worklist_capacity, file_index,
            api_part, prc_ri, parent_biased_style_index, parent_biased_style_file_index,
            parent_style, incoming_node_path) < 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri\n");
        prc_free(ctx, worklist);
        return PRC_ERROR_MEMORY;
    }

    while (worklist_size > 0)
    {
        prc_api_add_ri_work item = worklist[--worklist_size];
        char node_name[] = "node";
        char *name;
        prc_api_object_style *ri_style = NULL;

        /* Record this RepresentationItem's (type, unique_id) pair in the PDF node path */
        prc_pdf_node_path_push(ctx, &item.node_path, 
            (uint32_t)item.prc_ri->representation_type,
            item.prc_ri->item_content.base.base.unique_id);
        item.api_part->node_path = item.node_path;

        if (item.prc_ri->item_content.base.base.name.name.string == NULL)
        {
            name = node_name;
        }
        else
        {
            name = (char*) item.prc_ri->item_content.base.base.name.name.string;
        }

        item.api_part->name = (char *)prc_calloc(ctx, strlen((const char*) name) + 1, sizeof(char));
        if (item.api_part->name == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri\n");
            result = PRC_ERROR_MEMORY;
            goto cleanup;
        }
        memcpy(item.api_part->name, name, strlen(name));

        /* Create style node for this RI and attach under parent_style */
        ri_style = prc_add_style_data(ctx, reserve, item.prc_ri,
            PRC_INTERNAL_API_OBJECT_TYPE_RI, item.file_index, item.parent_style);
        if (ri_style == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate style node for RI in prc_api_helper_add_ri\n");
            result = PRC_ERROR_MEMORY;
            goto cleanup;
        }

        /* Deal with any attributes that may exist for the RI item */
        code = prc_api_helper_get_attributes(ctx, &item.api_part->attributes,
            &item.prc_ri->item_content.base.base.attribute_data);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed in prc_api_helper_get_attributes\n");
            result = PRC_ERROR_MEMORY;
            goto cleanup;
        }

        if (item.prc_ri->representation_type == PRC_TYPE_RI_BrepModel ||
            item.prc_ri->representation_type == PRC_TYPE_RI_PolyBrepModel ||
            item.prc_ri->representation_type == PRC_TYPE_RI_PointSet)
        {
            item.api_part->num_rep_items = 0;
            item.api_part->rep_items = NULL;
        }
        else if (item.prc_ri->representation_type == PRC_TYPE_RI_Set)
        {
            uint32_t k;

            item.api_part->num_rep_items = item.prc_ri->ri_set->number_of_items;
            if (!PRC_API_RESERVE_FIT(reserve->part_index, item.prc_ri->ri_set->number_of_items, reserve->num_parts))
            {
                PRC_API_RESERVE_OVERRUN(ctx, "parts");
                result = PRC_ERROR_PARSE;
                goto cleanup;
            }
            item.api_part->rep_items = &reserve->parts[reserve->part_index];
            reserve->part_index += item.prc_ri->ri_set->number_of_items;
            for (k = 0; k < item.prc_ri->ri_set->number_of_items; k++)
            {
                /* Pass incoming_node_path (not item.node_path): It appears Adobe omits
                   intermediate PRC_TYPE_RI_Set IDs from child RI node paths. */
                if (prc_api_add_ri_push(ctx, &worklist, &worklist_size, &worklist_capacity,
                    item.file_index, &item.api_part->rep_items[k],
                    &item.prc_ri->ri_set->rep_items[k], item.parent_biased_style_index,
                    item.parent_biased_style_file_index, ri_style, incoming_node_path) < 0)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_ri\n");
                    result = PRC_ERROR_MEMORY;
                    goto cleanup;
                }
            }
        }

        uint32_t topo_context_index, body_index;
        prc_api_get_exact_geom_information(ctx, item.prc_ri, &topo_context_index, &body_index);
        item.api_part->biased_topo_contex_index = topo_context_index;
        item.api_part->biased_body_index = body_index;

        item.api_part->RI_item_style_node = ri_style;
        item.api_part->biased_local_coordinate_index = item.prc_ri->item_content.biased_index_local_coordinate_system;
        item.api_part->biased_style_index = item.prc_ri->item_content.base.graphics_content.biased_index_of_line_style;
        item.api_part->biased_tess_index = item.prc_ri->item_content.biased_index_tessellation;
        item.api_part->tess_file_index = item.file_index;
        item.api_part->biased_layer_index = item.prc_ri->item_content.base.graphics_content.biased_layer_index;
        item.api_part->behavior_bit_field1 = item.prc_ri->item_content.base.graphics_content.behavior_bit_field1;
        item.api_part->behavior_bit_field2 = item.prc_ri->item_content.base.graphics_content.behavior_bit_field2;
        item.api_part->behavior_is_set = item.prc_ri->item_content.base.graphics_content.is_set;
        item.api_part->has_inherited_style = item.prc_ri->item_content.style_inheritance.has_any_inheritance;
        item.api_part->color.has_inheritance = item.prc_ri->item_content.style_inheritance.color.has_inheritance;
        item.api_part->color.inherited_value = item.prc_ri->item_content.style_inheritance.color.inherited_value;
        item.api_part->color.inherited_file_index = item.prc_ri->item_content.style_inheritance.color.inherited_file_index;
        item.api_part->transparency.has_inheritance = item.prc_ri->item_content.style_inheritance.transparency.has_inheritance;
        item.api_part->transparency.inherited_value = item.prc_ri->item_content.style_inheritance.transparency.inherited_value;
        item.api_part->transparency.inherited_file_index = item.prc_ri->item_content.style_inheritance.transparency.inherited_file_index;
        item.api_part->tess = NULL; /* This gets set when we do the tessellations */
        item.api_part->has_entity_ref = item.prc_ri->item_content.base.graphics_content.has_entity_ref;
        if (item.api_part->has_entity_ref)
        {
            item.api_part->entity_ref.behavior_bit_field1 = item.prc_ri->item_content.base.graphics_content.entity_ref.behavior_bit_field1;
            item.api_part->entity_ref.behavior_bit_field2 = item.prc_ri->item_content.base.graphics_content.entity_ref.behavior_bit_field2;
            item.api_part->entity_ref.biased_index_of_line_style = item.prc_ri->item_content.base.graphics_content.entity_ref.biased_index_of_line_style;
            item.api_part->entity_ref.biased_layer_index = item.prc_ri->item_content.base.graphics_content.entity_ref.biased_layer_index;
            item.api_part->entity_ref.file_index = item.prc_ri->item_content.base.graphics_content.entity_ref.file_index;
            item.api_part->entity_ref.biased_local_coordinate_index = item.prc_ri->item_content.base.graphics_content.entity_ref.biased_local_coordinate_index;
        }

        /* We can have this pseudo inheritance... */
        if (item.api_part->biased_style_index == 0 && item.api_part->has_inherited_style == 0 &&
            item.parent_biased_style_index != 0)
        {
            item.api_part->has_inherited_style = 1;
            item.api_part->color.has_inheritance = 1;
            item.api_part->color.inherited_value = item.parent_biased_style_index;
            item.api_part->color.inherited_file_index = item.parent_biased_style_file_index;
            item.api_part->transparency.has_inheritance = 0;
        }
    }

cleanup:
    prc_free(ctx, worklist);
    return result;
}

/* Takes the entity references of one product occurrence to the representation items they name.
   A reference on an occurrence counts wherever that occurrence is in the chain of an
   occurrence and its prototypes, so this is called for each of them (Datalogics, 7 December
   2026: in 3D_PDF_iPhone_Replacement.stream-171 the reference that hides the thick item of
   the flex cable is on an occurrence that has a prototype). */
static int
prc_api_helper_apply_entity_references(prc_context *ctx, prc_api_data data,
    int32_t file_index, prc_asm_product_occurrence *product)
{
    uint32_t k, j;
    uint32_t biased_file_index;
    uint32_t entity_ref_file_index;

    /* Process the entity refs at this time, blowing away the current information
       that a part or RI may have in terms of style and location.

       Each reference is taken in turn: entity_reference[k], not the first
       one again. Its target is looked for in the file structure the
       reference names (entity_ref_file_index), as the style walk in
       prc_api_helper_get_style_index_from_leaf does, and its line style and
       layer count in the file structure that holds the reference itself.
       A reference whose file structure is not loaded is skipped, and the
       rest are still taken. A reference's style, its local coordinate
       system and its behaviour bits are taken (the first two replace the
       item's own, the third is on the item's path to the root). In 00256 (private) 3,158 products carry
       more than one reference each. In 3D_PDF_iPhone_Replacement.stream-171
       (prc-db) 240 references carry a local coordinate system; the 239 of
       them that place an item all name an identity matrix. */
    if (product->entity_ref_count > 0 && product->entity_reference != NULL)
    {
        /* From the last reference to the first: when two name the same item, the
           last one applies (see below). */
        for (k = product->entity_ref_count; k-- > 0; )
        {
            prc_misc_entity_reference *eref = &product->entity_reference[k];

            if (eref->content_entity_ref.reference_data.ref_type == PRC_TYPE_MISC_ReferenceOnPRCBase)
            {
                uint32_t ref_index;

                if (!eref->content_entity_ref.reference_data.non_topo_reference.flag)
                {
                    biased_file_index = prc_api_helper_get_biased_file_index_from_unique_id(ctx, data,
                        eref->content_entity_ref.reference_data.non_topo_reference.different_unique_id);
                    if (biased_file_index == 0)
                    {
                        /* The file structure it names is not loaded */
                        continue;
                    }
                    entity_ref_file_index = biased_file_index - 1;
                }
                else
                {
                    entity_ref_file_index = file_index;
                }

                ref_index = eref->content_entity_ref.reference_data.non_topo_reference.unique_id;

                /* Search through the reference items in ctx and see if we
                   need to update the style or location information based upon the reference item.
                   and its values */
                for (j = 0; j < ctx->graphics_content.ref_base_count; j++)
                {
                    prc_content_prc_ref_base *ref_base = (prc_content_prc_ref_base *)ctx->graphics_content.ref_base_ptr[j];

                    if (ref_index == ref_base->unique_id && entity_ref_file_index == ref_base->file_index &&
                        ref_base->parent_is_RI)
                    {
                        /* We have a match. Update the style information */
                        prc_representation_item_content *ri_item = (prc_representation_item_content*) ref_base->parent;

                        /* When two references on one occurrence name the same item, the last
                           one applies, and the earlier ones are ignored: its colour, its
                           Removed bit and its coordinate system, not composed, and a colour
                           flag on an earlier one does not outrank the order (the standard does
                           not say; Datalogics' reader does this, 10 December 2026). This loop
                           takes the last first, and the break below keeps the rest out. The
                           occurrence's own references come before those of its prototypes, so
                           an occurrence's reference beats its prototype's. */
                        if (ri_item->base.graphics_content.has_entity_ref)
                            break;

                        ri_item->base.graphics_content.has_entity_ref = 1;
                        ri_item->base.graphics_content.entity_ref.biased_index_of_line_style =
                            eref->content_entity_ref.base.graphics_content.biased_index_of_line_style;
                        ri_item->base.graphics_content.entity_ref.biased_layer_index =
                            eref->content_entity_ref.base.graphics_content.biased_layer_index;
                        ri_item->base.graphics_content.entity_ref.behavior_bit_field1 =
                            eref->content_entity_ref.base.graphics_content.behavior_bit_field1;
                        ri_item->base.graphics_content.entity_ref.behavior_bit_field2 =
                            eref->content_entity_ref.base.graphics_content.behavior_bit_field2;
                        ri_item->base.graphics_content.entity_ref.file_index =
                            eref->content_entity_ref.base.base.file_index;
                        ri_item->base.graphics_content.entity_ref.biased_local_coordinate_index =
                            eref->content_entity_ref.index_of_local_coordinate;
                        break;
                    }
                }
            }
            else
            {
                /* TODO Brep case */
            }
        }
    }
    return 0;
}

/* Incoming matrix has all the prototype transforms concatenated */
static int
prc_api_helper_copy_product_details(prc_context *ctx, prc_api_data data,
    int32_t file_index, char *base_name, prc_api_transform incoming_matrix,
    prc_asm_product_occurrence *product, prc_api_product *product_tree)
{
    char product_name[] = "Unnamed Product";
    char *name;
    int code;

    if (base_name == NULL)
    {
        name = product_name;
    }
    else
    {
        name = base_name;
    }

    product_tree->name = (char*)prc_calloc(ctx, strlen((const char*) name) + 1, sizeof(unsigned char));
    if (product_tree->name == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_copy_product_details\n");
        return PRC_ERROR_MEMORY;
    }
    memcpy(product_tree->name, name, strlen(name));

#if 0
    /* Handy for debugging tree issues */
    if (name != NULL)
    {
        char temp_str[] = "MixingCover-01-1 (Default)\0";
        if (strncmp(name, temp_str, strlen(temp_str) - 1) == 0)
        {
            int zz = 1;
        }
    }
#endif

    memcpy(&product_tree->location, &incoming_matrix, sizeof(prc_api_transform));
    /* FIXED 2026-08-12: same missing-location_set bug as prc_api_initialize_
       node above -- incoming_matrix here is the FULLY prototype-chain-
       composed transform (see this function's own "Incoming matrix has all
       the prototype transforms concatenated" comment), so this is actually
       the more complete of the two tree-building paths' transform data --
       but with location_set never flagged, no consumer (demos/json_export,
       demos/stl_export) ever knew real data was sitting right here. */
    product_tree->location_set = !incoming_matrix.is_identity;
    product_tree->behavior_bit_field1 = 0;
    product_tree->behavior_bit_field2 = 0;
    product_tree->behavior_is_set = 0;
    product_tree->is_model = 0;
    product_tree->type = PRC_API_NODE_PRODUCT;
    product_tree->num_children = 0;
    product_tree->children = NULL;
    product_tree->part = NULL;
    product_tree->num_markups = 0;
    product_tree->markup = NULL;
    product_tree->file_index = file_index;
    product_tree->reserved = NULL;

    code = prc_api_helper_get_attributes(ctx, &product_tree->attributes,
                                         &product->base.base.attribute_data);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_api_helper_copy_product_details\n");
        return code;
    }

    return prc_api_helper_apply_entity_references(ctx, data, file_index, product);
}

static int
prc_api_helper_add_markups(prc_context *ctx, prc_api_data data, uint32_t num_files,
    uint32_t curr_file_index, const prc_markup_data *markups, uint8_t only_named,
    prc_api_child_reserve *reserve, prc_api_product *product_tree,
    prc_pdf_node_path parent_node_path)
{
    int code;
    uint32_t k, j;
    char name_3d_pmi[] = "3D PMI";
    char name_markup[] = "Unnamed Markup";
    char *name;
    uint32_t num_markups = only_named ? prc_api_helper_named_markup_count(markups) : markups->number_of_markups;
    prc_pdf_node_path markup_base_path = parent_node_path;

    /* Grab the end */
    prc_api_product *pmi_3d_node = &product_tree->children[product_tree->num_children - 1];

    /* Top-level root ProductOccurrence is omitted from its own child paths */
    if (markup_base_path.depth == 2)
        markup_base_path.depth = 0;

    pmi_3d_node->type = PRC_API_NODE_MARKUP;
    pmi_3d_node->num_children = 0;
    pmi_3d_node->children = NULL;
    pmi_3d_node->part = NULL;
    pmi_3d_node->reserved = NULL;
    pmi_3d_node->node_path = parent_node_path;

    /* Set the transformation to identity */
    code = prc_api_set_transform_to_identity(ctx, &pmi_3d_node->location);

    /* Set name to name_3d_pmi */
    pmi_3d_node->name = (char*)prc_calloc(ctx, strlen((const char *)name_3d_pmi) + 1, sizeof(char));
    if (pmi_3d_node->name == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_initialize_node\n");
        return PRC_ERROR_MEMORY;
    }
    memcpy(pmi_3d_node->name, name_3d_pmi, strlen((const char *)name_3d_pmi));

    /* Add the markup children to this node */
    if (!PRC_API_RESERVE_FIT(reserve->markup_index, num_markups, reserve->num_markups))
    {
        PRC_API_RESERVE_OVERRUN(ctx, "markups");
        return PRC_ERROR_PARSE;
    }
    pmi_3d_node->num_markups = num_markups;
    pmi_3d_node->markup = &reserve->markups[reserve->markup_index];
    reserve->markup_index += num_markups;

    for (k = 0, j = 0; k < num_markups; k++, j++)
    {
        prc_api_markup *markup = &pmi_3d_node->markup[k];

        /* A part definition's markup that no annotation item names is not taken */
        while (only_named && j < markups->number_of_markups &&
               !prc_api_helper_annotation_names_markup(markups->annotation_entities,
                   markups->number_of_annotation_entities, markups->markups[j].base.base.unique_id, 0))
            j++;

        if (markups->markups[j].base.base.name.name.string == NULL)
        {
            name = name_markup;
        }
        else
        {
            name = (char*) markups->markups[j].base.base.name.name.string;
        }

        markup->name = (char*)prc_calloc(ctx, strlen((const char*) name) + 1,
                                                        sizeof(char));
        if (markup->name == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_initialize_node\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(markup->name, name, strlen(name));

        markup->biased_style_index =
            markups->markups[j].base.graphics_content.biased_index_of_line_style;
        markup->biased_tess_index =
            markups->markups[j].biased_index_tessellation;
        markup->tess = NULL;
        markup->file_index = curr_file_index;
        markup->behavior_bit_field1 =
            markups->markups[j].base.graphics_content.behavior_bit_field1;
        markup->behavior_bit_field2 =
            markups->markups[j].base.graphics_content.behavior_bit_field2;
        markup->behavior_is_set = markups->markups[j].base.graphics_content.is_set;
        markup->visible = 1; /* prc_api_create_model_tree works the rest out */

        /* Record this Markup's (PRC_TYPE_MKP_Markup, unique_id) pair */
        memset(&markup->node_path, 0, sizeof(prc_pdf_node_path));
        memcpy(markup->node_path.fs_uid, parent_node_path.fs_uid, sizeof(uint32_t) * 4);
        markup->node_path.valid = parent_node_path.valid;
        prc_pdf_node_path_push(ctx, &markup->node_path,
            PRC_TYPE_MKP_Markup,
            markups->markups[j].base.base.unique_id);
    }
    return 0;
}

static void
prc_api_helper_update_parent_style(prc_context *ctx, prc_asm_product_occurrence *product,
    uint32_t current_file_index, uint32_t *style_index, uint32_t *style_file_index)
{
    if (product->base.graphics_content.biased_index_of_line_style != 0)
    {
        *style_index = product->base.graphics_content.biased_index_of_line_style;
        *style_file_index = current_file_index;
    }
}

static prc_api_object_style *
prc_add_style_data(prc_context *ctx, prc_api_child_reserve *reserve,
    void *product_part_RI, prc_internal_api_object_type object_type, uint32_t file_index,
    prc_api_object_style *parent)
{
    prc_api_object_style *root;
    prc_api_object_style *node;

    if (reserve == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "reserve is NULL in prc_add_style_data\n");
        return NULL;
    }

    /* Ensure style pool exists (lazy init as before) */
    if (reserve->style_pool == NULL)
    {
        int rc = prc_internal_api_style_pool_init(ctx, reserve,
            reserve->num_products, reserve->num_parts, reserve->num_markups);
        if (rc < 0)
        {
            prc_error(ctx, rc, "Failed to initialize style pool in prc_add_style_data\n");
            return NULL;
        }
    }

    node = prc_internal_api_style_pool_alloc(ctx, reserve);
    if (node == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Style pool allocation failed in prc_add_style_data\n");
        return NULL;
    }

    /* initialize node */
    node->file_index = file_index;
    node->base_with_graphics = NULL;
    node->num_entity_references = 0;
    node->entity_references = NULL;
    node->parent = parent;
    node->children = NULL;
    node->num_children = 0;

    /* Populate styles depending on type */
    switch (object_type)
    {
    case PRC_INTERNAL_API_OBJECT_TYPE_PRODUCT:
        node->base_with_graphics = &((prc_asm_product_occurrence *)product_part_RI)->base;
        node->num_entity_references = ((prc_asm_product_occurrence *)product_part_RI)->entity_ref_count;
        if (node->num_entity_references > 0)
            node->entity_references = ((prc_asm_product_occurrence *)product_part_RI)->entity_reference;
        break;
    case PRC_INTERNAL_API_OBJECT_TYPE_PART:
        node->base_with_graphics = &((prc_asm_parts_definition *)product_part_RI)->base;
        break;
    case PRC_INTERNAL_API_OBJECT_TYPE_RI:
    {
        prc_ri *prc_rep_item = (prc_ri *)product_part_RI;
        node->base_with_graphics = &prc_rep_item->item_content.base;
        node->brep_type = prc_rep_item->representation_type;
        if (prc_rep_item->representation_type == PRC_TYPE_RI_BrepModel)
        {
            node->index_of_topological_index = prc_rep_item->ri_brep_model->index_topological_context;
            node->index_of_body = prc_rep_item->ri_brep_model->index_body;
        }
    }
        break;
    default:
        prc_error(ctx, PRC_ERROR_INTERNAL, "Unknown object type in prc_add_style_data\n");
        return NULL;
    }

    /* Attach into tree:
       - if parent == NULL and root not set => node becomes root
       - if parent != NULL => append into parent's children array
       - if parent == NULL and root already set => append to root */
    if (parent == NULL)
    {
        if (reserve->style_tree_root == NULL)
        {
            reserve->style_tree_root = node;
            return node;
        }
        /* attach to root if no explicit parent */
        parent = reserve->style_tree_root;
    }

    /* grow parent's children array by one */
    prc_api_object_style **new_children =
        (prc_api_object_style **)prc_realloc(ctx, parent->children,
            sizeof(prc_api_object_style *) * (parent->num_children + 1));
    if (new_children == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to grow style children array in prc_add_style_data\n");
        return NULL;
    }
    new_children[parent->num_children] = node;
    parent->children = new_children;
    node->parent = parent;
    parent->num_children += 1;

    return node;
}

typedef struct
{
    uint32_t curr_file_index;
    unsigned char *base_product_name;
    prc_api_transform incoming_transform;
    prc_asm_product_occurrence *product;
    uint32_t parent_biased_style_index;
    uint32_t parent_biased_style_file_index;
    prc_api_product *product_tree;
    prc_api_object_style *parent_style;
    prc_pdf_node_path node_path;
} prc_api_add_product_work;

static int
prc_api_add_product_push(prc_context *ctx, prc_api_add_product_work **worklist,
    uint32_t *worklist_size, uint32_t *worklist_capacity,
    uint32_t curr_file_index, unsigned char *base_product_name,
    prc_api_transform incoming_transform, prc_asm_product_occurrence *product,
    uint32_t parent_biased_style_index, uint32_t parent_biased_style_file_index,
    prc_api_product *product_tree, prc_api_object_style *parent_style,
    prc_pdf_node_path node_path)
{
    if (*worklist_size >= *worklist_capacity)
    {
        prc_api_add_product_work *new_worklist;
        uint32_t new_capacity = (*worklist_capacity) * 2;
        new_worklist = (prc_api_add_product_work *)prc_realloc(ctx, *worklist,
            new_capacity * sizeof(prc_api_add_product_work));
        if (new_worklist == NULL)
            return -1;
        *worklist = new_worklist;
        *worklist_capacity = new_capacity;
    }

#if 0
    /* Handy for debugging tree issues */
    if (base_product_name != NULL)
    {
        char temp_str[] = "MixingCover-01-1 (Default)\0";
        if (strncmp(base_product_name, temp_str, strlen(temp_str) - 1) == 0)
        {
            int zz = 1;
        }
    }
#endif

    (*worklist)[*worklist_size].curr_file_index = curr_file_index;
    (*worklist)[*worklist_size].base_product_name = base_product_name;
    (*worklist)[*worklist_size].incoming_transform = incoming_transform;
    (*worklist)[*worklist_size].product = product;
    (*worklist)[*worklist_size].parent_biased_style_index = parent_biased_style_index;
    (*worklist)[*worklist_size].parent_biased_style_file_index = parent_biased_style_file_index;
    (*worklist)[*worklist_size].product_tree = product_tree;
    (*worklist)[*worklist_size].parent_style = parent_style;
    (*worklist)[*worklist_size].node_path = node_path;
    (*worklist_size)++;
    return 0;
}

/* The first product occurrence along product's prototype chain that has a
   part definition, or NULL if none has one. *part_file_index is set to the
   file structure that holds that occurrence, which its part index counts
   in. file_index is the file structure that holds product. */
static prc_asm_product_occurrence *
prc_api_helper_prototype_with_part(prc_context *ctx, prc_api_data data,
    prc_asm_product_occurrence *product, uint32_t file_index, uint32_t *part_file_index)
{
    prc_data *data_in = (prc_data *)data;
    prc_asm_product_occurrence *step = product;
    uint32_t step_file = file_index;
    uint32_t guard;

    for (guard = 0; guard < 1024; guard++)
    {
        prc_references_of_product_occurrence *refs = &step->references_product_occurrence;
        uint32_t next_file = step_file;

        if (refs->biased_index_prototype == 0)
            return NULL;
        if (refs->prototype_in_same_file_structure.flag == 0)
        {
            uint32_t biased = prc_api_helper_get_biased_file_index_from_unique_id(ctx, data,
                refs->prototype_in_same_file_structure.unique_id);

            if (biased == 0)
                return NULL;
            next_file = biased - 1;
        }
        if (!prc_api_helper_tree_index_ok(data_in, next_file, refs->biased_index_prototype, 0))
            return NULL;
        step = &data_in->file_struct[next_file].tree->products[refs->biased_index_prototype - 1];
        step_file = next_file;
        if (step->references_product_occurrence.biased_index_part != 0)
        {
            *part_file_index = step_file;
            return step;
        }
    }
    return NULL;
}

/* Capture the part style and pass it as parent to RI creation.

   Iterative (not recursive): the product-occurrence tree (prototype chains
   and child occurrences) follows the file's assembly structure, which is
   attacker-controlled and could otherwise drive unbounded C-stack recursion.
   Uses an explicit heap-allocated work list instead.

   Two recursion shapes existed in the original: (1) a pure prototype-chain
   "tail" case (product has a prototype and no children of its own) that just
   delegated entirely to the prototype, writing into the SAME product_tree
   node -- converted to a plain inner loop that reassigns its working state
   instead of recursing; (2) genuine branching over child product
   occurrences, each getting its own product_tree node -- converted to
   pushing onto the outer work list. */
static int
prc_api_helper_add_product(prc_context *ctx, prc_api_data data, uint32_t num_files,
    uint32_t curr_file_index, unsigned char *base_product_name,
    prc_api_transform incoming_transform,
    prc_asm_product_occurrence *product,
    uint32_t parent_biased_style_index,
    uint32_t parent_biased_style_file_index,
    prc_api_product *product_tree, prc_api_child_reserve *reserve,
    prc_api_object_style *parent_style, prc_pdf_node_path incoming_node_path)
{
    prc_data *data_in = (prc_data *)data;
    prc_api_add_product_work *worklist;
    uint32_t worklist_size = 0;
    uint32_t worklist_capacity = 64;
    int result = 0;

    worklist = (prc_api_add_product_work *)prc_malloc(ctx,
        worklist_capacity * sizeof(prc_api_add_product_work));
    if (worklist == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_product\n");
        return PRC_ERROR_MEMORY;
    }
    if (prc_api_add_product_push(ctx, &worklist, &worklist_size, &worklist_capacity,
            curr_file_index, base_product_name, incoming_transform, product,
            parent_biased_style_index, parent_biased_style_file_index,
            product_tree, parent_style, incoming_node_path) < 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_product\n");
        prc_free(ctx, worklist);
        return PRC_ERROR_MEMORY;
    }

    while (worklist_size > 0)
    {
        prc_api_add_product_work item = worklist[--worklist_size];
        uint32_t work_curr_file_index = item.curr_file_index;
        unsigned char *work_base_product_name = item.base_product_name;
        prc_api_transform work_incoming_transform = item.incoming_transform;
        prc_asm_product_occurrence *work_product = item.product;
        uint32_t work_parent_biased_style_index = item.parent_biased_style_index;
        uint32_t work_parent_biased_style_file_index = item.parent_biased_style_file_index;
        prc_api_product *work_product_tree = item.product_tree;
        prc_api_object_style *work_parent_style = item.parent_style;
        prc_pdf_node_path work_node_path = item.node_path;
        uint8_t chain_located = 0;

        /* Record only the actual ProductOccurrence in the assembly tree (not prototypes) */
        prc_pdf_node_path_push(ctx, &work_node_path,
            PRC_TYPE_ASM_ProductOccurrence, item.product->base.base.unique_id);

        for (;;)
        {
            uint32_t number_of_child_product_occurrences =
                work_product->references_product_occurrence.number_of_child_product_occurrences;
            prc_references_of_product_occurrence *product_refs =
                &work_product->references_product_occurrence;
            prc_unique_id file_id;
            uint32_t k;
            prc_asm_product_occurrence *child_product;
            int code;
            prc_asm_parts_definition *part;
            uint32_t biased_file_index;
            uint32_t file_index = work_curr_file_index;
            uint32_t part_file_index;
            const prc_markup_data *pmi_markups;
            uint8_t pmi_from_part = 0;
            uint32_t pmi_file_index;
            uint32_t biased_part_index;
            prc_asm_product_occurrence *prototype_product;
            prc_api_transform new_transform;
            uint8_t wants_cross_file_ref = 0;
            char *base_name;
            prc_api_object_style *product_style;

            if (work_base_product_name != NULL)
            {
                base_name = (char *)work_base_product_name;
            }
            else
            {
                base_name = (char *)work_product->base.base.name.name.string;
            }

#if 0
            /* Handy for debugging tree issues */
            if (base_name != NULL)
            {
                char temp_str[] = "MixingCover-01-1 (Default)\0";
                if (strncmp(base_name, temp_str, strlen(temp_str) - 1) == 0)
                {
                    int zz = 1;
                }
            }
#endif

            prc_api_helper_init_unique_id(ctx, &file_id);

            if (product_refs->biased_index_prototype != 0 && product_refs->prototype_in_same_file_structure.flag == 0)
            {
                file_id = product_refs->prototype_in_same_file_structure.unique_id;
                wants_cross_file_ref = 1;
            }

            if (product_refs->biased_index_external_data != 0 && product_refs->external_data_in_same_file_structure.flag == 0)
            {
                file_id = product_refs->external_data_in_same_file_structure.unique_id;
                wants_cross_file_ref = 1;
            }

            biased_file_index = wants_cross_file_ref
                ? prc_api_helper_get_biased_file_index_from_unique_id(ctx, data, file_id) : 0;
            if (biased_file_index != 0)
            {
                file_index = biased_file_index - 1;
            }

            /* create style node for this product and keep pointer for children to use */
            product_style = prc_add_style_data(ctx, reserve, work_product,
                PRC_INTERNAL_API_OBJECT_TYPE_PRODUCT, file_index, work_parent_style);
            if (product_style == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Failed in prc_add_style_data\n");
                result = PRC_ERROR_MEMORY;
                goto cleanup;
            }

            /* There is a prototypes to this product. Continue to drill. The
               first location along the chain places the product: an
               occurrence's own location replaces its prototype's rather than
               adding to it. In 3D_PDF_Lamp.stream-273 (prc-db) ten occurrences
               repeat their prototype's location, and Adobe Acrobat places
               them by it once; applied twice, the bulb sat outside its
               housing. */
            if (work_product->has_transform && !chain_located)
            {
                chain_located = 1;
                code = prc_api_set_transform(ctx, &new_transform, &work_product->location);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_api_helper_add_items\n");
                    result = code;
                    goto cleanup;
                }
                prc_api_update_transform(ctx, &work_incoming_transform, &new_transform);
            }

            /* An occurrence with children of its own ends the walk below
               without drilling into its prototype, so a location that only
               its prototype chain states was never applied. Take the first
               location along that chain here. In 3D-PDF-Sample-Flashlight
               (prc-db) LL_LED states none, and its prototype scales by
               1/25.4 to cancel the 25.4 of LL_TOP above it; without it, the
               LED assembly drew 25.4 times too large and hid the case. */
            if (!chain_located && number_of_child_product_occurrences > 0 &&
                product_refs->biased_index_prototype != 0)
            {
                prc_asm_product_occurrence *step = work_product;
                uint32_t step_file = work_curr_file_index;
                uint32_t guard;

                for (guard = 0; guard < 1024; guard++)
                {
                    prc_references_of_product_occurrence *refs = &step->references_product_occurrence;
                    uint32_t next_file = step_file;

                    if (refs->biased_index_prototype == 0)
                        break;
                    if (refs->prototype_in_same_file_structure.flag == 0)
                    {
                        uint32_t biased = prc_api_helper_get_biased_file_index_from_unique_id(ctx, data,
                            refs->prototype_in_same_file_structure.unique_id);

                        if (biased == 0)
                            break;
                        next_file = biased - 1;
                    }
                    if (!prc_api_helper_tree_index_ok(data_in, next_file, refs->biased_index_prototype, 0))
                        break;
                    step = &data_in->file_struct[next_file].tree->products[refs->biased_index_prototype - 1];
                    step_file = next_file;
                    if (step->has_transform)
                    {
                        chain_located = 1;
                        code = prc_api_set_transform(ctx, &new_transform, &step->location);
                        if (code < 0)
                        {
                            prc_error(ctx, code, "Failed in prc_api_helper_add_items\n");
                            result = code;
                            goto cleanup;
                        }
                        prc_api_update_transform(ctx, &work_incoming_transform, &new_transform);
                        break;
                    }
                }
            }

            /* !(wants_cross_file_ref && biased_file_index == 0): don't follow
               a prototype reference whose target file structure couldn't be
               resolved (see the identical guard/comment in
               prc_api_helper_count_items) -- file_index would still be this
               product's own file, not the one biased_index_prototype below
               is an index into. Fall through to the "last prototype" case
               instead of reading out of range. */
            if (!(wants_cross_file_ref && biased_file_index == 0) &&
                prc_api_helper_content_source_index(product_refs) != 0 &&
                product_refs->number_of_child_product_occurrences == 0)
            {
                uint32_t source_index = prc_api_helper_content_source_index(product_refs);

                /* IMPORTANT: pass product_style as the parent for the prototype
                   chain so it builds as a single-child lineage under this node. */
                if (!prc_api_helper_tree_index_ok(data_in, file_index, source_index, 0))
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Prototype index past the end of the tree\n");
                    result = PRC_ERROR_PARSE;
                    goto cleanup;
                }
                prototype_product =
                    &data_in->file_struct[file_index].tree->products[source_index - 1];
                prc_api_helper_update_parent_style(ctx, prototype_product, file_index,
                    &work_parent_biased_style_index, &work_parent_biased_style_file_index);

                /* This product is not the last of its chain, so
                   prc_api_helper_copy_product_details will not reach its entity references:
                   take them now. The references of the prototypes that follow are taken
                   after them, in turn. */
                code = prc_api_helper_apply_entity_references(ctx, data, file_index, work_product);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_api_helper_apply_entity_references\n");
                    result = code;
                    goto cleanup;
                }

                /* Tail case: same product_tree, follow the prototype chain
                   in place instead of recursing. */
                work_curr_file_index = file_index;
                work_base_product_name = (unsigned char *)base_name;
                work_product = prototype_product;
                work_parent_style = product_style;
                continue;
            }
            else
            {
                /* At last prototype. Copy over the product details */
                prc_api_helper_update_parent_style(ctx, work_product, file_index,
                    &work_parent_biased_style_index, &work_parent_biased_style_file_index);
                code = prc_api_helper_copy_product_details(ctx, data, file_index,
                    base_name, work_incoming_transform, work_product, work_product_tree);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_api_helper_add_product_details\n");
                    result = code;
                    goto cleanup;
                }

                work_product_tree->node_path = work_node_path;

                /* The behaviour is the occurrence's in the tree, not its last
                   prototype's: in 3D_PDF_Mounted_Airless_Sprayer_Maintenance.
                   stream-154 (prc-db) 206 prototypes are removed while the
                   occurrences that use them are drawn */
                work_product_tree->behavior_bit_field1 = item.product->base.graphics_content.behavior_bit_field1;
                work_product_tree->behavior_bit_field2 = item.product->base.graphics_content.behavior_bit_field2;
                work_product_tree->behavior_is_set = item.product->base.graphics_content.is_set;
            }

            /* We should be at the last prototype. At this point work on the child
               product occurrences AND add the part if there is one. The carburetor
               for example has a tree that has this occur (which is a part and
               child product occurrences) */
            part_file_index = file_index;
            biased_part_index = product_refs->biased_index_part;

            /* An occurrence with children of its own stops the walk above
               at itself, so a part that only its prototype holds was never
               reached. The prototype is the occurrence's template (ISO
               14739-1, 7.2.x "PRC_TYPE_ASM_ProductOccurrence"), so take the
               first part along its chain. In GS19090-011_3D.stream-70
               (prc-db) 32 sub-assemblies hold their DATUM sets this way, and
               Adobe Acrobat lists them in its tree. The counting pass,
               prc_api_helper_count_items, already follows the prototype, so
               the reserve holds room for this part and its items. */
            if (biased_part_index == 0 && number_of_child_product_occurrences > 0 &&
                !(wants_cross_file_ref && biased_file_index == 0))
            {
                prc_asm_product_occurrence *with_part = prc_api_helper_prototype_with_part(ctx, data,
                    work_product, work_curr_file_index, &part_file_index);

                if (with_part != NULL)
                    biased_part_index = with_part->references_product_occurrence.biased_index_part;
            }

            /* The markup that gets the 3D PMI node: the occurrence's own or, where
               it has none, the part definition's, of which only the markups that an
               annotation item names are taken (the tessellations of a part's markup
               are in the part's file structure) */
            pmi_markups = &work_product->markups;
            pmi_file_index = work_curr_file_index;
            pmi_from_part = 0;

            if (biased_part_index != 0)
            {
                if (!prc_api_helper_tree_index_ok(data_in, part_file_index, biased_part_index, 1))
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Part index past the end of the tree\n");
                    result = PRC_ERROR_PARSE;
                    goto cleanup;
                }
                part = &data_in->file_struct[part_file_index].tree->parts[biased_part_index - 1];
                if (pmi_markups->number_of_markups == 0 && prc_api_helper_named_markup_count(&part->markups) > 0)
                {
                    pmi_markups = &part->markups;
                    pmi_file_index = part_file_index;
                    pmi_from_part = 1;
                }
                if (!PRC_API_RESERVE_FIT(reserve->part_index, 1u, reserve->num_parts))
                {
                    PRC_API_RESERVE_OVERRUN(ctx, "parts");
                    result = PRC_ERROR_PARSE;
                    goto cleanup;
                }
                work_product_tree->part = &reserve->parts[reserve->part_index];
                memset(&work_product_tree->part->node_path, 0, sizeof(prc_pdf_node_path));

                /* We may want to avoid adding this part if its name is null.
                   Capture the created part style so we can pass it to RIs. */
                prc_api_object_style *part_style = prc_api_helper_add_part(ctx,
                    work_product_tree->name, part_file_index,
                    work_product_tree->part, part, work_parent_biased_style_index,
                    work_parent_biased_style_file_index, reserve, product_style);
                if (part_style == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Failed in prc_api_helper_add_part\n");
                    result = PRC_ERROR_MEMORY;
                    goto cleanup;
                }
                reserve->part_index += 1;

                /* Now add the rep items as children of the part. These effect the parts count */
                if (part->num_rep_items > 0)
                {
                    prc_pdf_node_path part_base_path = work_node_path;

                    if (part_base_path.depth == 2 || part_file_index != item.curr_file_index)
                        part_base_path.depth = 0;

                    if (data_in->file_struct[part_file_index].header != NULL)
                    {
                        part_base_path.fs_uid[0] = data_in->file_struct[part_file_index].header->unique_id_file.unique_id0;
                        part_base_path.fs_uid[1] = data_in->file_struct[part_file_index].header->unique_id_file.unique_id1;
                        part_base_path.fs_uid[2] = data_in->file_struct[part_file_index].header->unique_id_file.unique_id2;
                        part_base_path.fs_uid[3] = data_in->file_struct[part_file_index].header->unique_id_file.unique_id3;
                    }

                    if (!PRC_API_RESERVE_FIT(reserve->part_index, part->num_rep_items, reserve->num_parts))
                    {
                        PRC_API_RESERVE_OVERRUN(ctx, "parts");
                        result = PRC_ERROR_PARSE;
                        goto cleanup;
                    }
                    work_product_tree->part->rep_items = &reserve->parts[reserve->part_index];
                    reserve->part_index += part->num_rep_items;

                    for (k = 0; k < part->num_rep_items; k++)
                    {
                        code = prc_api_helper_add_ri(ctx, part_file_index,
                            &work_product_tree->part->rep_items[k],
                            &part->rep_items[k], work_parent_biased_style_index,
                            work_parent_biased_style_file_index, reserve, part_style,
                            part_base_path);
                        if (code < 0)
                        {
                            prc_error(ctx, code, "Failed in prc_api_helper_add_part\n");
                            result = code;
                            goto cleanup;
                        }
                    }
                }
                else
                {
                    work_product_tree->part->rep_items = NULL;
                    work_product_tree->part->num_rep_items = 0;
                }
            }

            /* If we have any children deal with those now */
            if (number_of_child_product_occurrences > 0)
            {
                /* Grab number_of_child_product_occurrences from the reserve. Also,
                   update the children count if we have any markups */
                uint8_t has_markups = (pmi_from_part || pmi_markups->number_of_markups > 0) ? 1 : 0;
                work_product_tree->num_children = number_of_child_product_occurrences + has_markups;
                if (!PRC_API_RESERVE_FIT(reserve->product_index,
                        (uint64_t)number_of_child_product_occurrences + has_markups, reserve->num_products))
                {
                    PRC_API_RESERVE_OVERRUN(ctx, "products");
                    result = PRC_ERROR_PARSE;
                    goto cleanup;
                }
                work_product_tree->children = &reserve->products[reserve->product_index];
                reserve->product_index += number_of_child_product_occurrences + has_markups;

                for (k = 0; k < number_of_child_product_occurrences; k++)
                {
                    if (product_refs->index_child_occurrence[k] >= (data_in->file_struct[work_curr_file_index].tree->product_count - 1))
                    {
                        prc_error(ctx, PRC_API_INDEX, "Child reference index out of range in prc_api_helper_add_items\n");
                        result = PRC_API_INDEX;
                        goto cleanup;
                    }
                    child_product = &data_in->file_struct[work_curr_file_index].tree->products[product_refs->index_child_occurrence[k]];

                    /* Process the product child but with the identity transform */
                    code = prc_api_set_transform_to_identity(ctx, &new_transform);
                    if (code < 0)
                    {
                        prc_error(ctx, code, "Failed in prc_api_set_transform_to_identity\n");
                        result = code;
                        goto cleanup;
                    }
                    prc_api_helper_update_parent_style(ctx, child_product, file_index,
                        &work_parent_biased_style_index, &work_parent_biased_style_file_index);

                    prc_pdf_node_path child_base_path = work_node_path;
                    if (work_curr_file_index != item.curr_file_index &&
                        data_in->file_struct[work_curr_file_index].header != NULL)
                    {
                        child_base_path.fs_uid[0] = data_in->file_struct[work_curr_file_index].header->unique_id_file.unique_id0;
                        child_base_path.fs_uid[1] = data_in->file_struct[work_curr_file_index].header->unique_id_file.unique_id1;
                        child_base_path.fs_uid[2] = data_in->file_struct[work_curr_file_index].header->unique_id_file.unique_id2;
                        child_base_path.fs_uid[3] = data_in->file_struct[work_curr_file_index].header->unique_id_file.unique_id3;
                        child_base_path.depth = 0;
                    }
                    else if (child_base_path.depth == 2)
                    {
                        child_base_path.depth = 0;
                    }

                    /* pass product_style so child style nodes attach under this product's style */
                    if (prc_api_add_product_push(ctx, &worklist, &worklist_size, &worklist_capacity,
                            work_curr_file_index, NULL, new_transform, child_product,
                            work_parent_biased_style_index, work_parent_biased_style_file_index,
                            &work_product_tree->children[k], product_style, child_base_path) < 0)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_helper_add_product\n");
                        result = PRC_ERROR_MEMORY;
                        goto cleanup;
                    }
                }
            }

            /* Add the markups */
            if (pmi_from_part || pmi_markups->number_of_markups > 0)
            {
                if (number_of_child_product_occurrences == 0)
                {
                    /* We didn't have any child product occurrences but we have markups.
                       So we need to add a child for the 3D PMI and then add the markups
                       under that. */
                    work_product_tree->num_children = 1;
                    if (!PRC_API_RESERVE_FIT(reserve->product_index, 1u, reserve->num_products))
                    {
                        PRC_API_RESERVE_OVERRUN(ctx, "products");
                        result = PRC_ERROR_PARSE;
                        goto cleanup;
                    }
                    work_product_tree->children = &reserve->products[reserve->product_index];
                    reserve->product_index += 1;
                }

                /* Add the base 3D PMI product and then the markups. We already grabbed
                   an extra node for the 3D PMI entry. It goes as the end */
                code = prc_api_helper_add_markups(ctx, data, num_files, pmi_file_index,
                    pmi_markups, pmi_from_part, reserve, work_product_tree, work_node_path);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_api_helper_add_markups\n");
                    result = code;
                    goto cleanup;
                }
            }
            break;
        }
    }

cleanup:
    prc_free(ctx, worklist);
    return result;
}

/* A special handling of the first node prior to the recursion */
static int
prc_api_helper_first_node(prc_context *ctx, prc_api_data data, uint32_t num_files,
    prc_api_child_reserve *reserve, prc_api_product *product_tree)
{
    uint32_t last_file_index;
    prc_data *data_in = (prc_data *)data;
    prc_filestructure *files = data_in->file_struct;
    prc_asm_product_occurrence *root_products[PRC_API_MAX_MODEL_ROOTS];
    uint32_t root_files[PRC_API_MAX_MODEL_ROOTS];
    uint32_t num_roots, k;
    prc_api_transform product_transform; /* This keeps track of transforms through the prototypes */
    prc_pdf_node_path root_path;
    int code;

    /* A file with no file structures has no model: without this check the index below wraps to 0xFFFFFFFF
       (prc_api_model_roots makes the same check) */
    if (num_files == 0 || files == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARSER, "The file has no file structures, so no model tree can be made\n");
        return PRC_API_ERROR_PARSER;
    }
    last_file_index = num_files - 1;

    /* Initialize our model node (the top-level ModelFile wrapper has no PDF node path) */
    code = prc_api_helper_init_model_node(ctx, product_tree, files[last_file_index].model);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_api_helper_init_model_node\n");
        return code;
    }
    memset(&product_tree->node_path, 0, sizeof(prc_pdf_node_path));

    /* Special handling for the first case: the model node's children are
       the roots, side by side */
    num_roots = prc_api_helper_model_roots(ctx, data, root_files, root_products);
    if (!PRC_API_RESERVE_FIT(reserve->product_index, 1u + (uint64_t)num_roots, reserve->num_products))
    {
        PRC_API_RESERVE_OVERRUN(ctx, "products");
        return PRC_ERROR_PARSE;
    }
    reserve->product_index += 1;
    product_tree->children = &reserve->products[reserve->product_index];
    product_tree->num_children = num_roots;
    reserve->product_index += num_roots;

    for (k = 0; k < num_roots; k++)
    {
        uint32_t rf = root_files[k];

        /* Start the recursion from each root */
        code = prc_api_set_transform_to_identity(ctx, &product_transform);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_api_helper_copy_product_details\n");
            return code;
        }

        /* Seed the PDF node path with this root's FileStructure unique_id_file */
        memset(&root_path, 0, sizeof(prc_pdf_node_path));
        if (files[rf].header != NULL)
        {
            root_path.fs_uid[0] = files[rf].header->unique_id_file.unique_id0;
            root_path.fs_uid[1] = files[rf].header->unique_id_file.unique_id1;
            root_path.fs_uid[2] = files[rf].header->unique_id_file.unique_id2;
            root_path.fs_uid[3] = files[rf].header->unique_id_file.unique_id3;
            root_path.valid = 1;
        }

        /* pass NULL as parent_style for the top-level call */
        code = prc_api_helper_add_product(ctx, data, num_files, root_files[k], NULL,
            product_transform, root_products[k], 0, 0, &product_tree->children[k],
            reserve, NULL, root_path);
        if (code != 0)
        {
            prc_error(ctx, code, "Failed in prc_api_helper_add_product\n");
            return code;
        }
    }

    return 0;
}

/* Visibility along a path from the root, as prc_api_product.visible
   describes it: child is the Show value of the lowest node so far with
   ChildHeritShow, parent that of the highest with ParentHeritShow, -1 where
   no node has set it. */
typedef struct
{
    int8_t child;
    int8_t parent;
    uint8_t removed;
} prc_api_visibility_state;

/* Where no flag decides, a representation item's own Show bit gives its
   visibility (own_show 1), but a product occurrence is shown whatever its
   own Show bit (own_show 0). is_set 0: the node's behaviour is the
   section's starting value, which no entity wrote (clause 4.4); it counts as
   Show with neither flag.

   Checked in Adobe Acrobat Reader. Editing single graphics records in two
   files: a body whose own record had Show clear was drawn once the record
   was removed, so that it reused the starting value, and a solid that reused
   it was hidden once given a record with Show clear; whether the body was
   closed made no difference. Reader draws every node of private 00019,
   among them a product occurrence written with Show clear and no flag and
   the items below it. */
static prc_api_visibility_state
prc_api_visibility_step(prc_api_visibility_state s, uint8_t bits1, uint8_t bits2,
    uint8_t is_set, uint8_t own_show, uint8_t *visible)
{
    uint32_t bits = is_set ? ((uint32_t)bits1 | ((uint32_t)bits2 << 8)) : PRC_GRAPHICS_Show;
    int8_t shown = (bits & PRC_GRAPHICS_Show) ? 1 : 0;

    if (bits & PRC_GRAPHICS_Removed)
        s.removed = 1;
    if (bits & PRC_GRAPHICS_ChildHeritShow)
        s.child = shown;
    else if ((bits & PRC_GRAPHICS_FatherHeritShow) && s.parent < 0)
        s.parent = shown;
    if (s.removed)
        *visible = 0;
    else if (s.child >= 0)
        *visible = (uint8_t)s.child;
    else if (s.parent >= 0)
        *visible = (uint8_t)s.parent;
    else
        *visible = own_show ? (uint8_t)shown : 1;
    return s;
}

typedef struct
{
    prc_api_product *product;
    prc_api_part *part;
    prc_api_visibility_state state;
} prc_api_visibility_work;

static int
prc_api_visibility_push(prc_context *ctx, prc_api_visibility_work **list, uint32_t *size,
    uint32_t *capacity, prc_api_product *product, prc_api_part *part, prc_api_visibility_state state)
{
    if (*size == *capacity)
    {
        uint32_t grown = *capacity * 2;
        prc_api_visibility_work *bigger;

        if (grown <= *capacity)
            return PRC_ERROR_MEMORY;
        bigger = (prc_api_visibility_work *)prc_realloc(ctx, *list,
            (size_t)grown * sizeof(prc_api_visibility_work));
        if (bigger == NULL)
            return PRC_ERROR_MEMORY;
        *list = bigger;
        *capacity = grown;
    }
    (*list)[*size].product = product;
    (*list)[*size].part = part;
    (*list)[*size].state = state;
    (*size)++;
    return 0;
}

/* Sets visible on every product, part and representation item of the model
   tree. Iterative, like the tree walk itself: the depth of the tree follows
   the file. */
static int
prc_api_helper_set_visibility(prc_context *ctx, prc_api_product *root)
{
    prc_api_visibility_work *list;
    uint32_t size = 0, capacity = 64;
    prc_api_visibility_state start;
    int code = 0;

    start.child = -1;
    start.parent = -1;
    start.removed = 0;
    list = (prc_api_visibility_work *)prc_malloc(ctx, capacity * sizeof(prc_api_visibility_work));
    if (list == NULL)
        return PRC_ERROR_MEMORY;
    code = prc_api_visibility_push(ctx, &list, &size, &capacity, root, NULL, start);

    while (code == 0 && size > 0)
    {
        prc_api_visibility_work item = list[--size];
        size_t k;

        if (item.product != NULL)
        {
            prc_api_product *p = item.product;
            prc_api_visibility_state s = prc_api_visibility_step(item.state,
                p->behavior_bit_field1, p->behavior_bit_field2, p->behavior_is_set, 0, &p->visible);

            /* A markup takes its visibility the way an item does: its own Show
               bit where no flag along the path decides */
            for (k = 0; p->markup != NULL && k < p->num_markups; k++)
            {
                prc_api_markup *mk = &p->markup[k];

                (void)prc_api_visibility_step(s, mk->behavior_bit_field1, mk->behavior_bit_field2,
                    mk->behavior_is_set, 1, &mk->visible);
            }
            if (p->part != NULL)
                code = prc_api_visibility_push(ctx, &list, &size, &capacity, NULL, p->part, s);
            for (k = 0; code == 0 && k < p->num_children; k++)
                code = prc_api_visibility_push(ctx, &list, &size, &capacity, &p->children[k], NULL, s);
        }
        else
        {
            prc_api_part *part = item.part;
            prc_api_visibility_state before = item.state;
            prc_api_visibility_state s;

            /* An entity reference that names a representation item is on the path to it, between
               the product occurrence that holds it and the item: its behaviour bits count as a
               node's do. In 3D_PDF_iPhone_Replacement.stream-171 the reference to the first item
               of the flex cable (0x2004: Removed, and ParentHeritShow with Show clear) hides that
               item in Adobe Acrobat; the item's own bits and its occurrence's would show it
               (Datalogics, 7 December 2026). Its own Show bit hides nothing without a flag, as for
               a product occurrence. */
            if (part->has_entity_ref)
            {
                uint8_t reference_visible;

                before = prc_api_visibility_step(before, part->entity_ref.behavior_bit_field1,
                    part->entity_ref.behavior_bit_field2, 1, 0, &reference_visible);
            }
            s = prc_api_visibility_step(before, part->behavior_bit_field1, part->behavior_bit_field2,
                part->behavior_is_set, 1, &part->visible);

            for (k = 0; code == 0 && part->rep_items != NULL && k < part->num_rep_items; k++)
                code = prc_api_visibility_push(ctx, &list, &size, &capacity, NULL, &part->rep_items[k], s);
        }
    }
    prc_free(ctx, list);
    return code;
}

PRC_EXPORT int
prc_api_create_model_tree(prc_context *ctx, prc_api_data data,
    prc_api_product **product_tree_in, uint32_t num_parts, uint32_t num_products,
    uint32_t num_markups)
{
    int visibility_code;

    prc_api_child_reserve *reserve;
    prc_api_product *product_tree;
    int code;
    uint32_t num_files;
    prc_data *data_in = (prc_data *)data;

    num_files = data_in->file_structure_count;

    /* A file with no file structures has no model, and nothing below can build a tree from it. This is checked
       before the reserve is allocated, so a refusal leaves nothing to free. */
    if (num_files == 0 || data_in->file_struct == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARSER, "The file has no file structures, so no model tree can be made\n");
        return PRC_API_ERROR_PARSER;
    }

    /* Create the reserve based upon the counts */
    reserve = (prc_api_child_reserve *)prc_calloc(ctx, sizeof(prc_api_child_reserve), 1);
    if (reserve == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_create_model_tree\n");
        return PRC_ERROR_MEMORY;
    }
    code = prc_api_allocate_reserve(ctx, num_parts, num_products, num_markups,
                                    reserve);
    if (code < 0)
    {   prc_error(ctx, code, "Failed in prc_api_allocate_reserve\n");
        return code;
    }

    product_tree = &reserve->products[reserve->product_index];
    code = prc_api_helper_first_node(ctx, data, num_files, reserve, product_tree);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_api_helper_first_node\n");
        return code;
    }

    product_tree->reserved = (void *)reserve;
    *product_tree_in = product_tree;

    visibility_code = prc_api_helper_set_visibility(ctx, product_tree);
    if (visibility_code < 0)
    {
        prc_error(ctx, visibility_code, "Failed in prc_api_helper_set_visibility\n");
        return visibility_code;
    }

#if 0
    prc_api_print_tree(ctx, product_tree, 0);
#endif
    return 0;
}

PRC_EXPORT void
prc_api_release_tessellation_vertices(prc_context *ctx, prc_api_tess *tess)
{
    if (tess->tess_vertices.vertices != NULL)
    {
        prc_free(ctx, tess->tess_vertices.vertices);
        tess->tess_vertices.vertices = NULL;
    }
    tess->tess_vertices.num_vertices = 0;
    tess->tess_vertices.capacity = 0;
}

PRC_EXPORT void
prc_api_release_exact_geometry_tessellation(prc_context *ctx, prc_api_tess *tess)
{
    uint32_t j;

    if (tess == NULL)
        return;

    if (tess->type == PRC_API_TESS_3D || tess->type == PRC_API_TESS_3D_Compressed)
    {
        if (tess->tess_faces != NULL)
        {
            for (j = 0; j < tess->num_faces; j++)
            {
                if (tess->tess_faces[j].reserved != NULL)
                {
                    prc_internal_api_face *face_out_reserved =
                        prc_face_internal_face(&tess->tess_faces[j]);
                    if (face_out_reserved->vertex_indices != NULL)
                        prc_free(ctx, face_out_reserved->vertex_indices);
                    if (face_out_reserved->single_norm.fan_offsets != NULL)
                        prc_free(ctx, face_out_reserved->single_norm.fan_offsets);
                    if (face_out_reserved->single_norm.strip_offsets != NULL)
                        prc_free(ctx, face_out_reserved->single_norm.strip_offsets);
                    if (face_out_reserved->multi_norm.fan_offsets != NULL)
                        prc_free(ctx, face_out_reserved->multi_norm.fan_offsets);
                    if (face_out_reserved->multi_norm.strip_offsets != NULL)
                        prc_free(ctx, face_out_reserved->multi_norm.strip_offsets);
                    if (face_out_reserved->texture_single_norm.fan_offsets != NULL)
                        prc_free(ctx, face_out_reserved->texture_single_norm.fan_offsets);
                    if (face_out_reserved->texture_single_norm.strip_offsets != NULL)
                        prc_free(ctx, face_out_reserved->texture_single_norm.strip_offsets);
                    if (face_out_reserved->texture_multi_norm.fan_offsets != NULL)
                        prc_free(ctx, face_out_reserved->texture_multi_norm.fan_offsets);
                    if (face_out_reserved->texture_multi_norm.strip_offsets != NULL)
                        prc_free(ctx, face_out_reserved->texture_multi_norm.strip_offsets);
                    if (face_out_reserved->style != NULL && face_out_reserved->owns_style)
                    {
                        uint8_t done = 0;
                        prc_internal_texture *next = face_out_reserved->style->texture.next_texture;
                        while (!done)
                        {
                            prc_internal_texture *next2;
                            if (next != NULL)
                            {
                                next2 = next->next_texture;
                                prc_free(ctx, next);
                                next = next2;
                            }
                            else
                            {
                                done = 1;
                            }
                        }
                        prc_free(ctx, face_out_reserved->style);
                    }
                    prc_free(ctx, face_out_reserved);
                    tess->tess_faces[j].reserved = NULL;
                }

                if (tess->type == PRC_API_TESS_3D &&
                    tess->tess_faces[j].face_vertices.vertices != NULL)
                {
                    prc_free(ctx, tess->tess_faces[j].face_vertices.vertices);
                    tess->tess_faces[j].face_vertices.vertices = NULL;
                    tess->tess_faces[j].face_vertices.num_vertices = 0;
                    tess->tess_faces[j].face_vertices.capacity = 0;
                }
            }

            prc_free(ctx, tess->tess_faces);
            tess->tess_faces = NULL;
        }
    }

    if (tess->type == PRC_API_TESS_3D_Wire || tess->type == PRC_API_TESS_MarkUp)
    {
        prc_internal_api_wire *wire = prc_tess_internal_wire(tess);

        if (wire != NULL)
        {
            for (j = 0; j < tess->num_line_primitives; j++)
            {
                if (wire[j].vertex_indices != NULL)
                    prc_free(ctx, wire[j].vertex_indices);
            }
            prc_free(ctx, wire);
            tess->reserved = NULL;
        }
    }

    if (tess->type == PRC_API_EXACT_GEOM && tess->shells != NULL)
    {
        /* Exact geometry stores its faces per-shell rather than in the flat tess_faces
           array above; the shells/shell_faces arrays themselves are caller-owned
           (e.g. stack/vector storage) and must not be freed here, only their contents */
        uint32_t shell_index;

        for (shell_index = 0; shell_index < tess->num_shells; shell_index++)
        {
            prc_api_shell *shell = &tess->shells[shell_index];
            uint32_t face_index;

            if (shell->shell_faces == NULL)
                continue;

            for (face_index = 0; face_index < shell->num_faces; face_index++)
            {
                prc_api_face *face = &shell->shell_faces[face_index];

                if (face->reserved != NULL)
                {
                    if (face->is_exact_geom_wire)
                    {
                        prc_internal_api_wire *face_wire = prc_face_internal_wire(face);

                        if (face_wire->vertex_indices != NULL)
                            prc_free(ctx, face_wire->vertex_indices);
                        prc_free(ctx, face_wire);
                    }
                    else
                    {
                        prc_internal_api_face *face_out_reserved = prc_face_internal_face(face);

                        if (face_out_reserved->vertex_indices != NULL)
                            prc_free(ctx, face_out_reserved->vertex_indices);
                        if (face_out_reserved->single_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->single_norm.fan_offsets);
                        if (face_out_reserved->single_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->single_norm.strip_offsets);
                        if (face_out_reserved->multi_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->multi_norm.fan_offsets);
                        if (face_out_reserved->multi_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->multi_norm.strip_offsets);
                        if (face_out_reserved->texture_single_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_single_norm.fan_offsets);
                        if (face_out_reserved->texture_single_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_single_norm.strip_offsets);
                        if (face_out_reserved->texture_multi_norm.fan_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_multi_norm.fan_offsets);
                        if (face_out_reserved->texture_multi_norm.strip_offsets != NULL)
                            prc_free(ctx, face_out_reserved->texture_multi_norm.strip_offsets);
                        if (face_out_reserved->style != NULL && face_out_reserved->owns_style)
                        {
                            uint8_t done = 0;
                            prc_internal_texture *next = face_out_reserved->style->texture.next_texture;

                            while (!done)
                            {
                                prc_internal_texture *next2;

                                if (next != NULL)
                                {
                                    next2 = next->next_texture;
                                    prc_free(ctx, next);
                                    next = next2;
                                }
                                else
                                {
                                    done = 1;
                                }
                            }
                            prc_free(ctx, face_out_reserved->style);
                        }
                        prc_free(ctx, face_out_reserved);
                    }
                    face->reserved = NULL;
                }

                if (face->face_vertices.vertices != NULL)
                {
                    prc_free(ctx, face->face_vertices.vertices);
                    face->face_vertices.vertices = NULL;
                    face->face_vertices.num_vertices = 0;
                    face->face_vertices.capacity = 0;
                }
            }
        }
    }

    if (tess->tess_vertices.vertices != NULL)
    {
        prc_free(ctx, tess->tess_vertices.vertices);
        tess->tess_vertices.vertices = NULL;
        tess->tess_vertices.num_vertices = 0;
        tess->tess_vertices.capacity = 0;
    }

    if (tess->text_primitives != NULL)
    {
        prc_free(ctx, tess->text_primitives);
        tess->text_primitives = NULL;
    }

    tess->num_faces = 0;
    tess->num_line_primitives = 0;
    tess->num_text_primitives = 0;
}

/* Looks for an entry already made for this file tessellation and style, so
   parts drawing the same thing could share one.

   Currently inactive: it searches data->unique_part_count entries, and that
   count is only filled in after prc_api_get_number_tessellations has made
   them all, so while they are being made it is 0 and nothing is ever found.
   Every part therefore gets an entry of its own, which is the behaviour every
   consumer has been built and tested against. Making sharing work changes
   how many tessellations a consumer sees, and so is a change of its own; a
   part that shares an entry would also need part->tess set, which
   prc_api_initialize_tessellation does only for the part that made it. */
static int
prc_api_helper(prc_context *ctx, prc_data *data_in, uint32_t file_index,
    uint32_t tess_index, uint32_t part_index, uint32_t style_index,
    uint8_t has_inherited_style,
    uint32_t inherited_color_index, uint32_t inherited_color_file_index,
    uint8_t has_inherited_color, uint32_t inherited_trans_index,
    uint32_t inherited_trans_file_index, uint8_t has_inherited_trans)
{
    prc_data *data = (prc_data *)data_in;
    tess_style_file_part *part_details = data->part_details;
    uint32_t num_details = data->unique_part_count;
    uint32_t i;
    uint8_t found = 0;

    for (i = 0; i < num_details; i++)
    {
        if (part_details[i].tess_file_index == file_index &&
            part_details[i].tessellation_index == tess_index &&
            part_details[i].style_biased_index == style_index &&
            part_details[i].has_inherited_style == has_inherited_style &&
            part_details[i].inherited_color_index == inherited_color_index &&
            part_details[i].inherited_color_file_index == inherited_color_file_index &&
            part_details[i].has_inherited_color == has_inherited_color &&
            part_details[i].inherited_trans_index == inherited_trans_index &&
            part_details[i].inherited_trans_file_index == inherited_trans_file_index &&
            part_details[i].has_inherited_trans == has_inherited_trans)
        {
            return i;
        }
    }
    return -1;
}

/* Gets number of tessellations in the file AND build our table relating the
   tessellations with the styles and the parts across the files. We also have
   to add in the Markup tessellations. If exact_geom_only is non-zero, the
   stored tessellation data is ignored entirely (even for RIs that have it)
   and every RI's tessellation is instead (re)built from its exact geometry,
   for debugging the exact geometry tessellation path in isolation */
PRC_EXPORT int
prc_api_set_exact_geom_quality(prc_context *ctx, prc_api_quality quality)
{
    if (ctx == NULL || (int)quality < (int)PRC_API_QUALITY_FAST || (int)quality > (int)PRC_API_QUALITY_EXACT)
        return PRC_API_ERROR_PARAMETER;

    /* The approximation of exact geometry happens in prc_api_get_number_tessellations,
       so a level chosen after it would change nothing; say so, rather than
       accept it and leave the caller to wonder why the output did not change */
    if (ctx->exact_geom_approximated)
    {
        prc_error(ctx, PRC_API_ERROR_UNSUPPORTED,
            "The exact geometry quality cannot be changed after the tessellations have been counted\n");
        return PRC_API_ERROR_UNSUPPORTED;
    }

    ctx->exact_geom_quality = (uint8_t)quality;
    return 0;
}

PRC_EXPORT prc_api_quality
prc_api_get_exact_geom_quality(const prc_context *ctx)
{
    if (ctx == NULL || ctx->exact_geom_quality > (uint8_t)PRC_API_QUALITY_EXACT)
        return PRC_API_QUALITY_FAST;
    return (prc_api_quality)ctx->exact_geom_quality;
}

/* strcmp without regard to case, for plain ASCII names: strcasecmp is not C99 */
static int
prc_api_name_matches(const char *name, const char *lower_case_word)
{
    for (; *name != '\0' && *lower_case_word != '\0'; name++, lower_case_word++)
    {
        char c = *name;

        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c != *lower_case_word)
            return 0;
    }
    return *name == '\0' && *lower_case_word == '\0';
}

PRC_EXPORT int
prc_api_quality_from_string(const char *name, prc_api_quality *quality)
{
    if (name == NULL || quality == NULL)
        return PRC_API_ERROR_PARAMETER;
    if (prc_api_name_matches(name, "fast"))
        *quality = PRC_API_QUALITY_FAST;
    else if (prc_api_name_matches(name, "medium"))
        *quality = PRC_API_QUALITY_MEDIUM;
    else if (prc_api_name_matches(name, "exact"))
        *quality = PRC_API_QUALITY_EXACT;
    else
        return PRC_API_ERROR_PARAMETER;
    return 0;
}

PRC_EXPORT int
prc_api_get_number_tessellations(prc_context *ctx, prc_api_data data_in,
                                 prc_api_product *model_tree, uint32_t *num_tess,
                                 uint32_t *num_line_tess, uint32_t *num_exact_geom_tess,
                                 uint8_t exact_geom_only)
{
    prc_data *data = (prc_data *)data_in;
    uint32_t num_files;
    uint32_t num_part_tessellations = 0;
    uint32_t num_markup_tessellations = 0;
    uint32_t num_tess_in_file;
    uint32_t i, j, k;
#if PRC_ENABLE_EXACT_GEOM_TESS
    uint64_t exact_geom_face_records = 0;
#endif
    prc_api_child_reserve *reserve = (prc_api_child_reserve *)model_tree->reserved;
    uint32_t num_parts = reserve->num_parts;
    uint32_t num_markups = reserve->num_markups;
    uint32_t num_details = PARTS_DETAIL_INIT_SIZE;
    prc_api_part *part;
    uint32_t style_index;
    uint8_t has_inherited_style;
    uint32_t inherited_color_index;
    uint32_t inherited_color_file_index;
    uint32_t inherited_trans_index;
    uint32_t inherited_trans_file_index;
    uint8_t has_inherited_color;
    uint8_t has_inherited_trans;
    int32_t part_detail_index;
    tess_style_file_part *part_detail;
    uint32_t found_part_match;
    uint32_t markup_index = 0;
    prc_filestructure *file_struct;
    prc_tess *tess;
    prc_tesslation_t tess_type;
    int code;

    *num_exact_geom_tess = 0;
    *num_line_tess = 0;
    *num_tess = 0;

    data->part_details = (tess_style_file_part *)prc_calloc(ctx, sizeof(tess_style_file_part), PARTS_DETAIL_INIT_SIZE);
    if (data->part_details == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_get_number_tessellations\n");
        return PRC_ERROR_MEMORY;
    }

    if (num_markups > 0)
    {
        data->markup_details = (tess_style_file_markup *)prc_calloc(ctx, sizeof(tess_style_file_markup), num_markups);
        if (data->markup_details == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_get_number_tessellations\n");
            return PRC_ERROR_MEMORY;
        }
    }

    num_files = data->file_structure_count;

    for (i = 0; i < num_files; i++)
    {
        /* A file structure with no tessellation section has no tessellation record at all */
        num_tess_in_file = data->file_struct[i].tessellation != NULL ? data->file_struct[i].tessellation->tess_count : 0;
        for (j = 0; j < num_tess_in_file && !exact_geom_only; j++)
        {
            found_part_match = 0;

            /* Search the reserve for parts that have this tessellation and file.
               Note that the tessellation could be for a markup so we need
               to be prepared for that case */
            for (k = 0; k < num_parts; k++)
            {
                part = &reserve->parts[k];

                if (part->name != NULL)
                {
                    if (strncmp((const char *)part->name, "FDD-58098.ipt:2", 15) == 0)
                    {
                        int debug = 1;
                    }
                }

                if (part->biased_tess_index > 0 && part->biased_tess_index - 1 == j &&
                    part->tess_file_index == i)
                {
                    style_index = part->biased_style_index;
                    found_part_match = 1;

                    /* Get the style information */
                    if (part->has_inherited_style)
                    {
                        has_inherited_style = true;
                        if (part->color.has_inheritance)
                        {
                            inherited_color_index = part->color.inherited_value;
                            inherited_color_file_index = part->color.inherited_file_index;
                            has_inherited_color = 1;
                        }
                        else
                        {
                            inherited_color_index = 0;
                            inherited_color_file_index = 0;
                            has_inherited_color = 0;

                        }
                        if (part->transparency.has_inheritance)
                        {
                            inherited_trans_index = part->transparency.inherited_value;
                            inherited_trans_file_index = part->transparency.inherited_file_index;
                            has_inherited_trans = 1;
                        }
                        else
                        {
                            inherited_trans_index = 0;
                            inherited_trans_file_index = 0;
                            has_inherited_trans = 0;
                        }
                    }
                    else
                    {
                        has_inherited_style = false;
                        inherited_color_index = 0;
                        inherited_color_file_index = 0;
                        inherited_trans_index = 0;
                        inherited_trans_file_index = 0;
                        has_inherited_color = 0;
                        has_inherited_trans = 0;
                    }

                    /* Check for existence of this one already */
                    part_detail_index = prc_api_helper(ctx, data, i, j, k,
                        style_index, has_inherited_style,
                        inherited_color_index, inherited_color_file_index,
                        has_inherited_color, inherited_trans_index,
                        inherited_trans_file_index, has_inherited_trans);

                    if (part_detail_index >= 0)
                    {
                        /* We found this combination. Assign the part detail
                        *  index to this part and continue to the next part.
                        *  We do not need to add a new tessellation as this is
                        *  shared amongst multiple parts (likely with a spatial
                        *  location transform) */
                        reserve->parts[k].part_detail_index = part_detail_index;
                        continue;
                    }

                    /* We need to add a new one to the part details */
                    if (num_part_tessellations >= num_details)
                    {
                        tess_style_file_part *new_part_details;
                        num_details *= 2;
                        new_part_details = (tess_style_file_part *)prc_realloc(ctx,
                            data->part_details,
                            sizeof(tess_style_file_part) * num_details);
                        if (new_part_details == NULL)
                        {
                            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_get_number_tessellations\n");
                            return PRC_ERROR_MEMORY;
                        }
                        data->part_details = new_part_details;
                    }

                    part_detail = &data->part_details[num_part_tessellations];
                    part_detail->style_leaf = (void *)reserve->parts[k].RI_item_style_node;
                    part_detail->part_reserve_index = k;
                    /* The part needs its entry's index to find its
                       tessellation; only the reuse path above used to set it,
                       and that never runs (see prc_api_helper), so every part
                       read 0, the first entry's index. */
                    reserve->parts[k].part_detail_index = num_part_tessellations;
                    part_detail->tessellation_index = j;
                    part_detail->tess_file_index = i;
                    part_detail->tessellation = NULL; /* This gets set later when we do the tessellations */
                    part_detail->wire_tessellation = NULL; /* Only added if we have this data */
                    part_detail->style_biased_index = style_index; /* Note that the file index for this has to be the same as the tessellation */
                    part_detail->has_inherited_style = has_inherited_style; /* These inherited styles can be different files */
                    part_detail->has_inherited_color = has_inherited_color;
                    part_detail->has_inherited_trans = has_inherited_trans;
                    part_detail->inherited_color_index = inherited_color_index;
                    part_detail->inherited_trans_index = inherited_trans_index;
                    part_detail->inherited_color_file_index = inherited_color_file_index;
                    part_detail->inherited_trans_file_index = inherited_trans_file_index;
                    if (part->has_entity_ref)
                    {
                        part_detail->has_entity_ref = 1;
                        part_detail->entity_ref = part->entity_ref;
                    }
                    else
                    {
                        part_detail->has_entity_ref = 0;
                    }

                    num_part_tessellations++;

                    /* Grab that tessellation and have a look to see if it has
                       any wire information and is a 3D type.  If yes, then we
                       are going to add a special wire structure for this */
                    file_struct = &data->file_struct[i];
                    tess = &file_struct->tessellation->tess[j];
                    tess_type = tess->tess_type;

                    if (tess_type == PRC_TYPE_TESS_3D)
                    {
                        prc_tess_3d *tess3d = tess->tess_3d;
                        if (tess3d->number_of_wire_indices > 0)
                        {
                            (*num_line_tess)++;
                        }
                    }
                    else if (tess_type == PRC_TYPE_TESS_3D_Compressed)
                    {
                        prc_tess_3d_compressed *tess_compressed = tess->tess_3d_compressed;

                        if (tess_compressed->number_of_edges > 0)
                        {
                            (*num_line_tess)++;
                        }
                    }
                }
            }
            if (!found_part_match)
            {
                /* We didn't find a part that references this tessellation.
                   However we could still have a markup that references
                   this tessellation. In fact, there can be multiple references
                   that use this same markup tessellation, so we need to go
                   through all of the markups and not break after finding one. */
                for (k = 0; k < num_markups; k++)
                {
                    prc_api_markup *markup = &reserve->markups[k];
                    if (markup->biased_tess_index > 0 && markup->biased_tess_index - 1 == j &&
                        markup->file_index == i)
                    {
                        data->markup_details[markup_index].markup_reserve_index = k;
                        data->markup_details[markup_index].tessellation_index = j;
                        data->markup_details[markup_index].tess_file_index = i;
                        data->markup_details[markup_index].style_biased_index = markup->biased_style_index;
                        data->markup_details[markup_index].tessellation = NULL; /* This gets set later when we do the tessellations */
                        markup_index++;
                        num_markup_tessellations++;
                    }
                }
            }
        }

#if PRC_ENABLE_EXACT_GEOM_TESS
        /* Lets also go through the exact geometry data in the file and check
           if we have any of that data for unassigned RIs. If we have that
           and not the tessellation data we will need to create tessellation
           data from the exact geometry */
        /* Likewise a file structure with no geometry section has no geometry record */
        uint32_t top_context_count = data->file_struct[i].geometry != NULL ?
            data->file_struct[i].geometry->exact_geometry.topo_context_count : 0;
        for (j = 0; j < top_context_count; j++)
        {
            prc_topo_context *topo_context = &data->file_struct[i].geometry->exact_geometry.topo_contexts[j];
            uint32_t num_bodies = topo_context->number_of_bodies;

            /* Search the reserve for parts that have no tessellation but have
               exact_geometry with a index_topological_context and index_body.
               When exact_geom_only is set, every part with matching exact
               geometry qualifies, even if it also has stored tessellation
               data (which the loop above never ran over in that case). */
            for (k = 0; k < num_parts; k++)
            {
                part = &reserve->parts[k];

                if ((exact_geom_only || part->biased_tess_index == 0) && part->tess_file_index == i &&
                    part->biased_topo_contex_index == j + 1 && part->biased_body_index < num_bodies + 1 &&
                    part->biased_body_index != 0)
                {
                    /* This is a RI that has no tessellation but has exact geometry.
                       We will need to create tessellation data for this RI */
                    if (data->exact_geom_tess_part_capacity <= data->exact_geom_tess_part_count)
                    {
                        uint32_t old_capacity = data->exact_geom_tess_part_count;
                        uint32_t new_capacity;
                        size_t old_bytes;
                        size_t new_bytes;

                        if (data->exact_geom_tess_part_capacity == 0)
                        {
                            data->exact_geom_tess_part_capacity = 1;
                        }
                        if (data->exact_geom_tess_part_capacity <= data->exact_geom_tess_part_count)
                        {
                            if (data->exact_geom_tess_part_capacity > (UINT32_MAX / 2u))
                            {
                                prc_error(ctx, PRC_ERROR_MEMORY, "exact_geom_capacity overflow in prc_api_get_number_tessellations\n");
                                return PRC_ERROR_MEMORY;
                            }
                            data->exact_geom_tess_part_capacity *= 2;
                        }
                        new_capacity = data->exact_geom_tess_part_capacity;

                        if ((size_t)new_capacity > (SIZE_MAX / sizeof(prc_exact_geom_tess)))
                        {
                            prc_error(ctx, PRC_ERROR_MEMORY, "exact_geom_tess size overflow in prc_api_get_number_tessellations\n");
                            return PRC_ERROR_MEMORY;
                        }

                        old_bytes = (size_t)old_capacity * sizeof(prc_exact_geom_tess);
                        new_bytes = (size_t)new_capacity * sizeof(prc_exact_geom_tess);
                        prc_exact_geom_tess *new_exact_geom_tess = (prc_exact_geom_tess *)prc_realloc(ctx,
                            data->exact_geom_tess_part, new_bytes);
                        if (new_exact_geom_tess == NULL)
                        {
                            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_api_get_number_tessellations\n");
                            return PRC_ERROR_MEMORY;
                        }
                        data->exact_geom_tess_part = new_exact_geom_tess;

                        /* Initialize only the newly added tail to zero. */
                        memset(((unsigned char *)data->exact_geom_tess_part) + old_bytes,
                            0, new_bytes - old_bytes);
                    }

                    /* This first item hands us all the styles for all the faces */
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].style_leaf = (void *)reserve->parts[k].RI_item_style_node;
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].biased_style_index = part->biased_style_index;
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].file_index = i;
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].topo_context_index = j;
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].body_index = part->biased_body_index - 1;
                    data->exact_geom_tess_part[data->exact_geom_tess_part_count].part_reserve_index = k;

                    /* Now approximate the exact geometry. Hand back the number
                       of tessellations this object uses. */
                    uint32_t num_new_exact_geom_tess = 0;
                    code = prc_approximate_objects_exact_geom(ctx, data, &num_new_exact_geom_tess);
                    if (code < 0)
                    {
                        /* What the call allocated before it failed belongs to this entry, and the release frees
                           only the entries that are counted. */
                        data->exact_geom_tess_part_count++;
                        prc_error(ctx, code, "Failed in prc_approximate_exact_geom\n");
                        return code;
                    }

                    /* Across shells and faces, this may be many tessellations
                       just for this one part */
                    data->exact_geom_total_tess_count += num_new_exact_geom_tess;
                    *num_exact_geom_tess = data->exact_geom_total_tess_count;
                    data->exact_geom_tess_part_count++;

                    /* Every part that names a body gets a record for each face of the body, so a body that many
                       parts name is held once for each of them. The records of all the parts together are
                       limited, so that a file cannot make this the product of its parts and its faces. */
                    {
                        prc_exact_geom_tess *added = &data->exact_geom_tess_part[data->exact_geom_tess_part_count - 1];
                        uint32_t shell_index;

                        for (shell_index = 0; added->shells != NULL && shell_index < added->number_of_shells;
                             shell_index++)
                        {
                            exact_geom_face_records += added->shells[shell_index].number_of_faces;
                        }
                        if (exact_geom_face_records > PRC_API_MAX_EXACT_GEOM_FACE_RECORDS)
                        {
                            prc_error(ctx, PRC_API_ERROR_PARSER,
                                "The parts hold more than %u faces of exact geometry together\n",
                                (unsigned)PRC_API_MAX_EXACT_GEOM_FACE_RECORDS);
                            return PRC_API_ERROR_PARSER;
                        }
                    }
                }
            }
        }
#endif
    }

    data->unique_part_count = num_part_tessellations;
    data->unique_markup_count = num_markup_tessellations;
    *num_tess = num_part_tessellations + num_markup_tessellations;
    return 0;
}

/* Here we are looking for multiple styles for a tessellation. For counting
   purposes.  For example same tessellations but different styles (or inherited
   values) */
static uint32_t
prc_internal_api_search_for_multiple_styles(prc_context *ctx,
    prc_api_product *api_tree, uint32_t file_index, uint32_t tess_index)
{
    prc_api_child_reserve *reserve = (prc_api_child_reserve *)api_tree->reserved;
    uint32_t num_parts = reserve->num_parts;
    uint32_t num_markups = reserve->num_markups;
    uint32_t prior_biased_style_index = 0;
    uint8_t prior_set = false;
    uint32_t style_count = 0;
    uint32_t biased_style_index;
    uint32_t file_style_index; /* Only used in inherited case */

    for (uint32_t k = 0; k < num_parts; k++)
    {
        if (reserve->parts[k].biased_tess_index > 0)
        {
            if (reserve->parts[k].biased_tess_index - 1 == tess_index &&
                reserve->parts[k].tess_file_index == file_index)
            {
                /* We are at the tessellation that is in this file. Now we
                   have to be careful. The style could be defined or inherited */
                biased_style_index = reserve->parts[k].biased_style_index;

                if (prior_set)
                {
                    style_count++;
                    if (prior_biased_style_index != biased_style_index)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE, "Tessellation %d has multiple styles in product tree\n", tess_index);
                    }
                }
                else
                {
                    /* This is the first time we have found this tessellation. Set the style index and continue on */
                    prior_biased_style_index = biased_style_index;
                    prior_set = true;
                    style_count = 1;
                }
            }
        }
    }
    return style_count;
}

/* Gets number of unique styles for that tessellation */
PRC_EXPORT uint32_t
prc_api_get_number_styles_for_tessellation(prc_context *ctx, prc_api_data data_in,
    uint32_t file_index)
{
    prc_data *data = (prc_data *)data_in;

    if (file_index >= data->file_structure_count)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "File index out of range in prc_api_get_number_tessellations\n");
        return 0;
    }

    if (data->file_struct[file_index].tessellation == NULL)
        return 0;
    return data->file_struct[file_index].tessellation->tess_count;
}

static int
prc_api_helper_get_tess_and_file_index(prc_context *ctx, prc_api_data data_in,
    uint32_t tess_index, uint32_t *file_index_out, uint32_t *tess_index_out)
{
    prc_data *data = (prc_data *)data_in;
    tess_style_file_part *part_details = data->part_details;
    tess_style_file_markup *markup_details = data->markup_details;

    if (tess_index >= data->unique_part_count + data->unique_markup_count)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "Tessellation index out of range in prc_api_helper_get_tess_and_file_index\n");
        return PRC_API_ERROR_PARAMETER;
    }
    if (tess_index >= data->unique_part_count)
    {
        /* This is a markup tessellation. They occur at the end */
        tess_index = tess_index - data->unique_part_count;
        if (tess_index > data->unique_markup_count - 1)
        {
            prc_error(ctx, PRC_API_ERROR_PARAMETER, "Tessellation index out of range in prc_api_helper_get_tess_and_file_index\n");
            return PRC_API_ERROR_PARAMETER;
        }
        *file_index_out = markup_details[tess_index].tess_file_index;
        *tess_index_out = markup_details[tess_index].tessellation_index;
    }
    else
    {
        /* This is a part tessellation */
        *file_index_out = part_details[tess_index].tess_file_index;
        *tess_index_out = part_details[tess_index].tessellation_index;
    }
    return 0;
}

/* Tess index is the index into either part_details or markup_details in prc_data
   This populates the tessellation with the needed style information and sets
   the api_tess to its type */
PRC_EXPORT int
prc_api_initialize_tessellation(prc_context *ctx, prc_api_data data_in,
                                prc_api_product *model_tree, uint32_t tess_index,
                                prc_api_tess *api_tess, prc_api_tess *api_tess_line,
                                uint8_t *has_line)
{
    prc_data *data = (prc_data*)data_in;
    int code;
    uint32_t file_index = 0;
    uint32_t tessellation_index = 0;
    prc_tess *tessellation;
    tess_style_file_markup *markup_detail = NULL;
    tess_style_file_part *part_detail = NULL;
    prc_api_child_reserve *reserve;

    *has_line = 0;

    if (model_tree == NULL)
        return PRC_API_ERROR;

    reserve = (prc_api_child_reserve *)model_tree->reserved;

    code = prc_api_helper_get_tess_and_file_index(ctx, data_in, tess_index,
                                                  &file_index, &tessellation_index);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_api_helper_get_tess_and_file_index\n");
        return 0;
    }

    if (tess_index >= data->unique_part_count)
    {
        /* This means this is a markup tessellation. We need to adjust the
           index to look in the markup details and not the part details */
        tess_index = tess_index - data->unique_part_count;
        if (tess_index >= data->unique_markup_count)
        {
            prc_error(ctx, PRC_API_INDEX, "Tessellation index out of range in prc_api_initialize_tessellation\n");
            return 0;
        }
        markup_detail = &data->markup_details[tess_index];
    }
    else
    {
        part_detail = &data->part_details[tess_index];
    }

    api_tess->tess_vertices.num_vertices = 0;
    api_tess->tess_vertices.vertices = NULL;
    api_tess->tess_vertices.capacity = 0;
    api_tess->num_line_primitives = 0;
    api_tess->num_text_primitives = 0;
    api_tess->name = NULL;
    api_tess->tess_index = tess_index;
    api_tess->part_index = -1;
    api_tess->product_index = -1;
    api_tess->mark_up_index = -1;
    api_tess->reserved = NULL;
    api_tess->text_primitives = NULL;
    /* No box until the vertices are fetched, and none at all for a
       tessellation that has none (see prc_api_tess) */
    api_tess->bound_box_initialized = 0;
    api_tess->bounding_box_min[0] = 0;
    api_tess->bounding_box_min[1] = 0;
    api_tess->bounding_box_min[2] = 0;
    api_tess->bounding_box_max[0] = 0;
    api_tess->bounding_box_max[1] = 0;
    api_tess->bounding_box_max[2] = 0;

    tessellation = &data->file_struct[file_index].tessellation->tess[tessellation_index];

    switch (tessellation->tess_type)
    {
        case PRC_TYPE_TESS_3D:
            api_tess->type = PRC_API_TESS_3D;
            prc_tess_3d *tess_3d = tessellation->tess_3d;
            if (tess_3d->number_of_wire_indices > 0)
            {
                *has_line = 1;
            }
            break;
        case PRC_TYPE_TESS_3D_Compressed:
            api_tess->type = PRC_API_TESS_3D_Compressed;
            prc_tess_3d_compressed *tess_3d_compressed = tessellation->tess_3d_compressed;
            if (tess_3d_compressed->number_of_edges > 0)
            {
                *has_line = 1;
            }
            break;
        case PRC_TYPE_TESS_3D_Wire:
            api_tess->type = PRC_API_TESS_3D_Wire;
            break;
        case PRC_TYPE_TESS_MarkUp:
            api_tess->type = PRC_API_TESS_MarkUp;
            break;
        default:
            api_tess->type = PRC_API_TESS_UNKNOWN;
            return 0;
    }

    /* We are going to set the default style to what ever this particular
       case is (as we are stepping through the unique cases that encompass
       tessellations and styles). That will create the vertices for the parts
       associated with it and we will assign it to those parts later. */
    if (part_detail != NULL)
    {
        api_tess->style_leaf = part_detail->style_leaf;
        tessellation->biased_style_index = part_detail->style_biased_index;

        if (part_detail->has_entity_ref)
        {
            tessellation->biased_style_index = part_detail->entity_ref.biased_index_of_line_style;
            tessellation->style_file_index = part_detail->entity_ref.file_index;
        }

        if (part_detail->has_inherited_color)
        {
            tessellation->has_inherited_color = 1;
            tessellation->inherited_color_index = part_detail->inherited_color_index;
            tessellation->inherited_color_file_index = part_detail->inherited_color_file_index;
        }
        else
        {
            tessellation->has_inherited_color = 0;
        }

        if (part_detail->has_inherited_trans)
        {
            tessellation->inherited_trans_index = part_detail->inherited_trans_index;
            tessellation->inherited_trans_file_index = part_detail->inherited_trans_file_index;
            tessellation->has_inherited_trans = 1;
        }
        else
        {
            tessellation->has_inherited_trans = 0;
        }

        /* Associate this api_tess with the part now */
        reserve->parts[part_detail->part_reserve_index].tess = api_tess;

        if (*has_line && api_tess_line != NULL)
        {
            api_tess_line->tess_vertices.num_vertices = 0;
            api_tess_line->tess_vertices.vertices = NULL;
            api_tess_line->tess_vertices.capacity = 0;
            api_tess_line->num_line_primitives = 0;
            api_tess_line->num_text_primitives = 0;
            api_tess_line->name = NULL;
            api_tess_line->tess_index = tess_index;
            api_tess_line->part_index = -1;
            api_tess_line->product_index = -1;
            api_tess_line->mark_up_index = -1;
            api_tess_line->reserved = NULL;
            api_tess_line->text_primitives = NULL;
            reserve->parts[part_detail->part_reserve_index].tess_line = api_tess_line;
        }
    }
    else
    {
        /* Markup case. Only a part is counted as having a line tessellation of its own (prc_api_get_number_tessellations
           counts it for a part only), so a markup that names a tessellation with wire data has none: the slot for
           it has not been counted, and a caller that fills a slot because this is set would write past the ones
           that were. */
        *has_line = 0;
        tessellation->biased_style_index = markup_detail->style_biased_index;
        tessellation->style_file_index = markup_detail->tess_file_index;
        tessellation->has_inherited_trans = 0;
        tessellation->has_inherited_color = 0;
        /* Associate this api_tess with the markup now */
        reserve->markups[markup_detail->markup_reserve_index].tess = api_tess;
    }
    return 0;
}

/* Get the type of tessellation from the parsed PRC data */
PRC_EXPORT prc_api_tess_type_t
prc_api_get_tessellation_type(prc_context *ctx, prc_api_data data, uint32_t tess_index)
{
    prc_data *data_in = (prc_data *)data;
    uint32_t file_index;
    uint32_t tessellation_index;
    int code;

    code = prc_api_helper_get_tess_and_file_index(ctx, data_in, tess_index,
                                                  &file_index, &tessellation_index);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_api_helper_get_tess_and_file_index\n");
        return PRC_API_TESS_UNKNOWN;
    }

    switch (data_in->file_struct[file_index].tessellation->tess[tessellation_index].tess_type)
    {
        case PRC_TYPE_TESS_3D:
            return PRC_API_TESS_3D;
        case PRC_TYPE_TESS_3D_Compressed:
            return PRC_API_TESS_3D_Compressed;
        case PRC_TYPE_TESS_3D_Wire:
            return PRC_API_TESS_3D_Wire;
        case PRC_TYPE_TESS_MarkUp:
            return PRC_API_TESS_MarkUp;
        default:
            return PRC_API_TESS_UNKNOWN;
    }
}

/* Exact geometry count methods */
PRC_EXPORT uint32_t
prc_api_get_number_exact_geom_objects(prc_context *ctx, prc_api_data data)
{
    prc_data *data_in = (prc_data *)data;
    return data_in->exact_geom_tess_part_count;
}

PRC_EXPORT uint32_t
prc_api_get_number_exact_geom_shells(prc_context *ctx, prc_api_data data,
                                     uint32_t exact_geom_index)
{
    prc_data *data_in = (prc_data *)data;
    if (exact_geom_index >= data_in->exact_geom_tess_part_count)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "Exact geometry index out of range in prc_api_get_number_exact_geom_shells\n");
        return 0;
    }
    return data_in->exact_geom_tess_part[exact_geom_index].number_of_shells;
}

PRC_EXPORT uint32_t
prc_api_get_number_exact_geom_faces(prc_context *ctx, prc_api_data data,
    uint32_t exact_geom_index, uint32_t shell_index)
{
    prc_data *data_in = (prc_data *)data;
    if (exact_geom_index >= data_in->exact_geom_tess_part_count)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "Exact geometry index out of range in prc_api_get_number_exact_geom_faces\n");
        return 0;
    }
    if (shell_index >= data_in->exact_geom_tess_part[exact_geom_index].number_of_shells)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "Shell index out of range in prc_api_get_number_exact_geom_faces\n");
        return 0;
    }
    return data_in->exact_geom_tess_part[exact_geom_index].shells[shell_index].number_of_faces;
}

/* The tess index in this case is an index into either part_details
   or markup details */
PRC_EXPORT uint32_t
prc_api_get_number_faces(prc_context *ctx, prc_api_data data_in,
    uint32_t tess_index)
{
    prc_data *data = (prc_data *)data_in;
    tess_style_file_part *part_details = data->part_details;
    tess_style_file_markup *markup_details = data->markup_details;
    uint32_t file_index;
    prc_filestructure *files = data->file_struct;
    prc_tess *tessellation;
    uint32_t tessellation_index; /* Tess index in the file */
    int code;

    code = prc_api_helper_get_tess_and_file_index(ctx, data_in, tess_index,
                                                  &file_index, &tessellation_index);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_api_helper_get_tess_and_file_index\n");
        return 0;
    }

    /* Get the tessellation */
    tessellation = &files[file_index].tessellation->tess[tessellation_index];

    switch (tessellation->tess_type)
    {
    case PRC_TYPE_TESS_3D:
        return tessellation->tess_3d->number_of_face_tessellation;
    case PRC_TYPE_TESS_3D_Compressed:
        /* 3D Compressed parts are all triangles and while they can have faces
           with different styles, we will treat this as a single face as the
           faces as they are indexed in the compressed structure can be scattered
           about. Really the face index is only used to express a style that those
           triangles have.

           Gated on is_multiple_line_attribute (real per-face/per-triangle
           style variation), NOT merely line_attribute_array != NULL: every
           compressed tessellation carries a line_attribute_array (Table 174
           requires it be read unconditionally), including a single no-style
           placeholder entry when there is no real per-face variation at all
           -- checking mere non-NULLness here collapsed every compressed
           tessellation's face count to 1 once nanoPRC's own write facility
           started always emitting that placeholder entry (previously it
           only ever emitted one for the supplied-normals/C2 path, so this
           branch was accidentally never exercised by nanoPRC's own C1
           output). */
        /* A tessellation with one line attribute per face (is_multiple_line_attribute
           FALSE, more than one entry) varies by face too: Table 174 stores one
           entry per face then, and the decoder gives every triangle its face's
           style, so it is one face here as well. */
        if (tessellation->tess_3d_compressed->is_multiple_line_attribute ||
            tessellation->tess_3d_compressed->line_attribute_array_size > 1 ||
            (tessellation->tess_3d_compressed->decoded_point_color_array != NULL))
        {
            /* We may need to look at the content of the line_attribute array
               and see that they are all the same */
			return 1;
		}
		else
		{
			return tessellation->tess_3d_compressed->face_number;
		}
    case PRC_TYPE_TESS_Face:
        return PRC_API_ERROR_PARSER;
    case PRC_TYPE_TESS_3D_Wire:
        return 0;
    case PRC_TYPE_TESS_MarkUp:
        return 0;
    default:
        return PRC_API_ERROR_PARSER;
    }
}

PRC_EXPORT uint8_t
prc_api_vertices_have_material(prc_context *ctx, const prc_api_tess *api_tess,
    uint32_t face_index)
{
    if (api_tess->type != PRC_API_TESS_3D_Compressed)
    {
        return 0;
    }

    return api_tess->tess_faces[face_index].vertices_have_style;
}

PRC_EXPORT uint8_t
prc_api_skip_face(prc_context *ctx, const prc_api_tess *api_tess,
    uint32_t face_index)
{
    if (api_tess->type == PRC_API_TESS_3D && face_index < api_tess->num_faces)
    {
        return api_tess->tess_faces[face_index].disable_face;
    }
    if (api_tess->type == PRC_API_TESS_3D_Compressed)
    {
        return api_tess->tess_faces[0].disable_face;
    }
    if (api_tess->type == PRC_API_TESS_3D_Wire_Extra && face_index < api_tess->num_faces)
    {
        return api_tess->tess_faces[face_index].disable_face;
    }
    if (api_tess->type == PRC_API_EXACT_GEOM)
    {
        /* We need to decide what we want to do here TODO. */
        return 0;
    }
    return 0;
}

/* Will need to do this per face at some point */
PRC_EXPORT int
prc_api_face_is_material(prc_context *ctx, const prc_api_tess *api_tess,
                         uint32_t face_index)
{
    int code;

    if (api_tess->type == PRC_API_EXACT_GEOM)
    {
        /* Get the shell and face index (in the api_tes structure) to figure
           out which one this is */
        uint32_t shell_index;
        uint32_t shell_face_index;

        code = prc_api_helper_exact_geom_flat_face_to_shell_face(ctx,
            api_tess, face_index, &shell_index, &shell_face_index);
        if (code < 0)
        {
            return 0;
        }
        return api_tess->shells[shell_index].shell_faces[shell_face_index].is_material;
    }

    if (api_tess->type != PRC_API_TESS_3D)
    {
        if (api_tess->type == PRC_API_TESS_3D_Compressed)
        {
            if (api_tess->tess_faces[face_index].face_has_single_style &&
                api_tess->is_material)
            {
                return 1;
            }
        }
        else
        {
            return 0;
        }
    }
    else
    {
        if (api_tess->num_faces == 1 && api_tess->is_material)
        {
            return 1;
        }
        if (api_tess->num_faces > 1)
        {
            if (face_index > api_tess->num_faces - 1)
            {
                return PRC_API_ERROR_PARAMETER;
            }
            else
            {
                if (api_tess->tess_faces[face_index].is_material)
                {
                    return 1;
                }
            }
        }
    }
    return 0;
}

PRC_EXPORT void
prc_api_get_face_material(prc_context *ctx, const prc_api_tess *api_tess,
    prc_api_material *material, uint32_t face_index)
{
    if (api_tess->type == PRC_API_TESS_3D || api_tess->type == PRC_API_EXACT_GEOM)
    {
        prc_internal_api_face *face_reserved = NULL;

        if (api_tess->type == PRC_API_TESS_3D && api_tess->num_faces == 0)
        {
            return;
        }

        if (api_tess->type == PRC_API_TESS_3D)
        {
            face_reserved =
                prc_face_internal_face(&api_tess->tess_faces[face_index]);
        }
        else
        {
            uint32_t shell_index_out, face_index_out;
            int code;

            code = prc_api_helper_exact_geom_flat_face_to_shell_face(ctx,
                api_tess, face_index, &shell_index_out, &face_index_out);
            if (code < 0)
                return;
            /* A wire has no face data behind it: it is not read as a face */
            if (api_tess->shells[shell_index_out].shell_faces[face_index_out].is_exact_geom_wire)
                return;
            face_reserved = (prc_internal_api_face*) api_tess->shells[shell_index_out].shell_faces[face_index_out].reserved;
        }
        if (face_reserved == NULL)
        {
            return;
        }

        material->ambient_alpha = (float) face_reserved->style->ambient_alpha;
        material->emissive_alpha = (float) face_reserved->style->emissive_alpha;
        material->diffuse_alpha = (float) face_reserved->style->diffuse_alpha;
        material->specular_alpha = (float)  face_reserved->style->specular_alpha;

        material->ambient[0] = (float)face_reserved->style->ambient_color[0];
        material->ambient[1] = (float)face_reserved->style->ambient_color[1];
        material->ambient[2] = (float)face_reserved->style->ambient_color[2];

        material->emissive[0] = (float)face_reserved->style->emissive_color[0];
        material->emissive[1] = (float)face_reserved->style->emissive_color[1];
        material->emissive[2] = (float)face_reserved->style->emissive_color[2];

        material->diffuse[0] = (float)face_reserved->style->diffuse_color[0];
        material->diffuse[1] = (float)face_reserved->style->diffuse_color[1];
        material->diffuse[2] = (float)face_reserved->style->diffuse_color[2];

        material->specular[0] = (float)face_reserved->style->specular_color[0];
        material->specular[1] = (float)face_reserved->style->specular_color[1];
        material->specular[2] = (float)face_reserved->style->specular_color[2];

        material->shininess = (float)face_reserved->style->shininess;

    }
    else if (api_tess->type == PRC_API_TESS_3D_Wire)
    {
        memccpy(material, &api_tess->tess_material, 1, sizeof(prc_api_material));
    }
    else if (api_tess->type == PRC_API_TESS_3D_Compressed &&
        api_tess->tess_faces->face_has_single_style && api_tess->is_material)
    {
        prc_api_material *material_in = &api_tess->tess_faces[0].material;
        material->ambient_alpha = material_in->ambient_alpha;
        material->diffuse_alpha = material_in->diffuse_alpha;
        material->specular_alpha = material_in->specular_alpha;
        material->shininess = material_in->shininess;
        material->ambient[0] = material_in->ambient[0];
        material->ambient[1] = material_in->ambient[1];
        material->ambient[2] = material_in->ambient[2];
        material->emissive[0] = material_in->emissive[0];
        material->emissive[1] = material_in->emissive[1];
        material->emissive[2] = material_in->emissive[2];
        material->diffuse[0] = material_in->diffuse[0];
        material->diffuse[1] = material_in->diffuse[1];
        material->diffuse[2] = material_in->diffuse[2];
        material->specular[0] = material_in->specular[0];
        material->specular[1] = material_in->specular[1];
        material->specular[2] = material_in->specular[2];
        material->ambient_alpha = material_in->ambient_alpha;
        material->diffuse_alpha = material_in->diffuse_alpha;
        material->specular_alpha = material_in->specular_alpha;
        material->shininess = material_in->shininess;
    }
    else
    {
        /* For Markup and other types, there is no material to get. */
        memset(material, 0, sizeof(prc_api_material));
        material->ambient_alpha = 1.0f; /* Default values */
        material->diffuse_alpha = 1.0f;
        material->specular_alpha = 1.0f;
        material->shininess = 0.0f;
    }
}

/* The main header's unique_id_application against nanoPRC's own (see
   prc_app_id.h). */
PRC_EXPORT int
prc_api_written_by_nanoprc(prc_context *ctx, prc_api_data data_in)
{
    prc_data *data = (prc_data *)data_in;
    const prc_unique_id *id;

    (void)ctx;
    if (data == NULL || data->header == NULL)
        return 0;
    id = &data->header->unique_id_application;
    if (id->unique_id0 == PRC_NANOPRC_APP_UID0 &&
        id->unique_id1 == PRC_NANOPRC_APP_UID1 &&
        id->unique_id2 == PRC_NANOPRC_APP_UID2 &&
        id->unique_id3 == PRC_NANOPRC_APP_UID3)
        return 1;
    /* The ASCII application id above may have been edited away; the
       provenance tag in unique_id_file is the edit-resistant fallback (see
       PRC_NANOPRC_FILE_MARK_TAG in prc_app_id.h). */
    return data->header->unique_id_file.unique_id0 == PRC_NANOPRC_FILE_MARK_TAG;
}

static int
prc_pdf_hex_nibble(char c)
{
    if (c >= '0' && !(c > '9')) return c - '0';
    if (c >= 'a' && !(c > 'f')) return c - 'a' + 10;
    if (c >= 'A' && !(c > 'F')) return c - 'A' + 10;
    return -1;
}

static int
prc_pdf_read_single_node_block(prc_context *ctx, const uint8_t *byte_ptr,
    size_t rem_bytes, prc_pdf_node_path *out_path, size_t *bytes_consumed)
{
    prc_bit_state rs;
    uint8_t i;

    memset(out_path, 0, sizeof(prc_pdf_node_path));
    prc_init_bit_state(ctx, &rs, (uint8_t *)byte_ptr, rem_bytes);

    for (i = 0; i != 4; i++)
    {
        out_path->fs_uid[i] = prc_bitread_uint32(ctx, &rs);
        if (rs.overrun)
            return -1;
    }

    while (rs.bit_count >= 16 && !((out_path->depth + 2) > PRC_PDF_MAX_NODE_PATH))
    {
        uint32_t entity_type = prc_bitread_uint32(ctx, &rs);
        uint32_t entity_id;
        if (rs.overrun)
            break;

        entity_id = prc_bitread_uint32(ctx, &rs);
        if (rs.overrun)
            break;

        out_path->entity_ids[out_path->depth++] = entity_type;
        out_path->entity_ids[out_path->depth++] = entity_id;

        /* Only ProductOccurrence and RI_Set can have child steps in the same
           block; any other entity type (BrepModel, PolyBrepModel, Markup, etc.)
           is a leaf that terminates Block 1. */
        if (entity_type != PRC_TYPE_ASM_ProductOccurrence &&
            entity_type != PRC_TYPE_RI_Set)
            break;
    }

    out_path->valid = (out_path->depth > 0) ? 1 : 0;

    {
        size_t total_bits = rem_bytes * 8;
        size_t bits_read = total_bits - (size_t)rs.bit_count;
        *bytes_consumed = (bits_read + 7) / 8;
    }

    return out_path->valid ? 0 : -1;
}

PRC_EXPORT int
prc_api_pdf_node_path_equals(const prc_pdf_node_path *a, const prc_pdf_node_path *b)
{
    uint8_t i;

    if (a == NULL || b == NULL)
        return 0;
    if (!a->valid || !b->valid)
        return 0;
    if (a->depth != b->depth)
        return 0;

    for (i = 0; i != 4; i++)
    {
        if (a->fs_uid[i] != b->fs_uid[i])
            return 0;
    }

    for (i = 0; i != a->depth; i++)
    {
        if (a->entity_ids[i] != b->entity_ids[i])
            return 0;
    }

    return 1;
}

PRC_EXPORT int
prc_api_decode_pdf_node_path(prc_context *ctx, const char *pdf_n_str,
    prc_pdf_node_path *out_node_path, prc_pdf_node_path *out_parent_path)
{
    const char *last_dot;
    const char *hex_str;
    size_t hex_len;
    size_t byte_len;
    uint8_t *buf;
    size_t i;
    size_t consumed = 0;

    if (pdf_n_str == NULL || out_node_path == NULL)
        return PRC_API_ERROR_PARAMETER;

    memset(out_node_path, 0, sizeof(prc_pdf_node_path));
    if (out_parent_path != NULL)
        memset(out_parent_path, 0, sizeof(prc_pdf_node_path));

    last_dot = strrchr(pdf_n_str, '.');
    hex_str = (last_dot != NULL) ? (last_dot + 1) : pdf_n_str;

    hex_len = strlen(hex_str);
    if (hex_len == 0 || (hex_len % 2) != 0)
        return PRC_API_ERROR_PARSER;

    byte_len = hex_len / 2;
    buf = (uint8_t *)prc_malloc(ctx, byte_len);
    if (buf == NULL)
        return PRC_API_ERROR_MEMORY;

    for (i = 0; i != byte_len; i++)
    {
        int hi = prc_pdf_hex_nibble(hex_str[i * 2]);
        int lo = prc_pdf_hex_nibble(hex_str[i * 2 + 1]);
        if (hi == -1 || lo == -1)
        {
            prc_free(ctx, buf);
            return PRC_API_ERROR_PARSER;
        }
        buf[i] = (uint8_t)((hi << 4) | lo);
    }

    if (prc_pdf_read_single_node_block(ctx, buf, byte_len, out_node_path, &consumed) != 0)
    {
        prc_free(ctx, buf);
        return PRC_API_ERROR_PARSER;
    }

    if (consumed != byte_len && out_parent_path != NULL)
    {
        size_t consumed2 = 0;
        if (prc_pdf_read_single_node_block(ctx, buf + consumed, byte_len - consumed,
            out_parent_path, &consumed2) != 0)
        {
            prc_free(ctx, buf);
            return PRC_API_ERROR_PARSER;
        }
    }

    prc_free(ctx, buf);
    return 0;
}

/* Iterative tree search matching decoded PDF paths against model_tree */
PRC_EXPORT int
prc_api_find_node_by_pdf_name(prc_context *ctx, prc_api_product *model_tree,
    const char *pdf_n_str, prc_api_pdf_node_match *out_match)
{
    prc_pdf_node_path target_path;
    prc_pdf_node_path parent_path;
    prc_api_product **prod_stack;
    size_t prod_size = 0;
    size_t prod_cap = 64;
    int code;

    if (model_tree == NULL || pdf_n_str == NULL || out_match == NULL)
        return PRC_API_ERROR_PARAMETER;

    memset(out_match, 0, sizeof(prc_api_pdf_node_match));

    code = prc_api_decode_pdf_node_path(ctx, pdf_n_str, &target_path, &parent_path);
    if (code != 0)
        return code;

    prod_stack = (prc_api_product **)prc_malloc(ctx, prod_cap * sizeof(prc_api_product *));
    if (prod_stack == NULL)
        return PRC_API_ERROR_MEMORY;

    prod_stack[prod_size++] = model_tree;

    while (prod_size > 0)
    {
        prc_api_product *prod = prod_stack[--prod_size];
        size_t k;

        /* 1. Check product itself */
        if (prc_api_pdf_node_path_equals(&prod->node_path, &target_path))
        {
            out_match->kind = PRC_API_PDF_MATCH_PRODUCT;
            out_match->product = prod;
            prc_free(ctx, prod_stack);
            return 0;
        }

        /* 2. Check markups on this product / 3D PMI node */
        if (prod->markup != NULL && prod->num_markups > 0)
        {
            uint32_t m;
            for (m = 0; m != prod->num_markups; m++)
            {
                if (prc_api_pdf_node_path_equals(&prod->markup[m].node_path, &target_path))
                {
                    if (!parent_path.valid || prc_api_pdf_node_path_equals(&prod->node_path, &parent_path))
                    {
                        out_match->kind = PRC_API_PDF_MATCH_MARKUP;
                        out_match->product = prod;
                        out_match->markup = &prod->markup[m];
                        prc_free(ctx, prod_stack);
                        return 0;
                    }
                }
            }
        }

        /* 3. Check representation items (including nested RI_Sets) under prod->part */
        if (prod->part != NULL && prod->part->rep_items != NULL && prod->part->num_rep_items > 0)
        {
            prc_api_part **ri_stack;
            size_t ri_size = 0;
            size_t ri_cap = 32;

            ri_stack = (prc_api_part **)prc_malloc(ctx, ri_cap * sizeof(prc_api_part *));
            if (ri_stack == NULL)
            {
                prc_free(ctx, prod_stack);
                return PRC_API_ERROR_MEMORY;
            }

            for (k = 0; k != prod->part->num_rep_items; k++)
            {
                if (ri_size == ri_cap)
                {
                    prc_api_part **grown;
                    ri_cap *= 2;
                    grown = (prc_api_part **)prc_realloc(ctx, ri_stack, ri_cap * sizeof(prc_api_part *));
                    if (grown == NULL)
                    {
                        prc_free(ctx, ri_stack);
                        prc_free(ctx, prod_stack);
                        return PRC_API_ERROR_MEMORY;
                    }
                    ri_stack = grown;
                }
                ri_stack[ri_size++] = &prod->part->rep_items[k];
            }

            while (ri_size > 0)
            {
                prc_api_part *ri = ri_stack[--ri_size];
                size_t r;

                if (prc_api_pdf_node_path_equals(&ri->node_path, &target_path))
                {
                    if (!parent_path.valid || prc_api_pdf_node_path_equals(&prod->node_path, &parent_path))
                    {
                        out_match->kind = PRC_API_PDF_MATCH_PART;
                        out_match->product = prod;
                        out_match->part = ri;
                        prc_free(ctx, ri_stack);
                        prc_free(ctx, prod_stack);
                        return 0;
                    }
                }

                for (r = 0; r != ri->num_rep_items; r++)
                {
                    if (ri_size == ri_cap)
                    {
                        prc_api_part **grown;
                        ri_cap *= 2;
                        grown = (prc_api_part **)prc_realloc(ctx, ri_stack, ri_cap * sizeof(prc_api_part *));
                        if (grown == NULL)
                        {
                            prc_free(ctx, ri_stack);
                            prc_free(ctx, prod_stack);
                            return PRC_API_ERROR_MEMORY;
                        }
                        ri_stack = grown;
                    }
                    ri_stack[ri_size++] = &ri->rep_items[r];
                }
            }

            prc_free(ctx, ri_stack);
        }

        /* 4. Push child products */
        for (k = 0; k != prod->num_children; k++)
        {
            if (prod_size == prod_cap)
            {
                prc_api_product **grown;
                prod_cap *= 2;
                grown = (prc_api_product **)prc_realloc(ctx, prod_stack, prod_cap * sizeof(prc_api_product *));
                if (grown == NULL)
                {
                    prc_free(ctx, prod_stack);
                    return PRC_API_ERROR_MEMORY;
                }
                prod_stack = grown;
            }
            prod_stack[prod_size++] = &prod->children[k];
        }
    }

    prc_free(ctx, prod_stack);
    return 0;
}

/* Scene walker for easier application use */
typedef struct
{
    uint8_t is_product; /* 1 = product, 0 = part/RI */
    const prc_api_product *product;
    const prc_api_part *part;
    prc_api_transform parent_world;
    uint8_t parent_removed;
} prc_api_walk_work;

static int
prc_api_walk_push(prc_context *ctx, prc_api_walk_work **stack, size_t *size,
    size_t *capacity, prc_api_walk_work item)
{
    if (*size >= *capacity)
    {
        size_t new_cap = (*capacity) * 2;
        prc_api_walk_work *grown = (prc_api_walk_work *)prc_realloc(ctx, *stack,
            new_cap * sizeof(prc_api_walk_work));
        if (grown == NULL)
            return PRC_API_ERROR_MEMORY;
        *stack = grown;
        *capacity = new_cap;
    }
    (*stack)[(*size)++] = item;
    return 0;
}

static void
prc_api_walk_compute_world_bbox(const prc_api_tess *tess,
    const prc_api_transform *world, double out_min[3], double out_max[3],
    uint8_t *has_bounds)
{
    int c;
    *has_bounds = 0;
    out_min[0] = out_min[1] = out_min[2] = 0.0;
    out_max[0] = out_max[1] = out_max[2] = 0.0;

    if (tess == NULL || !tess->bound_box_initialized)
        return;

    if (world == NULL || world->is_identity)
    {
        out_min[0] = tess->bounding_box_min[0];
        out_min[1] = tess->bounding_box_min[1];
        out_min[2] = tess->bounding_box_min[2];
        out_max[0] = tess->bounding_box_max[0];
        out_max[1] = tess->bounding_box_max[1];
        out_max[2] = tess->bounding_box_max[2];
        *has_bounds = 1;
        return;
    }

    out_min[0] = out_min[1] = out_min[2] = DBL_MAX;
    out_max[0] = out_max[1] = out_max[2] = -DBL_MAX;

    for (c = 0; c < 8; c++)
    {
        double in_pt[3];
        double out_pt[3];
        in_pt[0] = (c & 1) ? tess->bounding_box_max[0] : tess->bounding_box_min[0];
        in_pt[1] = (c & 2) ? tess->bounding_box_max[1] : tess->bounding_box_min[1];
        in_pt[2] = (c & 4) ? tess->bounding_box_max[2] : tess->bounding_box_min[2];
        prc_api_transform_point(world, in_pt, out_pt);

        if (out_pt[0] < out_min[0]) out_min[0] = out_pt[0];
        if (out_pt[1] < out_min[1]) out_min[1] = out_pt[1];
        if (out_pt[2] < out_min[2]) out_min[2] = out_pt[2];
        if (out_pt[0] > out_max[0]) out_max[0] = out_pt[0];
        if (out_pt[1] > out_max[1]) out_max[1] = out_pt[1];
        if (out_pt[2] > out_max[2]) out_max[2] = out_pt[2];
    }
    *has_bounds = 1;
}

static void
prc_api_walk_accumulate_scene_bounds(const prc_api_scene_instance *inst,
    double scene_min[3], double scene_max[3], uint8_t *has_scene_bounds)
{
    if (!inst->visible || inst->is_removed || !inst->has_bounds)
        return;

    if (!(*has_scene_bounds))
    {
        scene_min[0] = inst->world_bbox_min[0];
        scene_min[1] = inst->world_bbox_min[1];
        scene_min[2] = inst->world_bbox_min[2];
        scene_max[0] = inst->world_bbox_max[0];
        scene_max[1] = inst->world_bbox_max[1];
        scene_max[2] = inst->world_bbox_max[2];
        *has_scene_bounds = 1;
    }
    else
    {
        if (inst->world_bbox_min[0] < scene_min[0]) scene_min[0] = inst->world_bbox_min[0];
        if (inst->world_bbox_min[1] < scene_min[1]) scene_min[1] = inst->world_bbox_min[1];
        if (inst->world_bbox_min[2] < scene_min[2]) scene_min[2] = inst->world_bbox_min[2];
        if (inst->world_bbox_max[0] > scene_max[0]) scene_max[0] = inst->world_bbox_max[0];
        if (inst->world_bbox_max[1] > scene_max[1]) scene_max[1] = inst->world_bbox_max[1];
        if (inst->world_bbox_max[2] > scene_max[2]) scene_max[2] = inst->world_bbox_max[2];
    }
}

PRC_EXPORT int
prc_api_walk_scene(prc_context *ctx, prc_api_data data_in,
    const prc_api_walk_options *options, prc_api_scene_visit_fn callback,
    void *user_data, double scene_bbox_min[3], double scene_bbox_max[3],
    uint8_t *has_scene_bounds)
{
    prc_data *data = (prc_data *)data_in;
    prc_api_walk_options opts;
    uint32_t num_parts = 0, num_products = 0, num_markups = 0;
    prc_api_product *model_tree = NULL;
    uint32_t total_tess = 0, total_line_tess = 0, total_exact_tess = 0;
    uint32_t exact_obj_count = 0;
    prc_api_tess *tesses = NULL;
    prc_api_tess *tesses_line = NULL;
    prc_api_tess *tesses_exact = NULL;
    const prc_api_tess **exact_part_map = NULL;
    prc_api_child_reserve *reserve = NULL;
    prc_api_walk_work *stack = NULL;
    size_t stack_size = 0, stack_cap = 64;
    double local_scene_min[3] = { 0.0, 0.0, 0.0 };
    double local_scene_max[3] = { 0.0, 0.0, 0.0 };
    uint8_t local_has_bounds = 0;
    uint32_t k, j, i, line_idx = 0;
    int rc = 0;

    if (ctx == NULL || data == NULL || callback == NULL)
    {
        if (ctx != NULL)
            prc_error(ctx, PRC_API_ERROR_PARAMETER, "NULL parameter in prc_api_walk_scene\n");
        return PRC_API_ERROR_PARAMETER;
    }

    memset(&opts, 0, sizeof(opts));
    if (options != NULL)
        opts = *options;

    rc = prc_api_prep_model_tree(ctx, data_in, &num_parts, &num_products, &num_markups);
    if (rc < 0)
        return rc;

    rc = prc_api_create_model_tree(ctx, data_in, &model_tree, num_parts, num_products, num_markups);
    if (rc < 0)
        return rc;

    reserve = (prc_api_child_reserve *)model_tree->reserved;

    rc = prc_api_get_number_tessellations(ctx, data_in, model_tree,
        &total_tess, &total_line_tess, &total_exact_tess, opts.exact_geom_only);
    if (rc < 0)
        goto cleanup;

    if (total_tess > 0)
    {
        tesses = (prc_api_tess *)prc_calloc(ctx, total_tess, sizeof(prc_api_tess));
        if (tesses == NULL)
        {
            rc = PRC_API_ERROR_MEMORY;
            goto cleanup;
        }
    }

    if (total_line_tess > 0)
    {
        tesses_line = (prc_api_tess *)prc_calloc(ctx, total_line_tess, sizeof(prc_api_tess));
        if (tesses_line == NULL)
        {
            rc = PRC_API_ERROR_MEMORY;
            goto cleanup;
        }
    }

    for (k = 0; k < total_tess; k++)
    {
        prc_api_tess *tess = &tesses[k];
        prc_api_tess *tess_line = (total_line_tess > 0 && line_idx < total_line_tess)
            ? &tesses_line[line_idx] : NULL;
        uint8_t has_line = 0;
        uint32_t n_faces = prc_api_get_number_faces(ctx, data_in, k);

        if (prc_api_get_tessellation_type(ctx, data_in, k) == PRC_API_TESS_3D_Compressed)
            n_faces = 1;

        tess->num_faces = n_faces;
        if (n_faces > 0)
        {
            tess->tess_faces = (prc_api_face *)prc_calloc(ctx, n_faces, sizeof(prc_api_face));
            if (tess->tess_faces == NULL)
            {
                rc = PRC_API_ERROR_MEMORY;
                goto cleanup;
            }
        }

        rc = prc_api_initialize_tessellation(ctx, data_in, model_tree, k, tess, tess_line, &has_line);
        if (rc < 0)
            goto cleanup;

        if (has_line && tess_line != NULL)
        {
            tess_line->num_faces = n_faces;
            if (n_faces > 0)
            {
                tess_line->tess_faces = (prc_api_face *)prc_calloc(ctx, n_faces, sizeof(prc_api_face));
                if (tess_line->tess_faces == NULL)
                {
                    rc = PRC_API_ERROR_MEMORY;
                    goto cleanup;
                }
            }
        }

        if (tess->type == PRC_API_TESS_UNKNOWN)
            continue;

        if (tess->type == PRC_API_TESS_3D_Wire || tess->type == PRC_API_TESS_MarkUp)
        {
            rc = prc_api_get_tessellation_vertices(ctx, data_in, k, 0, NULL, tess);
            if (rc < 0)
                goto cleanup;
        }
        else
        {
            for (j = 0; j < tess->num_faces; j++)
            {
                rc = prc_api_get_tessellation_vertices(ctx, data_in, k, j, &tess->tess_faces[j], tess);
                if (rc < 0)
                    goto cleanup;
            }
        }

        if (has_line && tess_line != NULL)
        {
            for (j = 0; j < tess->num_faces; j++)
            {
                rc = prc_api_get_line_tessellation_vertices(ctx, data_in, k, j,
                    &tess_line->tess_faces[j], tess_line);
                if (rc < 0)
                    goto cleanup;
            }
            line_idx++;
        }
    }

    if (total_exact_tess > 0)
    {
        uint32_t tess_counter = 0;
        exact_obj_count = prc_api_get_number_exact_geom_objects(ctx, data_in);

        if (exact_obj_count > 0)
        {
            tesses_exact = (prc_api_tess *)prc_calloc(ctx, exact_obj_count, sizeof(prc_api_tess));
            if (tesses_exact == NULL)
            {
                rc = PRC_API_ERROR_MEMORY;
                goto cleanup;
            }
            if (reserve != NULL && reserve->num_parts > 0)
            {
                exact_part_map = (const prc_api_tess **)prc_calloc(ctx,
                    reserve->num_parts, sizeof(const prc_api_tess *));
                if (exact_part_map == NULL)
                {
                    rc = PRC_API_ERROR_MEMORY;
                    goto cleanup;
                }
            }

            for (k = 0; k < exact_obj_count; k++)
            {
                uint32_t shell_count = prc_api_get_number_exact_geom_shells(ctx, data_in, k);
                tesses_exact[k].num_shells = shell_count;
                if (shell_count > 0)
                {
                    tesses_exact[k].shells = (prc_api_shell *)prc_calloc(ctx,
                        shell_count, sizeof(prc_api_shell));
                    if (tesses_exact[k].shells == NULL)
                    {
                        rc = PRC_API_ERROR_MEMORY;
                        goto cleanup;
                    }
                }

                for (j = 0; j < shell_count; j++)
                {
                    uint32_t face_count = prc_api_get_number_exact_geom_faces(ctx, data_in, k, j);
                    tesses_exact[k].shells[j].num_faces = face_count;
                    if (face_count > 0)
                    {
                        tesses_exact[k].shells[j].shell_faces = (prc_api_face *)prc_calloc(ctx,
                            face_count, sizeof(prc_api_face));
                        if (tesses_exact[k].shells[j].shell_faces == NULL)
                        {
                            rc = PRC_API_ERROR_MEMORY;
                            goto cleanup;
                        }
                    }

                    for (i = 0; i < face_count; i++)
                    {
                        rc = prc_api_get_exact_geometry_tessellation_vertices(ctx,
                            data_in, model_tree, k, j, i, tess_counter++, &tesses_exact[k]);
                        if (rc < 0)
                            goto cleanup;
                    }
                }

                if (exact_part_map != NULL && data->exact_geom_tess_part != NULL)
                {
                    uint32_t p_idx = data->exact_geom_tess_part[k].part_reserve_index;
                    if (p_idx < reserve->num_parts)
                        exact_part_map[p_idx] = &tesses_exact[k];
                }
            }
        }
    }

    stack = (prc_api_walk_work *)prc_malloc(ctx, stack_cap * sizeof(prc_api_walk_work));
    if (stack == NULL)
    {
        rc = PRC_API_ERROR_MEMORY;
        goto cleanup;
    }

    {
        prc_api_walk_work root_work;
        memset(&root_work, 0, sizeof(root_work));
        root_work.is_product = 1;
        root_work.product = model_tree;
        prc_api_set_transform_identity(ctx, &root_work.parent_world);
        root_work.parent_removed = 0;
        stack[stack_size++] = root_work;
    }

    while (stack_size > 0 && rc == 0)
    {
        prc_api_walk_work cur = stack[--stack_size];

        if (cur.is_product)
        {
            const prc_api_product *prod = cur.product;
            prc_api_transform prod_world = cur.parent_world;
            uint8_t prod_removed = cur.parent_removed ||
                ((prod->behavior_bit_field2 & PRC_WALK_REMOVED_BYTE2) != 0);

            if (prod->location_set && !prod->location.is_identity)
            {
                prc_api_transform loc = prod->location;
                prc_api_update_transform(ctx, &prod_world, &loc);
            }

            /* Push children in reverse order so LIFO stack visits them in tree order */
            if (prod->children != NULL && prod->num_children > 0)
            {
                size_t c = prod->num_children;
                while (c-- > 0)
                {
                    prc_api_walk_work child_w;
                    memset(&child_w, 0, sizeof(child_w));
                    child_w.is_product = 1;
                    child_w.product = &prod->children[c];
                    child_w.parent_world = prod_world;
                    child_w.parent_removed = prod_removed;
                    rc = prc_api_walk_push(ctx, &stack, &stack_size, &stack_cap, child_w);
                    if (rc < 0)
                        goto cleanup;
                }
            }

            if (prod->part != NULL)
            {
                prc_api_walk_work part_w;
                memset(&part_w, 0, sizeof(part_w));
                part_w.is_product = 0;
                part_w.product = prod;
                part_w.part = prod->part;
                part_w.parent_world = prod_world;
                part_w.parent_removed = prod_removed;
                rc = prc_api_walk_push(ctx, &stack, &stack_size, &stack_cap, part_w);
                if (rc < 0)
                    goto cleanup;
            }

            if (opts.include_markups && prod->markup != NULL && prod->num_markups > 0)
            {
                uint32_t m;
                for (m = 0; m < prod->num_markups && rc == 0; m++)
                {
                    const prc_api_markup *mk = &prod->markup[m];
                    uint8_t mk_removed = prod_removed ||
                        ((mk->behavior_bit_field2 & PRC_WALK_REMOVED_BYTE2) != 0);
                    uint8_t mk_visible = (!mk_removed && mk->visible != 0) ? 1 : 0;
                    prc_api_scene_instance inst;

                    if (mk->tess == NULL)
                        continue;
                    if (!mk_visible && !opts.include_hidden)
                        continue;

                    memset(&inst, 0, sizeof(inst));
                    inst.kind = PRC_API_SCENE_ITEM_MARKUP;
                    inst.product = prod;
                    inst.markup = mk;
                    inst.tess = mk->tess;
                    inst.world_transform = prod_world;
                    inst.visible = mk_visible;
                    inst.is_removed = mk_removed;
                    inst.node_path = mk->node_path;
                    inst.parent_product_path = prod->node_path;
                    prc_api_walk_compute_world_bbox(mk->tess, &prod_world,
                        inst.world_bbox_min, inst.world_bbox_max, &inst.has_bounds);
                    prc_api_walk_accumulate_scene_bounds(&inst,
                        local_scene_min, local_scene_max, &local_has_bounds);

                    rc = callback(ctx, data_in, &inst, user_data);
                }
            }
        }
        else
        {
            const prc_api_part *item = cur.part;
            prc_api_transform item_world = cur.parent_world;
            prc_api_transform local_cs;
            const prc_api_tess *resolved_tess = item->tess;
            uint8_t item_removed = cur.parent_removed ||
                ((item->behavior_bit_field2 & PRC_WALK_REMOVED_BYTE2) != 0) ||
                (item->has_entity_ref && ((item->entity_ref.behavior_bit_field2 & PRC_WALK_REMOVED_BYTE2) != 0));
            uint8_t item_visible = (!item_removed && item->visible != 0) ? 1 : 0;

            if (prc_api_get_item_placement(ctx, data_in, item, &local_cs) == 0 && !local_cs.is_identity)
                prc_api_update_transform(ctx, &item_world, &local_cs);

            if (resolved_tess == NULL && exact_part_map != NULL && reserve != NULL && reserve->parts != NULL)
            {
                ptrdiff_t idx = item - reserve->parts;
                if (idx >= 0 && (size_t)idx < reserve->num_parts)
                    resolved_tess = exact_part_map[idx];
            }

            /* Push nested rep_items (RI_Set children) in reverse order */
            if (item->rep_items != NULL && item->num_rep_items > 0)
            {
                size_t r = item->num_rep_items;
                while (r-- > 0)
                {
                    prc_api_walk_work ri_w;
                    memset(&ri_w, 0, sizeof(ri_w));
                    ri_w.is_product = 0;
                    ri_w.product = cur.product;
                    ri_w.part = &item->rep_items[r];
                    ri_w.parent_world = item_world;
                    ri_w.parent_removed = item_removed;
                    rc = prc_api_walk_push(ctx, &stack, &stack_size, &stack_cap, ri_w);
                    if (rc < 0)
                        goto cleanup;
                }
            }

            if (resolved_tess != NULL && (item_visible || opts.include_hidden))
            {
                prc_api_scene_instance inst;
                memset(&inst, 0, sizeof(inst));
                inst.kind = PRC_API_SCENE_ITEM_PART;
                inst.product = cur.product;
                inst.part = item;
                inst.tess = resolved_tess;
                inst.world_transform = item_world;
                inst.visible = item_visible;
                inst.is_removed = item_removed;
                inst.node_path = item->node_path;
                inst.parent_product_path = cur.product->node_path;
                prc_api_walk_compute_world_bbox(resolved_tess, &item_world,
                    inst.world_bbox_min, inst.world_bbox_max, &inst.has_bounds);
                prc_api_walk_accumulate_scene_bounds(&inst,
                    local_scene_min, local_scene_max, &local_has_bounds);

                rc = callback(ctx, data_in, &inst, user_data);
                if (rc != 0)
                    goto cleanup;

                if (opts.include_extra_wires && item->tess_line != NULL &&
                    item->tess_line->type == PRC_API_TESS_3D_Wire_Extra)
                {
                    prc_api_scene_instance wire_inst = inst;
                    wire_inst.kind = PRC_API_SCENE_ITEM_EXTRA_WIRE;
                    wire_inst.tess = item->tess_line;
                    rc = callback(ctx, data_in, &wire_inst, user_data);
                }
            }
        }
    }

cleanup:
    if (stack != NULL)
        prc_free(ctx, stack);
    if (exact_part_map != NULL)
        prc_free(ctx, (void *)exact_part_map);

    if (model_tree != NULL)
    {
        prc_api_release_data_internal(ctx, data_in,
            tesses, total_tess,
            tesses_line, total_line_tess,
            tesses_exact, exact_obj_count,
            model_tree, 0);
    }

    if (tesses != NULL)
    {
        for (k = 0; k < total_tess; k++)
        {
            if (tesses[k].tess_faces != NULL)
                prc_free(ctx, tesses[k].tess_faces);
        }
        prc_free(ctx, tesses);
    }

    if (tesses_line != NULL)
    {
        for (k = 0; k < total_line_tess; k++)
        {
            if (tesses_line[k].tess_faces != NULL)
                prc_free(ctx, tesses_line[k].tess_faces);
        }
        prc_free(ctx, tesses_line);
    }

    if (tesses_exact != NULL)
    {
        for (k = 0; k < exact_obj_count; k++)
        {
            if (tesses_exact[k].shells != NULL)
            {
                for (j = 0; j < tesses_exact[k].num_shells; j++)
                {
                    if (tesses_exact[k].shells[j].shell_faces != NULL)
                        prc_free(ctx, tesses_exact[k].shells[j].shell_faces);
                }
                prc_free(ctx, tesses_exact[k].shells);
            }
        }
        prc_free(ctx, tesses_exact);
    }

    if (scene_bbox_min != NULL)
    {
        scene_bbox_min[0] = local_scene_min[0];
        scene_bbox_min[1] = local_scene_min[1];
        scene_bbox_min[2] = local_scene_min[2];
    }
    if (scene_bbox_max != NULL)
    {
        scene_bbox_max[0] = local_scene_max[0];
        scene_bbox_max[1] = local_scene_max[1];
        scene_bbox_max[2] = local_scene_max[2];
    }
    if (has_scene_bounds != NULL)
        *has_scene_bounds = local_has_bounds;

    return rc;
}