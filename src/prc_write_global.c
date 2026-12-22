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

#include <string.h>
#include "prc_write_global.h"
#include "prc_data.h"
#include "prc_write_file_structure.h"

int
prc_write_global_tables_init(prc_context *ctx, prc_write_global_tables *tables)
{
    if (ctx == NULL || tables == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_global_tables_init: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }
    memset(tables, 0, sizeof(*tables));
    return 0;
}

void
prc_write_global_tables_free(prc_context *ctx, prc_write_global_tables *tables)
{
    if (tables == NULL)
        return;
    if (tables->colors != NULL) prc_free(ctx, tables->colors);
    if (tables->materials != NULL) prc_free(ctx, tables->materials);
    if (tables->pictures != NULL) prc_free(ctx, tables->pictures);
    if (tables->styles != NULL) prc_free(ctx, tables->styles);
    if (tables->line_patterns != NULL)
    {
        uint32_t k;

        for (k = 0; k < tables->line_pattern_count; k++)
            if (tables->line_patterns[k].lengths != NULL)
                prc_free(ctx, tables->line_patterns[k].lengths);
        prc_free(ctx, tables->line_patterns);
    }
    if (tables->texture_definitions != NULL)
    {
        uint32_t k;

        for (k = 0; k < tables->texture_definition_count; k++)
        {
            prc_graph_texture_definition *d = &tables->texture_definitions[k];

            if (d->texture_mapping_attributes_intensities != NULL)
                prc_free(ctx, d->texture_mapping_attributes_intensities);
            if (d->texture_mapping_attributes_components != NULL)
                prc_free(ctx, d->texture_mapping_attributes_components);
        }
        prc_free(ctx, tables->texture_definitions);
    }
    if (tables->files != NULL)
    {
        uint32_t k;

        /* The tables own each blob's bytes: prc_write_picture_add copies the
           caller's pixels in, so the caller is free to release its own copy
           as soon as it returns. */
        for (k = 0; k < tables->file_count; k++)
            if (tables->files[k].data != NULL)
                prc_free(ctx, (void *)tables->files[k].data);
        prc_free(ctx, tables->files);
    }
    memset(tables, 0, sizeof(*tables));
}

/* Doubles capacity (starting at 4) for one of the four table arrays. Only
   grows when count has caught up to cap, so callers just check-and-append. */
static int
prc_write_global_array_grow(prc_context *ctx, void **arr, uint32_t *cap, uint32_t count, size_t elem_size)
{
    uint32_t new_cap;
    void *new_arr;

    if (count < *cap)
        return 0;

    new_cap = (*cap == 0) ? 4u : (*cap * 2u);
    new_arr = prc_realloc(ctx, *arr, (size_t)new_cap * elem_size);
    if (new_arr == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_write_global_tables\n");
        return -1;
    }
    *arr = new_arr;
    *cap = new_cap;
    return 0;
}

/* Adds a colour, deduplicating, and returns the 1-biased index that every
   colour-referencing field expects. 0 means failure.

   The index counts DOUBLES, not colour entries: the Nth colour is index
   N*3+1, because the array is addressed by its individual components. The
   specification describes these fields as "an index into the RGB array",
   which reads as an entry index and is what this function used to return --
   real readers divide by three. Our own does, in prc_style_api.c:

       color_index = (graph_material.biased_ambient_index - 1) / 3;

   The entry-index form was harmless while only one real colour existed, since
   entry 0 is index 1 either way, which is why it survived until per-item
   materials added a second. Reported against the specification's wording as
   pdf-association/pdf-issues#816. */
uint32_t
prc_write_color_add(prc_context *ctx, prc_write_global_tables *tables, const prc_rgb_color *color)
{
    uint32_t i;

    if (ctx == NULL || tables == NULL || color == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_color_add: invalid arguments\n");
        return 0;
    }

    for (i = 0; i < tables->color_count; i++)
    {
        if (tables->colors[i].red == color->red &&
            tables->colors[i].green == color->green &&
            tables->colors[i].blue == color->blue)
            return i * 3 + 1;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->colors, &tables->color_cap,
            tables->color_count, sizeof(prc_rgb_color)) != 0)
        return 0;

    tables->colors[tables->color_count] = *color;
    tables->color_count++;
    return (tables->color_count - 1) * 3 + 1;
}

static int
prc_write_material_equal(const prc_graph_material *a, const prc_graph_material *b)
{
    if (a->tag != b->tag)
        return 0;
    if (a->tag == PRC_TYPE_GRAPH_Material)
    {
        return a->biased_ambient_index == b->biased_ambient_index &&
               a->biased_diffuse_index == b->biased_diffuse_index &&
               a->biased_emissive_index == b->biased_emissive_index &&
               a->biased_specular_index == b->biased_specular_index &&
               a->shininess == b->shininess &&
               a->ambient_alpha == b->ambient_alpha &&
               a->diffuse_alpha == b->diffuse_alpha &&
               a->emissive_alpha == b->emissive_alpha &&
               a->specular_alpha == b->specular_alpha;
    }
    return a->biased_material_generic_index == b->biased_material_generic_index &&
           a->biased_texture_definition_index == b->biased_texture_definition_index &&
           a->biased_next_texture_index == b->biased_next_texture_index &&
           a->biased_uv_coordinates_index == b->biased_uv_coordinates_index;
}

uint32_t
prc_write_material_add(prc_context *ctx, prc_write_global_tables *tables, const prc_graph_material *material)
{
    uint32_t i;

    if (ctx == NULL || tables == NULL || material == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_material_add: invalid arguments\n");
        return 0;
    }
    if (material->tag != PRC_TYPE_GRAPH_Material && material->tag != PRC_TYPE_GRAPH_TextureApplication)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_material_add: unknown material tag\n");
        return 0;
    }

    for (i = 0; i < tables->material_count; i++)
    {
        if (prc_write_material_equal(&tables->materials[i], material))
            return i + 1;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->materials, &tables->material_cap,
            tables->material_count, sizeof(prc_graph_material)) != 0)
        return 0;

    tables->materials[tables->material_count] = *material;
    tables->material_count++;
    return tables->material_count;
}

static int
prc_write_style_equal(const prc_graph_style *a, const prc_graph_style *b)
{
    if (a->is_material != b->is_material)
        return 0;
    if (a->biased_color_index != b->biased_color_index)
        return 0;
    if (a->is_transparency != b->is_transparency)
        return 0;
    if (a->is_transparency && a->transparency != b->transparency)
        return 0;
    if (a->is_rendering_parameters != b->is_rendering_parameters)
        return 0;
    if (a->is_rendering_parameters && a->rendering_parameters != b->rendering_parameters)
        return 0;
    if (a->biased_pattern_index != b->biased_pattern_index)
        return 0;
    return 1;
}

uint32_t
prc_write_style_add(prc_context *ctx, prc_write_global_tables *tables, const prc_graph_style *style)
{
    uint32_t i;
    prc_graph_style entry;

    if (ctx == NULL || tables == NULL || style == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_style_add: invalid arguments\n");
        return 0;
    }

    for (i = 0; i < tables->style_count; i++)
    {
        if (prc_write_style_equal(&tables->styles[i], style))
            return i + 1;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->styles, &tables->style_cap,
            tables->style_count, sizeof(prc_graph_style)) != 0)
        return 0;

    entry = *style;
    entry.tag = PRC_TYPE_GRAPH_Style;
    tables->styles[tables->style_count] = entry;
    tables->style_count++;
    return tables->style_count;
}

uint32_t
prc_write_line_pattern_add(prc_context *ctx, prc_write_global_tables *tables, const double *lengths, uint32_t count)
{
    uint32_t i, k;
    prc_graph_line_pattern *entry;

    if (ctx == NULL || tables == NULL || lengths == NULL || count < 2)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_line_pattern_add: invalid arguments\n");
        return 0;
    }

    for (i = 0; i < tables->line_pattern_count; i++)
    {
        const prc_graph_line_pattern *p = &tables->line_patterns[i];

        if (p->number_of_elements != count)
            continue;
        for (k = 0; k < count && p->lengths[k] == lengths[k]; k++)
            ;
        if (k == count)
            return i + 1;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->line_patterns, &tables->line_pattern_cap,
            tables->line_pattern_count, sizeof(prc_graph_line_pattern)) != 0)
        return 0;

    entry = &tables->line_patterns[tables->line_pattern_count];
    memset(entry, 0, sizeof(*entry));
    entry->tag = PRC_TYPE_GRAPH_LinePattern;
    entry->number_of_elements = count;
    entry->lengths = (double *)prc_malloc(ctx, sizeof(double) * count);
    if (entry->lengths == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "prc_write_line_pattern_add: allocation error\n");
        return 0;
    }
    memcpy(entry->lengths, lengths, sizeof(double) * count);
    entry->start_offset = 0.0;
    entry->scale = 0;
    tables->line_pattern_count++;
    return tables->line_pattern_count;
}

uint32_t
prc_write_line_stipple_style_add(prc_context *ctx, prc_write_global_tables *tables, const double *lengths,
    uint32_t count)
{
    prc_graph_style style;
    uint32_t pattern = prc_write_line_pattern_add(ctx, tables, lengths, count);

    if (pattern == 0)
        return 0;
    memset(&style, 0, sizeof(style));
    style.line_width = 1.0;
    style.biased_pattern_index = pattern;
    return prc_write_style_add(ctx, tables, &style);
}

/* Table 93's PNG signature + IHDR chunk: 8-byte magic, 4-byte chunk length,
   4-byte "IHDR" type, then width/height as big-endian uint32 (bytes 16-23). */
static int
prc_write_parse_png_dims(const uint8_t *data, size_t size, uint32_t *width, uint32_t *height)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };

    if (data == NULL || size < 24)
        return -1;
    if (memcmp(data, sig, 8) != 0)
        return -1;
    if (memcmp(data + 12, "IHDR", 4) != 0)
        return -1;

    *width  = ((uint32_t)data[16] << 24) | ((uint32_t)data[17] << 16) |
              ((uint32_t)data[18] << 8)  |  (uint32_t)data[19];
    *height = ((uint32_t)data[20] << 24) | ((uint32_t)data[21] << 16) |
              ((uint32_t)data[22] << 8)  |  (uint32_t)data[23];
    return 0;
}

/* Minimal JPEG marker scanner: validates the SOI marker, then walks marker
   segments looking for a SOFn (baseline/progressive/etc, excluding DHT/JPG/
   DAC which share the 0xC4/0xC8/0xCC codes in the same range) to read its
   precision/height/width triple. Does not attempt to decode entropy data. */
static int
prc_write_parse_jpeg_dims(const uint8_t *data, size_t size, uint32_t *width, uint32_t *height)
{
    size_t pos;

    if (data == NULL || size < 4 || data[0] != 0xFF || data[1] != 0xD8)
        return -1;

    pos = 2;
    while (pos < size)
    {
        uint32_t seg_len;
        uint8_t marker;

        if (data[pos] != 0xFF)
        {
            pos++;
            continue;
        }
        while (pos < size && data[pos] == 0xFF)
            pos++;
        if (pos >= size)
            break;
        marker = data[pos];
        pos++;

        if (marker == 0xD8 || marker == 0xD9)
            continue;
        if (marker >= 0xD0 && marker <= 0xD7)
            continue;

        if (pos + 2 > size)
            break;
        seg_len = ((uint32_t)data[pos] << 8) | data[pos + 1];
        if (seg_len < 2 || pos + seg_len > size)
            break;

        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
        {
            if (pos + 7 > size)
                return -1;
            *height = ((uint32_t)data[pos + 3] << 8) | data[pos + 4];
            *width  = ((uint32_t)data[pos + 5] << 8) | data[pos + 6];
            return 0;
        }

        pos += seg_len;
    }
    return -1;
}

/* Copies `size` bytes into the embedded-file table and returns the 1-biased
   index a prc_graph_picture's biased_uncompressed_file_index takes. 0 on
   failure.

   These blobs live in the FILE-STRUCTURE HEADER, not the globals section --
   see prc_write_file_structure.h. They carry no type tag: what the bytes are
   is established only by the picture entity that points at them. */
uint32_t
prc_write_embedded_file_add(prc_context *ctx, prc_write_global_tables *tables,
    const uint8_t *data, uint32_t size)
{
    uint8_t *copy;

    if (ctx == NULL || tables == NULL || data == NULL || size == 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_embedded_file_add: invalid arguments\n");
        return 0;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->files, &tables->file_cap,
            tables->file_count, sizeof(prc_write_embedded_file)) != 0)
        return 0;

    copy = (uint8_t *)prc_malloc(ctx, size);
    if (copy == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_write_embedded_file_add\n");
        return 0;
    }
    memcpy(copy, data, size);

    tables->files[tables->file_count].data = copy;
    tables->files[tables->file_count].size = size;
    tables->file_count++;
    return tables->file_count;
}

/* prc_cart_transformation (the inverse of prc_parse_cart_trans). `name`
   selects which payload follows, so the two must agree exactly: writing a
   name whose payload does not match leaves the reader consuming the wrong
   number of doubles and everything after it is noise.

   Only the forms a texture placement needs are written. Mirror and the
   rotation pair are readable by the parser but have no meaning for a 2D
   texture transform, and a name the parser does not know is a hard parse
   error rather than a skip, so anything else is refused here. */
static int
prc_write_cart_trans(prc_context *ctx, prc_bit_write_state *s,
    const prc_cart_transformation *t)
{
    if (prc_bitwrite_uint32(ctx, s, t->name) != 0) return -1;

    switch (t->name)
    {
    case PRC_TRANSFORMATION_Identity:
        break;                                  /* no payload */

    case PRC_TRANSFORMATION_Translate:
        if (prc_bitwrite_double(ctx, s, t->transform.translation.x) != 0) return -1;
        if (prc_bitwrite_double(ctx, s, t->transform.translation.y) != 0) return -1;
        if (prc_bitwrite_double(ctx, s, t->transform.translation.z) != 0) return -1;
        break;

    case PRC_TRANSFORMATION_Scale:
        if (prc_bitwrite_double(ctx, s, t->transform.scale) != 0) return -1;
        break;

    case PRC_TRANSFORMATION_NonUniformScale:
        if (prc_bitwrite_double(ctx, s, t->transform.non_uniform_scale.x) != 0) return -1;
        if (prc_bitwrite_double(ctx, s, t->transform.non_uniform_scale.y) != 0) return -1;
        if (prc_bitwrite_double(ctx, s, t->transform.non_uniform_scale.z) != 0) return -1;
        break;

    default:
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_cart_trans: only identity, translate, scale and "
            "non-uniform scale are written\n");
        return -1;
    }
    return 0;
}

/* Writes a PRC_TYPE_GRAPH_TextureTransformation, in the order
   prc_parse_texture_trans and prc_parse_cartesian_transformation_2d read it.

   That reader takes the 2D transformation's optional fields in a different
   order from the 2D Transformation table (rotation and scale before the
   non-orthogonal matrix, uniform scale before non-uniform). The difference
   cannot show here: prc_write_texture_definition_add accepts only translate
   and one of the two scales, and for those both orders are translation, then
   the scale. */
static int
prc_write_texture_transformation(prc_context *ctx, prc_bit_write_state *s,
    const prc_graph_texture_transformation *t)
{
    const prc_cartesian_trans_2d *c = &t->transform;

    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_GRAPH_TextureTransformation) != 0) return -1;
    if (prc_bitwrite_bit(ctx, s, t->invert_s ? 1 : 0) != 0) return -1;
    if (prc_bitwrite_bit(ctx, s, t->invert_t ? 1 : 0) != 0) return -1;
    if (prc_bitwrite_bit(ctx, s, t->transform_2d ? 1 : 0) != 0) return -1;
    if (prc_bitwrite_uint8(ctx, s, c->behavior) != 0) return -1;
    if (c->behavior & PRC_TRANSFORMATION_Translate)
    {
        if (prc_bitwrite_double(ctx, s, c->translation.x) != 0) return -1;
        if (prc_bitwrite_double(ctx, s, c->translation.y) != 0) return -1;
    }
    if (c->behavior & PRC_TRANSFORMATION_Scale)
        if (prc_bitwrite_double(ctx, s, c->scale) != 0) return -1;
    if (c->behavior & PRC_TRANSFORMATION_NonUniformScale)
    {
        if (prc_bitwrite_double(ctx, s, c->non_uniform_scale.x) != 0) return -1;
        if (prc_bitwrite_double(ctx, s, c->non_uniform_scale.y) != 0) return -1;
    }
    return 0;
}

/* Adds a texture definition (Table 96) binding a picture to UV sampling, and
   returns the 1-biased index a PRC_TYPE_GRAPH_TextureApplication's
   biased_texture_definition_index takes. 0 on failure.

   Only the form a plain diffuse texture needs is written, plus an optional
   placement transformation. The record has a long tail -- mapping attribute
   intensity and component arrays, blend functions, an alpha test -- and every
   one of those is emitted in its benign, empty form. Anything richer is
   refused rather than half-written, for the reason the fan and strip
   refusals give: a file we cannot read back is worse than an error.

   Field values, and why each:

     texture_dimension        2, a 2D image.
     texture_mapping_type     3D_tess. The UVs come from the tessellation's
                              texture coordinates, which this writer has
                              emitted since #99; the alternatives ask the
                              reader to synthesise them. This field named
                              retrieve_UV until the enumerators were rebased
                              to their table values: the constant then carried
                              the value 3, so the bytes said "use the mapping
                              operator" where this paragraph says the
                              coordinates are already there. The name
                              describing parametric UVs and the value meaning
                              an operator were both wrong for the stated
                              intent, which is the stored coordinates.
     texture_mapping_operator unknown. The operators are projections --
                              planar, cylindrical, spherical, cubic -- used
                              when coordinates must be generated. With UVs
                              supplied there is nothing to project. Not
                              written at all now: the operator is on the wire
                              only for the mapping type that names one.
     texture_mapping_attributes  0 -- see below. A layer's kind is set
                              afterwards, by
                              prc_write_texture_definition_set_attribute.
     texture_function         the caller's: modulate or replace. Modulate,
                              the standard diffuse behaviour and the API's
                              default, multiplies the underlying colour by
                              the image; replace shows the image alone. Blend
                              and decal are refused. The byte changed with
                              the rebasing: the constant used to carry 2,
                              which the table assigns to Replace, so every
                              textured file this writer produced asked for the
                              object colour to be replaced where this line
                              says multiplied. Acrobat follows the field:
                              modulate tints the image by the material
                              colour and replace shows it unaltered.
     blend_src_rgb/alpha      0, which suppresses the blend_des_* fields
                              entirely: the reader only reads each
                              destination when its source is non-zero.
     texture_application_mode combine, with no alpha bit set -- a non-zero
                              alpha bit would make the reader expect two more
                              fields. See below.
     wrapping mode s/t        the caller's, repeat by default -- see below.
     texture transformation   the caller's, or none -- see below. */
static int
prc_write_wrap_is_written(PRC_texture_wrapping_mode_t mode)
{
    return mode == PRC_texture_wrapping_repeat ||
           mode == PRC_texture_wrapping_clamp_to_border;
}

/* The forms of texture transformation that are written: translate, and one of
   uniform or per-axis scale, with neither axis inverted. That is every form
   the public collection uses -- of 99 texture transformations in 7 files, 83
   are the identity and the rest combine exactly these -- so nothing else has
   a real file to be checked against. */
static int
prc_write_uv_transform_is_written(const prc_graph_texture_transformation *t)
{
    uint8_t b = t->transform.behavior;

    if (t->invert_s || t->invert_t || !t->transform_2d)
        return 0;
    if (b & ~(PRC_TRANSFORMATION_Translate | PRC_TRANSFORMATION_Scale |
              PRC_TRANSFORMATION_NonUniformScale))
        return 0;
    if ((b & PRC_TRANSFORMATION_Scale) && (b & PRC_TRANSFORMATION_NonUniformScale))
        return 0;
    return 1;
}

uint32_t
prc_write_texture_definition_add(prc_context *ctx, prc_write_global_tables *tables,
    uint32_t biased_picture_index, PRC_texture_function_t function,
    PRC_texture_wrapping_mode_t wrap_s, PRC_texture_wrapping_mode_t wrap_t,
    const prc_graph_texture_transformation *uv_transform,
    const prc_cart_transformation *transformation)
{
    prc_graph_texture_definition entry;

    if (ctx == NULL || tables == NULL || biased_picture_index == 0)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_add: invalid arguments\n");
        return 0;
    }
    if (biased_picture_index > tables->picture_count)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_add: picture index past the end of the table\n");
        return 0;
    }
    /* Blend needs the blend_src/dst fields, which the format marks reserved
       for future use, and decal appears in no file of the public collection,
       so neither has a reference to be checked against. */
    if (function != PRC_texture_function_modulate &&
        function != PRC_texture_function_replace)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_add: only modulate and replace are written\n");
        return 0;
    }
    /* Only repeat and clamp to border are written. Application choose (0)
       gives the caller nothing predictable, and the format does not say how
       plain clamp (3) differs from the other clamps. Clamp to edge (4) and
       mirrored repeat (5) were tried: Acrobat showed them as clamp to border
       and as repeat. */
    if (!prc_write_wrap_is_written(wrap_s) || !prc_write_wrap_is_written(wrap_t))
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_add: only repeat and clamp to border "
            "are written\n");
        return 0;
    }
    if (uv_transform != NULL && !prc_write_uv_transform_is_written(uv_transform))
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_add: only translate and scale are "
            "written in a texture transformation\n");
        return 0;
    }
    /* A placement transformation rides with the mapping operator, and the
       mapping type written below does not carry one, so the record has no slot
       to put it in. Refused rather than accepted and dropped, on the same rule
       as the rest of this writer: a caller that asked for a placement and did
       not get one is worse served by silence than by an error. Both callers in
       the tree pass NULL. */
    if (transformation != NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_add: a texture placement transformation "
            "needs the mapping-operator type, which this writer does not emit\n");
        return 0;
    }

    memset(&entry, 0, sizeof(entry));
    entry.tag = PRC_TYPE_GRAPH_TextureDefinition;
    entry.biased_picture_index = biased_picture_index;
    entry.texture_dimension = 2;
    entry.texture_mapping_type = PRC_texture_mapping_3D_tess;
    entry.texture_mapping_operator = PRC_texture_mapping_operator_unknown;
    /* Zero, with both attribute arrays empty. The field says what the texture
       does -- diffuse, opacity, reflection and so on
       (07-base-entities.adoc:1174-1188) -- and the red/green/blue/alpha mask
       is the separate components array. Measured across four independent
       producers in prc-db -- vis5d, Voxler, a welding-robot animation and a
       PDF3D export -- every plain diffuse texture writes 0 here, and readers
       take 0 as diffuse. The files that chain layers (Adobe's Shoe,
       Carburetor and Engine samples) mark every definition, diffuse
       included; prc_write_texture_definition_set_attribute does that for an
       item with layers. */
    entry.texture_mapping_attributes = 0;
    entry.texture_function = function;
    entry.blend_src_rgb = 0;
    entry.blend_src_alpha = 0;
    /* combine. Three of the four reference producers write 4 and the fourth
       writes 0; 4 is taken as the convention. Neither value sets the alpha
       bit, so no alpha-test fields follow either way. */
    entry.texture_application_mode = PRC_texture_application_combine;
    /* The caller's wrap mode on each axis, repeat by default. texture_dimension
       is 2, so s and t are written and r is not.

       The byte here is unchanged; only the name is. This read
       application_choose, and the note with it said that was "what all four
       reference producers write -- not repeat". The measurement was of the
       wire, and the wire value measured was 1; the enumerator that then
       carried 1 was called application_choose, so the conclusion came out
       inverted. The table assigns 1 to Repeat and 0 to letting the
       application choose. Re-censused across 1,210 texture definitions in the
       public collection: 1,061 write 1 on both axes, 73 write 0, 67 write 1
       and 0, 7 write 2 and 2 write 4. Repeat is the convention, which is what
       this writer has been emitting all along under the other name, and what
       a caller who leaves the wrap fields at 0 still gets. None of the 1,210
       writes 3 or 5. */
    entry.texture_wrapping_mode_s = wrap_s;
    entry.texture_wrapping_mode_t = wrap_t;

    /* has_transformation stays 0 from the memset. A non-NULL transformation is
       refused above, so there is nothing to copy in here.

       The texture transformation is a different field: it acts on the stored
       texture coordinates themselves, so it needs no mapping operator and is
       written whatever the mapping type. */
    if (uv_transform != NULL)
    {
        entry.has_texture_transformation = 1;
        entry.texture_transformation = *uv_transform;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->texture_definitions,
            &tables->texture_definition_cap, tables->texture_definition_count,
            sizeof(prc_graph_texture_definition)) != 0)
        return 0;

    tables->texture_definitions[tables->texture_definition_count] = entry;
    tables->texture_definition_count++;
    return tables->texture_definition_count;
}

int
prc_write_texture_definition_set_attribute(prc_context *ctx, prc_write_global_tables *tables,
    uint32_t biased_definition, PRC_texture_mapping_attributes_t attribute, double intensity,
    PRC_texture_mapping_components_t components)
{
    prc_graph_texture_definition *d;

    if (ctx == NULL || tables == NULL || biased_definition == 0 ||
        biased_definition > tables->texture_definition_count ||
        !(intensity >= 0.0 && intensity <= 1.0))
    {
        prc_error(ctx, PRC_ERROR_INTERNAL,
            "prc_write_texture_definition_set_attribute: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }
    d = &tables->texture_definitions[biased_definition - 1];
    if (d->texture_mapping_attributes_intensities == NULL)
        d->texture_mapping_attributes_intensities = (double *)prc_malloc(ctx, sizeof(double));
    if (d->texture_mapping_attributes_components == NULL)
        d->texture_mapping_attributes_components = (uint8_t *)prc_malloc(ctx, sizeof(uint8_t));
    if (d->texture_mapping_attributes_intensities == NULL ||
        d->texture_mapping_attributes_components == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY,
            "Allocation error in prc_write_texture_definition_set_attribute\n");
        return PRC_ERROR_MEMORY;
    }
    d->texture_mapping_attributes = attribute;
    d->number_texture_mapping_attributes_intensities = 1;
    d->texture_mapping_attributes_intensities[0] = intensity;
    d->number_of_texture_mapping_attributes_components = 1;
    d->texture_mapping_attributes_components[0] = (uint8_t)components;
    return 0;
}

/* Returns the 1-biased index of a picture already in the table with the same
   format, the same dimensions for the raw formats, and the same stored bytes,
   or 0 if there is none. blob and blob_size are what the new picture would
   store. */
static uint32_t
prc_write_picture_find(const prc_write_global_tables *tables, prc_picture_data_format_t format,
    uint32_t width, uint32_t height, const uint8_t *blob, size_t blob_size)
{
    uint32_t k;

    for (k = 0; k < tables->picture_count; k++)
    {
        const prc_graph_picture *p = &tables->pictures[k];
        const prc_write_embedded_file *f;

        if (p->format != format || p->biased_uncompressed_file_index == 0 ||
            p->biased_uncompressed_file_index > tables->file_count)
            continue;
        /* PNG and JPEG store 0 for both dimensions (see below), and their
           bytes carry their own, so for them the bytes decide. */
        if ((format == KEPRCPicture_BITMAP_RGB_BYTE || format == KEPRCPicture_BITMAP_RGBA_BYTE) &&
            (p->pixel_width != width || p->pixel_height != height))
            continue;
        f = &tables->files[p->biased_uncompressed_file_index - 1];
        if (f->size == blob_size && memcmp(f->data, blob, blob_size) == 0)
            return k + 1;
    }
    return 0;
}

uint32_t
prc_write_picture_add(prc_context *ctx, prc_write_global_tables *tables, const prc_write_picture *picture)
{
    prc_graph_picture entry;
    uint32_t width = 0, height = 0;

    if (ctx == NULL || tables == NULL || picture == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_picture_add: invalid arguments\n");
        return 0;
    }

    memset(&entry, 0, sizeof(entry));
    entry.tag = PRC_TYPE_GRAPH_Picture;

    switch (picture->format)
    {
    case PRC_WRITE_PIX_RGB:
        if (picture->data == NULL || picture->width == 0 || picture->height == 0 ||
            picture->data_size < (size_t)picture->width * picture->height * 3)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_picture_add: invalid RGB picture\n");
            return 0;
        }
        entry.format = KEPRCPicture_BITMAP_RGB_BYTE;
        width = picture->width;
        height = picture->height;
        entry.num_elements_per_pixel = 3;
        break;

    case PRC_WRITE_PIX_RGBA:
        if (picture->data == NULL || picture->width == 0 || picture->height == 0 ||
            picture->data_size < (size_t)picture->width * picture->height * 4)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_picture_add: invalid RGBA picture\n");
            return 0;
        }
        entry.format = KEPRCPicture_BITMAP_RGBA_BYTE;
        width = picture->width;
        height = picture->height;
        entry.num_elements_per_pixel = 4;
        break;

    case PRC_WRITE_PIX_PNG:
        if (prc_write_parse_png_dims(picture->data, picture->data_size, &width, &height) != 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "prc_write_picture_add: invalid PNG data\n");
            return 0;
        }
        entry.format = KEPRCPicture_PNG;
        break;

    case PRC_WRITE_PIX_JPEG:
        if (prc_write_parse_jpeg_dims(picture->data, picture->data_size, &width, &height) != 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "prc_write_picture_add: invalid JPEG data\n");
            return 0;
        }
        entry.format = KEPRCPicture_JPG;
        break;

    default:
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_picture_add: unknown pixel format\n");
        return 0;
    }

    /* Table 93 stores only format and dimensions here; the bytes go into the
       file-structure header's embedded-file table and are reached through
       this index. A picture written with index 0 has no image behind it --
       which is what this function did before, so every picture it produced
       was metadata pointing at nothing. */
    {
        size_t blob_size;

        switch (picture->format)
        {
        case PRC_WRITE_PIX_RGB:
            blob_size = (size_t)width * height * 3;
            break;
        case PRC_WRITE_PIX_RGBA:
            blob_size = (size_t)width * height * 4;
            break;
        default:
            /* PNG/JPEG: the encoded file, verbatim. Dimensions were parsed
               out of it above but the bytes are stored whole. */
            blob_size = picture->data_size;
            break;
        }

        /* The raw formats are validated above as data_size >= w*h*n, so a
           caller may hand over a larger buffer; store only the pixels the
           dimensions describe rather than whatever else is in it. */
        if (blob_size == 0 || blob_size > 0xFFFFFFFFu)
        {
            prc_error(ctx, PRC_ERROR_INTERNAL,
                "prc_write_picture_add: image is empty or too large to address\n");
            return 0;
        }

        /* The caller gives raw pixels top row first, as a PNG holds them. The
           file stores raw rows bottom first: Adobe Acrobat draws the first
           stored row of a raw picture where it draws the last row of a PNG.
           So the rows are reversed into a copy, which is what is matched and
           stored below. */
        const uint8_t *blob = picture->data;
        uint8_t *reversed = NULL;

        if (picture->format == PRC_WRITE_PIX_RGB || picture->format == PRC_WRITE_PIX_RGBA)
        {
            size_t row_bytes = blob_size / height;
            uint32_t r;

            reversed = (uint8_t *)prc_malloc(ctx, blob_size);
            if (reversed == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "prc_write_picture_add: out of memory\n");
                return 0;
            }
            for (r = 0; r < height; r++)
                memcpy(reversed + (size_t)r * row_bytes,
                       picture->data + (size_t)(height - 1 - r) * row_bytes, row_bytes);
            blob = reversed;
        }

        /* The format table describes every raw format as "flate-formatted pixel
           data", so the pixels are stored as a zlib stream. Real files do both:
           some store the pixels as they are, and the reader accepts either. */
        if (reversed != NULL)
        {
            uint8_t *wrapped = NULL;
            size_t wrapped_size = 0;

            if (prc_write_deflate(ctx, reversed, blob_size, &wrapped, &wrapped_size) != 0)
            {
                prc_free(ctx, reversed);
                return 0;
            }
            if (wrapped_size > 0xFFFFFFFFu)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL,
                    "prc_write_picture_add: compressed image too large to address\n");
                prc_free(ctx, wrapped);
                prc_free(ctx, reversed);
                return 0;
            }
            prc_free(ctx, reversed);
            reversed = wrapped;
            blob = wrapped;
            blob_size = wrapped_size;
        }

        /* An image already in the table is not stored again. Every textured
           item used to bring its own copy, so a model whose parts all share
           one texture carried the same image once per part. Matching is by
           content, so callers need do nothing to share: the same bytes give
           the same picture, and the items' texture definitions all point at
           it. */
        {
            uint32_t existing = prc_write_picture_find(tables, entry.format,
                width, height, blob, blob_size);
            if (existing != 0)
            {
                prc_free(ctx, reversed);
                return existing;
            }
        }

        entry.biased_uncompressed_file_index =
            prc_write_embedded_file_add(ctx, tables, blob, (uint32_t)blob_size);
        prc_free(ctx, reversed);
        if (entry.biased_uncompressed_file_index == 0)
            return 0;
    }
    /* PNG and JPEG carry their own dimensions, and 7.5.5 says these fields
       "are ignored" for those formats, so 0 is written rather than the parsed
       size. The parse above still happens: it validates that the buffer really
       is the format the caller claimed, which is worth doing whatever ends up
       in the record.

       It is also what a third of real encoded pictures store -- 366 of 1159
       PNG/JPEG pictures across a 310-file third-party corpus have 0 in both
       fields, and none stores anything that disagrees with the image -- so
       readers must handle it. Adobe Acrobat does not ignore the fields as
       7.5.5 says: given a PNG whose own header disagrees with them, it
       follows these, so a writer that fills them in must get them right. */
    if (entry.format == KEPRCPicture_PNG || entry.format == KEPRCPicture_JPG)
    {
        entry.pixel_width = 0;
        entry.pixel_height = 0;
    }
    else
    {
        entry.pixel_width = width;
        entry.pixel_height = height;
    }

    if (prc_write_global_array_grow(ctx, (void **)&tables->pictures, &tables->picture_cap,
            tables->picture_count, sizeof(prc_graph_picture)) != 0)
        return 0;

    tables->pictures[tables->picture_count] = entry;
    tables->picture_count++;
    return tables->picture_count;
}

/* ContentPRCBase (Table 28): empty attribute list + a "same as inherited"
   name -- this encoder does not support named/attributed global entities. */
static int
prc_write_content_prc_base(prc_context *ctx, prc_bit_write_state *s)
{
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;  /* attribute_count */
    if (prc_bitwrite_bit(ctx, s, 1) != 0) return -1;      /* name.same */
    return 0;
}

/* ContentPRCRefBase (Table 29): as above, plus the three id fields. */
static int
prc_write_content_prc_ref_base(prc_context *ctx, prc_bit_write_state *s, const prc_content_prc_ref_base *base)
{
    if (prc_write_content_prc_base(ctx, s) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, base->nonpersistent_id_cad) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, base->unique_id_cad) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, base->unique_id) != 0) return -1;
    return 0;
}

int
prc_write_globals_to_stream(prc_context *ctx, prc_bit_write_state *s, const prc_write_global_tables *tables)
{
    uint32_t i;

    if (ctx == NULL || s == NULL || tables == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_globals_to_stream: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }

    /* tess_chord / tess_angle: tessellation-quality globals. Previously
       written as 0.0/0.0 ("harmless defaults" -- untested assumption).
       Two independently-produced real files both show non-zero values
       here (chord 600/2000, angle 40/40 -- the angle agreeing exactly
       across two different generators strongly suggests a shared,
       widely-used default), while every file this write facility has
       produced left both at a literal zero -- which a stricter reader
       could plausibly read as "zero tolerance", i.e. a degenerate/invalid
       quality target, rather than "unset". Match the real convention. */
    if (prc_bitwrite_double(ctx, s, 2000.0) != 0) goto fail;
    if (prc_bitwrite_double(ctx, s, 40.0) != 0) goto fail;

    /* serialize_help: default_font_family_name is absent. A file with no markup text has no font keys; one
       with markup text has the single font its text selects (font index 1, see prc_write_markup_tess_ex) */
    if (prc_bitwrite_string(ctx, s, NULL) != 0) goto fail;   /* default_font_family_name: absent */
    if (!tables->has_markup_text)
    {
        if (prc_bitwrite_uint32(ctx, s, 0) != 0) goto fail;  /* font_keys_count */
    }
    else
    {
        prc_string font_name;

        memset(&font_name, 0, sizeof(font_name));
        font_name.string = (unsigned char *)PRC_WRITE_MARKUP_FONT_NAME;
        font_name.size = (prc_unsigned_int)strlen(PRC_WRITE_MARKUP_FONT_NAME);
        if (prc_bitwrite_uint32(ctx, s, 1) != 0) goto fail;                          /* font_keys_count */
        if (prc_bitwrite_string(ctx, s, &font_name) != 0) goto fail;                 /* font_name */
        if (prc_bitwrite_uint32(ctx, s, PRC_WRITE_MARKUP_FONT_CHARSET) != 0) goto fail; /* character_set */
        if (prc_bitwrite_uint32(ctx, s, 1) != 0) goto fail;                          /* key_count */
        if (prc_bitwrite_uint32(ctx, s, PRC_WRITE_MARKUP_FONT_SIZE) != 0) goto fail; /* font_size */
        if (prc_bitwrite_uint8(ctx, s, PRC_WRITE_MARKUP_FONT_ATTRIBUTES) != 0) goto fail; /* font_attributes */
    }

    /* colors -- prc_parse_rgb(..., has_alpha=false): 3 doubles/entry, no alpha */
    if (prc_bitwrite_uint32(ctx, s, tables->color_count) != 0) goto fail;
    for (i = 0; i < tables->color_count; i++)
    {
        if (prc_bitwrite_double(ctx, s, tables->colors[i].red) != 0) goto fail;
        if (prc_bitwrite_double(ctx, s, tables->colors[i].green) != 0) goto fail;
        if (prc_bitwrite_double(ctx, s, tables->colors[i].blue) != 0) goto fail;
    }

    /* pictures (Table 93 metadata only -- see prc_write_picture_add) */
    if (prc_bitwrite_uint32(ctx, s, tables->picture_count) != 0) goto fail;
    for (i = 0; i < tables->picture_count; i++)
    {
        const prc_graph_picture *p = &tables->pictures[i];

        if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_GRAPH_Picture) != 0) goto fail;
        if (prc_write_content_prc_base(ctx, s) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, (uint32_t)p->format) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, p->biased_uncompressed_file_index) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, p->pixel_width) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, p->pixel_height) != 0) goto fail;
    }

    /* texture definitions (Table 96) */
    if (prc_bitwrite_uint32(ctx, s, tables->texture_definition_count) != 0) goto fail;
    for (i = 0; i < tables->texture_definition_count; i++)
    {
        const prc_graph_texture_definition *d = &tables->texture_definitions[i];

        if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_GRAPH_TextureDefinition) != 0) goto fail;
        if (prc_write_content_prc_ref_base(ctx, s, &d->base) != 0) goto fail;

        if (prc_bitwrite_uint32(ctx, s, d->biased_picture_index) != 0) goto fail;
        if (prc_bitwrite_uint8(ctx, s, d->texture_dimension) != 0) goto fail;
        if (prc_bitwrite_int32(ctx, s, (int32_t)d->texture_mapping_type) != 0) goto fail;

        /* The operator, and everything about placement, is only on the wire
           for the mapping type that names an operator --
           prc_parse_graph_textures reads them inside that branch, and this
           condition mirrors the reader rather than assuming.

           prc_write_texture_definition_add now writes 3D_tess, so this branch
           is NOT taken for anything this writer produces and the operator,
           has_transformation and transformation go unwritten. It was always
           taken before, because the constant it tested and the constant that
           function assigned were the same one. A caller that builds a
           definition by hand and asks for an operator still gets the fields. */
        if (d->texture_mapping_type == PRC_texture_mapping_defined)
        {
            if (prc_bitwrite_int32(ctx, s, (int32_t)d->texture_mapping_operator) != 0) goto fail;
            if (prc_bitwrite_bit(ctx, s, d->has_transformation ? 1 : 0) != 0) goto fail;
            if (d->has_transformation)
                if (prc_write_cart_trans(ctx, s, &d->transformation) != 0) goto fail;
        }

        if (prc_bitwrite_uint32(ctx, s, (uint32_t)d->texture_mapping_attributes) != 0) goto fail;

        /* Both arrays are empty unless the definition is a layer, and then
           hold one entry each: "Multiple procedures for texture application
           are reserved for future use" (07-base-entities.adoc:1194). */
        if (prc_bitwrite_uint32(ctx, s, d->number_texture_mapping_attributes_intensities) != 0) goto fail;
        if (d->number_texture_mapping_attributes_intensities > 0)
            if (prc_bitwrite_double(ctx, s, d->texture_mapping_attributes_intensities[0]) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, d->number_of_texture_mapping_attributes_components) != 0) goto fail;
        if (d->number_of_texture_mapping_attributes_components > 0)
            if (prc_bitwrite_uint8(ctx, s, d->texture_mapping_attributes_components[0]) != 0) goto fail;

        /* blend_src's four doubles follow only for texture_function blend,
           which is refused on the way in. */
        if (prc_bitwrite_int32(ctx, s, (int32_t)d->texture_function) != 0) goto fail;

        /* Each destination is read only when its source is non-zero, so
           writing 0 for both sources suppresses two fields. */
        if (prc_bitwrite_int32(ctx, s, d->blend_src_rgb) != 0) goto fail;
        if (d->blend_src_rgb != 0)
            if (prc_bitwrite_int32(ctx, s, d->blend_des_rgb) != 0) goto fail;
        if (prc_bitwrite_int32(ctx, s, d->blend_src_alpha) != 0) goto fail;
        if (d->blend_src_alpha != 0)
            if (prc_bitwrite_int32(ctx, s, d->blend_des_alpha) != 0) goto fail;

        /* The alpha bit would add alpha_test and alpha_test_reference. */
        if (prc_bitwrite_uint8(ctx, s, d->texture_application_mode) != 0) goto fail;
        if (d->texture_application_mode & PRC_texture_application_alpha)
        {
            if (prc_bitwrite_int32(ctx, s, d->alpha_test) != 0) goto fail;
            if (prc_bitwrite_double(ctx, s, d->alpha_test_reference) != 0) goto fail;
        }

        /* Wrapping modes, one per dimension, gated on texture_dimension --
           which is why that field is not merely descriptive. The parser has a
           commented-out `texture_wrapping_mode` read above these, noted there
           as not existing despite the specification; the per-axis ones that
           follow it are real and must be written. */
        if (prc_bitwrite_int32(ctx, s, (int32_t)d->texture_wrapping_mode_s) != 0) goto fail;
        if (d->texture_dimension > 1)
            if (prc_bitwrite_int32(ctx, s, (int32_t)d->texture_wrapping_mode_t) != 0) goto fail;
        if (d->texture_dimension > 2)
            if (prc_bitwrite_int32(ctx, s, (int32_t)d->texture_wrapping_mode_r) != 0) goto fail;

        /* A second, texture-space transformation, distinct from the
           placement transformation written earlier: it moves and scales the
           stored texture coordinates. */
        if (prc_bitwrite_bit(ctx, s, d->has_texture_transformation ? 1 : 0) != 0) goto fail;
        if (d->has_texture_transformation)
            if (prc_write_texture_transformation(ctx, s, &d->texture_transformation) != 0) goto fail;
    }

    /* materials */
    if (prc_bitwrite_uint32(ctx, s, tables->material_count) != 0) goto fail;
    for (i = 0; i < tables->material_count; i++)
    {
        const prc_graph_material *m = &tables->materials[i];

        if (prc_bitwrite_uint32(ctx, s, m->tag) != 0) goto fail;
        if (prc_write_content_prc_ref_base(ctx, s, &m->base) != 0) goto fail;

        if (m->tag == PRC_TYPE_GRAPH_Material)
        {
            if (prc_bitwrite_uint32(ctx, s, m->biased_ambient_index) != 0) goto fail;
            if (prc_bitwrite_uint32(ctx, s, m->biased_diffuse_index) != 0) goto fail;
            if (prc_bitwrite_uint32(ctx, s, m->biased_emissive_index) != 0) goto fail;
            if (prc_bitwrite_uint32(ctx, s, m->biased_specular_index) != 0) goto fail;
            if (prc_bitwrite_double(ctx, s, m->shininess) != 0) goto fail;
            if (prc_bitwrite_double(ctx, s, m->ambient_alpha) != 0) goto fail;
            if (prc_bitwrite_double(ctx, s, m->diffuse_alpha) != 0) goto fail;
            if (prc_bitwrite_double(ctx, s, m->emissive_alpha) != 0) goto fail;
            if (prc_bitwrite_double(ctx, s, m->specular_alpha) != 0) goto fail;
        }
        else /* PRC_TYPE_GRAPH_TextureApplication */
        {
            if (prc_bitwrite_uint32(ctx, s, m->biased_material_generic_index) != 0) goto fail;
            if (prc_bitwrite_uint32(ctx, s, m->biased_texture_definition_index) != 0) goto fail;
            if (prc_bitwrite_uint32(ctx, s, m->biased_next_texture_index) != 0) goto fail;
            if (prc_bitwrite_uint32(ctx, s, m->biased_uv_coordinates_index) != 0) goto fail;
        }
    }

    /* line_pattern table: the patterns the line stipples of markup name, if any */
    if (prc_bitwrite_uint32(ctx, s, tables->line_pattern_count) != 0) goto fail;
    for (i = 0; i < tables->line_pattern_count; i++)
    {
        const prc_graph_line_pattern *lp = &tables->line_patterns[i];
        uint32_t k;

        if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_GRAPH_LinePattern) != 0) goto fail;
        if (prc_write_content_prc_ref_base(ctx, s, &lp->base) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, lp->number_of_elements) != 0) goto fail;
        for (k = 0; k < lp->number_of_elements; k++)
            if (prc_bitwrite_double(ctx, s, lp->lengths[k]) != 0) goto fail;
        if (prc_bitwrite_double(ctx, s, lp->start_offset) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, lp->scale) != 0) goto fail;
    }

    /* styles */
    if (prc_bitwrite_uint32(ctx, s, tables->style_count) != 0) goto fail;
    for (i = 0; i < tables->style_count; i++)
    {
        const prc_graph_style *st = &tables->styles[i];

        if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_GRAPH_Style) != 0) goto fail;
        if (prc_write_content_prc_ref_base(ctx, s, &st->base) != 0) goto fail;
        if (prc_bitwrite_double(ctx, s, st->line_width) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, st->is_vpicture) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, st->biased_pattern_index) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, st->is_material) != 0) goto fail;
        if (prc_bitwrite_uint32(ctx, s, st->biased_color_index) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, st->is_transparency) != 0) goto fail;
        if (st->is_transparency)
            if (prc_bitwrite_uint8(ctx, s, st->transparency) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, st->is_rendering_parameters) != 0) goto fail;
        if (st->is_rendering_parameters)
            if (prc_bitwrite_uint8(ctx, s, st->rendering_parameters) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, st->is_rendering_parameters2) != 0) goto fail;
        if (st->is_rendering_parameters2)
            if (prc_bitwrite_uint8(ctx, s, st->rendering_parameters2) != 0) goto fail;
        if (prc_bitwrite_bit(ctx, s, st->is_rendering_parameters3) != 0) goto fail;
        if (st->is_rendering_parameters3)
            if (prc_bitwrite_uint8(ctx, s, st->rendering_parameters3) != 0) goto fail;
    }

    /* fill_pattern table: out of this session's scope -- always empty */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) goto fail;

    /* ref_coord (RI coordinate system) table: out of this session's scope -- always empty */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) goto fail;

    return 0;

fail:
    return s->error ? PRC_ERROR_MEMORY : PRC_ERROR_INTERNAL;
}
