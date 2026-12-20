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

/* INTERNAL DEVELOPMENT TOOL -- not part of the permanent test suite, not
   registered with CTest, no exit-code contract to keep stable.

   WHAT: Opens a file through the normal public read API, then drops to the
   raw parsed structures (prc_data/prc_asm_product_occurrence/prc_mkp_markup)
   to dump every field of every product occurrence that carries markups,
   each of its markups, and (for a markup whose tessellation is
   PRC_TYPE_TESS_MarkUp) that tessellation's own fields and first few dozen
   code_numbers -- fields dump_tree_fields.c does not expose.

   WHY IT EXISTS: a file this write facility produces shows its "3D PMI"
   markup node in Adobe Acrobat's model tree, but draws none of the markup's
   geometry, even though nanoPRC's own reader (and a second, independent
   nanoPRC-based viewer) draws it correctly. This tool is for comparing,
   field by field, a real Acrobat-authored PMI file against this write
   facility's own output, to find what differs.

   HOW: usage: dump_markup_raw.exe <file.prc|file.pdf> [file2.prc|file2.pdf ...] */
#include <stdio.h>
#include <string.h>
#include "prc_api.h"
#include "prc_context.h"
#include "prc_data.h"

static void
print_name(const char *label, const prc_name *n)
{
    if (n->name.string != NULL)
        printf("%s=\"%s\"", label, (const char *)n->name.string);
    else
        printf("%s=(null)", label);
}

static void
dump_markup(const prc_mkp_markup *m, prc_filestructure *fs)
{
    printf("    markup ");
    print_name("name", &m->base.base.name);
    printf(" unique_id=%u markup_type=%u markup_subtype=%u biased_index_tessellation=%u\n",
        m->base.base.unique_id, m->markup_type, m->markup_subtype, m->biased_index_tessellation);
    printf("      graphics: behavior1=0x%02x behavior2=0x%02x is_set=%u biased_style=%u biased_layer=%u\n",
        m->base.graphics_content.behavior_bit_field1, m->base.graphics_content.behavior_bit_field2,
        m->base.graphics_content.is_set, m->base.graphics_content.biased_index_of_line_style,
        m->base.graphics_content.biased_layer_index);
    printf("      linked_items=%u leaders=%u\n", m->number_of_linked_items, m->number_of_leaders);

    if (m->biased_index_tessellation == 0 || fs->tessellation == NULL ||
        m->biased_index_tessellation > fs->tessellation->tess_count)
    {
        printf("      tessellation index out of range\n");
        return;
    }
    {
        const prc_tess *t = &fs->tessellation->tess[m->biased_index_tessellation - 1];
        printf("      tessellation[%u] tess_type=%u", m->biased_index_tessellation - 1, (unsigned)t->tess_type);
        if (t->tess_type == PRC_TYPE_TESS_MarkUp && t->tess_markup != NULL)
        {
            const prc_tess_markup *tm = t->tess_markup;
            uint32_t i, n;

            printf(" (MarkUp)\n");
            printf("      num_coordinates=%u num_codes=%u num_text_strings=%u behavior=0x%02x label=",
                tm->tessellation_coordinates.number_of_coordinates, tm->number_of_codes,
                tm->number_of_text_strings, tm->behavior);
            if (tm->tessellation_label.string != NULL)
                printf("\"%s\"\n", (const char *)tm->tessellation_label.string);
            else
                printf("(null)\n");
            for (i = 0; i < tm->number_of_text_strings; i++)
                printf("      text_strings[%u]=\"%s\"\n", i,
                    tm->text_strings[i].string != NULL ? (const char *)tm->text_strings[i].string : "(null)");
            n = tm->number_of_codes < 60 ? tm->number_of_codes : 60;
            printf("      code_numbers[0..%u]:", n);
            for (i = 0; i < n; i++)
                printf(" %u", tm->code_numbers[i]);
            if (tm->number_of_codes > n) printf(" ...");
            printf("\n");
        }
        else
        {
            printf("\n");
        }
    }
}

static void
dump_view(const prc_mkp_view *v)
{
    printf("    view ");
    print_name("name", &v->base.base.name);
    printf(" is_default=%u is_annotation_view=%u number_of_annotations=%u number_of_linked_items=%u\n",
        v->is_default_view, v->is_annotation_view, v->number_of_annotations, v->number_of_linked_items);
}

static void
dump_annotation_entities(const prc_markup_data *md)
{
    uint32_t k;

    for (k = 0; k < md->number_of_annotation_entities; k++)
    {
        const prc_annotation_entity *ae = &md->annotation_entities[k];

        printf("    annotation_entity[%u] tag=%u", k, ae->tag);
        if (ae->tag == PRC_TYPE_MKP_AnnotationItem)
        {
            const prc_type_mkp_annotation_item *it = &ae->item;

            printf(" (AnnotationItem) ");
            print_name("name", &it->base.base.name);
            printf(" unique_id=%u behavior1=0x%02x behavior2=0x%02x is_set=%u\n",
                it->base.base.unique_id, it->base.graphics_content.behavior_bit_field1,
                it->base.graphics_content.behavior_bit_field2, it->base.graphics_content.is_set);
            printf("      ReferenceOnPRCBase: type_of_entity=%u flag=%u", it->unique_id.type_of_entity,
                it->unique_id.flag);
            if (!it->unique_id.flag)
                printf(" different_unique_id=(%u,%u,%u,%u)", it->unique_id.different_unique_id.unique_id0,
                    it->unique_id.different_unique_id.unique_id1, it->unique_id.different_unique_id.unique_id2,
                    it->unique_id.different_unique_id.unique_id3);
            printf(" unique_id=%u\n", it->unique_id.unique_id);
        }
        else
        {
            printf("\n");
        }
    }
}

static void
dump_file(const char *path)
{
    prc_context *ctx;
    prc_api_data data;
    prc_data *pd;
    uint32_t f;

    printf("=== %s ===\n", path);
    ctx = prc_api_new_context(NULL);
    if (ctx == NULL) { printf("CONTEXT_FAIL\n"); return; }

    data = prc_api_open_contents(ctx, path);
    if (data == NULL) { printf("OPEN_FAIL\n"); prc_api_print_error_stack(ctx); prc_api_release_context(ctx); return; }

    pd = (prc_data *)data;
    for (f = 0; f < pd->file_structure_count; f++)
    {
        prc_filestructure *fs = &pd->file_struct[f];
        uint32_t p;

        if (fs->tree == NULL) continue;
        printf("file_structure %u: %u products, %u parts\n", f, fs->tree->product_count, fs->tree->parts_count);
        for (p = 0; p < fs->tree->product_count; p++)
        {
            const prc_asm_product_occurrence *prod = &fs->tree->products[p];
            uint32_t k;

            if (prod->markups.number_of_markups == 0 && prod->number_of_views == 0)
                continue;
            printf("  product[%u] ", p);
            print_name("name", &prod->base.base.name);
            printf(" unique_id=%u behavior1=0x%02x behavior2=0x%02x is_set=%u\n",
                prod->base.base.unique_id, prod->base.graphics_content.behavior_bit_field1,
                prod->base.graphics_content.behavior_bit_field2, prod->base.graphics_content.is_set);
            printf("    markups.number_of_markups=%u markups.number_of_annotation_entities=%u number_of_views=%u\n",
                prod->markups.number_of_markups, prod->markups.number_of_annotation_entities, prod->number_of_views);
            for (k = 0; k < prod->markups.number_of_markups; k++)
                dump_markup(&prod->markups.markups[k], fs);
            dump_annotation_entities(&prod->markups);
            for (k = 0; k < prod->number_of_views; k++)
                dump_view(&prod->views[k]);
        }
        /* Part definitions can also hold markups (pull request 393's path). */
        for (p = 0; p < fs->tree->parts_count; p++)
        {
            const prc_asm_parts_definition *part = &fs->tree->parts[p];
            uint32_t k;

            if (part->markups.number_of_markups == 0) continue;
            printf("  part[%u] ", p);
            print_name("name", &part->base.base.name);
            printf(" markups.number_of_markups=%u markups.number_of_annotation_entities=%u\n",
                part->markups.number_of_markups, part->markups.number_of_annotation_entities);
            for (k = 0; k < part->markups.number_of_markups; k++)
                dump_markup(&part->markups.markups[k], fs);
        }
    }

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
    prc_api_release_context(ctx);
}

int main(int argc, char **argv)
{
    int i;

    if (argc < 2) { printf("usage: %s <file.prc|file.pdf> [file2 ...]\n", argv[0]); return 2; }
    for (i = 1; i < argc; i++)
        dump_file(argv[i]);
    return 0;
}
