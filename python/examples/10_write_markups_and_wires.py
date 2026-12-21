#!/usr/bin/env python3
"""Write a PRC file (and optional 3D PDF) with materials, wires, and markups,
then reopen it to verify the round-trip read APIs.

Run:
    python python/examples/10_write_markups_and_wires.py out.prc
    python python/examples/10_write_markups_and_wires.py out.prc out.pdf
"""

from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

import nanoprc_py


def build_scene() -> tuple[dict, list[dict]]:
    # 1. Surface tessellation: a 2x2 unit plate on the XY plane (tess index 1)
    plate_positions = np.array([
        [-1.0, -1.0, 0.0],
        [ 1.0, -1.0, 0.0],
        [ 1.0,  1.0, 0.0],
        [-1.0,  1.0, 0.0],
    ], dtype=np.float64)
    plate_normals = np.array([
        [0.0, 0.0, 1.0],
        [0.0, 0.0, 1.0],
        [0.0, 0.0, 1.0],
        [0.0, 0.0, 1.0],
    ], dtype=np.float64)
    plate_tris =np.array([[0, 1, 2], [0, 2, 3]], dtype=np.uint32)

    surface_tess = {
        "kind": nanoprc_py.PRC_API_WRITE_TESS_KIND_TRIANGLES,
        "positions": plate_positions,
        "normals": plate_normals,
        "tri_indices": plate_tris,
        "face_tri_counts": np.array([2], dtype=np.uint32),
    }

    # 2. Wire tessellation: a closed polyline slightly above the plate perimeter (tess index 2)
    border_pts = np.array([
        [-1.0, -1.0, 0.02],
        [ 1.0, -1.0, 0.02],
        [ 1.0,  1.0, 0.02],
        [-1.0,  1.0, 0.02],
    ], dtype=np.float32)

    wire_tess = {
        "kind": nanoprc_py.PRC_API_WRITE_TESS_KIND_WIRE,
        "wire_elements": [
            {
                "positions": border_pts,
                "is_closed": True,
                "is_continuous": True,
            }
        ],
    }

    # 3. Markup tessellation: a leader stroke + screen-aligned callout text (tess index 3)
    leader_pts = np.array([
        [0.4, 0.4, 0.0],
        [1.3, 1.1, 0.8],
        [1.6, 1.1, 0.8],
    ], dtype=np.float64)

    text_anchor = np.array([[1.65, 1.1, 0.8]], dtype=np.float64)

    markup_tess = {
        "kind": nanoprc_py.PRC_API_WRITE_TESS_KIND_MARKUP,
        "markup_label": "Datum Callout",
        "markup_behavior": int(
            nanoprc_py.WriteMarkupBehavior.ZOOMABLE | nanoprc_py.WriteMarkupBehavior.ON_TOP
        ),
        "markup_elements": [
            {
                "kind": int(nanoprc_py.WriteMarkupElementKind.STROKE),
                "positions": leader_pts,
                "color": [0.95, 0.25, 0.15],
                "line_width": 2.0,
            },
            {
                "kind": int(nanoprc_py.WriteMarkupElementKind.TEXT),
                "positions": text_anchor,
                "text": "PLATE 2.0 x 2.0",
                "text_width": 0.9,
                "text_height": 0.18,
                "color": [0.1, 0.1, 0.1],
                "block": int(nanoprc_py.WriteMarkupBlock.FRAME_DRAW),
                "block_origin": [1.65, 1.1, 0.8],
            },
        ],
    }

    plate_node = {
        "name": "base_plate",
        "part_name": "plate_part",
        "rep_items": [
            {
                "kind": nanoprc_py.PRC_API_WRITE_RI_SURFACE,
                "biased_tessellation_index": 1,
                "is_closed": False,
                "has_material": True,
                "material_color": [0.22, 0.52, 0.82],
                "material_alpha": 1.0,
                "material_shininess": 0.6,
            },
            {
                "kind": nanoprc_py.PRC_API_WRITE_RI_WIRE,
                "biased_tessellation_index": 2,
            },
        ],
        "markups": [
            {
                "name": "Callout_1",
                "biased_tessellation_index": 3,
                "markup_type": int(nanoprc_py.WriteMarkupType.TEXT),
            }
        ],
        "bbox_min": [-1.0, -1.0, -0.05],
        "bbox_max": [1.0, 1.0, 0.05],
    }

    root = {
        "name": "annotated_assembly",
        "children": [plate_node],
    }

    return root, [surface_tess, wire_tess, markup_tess]


def verify_roundtrip(ctx: nanoprc_py.Context, prc_path: Path) -> None:
    doc = ctx.open(str(prc_path))
    print(f"Reopened {prc_path}: is_open={doc.is_open}, written_by_nanoprc={doc.written_by_nanoprc}")

    doc.prepare_model_tree()
    root = doc.create_model_tree()
    print(f"Root '{root.name}': visible={root.visible}, children={root.num_children}")

    num_tess, num_line_tess = doc.tessellation_counts()
    print(f"Tessellations: {num_tess}, line tessellations: {num_line_tess}")

    for idx in range(num_tess):
        info = doc.tessellation_info(idx)
        print(f"  Tess {idx}: name={info['name']!r}, type={info['type']}")
        if info["type"] == nanoprc_py.PRC_API_TESS_MarkUp:
            num_texts = doc.number_of_text_primitives(idx)
            for ti in range(num_texts):
                tp = doc.get_text_primitive(idx, ti)
                print(f"    Text[{ti}]: {tp['text']!r} mode={tp['mode']} origin={tp['origin']}")


def main(argv: list[str] | None = None) -> int:
    if argv is None:
        argv = sys.argv[1:]

    out_prc = Path(argv[0]) if len(argv) >= 1 else Path("markups_and_wires.prc")
    out_pdf = Path(argv[1]) if len(argv) >= 2 else None

    ctx = nanoprc_py.Context()
    root, tess_list = build_scene()

    prc_bytes = ctx.write_prc_buffer("nanoPRC", root, tess_list)
    out_prc.write_bytes(prc_bytes)
    print(f"Wrote {out_prc} ({len(prc_bytes)} bytes)")

    if out_pdf is not None:
        bounds = ctx.write_bounds(root, tess_list)
        views = [nanoprc_py.pdf_view_from_bounds(*bounds)] if bounds is not None else []
        ctx.pdf_embed_prc(str(out_pdf), prc_bytes, {"views": views})
        print(f"Wrote {out_pdf}")

    verify_roundtrip(ctx, out_prc)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
