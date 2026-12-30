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

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "prc_parse_tess.h"
#include "prc_parse_common.h"
#include "debug.h"
#include "prc_decode_compressed_tess.h"
#include "prc_decode_markup_tess.h"
#include "prc_diag_env.h"

#define MATLAB_DEBUG 0

/* The most faces one compressed tessellation may have.

   A compressed tessellation does not store its number of faces. The reader
   takes it as the largest face index in triangle_face_array, plus one, and
   sizes several per-face arrays from it. When the file's has_faces is FALSE
   the per-face flags are stored once, so nothing else in the file is large
   in proportion to that number, and a few bytes holding one large index would
   ask for gigabytes.

   This limit is a choice made by this library; ISO 14739-1 does not state
   one. It was set from a measurement (29 December 2026) of 2803 files, of
   which 1507 held compressed tessellation (55,527 records in 325 .prc files
   and 114,961 in 1182 PDFs): the largest face count found was 65,804, and no
   record had more than 100,000. The limit is about 30 times that. A model
   with more faces than this is refused, not read. Raise it if a real model
   needs more. */
#define PRC_TESS_MAX_FACES 2000000u

/* Table 176 PRC_TYPE_BINARY_TEXTURE_DATA.  This object is stored in a unique way.
   The entire structure is packed int an unsigned integer array that is written
   byte by byte via MakePortable32BitsUnsigned */
static prc_binary_texture_data *
prc_parse_binary_texture_data(prc_context *ctx, prc_bit_state *bit_state)
{
    prc_binary_texture_data *data;
    uint32_t k;
    uint32_t num_bytes;

    /* The first unsigned int is the number of 32 bit chunks in the bit stream
       that follows. These are stored in 8 bit parts so that we are platform
       independent */
    data = (prc_binary_texture_data *)prc_calloc(ctx, 1, sizeof(prc_binary_texture_data));
    if (data == NULL)
    {
        prc_free(ctx, data);
        return NULL;
    }
    data->texture_binary_data_size = prc_bitread_uint32(ctx, bit_state);
    num_bytes = data->texture_binary_data_size * 4;

    if (!prc_bitread_count_fits(bit_state, (uint64_t)((uint64_t)data->texture_binary_data_size * 32)))
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_binary_texture_data\n");
        prc_free(ctx, data);
        return NULL;
    }
    data->texture_binary_data = (uint8_t *)prc_calloc(ctx, num_bytes, sizeof(uint8_t));
    if (data->texture_binary_data == NULL)
    {
        prc_free(ctx, data);
        return NULL;
    }

    for (k = 0; k < num_bytes; k++)
    {
        data->texture_binary_data[k] = prc_bitread_uint8(ctx, bit_state);
    }

    data->last_integer_used_bit_number = prc_bitread_uint32(ctx, bit_state);

    return data;
}

/* Table 175 PRC_TYPE_COMPRESSED_TEXTURE_PARAMETER.  */
static prc_compressed_texture_parameter *
prc_parse_texture_data(prc_context *ctx, prc_bit_state *bit_state)
{
    prc_compressed_texture_parameter *data;
    uint32_t k;

    data = (prc_compressed_texture_parameter *)prc_calloc(ctx, 1, sizeof(prc_compressed_texture_parameter));
    if (data == NULL)
        return NULL;

    data->binary_texture_data = prc_parse_binary_texture_data(ctx, bit_state);
    if (data->binary_texture_data == NULL)
    {
        prc_free(ctx, data);
        return NULL;
    }

    data->reference_array_size = prc_bitread_uint32(ctx, bit_state);
    if (data->reference_array_size > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->reference_array_size)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_texture_data\n");
            prc_free(ctx, data->binary_texture_data);
            prc_free(ctx, data);
            return NULL;
        }
        data->reference_array = (uint32_t *)prc_calloc(ctx, data->reference_array_size, sizeof(uint32_t));
        if (data->reference_array == NULL)
        {
            prc_free(ctx, data->binary_texture_data);
            prc_free(ctx, data);
            return NULL;
        }

        for (k = 0; k < data->reference_array_size; k++)
        {
            /* Stored as NumberOfBitsThenUnsignedInteger. */
            data->reference_array[k] = prc_bitread_number_of_bits_then_unsigned_int(ctx, bit_state);
        }
    }

    data->texture_parameters_tolerance = prc_bitread_double(ctx, bit_state);
    data->texture_parameters_size = prc_bitread_uint32(ctx, bit_state);
    if (data->texture_parameters_size > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)((uint64_t)data->texture_parameters_size * 32)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_texture_data\n");
            prc_free(ctx, data->binary_texture_data);
            prc_free(ctx, data->reference_array);
            prc_free(ctx, data);
            return NULL;
        }
        data->texture_parameters = (float *)prc_calloc(ctx, data->texture_parameters_size, sizeof(float));
        if (data->texture_parameters == NULL)
        {
            prc_free(ctx, data->binary_texture_data);
            prc_free(ctx, data->reference_array);
            prc_free(ctx, data);
            return NULL;
        }

        for (k = 0; k < data->texture_parameters_size; k++)
        {
            data->texture_parameters[k] = prc_bitread_float(ctx, bit_state);
        }
    }
    return data;
}

/* Table 143 VertexColors */
static int
prc_parse_vertexcolors(prc_context *ctx, prc_bit_state *bit_state, prc_vertex_colors *data,
    uint32_t number_point_colors, uint32_t number_segment_colors, uint8_t is_face)
{
    uint32_t k;
    uint32_t number_colors;
    prc_rgb_color last_value;

    data->is_rgba = prc_bitread_bit(ctx, bit_state);

    if (!is_face)
    {
        data->is_segment_color = prc_bitread_bit(ctx, bit_state);
    }
    else
    {
        data->is_segment_color = 0;
    }

    /* 7.8.7.2 "VertexColors", Table 143: "If is_segment_color is FALSE, there
       is a color for every point in the appropriate array; otherwise, there is
       a color for every segment in the array."

       Which count applies is therefore not known until the flag above has been
       read, two bits into the structure -- so the caller supplies both and the
       choice is made here rather than guessed outside. A polyline has one fewer
       segment than it has points, whether or not it closes: an open run of n
       points has n-1 segments, and a closing one has n points plus the implicit
       repeat of the first, so n segments. The caller's two figures differ by
       exactly one per wire element for that reason. */
    number_colors = data->is_segment_color ? number_segment_colors
                                           : number_point_colors;
    data->b_optimized = prc_bitread_bit(ctx, bit_state); /* Should always be false */

    if (!data->b_optimized)
    {
        /* The array is the first colour plus number_colors - 1 more, so a count
           of 0 describes no array at all; taken as it stands it would wrap to
           an allocation of 4 billion entries. */
        if (number_colors == 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Vertex colours with no colours in prc_parse_vertexcolors\n");
            return PRC_ERROR_PARSE;
        }
        data->color_data.number_colors = number_colors;
        if (!prc_bitread_count_fits(bit_state, (uint64_t)((uint64_t)number_colors - 1)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_vertexcolors\n");
            return PRC_ERROR_PARSE;
        }
        data->color_data.remaining_vertices = prc_calloc(ctx, (number_colors - 1), sizeof(prc_color_data_remainder));
        if (data->color_data.remaining_vertices == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_vertexcolors\n");
            return PRC_ERROR_MEMORY;
        }

        data->color_data.first_vertex = prc_parse_rgb8(ctx, bit_state, data->is_rgba);
        last_value = data->color_data.first_vertex;

        for (k = 0; k < number_colors - 1; k++)
        {
            data->color_data.remaining_vertices[k].is_same = prc_bitread_bit(ctx, bit_state);
            if (data->color_data.remaining_vertices[k].is_same)
            {
                data->color_data.remaining_vertices[k].color = last_value;
            }
            else
            {
                data->color_data.remaining_vertices[k].color = prc_parse_rgb8(ctx, bit_state, data->is_rgba);
                last_value = data->color_data.remaining_vertices[k].color;
            }
        }
    }
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Parsing error in prc_parse_vertexcolors\n");
        return PRC_ERROR_PARSE;
    }
    return 0;
}

/* Table 140 PRC_TYPE_TESS_Face */
/* How many vertex references a face's entity groups describe, which is how many
   entries its vertex-colour array holds.

   Table 143 "VertexColors" stores no element count. The array is delta-encoded
   -- the first colour in full, then one is_same bit per entry and a full colour
   only when that bit is clear -- so a reader that derives the wrong count does
   not fail, it stops at the wrong bit and every field after the array is read
   from the wrong offset.

   This used to derive triangulateddata[0] * 3, with a TODO beside it saying
   that strips, fans or multiple object types would break it. They do. Table 139
   lists twelve triangle-shaped groups and a face may carry any combination;
   triangulateddata then holds their counts back to back in flag order, so
   element 0 describes only whichever group comes first. A face of 14 triangles
   plus an 8-index fan has 50 vertex references and the old derivation returned
   42, leaving 8 colours unread.

   Each group contributes: a plain triangle count contributes three references
   per triangle; a fan or strip contributes one per index, which is why those
   are stored as a group count followed by one index count per group. The
   per-group values carry PRC_FACETESSDATA_NORMAL_Single as a flag bit and are
   masked before use, exactly as prc_adjust_offsets does when it walks the same
   layout for a different purpose.

   Groups outside that set are refused rather than guessed at. Polyface and its
   variants have no handling anywhere in this parser, so their size in
   triangulateddata is unknown; continuing past one would silently return a
   count derived from a misread position. Refusing costs nothing measurable --
   across the 310-file public prc-db corpus all 674 coloured faces are plain
   Triangle with a single size entry -- and it only ever fires on a face that
   actually carries colours. */
static int
prc_face_vertex_reference_count(prc_context *ctx, const prc_tess_face *face,
                                uint32_t *count_out)
{
    static const struct
    {
        uint32_t flag;
        uint8_t  is_group_list;
    } groups[] = {
        { PRC_FACETESSDATA_Triangle,                        0 },
        { PRC_FACETESSDATA_TriangleFan,                     1 },
        { PRC_FACETESSDATA_TriangleStripe,                  1 },
        { PRC_FACETESSDATA_TriangleOneNormal,               0 },
        { PRC_FACETESSDATA_TriangleFanOneNormal,            1 },
        { PRC_FACETESSDATA_TriangleStripeOneNormal,         1 },
        { PRC_FACETESSDATA_TriangleTextured,                0 },
        { PRC_FACETESSDATA_TriangleFanTextured,             1 },
        { PRC_FACETESSDATA_TriangleStripeTextured,          1 },
        { PRC_FACETESSDATA_TriangleOneNormalTextured,       0 },
        { PRC_FACETESSDATA_TriangleFanOneNormalTextured,    1 },
        { PRC_FACETESSDATA_TriangleStripeOneNormalTextured, 1 }
    };
    const uint32_t handled =
        PRC_FACETESSDATA_Triangle | PRC_FACETESSDATA_TriangleFan |
        PRC_FACETESSDATA_TriangleStripe | PRC_FACETESSDATA_TriangleOneNormal |
        PRC_FACETESSDATA_TriangleFanOneNormal |
        PRC_FACETESSDATA_TriangleStripeOneNormal |
        PRC_FACETESSDATA_TriangleTextured | PRC_FACETESSDATA_TriangleFanTextured |
        PRC_FACETESSDATA_TriangleStripeTextured |
        PRC_FACETESSDATA_TriangleOneNormalTextured |
        PRC_FACETESSDATA_TriangleFanOneNormalTextured |
        PRC_FACETESSDATA_TriangleStripeOneNormalTextured;
    uint32_t position = 0;
    uint32_t total = 0;
    uint32_t g, j, list_count;

    *count_out = 0;

    if ((face->used_entities_flag & ~handled) != 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "Face carries vertex colours and entity types 0x%X, whose size in "
            "triangulateddata this parser does not know; the colour count cannot "
            "be derived\n", face->used_entities_flag & ~handled);
        return PRC_ERROR_PARSE;
    }

    for (g = 0; g < sizeof(groups) / sizeof(groups[0]); g++)
    {
        if ((face->used_entities_flag & groups[g].flag) == 0)
            continue;

        if (position >= face->size_of_triangulateddata)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "Face declares entity type 0x%X but triangulateddata has only %u "
                "entries\n", groups[g].flag, face->size_of_triangulateddata);
            return PRC_ERROR_PARSE;
        }

        if (!groups[g].is_group_list)
        {
            total += face->triangulateddata[position] * 3;
            position++;
        }
        else
        {
            list_count = face->triangulateddata[position];
            position++;
            if (list_count > face->size_of_triangulateddata - position)
            {
                prc_error(ctx, PRC_ERROR_PARSE,
                    "Face declares %u fan/strip groups but triangulateddata has "
                    "only %u entries left\n", list_count,
                    face->size_of_triangulateddata - position);
                return PRC_ERROR_PARSE;
            }
            for (j = 0; j < list_count; j++)
                total += face->triangulateddata[position + j] &
                         ~(uint32_t)PRC_FACETESSDATA_NORMAL_Single;
            position += list_count;
        }
    }

    *count_out = total;
    return 0;
}

static int
prc_parse_tess_face(prc_context *ctx, prc_bit_state *bit_state, uint8_t must_calculate_normals,
                    uint32_t face_number, prc_tess_face *data)
{
    int schema_code;
    uint32_t k;
    int code;
    uint32_t normal_single = 0;

    schema_code = prc_read_check_tag(ctx, bit_state, PRC_TYPE_TESS_Face, &data->tag);
    if (schema_code < 0)
    {
        prc_error(ctx, schema_code, "Error in prc_read_check_tag\n");
        return schema_code;
    }

    data->size_of_line_attributes = prc_bitread_uint32(ctx, bit_state);
    if (data->size_of_line_attributes > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->size_of_line_attributes)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_face\n");
            return PRC_ERROR_PARSE;
        }
        data->line_attributes = (uint32_t *)prc_calloc(ctx, sizeof(uint32_t), data->size_of_line_attributes);
        if (data->line_attributes == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_face\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->size_of_line_attributes; k++)
        {
            data->line_attributes[k] = prc_bitread_uint32(ctx, bit_state);
        }
    }

    data->start_of_wire_data = prc_bitread_uint32(ctx, bit_state);

    data->size_of_sizes_wire = prc_bitread_uint32(ctx, bit_state);
    if (data->size_of_sizes_wire > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->size_of_sizes_wire)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_face\n");
            return PRC_ERROR_PARSE;
        }
        data->sizes_wire = (uint32_t *)prc_calloc(ctx, sizeof(uint32_t), data->size_of_sizes_wire);
        if (data->sizes_wire == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_face\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->size_of_sizes_wire; k++)
        {
            data->sizes_wire[k] = prc_bitread_uint32(ctx, bit_state);
        }
    }

    data->used_entities_flag = prc_bitread_uint32(ctx, bit_state);
    data->start_triangulated = prc_bitread_uint32(ctx, bit_state);

    data->size_of_triangulateddata = prc_bitread_uint32(ctx, bit_state);
    if (data->size_of_triangulateddata > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->size_of_triangulateddata)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_face\n");
            return PRC_ERROR_PARSE;
        }
        data->triangulateddata = (uint32_t *)prc_calloc(ctx, sizeof(uint32_t), data->size_of_triangulateddata);
        if (data->triangulateddata == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_face\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->size_of_triangulateddata; k++)
        {
            data->triangulateddata[k] = prc_bitread_uint32(ctx, bit_state);
        }
    }

    data->number_of_textured_coordinate_indexes = prc_bitread_uint32(ctx, bit_state);
    data->has_vertex_colors = prc_bitread_bit(ctx, bit_state);

    if (data->has_vertex_colors)
    {
        uint32_t number_colors = 0;

        code = prc_face_vertex_reference_count(ctx, data, &number_colors);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed to derive the vertex-colour count\n");
            return code;
        }

        /* prc_parse_vertexcolors reads one full colour and then count-1
           further entries, so a zero count would allocate for (uint32_t)-1
           of them. A face flagged as carrying colours that describes no
           vertices is malformed rather than empty. */
        if (number_colors == 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "Face carries vertex colours but its entity groups describe no "
                "vertices\n");
            return PRC_ERROR_PARSE;
        }

        /* is_face: Table 143 says is_segment_color "is not present when reading
           a TessFace", so it reads as FALSE here and the segment count is never
           consulted. Passed the same figure rather than a sentinel, so that a
           future caller copying this line cannot accidentally select a zero. */
        code = prc_parse_vertexcolors(ctx, bit_state, &data->vertex_colors,
            number_colors, number_colors, true);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_parse_vertexcolors\n");
            return code;
        }
    }

    if (data->size_of_line_attributes > 0)
        data->behavior = prc_bitread_uint32(ctx, bit_state);

    return prc_consume_schema_extension(ctx, bit_state, schema_code);
}

/* The walk below reads the face's triangulateddata by a position taken from its own counts. Each read, and
   each run of per-group values, must lie inside the array: the counts come from the file. */
#define PRC_ADJUST_NEED(n)                                                                  \
    do {                                                                                    \
        if ((uint64_t)position + (uint64_t)(n) > (uint64_t)size_of_triangulateddata)        \
        {                                                                                   \
            prc_error(ctx, PRC_ERROR_PARSE, "Face triangulated data of %u entries is read "   \
                "past its end in prc_adjust_offsets\n", size_of_triangulateddata);           \
            return PRC_ERROR_PARSE;                                                         \
        }                                                                                   \
    } while (0)

/* This is only called if normals must be calculated. In that case, the
   normals are not present in the data but the indexing assumes they are
   and so we need to adjust. Crazy that this has to be dealt with on the
   parser side */
static int
prc_adjust_offsets(prc_context *ctx, prc_tess_3d *data)
{
    uint32_t k;
    uint32_t texture_offset = 0;
    uint32_t number_triangles_multi_normal;
    uint32_t number_fan_indices_multi_normal;
    uint32_t number_strip_indices_multi_normal;
    uint32_t number_triangles_one_normal;
    uint32_t number_fan_indices_one_normal;
    uint32_t number_strip_indices_one_normal;
    uint32_t number_triangles_multi_normal_texture;
    uint32_t number_fan_indices_multi_normal_texture;
    uint32_t number_strip_indices_multi_normal_texture;
    uint32_t number_triangles_one_normal_texture;
    uint32_t number_fan_indices_one_normal_texture;
    uint32_t number_strip_indices_one_normal_texture;
    uint32_t position;
    uint32_t fan_count_multi_norm;
    uint32_t fan_count_one_norm;
    uint32_t fan_count_multi_norm_texture;
    uint32_t fan_count_one_norm_texture;
    uint32_t strip_count_multi_norm;
    uint32_t strip_count_one_norm;
    uint32_t strip_count_multi_norm_texture;
    uint32_t strip_count_one_norm_texture;
    uint32_t j;
    uint32_t current_offset = 0;

    for (k = 0; k < data->number_of_face_tessellation; k++)
    {
        prc_tess_face *face = &data->face_tessellation_data[k];
        uint32_t used_entities_flag = face->used_entities_flag;
        uint32_t size_of_triangulateddata = face->size_of_triangulateddata;

        if (size_of_triangulateddata == 0)
        {
            continue; /* No data to adjust */
        }

        if (data->number_of_texture_coordinates > 0)
        {
            texture_offset = face->number_of_textured_coordinate_indexes;
        }
        else
        {
            texture_offset = 0;
        }

        /* Lets determine the number of each type so that we can adjust the index */
        number_triangles_multi_normal = 0;
        number_fan_indices_multi_normal = 0;
        number_strip_indices_multi_normal = 0;
        number_triangles_one_normal = 0;
        number_fan_indices_one_normal = 0;
        number_strip_indices_one_normal = 0;
        number_triangles_multi_normal_texture = 0;
        number_fan_indices_multi_normal_texture = 0;
        number_strip_indices_multi_normal_texture = 0;
        number_triangles_one_normal_texture = 0;
        number_fan_indices_one_normal_texture = 0;
        number_strip_indices_one_normal_texture = 0;
        position = 0;

        if (used_entities_flag & PRC_FACETESSDATA_Triangle)
        {
            PRC_ADJUST_NEED(1u);
            number_triangles_multi_normal = face->triangulateddata[position];
            position++;
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleFan)
        {
            PRC_ADJUST_NEED(1u);
            fan_count_multi_norm = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(fan_count_multi_norm);
            for (j = 0; j < fan_count_multi_norm; j++)
            {
                number_fan_indices_multi_normal += face->triangulateddata[position + j];
            }
            position += fan_count_multi_norm; /* Skip fan offsets */
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleStripe)
        {
            PRC_ADJUST_NEED(1u);
            strip_count_multi_norm = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(strip_count_multi_norm);
            for (j = 0; j < strip_count_multi_norm; j++)
            {
                number_strip_indices_multi_normal += face->triangulateddata[position + j];
            }
            position += strip_count_multi_norm; /* Skip strip offsets */
        }

        /* I suspect we can't mix one normals with multinormals and non-textures
           with textures but we will assume that this can occur. The unknown
           is how they are ordred. Maybe you can have triangle multi norm,
           and fan one norm with texture an a strip with one norm no texture but
           you can't mix triangle multinorm with triangle single norm as it would
           not be clear what would come first. */
        if (used_entities_flag & PRC_FACETESSDATA_TriangleOneNormal)
        {
            PRC_ADJUST_NEED(1u);
            number_triangles_one_normal = face->triangulateddata[position];
            position++;
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleFanOneNormal)
        {
            PRC_ADJUST_NEED(1u);
            fan_count_one_norm = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(fan_count_one_norm);
            for (j = 0; j < fan_count_one_norm; j++)
            {
                /* And there is a + 1 for the normal but I don't know how
                   that works if the normal is not there. */
                uint32_t unmasked_value = face->triangulateddata[position + j] & ~PRC_FACETESSDATA_NORMAL_Single;
                number_fan_indices_one_normal += unmasked_value;
            }
            position += fan_count_one_norm; /* Skip fan offsets */
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleStripeOneNormal)
        {
            PRC_ADJUST_NEED(1u);
            strip_count_one_norm = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(strip_count_one_norm);
            for (j = 0; j < strip_count_one_norm; j++)
            {
                /* And there is a + 1 for the normal but I don't know how
                   that works if the normal is not there. */
                uint32_t unmasked_value = face->triangulateddata[position + j] & ~PRC_FACETESSDATA_NORMAL_Single;
                number_strip_indices_one_normal += unmasked_value;
            }
            position += strip_count_one_norm; /* Skip strip offsets */
        }

        if (used_entities_flag & PRC_FACETESSDATA_TriangleTextured)
        {
            PRC_ADJUST_NEED(1u);
            number_triangles_multi_normal_texture = face->triangulateddata[position];
            position++;
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleFanTextured)
        {
            PRC_ADJUST_NEED(1u);
            fan_count_multi_norm_texture = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(fan_count_multi_norm_texture);
            for (j = 0; j < fan_count_multi_norm_texture; j++)
            {
                number_fan_indices_multi_normal_texture += face->triangulateddata[position + j];
            }
            position += fan_count_multi_norm_texture; /* Skip fan offsets */
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleStripeTextured)
        {
            PRC_ADJUST_NEED(1u);
            strip_count_multi_norm_texture = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(strip_count_multi_norm_texture);
            for (j = 0; j < strip_count_multi_norm_texture; j++)
            {
                number_strip_indices_multi_normal_texture += face->triangulateddata[position + j];
            }
            position += strip_count_multi_norm_texture; /* Skip strip offsets */
        }

        if (used_entities_flag & PRC_FACETESSDATA_TriangleOneNormalTextured)
        {
            PRC_ADJUST_NEED(1u);
            number_triangles_one_normal_texture = face->triangulateddata[position];
            position++;
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleFanOneNormalTextured)
        {
            PRC_ADJUST_NEED(1u);
            fan_count_one_norm_texture = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(fan_count_one_norm_texture);
            for (j = 0; j < fan_count_one_norm_texture; j++)
            {
                uint32_t unmasked_value = face->triangulateddata[position + j] & ~PRC_FACETESSDATA_NORMAL_Single;
                number_fan_indices_one_normal_texture += unmasked_value;
            }
            position += fan_count_one_norm_texture; /* Skip fan offsets */
        }
        if (used_entities_flag & PRC_FACETESSDATA_TriangleStripeOneNormalTextured)
        {
            PRC_ADJUST_NEED(1u);
            strip_count_one_norm_texture = face->triangulateddata[position];
            position++;
            PRC_ADJUST_NEED(strip_count_one_norm_texture);
            for (j = 0; j < strip_count_one_norm_texture; j++)
            {
                uint32_t unmasked_value = face->triangulateddata[position + j] & ~PRC_FACETESSDATA_NORMAL_Single;
                number_strip_indices_one_normal_texture += unmasked_value;
            }
            position += strip_count_one_norm_texture; /* Skip strip offsets */
        }

        /* Now we have all the counts we should be able to adjust the offset. Note
         * that the computation of the offset here affects the offset for the next
         * face, not this one. So we use the current offset now */
        face->start_triangulated = current_offset;

        current_offset += number_triangles_multi_normal * 3; /* 3 positions per triangle */
        current_offset += number_fan_indices_multi_normal; /* One position for each indice */
        current_offset += number_strip_indices_multi_normal; /* One position for each indice */

        /* It is not clear if we would even be in here in the one normal case.
           What does it mean if we have to calculate normals and we have a normal
           for the whole face? For now, assume its the same as above. Probably
           should put and assert here to catch this case */
        current_offset += number_triangles_one_normal * 3; /* 3 positions per triangle */
        current_offset += number_fan_indices_one_normal; /* One position for each indice */
        current_offset += number_strip_indices_one_normal; /* One position for each indice */

        current_offset += number_triangles_multi_normal_texture * 3 * (1 + texture_offset); /* tvtvtv  per triangle */
        current_offset += number_fan_indices_multi_normal_texture * (1 + texture_offset); /* tv each indice */
        current_offset += number_strip_indices_multi_normal_texture * (1 + texture_offset); /* tv each indice */

        /* Same as before.  We are in one normal case here */
        current_offset += number_triangles_one_normal_texture * 3 * (1 + texture_offset); /* tvtvtv  per triangle */
        current_offset += number_fan_indices_one_normal_texture * (1 + texture_offset); /* tv each indice */
        current_offset += number_strip_indices_one_normal_texture * (1 + texture_offset); /* tv each indice */
    }
     return 0;
}

#undef PRC_ADJUST_NEED

/* Table 138 PRC_TYPE_TESS_3D */
int
prc_parse_tess_3d(prc_context *ctx, prc_bit_state *bit_state, prc_tess_3d **data_in)
{
    prc_tess_3d *data;
    uint32_t k;
    int code;

    data = *data_in = (prc_tess_3d *)prc_calloc(ctx, 1, sizeof(prc_tess_3d));
    if (data == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d\n");
        return PRC_ERROR_MEMORY;
    }

    /* We have already read the tag if we are here */
    data->tag = PRC_TYPE_TESS_3D;

    code = prc_parse_content_base_tess_data(ctx, bit_state, &data->tessellation_coordinates);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_parse_content_base_tess_data\n");
        return code;
    }

    data->has_faces = prc_bitread_bit(ctx, bit_state);
    data->has_loops = prc_bitread_bit(ctx, bit_state);
    data->must_calculate_normals = prc_bitread_bit(ctx, bit_state);

    if (data->must_calculate_normals)
    {
        data->normal_recalculation_flags = prc_bitread_uint8(ctx, bit_state);
        data->crease_angle = prc_bitread_double(ctx, bit_state) * PRC_PI / 180.0;
    }

    data->number_of_normal_coordinates = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_normal_coordinates > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_normal_coordinates)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d\n");
            return PRC_ERROR_PARSE;
        }
        data->normal_coordinates = (double *)prc_calloc(ctx, sizeof(double), data->number_of_normal_coordinates);
        if (data->normal_coordinates == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_normal_coordinates; k++)
        {
            data->normal_coordinates[k] = prc_bitread_double(ctx, bit_state);
        }
    }

    data->number_of_wire_indices = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_wire_indices > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_wire_indices)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d\n");
            return PRC_ERROR_PARSE;
        }
        data->wire_indices = (uint32_t *)prc_calloc(ctx, sizeof(uint32_t), data->number_of_wire_indices);
        if (data->wire_indices == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_wire_indices; k++)
        {
            data->wire_indices[k] = prc_bitread_uint32(ctx, bit_state);
        }
    }

    /* This is the number of values that we have of indices that are for example
       n,v,n,v,n,v...  or n,t,v,n,t,v,n,t,v...  where n is normal indice, t is texture
       indice, v is vertex indice the exact layout is specified in the face */
    data->number_of_triangulated_indicies = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_triangulated_indicies > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_triangulated_indicies)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d\n");
            return PRC_ERROR_PARSE;
        }
        data->triangulated_index_array = (uint32_t *)prc_calloc(ctx, sizeof(uint32_t), data->number_of_triangulated_indicies);
        if (data->triangulated_index_array == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_triangulated_indicies; k++)
        {
            data->triangulated_index_array[k] = prc_bitread_uint32(ctx, bit_state);
        }
    }

    data->number_of_face_tessellation = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_face_tessellation > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_face_tessellation)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d\n");
            return PRC_ERROR_PARSE;
        }
        data->face_tessellation_data = (prc_tess_face *)prc_calloc(ctx, sizeof(prc_tess_face), data->number_of_face_tessellation);
        if (data->face_tessellation_data == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_face_tessellation; k++)
        {
            code = prc_parse_tess_face(ctx, bit_state, data->must_calculate_normals,
                                       k, &data->face_tessellation_data[k]);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_parse_tess_face\n");
                return code;
            }
        }
    }

    data->number_of_texture_coordinates = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_texture_coordinates > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_texture_coordinates)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d\n");
            return PRC_ERROR_PARSE;
        }
        data->texture_coordinates = (double *)prc_calloc(ctx, sizeof(double), data->number_of_texture_coordinates);
        if (data->texture_coordinates == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_texture_coordinates; k++)
        {
            data->texture_coordinates[k] = prc_bitread_double(ctx, bit_state);
        }
    }

    /* Offsets assume normals are present, but they actually are not present
       if must_calculate_normals is true */
    if (data->must_calculate_normals)
    {
        code = prc_adjust_offsets(ctx, data);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_adjust_offsets\n");
            return code;
        }
    }
    return 0;
}

/* Table 142 PRC_TYPE_TESS_3D_Wire */
int
prc_parse_tess_3d_wire(prc_context *ctx, prc_bit_state *bit_state, prc_tess_3d_wire **data_in)
{
    uint32_t vertex_color_count = 0;
    prc_tess_3d_wire *data;
    int code;

    data = *data_in = (prc_tess_3d_wire *)prc_calloc(ctx, 1, sizeof(prc_tess_3d_wire));
    if (data == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_test_3d_wire\n");
        return PRC_ERROR_MEMORY;
    }

    /* We have already read the tag if we are here */
    data->tag = PRC_TYPE_TESS_3D_Wire;

    code = prc_parse_content_base_tess_data(ctx, bit_state, &data->tessellation_coordinates);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_parse_content_base_tess_data\n");
        return code;
    }

    data->number_of_wire_indexes = prc_bitread_uint32(ctx, bit_state);

    /* If data->number_of_wire_indexes == 0 we just have one wire defined by the prc_parse_content_base_tess_data */
    /* If data->number_of_wire_indexex, then for each one of these we have an array of values. The first point
       encoded tells us the number of indices that follow.  */
    if (data->number_of_wire_indexes > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_wire_indexes)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_wire\n");
            return PRC_ERROR_PARSE;
        }
        data->wire_elements = (prc_tess_3d_wire_element*)prc_calloc(ctx, data->number_of_wire_indexes, sizeof(prc_tess_3d_wire_element));
        if (data->wire_elements == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_test_3d_wire\n");
            return PRC_ERROR_MEMORY;
        }
        /* We can read in a total of data->number_of_wire_indexes values.  We also
           want to compute how many vertex colors this would create if we actually
           have vertex colors */
        uint32_t count = 0;
        uint32_t num_wires = 0;

        while (count < data->number_of_wire_indexes)
        {
            /* The first value gives us the number */
            uint32_t size = prc_bitread_uint32(ctx, bit_state);
            data->wire_elements[num_wires].number_of_wire_indexes = size & 0x0FFFFFFF;
            data->wire_elements[num_wires].is_connected = size & 0x30000000;
            /* Guarded, because a wire element may legitimately carry no
               indices and prc_calloc returns NULL for a zero count. Without
               the guard that empty element is reported as an out-of-memory
               failure and the whole file is refused -- which is what happened
               to one corpus file whose first element declares zero. The same
               shape of guard is already used for the element array above, and
               in prc_parse_shell for its face array. */
            if (data->wire_elements[num_wires].number_of_wire_indexes > 0)
            {
                if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->wire_elements[num_wires].number_of_wire_indexes)))
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_wire\n");
                    return PRC_ERROR_PARSE;
                }
                data->wire_elements[num_wires].wire_indexes = (uint32_t *)prc_calloc(ctx, data->wire_elements[num_wires].number_of_wire_indexes, sizeof(uint32_t));
                if (data->wire_elements[num_wires].wire_indexes == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_test_3d_wire\n");
                    return PRC_ERROR_MEMORY;
                }
            }
            for (uint32_t j = 0; j < data->wire_elements[num_wires].number_of_wire_indexes; j++)
            {
                data->wire_elements[num_wires].wire_indexes[j] = prc_bitread_uint32(ctx, bit_state);
            }

            vertex_color_count += data->wire_elements[num_wires].number_of_wire_indexes;

            /* If this one is closing then we have to add another color count */
            if (data->wire_elements[num_wires].is_connected & PRC_3DWIRETESSDATA_IsClosing)
            {
                vertex_color_count += 1;
            }

            count = count + 1 + data->wire_elements[num_wires].number_of_wire_indexes;
            num_wires++;
        }
        data->number_of_wire_elements = num_wires;
    }
    else
    {
        data->number_of_wire_elements = 1;
    }

    data->vertex_color_count = vertex_color_count;
    data->has_vertex_colors = prc_bitread_bit(ctx, bit_state);
    if (data->has_vertex_colors)
    {
        /* vertex_color_count is the point count: one per stored index, plus the
           implicit closing point of every PRC_3DWIRETESSDATA_IsClosing element.
           The segment count is one less per element -- see the derivation in
           prc_parse_vertexcolors, which picks between them once it has read
           is_segment_color. */
        uint32_t segment_color_count = (vertex_color_count >= data->number_of_wire_elements)
            ? vertex_color_count - data->number_of_wire_elements
            : 0;

        code = prc_parse_vertexcolors(ctx, bit_state, &data->vertex_color_data,
            vertex_color_count, segment_color_count, false);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_parse_vertexcolors\n");
            return code;
        }
    }

    return 0;
}

/* Table 147 PRC_TYPE_TESS_Markup */
static int
prc_parse_tess_markup(prc_context *ctx, prc_bit_state *bit_state, prc_tess_markup **data_in)
{
    prc_tess_markup *data;
    uint32_t k;
    int code;

    data = *data_in = (prc_tess_markup *)prc_calloc(ctx, 1, sizeof(prc_tess_markup));
    if (data == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_markup\n");
        return PRC_ERROR_MEMORY;
    }

    /* We have already read the tag if we are here */
    data->tag = PRC_TYPE_TESS_MarkUp;

    code = prc_parse_content_base_tess_data(ctx, bit_state, &data->tessellation_coordinates);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_parse_content_base_tess_data\n");
        return code;
    }

    data->number_of_codes = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_codes > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_codes)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_markup\n");
            return PRC_ERROR_PARSE;
        }
        data->code_numbers = (prc_unsigned_int *)prc_calloc(ctx, data->number_of_codes, sizeof(prc_unsigned_int));
        if (data->code_numbers == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_content_base_tess_data\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_codes; k++)
        {
            data->code_numbers[k] = prc_bitread_uint32(ctx, bit_state);
        }
    }

    data->number_of_text_strings = prc_bitread_uint32(ctx, bit_state);
    if (data->number_of_text_strings > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->number_of_text_strings)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_markup\n");
            return PRC_ERROR_PARSE;
        }
        data->text_strings = (prc_string *)prc_calloc(ctx, data->number_of_text_strings, sizeof(prc_string));
        if (data->text_strings == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_content_base_tess_data\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->number_of_text_strings; k++)
        {
            code = prc_bitread_string(ctx, bit_state, &data->text_strings[k]);
            if (code < 0)
            {
                prc_error(ctx, code, "Failed in prc_bitread_string\n");
                return code;
            }
        }
    }

    code = prc_bitread_string(ctx, bit_state, &data->tessellation_label);
    if (code < 0)
    {
        prc_error(ctx, code, "Failed in prc_bitread_string\n");
        return code;
    }

    data->behavior = prc_bitread_uint8(ctx, bit_state);

    if (data->number_of_codes == 0 && data->number_of_text_strings == 0)
    {
        return 0; /* Nothing more to do */
    }

    /* Process the markup tessellation data into something useful that we can push
       through the API */
    code = prc_decode_markup_tess(ctx, data);

    return code;
}

#define DEBUG_COMPRESSED_TESS 0

/* PRC_DIAG_DUMP_TESS_ARRAYS=<path> ("-" for stdout): for each compressed
   tessellation read, appends every integer array as the file stores it,
   before any decoding, for trying other ways of coding them outside
   nanoPRC. It is on the read side so that it serves any file, whoever wrote
   it; a file nanoPRC writes is dumped by reading it back, which gives the
   values the writer stored. One line per array that is present: its name,
   the number of values, then each value, separated by spaces; point_array,
   normal_angle_array and line_attribute_array are printed as signed numbers.
   triangle_face_array and point_reference_array are stored as differences
   from the value before; each is printed twice, as the reader holds it (the
   differences added up, for checking decoded meshes) and, on a line named
   with ".stored" added, as the file stores it (the values the coder sees). Each tessellation starts with a line
   "PRC_TESS_ARRAYS begin file_structure <f> tessellation <n> tolerance <t>",
   f being the file structure's index in the file and n the tessellation's
   index in that file structure's list (all kinds of tessellation counted),
   and ends with "PRC_TESS_ARRAYS end". Called from the tessellation section
   loop (prc_parse_file_tessellation), where both indices are known.
   PRC_DIAG_DUMP_TESS_ARRAYS_TAG, if set, is added to that first line as
   "tag <label>", so a corpus can be swept into one file with a label per
   input file. The arrays are point_array (the coded point offsets),
   edge_status_array, triangle_face_array, points_is_reference_array,
   point_reference_array, normal_is_reversed, normal_binary_data,
   normal_angle_array, is_face_planar, is_point_color_on_face,
   point_color_array, is_multiple_line_attribute_on_face,
   line_attribute_array, face_has_texture and behaviors_array. The texture
   block's own arrays are not included. A per-face flag array the file
   stores as one value for every face is shown as the reader holds it, that
   value repeated for each face. */
static void
prc_diag_dump_tess_array_u8(FILE *f, const char *name, const uint8_t *values, uint32_t count)
{
    uint32_t k;

    if (values == NULL)
        return;
    fprintf(f, "%s %u", name, count);
    for (k = 0; k < count; k++)
        fprintf(f, " %u", (unsigned)values[k]);
    fprintf(f, "\n");
}

static void
prc_diag_dump_tess_array_i32(FILE *f, const char *name, const int32_t *values, uint32_t count)
{
    uint32_t k;

    if (values == NULL)
        return;
    fprintf(f, "%s %u", name, count);
    for (k = 0; k < count; k++)
        fprintf(f, " %ld", (long)values[k]);
    fprintf(f, "\n");
}

/* An index array as the file stores it (ISO 14739-1 10.9
   "Writecompressedindicearray"): the first value, then each value's
   difference from the one before. The reader adds the differences up
   (prc_bitread_compressed_indice_array); this takes them back out. The
   arithmetic is unsigned, so it gives back exactly what was read even where
   the sum wrapped round */
static void
prc_diag_dump_tess_array_stored(FILE *f, const char *name, const void *values, uint32_t count)
{
    const uint32_t *v = (const uint32_t *)values;
    uint32_t k;

    if (values == NULL)
        return;
    fprintf(f, "%s.stored %u", name, count);
    for (k = 0; k < count; k++)
        fprintf(f, " %ld", (long)(int32_t)(k == 0 ? v[0] : v[k] - v[k - 1]));
    fprintf(f, "\n");
}

static void
prc_diag_dump_tess_array_u32(FILE *f, const char *name, const uint32_t *values, uint32_t count)
{
    uint32_t k;

    if (values == NULL)
        return;
    fprintf(f, "%s %u", name, count);
    for (k = 0; k < count; k++)
        fprintf(f, " %lu", (unsigned long)values[k]);
    fprintf(f, "\n");
}

void
prc_diag_dump_tess_arrays(const prc_tess_3d_compressed *data, uint32_t file_structure_index,
    uint32_t tessellation_index)
{
    const char *path = prc_diag_getenv("PRC_DIAG_DUMP_TESS_ARRAYS");
    const char *tag;
    FILE *f;

    if (path == NULL || path[0] == '\0')
        return;
    if (strcmp(path, "-") == 0)
        f = stdout;
    else
    {
        f = fopen(path, "a");
        if (f == NULL)
        {
            fprintf(stderr, "PRC_DIAG_DUMP_TESS_ARRAYS: cannot open %s\n", path);
            return;
        }
    }

    tag = prc_diag_getenv("PRC_DIAG_DUMP_TESS_ARRAYS_TAG");
    /* The record is marked at both ends, so a script reading a demo's own
       output on stdout can pick it out. tessellation is the index in the file
       structure's list of tessellations (all kinds counted), the number the
       model tree refers to */
    fprintf(f, "PRC_TESS_ARRAYS begin file_structure %u tessellation %u tolerance %.17g",
        file_structure_index, tessellation_index, data->tolerance);
    if (tag != NULL)
        fprintf(f, " tag %s", tag);
    fprintf(f, "\n");
    prc_diag_dump_tess_array_i32(f, "point_array", data->point_array, data->point_array_size);
    prc_diag_dump_tess_array_u8(f, "edge_status_array", data->edge_status_array, data->edge_status_array_size);
    prc_diag_dump_tess_array_u32(f, "triangle_face_array", data->triangle_face_array, data->triangle_face_array_size);
    prc_diag_dump_tess_array_stored(f, "triangle_face_array", data->triangle_face_array,
        data->triangle_face_array_size);
    prc_diag_dump_tess_array_u8(f, "points_is_reference_array", data->points_is_reference_array,
        data->reference_array_size);
    prc_diag_dump_tess_array_i32(f, "point_reference_array", data->point_reference_array,
        data->point_reference_array_size);
    prc_diag_dump_tess_array_stored(f, "point_reference_array", data->point_reference_array,
        data->point_reference_array_size);
    prc_diag_dump_tess_array_u8(f, "normal_is_reversed", data->normal_is_reversed, data->triangle_face_array_size);
    prc_diag_dump_tess_array_u8(f, "normal_binary_data", data->normal_binary_data, data->normal_binary_data_size);
    prc_diag_dump_tess_array_i32(f, "normal_angle_array", data->normal_angle_array, data->normal_angle_array_size);
    prc_diag_dump_tess_array_u8(f, "is_face_planar", data->is_face_planar, data->face_number);
    prc_diag_dump_tess_array_u8(f, "is_point_color_on_face", data->is_point_color_on_face, data->face_number);
    prc_diag_dump_tess_array_u8(f, "point_color_array", data->point_color_array, data->point_color_array_size);
    prc_diag_dump_tess_array_u8(f, "is_multiple_line_attribute_on_face", data->is_multiple_line_attribute_on_face,
        data->face_number);
    prc_diag_dump_tess_array_i32(f, "line_attribute_array", data->line_attribute_array,
        data->line_attribute_array_size);
    prc_diag_dump_tess_array_u8(f, "face_has_texture", data->face_has_texture, data->face_number);
    prc_diag_dump_tess_array_u8(f, "behaviors_array", data->behaviors_array, data->behaviors_array_size);
    fprintf(f, "PRC_TESS_ARRAYS end\n");

    if (f != stdout)
        fclose(f);
}

/* How many floats the decoded point colour array holds: four to each five bytes of the stored array. The stored size
   is a 32-bit count from the file, and four times it wraps from 0x40000000 up, so it is worked out in 64 bits. A
   count that wrapped gave an array far smaller than the loop that fills it writes. */
uint32_t
prc_decoded_point_color_count(uint32_t point_color_array_size)
{
    return (uint32_t)((uint64_t)point_color_array_size * 4 / 5);
}

/* Table 174 PRC_TYPE_TESS_3D_COMPRESSED. To compute the compressed point mesh we need
   tolerance, point_array, edge_status_array, point_reference_array, reference_array_size,
   and point_is_a_reference */
int
prc_parse_tess_3d_compressed(prc_context *ctx, prc_bit_state *bit_state, prc_tess_3d_compressed **data_in, uint8_t debug_tess)
{
    prc_tess_3d_compressed *data;
    uint32_t k;
    int code;
    int has_left_right_data = 0;
    uint32_t number_ref_points = 0;
    uint8_t has_faces_as_stored;
    uint32_t on_face_count;

    data = *data_in = (prc_tess_3d_compressed *)prc_calloc(ctx, 1, sizeof(prc_tess_3d_compressed));
    if (data == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }

    /* We have already read the tag if we are here */
    data->tag = PRC_TYPE_TESS_3D_Compressed;

    data->is_calculated = prc_bitread_bit(ctx, bit_state);
    data->has_faces = prc_bitread_bit(ctx, bit_state);
    has_faces_as_stored = (uint8_t)data->has_faces;
    data->tolerance = prc_bitread_double(ctx, bit_state);

    data->origin_array.x = prc_bitread_float(ctx, bit_state);
    data->origin_array.y = prc_bitread_float(ctx, bit_state);
    data->origin_array.z = prc_bitread_float(ctx, bit_state);

#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("data->is_calculated = %d\n", data->is_calculated);
    DEBUG_LOG("data->has_faces = %d\n", data->has_faces);
    DEBUG_LOG("data->tolerance = %.17g\n", data->tolerance);
    DEBUG_LOG("data->origin_array.x = %lf\n", data->origin_array.x);
    DEBUG_LOG("data->origin_array.y = %lf\n", data->origin_array.y);
    DEBUG_LOG("data->origin_array.z = %lf\n", data->origin_array.z);
#endif

    data->point_array = (int32_t *)prc_bitread_compressed_integer_array(ctx, bit_state, &data->point_array_size);
    if (data->point_array == NULL && data->point_array_size != 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after point_array bit_position=%lld\n", (long long)bit_state->bit_position);

    /* edge_status_array (0 - no neighbour, 1 - has right neighbour, 2 - has left neighbour, 3 - has both) */
    data->edge_status_array = prc_bitread_character_array(ctx, bit_state, &data->edge_status_array_size,
                                                          2, true, 0);
    if (data->edge_status_array == NULL && data->edge_status_array_size != 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after edge_status_array bit_position=%lld\n", (long long)bit_state->bit_position);

#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("\nEdge status array\n");
    for (k = 0; k < data->edge_status_array_size; k++)
    {
#if MATLAB_DEBUG
        DEBUG_LOG("%d, ",data->edge_status_array[k]);
#else
        DEBUG_LOG("data->edge_status_array[%d] = %d\n", k, data->edge_status_array[k]);
#endif
    }
#endif

    /* Spec states data->face_number is derived from maximum value in triangle_face_array */
    data->triangle_face_array = (uint32_t *)prc_bitread_compressed_indice_array(ctx,
                                bit_state, &data->triangle_face_array_size, true, 0);
    if (data->triangle_face_array == NULL && data->triangle_face_array_size != 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }

    data->face_number = 0;
    DEBUG_LOG("\nTriangle face array\n");
    for (k = 0; k < data->triangle_face_array_size; k++)
    {
        if (data->face_number < data->triangle_face_array[k])
            data->face_number = data->triangle_face_array[k];
#if DEBUG_COMPRESSED_TESS
#if MATLAB_DEBUG
        DEBUG_LOG("%d, ",data->triangle_face_array[k]);
#else
        DEBUG_LOG("data->triangle_face_array[%d] = %d\n", k, data->triangle_face_array[k]);
#endif
#endif
    }
    /* face_number is still the largest face index here. Refuse it before one
       is added, so that 0xFFFFFFFF cannot wrap to 0 and pass. */
    if (data->face_number >= PRC_TESS_MAX_FACES)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "More faces than PRC_TESS_MAX_FACES in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_PARSE;
    }
    data->face_number += 1; /* Change this from a max index to a number of faces */
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("\ndata->face_number = %d\n", data->face_number);
#endif

    if (data->triangle_face_array == NULL && data->triangle_face_array_size != 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after triangle_face_array bit_position=%lld\n", (long long)bit_state->bit_position);

    data->reference_array_size = prc_bitread_uint32(ctx, bit_state);

    if (data->reference_array_size > 0)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->reference_array_size)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_PARSE;
        }
        data->points_is_reference_array = (uint8_t *)prc_calloc(ctx, data->reference_array_size, sizeof(uint8_t));
        if (data->points_is_reference_array == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }

#if DEBUG_COMPRESSED_TESS
        DEBUG_LOG("points_is_reference_array\n");
#endif
        for (k = 0; k < data->reference_array_size; k++)
        {
            data->points_is_reference_array[k] = prc_bitread_bit(ctx, bit_state);
            if (data->points_is_reference_array[k])
                number_ref_points++;
#if DEBUG_COMPRESSED_TESS
#if MATLAB_DEBUG
            DEBUG_LOG("%d, ",data->points_is_reference_array[k]);
#else
            DEBUG_LOG("data->points_is_reference_array[%d] = %d\n", k, data->points_is_reference_array[k]);
#endif
#endif
        }
    }
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after points_is_reference_array bit_position=%lld\n", (long long)bit_state->bit_position);

    /* This is just goofy to do this with this one particular data type. They refer to number_of_reference_points which
       seems to not be defined. */
    /* If the number of reference points is greater than 3 then the point_reference_array is compressed */
    /* HTML doc has < 3 but <= 3 seems to be uncompressed */
    data->point_reference_array = prc_bitread_compressed_indice_array(ctx, bit_state,
                        &data->point_reference_array_size, false, number_ref_points);
    if (data->point_reference_array == NULL && data->point_reference_array_size != 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after point_reference_array bit_position=%lld\n", (long long)bit_state->bit_position);
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("Point reference array\n");
    for (k = 0; k < data->point_reference_array_size; k++)
    {
#if MATLAB_DEBUG
        DEBUG_LOG("%d, ",data->point_reference_array[k]);
#else
        DEBUG_LOG("data->point_reference_array[%d] = %d\n", k, data->point_reference_array[k]);
#endif
    }
    DEBUG_LOG("\n");
#endif

    data->must_recalculate_normals = prc_bitread_bit(ctx, bit_state);
    if (data->must_recalculate_normals)
    {
        if (data->triangle_face_array_size > 0)
        {
            if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->triangle_face_array_size)))
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_PARSE;
            }
            data->normal_is_reversed = (uint8_t *)prc_calloc(ctx, data->triangle_face_array_size, sizeof(uint8_t));
            if (data->normal_is_reversed == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_MEMORY;
            }

            for (k = 0; k < data->triangle_face_array_size; k++)
            {
                data->normal_is_reversed[k] = prc_bitread_bit(ctx, bit_state);
            }
        }
        if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
            fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after normal_is_reversed bit_position=%lld\n", (long long)bit_state->bit_position);

#if DEBUG_COMPRESSED_TESS
        DEBUG_LOG("\nNormal is reversed array\n");
        for (k = 0; k < data->triangle_face_array_size; k++)
        {
        #if MATLAB_DEBUG
            DEBUG_LOG("%d, ",data->normal_is_reversed[k]);
        #else
            DEBUG_LOG("data->normal_is_reversed[%d] = %d\n", k, data->normal_is_reversed[k]);
        #endif
        }
#endif

        data->crease_angle = prc_bitread_double(ctx, bit_state);

        /* Put into radians */
        data->crease_angle = data->crease_angle * PRC_PI / 180.0;
        if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
            fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after crease_angle bit_position=%lld\n", (long long)bit_state->bit_position);
        data->normal_recalculation_flags = prc_bitread_uint8(ctx, bit_state);
        if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
            fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after normal_recalculation_flags bit_position=%lld\n", (long long)bit_state->bit_position);
    }
    else
    {   /* must_recalculate_normals false */
#if DEBUG_COMPRESSED_TESS
        DEBUG_LOG("Do not need to recalculate normals\n");
#endif

        data->normal_angle_number_of_bits = prc_bitread_uint8(ctx, bit_state);
        data->normal_binary_data_size = prc_bitread_uint32(ctx, bit_state);
        if (data->normal_binary_data_size > 0)
        {
            if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->normal_binary_data_size)))
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_PARSE;
            }
            data->normal_binary_data = (uint8_t *)prc_calloc(ctx, data->normal_binary_data_size, sizeof(uint8_t));
            if (data->normal_binary_data == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_MEMORY;
            }

            DEBUG_LOG("Normal binary data\n");
            for (k = 0; k < data->normal_binary_data_size; k++)
            {
                data->normal_binary_data[k] = prc_bitread_bit(ctx, bit_state);
#if DEBUG_COMPRESSED_TESS
#if MATLAB_DEBUG
                DEBUG_LOG("%d, ",data->normal_binary_data[k]);
#else
                DEBUG_LOG("data->normal_binary_data[%d] = 0x%x\n", k, data->normal_binary_data[k]);
#endif
#endif
            }
#if DEBUG_COMPRESSED_TESS
            DEBUG_LOG("\n");
#endif
        }

        /* Huffman encoded shortArray */
        data->normal_angle_array = prc_bitread_short_array(ctx, bit_state,
            &data->normal_angle_array_size, true, data->normal_angle_number_of_bits);
        if (data->normal_angle_array == NULL && data->normal_angle_array_size != 0)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }
#if DEBUG_COMPRESSED_TESS
        DEBUG_LOG("Normal angle array\n");
        for (k = 0; k < data->normal_angle_array_size; k++)
        {
#if MATLAB_DEBUG
            DEBUG_LOG("%d, ",data->normal_angle_array[k]);
#else
            DEBUG_LOG("data->normal_angle_array[%d] = %d\n", k, data->normal_angle_array[k]);
#endif
        }
#endif
        DEBUG_LOG("\n");

        data->has_faces = 1; /* Must be true if we have normal data like this */
        /* Spec not clear on the size of this array, I suspect data->face_number */
        if (!prc_bitread_count_fits(bit_state, (uint64_t)(data->face_number)))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_PARSE;
        }
        data->is_face_planar = (uint8_t *)prc_calloc(ctx, data->face_number, sizeof(uint8_t));
        if (data->is_face_planar == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < data->face_number; k++)
        {
            data->is_face_planar[k] = prc_bitread_bit(ctx, bit_state);
#if DEBUG_COMPRESSED_TESS
            DEBUG_LOG("data->is_face_planar[%d] = %d\n", k, data->is_face_planar[k]);
#endif
        }
    }

    data->is_point_color = prc_bitread_bit(ctx, bit_state);
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after is_point_color bit_position=%lld\n", (long long)bit_state->bit_position);
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("data->is_point_color = %d\n", data->is_point_color);
#endif
    /* is_point_color_on_face, is_multiple_line_attribute_on_face and
       face_has_texture have one entry per face when the file's has_faces is
       TRUE, but a single entry, standing for every face, when it is FALSE.
       has_faces is taken as stored, not as set to 1 above for the normal
       data. Measured (November 2026): on six-face cubes written both ways,
       Adobe Acrobat and PDF-XChange Editor draw the point colours only under
       this rule, and prc-db's Castle_of_Bouvignes_Belgium_landscape (65,804
       faces, has_faces FALSE) reads to its end only with a single entry; a
       pair of Acrobat test files on pdf-issues #833 (40 faces, has_faces
       FALSE) reads only with a single entry in the other two arrays.
       is_face_planar does not follow it: prc-db entities with has_faces
       FALSE need face_number entries there. */
    if (has_faces_as_stored || data->face_number == 0)
        on_face_count = data->face_number;
    else
        on_face_count = 1;

    if (data->is_point_color)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)on_face_count))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_PARSE;
        }
        data->is_point_color_on_face = (uint8_t *)prc_calloc(ctx, data->face_number, sizeof(uint8_t));
        if (data->is_point_color_on_face == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }

        for (k = 0; k < on_face_count; k++)
        {
            data->is_point_color_on_face[k] = prc_bitread_bit(ctx, bit_state);
        }
        for (; k < data->face_number; k++)
        {
            data->is_point_color_on_face[k] = data->is_point_color_on_face[0];
        }

        data->point_color_array = prc_bitread_character_array(ctx, bit_state,
                                        &data->point_color_array_size, 8, true, 0);
        if (data->point_color_array == NULL && data->point_color_array_size != 0)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }

        /* See table 173 for a description of the point color array. It has a special
           encoding telling if alpha is included. 5 characters are used for each
           vertex. First character says if alpha was included.  The next three are
           RGB the last one is alpha or should be ignored depending upon the first
           character */
        data->decoded_point_color_array_size = prc_decoded_point_color_count(data->point_color_array_size);
        data->decoded_point_color_array = (float *)prc_calloc(ctx,
            data->decoded_point_color_array_size, sizeof(float));
        if (data->decoded_point_color_array == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }
        uint32_t num_colors = data->point_color_array_size / 5;
        for (k = 0; k < num_colors; k++)
        {
            uint8_t alpha_included = data->point_color_array[k * 5];
            data->decoded_point_color_array[k * 4 + 0] = (float)data->point_color_array[k * 5 + 1] / 255.0f;
            data->decoded_point_color_array[k * 4 + 1] = (float)data->point_color_array[k * 5 + 2] / 255.0f;
            data->decoded_point_color_array[k * 4 + 2] = (float)data->point_color_array[k * 5 + 3] / 255.0f;
            if (alpha_included)
                data->decoded_point_color_array[k * 4 + 3] = (float)data->point_color_array[k * 5 + 4] / 255.0f;
            else
                data->decoded_point_color_array[k * 4 + 3] = 1.0f;
        }
    }
    else
    {
        data->decoded_point_color_array = NULL;
        data->decoded_point_color_array_size = 0;
    }

    data->is_multiple_line_attribute = prc_bitread_bit(ctx, bit_state);
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("data->is_multiple_line_attribute = %d\n", data->is_multiple_line_attribute);
#endif
    if (data->is_multiple_line_attribute)
    {
        if (!prc_bitread_count_fits(bit_state, (uint64_t)on_face_count))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_PARSE;
        }
        data->is_multiple_line_attribute_on_face = (uint8_t *)prc_calloc(ctx, data->face_number, sizeof(uint8_t));
        if (data->is_multiple_line_attribute_on_face == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }
        for (k = 0; k < on_face_count; k++)
        {
            data->is_multiple_line_attribute_on_face[k] = prc_bitread_bit(ctx, bit_state);
        }
        for (; k < data->face_number; k++)
        {
            data->is_multiple_line_attribute_on_face[k] = data->is_multiple_line_attribute_on_face[0];
        }
    }

    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after is_multiple_line_attribute bit_position=%lld\n", (long long)bit_state->bit_position);

    data->line_attribute_array = prc_bitread_short_array(ctx, bit_state, &data->line_attribute_array_size, true, 16);
    if (data->line_attribute_array == NULL && data->line_attribute_array_size != 0)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
        return PRC_ERROR_MEMORY;
    }
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("data->line_attribute_array_size = %u\n", data->line_attribute_array_size);
#endif
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after line_attribute_array bit_position=%lld\n", (long long)bit_state->bit_position);

    data->no_texture = prc_bitread_bit(ctx, bit_state);
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after no_texture bit_position=%lld\n", (long long)bit_state->bit_position);
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("data->no_texture = %d\n", data->no_texture);
#endif
    if (!data->no_texture)
    {
        /* Read in the texture data.  First the CompressedTextureParameter */
        data->texture_data = prc_parse_texture_data(ctx, bit_state);
        if (data->texture_data == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }

        data->all_faces_have_texture = prc_bitread_bit(ctx, bit_state);

        if (!data->all_faces_have_texture)
        {
            if (!prc_bitread_count_fits(bit_state, (uint64_t)on_face_count))
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Count larger than the rest of the section in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_PARSE;
            }
            data->face_has_texture = (uint8_t *)prc_calloc(ctx, data->face_number, sizeof(uint8_t));
            if (data->face_has_texture == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_MEMORY;
            }
            for (k = 0; k < on_face_count; k++)
            {
                data->face_has_texture[k] = prc_bitread_bit(ctx, bit_state);
            }
            for (; k < data->face_number; k++)
            {
                data->face_has_texture[k] = data->face_has_texture[0];
            }
        }
    }

    data->has_behaviors = prc_bitread_bit(ctx, bit_state);
    if (prc_diag_getenv("PRC_DIAG_TESS_FIELD_BITPOS") != NULL)
        fprintf(stderr, "PRC_DIAG_TESS_FIELD_BITPOS: after has_behaviors bit_position=%lld\n", (long long)bit_state->bit_position);
#if DEBUG_COMPRESSED_TESS
    DEBUG_LOG("data->has_behaviors = %d\n", data->has_behaviors);
#endif
    if (data->has_behaviors)
    {
        data->behaviors_array = prc_bitread_character_array(ctx, bit_state,
                                            &data->behaviors_array_size, 8, true,
                                            0);
        if (data->behaviors_array == NULL && data->behaviors_array_size != 0)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
            return PRC_ERROR_MEMORY;
        }
    }


    /* Lets see if there is ANY left right data in here */
    for (k = 0; k < data->edge_status_array_size; k++)
    {
        if (data->edge_status_array[k] != 0)
        {
            has_left_right_data = 1;
            break;
        }
    }

    if (data->point_array_size > 0)
    {
        /* Lets go ahead and get the vertices, the normals, the triangle vertex indices */
        /* Right now we are going to assume that if we have no left right data
           that we must compute the normals, as that is the only file that I have
           that is that case */
        code = prc_decode_compressed_tess(ctx, data, debug_tess);
        if (code != 0)
            return code;

        /* Smooth recalculated normals across edges below the crease angle.
           Point colours stay on their corners: this only replaces the
           normals and their indices. */
        if (data->must_recalculate_normals)
        {
            code = prc_compressed_tess_apply_crease_angle(ctx, data);
            if (code != 0)
                return code;
        }

        /* Lets compute edges for this tessellation. These are computed by
          looking at the triangle normals and those that are greater than a
          particular theshold will define a line */
        code = prc_compute_edges_compressed_tess(ctx, data);
        if (code != 0)
            return code;

        /* If we have texture coordinates for the vertices, then copy them over now */
        if (!data->no_texture && data->texture_data->texture_parameters != NULL)
        {
            data->uv_coordinates_3d = (float *)prc_calloc(ctx,
                data->texture_data->texture_parameters_size, sizeof(float));
            if (data->uv_coordinates_3d == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_parse_tess_3d_compressed\n");
                return PRC_ERROR_MEMORY;
            }
            memcpy(data->uv_coordinates_3d, data->texture_data->texture_parameters,
                data->texture_data->texture_parameters_size * sizeof(float));
        }
        return code;
    }
    else
    {
        /* We have no vertices so we should skip this face. That is handled
           later during the API processing */
        return 0;
    }
}

/* Section 8.8.2 PRC_TYPE_TESS Abstract type */
int
prc_parse_tess(prc_context *ctx, prc_bit_state *bit_state, prc_tess *data, uint8_t debug_tess)
{
    int code = 0;

    data->tess_type = prc_bitread_uint32(ctx, bit_state);

    switch (data->tess_type)
    {
    case PRC_TYPE_TESS_3D:
        code = prc_parse_tess_3d(ctx, bit_state, &data->tess_3d);
        break;
    case PRC_TYPE_TESS_3D_Compressed:
        code = prc_parse_tess_3d_compressed(ctx, bit_state, &data->tess_3d_compressed, debug_tess);
        break;
    case PRC_TYPE_TESS_3D_Wire:
        code = prc_parse_tess_3d_wire(ctx, bit_state, &data->tess_3d_wire);
        break;
    case PRC_TYPE_TESS_MarkUp:
        code = prc_parse_tess_markup(ctx, bit_state, &data->tess_markup);
        break;
    default:
        prc_error(ctx, PRC_ERROR_PARSE, "Unknown Tessellation type\n");
        return PRC_ERROR_PARSE;
    }
    return code;
}
