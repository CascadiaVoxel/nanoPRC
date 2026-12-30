"""High-level Python API and C-extension bindings for nanoPRC."""

from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass, field
from pathlib import Path
import importlib.machinery
import importlib.util
import os
import sys
from typing import Iterator, Sequence, Union

import numpy as np

_DLL_DIRECTORY_HANDLES = []


def _try_import_local_debug_extension() -> None:
    fullname = __name__ + "._core"
    pkg_dir = Path(__file__).resolve().parent
    repo_root = pkg_dir.parents[2]
    candidates = [
        repo_root / "python" / "build-debug" / "Debug",
        repo_root / "python" / "build" / "Debug",
    ]

    for base in candidates:
        if not base.is_dir():
            continue

        for suffix in importlib.machinery.EXTENSION_SUFFIXES:
            pyd_path = base / ("_core" + suffix)
            if not pyd_path.is_file():
                continue

            loader = importlib.machinery.ExtensionFileLoader(fullname, str(pyd_path))
            spec = importlib.util.spec_from_file_location(
                fullname, str(pyd_path), loader=loader
            )
            if spec is None or spec.loader is None:
                continue

            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
            sys.modules[fullname] = module
            return


def _prefer_local_debug_extension() -> None:
    pkg_dir = Path(__file__).resolve().parent
    repo_root = pkg_dir.parents[2]
    candidates = [
        repo_root / "python" / "build-debug" / "Debug",
        repo_root / "python" / "build" / "Debug",
        repo_root / "build-debug" / "Debug",
        repo_root / "build" / "Debug",
    ]

    for path in candidates:
        if path.is_dir() and any(path.glob("_core*.pyd")):
            str_path = str(path)
            if str_path not in __path__:
                __path__.insert(0, str_path)
            break


def _add_windows_dll_search_paths() -> None:
    if os.name != "nt" or not hasattr(os, "add_dll_directory"):
        return

    pkg_dir = Path(__file__).resolve().parent
    repo_root = pkg_dir.parents[2]
    candidates = [
        pkg_dir,
        repo_root / "build-debug" / "bin" / "Debug",
        repo_root / "build-debug" / "Debug",
        repo_root / "build" / "bin" / "Release",
        repo_root / "build" / "bin" / "Debug",
        repo_root / "build" / "Release",
        repo_root / "build" / "Debug",
    ]

    for path in candidates:
        if path.is_dir():
            handle = os.add_dll_directory(str(path))
            if handle is not None:
                _DLL_DIRECTORY_HANDLES.append(handle)


_prefer_local_debug_extension()
_add_windows_dll_search_paths()
_try_import_local_debug_extension()

from . import _core as _core_mod

Context = _core_mod.Context
Document = _core_mod.Document
ModelNode = _core_mod.ModelNode
View = _core_mod.View
SceneInstance = getattr(_core_mod, "SceneInstance", None)
SceneItemKind = getattr(_core_mod, "SceneItemKind", None)

PRC_API_ERROR_MEMORY = _core_mod.PRC_API_ERROR_MEMORY
PRC_API_ERROR_PARAMETER = _core_mod.PRC_API_ERROR_PARAMETER
PRC_API_ERROR_PARSER = _core_mod.PRC_API_ERROR_PARSER
PRC_API_ERROR_UNSUPPORTED = _core_mod.PRC_API_ERROR_UNSUPPORTED

# Keep import resilient if an older debug _core build is still on disk.
PRC_API_WRITE_RI_SURFACE = getattr(_core_mod, "PRC_API_WRITE_RI_SURFACE", 0)
PRC_API_WRITE_RI_WIRE = getattr(_core_mod, "PRC_API_WRITE_RI_WIRE", 1)
PRC_API_WRITE_TESS_KIND_TRIANGLES = getattr(_core_mod, "PRC_API_WRITE_TESS_KIND_TRIANGLES", 0)
PRC_API_WRITE_TESS_KIND_WIRE = getattr(_core_mod, "PRC_API_WRITE_TESS_KIND_WIRE", 1)
PRC_API_WRITE_TESS_KIND_COMPRESSED = getattr(_core_mod, "PRC_API_WRITE_TESS_KIND_COMPRESSED", 2)
PRC_API_TESS_UNKNOWN = getattr(_core_mod, "PRC_API_TESS_UNKNOWN", 0)
PRC_API_TESS_3D = getattr(_core_mod, "PRC_API_TESS_3D", 1)
PRC_API_TESS_3D_Compressed = getattr(_core_mod, "PRC_API_TESS_3D_Compressed", 2)
PRC_API_TESS_3D_Wire = getattr(_core_mod, "PRC_API_TESS_3D_Wire", 3)
PRC_API_TESS_3D_Wire_Extra = getattr(_core_mod, "PRC_API_TESS_3D_Wire_Extra", 4)
PRC_API_TESS_MarkUp = getattr(_core_mod, "PRC_API_TESS_MarkUp", 5)
PRC_API_EXACT_GEOM = getattr(_core_mod, "PRC_API_EXACT_GEOM", 6)
PRC_API_WRITE_TESS_KIND_MARKUP = getattr(_core_mod, "PRC_API_WRITE_TESS_KIND_MARKUP", 3)

# Functions
get_version = getattr(_core_mod, "get_version", None)
quality_from_string = getattr(_core_mod, "quality_from_string", None)
pdf_view_from_bounds = getattr(_core_mod, "pdf_view_from_bounds", None)

# Enums
Quality = getattr(_core_mod, "Quality", None)
PdfMatchKind = getattr(_core_mod, "PdfMatchKind", None)
TextureKind = getattr(_core_mod, "TextureKind", None)
TextBlockMode = getattr(_core_mod, "TextBlockMode", None)
WriteTextureFormat = getattr(_core_mod, "WriteTextureFormat", None)
WriteTextureFunction = getattr(_core_mod, "WriteTextureFunction", None)
WriteTextureWrap = getattr(_core_mod, "WriteTextureWrap", None)
WriteTextureKind = getattr(_core_mod, "WriteTextureKind", None)
WriteMarkupBlock = getattr(_core_mod, "WriteMarkupBlock", None)
WriteMarkupElementKind = getattr(_core_mod, "WriteMarkupElementKind", None)
WriteMarkupBehavior = getattr(_core_mod, "WriteMarkupBehavior", None)
WriteMarkupType = getattr(_core_mod, "WriteMarkupType", None)


# =========================================================================
# High-Level Read Ergonomics
# =========================================================================

@dataclass
class MeshInstance:
    """Flattened triangle mesh instance with resolved world transform & material."""

    name: str
    product_name: str
    part_name: str
    positions: np.ndarray        # (N, 3) float32 local positions
    normals: np.ndarray          # (N, 3) float32 local normals
    triangles: np.ndarray        # (M, 3) uint32 triangle indices
    transform: np.ndarray        # (4, 4) float64 world transform
    diffuse_color: tuple[float, float, float, float]
    visible: bool
    is_removed: bool
    bounds: tuple[tuple[float, float, float], tuple[float, float, float]] | None = None
    uvs: np.ndarray | None = None
    colors: np.ndarray | None = None

    @property
    def world_positions(self) -> np.ndarray:
        """Return (N, 3) float32 positions transformed into world space."""
        if self.positions.size == 0:
            return self.positions
        rot = self.transform[:3, :3].astype(np.float32)
        trans = self.transform[:3, 3].astype(np.float32)
        return np.ascontiguousarray(self.positions @ rot.T + trans)

    @property
    def world_normals(self) -> np.ndarray:
        """Return (N, 3) float32 unit normals transformed into world space."""
        if self.normals.size == 0:
            return self.normals
        rot = self.transform[:3, :3].astype(np.float32)
        n = self.normals @ rot.T
        norms = np.linalg.norm(n, axis=1, keepdims=True)
        valid = norms > 1e-12
        n = np.where(valid, n / np.maximum(norms, 1e-12), n)
        return np.ascontiguousarray(n)


def _primitives_to_triangles(primitives: Sequence[dict]) -> np.ndarray:
    """Convert PRC graphics primitives (triangles, fans, strips) into (M, 3) uint32."""
    tri_chunks: list[np.ndarray] = []
    for prim in primitives:
        ptype = int(prim["type"])
        idx = np.asarray(prim["indices"], dtype=np.uint32)
        if idx.size < 3:
            continue
        if ptype == 0:  # PRC_API_TRIANGLES
            n_tris = idx.size // 3
            if n_tris > 0:
                tri_chunks.append(idx[: n_tris * 3].reshape((n_tris, 3)))
        elif ptype == 1:  # PRC_API_FAN
            n_tris = idx.size - 2
            base = np.full(n_tris, idx[0], dtype=np.uint32)
            tri_chunks.append(np.column_stack((base, idx[1:-1], idx[2:])))
        elif ptype == 2:  # PRC_API_STRIP
            n_tris = idx.size - 2
            i0 = idx[:-2].copy()
            i1 = idx[1:-1].copy()
            i2 = idx[2:].copy()
            # Flip winding on odd strip triangles
            odd = np.arange(n_tris) % 2 == 1
            i0[odd], i1[odd] = i1[odd], i0[odd]
            tri_chunks.append(np.column_stack((i0, i1, i2)))

    if not tri_chunks:
        return np.empty((0, 3), dtype=np.uint32)
    return np.ascontiguousarray(np.vstack(tri_chunks), dtype=np.uint32)


def _extract_instance_diffuse(face_materials: Sequence[dict]) -> tuple[float, float, float, float]:
    for fm in face_materials:
        if fm.get("is_material", False):
            mat = fm.get("material", {})
            diff = mat.get("diffuse", (0.85, 0.85, 0.9))
            alpha = float(mat.get("diffuse_alpha", 1.0))
            if alpha == 0.0:
                alpha = 1.0
            return (float(diff[0]), float(diff[1]), float(diff[2]), alpha)
    return (0.85, 0.85, 0.9, 1.0)


def iter_meshes(
    doc: Document,
    *,
    include_hidden: bool = False,
    exact_geom_only: bool = False,
) -> Iterator[MeshInstance]:
    """Walk a freshly opened Document and yield flattened MeshInstance objects."""
    instances, _ = doc.walk_scene(
        include_hidden=include_hidden,
        include_extra_wires=False,
        include_markups=False,
        exact_geom_only=exact_geom_only,
    )
    part_kind = int(SceneItemKind.PART) if SceneItemKind is not None else 0
    for inst in instances:
        if inst.kind != part_kind:
            continue
        tris = _primitives_to_triangles(inst.primitives)
        if tris.size == 0 or inst.positions.size == 0:
            continue
        yield MeshInstance(
            name=inst.name,
            product_name=inst.product_name,
            part_name=inst.part_name,
            positions=np.asarray(inst.positions, dtype=np.float32),
            normals=np.asarray(inst.normals, dtype=np.float32),
            triangles=tris,
            transform=np.asarray(inst.transform, dtype=np.float64),
            diffuse_color=_extract_instance_diffuse(inst.face_materials),
            visible=bool(inst.visible),
            is_removed=bool(inst.is_removed),
            bounds=inst.bounds if inst.has_bounds else None,
            uvs=np.asarray(inst.uvs, dtype=np.float32) if inst.uvs.size > 0 else None,
            colors=np.asarray(inst.colors, dtype=np.float32) if inst.colors.size > 0 else None,
        )


# Attach iter_meshes as a method on Document for ergonomic dot-access
if not hasattr(Document, "iter_meshes"):
    Document.iter_meshes = iter_meshes  # type: ignore[attr-defined]


@contextmanager
def open(
    source: Union[str, os.PathLike[str], bytes, bytearray, memoryview],
    *,
    quality: Union[str, "Quality", None] = None,
) -> Iterator[Document]:
    """Context-managed entry point to open a .prc/.pdf file path or byte buffer.

    Example:
        with nanoprc_py.open("assembly.pdf") as doc:
            for mesh in doc.iter_meshes():
                print(mesh.name, mesh.world_positions.shape)
    """
    ctx = Context()
    if quality is not None:
        if isinstance(quality, str):
            ctx.exact_geom_quality = quality_from_string(quality)
        else:
            ctx.exact_geom_quality = quality

    if isinstance(source, (bytes, bytearray, memoryview)):
        doc = ctx.open_buffer(source)
    else:
        doc = ctx.open(os.fspath(source))

    try:
        yield doc
    finally:
        del doc
        del ctx


# =========================================================================
# Typed Write Builders
# =========================================================================

@dataclass
class SurfaceMesh:
    """Triangulated surface tessellation builder."""

    positions: np.ndarray
    tri_indices: np.ndarray
    normals: np.ndarray | None = None
    norm_indices: np.ndarray | None = None
    face_tri_counts: np.ndarray | None = None
    tex_coords: np.ndarray | None = None
    tex_indices: np.ndarray | None = None
    vertex_colors: np.ndarray | None = None
    compressed: bool = True
    tol_mode: str = "relative"
    tol_value: float = 1e-6
    crease_angle_degrees: float = 30.0
    must_calculate_normals: bool = False

    def to_dict(self) -> dict:
        d: dict = {
            "kind": PRC_API_WRITE_TESS_KIND_COMPRESSED if self.compressed else PRC_API_WRITE_TESS_KIND_TRIANGLES,
            "positions": np.asarray(self.positions, dtype=np.float64),
            "tri_indices": np.asarray(self.tri_indices, dtype=np.uint32),
            "tol_mode": self.tol_mode,
            "tol_value": float(self.tol_value),
            "crease_angle_degrees": float(self.crease_angle_degrees),
            "must_calculate_normals": bool(self.must_calculate_normals),
        }
        if self.normals is not None:
            d["normals"] = np.asarray(self.normals, dtype=np.float64)
        if self.norm_indices is not None:
            d["norm_indices"] = np.asarray(self.norm_indices, dtype=np.uint32)
        if self.face_tri_counts is not None:
            d["face_tri_counts"] = np.asarray(self.face_tri_counts, dtype=np.uint32)
        if self.tex_coords is not None:
            d["tex_coords"] = np.asarray(self.tex_coords, dtype=np.float64)
        if self.tex_indices is not None:
            d["tex_indices"] = np.asarray(self.tex_indices, dtype=np.uint32)
        if self.vertex_colors is not None:
            d["vertex_colors"] = np.asarray(self.vertex_colors, dtype=np.uint8)
        return d


@dataclass
class WireElement:
    """Single polyline or closed loop for a WireTessellation."""

    positions: np.ndarray
    is_closed: bool = False
    is_continuous: bool = False
    colors: np.ndarray | None = None

    def to_dict(self) -> dict:
        d: dict = {
            "positions": np.asarray(self.positions, dtype=np.float32),
            "is_closed": bool(self.is_closed),
            "is_continuous": bool(self.is_continuous),
        }
        if self.colors is not None:
            d["colors"] = np.asarray(self.colors, dtype=np.float32)
        return d


@dataclass
class WireTessellation:
    """Wire/polyline tessellation builder."""

    elements: list[WireElement] = field(default_factory=list)

    def to_dict(self) -> dict:
        return {
            "kind": PRC_API_WRITE_TESS_KIND_WIRE,
            "wire_elements": [e.to_dict() for e in self.elements],
        }


@dataclass
class MarkupElement:
    """Single stroke, triangle, or text element inside a MarkupTessellation."""

    kind: int
    positions: np.ndarray | None = None
    is_closed: bool = False
    text: str | None = None
    text_width: float = 0.0
    text_height: float = 0.0
    color: tuple[float, float, float] | None = None
    line_width: float | None = None
    block: int = 0
    block_origin: tuple[float, float, float] = (0.0, 0.0, 0.0)

    def to_dict(self) -> dict:
        d: dict = {
            "kind": int(self.kind),
            "is_closed": bool(self.is_closed),
            "block": int(self.block),
            "block_origin": list(self.block_origin),
        }
        if self.positions is not None:
            d["positions"] = np.asarray(self.positions, dtype=np.float64)
        if self.text is not None:
            d["text"] = self.text
            d["text_width"] = float(self.text_width)
            d["text_height"] = float(self.text_height)
        if self.color is not None:
            d["color"] = list(self.color)
        if self.line_width is not None:
            d["line_width"] = float(self.line_width)
        return d


@dataclass
class MarkupTessellation:
    """PMI / annotation markup tessellation builder."""

    elements: list[MarkupElement] = field(default_factory=list)
    label: str | None = None
    behavior: int = 0

    def to_dict(self) -> dict:
        d: dict = {
            "kind": PRC_API_WRITE_TESS_KIND_MARKUP,
            "markup_elements": [e.to_dict() for e in self.elements],
            "markup_behavior": int(self.behavior),
        }
        if self.label is not None:
            d["markup_label"] = self.label
        return d


@dataclass
class RepItem:
    """Representation item referencing a 1-based tessellation entry."""

    tessellation_index: int
    kind: int = PRC_API_WRITE_RI_SURFACE
    is_closed: bool = False
    color: tuple[float, float, float] | None = None
    alpha: float = 1.0
    shininess: float = 0.3

    def to_dict(self) -> dict:
        d: dict = {
            "kind": int(self.kind),
            "biased_tessellation_index": int(self.tessellation_index),
            "is_closed": bool(self.is_closed),
        }
        if self.color is not None:
            d["has_material"] = True
            d["material_color"] = list(self.color)
            d["material_alpha"] = float(self.alpha)
            d["material_shininess"] = float(self.shininess)
        return d


@dataclass
class MarkupItem:
    """Markup attachment referencing a 1-based MarkupTessellation entry."""

    tessellation_index: int
    name: str | None = None
    markup_type: int = 1  # TEXT
    markup_subtype: int = 0

    def to_dict(self) -> dict:
        d: dict = {
            "biased_tessellation_index": int(self.tessellation_index),
            "markup_type": int(self.markup_type),
            "markup_subtype": int(self.markup_subtype),
        }
        if self.name is not None:
            d["name"] = self.name
        return d


@dataclass
class SceneNode:
    """Assembly tree node builder for write_prc and write_pdf."""

    name: str | None = None
    part_name: str | None = None
    rep_items: list[RepItem] = field(default_factory=list)
    markups: list[MarkupItem] = field(default_factory=list)
    children: list["SceneNode"] = field(default_factory=list)
    transform: np.ndarray | Sequence[float] | None = None
    bbox_min: tuple[float, float, float] = (0.0, 0.0, 0.0)
    bbox_max: tuple[float, float, float] = (0.0, 0.0, 0.0)
    has_empty_part: bool = False

    def to_dict(self) -> dict:
        d: dict = {
            "rep_items": [r.to_dict() for r in self.rep_items],
            "markups": [m.to_dict() for m in self.markups],
            "children": [c.to_dict() for c in self.children],
            "bbox_min": list(self.bbox_min),
            "bbox_max": list(self.bbox_max),
            "has_empty_part": bool(self.has_empty_part),
        }
        if self.name is not None:
            d["name"] = self.name
        if self.part_name is not None:
            d["part_name"] = self.part_name
        if self.transform is not None:
            mat = np.asarray(self.transform, dtype=np.float64)
            if mat.shape == (4, 4):
                # Convert row-major 4x4 NumPy matrix to column-major 16-element list
                col_major = [float(mat[row, col]) for col in range(4) for row in range(4)]
            elif mat.size == 16:
                col_major = [float(v) for v in mat.ravel()]
            else:
                raise ValueError("SceneNode.transform must be shape (4, 4) or 16 elements")
            d["has_transform"] = True
            d["is_identity"] = False
            d["transform"] = col_major
        return d


def _normalize_tess_list(tessellations: Sequence[Union[dict, SurfaceMesh, WireTessellation, MarkupTessellation]]) -> list[dict]:
    return [t.to_dict() if hasattr(t, "to_dict") else t for t in tessellations]


def _normalize_node(root: Union[dict, SceneNode]) -> dict:
    return root.to_dict() if hasattr(root, "to_dict") else root


def write_prc(
    path: Union[str, os.PathLike[str], None],
    root: Union[dict, SceneNode],
    tessellations: Sequence[Union[dict, SurfaceMesh, WireTessellation, MarkupTessellation]],
    *,
    model_name: str = "nanoPRC",
) -> bytes:
    """Encode a scene tree to PRC bytes and optionally save to `path`."""
    ctx = Context()
    root_dict = _normalize_node(root)
    tess_dicts = _normalize_tess_list(tessellations)
    prc_bytes = ctx.write_prc_buffer(model_name, root_dict, tess_dicts)
    if path is not None:
        Path(path).write_bytes(prc_bytes)
    return prc_bytes


def write_pdf(
    pdf_path: Union[str, os.PathLike[str]],
    root: Union[dict, SceneNode],
    tessellations: Sequence[Union[dict, SurfaceMesh, WireTessellation, MarkupTessellation]],
    *,
    model_name: str = "nanoPRC",
    auto_default_view: bool = True,
    options: dict | None = None,
) -> bytes:
    """Encode a scene tree and embed it into a single-page 3D PDF file."""
    ctx = Context()
    root_dict = _normalize_node(root)
    tess_dicts = _normalize_tess_list(tessellations)
    prc_bytes = ctx.write_prc_buffer(model_name, root_dict, tess_dicts)

    embed_opts = dict(options) if options is not None else {}
    if auto_default_view and "views" not in embed_opts and pdf_view_from_bounds is not None:
        bounds = ctx.write_bounds(root_dict, tess_dicts)
        if bounds is not None:
            embed_opts["views"] = [pdf_view_from_bounds(*bounds)]

    ctx.pdf_embed_prc(os.fspath(pdf_path), prc_bytes, embed_opts if embed_opts else None)
    return prc_bytes


__all__ = [
    "Context",
    "Document",
    "ModelNode",
    "View",
    "SceneInstance",
    "SceneItemKind",
    "MeshInstance",
    "SurfaceMesh",
    "WireElement",
    "WireTessellation",
    "MarkupElement",
    "MarkupTessellation",
    "RepItem",
    "MarkupItem",
    "SceneNode",
    "open",
    "iter_meshes",
    "write_prc",
    "write_pdf",
    "get_version",
    "quality_from_string",
    "pdf_view_from_bounds",
    "Quality",
    "PdfMatchKind",
    "TextureKind",
    "TextBlockMode",
    "WriteTextureFormat",
    "WriteTextureFunction",
    "WriteTextureWrap",
    "WriteTextureKind",
    "WriteMarkupBlock",
    "WriteMarkupElementKind",
    "WriteMarkupBehavior",
    "WriteMarkupType",
    "PRC_API_ERROR_MEMORY",
    "PRC_API_ERROR_PARAMETER",
    "PRC_API_ERROR_PARSER",
    "PRC_API_ERROR_UNSUPPORTED",
    "PRC_API_WRITE_RI_SURFACE",
    "PRC_API_WRITE_RI_WIRE",
    "PRC_API_WRITE_TESS_KIND_TRIANGLES",
    "PRC_API_WRITE_TESS_KIND_WIRE",
    "PRC_API_WRITE_TESS_KIND_COMPRESSED",
    "PRC_API_WRITE_TESS_KIND_MARKUP",
    "PRC_API_TESS_UNKNOWN",
    "PRC_API_TESS_3D",
    "PRC_API_TESS_3D_Compressed",
    "PRC_API_TESS_3D_Wire",
    "PRC_API_TESS_3D_Wire_Extra",
    "PRC_API_TESS_MarkUp",
    "PRC_API_EXACT_GEOM",
]
