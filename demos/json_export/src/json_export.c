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

/**
 * @file json_export.c
 * @brief nanoPRC demo: export a parsed PRC file's model tree and tessellated
 *        geometry to a single, well-formed JSON document.
 *
 * Overview
 * --------
 * This program loads a PRC file with the nanoPRC public API, walks the
 * resulting product/part model tree, and walks the tessellation table that
 * the library builds for that tree, emitting a JSON document with three top
 * level sections:
 *
 *   - "views": the PDF's named 3D views, each with its name, its
 *     camera-to-world matrix as stored (/C2W, twelve values: four columns of
 *     three) and its distance to the centre of orbit (/CO). Empty for a bare
 *     PRC file, which has no views.
 *   - "model_tree": the product/part hierarchy (names, transforms, and the
 *     index into "tessellations" that each part and each of its
 *     representation items draws, or null where it has none).
 *   - "tessellations": one entry per tessellation, including its faces,
 *     vertex buffers (position/normal/color/uv), and graphics primitives
 *     (the index lists that assemble vertices into triangles/fans/strips
 *     or, for wire data, lines/line-strips/line-loops). A textured face also
 *     carries a "texture" object describing the picture's dimensions,
 *     channel count and mapping transform -- its identity, not its pixels.
 *
 * The emphasis throughout is on bounded, predictable memory use and
 * streaming output, since production PRC files can contain millions of
 * triangles and thousands of sub-parts, and the resulting JSON document can
 * exceed a gigabyte:
 *
 *   - JSON is written incrementally via json_writer (see json_writer.h),
 *     which buffers and flushes to the output FILE stream rather than
 *     building the document in memory.
 *   - The product/part tree, which can be deep in pathological assemblies,
 *     is walked iteratively using an explicit, heap-allocated work stack
 *     instead of native call-stack recursion, so traversal depth is bounded
 *     only by available heap memory rather than by the platform stack size.
 *   - Per-tessellation vertex/index data is processed and written face by
 *     face and primitive by primitive; nanoPRC has already materialized
 *     each tessellation's vertex buffer by the time this program touches
 *     it (that allocation is owned by the library, as in the
 *     quick-start demo), but this program does not make any additional
 *     full-document copies of that data: each value is read once from the
 *     library's buffer and written once to the JSON stream.
 *
 * Usage
 * -----
 *     json_export <input.prc> <output.json>
 *
 * Exit status is 0 on success and non-zero on any failure, with a
 * descriptive message written to stderr.
 */

#include <prc_api.h>      /* nanoPRC main header */
#include <prc_context.h>  /* prc_context_s::source_file_version (Author Version) */

#include "json_writer.h"  /* local json handler */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

/* ----------------------------------------------------------------------
 * Small utilities
 * ------------------------------------------------------------------- */

/** Human-readable name for a tessellation type, for the "type" field. */
static const char *tess_type_name(prc_api_tess_type_t type)
{
    switch (type)
    {
    case PRC_API_TESS_3D:              return "3D";
    case PRC_API_TESS_3D_Compressed:   return "3D_Compressed";
    case PRC_API_TESS_3D_Wire:         return "3D_Wire";
    case PRC_API_TESS_3D_Wire_Extra:   return "3D_Wire_Extra";
    case PRC_API_TESS_MarkUp:          return "MarkUp";
    case PRC_API_TESS_UNKNOWN:
    default:                           return "Unknown";
    }
}

/** Human-readable name for a graphics primitive type. */
static const char *primitive_type_name(prc_api_graphic_type_t type)
{
    switch (type)
    {
    case PRC_API_TRIANGLES:  return "triangles";
    case PRC_API_FAN:        return "triangle_fan";
    case PRC_API_STRIP:      return "triangle_strip";
    case PRC_API_LINE:       return "lines";
    case PRC_API_LINE_STRIP: return "line_strip";
    case PRC_API_LINE_LOOP:  return "line_loop";
    default:                 return "unknown";
    }
}

/** Human-readable name for a model tree node type. */
static const char *node_type_name(prc_api_node_type_t type)
{
    switch (type)
    {
    case PRC_API_NODE_PRODUCT:           return "product";
    case PRC_API_NODE_PART:              return "part";
    case PRC_API_NODE_PRODUCT_WITH_PART: return "product_with_part";
    case PRC_API_NODE_MARKUP:            return "markup";
    case PRC_API_NODE_UNKNOWN:
    default:                             return "unknown";
    }
}

/** Human-readable name for an attribute value type. */
static const char *attribute_type_name(prc_api_attribute_type_t type)
{
    switch (type)
    {
    case PRC_API_INTEGER_ATTRIBUTE:            return "integer";
    case PRC_API_DOUBLE_ATTRIBUTE:             return "double";
    case PRC_API_VALUE_SECS_INTEGER_ATTRIBUTE: return "time32";
    case PRC_API_STRING_ATTRIBUTE:             return "string";
    case PRC_API_VALUE_TIME_ATTRIBUTE:         return "time64";
    default:                                   return "unknown";
    }
}

/** Format epoch seconds as UTC text. Returns 1 on success, 0 on failure. */
static int format_epoch_utc(uint64_t seconds_since_epoch, char *out, size_t out_size)
{
    time_t epoch_seconds = (time_t)seconds_since_epoch;
    struct tm utc_tm;

#if defined(_WIN32)
    if (gmtime_s(&utc_tm, &epoch_seconds) != 0)
        return 0;
#else
    if (gmtime_r(&epoch_seconds, &utc_tm) == NULL)
        return 0;
#endif

    return strftime(out, out_size, "%Y-%m-%d %H:%M:%S UTC", &utc_tm) > 0;
}

/** Write one attribute entry (entry title, type, and typed value). */
static void write_attribute_entry(json_writer *w, const prc_api_attribute_entry *entry)
{
    json_writer_begin_object(w);

    if (entry->entry_title != NULL)
        json_writer_kv_string(w, "entry_title", entry->entry_title);

    json_writer_kv_string(w, "type", attribute_type_name(entry->type));

    switch (entry->type)
    {
    case PRC_API_INTEGER_ATTRIBUTE:
        json_writer_kv_int32(w, "value", entry->value_integer);
        break;
    case PRC_API_DOUBLE_ATTRIBUTE:
        json_writer_kv_double(w, "value", entry->value_double);
        break;
    case PRC_API_VALUE_SECS_INTEGER_ATTRIBUTE:
    {
        char utc_text[64];
        json_writer_kv_uint32(w, "value", entry->value_secs_integer);
        if (format_epoch_utc((uint64_t)entry->value_secs_integer, utc_text, sizeof(utc_text)))
            json_writer_kv_string(w, "value_utc", utc_text);
        break;
    }
    case PRC_API_STRING_ATTRIBUTE:
        if (entry->value_string != NULL)
            json_writer_kv_string(w, "value", entry->value_string);
        else
        {
            json_writer_key(w, "value");
            json_writer_null(w);
        }
        break;
    case PRC_API_VALUE_TIME_ATTRIBUTE:
    {
        char utc_text[64];
        json_writer_kv_uint64(w, "value", entry->value_time);
        if (format_epoch_utc(entry->value_time, utc_text, sizeof(utc_text)))
            json_writer_kv_string(w, "value_utc", utc_text);
        break;
    }
    default:
        json_writer_key(w, "value");
        json_writer_null(w);
        break;
    }

    json_writer_end_object(w);
}

/** Write one base attribute (base title and its entries array). */
static void write_attribute_base(json_writer *w, const prc_api_attribute_base *base)
{
    size_t i;

    json_writer_begin_object(w);

    if (base->attribute_base_title != NULL)
        json_writer_kv_string(w, "attribute_base_title", base->attribute_base_title);

    json_writer_kv_size(w, "num_attributes", base->num_attributes);
    json_writer_begin_array_key(w, "attributes");
    for (i = 0; i < base->num_attributes; i++)
        write_attribute_entry(w, &base->attributes[i]);
    json_writer_end_array(w);

    json_writer_end_object(w);
}

/** Write full nested attributes container for a product or part node. */
static void write_attributes(json_writer *w, const prc_api_attributes *attributes)
{
    uint32_t i;

    json_writer_begin_object_key(w, "attributes");
    json_writer_kv_uint32(w, "num_base_attributes", attributes->num_base_attributes);

    json_writer_begin_array_key(w, "base_attributes");
    for (i = 0; i < attributes->num_base_attributes; i++)
        write_attribute_base(w, &attributes->base_attributes[i]);
    json_writer_end_array(w);

    json_writer_end_object(w);
}

/* ----------------------------------------------------------------------
 * Tessellation table
 *
 * Mirrors the approach used by the quick-start demo: precompute the total
 * tessellation count, allocate one prc_api_tess per entry, and let nanoPRC
 * populate each one (including its per-face vertex/primitive data). This
 * program additionally keeps the array (and per-tessellation totals) around
 * for the JSON emission pass below.
 * ------------------------------------------------------------------- */

typedef struct tess_table_s
{
    prc_api_tess *tesses;           /* Library-owned tessellation array     */
    uint32_t num_tess;              /* Total tessellation count             */
    uint32_t num_line_tess;         /* Count flagged as having line data    */
    prc_api_tess *tesses_exact;     /* One for each part tessellated from its exact geometry; this
                                       program allocates the shell and face arrays                  */
    uint32_t num_exact;             /* Count of tesses_exact                                       */
} tess_table;

/* --quality fast|medium|exact: how finely geometry that is stored only as exact geometry is tessellated.
   Without the option the library's default (FAST) stands. --exact-geom-only tessellates every part from its
   exact geometry and ignores stored tessellations; a part that has only a stored tessellation (no faces in its
   exact geometry) is therefore left out. */
static int g_have_quality = 0;
static prc_api_quality g_quality = PRC_API_QUALITY_FAST;
static int g_exact_geom_only = 0;

/* The exact geometry table, for write_tess_index: a part whose tessellation is one of these gets its index. */
static const prc_api_tess *g_exact_tess = NULL;
static uint32_t g_num_exact = 0;

static const char *quality_name(prc_api_quality q)
{
    return q == PRC_API_QUALITY_EXACT ? "exact" : (q == PRC_API_QUALITY_MEDIUM ? "medium" : "fast");
}

/**
 * @brief Build the tessellation table for the whole model tree.
 *
 * Allocates the tessellation array and asks the library to populate each
 * entry's faces, vertices and primitives, following the same sequence the
 * quick-start example uses. On any failure the partially built table is
 * released before returning so the caller does not need special-case
 * cleanup logic for a failed build.
 *
 * @return 0 on success, negative on failure (message already printed).
 */
static int tess_table_build(prc_context *ctx, prc_api_data data,
                             prc_api_product *model_tree, tess_table *table)
{
    uint32_t k;
    int code;
    uint8_t has_lines = 0;
    uint32_t num_extra_geom_tess; /* Not part of spec */

    memset(table, 0, sizeof(*table));

    code = prc_api_get_number_tessellations(ctx, data, model_tree,
                                             &table->num_tess,
                                             &table->num_line_tess,
                                             &num_extra_geom_tess,
                                             (uint8_t)g_exact_geom_only);
    if (code < 0)
    {
        fprintf(stderr, "error: prc_api_get_number_tessellations failed (%d)\n", code);
        return code;
    }

    if (table->num_tess == 0 && num_extra_geom_tess == 0)
    {
        /* Nothing to tessellate; not an error, just an empty table. */
        return 0;
    }

    if (table->num_tess > 0)
    {
        table->tesses = (prc_api_tess *)calloc(table->num_tess, sizeof(prc_api_tess));
        if (table->tesses == NULL)
        {
            fprintf(stderr, "error: out of memory allocating %u tessellation entries\n",
                    table->num_tess);
            return PRC_API_ERROR_MEMORY;
        }
    }

    for (k = 0; k < table->num_tess; k++)
    {
        prc_api_tess *tess = &table->tesses[k];
        uint32_t num_faces = prc_api_get_number_faces(ctx, data, k);

        tess->num_faces = num_faces;

        if (num_faces > 0)
        {
            tess->tess_faces = (prc_api_face *)calloc(num_faces, sizeof(prc_api_face));
            if (tess->tess_faces == NULL)
            {
                fprintf(stderr, "error: out of memory allocating %u faces for tessellation %u\n",
                        num_faces, k);
                return PRC_API_ERROR_MEMORY;
            }
        }

        code = prc_api_initialize_tessellation(ctx, data, model_tree, k, tess,
                                                NULL, &has_lines);
        if (code < 0)
        {
            fprintf(stderr, "error: prc_api_initialize_tessellation failed for index %u (%d)\n",
                    k, code);
            return code;
        }

        if (tess->type == PRC_API_TESS_UNKNOWN)
        {
            continue;
        }

        if (tess->type == PRC_API_TESS_3D_Wire || tess->type == PRC_API_TESS_MarkUp)
        {
            /* Wire / markup tessellations carry a single shared vertex
               buffer rather than per-face buffers. */
            code = prc_api_get_tessellation_vertices(ctx, data, k, 0, NULL, tess);
            if (code < 0)
            {
                fprintf(stderr, "error: prc_api_get_tessellation_vertices failed for index %u (%d)\n",
                        k, code);
                return code;
            }
        }
        else
        {
            uint32_t f;
            for (f = 0; f < tess->num_faces; f++)
            {
                code = prc_api_get_tessellation_vertices(ctx, data, k, f,
                                                          tess->tess_faces + f, tess);
                if (code < 0)
                {
                    fprintf(stderr,
                            "error: prc_api_get_tessellation_vertices failed for tess %u face %u (%d)\n",
                            k, f, code);
                    return code;
                }
            }
        }
    }

    /* The exact geometry: one object for each part that has some, with its shells and faces. The shell and
       face arrays are ours; the library fills them in and points each part at its object (prc_api_part.tess). */
    if (num_extra_geom_tess > 0)
    {
        uint32_t tess_count = 0;
        uint32_t j, i;

        table->num_exact = prc_api_get_number_exact_geom_objects(ctx, data);
        table->tesses_exact = (prc_api_tess *)calloc(table->num_exact ? table->num_exact : 1, sizeof(prc_api_tess));
        if (table->tesses_exact == NULL)
        {
            table->num_exact = 0;
            fprintf(stderr, "error: out of memory allocating the exact geometry tessellations\n");
            return PRC_API_ERROR_MEMORY;
        }
        for (k = 0; k < table->num_exact; k++)
        {
            uint32_t num_shells = prc_api_get_number_exact_geom_shells(ctx, data, k);

            table->tesses_exact[k].num_shells = num_shells;
            table->tesses_exact[k].shells = (prc_api_shell *)calloc(num_shells ? num_shells : 1, sizeof(prc_api_shell));
            if (table->tesses_exact[k].shells == NULL)
            {
                fprintf(stderr, "error: out of memory allocating exact geometry shells\n");
                return PRC_API_ERROR_MEMORY;
            }
            for (j = 0; j < num_shells; j++)
            {
                uint32_t num_faces = prc_api_get_number_exact_geom_faces(ctx, data, k, j);

                table->tesses_exact[k].shells[j].num_faces = num_faces;
                table->tesses_exact[k].shells[j].shell_faces = (prc_api_face *)calloc(num_faces ? num_faces : 1, sizeof(prc_api_face));
                if (table->tesses_exact[k].shells[j].shell_faces == NULL)
                {
                    fprintf(stderr, "error: out of memory allocating exact geometry faces\n");
                    return PRC_API_ERROR_MEMORY;
                }
            }
        }
        for (k = 0; k < table->num_exact; k++)
        {
            for (j = 0; j < (uint32_t)table->tesses_exact[k].num_shells; j++)
            {
                for (i = 0; i < (uint32_t)table->tesses_exact[k].shells[j].num_faces; i++)
                {
                    code = prc_api_get_exact_geometry_tessellation_vertices(ctx, data, model_tree, k, j, i,
                                                                            tess_count, table->tesses_exact);
                    if (code < 0)
                    {
                        fprintf(stderr, "error: prc_api_get_exact_geometry_tessellation_vertices failed (%d)\n", code);
                        return code;
                    }
                    tess_count++;
                }
            }
        }
        g_exact_tess = table->tesses_exact;
        g_num_exact = table->num_exact;
    }

    return 0;
}

/* ----------------------------------------------------------------------
 * JSON emission: tessellations
 * ------------------------------------------------------------------- */

/** Write one vertex as a compact JSON object. Always present: position.
 *  Normal/UV are included only when the source vertex flags them as set,
 *  to keep output size down for buffers that do not carry that data. */
static void write_vertex(json_writer *w, const prc_api_vertex *v)
{
    json_writer_begin_object(w);

    json_writer_begin_array_compact_key(w, "position");
    json_writer_float(w, v->position[0]);
    json_writer_float(w, v->position[1]);
    json_writer_float(w, v->position[2]);
    json_writer_end_array(w);

    if (v->normal_set)
    {
        json_writer_begin_array_compact_key(w, "normal");
        json_writer_float(w, v->normal[0]);
        json_writer_float(w, v->normal[1]);
        json_writer_float(w, v->normal[2]);
        json_writer_end_array(w);
    }

    if (v->uv_set)
    {
        json_writer_begin_array_compact_key(w, "uv");
        json_writer_float(w, v->uv[0]);
        json_writer_float(w, v->uv[1]);
        json_writer_end_array(w);
    }

    /* Color is always populated by the library (defaulted when unstyled),
       so it is always emitted for consistency of downstream consumers. */
    json_writer_begin_array_compact_key(w, "color");
    json_writer_float(w, v->color[0]);
    json_writer_float(w, v->color[1]);
    json_writer_float(w, v->color[2]);
    json_writer_float(w, v->color[3]);
    json_writer_end_array(w);

    if (v->tri_has_material)
    {
        json_writer_begin_array_compact_key(w, "diffuse");
        json_writer_float(w, v->diffuse[0]);
        json_writer_float(w, v->diffuse[1]);
        json_writer_float(w, v->diffuse[2]);
        json_writer_end_array(w);
    }

    json_writer_end_object(w);
}

/** Write an entire vertex buffer as a JSON array of vertex objects. */
static void write_vertex_buffer(json_writer *w, const prc_api_tess_vertex_buffer *buf)
{
    size_t i;

    json_writer_begin_array(w);
    for (i = 0; i < buf->num_vertices; i++)
    {
        write_vertex(w, &buf->vertices[i]);
    }
    json_writer_end_array(w);
}

/**
 * @brief Write all graphics primitives for one face of a tessellation.
 *
 * @return 0 on success, negative on failure.
 */
static int write_face_primitives(prc_context *ctx, prc_api_data data,
                                  const prc_api_tess *tess, uint32_t face_index,
                                  json_writer *w)
{
    size_t num_primitives = tess->tess_faces[face_index].num_graphic_primitives;
    size_t p;

    json_writer_begin_array(w);

    for (p = 0; p < num_primitives; p++)
    {
        prc_api_graphic_primitive primitive;
        int code = prc_api_get_graphics_primitive(ctx, data, tess, face_index, p, &primitive);
        size_t idx;

        if (code < 0)
        {
            fprintf(stderr,
                    "error: prc_api_get_graphics_primitive failed (face %u, primitive %zu, code %d)\n",
                    face_index, p, code);
            return code;
        }

        json_writer_begin_object(w);
        json_writer_kv_string(w, "type", primitive_type_name(primitive.type));
        json_writer_kv_size(w, "num_indices", primitive.num_indices);

        json_writer_begin_array_compact_key(w, "indices");
        for (idx = 0; idx < primitive.num_indices; idx++)
        {
            json_writer_uint32(w, primitive.indices[idx]);
        }
        json_writer_end_array(w);

        json_writer_end_object(w);
    }

    json_writer_end_array(w);
    return 0;
}

/** Write material color/scalar fields shared by face and tessellation
 *  materials. */
static void write_material(json_writer *w, const prc_api_material *m)
{
    json_writer_begin_object(w);

    json_writer_begin_array_compact_key(w, "diffuse");
    json_writer_float(w, m->diffuse[0]);
    json_writer_float(w, m->diffuse[1]);
    json_writer_float(w, m->diffuse[2]);
    json_writer_end_array(w);

    json_writer_begin_array_compact_key(w, "ambient");
    json_writer_float(w, m->ambient[0]);
    json_writer_float(w, m->ambient[1]);
    json_writer_float(w, m->ambient[2]);
    json_writer_end_array(w);

    json_writer_begin_array_compact_key(w, "specular");
    json_writer_float(w, m->specular[0]);
    json_writer_float(w, m->specular[1]);
    json_writer_float(w, m->specular[2]);
    json_writer_end_array(w);

    json_writer_begin_array_compact_key(w, "emissive");
    json_writer_float(w, m->emissive[0]);
    json_writer_float(w, m->emissive[1]);
    json_writer_float(w, m->emissive[2]);
    json_writer_end_array(w);

    json_writer_kv_float(w, "shininess", m->shininess);
    json_writer_kv_float(w, "diffuse_alpha", m->diffuse_alpha);
    json_writer_kv_float(w, "specular_alpha", m->specular_alpha);
    json_writer_kv_float(w, "ambient_alpha", m->ambient_alpha);
    json_writer_kv_float(w, "emissive_alpha", m->emissive_alpha);

    json_writer_end_object(w);
}

/** Write a face's texture identity: enough to tell two textures apart and to
 *  reproduce the mapping, without the pixels. The image itself is deliberately
 *  not emitted -- a single 256x256 RGB texture base64'd would outweigh the
 *  geometry it belongs to, and obj_export already writes texture files.
 *
 *  width/height/num_channels are reported exactly as the library supplies
 *  them, which for a PNG or JPEG picture means they may legitimately be 0: the
 *  format carries its own dimensions in its header and the PRC fields are
 *  declared unused for those types. A consumer that needs real dimensions for
 *  a compressed picture has to read them out of the image data. */
static void write_texture(prc_context *ctx, json_writer *w, const prc_api_texture *t,
                          int with_layers)
{
    static const char *kinds[] = { "diffuse", "opacity", "spherical_reflection", "other" };
    uint32_t k;

    json_writer_begin_object(w);

    json_writer_kv_string(w, "kind", t->kind < 4 ? kinds[t->kind] : "other");
    json_writer_kv_uint32(w, "mapping_attributes", t->mapping_attributes);
    json_writer_kv_double(w, "intensity", t->intensity);
    json_writer_kv_uint32(w, "components", t->components);

    json_writer_kv_uint32(w, "width", t->width);
    json_writer_kv_uint32(w, "height", t->height);
    json_writer_kv_uint32(w, "num_channels", t->num_channels);
    json_writer_kv_bool(w, "data_present", t->data != NULL);
    json_writer_kv_uint32(w, "wrap_u", t->wrap_u);
    json_writer_kv_uint32(w, "wrap_v", t->wrap_v);
    json_writer_kv_bool(w, "has_transform", t->has_transform);

    if (t->has_transform)
    {
        int i;

        json_writer_begin_array_compact_key(w, "transform");
        for (i = 0; i < 9; i++)
        {
            json_writer_double(w, t->transform[i]);
        }
        json_writer_end_array(w);
    }

    /* The layers that follow the face's texture, in the order a renderer
       applies them. */
    if (with_layers && t->num_layers > 0)
    {
        json_writer_begin_array_key(w, "layers");
        for (k = 0; k < t->num_layers; k++)
        {
            prc_api_texture layer;

            if (prc_api_get_texture_layer(ctx, t, k, &layer) == 0)
            {
                write_texture(ctx, w, &layer, 0);
            }
        }
        json_writer_end_array(w);
    }

    json_writer_end_object(w);
}

/**
 * @brief Write one face: metadata, optional material, optional standalone
 *        vertex buffer (PRC_API_TESS_3D case), and its graphics primitives.
 *
 * @return 0 on success, negative on failure.
 */
static int write_face(prc_context *ctx, prc_api_data data, const prc_api_tess *tess,
                       uint32_t face_index, json_writer *w)
{
    const prc_api_face *face = &tess->tess_faces[face_index];
    int code;

    json_writer_begin_object(w);

    json_writer_kv_uint32(w, "face_index", face_index);
    json_writer_kv_bool(w, "disabled", face->disable_face);
    json_writer_kv_bool(w, "has_transparency", face->has_transparency);
    json_writer_kv_bool(w, "is_texture", face->is_texture);

    if (face->is_texture)
    {
        json_writer_key(w, "texture");
        write_texture(ctx, w, &face->texture, 1);
    }

    if (face->is_material)
    {
        json_writer_key(w, "material");
        write_material(w, &face->material);
    }

    /* Where the face's colour comes from. The style the library resolved for the face (its own style, or
       the one an entity reference or a node above gives it) is already in the vertex colours and the
       material; these fields say how to read them. */
    json_writer_kv_bool(w, "has_vertex_colors", face->has_vertex_colors);
    json_writer_kv_bool(w, "vertices_have_style", face->vertices_have_style);
    json_writer_kv_bool(w, "face_has_single_style", face->face_has_single_style);
    if (face->face_has_single_style)
    {
        json_writer_kv_uint32(w, "single_style_index", face->single_style_index);
    }

    /* A plain face (no material, no texture) whose file stores no colour for its vertices: every vertex
       colour is the colour of the face's style (white if it has none), so report it once for the face.
       With a material the colour is in "material", and the vertex colours are white. */
    if (tess->type == PRC_API_TESS_3D && !face->is_material && !face->is_texture && !face->has_vertex_colors &&
        face->face_vertices.num_vertices > 0)
    {
        const prc_api_vertex *v0 = &face->face_vertices.vertices[0];

        json_writer_begin_array_compact_key(w, "face_color");
        json_writer_float(w, v0->color[0]);
        json_writer_float(w, v0->color[1]);
        json_writer_float(w, v0->color[2]);
        json_writer_float(w, v0->color[3]);
        json_writer_end_array(w);
    }

    /* For the non-compressed 3D case, each face owns an independent vertex
       buffer; for the compressed and wire/markup cases, vertices live on
       the tessellation itself and are emitted once at the tessellation
       level instead (see write_tessellation below), so we do not repeat
       them here to avoid doubling the size of the JSON output. */
    if (tess->type == PRC_API_TESS_3D)
    {
        json_writer_key(w, "vertices");
        write_vertex_buffer(w, &face->face_vertices);
    }

    /* A compressed tessellation's faces do not partition its triangles:
       prc_api_get_graphics_primitive returns the whole mesh for every
       face_index, which only selects the face's style. Its primitives are
       written once at tessellation level (see write_tessellation below);
       writing them here as well repeated the whole mesh once per face, and
       made the JSON of some files tens of gigabytes. */
    if (tess->type != PRC_API_TESS_3D_Compressed)
    {
        json_writer_key(w, "primitives");
        code = write_face_primitives(ctx, data, tess, face_index, w);
        if (code < 0)
        {
            return code;
        }
    }

    json_writer_end_object(w);
    return 0;
}

/**
 * @brief Write one full tessellation entry, including its faces.
 *
 * @return 0 on success, negative on failure.
 */
static int write_tessellation(prc_context *ctx, prc_api_data data,
                               const prc_api_tess *tess, uint32_t tess_index,
                               json_writer *w)
{
    uint32_t f;
    int code;

    json_writer_begin_object(w);

    json_writer_kv_uint32(w, "tess_index", tess_index);
    json_writer_kv_string(w, "type", tess_type_name(tess->type));
    json_writer_kv_size(w, "num_faces", tess->num_faces);
    json_writer_kv_bool(w, "has_transparency", tess->has_transparency);

    if (tess->name != NULL)
    {
        json_writer_kv_string(w, "name", tess->name);
    }

    json_writer_begin_array_compact_key(w, "bounding_box_min");
    json_writer_double(w, tess->bounding_box_min[0]);
    json_writer_double(w, tess->bounding_box_min[1]);
    json_writer_double(w, tess->bounding_box_min[2]);
    json_writer_end_array(w);

    json_writer_begin_array_compact_key(w, "bounding_box_max");
    json_writer_double(w, tess->bounding_box_max[0]);
    json_writer_double(w, tess->bounding_box_max[1]);
    json_writer_double(w, tess->bounding_box_max[2]);
    json_writer_end_array(w);

    if (tess->is_material)
    {
        json_writer_key(w, "material");
        write_material(w, &tess->tess_material);
    }

    /* Tessellation-level shared vertex buffer: populated for the
       compressed 3D case (where triangles index into one shared buffer
       across all faces) and for wire/markup tessellations (which have no
       per-face buffers at all). Emitted once here rather than per-face. */
    if (tess->type == PRC_API_TESS_3D_Compressed ||
        tess->type == PRC_API_TESS_3D_Wire ||
        tess->type == PRC_API_TESS_3D_Wire_Extra ||
        tess->type == PRC_API_TESS_MarkUp)
    {
        json_writer_key(w, "vertices");
        write_vertex_buffer(w, &tess->tess_vertices);
    }

    /* The compressed mesh's primitives, once; the same for every face. */
    if (tess->type == PRC_API_TESS_3D_Compressed && tess->num_faces > 0)
    {
        json_writer_key(w, "primitives");
        code = write_face_primitives(ctx, data, tess, 0, w);
        if (code < 0)
        {
            return code;
        }
    }

    if (tess->type == PRC_API_TESS_UNKNOWN)
    {
        /* Nothing further was populated by the library for this entry. */
        json_writer_begin_array_key(w, "faces");
        json_writer_end_array(w);
        json_writer_end_object(w);
        return 0;
    }

    json_writer_begin_array_key(w, "faces");
    for (f = 0; f < tess->num_faces; f++)
    {
        code = write_face(ctx, data, tess, f, w);
        if (code < 0)
        {
            return code;
        }
    }
    json_writer_end_array(w);

    json_writer_end_object(w);
    return 0;
}

/**
 * @brief Write the full "tessellations" array.
 *
 * @return 0 on success, negative on failure.
 */
static int write_tessellations(prc_context *ctx, prc_api_data data,
                                const tess_table *table, json_writer *w)
{
    uint32_t i;

    json_writer_begin_array_key(w, "tessellations");
    for (i = 0; i < table->num_tess; i++)
    {
        int code = write_tessellation(ctx, data, &table->tesses[i], i, w);
        if (code < 0)
        {
            return code;
        }
    }
    json_writer_end_array(w);
    return 0;
}

/**
 * @brief Write the "exact_geometry" array: for each part that nanoPRC tessellated from its exact geometry, its shells
 *        and their faces, each with its vertices, primitives and material. A part in "model_tree" names its object
 *        by "exact_geometry_index". The faces are numbered in a shell, and across the shells for the primitives
 *        (see prc_api_get_graphics_primitive).
 *
 * @return 0 on success, negative on failure.
 */
static int write_exact_geometry(prc_context *ctx, prc_api_data data, const tess_table *table, json_writer *w)
{
    uint32_t k, s, f;
    int code;

    json_writer_begin_array_key(w, "exact_geometry");
    for (k = 0; k < table->num_exact; k++)
    {
        const prc_api_tess *tess = &table->tesses_exact[k];
        uint32_t flat = 0;

        json_writer_begin_object(w);
        json_writer_kv_uint32(w, "exact_geometry_index", k);
        json_writer_kv_size(w, "num_shells", tess->num_shells);
        json_writer_begin_array_key(w, "shells");
        for (s = 0; s < (uint32_t)tess->num_shells; s++)
        {
            const prc_api_shell *shell = &tess->shells[s];

            json_writer_begin_object(w);
            json_writer_kv_size(w, "num_faces", shell->num_faces);
            json_writer_begin_array_key(w, "faces");
            for (f = 0; f < (uint32_t)shell->num_faces; f++, flat++)
            {
                const prc_api_face *face = &shell->shell_faces[f];
                prc_api_vertex *vertices = NULL;
                uint32_t num_vertices = 0;
                size_t p, i;

                json_writer_begin_object(w);
                json_writer_kv_uint32(w, "face_index", f);
                json_writer_kv_bool(w, "is_wire", face->is_exact_geom_wire);
                json_writer_kv_bool(w, "is_material", face->is_material);
                if (face->is_material)
                {
                    prc_api_material material;

                    memset(&material, 0, sizeof(material));
                    prc_api_get_face_material(ctx, tess, &material, flat);
                    json_writer_key(w, "material");
                    write_material(w, &material);
                }
                if (prc_api_get_face_vertices(ctx, tess, flat, &num_vertices, &vertices) == 0 && vertices != NULL)
                {
                    json_writer_begin_array_key(w, "vertices");
                    for (i = 0; i < num_vertices; i++)
                    {
                        write_vertex(w, &vertices[i]);
                    }
                    json_writer_end_array(w);
                }
                json_writer_begin_array_key(w, "primitives");
                for (p = 0; p < face->num_graphic_primitives; p++)
                {
                    prc_api_graphic_primitive primitive;

                    code = prc_api_get_graphics_primitive(ctx, data, tess, flat, p, &primitive);
                    if (code < 0)
                    {
                        fprintf(stderr, "error: prc_api_get_graphics_primitive failed (exact geometry %u, shell %u, face %u, code %d)\n",
                                k, s, f, code);
                        return code;
                    }
                    json_writer_begin_object(w);
                    json_writer_kv_string(w, "type", primitive_type_name(primitive.type));
                    json_writer_kv_size(w, "num_indices", primitive.num_indices);
                    json_writer_begin_array_compact_key(w, "indices");
                    for (i = 0; i < primitive.num_indices; i++)
                    {
                        json_writer_uint32(w, primitive.indices[i]);
                    }
                    json_writer_end_array(w);
                    json_writer_end_object(w);
                }
                json_writer_end_array(w);
                json_writer_end_object(w);
            }
            json_writer_end_array(w);
            json_writer_end_object(w);
        }
        json_writer_end_array(w);
        json_writer_end_object(w);
    }
    json_writer_end_array(w);
    return 0;
}

/* ----------------------------------------------------------------------
 * JSON emission: model tree
 *
 * The model tree is walked iteratively with an explicit, heap-allocated
 * stack of (node, child-cursor) frames rather than native recursion. This
 * keeps maximum traversal depth bounded only by available heap memory
 * (vs. the call stack), which matters for assemblies with deep nesting,
 * and avoids the risk of stack overflow on pathological or adversarial
 * input files.
 * ------------------------------------------------------------------- */

/** One frame of the iterative tree walk: the node currently being visited
 *  and the index of the next child to descend into. */
typedef struct tree_frame_s
{
    prc_api_product *node;
    size_t next_child;
} tree_frame;

/** Growable stack of tree_frame entries. */
typedef struct tree_stack_s
{
    tree_frame *frames;
    size_t count;
    size_t capacity;
} tree_stack;

static int tree_stack_init(tree_stack *s, size_t initial_capacity)
{
    s->count = 0;
    s->capacity = (initial_capacity > 0) ? initial_capacity : 64;
    s->frames = (tree_frame *)malloc(s->capacity * sizeof(tree_frame));
    return (s->frames != NULL) ? 0 : -1;
}

static void tree_stack_destroy(tree_stack *s)
{
    free(s->frames);
    s->frames = NULL;
    s->count = 0;
    s->capacity = 0;
}

/** Push a new frame, growing the backing array geometrically if needed. */
static int tree_stack_push(tree_stack *s, prc_api_product *node)
{
    if (s->count == s->capacity)
    {
        size_t new_capacity = s->capacity * 2;
        tree_frame *new_frames = (tree_frame *)realloc(s->frames, new_capacity * sizeof(tree_frame));
        if (new_frames == NULL)
        {
            return -1;
        }
        s->frames = new_frames;
        s->capacity = new_capacity;
    }

    s->frames[s->count].node = node;
    s->frames[s->count].next_child = 0;
    s->count++;
    return 0;
}

static void tree_stack_pop(tree_stack *s)
{
    if (s->count > 0)
    {
        s->count--;
    }
}

static tree_frame *tree_stack_top(tree_stack *s)
{
    return (s->count > 0) ? &s->frames[s->count - 1] : NULL;
}

/** Write the transform field for a node that has one set. */
static void write_transform(json_writer *w, const prc_api_transform *t)
{
    int i;

    json_writer_begin_object(w);
    json_writer_kv_bool(w, "is_identity", t->is_identity);

    json_writer_begin_array_compact_key(w, "matrix");
    for (i = 0; i < 16; i++)
    {
        json_writer_double(w, t->matrix[i]);
    }
    json_writer_end_array(w);

    json_writer_end_object(w);
}

/** Write the part-specific fields of a node (tessellation linkage, in
 *  particular, which is how a JSON consumer connects model_tree entries
 *  back to entries in the top-level "tessellations" array). */
/** "tess_index": the index of this part's (or item's) own tessellation in
 *  the top-level "tessellations" array, or null if it has none. That array
 *  uses the API's numbering, so this is part_detail_index, not
 *  biased_tess_index - 1 (see prc_api.h). */
static void write_tess_index(json_writer *w, const prc_api_part *part)
{
    if (part->biased_tess_index > 0)
    {
        json_writer_kv_uint32(w, "tess_index", part->part_detail_index);
    }
    else
    {
        json_writer_key(w, "tess_index");
        json_writer_null(w);
    }
    /* A part tessellated from its exact geometry: its object in the top-level "exact_geometry" array */
    if (part->tess != NULL && g_exact_tess != NULL && part->tess >= g_exact_tess && part->tess < g_exact_tess + g_num_exact)
    {
        json_writer_kv_uint32(w, "exact_geometry_index", (uint32_t)(part->tess - g_exact_tess));
    }
}

/** One representation item. Items nested inside it are counted, not
 *  written: their depth comes from the file, and nothing here recurses on
 *  file-controlled depth (see the header comment). */
static void write_rep_item(json_writer *w, const prc_api_part *item)
{
    json_writer_begin_object(w);
    if (item->name != NULL)
    {
        json_writer_kv_string(w, "name", item->name);
    }
    write_tess_index(w, item);
    if (item->num_rep_items > 0)
    {
        json_writer_kv_size(w, "num_rep_items", item->num_rep_items);
    }
    json_writer_end_object(w);
}

static void write_part_info(json_writer *w, const prc_api_part *part)
{
    size_t k;

    json_writer_begin_object_key(w, "part");

    if (part->name != NULL)
    {
        json_writer_kv_string(w, "name", part->name);
    }

    write_tess_index(w, part);
    json_writer_kv_size(w, "num_rep_items", part->num_rep_items);
    if (part->num_rep_items > 0)
    {
        json_writer_begin_array_key(w, "rep_items");
        for (k = 0; k < part->num_rep_items; k++)
        {
            write_rep_item(w, &part->rep_items[k]);
        }
        json_writer_end_array(w);
    }
    json_writer_kv_bool(w, "has_inherited_style", part->has_inherited_style);

    if (part->attributes.num_base_attributes > 0)
    {
        write_attributes(w, &part->attributes);
    }

    json_writer_end_object(w);
}

/**
 * @brief Write the JSON object header for one model tree node: everything
 *        except its "children" array, which the iterative walk fills in
 *        as it descends (open object now, append children as visited,
 *        close object when fully processed).
 */
static void write_node_open(json_writer *w, const prc_api_product *node)
{
    json_writer_begin_object(w);

    json_writer_kv_string(w, "type", node_type_name(node->type));
    json_writer_kv_bool(w, "is_model", node->is_model);

    if (node->name != NULL)
    {
        json_writer_kv_string(w, "name", node->name);
    }

    if (node->file_index >= 0)
    {
        json_writer_kv_int32(w, "file_index", node->file_index);
    }

    if (node->location_set)
    {
        json_writer_key(w, "transform");
        write_transform(w, &node->location);
    }

    if (node->part != NULL)
    {
        write_part_info(w, node->part);
    }

    if (node->num_markups > 0)
    {
        json_writer_kv_uint32(w, "num_markups", node->num_markups);
    }

    if (node->attributes.num_base_attributes > 0)
    {
        write_attributes(w, &node->attributes);
    }
}

/**
 * @brief Iteratively walk the model tree rooted at `root`, writing each
 *        node (and its nested "children" array) to the JSON stream in
 *        pre-order. Uses an explicit heap stack instead of recursion.
 *
 * @return 0 on success, negative on failure (out of memory growing the
 *         traversal stack; all writer-level errors are sticky on the
 *         writer itself and checked by the caller after this returns).
 */
static int write_model_tree(prc_api_product *root, json_writer *w)
{
    tree_stack stack;
    int rc;

    if (root == NULL)
    {
        json_writer_null(w);
        return 0;
    }

    if (tree_stack_init(&stack, 128) != 0)
    {
        fprintf(stderr, "error: out of memory initializing tree traversal stack\n");
        return -1;
    }

    rc = tree_stack_push(&stack, root);
    if (rc != 0)
    {
        fprintf(stderr, "error: out of memory pushing root tree frame\n");
        tree_stack_destroy(&stack);
        return -1;
    }

    write_node_open(w, root);
    json_writer_begin_array_key(w, "children");

    /* Iterative pre-order walk. Each frame tracks which child to descend
       into next; when a frame has exhausted its children we close that
       node's "children" array and object, pop the frame, and resume the
       parent (which itself opened a "children" array before descending
       into us, so the resumed parent simply continues iterating its own
       child list -- no recursion required at any point). */
    while (stack.count > 0)
    {
        tree_frame *frame = tree_stack_top(&stack);
        prc_api_product *node = frame->node;

        if (frame->next_child < node->num_children)
        {
            prc_api_product *child = &node->children[frame->next_child];
            frame->next_child++;

            write_node_open(w, child);
            json_writer_begin_array_key(w, "children");

            rc = tree_stack_push(&stack, child);
            if (rc != 0)
            {
                fprintf(stderr, "error: out of memory growing tree traversal stack\n");
                tree_stack_destroy(&stack);
                return -1;
            }
        }
        else
        {
            /* This node's children are exhausted: close its children
               array and its own object, then pop back to the parent. */
            json_writer_end_array(w);
            json_writer_end_object(w);
            tree_stack_pop(&stack);
        }

        if (json_writer_has_error(w))
        {
            /* Writer hit an unrecoverable I/O error; stop walking, the
               caller will report it. */
            tree_stack_destroy(&stack);
            return -1;
        }
    }

    tree_stack_destroy(&stack);
    return 0;
}

/* ----------------------------------------------------------------------
 * Cleanup helper
 *
 * Frees the tessellation table this program allocated itself: each
 * tessellation's face array and the tessellation array. The library frees
 * the buffers it filled in (vertices, primitives, textures and so on) in
 * prc_api_release_data, but not these, which it did not allocate; and it
 * reads them while doing so. So this runs after prc_api_release_data.
 * ------------------------------------------------------------------- */

static void tess_table_release_faces(tess_table *table)
{
    uint32_t i;

    if (table->tesses_exact != NULL)
    {
        for (i = 0; i < table->num_exact; i++)
        {
            uint32_t j;

            if (table->tesses_exact[i].shells != NULL)
            {
                for (j = 0; j < (uint32_t)table->tesses_exact[i].num_shells; j++)
                {
                    free(table->tesses_exact[i].shells[j].shell_faces);
                }
                free(table->tesses_exact[i].shells);
            }
        }
        free(table->tesses_exact);
        table->tesses_exact = NULL;
        table->num_exact = 0;
        g_exact_tess = NULL;
        g_num_exact = 0;
    }

    if (table->tesses == NULL)
    {
        return;
    }

    for (i = 0; i < table->num_tess; i++)
    {
        free(table->tesses[i].tess_faces);
        table->tesses[i].tess_faces = NULL;
    }
    free(table->tesses);
    table->tesses = NULL;
    table->num_tess = 0;
}

/* ----------------------------------------------------------------------
 * main
 * ------------------------------------------------------------------- */

int main(int argc, char *argv[])
{
    const char *input_path;
    const char *output_path;
    prc_context *ctx = NULL;
    prc_api_data data = NULL;
    prc_api_product *model_tree = NULL;
    tess_table table;
    uint32_t num_parts = 0, num_products = 0, num_markups = 0;
    /* The tessellation count for the closing message, kept because releasing
       the table sets table.num_tess to 0 */
    uint32_t num_tess_written = 0;
    FILE *out = NULL;
    json_writer writer;
    int writer_initialized = 0;
    int code;
    int exit_code = 0;

    memset(&table, 0, sizeof(table));

    input_path = NULL;
    output_path = NULL;
    {
        int arg;
        int too_many = 0;

        for (arg = 1; arg < argc; arg++)
        {
            if (strcmp(argv[arg], "--exact-geom-only") == 0)
            {
                g_exact_geom_only = 1;
            }
            else if (strcmp(argv[arg], "--quality") == 0)
            {
                if (arg + 1 >= argc || prc_api_quality_from_string(argv[arg + 1], &g_quality) != 0)
                {
                    fprintf(stderr, "error: --quality takes fast, medium or exact\n");
                    return 1;
                }
                g_have_quality = 1;
                arg++;
            }
            else if (input_path == NULL)
            {
                input_path = argv[arg];
            }
            else if (output_path == NULL)
            {
                output_path = argv[arg];
            }
            else
            {
                too_many = 1;
                break;
            }
        }
        if (too_many || input_path == NULL || output_path == NULL)
        {
            fprintf(stderr, "Usage: json_export [--quality fast|medium|exact] [--exact-geom-only] <input.prc> <output.json>\n"
                            "  --quality LEVEL    how finely geometry stored only as exact geometry is tessellated;\n"
                            "                     fast (the default), medium or exact\n"
                            "  --exact-geom-only  tessellate every part from its exact geometry, ignoring stored tessellations\n"
                            "                     (a part that has only a stored tessellation is left out)\n");
            return 1;
        }
    }

    /* ---- Open input and parse ----------------------------------------- */

    ctx = prc_api_new_context(NULL);
    if (ctx == NULL)
    {
        fprintf(stderr, "error: prc_api_new_context failed\n");
        return 1;
    }

    data = prc_api_open_contents(ctx, input_path);
    if (data == NULL)
    {
        fprintf(stderr, "error: failed to open and parse '%s'\n", input_path);
        prc_api_print_error_stack(ctx);
        prc_api_release_context(ctx);
        return 1;
    }
    prc_api_print_error_stack(ctx);

    if (g_have_quality && prc_api_set_exact_geom_quality(ctx, g_quality) < 0)
    {
        fprintf(stderr, "error: could not set the exact geometry quality\n");
        prc_api_print_error_stack(ctx);
        prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
        prc_api_release_context(ctx);
        return 1;
    }

    /* ---- Build the model tree ------------------------------------------ */

    code = prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups);
    if (code < 0)
    {
        fprintf(stderr, "error: prc_api_prep_model_tree failed (%d)\n", code);
        exit_code = 1;
        goto cleanup;
    }

    code = prc_api_create_model_tree(ctx, data, &model_tree, num_parts, num_products, num_markups);
    if (code < 0)
    {
        fprintf(stderr, "error: prc_api_create_model_tree failed (%d)\n", code);
        exit_code = 1;
        goto cleanup;
    }

    /* ---- Build the tessellation table ----------------------------------- */

    code = tess_table_build(ctx, data, model_tree, &table);
    if (code < 0)
    {
        exit_code = 1;
        goto cleanup;
    }

    /* ---- Open output and start streaming JSON ---------------------------- */

    out = fopen(output_path, "wb");
    if (out == NULL)
    {
        fprintf(stderr, "error: could not open output file '%s' for writing\n", output_path);
        exit_code = 1;
        goto cleanup;
    }

    /* A larger-than-default staging buffer reduces fwrite() call overhead
       for the very large outputs this tool is designed to produce.
       Pretty-printing is enabled (final argument = 1): scalar arrays of
       vertex data are written compactly on one line via the compact-array
       emitters; surrounding structure (objects, faces, products) is
       indented normally for human legibility. */
    if (json_writer_init(&writer, out, 4u << 20 /* 4 MiB */, 1 /* pretty */) != 0)
    {
        fprintf(stderr, "error: out of memory initializing JSON writer\n");
        exit_code = 1;
        goto cleanup;
    }
    writer_initialized = 1;

    json_writer_begin_object(&writer);
	json_writer_kv_string(&writer, "_comment",
        "Generated by nanoPRC - AGPLv3 PRC parsing library (c) CascadiaVoxel LLC.");
    json_writer_kv_string(&writer, "source_file", input_path);
    json_writer_kv_uint32(&writer, "author_version", ctx->source_file_version);
    json_writer_kv_uint32(&writer, "num_parts", num_parts);
    json_writer_kv_uint32(&writer, "num_products", num_products);
    json_writer_kv_uint32(&writer, "num_markups", num_markups);
    json_writer_kv_uint32(&writer, "num_tessellations", table.num_tess);
    json_writer_kv_uint32(&writer, "num_line_tessellations", table.num_line_tess);
    json_writer_kv_uint32(&writer, "num_exact_geometry_objects", table.num_exact);
    json_writer_kv_string(&writer, "exact_geom_quality", quality_name(g_have_quality ? g_quality : prc_api_get_exact_geom_quality(ctx)));

    /* The PDF's named views, as the library returns them. */
    {
        uint32_t num_views = prc_api_get_number_of_view(ctx, data);
        uint32_t v;
        int i;

        json_writer_begin_array_key(&writer, "views");
        for (v = 0; v < num_views; v++)
        {
            char *view_name = NULL;
            double *c2w = NULL;
            double center_orbit_z = 0.0;
            prc_api_view view;

            if (prc_api_get_view(ctx, data, v, &view) != 0)
                continue;
            json_writer_begin_object(&writer);
            json_writer_kv_string(&writer, "name", view.external_name != NULL ? view.external_name : "");
            if (view.camera_to_world_matrix != NULL)
            {
                json_writer_begin_array_compact_key(&writer, "c2w");
                for (i = 0; i < 12; i++)
                    json_writer_double(&writer, view.camera_to_world_matrix[i]);
                json_writer_end_array(&writer);
            }
            json_writer_kv_double(&writer, "center_orbit_z", view.center_orbit_z);
            json_writer_end_object(&writer);
        }
        json_writer_end_array(&writer);
    }

    json_writer_key(&writer, "model_tree");
    if (write_model_tree(model_tree, &writer) < 0)
    {
        fprintf(stderr, "error: failed while writing model tree\n");
        exit_code = 1;
        goto cleanup;
    }

    if (write_tessellations(ctx, data, &table, &writer) < 0)
    {
        fprintf(stderr, "error: failed while writing tessellation data\n");
        exit_code = 1;
        goto cleanup;
    }

    if (write_exact_geometry(ctx, data, &table, &writer) < 0)
    {
        fprintf(stderr, "error: failed while writing exact geometry data\n");
        exit_code = 1;
        goto cleanup;
    }

    json_writer_end_object(&writer);

    if (json_writer_has_error(&writer))
    {
        fprintf(stderr, "error: write failure while streaming JSON output\n");
        exit_code = 1;
        goto cleanup;
    }

cleanup:

    /* The library's own account of a failure is on the context's error stack */
    if (exit_code != 0 && ctx != NULL)
    {
        prc_api_print_error_stack(ctx);
    }

    /* ---- Finalize and release everything, in all cases ------------------ */

    if (writer_initialized)
    {
        if (json_writer_destroy(&writer) != 0 && exit_code == 0)
        {
            fprintf(stderr, "error: failed to flush JSON output to '%s'\n", output_path);
            exit_code = 1;
        }
    }

    if (out != NULL)
    {
        if (fclose(out) != 0 && exit_code == 0)
        {
            fprintf(stderr, "error: failed to close output file '%s'\n", output_path);
            exit_code = 1;
        }
    }

    num_tess_written = table.num_tess;

    if (ctx != NULL)
    {
        /* prc_api_release_data tolerates NULL/zero for any of the
           optional arrays it is not responsible for in this program (we
           never separately allocate a line-tessellation array, so those
           arguments are NULL/0 here), matching the pattern from the
           quick-start example. */
        if (data != NULL)
        {
            prc_api_release_data(ctx, data, table.tesses, table.num_tess,
                                  NULL, 0, table.tesses_exact, table.num_exact, model_tree);
        }

        code = prc_api_release_context(ctx);
        if (code == PRC_API_MEMORY_LEAK_DETECTED)
        {
            fprintf(stderr, "warning: memory leak detected during context release\n");
        }
    }

    /* After prc_api_release_data, which reads the arrays it frees from. */
    tess_table_release_faces(&table);

    if (exit_code == 0)
    {
        fprintf(stderr, "json_export: wrote '%s' (%u tessellations, %u parts, %u products)\n",
                output_path, num_tess_written, num_parts, num_products);
    }

    return exit_code;
}
