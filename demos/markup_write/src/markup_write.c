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

/* ====================================================================
 * nanoPRC write-facility example: a part with one markup callout --
 * PRC_API_WRITE_TESS_KIND_MARKUP (see include/prc_api.h and
 * src/prc_write_markup_tess.c), the format a real CAD-authored 3D PDF uses
 * for dimensions, notes and leader lines. Mirrors demos/teapot_write's
 * shape (build geometry in plain arrays, describe it with the write API,
 * write a .prc and a .pdf, then read both back as a sanity check), with a
 * much simpler part so the markup itself is the point of the example.
 *
 * The part is a flat 10x6 rectangular plate. The markup is a callout near
 * one corner: a lead-line stroke, a small filled-triangle arrowhead at the
 * corner (both the same colour -- the arrowhead leaves has_color at 0 to
 * inherit the stroke's), and a Frame Draw text label at the line's far end.
 * Frame Draw keeps the label a fixed size on screen and facing the camera,
 * regardless of zoom or orientation -- the common choice for callout text.
 *
 * The markup sits on a node of its own (a sibling of the plate's), not
 * bundled onto the plate's -- see prc_api_write_markup's own doc comment.
 * ==================================================================== */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "prc_api.h"

int main(int argc, char *argv[])
{
    const char *output_path = (argc > 1) ? argv[1] : "markup_write.prc";
    const char *pdf_path = (argc > 2) ? argv[2] : "markup_write.pdf";

    /* The plate: a flat rectangle in the XY plane, two triangles. */
    static const double plate_positions[4 * 3] = {
        0, 0, 0,   10, 0, 0,   10, 6, 0,   0, 6, 0 };
    static const double plate_normals[4 * 3] = {
        0, 0, 1,   0, 0, 1,    0, 0, 1,    0, 0, 1 };
    static const uint32_t plate_tris[2 * 3] = { 0, 1, 2,  0, 2, 3 };
    uint32_t plate_face_count = 2;

    /* The callout, near the plate's (10, 6, 0) corner: a lead-line stroke
       from just outside the arrowhead's base out to the label's anchor
       point, and a small arrowhead triangle whose tip sits on the corner. */
    static const double stroke_positions[2 * 3] = {
        8.6, 5.0, 0,   14.0, 9.0, 0 };
    static const double arrow_positions[3 * 3] = {
        8.0, 5.0, 0,   8.6, 5.4, 0,   8.6, 4.6, 0 };
    static const double label_origin[3] = { 14.0, 9.0, 0 };

    prc_context *ctx;
    prc_api_write_tessellation tess[2];
    prc_api_write_rep_item ri;
    prc_api_write_markup_element elements[3];
    prc_api_write_markup markup;
    prc_api_write_node root, plate, pmi;
    prc_api_write_node *root_children[2];
    uint8_t *prc_buf = NULL;
    size_t prc_buf_size = 0;
    FILE *out;
    int code;

    ctx = prc_api_new_context(NULL);
    if (ctx == NULL)
    {
        fprintf(stderr, "prc_api_new_context failed\n");
        return 1;
    }

    /* tess[0]: the plate, written the ordinary way -- see teapot_write.c for
       a fuller explanation of PRC_API_WRITE_TESS_KIND_COMPRESSED. */
    memset(&tess[0], 0, sizeof(tess[0]));
    tess[0].kind = PRC_API_WRITE_TESS_KIND_COMPRESSED;
    tess[0].positions = plate_positions;
    tess[0].num_positions = 4;
    tess[0].normals = plate_normals;
    tess[0].num_normals = 4;
    tess[0].tri_indices = plate_tris;
    tess[0].norm_indices = plate_tris;
    tess[0].num_triangles = 2;
    tess[0].face_tri_counts = &plate_face_count;
    tess[0].num_faces = 1;

    /* tess[1]: the markup. Three elements, in the order they are drawn: the
       lead line (coloured, with a line width of its own), the arrowhead
       (inheriting that colour), then the label. */
    memset(elements, 0, sizeof(elements));

    elements[0].kind = PRC_API_WRITE_MARKUP_STROKE;
    elements[0].positions = stroke_positions;
    elements[0].num_vertices = 2;
    elements[0].has_color = 1;
    elements[0].color[0] = 0.85f; elements[0].color[1] = 0.25f; elements[0].color[2] = 0.0f;
    elements[0].has_line_width = 1;
    elements[0].line_width = 1.5;

    elements[1].kind = PRC_API_WRITE_MARKUP_TRIANGLES;
    elements[1].positions = arrow_positions;
    elements[1].num_vertices = 3;
    /* has_color left at 0: inherits the stroke's orange. */

    /* TEXT has no position field of its own in this format -- it is always
       placed by the block it is in (see prc_api_write_markup_block_t) --
       so a block is required even for a single, unbillboarded label. */
    elements[2].kind = PRC_API_WRITE_MARKUP_TEXT;
    elements[2].text = "Mounting hole, 6.5mm";
    elements[2].text_width = 30.0;
    elements[2].text_height = 6.0;
    elements[2].block = PRC_API_WRITE_MARKUP_FRAME_DRAW;
    memcpy(elements[2].block_origin, label_origin, sizeof(label_origin));

    memset(&tess[1], 0, sizeof(tess[1]));
    tess[1].kind = PRC_API_WRITE_TESS_KIND_MARKUP;
    tess[1].markup_elements = elements;
    tess[1].num_markup_elements = 3;
    tess[1].markup_label = "Mounting hole callout";

    /* The plate's one representation item, referencing tess[0]. */
    memset(&ri, 0, sizeof(ri));
    ri.kind = PRC_API_WRITE_RI_SURFACE;
    ri.biased_tessellation_index = 1;
    ri.is_closed = 0;

    /* The markup entry on the plate's node, referencing tess[1]. Unlike a
       representation item, this is not geometry the node "owns" -- see
       prc_api_write_markup's own doc comment. */
    memset(&markup, 0, sizeof(markup));
    markup.biased_tessellation_index = 2;
    markup.name = "mounting_hole_callout";
    markup.markup_type = PRC_API_WRITE_MARKUP_TYPE_TEXT;

    memset(&plate, 0, sizeof(plate));
    plate.name = "plate";
    plate.part_name = "plate_body";
    plate.rep_items = &ri;
    plate.num_rep_items = 1;
    plate.bbox_min[0] = 0; plate.bbox_min[1] = 0; plate.bbox_min[2] = 0;
    plate.bbox_max[0] = 10.0; plate.bbox_max[1] = 6.0; plate.bbox_max[2] = 0;

    /* The markup lives on a node of its own, a sibling of the plate rather
       than attached to it: a real Acrobat-authored file we compared this
       demo's output against (Basic_PMI_SingleCube.pdf, a simple cube with
       PMI) holds its markups this way -- a dedicated product occurrence
       (there named "3D PMI"), a sibling under the common parent of the
       parts it annotates, not attached to any one part's own node. */
    memset(&pmi, 0, sizeof(pmi));
    pmi.name = "3D PMI";
    pmi.markups = &markup;
    pmi.num_markups = 1;

    /* A pure assembly root with the plate and the PMI node as its two
       children, matching teapot_write's own observation that real-world
       PRC producers nest even a single part one level under a bare
       assembly root. */
    memset(&root, 0, sizeof(root));
    root.name = "markup_demo";
    root_children[0] = &plate;
    root_children[1] = &pmi;
    root.children = root_children;
    root.num_children = 2;

    code = prc_api_write_prc_buffer(ctx, "nanoPRC", &root, tess, 2, &prc_buf, &prc_buf_size);
    if (code != 0)
    {
        fprintf(stderr, "prc_api_write_prc_buffer failed (code %d)\n", code);
        prc_api_print_error_stack(ctx);
        prc_api_release_context(ctx);
        return 1;
    }

    out = fopen(output_path, "wb");
    if (out == NULL || fwrite(prc_buf, 1, prc_buf_size, out) != prc_buf_size)
    {
        fprintf(stderr, "failed to write %s\n", output_path);
        if (out != NULL) fclose(out);
        prc_api_write_prc_buffer_free(ctx, prc_buf);
        prc_api_release_context(ctx);
        return 1;
    }
    fclose(out);
    printf("Wrote %s (%u bytes)\n", output_path, (unsigned)prc_buf_size);

    /* Embed the same bytes in a minimal single-page 3D-annotated PDF, framed
       on the plate's bounding box plus the label's anchor point, so the
       callout is actually in shot. */
    {
        prc_pdf_view_spec view;
        prc_pdf_write_options pdf_opts;
        double center[3] = { 7.0, 4.5, 0.0 };
        double diag_len = 16.0; /* comfortably larger than the model's own diagonal (~16.6) */

        memset(&view, 0, sizeof(view));
        view.name = "Default";
        view.eye[0] = center[0] + diag_len * 1.0;
        view.eye[1] = center[1] - diag_len * 1.3;
        view.eye[2] = center[2] + diag_len * 0.7;
        view.target[0] = center[0];
        view.target[1] = center[1];
        view.target[2] = center[2];
        view.up[0] = 0.0; view.up[1] = 0.0; view.up[2] = 1.0;
        view.is_default = 1;

        memset(&pdf_opts, 0, sizeof(pdf_opts));
        pdf_opts.views = &view;
        pdf_opts.num_views = 1;

        code = prc_api_pdf_embed_prc(ctx, pdf_path, prc_buf, prc_buf_size, &pdf_opts);
        if (code != 0)
        {
            fprintf(stderr, "prc_api_pdf_embed_prc failed (code %d)\n", code);
            prc_api_print_error_stack(ctx);
            prc_api_write_prc_buffer_free(ctx, prc_buf);
            prc_api_release_context(ctx);
            return 1;
        }
        printf("Wrote %s\n", pdf_path);
    }

    prc_api_write_prc_buffer_free(ctx, prc_buf);

    /* Read both files back and confirm the markup is really there -- not
       required to use the write API, just this demo verifying its own
       output, the same way teapot_write.c does for plain geometry. */
    {
        const char *paths[2] = { output_path, pdf_path };
        const char *labels[2] = { "prc", "pdf" };
        int p;

        for (p = 0; p < 2; p++)
        {
            prc_api_data data;
            prc_api_product *model_tree = NULL;
            uint32_t num_parts, num_products, num_markups;

            data = prc_api_open_contents(ctx, paths[p]);
            if (data == NULL)
            {
                fprintf(stderr, "verification: prc_api_open_contents failed for %s\n", paths[p]);
                prc_api_print_error_stack(ctx);
                prc_api_release_context(ctx);
                return 1;
            }

            code = prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups);
            if (code == 0)
                code = prc_api_create_model_tree(ctx, data, &model_tree, num_parts, num_products, num_markups);
            if (code != 0 || num_markups != 1)
            {
                fprintf(stderr, "verification: expected exactly one markup in %s, got %u (code %d)\n",
                    paths[p], num_markups, code);
                prc_api_print_error_stack(ctx);
                prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, model_tree);
                prc_api_release_context(ctx);
                return 1;
            }
            printf("Verification (%s): markups=%u\n", labels[p], num_markups);
            prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, model_tree);
        }
    }

    prc_api_release_context(ctx);
    return 0;
}
