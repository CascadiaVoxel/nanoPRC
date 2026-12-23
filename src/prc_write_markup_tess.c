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

/* Encoder for PRC_TYPE_TESS_Markup (spec section 7.8.8) -- the exact
   inverse of prc_decode_markup_tess.c, which this file's output is meant to
   round-trip through unchanged (see tests/unit/test_markup_write.c). See
   that decoder and tests/unit/test_markup_text_decode.c for the wire format
   this mirrors: pairs of (entity-type code, doubles-count code[, inner
   code(s)]) in `code_numbers`, with the doubles themselves in a separate
   flat `coordinates` array. */

#include <string.h>
#include "prc_write_markup_tess.h"
#include "prc_decode_markup_tess.h"

#define PRC_MKPW_EXTRA(type, inner) \
    (PRC_MARKUP_IsExtraData | ((uint32_t)(type) << 21) | (uint32_t)(inner))

/* ---- growable code/coordinate buffers ---- */

typedef struct
{
    uint32_t *codes;
    uint32_t codes_count, codes_cap;
    double *coords;
    uint32_t coords_count, coords_cap;
} prc_mkpw_buf;

static int
prc_mkpw_push_code(prc_context *ctx, prc_mkpw_buf *b, uint32_t v)
{
    if (b->codes_count == b->codes_cap)
    {
        uint32_t new_cap = b->codes_cap ? b->codes_cap * 2 : 64;
        uint32_t *grown = (uint32_t *)prc_realloc(ctx, b->codes, sizeof(uint32_t) * new_cap);

        if (grown == NULL)
            return PRC_ERROR_MEMORY;
        b->codes = grown;
        b->codes_cap = new_cap;
    }
    b->codes[b->codes_count++] = v;
    return 0;
}

static int
prc_mkpw_push_double(prc_context *ctx, prc_mkpw_buf *b, double v)
{
    if (b->coords_count == b->coords_cap)
    {
        uint32_t new_cap = b->coords_cap ? b->coords_cap * 2 : 64;
        double *grown = (double *)prc_realloc(ctx, b->coords, sizeof(double) * new_cap);

        if (grown == NULL)
            return PRC_ERROR_MEMORY;
        b->coords = grown;
        b->coords_cap = new_cap;
    }
    b->coords[b->coords_count++] = v;
    return 0;
}

static void
prc_mkpw_buf_free(prc_context *ctx, prc_mkpw_buf *b)
{
    if (b->codes != NULL) prc_free(ctx, b->codes);
    if (b->coords != NULL) prc_free(ctx, b->coords);
    memset(b, 0, sizeof(*b));
}

/* ---- text string table (pointers borrowed from the caller's elements,
   valid for the duration of this call -- never copied) ---- */

typedef struct
{
    const char **items;
    uint32_t count, cap;
} prc_mkpw_texts;

static int
prc_mkpw_push_text(prc_context *ctx, prc_mkpw_texts *t, const char *text)
{
    if (t->count == t->cap)
    {
        uint32_t new_cap = t->cap ? t->cap * 2 : 8;
        const char **grown = (const char **)prc_realloc(ctx, t->items, sizeof(const char *) * new_cap);

        if (grown == NULL)
            return PRC_ERROR_MEMORY;
        t->items = grown;
        t->cap = new_cap;
    }
    t->items[t->count++] = text;
    return 0;
}

static prc_markup_entity_t
prc_mkpw_block_entity(prc_api_write_markup_block_t block)
{
    switch (block)
    {
    case PRC_API_WRITE_MARKUP_FRAME_DRAW: return PRC_FRAME_DRAW_MODEL;
    case PRC_API_WRITE_MARKUP_FIXED_SIZE: return PRC_FIXED_SIZE_MODEL;
    case PRC_API_WRITE_MARKUP_FACE_VIEW:
    default:
        return PRC_FACE_VIEW_MODEL;
    }
}

static int
prc_mkpw_fits_mask(uint32_t v)
{
    return v <= (uint32_t)PRC_MARKUP_IntegerMask;
}

int
prc_write_collect_markup_colors(prc_context *ctx, prc_write_global_tables *tables,
    const prc_api_write_tessellation *entries, uint32_t num_entries)
{
    uint32_t e, k;

    if (ctx == NULL || tables == NULL || (num_entries > 0 && entries == NULL))
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_collect_markup_colors: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }

    for (e = 0; e < num_entries; e++)
    {
        const prc_api_write_tessellation *t = &entries[e];

        if (t->kind != PRC_API_WRITE_TESS_KIND_MARKUP)
            continue;
        for (k = 0; k < t->num_markup_elements; k++)
        {
            const prc_api_write_markup_element *el = &t->markup_elements[k];
            prc_rgb_color rgb;

            if (el->kind == PRC_API_WRITE_MARKUP_TEXT)
                tables->has_markup_text = 1;
            if (el->has_line_stipple && el->num_stipple_lengths != 0 &&
                prc_write_line_stipple_style_add(ctx, tables, el->stipple_lengths, el->num_stipple_lengths) == 0)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "prc_write_collect_markup_colors: allocation error\n");
                return PRC_ERROR_MEMORY;
            }
            if (!el->has_color)
                continue;
            memset(&rgb, 0, sizeof(rgb));
            rgb.red = (double)el->color[0];
            rgb.green = (double)el->color[1];
            rgb.blue = (double)el->color[2];
            rgb.alpha = 1.0;
            if (prc_write_color_add(ctx, tables, &rgb) == 0)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "prc_write_collect_markup_colors: allocation error\n");
                return PRC_ERROR_MEMORY;
            }
        }
    }
    return 0;
}

int
prc_write_markup_tess_ex(prc_context *ctx, prc_bit_write_state *s,
    prc_write_global_tables *tables, const prc_write_markup_element *elements,
    uint32_t num_elements, const char *label, uint8_t behavior)
{
    prc_mkpw_buf buf;
    prc_mkpw_texts texts;
    uint8_t cur_color_set = 0;
    float cur_color[3];
    uint8_t cur_lw_set = 0;
    double cur_lw = 0.0;
    prc_api_write_markup_block_t cur_block = PRC_API_WRITE_MARKUP_NO_BLOCK;
    double cur_block_origin[3];
    uint32_t block_header_idx = 0;
    uint32_t block_entities = 0;
    uint32_t block_doubles = 0;
    uint8_t stipple_open = 0;
    uint32_t stipple_style = 0; /* the inner code of the open stipple: 0 for Acrobat's own dash */
    uint32_t i, v;
    int code = 0;
    int ret = PRC_ERROR_INTERNAL;

    memset(&buf, 0, sizeof(buf));
    memset(&texts, 0, sizeof(texts));
    memset(cur_color, 0, sizeof(cur_color));
    memset(cur_block_origin, 0, sizeof(cur_block_origin));

    if (ctx == NULL || s == NULL || tables == NULL || (num_elements > 0 && elements == NULL))
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_markup_tess_ex: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }

    /* A markup with text selects the file's font first, as every real file with markup text does: a Font
       entity (one inner code, no doubles) whose code is the 1-based font index. Acrobat refuses to open a
       file whose text has no font. */
    for (i = 0; i < num_elements; i++)
        if (elements[i].kind == PRC_API_WRITE_MARKUP_TEXT)
            break;
    if (i < num_elements)
    {
        if ((code = prc_mkpw_push_code(ctx, &buf, PRC_MKPW_EXTRA(PRC_FONT_ENTITY, 1))) != 0) goto fail_code;
        if ((code = prc_mkpw_push_code(ctx, &buf, 0)) != 0) goto fail_code;
        if ((code = prc_mkpw_push_code(ctx, &buf, 1)) != 0) goto fail_code;
    }

    /* One extra pass at i == num_elements, with e == NULL, to flush a block
       still open after the last real element. */
    for (i = 0; i <= num_elements; i++)
    {
        const prc_write_markup_element *e = (i < num_elements) ? &elements[i] : NULL;
        prc_api_write_markup_block_t want_block = (e != NULL) ? e->block : PRC_API_WRITE_MARKUP_NO_BLOCK;
        const double *want_origin = (e != NULL) ? e->block_origin : cur_block_origin;
        int origin_changed;
        int is_polygon_loop = 0;
        uint8_t want_stipple = (e != NULL && e->has_line_stipple) ? 1 : 0;
        uint32_t want_stipple_style = 0;

        if (e != NULL)
        {
            if (e->kind != PRC_API_WRITE_MARKUP_STROKE && e->kind != PRC_API_WRITE_MARKUP_TRIANGLES &&
                e->kind != PRC_API_WRITE_MARKUP_TEXT)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL,
                    "prc_write_markup_tess_ex: element %u has an unknown kind\n", i);
                goto fail_internal;
            }
            if (e->kind == PRC_API_WRITE_MARKUP_TEXT)
            {
                if (e->block == PRC_API_WRITE_MARKUP_NO_BLOCK)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u is TEXT with no block -- text has no "
                        "position field of its own in this format and must set block to FACE_VIEW, "
                        "FRAME_DRAW or FIXED_SIZE\n", i);
                    goto fail_internal;
                }
                if (e->text == NULL)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u is TEXT with no text\n", i);
                    goto fail_internal;
                }
            }
            if (e->kind == PRC_API_WRITE_MARKUP_STROKE || e->kind == PRC_API_WRITE_MARKUP_TRIANGLES)
            {
                if (e->num_vertices == 0 || e->positions == NULL)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u has no vertices\n", i);
                    goto fail_internal;
                }
                if (e->kind == PRC_API_WRITE_MARKUP_STROKE && e->num_vertices < 2)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u is a STROKE with fewer than 2 vertices\n", i);
                    goto fail_internal;
                }
                if (e->kind == PRC_API_WRITE_MARKUP_TRIANGLES &&
                    (e->num_vertices < 3 || e->num_vertices % 3 != 0))
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u is TRIANGLES with a vertex count that is "
                        "not a positive multiple of 3\n", i);
                    goto fail_internal;
                }
                if (e->has_line_stipple)
            {
                uint32_t q;
                double sum = 0.0;

                if (e->kind != PRC_API_WRITE_MARKUP_STROKE || e->block != PRC_API_WRITE_MARKUP_NO_BLOCK)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u has a line stipple but is not a STROKE with "
                        "no block (the stipple is not written inside a billboard block)\n", i);
                    goto fail_internal;
                }
                if ((e->stipple_lengths == NULL) != (e->num_stipple_lengths == 0) ||
                    (e->num_stipple_lengths != 0 && e->num_stipple_lengths < 2))
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u has a line stipple whose lengths are not "
                        "NULL and 0 (Acrobat's own dash) or at least 2 lengths\n", i);
                    goto fail_internal;
                }
                for (q = 0; q < e->num_stipple_lengths; q++)
                {
                    if (!(e->stipple_lengths[q] >= 0.0))
                    {
                        prc_error(ctx, PRC_ERROR_INTERNAL,
                            "prc_write_markup_tess_ex: element %u has a negative or undefined line stipple length\n", i);
                        goto fail_internal;
                    }
                    sum += e->stipple_lengths[q];
                }
                if (e->num_stipple_lengths != 0 && !(sum > 0.0))
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u has line stipple lengths that are all 0\n", i);
                    goto fail_internal;
                }
            }
            if (e->kind == PRC_API_WRITE_MARKUP_STROKE && e->is_closed && e->num_vertices == 3)
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: element %u is a closed 3-vertex STROKE, which this "
                        "format cannot distinguish from a filled triangle -- use PRC_API_WRITE_MARKUP_"
                        "TRIANGLES, or a vertex count other than 3\n", i);
                    goto fail_internal;
                }
                is_polygon_loop = (e->kind == PRC_API_WRITE_MARKUP_STROKE && e->is_closed);
            }
        }

        /* The style a stipple names is in the tables already (prc_write_collect_markup_colors added it), so
           this finds it. The one for Acrobat's own dash is style 0 and needs none. */
        if (want_stipple && e->num_stipple_lengths != 0)
        {
            want_stipple_style = prc_write_line_stipple_style_add(ctx, tables, e->stipple_lengths,
                e->num_stipple_lengths);
            if (want_stipple_style == 0) { code = PRC_ERROR_MEMORY; goto fail_code; }
            if (!prc_mkpw_fits_mask(want_stipple_style))
            {
                prc_error(ctx, PRC_ERROR_INTERNAL,
                    "prc_write_markup_tess_ex: too many styles for this format's line style index\n");
                goto fail_internal;
            }
        }

        /* A stipple ends before anything that is not a stroke in the same stipple, a billboard block
           included. It is started below, after the colour and line width, as Datalogics' files have it. */
        if (stipple_open && (!want_stipple || want_stipple_style != stipple_style))
        {
            if ((code = prc_mkpw_push_code(ctx, &buf, PRC_MKPW_EXTRA(PRC_LINE_STIPPLE_ENTITY, 0))) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, 0)) != 0) goto fail_code;
            stipple_open = 0;
        }

        origin_changed = cur_block != PRC_API_WRITE_MARKUP_NO_BLOCK &&
            want_block != PRC_API_WRITE_MARKUP_NO_BLOCK &&
            (cur_block_origin[0] != want_origin[0] || cur_block_origin[1] != want_origin[1] ||
             cur_block_origin[2] != want_origin[2]);

        if (cur_block != want_block || origin_changed)
        {
            if (cur_block != PRC_API_WRITE_MARKUP_NO_BLOCK)
            {
                if (!prc_mkpw_fits_mask(block_entities))
                {
                    prc_error(ctx, PRC_ERROR_INTERNAL,
                        "prc_write_markup_tess_ex: a billboard block holds too many entities\n");
                    goto fail_internal;
                }
                /* Patch the begin header, now that the block's final content is known. */
                buf.codes[block_header_idx] = PRC_MKPW_EXTRA(prc_mkpw_block_entity(cur_block), block_entities);
                buf.codes[block_header_idx + 1] = block_doubles;
                if ((code = prc_mkpw_push_code(ctx, &buf,
                        PRC_MKPW_EXTRA(prc_mkpw_block_entity(cur_block), 0))) != 0) goto fail_code;
                if ((code = prc_mkpw_push_code(ctx, &buf, 0)) != 0) goto fail_code;
                cur_block = PRC_API_WRITE_MARKUP_NO_BLOCK;
            }
            if (want_block != PRC_API_WRITE_MARKUP_NO_BLOCK)
            {
                block_header_idx = buf.codes_count;
                if ((code = prc_mkpw_push_code(ctx, &buf,
                        PRC_MKPW_EXTRA(prc_mkpw_block_entity(want_block), 0))) != 0) goto fail_code;
                if ((code = prc_mkpw_push_code(ctx, &buf, 0)) != 0) goto fail_code;
                if ((code = prc_mkpw_push_double(ctx, &buf, want_origin[0])) != 0) goto fail_code;
                if ((code = prc_mkpw_push_double(ctx, &buf, want_origin[1])) != 0) goto fail_code;
                if ((code = prc_mkpw_push_double(ctx, &buf, want_origin[2])) != 0) goto fail_code;
                cur_block = want_block;
                cur_block_origin[0] = want_origin[0];
                cur_block_origin[1] = want_origin[1];
                cur_block_origin[2] = want_origin[2];
                block_entities = 0;
                block_doubles = 3;
            }
        }

        if (e == NULL)
            break;

        if (e->has_color && (!cur_color_set || cur_color[0] != e->color[0] ||
                cur_color[1] != e->color[1] || cur_color[2] != e->color[2]))
        {
            prc_rgb_color rgb;
            uint32_t idx3, inner;

            memset(&rgb, 0, sizeof(rgb));
            rgb.red = (double)e->color[0];
            rgb.green = (double)e->color[1];
            rgb.blue = (double)e->color[2];
            rgb.alpha = 1.0;
            idx3 = prc_write_color_add(ctx, tables, &rgb);
            if (idx3 == 0) { code = PRC_ERROR_MEMORY; goto fail_code; }
            inner = idx3 - 1;
            if (!prc_mkpw_fits_mask(inner))
            {
                prc_error(ctx, PRC_ERROR_INTERNAL,
                    "prc_write_markup_tess_ex: too many distinct colours for this format's colour index\n");
                goto fail_internal;
            }

            if ((code = prc_mkpw_push_code(ctx, &buf, PRC_MKPW_EXTRA(PRC_COLOR_ENTITY, 1))) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, 0)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, inner)) != 0) goto fail_code;
            if (cur_block != PRC_API_WRITE_MARKUP_NO_BLOCK)
                block_entities++;
            cur_color_set = 1;
            cur_color[0] = e->color[0]; cur_color[1] = e->color[1]; cur_color[2] = e->color[2];
        }

        if (e->kind == PRC_API_WRITE_MARKUP_STROKE && e->has_line_width &&
            (!cur_lw_set || cur_lw != e->line_width))
        {
            if ((code = prc_mkpw_push_code(ctx, &buf, PRC_MKPW_EXTRA(PRC_LINEWIDTH_ENTITY, 0))) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, 1)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_double(ctx, &buf, e->line_width)) != 0) goto fail_code;
            if (cur_block != PRC_API_WRITE_MARKUP_NO_BLOCK)
            {
                block_entities++;
                block_doubles++;
            }
            cur_lw_set = 1;
            cur_lw = e->line_width;
        }

        if (want_stipple && !stipple_open)
        {
            if ((code = prc_mkpw_push_code(ctx, &buf, PRC_MKPW_EXTRA(PRC_LINE_STIPPLE_ENTITY, 1))) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, 0)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, want_stipple_style)) != 0) goto fail_code;
            stipple_open = 1;
            stipple_style = want_stipple_style;
        }

        switch (e->kind)
        {
        case PRC_API_WRITE_MARKUP_STROKE:
        case PRC_API_WRITE_MARKUP_TRIANGLES:
        {
            uint32_t ndoubles = e->num_vertices * 3;
            uint32_t header_code = (e->kind == PRC_API_WRITE_MARKUP_TRIANGLES)
                ? PRC_MKPW_EXTRA(PRC_TRIANGLES_ENTITY, 0)
                : (is_polygon_loop ? PRC_MKPW_EXTRA(PRC_POLYGON_ENTITY, 0) : 0u);

            if ((code = prc_mkpw_push_code(ctx, &buf, header_code)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, ndoubles)) != 0) goto fail_code;
            for (v = 0; v < e->num_vertices; v++)
            {
                if ((code = prc_mkpw_push_double(ctx, &buf, e->positions[(size_t)v * 3 + 0])) != 0) goto fail_code;
                if ((code = prc_mkpw_push_double(ctx, &buf, e->positions[(size_t)v * 3 + 1])) != 0) goto fail_code;
                if ((code = prc_mkpw_push_double(ctx, &buf, e->positions[(size_t)v * 3 + 2])) != 0) goto fail_code;
            }
            if (cur_block != PRC_API_WRITE_MARKUP_NO_BLOCK)
            {
                block_entities++;
                block_doubles += ndoubles;
            }
            break;
        }
        case PRC_API_WRITE_MARKUP_TEXT:
        {
            uint32_t string_idx = texts.count;

            if (!prc_mkpw_fits_mask(string_idx))
            {
                prc_error(ctx, PRC_ERROR_INTERNAL,
                    "prc_write_markup_tess_ex: too many text strings for this format's string index\n");
                goto fail_internal;
            }
            if ((code = prc_mkpw_push_code(ctx, &buf, PRC_MKPW_EXTRA(PRC_TEXT_ENTITY, 1))) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, 2)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_double(ctx, &buf, e->text_width)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_double(ctx, &buf, e->text_height)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_text(ctx, &texts, e->text)) != 0) goto fail_code;
            if ((code = prc_mkpw_push_code(ctx, &buf, string_idx)) != 0) goto fail_code;
            if (cur_block != PRC_API_WRITE_MARKUP_NO_BLOCK)
            {
                block_entities++;
                block_doubles += 2;
            }
            break;
        }
        }
    }

    if (prc_bitwrite_bit(ctx, s, 0) != 0) goto fail_stream;                   /* is_calculated: meaningless for markup */
    if (prc_bitwrite_uint32(ctx, s, buf.coords_count) != 0) goto fail_stream; /* number_of_coordinates */
    for (i = 0; i < buf.coords_count; i++)
        if (prc_bitwrite_double(ctx, s, buf.coords[i]) != 0) goto fail_stream;

    if (prc_bitwrite_uint32(ctx, s, buf.codes_count) != 0) goto fail_stream;  /* number_of_codes */
    for (i = 0; i < buf.codes_count; i++)
        if (prc_bitwrite_uint32(ctx, s, buf.codes[i]) != 0) goto fail_stream;

    if (prc_bitwrite_uint32(ctx, s, texts.count) != 0) goto fail_stream;      /* number_of_text_strings */
    for (i = 0; i < texts.count; i++)
    {
        prc_string str;

        memset(&str, 0, sizeof(str));
        str.string = (unsigned char *)texts.items[i];
        str.size = (prc_unsigned_int)strlen(texts.items[i]);
        if (prc_bitwrite_string(ctx, s, &str) != 0) goto fail_stream;
    }

    {
        prc_string label_str;

        memset(&label_str, 0, sizeof(label_str));
        if (label != NULL)
        {
            label_str.string = (unsigned char *)label;
            label_str.size = (prc_unsigned_int)strlen(label);
        }
        if (prc_bitwrite_string(ctx, s, &label_str) != 0) goto fail_stream;
    }

    if (prc_bitwrite_uint8(ctx, s, behavior) != 0) goto fail_stream;

    ret = 0;
    goto cleanup;

fail_code:
    ret = code;
    goto cleanup;

fail_internal:
    ret = PRC_ERROR_INTERNAL;
    goto cleanup;

fail_stream:
    ret = s->error ? PRC_ERROR_MEMORY : PRC_ERROR_INTERNAL;

cleanup:
    prc_mkpw_buf_free(ctx, &buf);
    if (texts.items != NULL) prc_free(ctx, texts.items);
    return ret;
}
