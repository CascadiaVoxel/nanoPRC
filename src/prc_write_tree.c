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
#include "prc_write_tree.h"
#include "prc_data.h"

/* ---- small shared field-group writers, matching prc_parse_common.c ---- */

static int
prc_write_content_prc_base_named(prc_context *ctx, prc_bit_write_state *s, const char *name)
{
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* attribute_count */
    if (prc_write_name(ctx, s, name) != 0) return -1;
    return 0;
}

static int
prc_write_content_prc_base_empty(prc_context *ctx, prc_bit_write_state *s)
{
    return prc_write_content_prc_base_named(ctx, s, NULL);
}

/* ContentPRCRefBase + same_graphics=0 + GraphicsContent, left at inert
   defaults except unique_id (sequential product unique_id, per session
   spec) and behavior_bit_field1's PRC_GRAPHICS_Show bit. Confirmed the
   hard way: leaving behavior_bit_field1 at 0 (no bits set) leaves every
   entity unmarked for display, and an external reader reported "Empty
   Scene Detected" even though the file parsed correctly and the far
   reference to the root product resolved -- PRC_GRAPHICS_Show must be set
   on an entity for it to actually be shown, it is not implied by default
   or by mere presence in the tree. */
/* biased_style_index: biased (1-based) index into the globals style table
   (see prc_write_global.h), or 0 for "no style" (inherit/default). Real-
   world PRC producers apparently always attach at least a default
   material somewhere in the tree -- files this write facility produced
   with a genuinely empty style table (biased_style_index always 0)
   round-tripped through nanoPRC's own parser and an independent PRC-to-
   PDF converter's PARSER, but consistently failed to activate/render in
   two independent real 3D-capable PDF viewers, even inside a byte-for-
   byte copy of another, real file's own proven-working container --
   narrowing the difference down to exactly this: no style/material data
   anywhere in the file. */
static int
prc_write_base_with_graphics_default(prc_context *ctx, prc_bit_write_state *s, uint32_t unique_id,
    const char *name, uint32_t biased_style_index)
{
    if (prc_write_content_prc_base_named(ctx, s, name) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;         /* nonpersistent_id_cad */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;         /* unique_id_cad */
    if (prc_bitwrite_uint32(ctx, s, unique_id) != 0) return -1; /* unique_id */
    if (prc_bitwrite_bit(ctx, s, 0) != 0) return -1;            /* same_graphics */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;         /* biased_layer_index */
    if (prc_bitwrite_uint32(ctx, s, biased_style_index) != 0) return -1; /* biased_index_of_line_style */
    if (prc_bitwrite_uint8(ctx, s, (uint8_t)PRC_GRAPHICS_Show) != 0) return -1; /* behavior_bit_field1 */
    if (prc_bitwrite_uint8(ctx, s, 0) != 0) return -1;          /* behavior_bit_field2 */
    return 0;
}

static int
prc_write_user_data_empty(prc_context *ctx, prc_bit_write_state *s)
{
    return prc_bitwrite_uint32(ctx, s, 0) == 0 ? 0 : -1; /* stream_size = 0 */
}

static int
prc_write_markup_data_empty(prc_context *ctx, prc_bit_write_state *s)
{
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_linked_items */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_leaders */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_markups */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_annotation_entities */
    return 0;
}

/* ---- iterative (explicit-stack) post-order flatten ---- */

typedef struct prc_write_tree_flat_s
{
    const prc_write_tree_node **order; /* post-order: children before parents, root last */
    uint32_t count;
    uint32_t cap;
} prc_write_tree_flat;

static int
prc_write_tree_flat_push(prc_context *ctx, prc_write_tree_flat *flat, const prc_write_tree_node *node)
{
    if (flat->count == flat->cap)
    {
        uint32_t new_cap = flat->cap == 0 ? 8u : flat->cap * 2u;
        const prc_write_tree_node **new_arr = (const prc_write_tree_node **)prc_realloc(ctx,
            (void *)flat->order, sizeof(*flat->order) * new_cap);
        if (new_arr == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_write_tree_to_stream\n");
            return -1;
        }
        flat->order = new_arr;
        flat->cap = new_cap;
    }
    flat->order[flat->count++] = node;
    return 0;
}

/* Classic two-stack iterative post-order: `scratch` accumulates a valid
   reverse-post-order (every node pushed before its children are), which is
   then reversed into `flat` to get true post-order (children before their
   parent, root last). Both stacks are explicit and heap-allocated -- no
   native recursion on caller-controlled tree depth. */
static int
prc_write_tree_flatten(prc_context *ctx, const prc_write_tree_node *root, prc_write_tree_flat *flat)
{
    prc_write_tree_flat scratch;
    uint32_t i;

    memset(&scratch, 0, sizeof(scratch));
    memset(flat, 0, sizeof(*flat));

    if (prc_write_tree_flat_push(ctx, &scratch, root) != 0)
        goto fail;

    {
        uint32_t stack_top = 1; /* scratch.order[0..stack_top) is the live stack */
        while (stack_top > 0)
        {
            const prc_write_tree_node *node;
            uint32_t k;

            stack_top--;
            node = scratch.order[stack_top];
            scratch.count = stack_top;

            if (prc_write_tree_flat_push(ctx, flat, node) != 0)
                goto fail;

            for (k = 0; k < node->num_children; k++)
            {
                if (prc_write_tree_flat_push(ctx, &scratch, node->children[k]) != 0)
                    goto fail;
            }
            stack_top = scratch.count;
        }
    }

    /* `flat` currently holds reverse-post-order; reverse in place. */
    for (i = 0; i < flat->count / 2; i++)
    {
        const prc_write_tree_node *tmp = flat->order[i];
        flat->order[i] = flat->order[flat->count - 1 - i];
        flat->order[flat->count - 1 - i] = tmp;
    }

    prc_free(ctx, (void *)scratch.order);
    return 0;

fail:
    if (scratch.order != NULL) prc_free(ctx, (void *)scratch.order);
    if (flat->order != NULL) prc_free(ctx, (void *)flat->order);
    memset(flat, 0, sizeof(*flat));
    return -1;
}

static uint32_t
prc_write_tree_find_index(const prc_write_tree_flat *flat, const prc_write_tree_node *node)
{
    uint32_t i;
    for (i = 0; i < flat->count; i++)
        if (flat->order[i] == node)
            return i;
    return 0; /* unreachable if `node` really is one of this tree's children */
}

/* ---- item styles ---- */

static uint32_t
prc_write_style_for_item(const prc_write_style_map *map, const prc_write_rep_item *ri,
    uint32_t default_style)
{
    uint32_t i;

    if (map == NULL)
        return default_style;
    for (i = 0; i < map->count; i++)
        if (map->items[i] == ri)
            return map->styles[i];
    return default_style;
}

static int
prc_write_style_map_add(prc_context *ctx, prc_write_style_map *map,
    const prc_write_rep_item *ri, uint32_t style)
{
    if (map->count == map->cap)
    {
        uint32_t new_cap = map->cap ? map->cap * 2u : 8u;
        const prc_write_rep_item **ni = (const prc_write_rep_item **)prc_calloc(ctx,
            new_cap, sizeof(const prc_write_rep_item *));
        uint32_t *ns = (uint32_t *)prc_calloc(ctx, new_cap, sizeof(uint32_t));

        if (ni == NULL || ns == NULL)
        {
            if (ni != NULL) prc_free(ctx, ni);
            if (ns != NULL) prc_free(ctx, ns);
            prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_write_style_map_add\n");
            return PRC_ERROR_MEMORY;
        }
        if (map->count > 0)
        {
            memcpy(ni, map->items, sizeof(const prc_write_rep_item *) * map->count);
            memcpy(ns, map->styles, sizeof(uint32_t) * map->count);
        }
        if (map->items != NULL) prc_free(ctx, map->items);
        if (map->styles != NULL) prc_free(ctx, map->styles);
        map->items = ni;
        map->styles = ns;
        map->cap = new_cap;
    }
    map->items[map->count] = ri;
    map->styles[map->count] = style;
    map->count++;
    return 0;
}

/* The nodes of a tree in the order a recursive pre-order walk visits them
   (a node, then each child's subtree in turn), gathered with a heap stack so
   that a deep tree cannot overflow the C stack. The two walks below used to
   recurse; a chain 20,000 nodes deep overflowed the stack. Keeping the same
   order keeps the style table, and so the output, unchanged. */
static int
prc_write_tree_preorder(prc_context *ctx, const prc_write_tree_node *root,
    const prc_write_tree_node ***out, uint32_t *out_count)
{
    const prc_write_tree_node **stack = NULL, **order = NULL;
    uint32_t top = 0, stack_cap = 64, count = 0, order_cap = 64;

    *out = NULL;
    *out_count = 0;
    if (root == NULL)
        return 0;
    stack = (const prc_write_tree_node **)prc_malloc(ctx, stack_cap * sizeof(*stack));
    order = (const prc_write_tree_node **)prc_malloc(ctx, order_cap * sizeof(*order));
    if (stack == NULL || order == NULL)
        goto fail;
    stack[top++] = root;
    while (top > 0)
    {
        const prc_write_tree_node *node = stack[--top];
        uint32_t k;

        if (count == order_cap)
        {
            const prc_write_tree_node **grown;
            if (order_cap > 0x7FFFFFFFu / 2)
                goto fail;
            grown = (const prc_write_tree_node **)prc_realloc(ctx, order, (size_t)order_cap * 2 * sizeof(*order));
            if (grown == NULL)
                goto fail;
            order = grown;
            order_cap *= 2;
        }
        order[count++] = node;
        /* Children pushed last to first, so the first is visited first. */
        for (k = node->num_children; k > 0; k--)
        {
            if (node->children[k - 1] == NULL)
                continue;
            if (top == stack_cap)
            {
                const prc_write_tree_node **grown;
                if (stack_cap > 0x7FFFFFFFu / 2)
                    goto fail;
                grown = (const prc_write_tree_node **)prc_realloc(ctx, stack, (size_t)stack_cap * 2 * sizeof(*stack));
                if (grown == NULL)
                    goto fail;
                stack = grown;
                stack_cap *= 2;
            }
            stack[top++] = node->children[k - 1];
        }
    }
    prc_free(ctx, stack);
    *out = order;
    *out_count = count;
    return 0;

fail:
    prc_free(ctx, stack);
    prc_free(ctx, order);
    prc_error(ctx, PRC_ERROR_MEMORY, "prc_write_tree_preorder: out of memory\n");
    return PRC_ERROR_MEMORY;
}

static int
prc_write_collect_node_styles(prc_context *ctx, prc_write_global_tables *tables,
    const prc_write_tree_node *root, prc_write_style_map *map)
{
    const prc_write_tree_node **order;
    uint32_t count, n, k;
    int code = 0;

    if (prc_write_tree_preorder(ctx, root, &order, &count) != 0)
        return PRC_ERROR_MEMORY;
    for (n = 0; n < count && code == 0; n++)
    {
        const prc_write_tree_node *node = order[n];

        for (k = 0; k < node->num_rep_items; k++)
        {
            const prc_write_rep_item *ri = &node->rep_items[k];
            uint32_t style;

            if (!ri->has_material)
                continue;

            style = prc_write_add_item_style(ctx, tables, ri);
            if (style == 0)
            {
                prc_error(ctx, PRC_ERROR_INTERNAL,
                    "prc_write_collect_item_styles: could not register an item's material\n");
                code = PRC_ERROR_INTERNAL;
                break;
            }
            if (prc_write_style_map_add(ctx, map, ri, style) != 0)
            {
                code = PRC_ERROR_MEMORY;
                break;
            }
        }
    }
    prc_free(ctx, order);
    return code;
}

int
prc_write_collect_item_styles(prc_context *ctx, prc_write_global_tables *tables,
    const prc_write_tree_node *root, prc_write_style_map *map)
{
    if (ctx == NULL || tables == NULL || map == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_collect_item_styles: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }
    memset(map, 0, sizeof(*map));
    return prc_write_collect_node_styles(ctx, tables, root, map);
}

/* Counts how many representation items reference each tessellation entry, and
   remembers the style of the last one seen. Every item counts, not only the
   styled ones: a mesh shared by a styled item and an unstyled one still cannot
   carry a per-face style, because the face record would then be wrong for the
   unstyled item. */
static int
prc_write_count_tess_refs(prc_context *ctx, const prc_write_tree_node *root, const prc_write_style_map *map,
    uint32_t *refs, uint32_t *styles, uint32_t num_entries)
{
    const prc_write_tree_node **order;
    uint32_t count, n, k;

    if (prc_write_tree_preorder(ctx, root, &order, &count) != 0)
        return PRC_ERROR_MEMORY;
    for (n = 0; n < count; n++)
    {
        const prc_write_tree_node *node = order[n];

        for (k = 0; k < node->num_rep_items; k++)
        {
            const prc_write_rep_item *ri = &node->rep_items[k];
            uint32_t bt = ri->biased_tessellation_index;

            if (bt == 0 || bt > num_entries)
                continue;
            refs[bt - 1]++;
            styles[bt - 1] = prc_write_style_for_item(map, ri, 0);
        }
    }
    prc_free(ctx, order);
    return 0;
}

int
prc_write_resolve_face_styles(prc_context *ctx, const prc_write_tree_node *root,
    const prc_write_style_map *map, uint32_t num_entries, uint32_t *out_styles)
{
    uint32_t *refs;
    uint32_t i;

    if (ctx == NULL || out_styles == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_resolve_face_styles: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }
    memset(out_styles, 0, num_entries * sizeof(uint32_t));
    if (num_entries == 0)
        return 0;

    refs = (uint32_t *)prc_calloc(ctx, num_entries, sizeof(uint32_t));
    if (refs == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_write_resolve_face_styles\n");
        return PRC_ERROR_MEMORY;
    }

    if (prc_write_count_tess_refs(ctx, root, map, refs, out_styles, num_entries) != 0)
    {
        prc_free(ctx, refs);
        return PRC_ERROR_MEMORY;
    }

    /* Keep a style only where exactly one item references the tessellation.
       Anything shared falls back to 0, which is the behaviour every file
       written before this existed already had. */
    for (i = 0; i < num_entries; i++)
        if (refs[i] != 1)
            out_styles[i] = 0;

    prc_free(ctx, refs);
    return 0;
}

void
prc_write_style_map_release(prc_context *ctx, prc_write_style_map *map)
{
    if (map == NULL)
        return;
    if (map->items != NULL) prc_free(ctx, map->items);
    if (map->styles != NULL) prc_free(ctx, map->styles);
    memset(map, 0, sizeof(*map));
}

/* ---- per-entity writers ---- */

static int
prc_write_rep_item_entry(prc_context *ctx, prc_bit_write_state *s, const prc_write_rep_item *ri,
    uint32_t biased_style_index, const prc_write_style_map *style_map)
{
    uint32_t tag = (ri->kind == PRC_WRITE_RI_WIRE) ? PRC_TYPE_RI_PolyWire : PRC_TYPE_RI_PolyBrepModel;
    uint32_t style = prc_write_style_for_item(style_map, ri, biased_style_index);

    if (prc_bitwrite_uint32(ctx, s, tag) != 0) return -1;
    if (prc_write_base_with_graphics_default(ctx, s, 0, NULL, style) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;                          /* biased_index_local_coordinate_system */
    if (prc_bitwrite_uint32(ctx, s, ri->biased_tessellation_index) != 0) return -1; /* biased_index_tessellation */

    if (ri->kind == PRC_WRITE_RI_SURFACE)
    {
        if (prc_bitwrite_bit(ctx, s, ri->is_closed) != 0) return -1;
    }
    if (prc_write_user_data_empty(ctx, s) != 0) return -1;
    return 0;
}

/* A node owns a part entity if it has real geometry (num_rep_items > 0) or
   was explicitly asked for an otherwise-empty one (has_empty_part) -- see
   prc_api_write_node's own doc comment for why the latter exists. Markups
   do not: they attach to the node's PRODUCT OCCURRENCE (see
   prc_write_product), not its part. */
static uint8_t
prc_write_node_has_part(const prc_write_tree_node *node)
{
    return (uint8_t)(node->num_rep_items > 0 || node->has_empty_part);
}

/* Table 131 PRC_TYPE_MKP_Markup. No style of its own (0): a markup's colour
   comes from Color entities embedded in its own tessellation's code stream
   (prc_write_markup_tess_ex), not from GraphicsContent. unique_id is given
   by the caller (see prc_write_markup_data), not 0: an AnnotationItem below
   has to name it by that id. */
static int
prc_write_markup_entry(prc_context *ctx, prc_bit_write_state *s, const prc_write_markup *m, uint32_t unique_id)
{
    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_MKP_Markup) != 0) return -1;
    if (prc_write_base_with_graphics_default(ctx, s, unique_id, m->name, 0) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, (uint32_t)m->markup_type) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, m->markup_subtype) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_linked_items */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_leaders */
    if (prc_bitwrite_uint32(ctx, s, m->biased_tessellation_index) != 0) return -1; /* biased_index_tessellation */
    if (prc_write_user_data_empty(ctx, s) != 0) return -1;
    return 0;
}

/* Table 133 PRC_TYPE_MKP_AnnotationItem, naming one markup by its unique_id. A real
   Acrobat-authored file (Basic_PMI_SingleCube.pdf, 19 December 2026) writes one of these
   per markup even on a PRODUCT OCCURRENCE's own markups (number_of_annotation_entities ==
   number_of_markups there) -- not only for a part definition's, which is the one case pull
   request 393 found Adobe Acrobat requires this for in order to so much as count/show the
   markup at all. Since nanoPRC's own reader (prc_api_helper_named_markup_count) only
   enforces that requirement for a part's markups, a product's markups showed up in this
   project's own model tree either way -- but a file with none of these written was confirmed
   the hard way to show its markup's tree node in Adobe Acrobat while drawing none of its
   geometry, so they are written here too, on the chance Acrobat's renderer (as opposed to
   its tree builder) needs the naming regardless of which entity holds the markup.

   own_unique_id: the real file's four markups have unique_id 25, 27, 29, 31 -- consistently
   odd, each two past the last -- which only follows if its AnnotationItem (unique_id 0 in an
   earlier version of this function) is given a real id of its own in between (26, 28, 30),
   not 0. Confirmed the hard way: writing 0 here, reusing it across every AnnotationItem in
   the file, took a file that opened in Adobe Acrobat (with markup data but no AnnotationItem
   at all) to one Acrobat refused to open outright once this entity -- still bit-for-bit
   correct by this format's own rules, since nanoPRC's own strict reader parsed it unharmed --
   was added back with that reused 0. */
static int
prc_write_markup_annotation_item(prc_context *ctx, prc_bit_write_state *s, uint32_t own_unique_id,
    uint32_t markup_unique_id)
{
    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_MKP_AnnotationItem) != 0) return -1;
    if (prc_write_base_with_graphics_default(ctx, s, own_unique_id, NULL, 0) != 0) return -1;
    /* Table 80 PRC_TYPE_MISC_ReferenceOnPRCBase, naming the markup in this same file structure:
       flag = 1 means no different_unique_id follows (prc_parse_misc_reference_on_prcbase's own
       comment notes the specification has this bit's sense backwards). */
    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_MISC_ReferenceOnPRCBase) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_MKP_Markup) != 0) return -1; /* type_of_entity */
    if (prc_bitwrite_bit(ctx, s, 1) != 0) return -1;                     /* flag */
    if (prc_bitwrite_uint32(ctx, s, markup_unique_id) != 0) return -1;
    if (prc_write_user_data_empty(ctx, s) != 0) return -1;
    return 0;
}

/* Table 65 MarkupData (empty, or populated with a node's markups -- see
   prc_write_markup_data_empty's own call sites). Used for the
   PRC_TYPE_ASM_ProductOccurrence markups field, NOT PartDefinition's: a
   real Acrobat-authored file (Basic_PMI_SingleCube.pdf, 19 December 2026)
   holds its PMI on a dedicated product occurrence ("3D PMI", a sibling of
   the parts it annotates under their common parent), not on any part
   definition.

   *next_unique_id is this file structure's next unassigned unique_id (the
   caller seeds it past every product occurrence's own, which occupy 1..
   flat.count -- see prc_write_tree_to_stream). Each markup consumes two:
   one for itself and one for its AnnotationItem, interleaved (markup,
   item, markup, item, ...) to match the real file's own odd/even pattern,
   though nothing has confirmed the interleaving itself, as opposed to
   merely every id being real and distinct, matters. The counter advances
   by 2 * node->num_markups for whichever node is written next. */
static int
prc_write_markup_data(prc_context *ctx, prc_bit_write_state *s, const prc_write_tree_node *node,
    uint32_t *next_unique_id)
{
    uint32_t k;
    uint32_t base = *next_unique_id;

    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_linked_items */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_leaders */
    if (prc_bitwrite_uint32(ctx, s, node->num_markups) != 0) return -1;
    for (k = 0; k < node->num_markups; k++)
        if (prc_write_markup_entry(ctx, s, &node->markups[k], base + 2 * k) != 0) return -1;
    *next_unique_id = base + 2 * node->num_markups;

    if (prc_bitwrite_uint32(ctx, s, node->num_markups) != 0) return -1; /* number_of_annotation_entities */
    for (k = 0; k < node->num_markups; k++)
        if (prc_write_markup_annotation_item(ctx, s, base + 2 * k + 1, base + 2 * k) != 0) return -1;
    return 0;
}

static int
prc_write_part(prc_context *ctx, prc_bit_write_state *s, const prc_write_tree_node *node,
    uint32_t biased_style_index, const prc_write_style_map *style_map)
{
    uint32_t k;

    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_ASM_PartDefinition) != 0) return -1;
    if (prc_write_base_with_graphics_default(ctx, s, 0, node->part_name, biased_style_index) != 0) return -1;

    if (prc_bitwrite_double(ctx, s, node->bbox_min[0]) != 0) return -1;
    if (prc_bitwrite_double(ctx, s, node->bbox_min[1]) != 0) return -1;
    if (prc_bitwrite_double(ctx, s, node->bbox_min[2]) != 0) return -1;
    if (prc_bitwrite_double(ctx, s, node->bbox_max[0]) != 0) return -1;
    if (prc_bitwrite_double(ctx, s, node->bbox_max[1]) != 0) return -1;
    if (prc_bitwrite_double(ctx, s, node->bbox_max[2]) != 0) return -1;

    if (prc_bitwrite_uint32(ctx, s, node->num_rep_items) != 0) return -1;
    for (k = 0; k < node->num_rep_items; k++)
        if (prc_write_rep_item_entry(ctx, s, &node->rep_items[k], biased_style_index, style_map) != 0) return -1;

    if (prc_write_markup_data_empty(ctx, s) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_views */
    if (prc_write_user_data_empty(ctx, s) != 0) return -1;
    return 0;
}

static int
prc_write_product(prc_context *ctx, prc_bit_write_state *s, const prc_write_tree_node *node,
    uint32_t unique_id, uint32_t biased_part_index, const prc_write_tree_flat *flat,
    uint32_t biased_style_index, uint32_t *next_markup_unique_id)
{
    uint32_t k;
    uint8_t write_transform = (uint8_t)(node->has_transform && !node->is_identity);

    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_ASM_ProductOccurrence) != 0) return -1;
    if (prc_write_base_with_graphics_default(ctx, s, unique_id, node->name, biased_style_index) != 0) return -1;

    /* ReferencesOfProductOccurrence */
    if (prc_bitwrite_uint32(ctx, s, biased_part_index) != 0) return -1; /* biased_index_part */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;                 /* biased_index_prototype */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1;                 /* biased_index_external_data */
    if (prc_bitwrite_uint32(ctx, s, node->num_children) != 0) return -1;
    for (k = 0; k < node->num_children; k++)
    {
        uint32_t child_index = prc_write_tree_find_index(flat, node->children[k]);
        if (prc_bitwrite_uint32(ctx, s, child_index) != 0) return -1;
    }

    if (prc_bitwrite_uint8(ctx, s, 0) != 0) return -1; /* product_behavior */

    /* ProductInformation (Table 62) */
    if (prc_bitwrite_bit(ctx, s, 0) != 0) return -1;      /* unit_from_CAD_file */
    if (prc_bitwrite_double(ctx, s, 1.0) != 0) return -1; /* unit */
    if (prc_bitwrite_uint8(ctx, s, 0) != 0) return -1;    /* product_information_flags */
    if (prc_bitwrite_int32(ctx, s, 0) != 0) return -1;    /* product_load_status */

    if (prc_bitwrite_bit(ctx, s, write_transform) != 0) return -1;
    if (write_transform)
    {
        int k4;
        if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_MISC_GeneralTransformation) != 0) return -1;
        for (k4 = 0; k4 < 16; k4++)
            if (prc_bitwrite_double(ctx, s, node->transform[k4]) != 0) return -1;
        /* The double a diagnostic-build test schema describes (see
           prc_write_diag_test_schema_version); never written otherwise. */
        if (prc_write_diag_test_schema_version() != 0 && prc_write_diag_test_schema_on_transform())
            if (prc_bitwrite_double(ctx, s, 1.5) != 0) return -1;
    }

    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* entity_ref_count */
    if (prc_write_markup_data(ctx, s, node, next_markup_unique_id) != 0) return -1;
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_views */
    if (prc_bitwrite_bit(ctx, s, 0) != 0) return -1;    /* has_filter */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_display_filters */
    if (prc_bitwrite_uint32(ctx, s, 0) != 0) return -1; /* number_of_scene_parameters */
    if (prc_write_user_data_empty(ctx, s) != 0) return -1;
    return 0;
}

int
prc_write_tree_to_stream(prc_context *ctx, prc_bit_write_state *s,
    const prc_write_tree_node *root, uint32_t *root_biased_index_out,
    uint32_t default_biased_style_index, const prc_write_style_map *style_map)
{
    prc_write_tree_flat flat;
    uint32_t i;
    uint32_t parts_count = 0;
    /* Product occurrence unique_ids occupy 1..flat.count (see prc_write_product's
       caller below); markups start right after, so neither range can collide. */
    uint32_t next_markup_unique_id;
    int ret = PRC_ERROR_INTERNAL;

    if (ctx == NULL || s == NULL || root == NULL)
    {
        prc_error(ctx, PRC_ERROR_INTERNAL, "prc_write_tree_to_stream: invalid arguments\n");
        return PRC_ERROR_INTERNAL;
    }

    if (prc_write_tree_flatten(ctx, root, &flat) != 0)
        return PRC_ERROR_MEMORY;

    for (i = 0; i < flat.count; i++)
        if (prc_write_node_has_part(flat.order[i]))
            parts_count++;

    next_markup_unique_id = flat.count + 1;

    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_ASM_FileStructureTree) != 0) goto fail;
    if (prc_write_content_prc_base_empty(ctx, s) != 0) goto fail;

    if (prc_bitwrite_uint32(ctx, s, parts_count) != 0) goto fail;
    for (i = 0; i < flat.count; i++)
        if (prc_write_node_has_part(flat.order[i]))
            if (prc_write_part(ctx, s, flat.order[i], default_biased_style_index, style_map) != 0) goto fail;

    if (prc_bitwrite_uint32(ctx, s, flat.count) != 0) goto fail;
    {
        uint32_t part_cursor = 0;
        for (i = 0; i < flat.count; i++)
        {
            uint32_t biased_part_index = 0;
            if (prc_write_node_has_part(flat.order[i]))
            {
                part_cursor++;
                biased_part_index = part_cursor;
            }
            if (prc_write_product(ctx, s, flat.order[i], i + 1, biased_part_index, &flat,
                    default_biased_style_index, &next_markup_unique_id) != 0)
                goto fail;
        }
    }

    /* Table 38 PRC_TYPE_ASM_FileStructure internal data */
    if (prc_bitwrite_uint32(ctx, s, PRC_TYPE_ASM_FileStructure) != 0) goto fail;
    if (prc_write_content_prc_base_empty(ctx, s) != 0) goto fail;
    if (prc_bitwrite_uint32(ctx, s, next_markup_unique_id) != 0) goto fail; /* next_available_index */
    /* index_product_occurrence: also a BIASED (1-based) index into
       products[], like root_index in the model section's
       ProductOccurrenceReference -- confirmed against a real PRC stream,
       whose index_product_occurrence equaled its product count, not
       product count minus one. Since the root is always written last,
       that biased index equals flat.count, same as root_biased_index_out
       below. */
    if (prc_bitwrite_uint32(ctx, s, flat.count) != 0) goto fail; /* index_product_occurrence: the root */

    if (prc_write_user_data_empty(ctx, s) != 0) goto fail;

    /* One more 0 bit after the section's last field. No field in Table 47
       or Table 38 accounts for it, but Adobe Acrobat reads it: when the tree
       ended exactly on a byte boundary, Acrobat showed an empty model tree.
       Every one of 2,789 tree sections in a 310-file third-party corpus
       leaves at least one bit after this point, spread evenly from 1 to 8,
       which is what this bit produces. */
    if (prc_bitwrite_bit(ctx, s, 0) != 0) goto fail;

    if (root_biased_index_out != NULL)
        *root_biased_index_out = flat.count; /* root is last: biased index == count */

    ret = 0;
    goto cleanup;

fail:
    ret = s->error ? PRC_ERROR_MEMORY : PRC_ERROR_INTERNAL;

cleanup:
    if (flat.order != NULL) prc_free(ctx, (void *)flat.order);
    return ret;
}
