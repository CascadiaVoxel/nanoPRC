#!/usr/bin/env python3
"""Full-assembly OpenGL viewer powered by nanoprc_py.open() and doc.iter_meshes().

Unlike 07_opengl_viewer.py (which inspects single raw tessellations), this example
uses the high-level scene walker (`prc_api_walk_scene`) to render the entire
assembled model with resolved world transforms, visibility, and materials.

Run:
    python python/examples/11_walk_scene_viewer.py path/to/assembly.pdf
"""

from __future__ import annotations

from dataclasses import dataclass
import math
import sys

import glfw
import numpy as np
from OpenGL.GL import *
from OpenGL.GLU import gluPerspective

import nanoprc_py

DEFAULT_DIFFUSE = (0.85, 0.85, 0.9, 1.0)
WIREFRAME_COLOR = (0.15, 0.8, 0.95, 1.0)


@dataclass
class RenderMesh:
    name: str
    vbo: int
    ebo: int
    nbo: int
    index_count: int
    color: tuple[float, float, float, float]


class AssemblyViewer:
    def __init__(self, filename: str) -> None:
        self.filename = filename
        self.window = None
        self.width = 1280
        self.height = 800
        self.mouse_down = False
        self.last_cursor = (0.0, 0.0)
        self.yaw = 35.0
        self.pitch = -20.0
        self.distance = 6.0
        self.offset_x = 0.0
        self.offset_y = 0.0
        self.draw_wireframe = False
        self.use_lighting = True
        self.meshes: list[RenderMesh] = []
        self.scene_center = np.zeros(3, dtype=np.float32)
        self.scene_radius = 1.0

    def run(self) -> None:
        self._init_glfw()
        self._load_assembly()
        self._main_loop()
        self._cleanup()

    def _init_glfw(self) -> None:
        if not glfw.init():
            raise RuntimeError("Failed to initialize GLFW")

        glfw.window_hint(glfw.CONTEXT_VERSION_MAJOR, 2)
        glfw.window_hint(glfw.CONTEXT_VERSION_MINOR, 1)
        glfw.window_hint(glfw.RESIZABLE, True)
        glfw.window_hint(glfw.SAMPLES, 4)

        self.window = glfw.create_window(
            self.width, self.height, f"nanoPRC Assembly Viewer - {self.filename}", None, None
        )
        if not self.window:
            glfw.terminate()
            raise RuntimeError("Failed to create GLFW window")

        glfw.make_context_current(self.window)
        glfw.set_framebuffer_size_callback(self.window, self._on_resize)
        glfw.set_key_callback(self.window, self._on_key)
        glfw.set_mouse_button_callback(self.window, self._on_mouse_button)
        glfw.set_cursor_pos_callback(self.window, self._on_cursor_move)
        glfw.set_scroll_callback(self.window, self._on_scroll)

        glEnable(GL_DEPTH_TEST)
        glEnable(GL_CULL_FACE)
        glCullFace(GL_BACK)
        glEnable(GL_MULTISAMPLE)
        glClearColor(0.08, 0.08, 0.12, 1.0)

    def _load_assembly(self) -> None:
        bounds_min = np.array([np.inf, np.inf, np.inf], dtype=np.float64)
        bounds_max = np.array([-np.inf, -np.inf, -np.inf], dtype=np.float64)

        with nanoprc_py.open(self.filename) as doc:
            for inst in doc.iter_meshes():
                positions = inst.world_positions
                normals = inst.world_normals
                indices = inst.triangles.ravel()
                if positions.size == 0 or indices.size == 0:
                    continue

                bounds_min = np.minimum(bounds_min, positions.min(axis=0))
                bounds_max = np.maximum(bounds_max, positions.max(axis=0))

                if normals.shape != positions.shape:
                    normals = self._compute_smooth_normals(positions, inst.triangles)

                vbo = glGenBuffers(1)
                ebo = glGenBuffers(1)
                nbo = glGenBuffers(1)

                glBindBuffer(GL_ARRAY_BUFFER, vbo)
                glBufferData(GL_ARRAY_BUFFER, positions.nbytes, positions, GL_STATIC_DRAW)

                glBindBuffer(GL_ARRAY_BUFFER, nbo)
                glBufferData(GL_ARRAY_BUFFER, normals.nbytes, normals, GL_STATIC_DRAW)

                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo)
                glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.nbytes, indices, GL_STATIC_DRAW)

                self.meshes.append(
                    RenderMesh(
                        name=inst.name,
                        vbo=vbo,
                        ebo=ebo,
                        nbo=nbo,
                        index_count=int(indices.size),
                        color=inst.diffuse_color or DEFAULT_DIFFUSE,
                    )
                )

        glBindBuffer(GL_ARRAY_BUFFER, 0)
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0)

        if not self.meshes:
            raise RuntimeError("No visible surface meshes found in document")

        center = (bounds_min + bounds_max) * 0.5
        extent = bounds_max - bounds_min
        self.scene_center = center.astype(np.float32)
        self.scene_radius = max(float(np.linalg.norm(extent) * 0.5), 0.1)
        self.distance = self.scene_radius * 2.5

        print(f"Loaded {self.filename}: {len(self.meshes)} flattened mesh instances")
        print("Controls: Left drag = rotate | Scroll = zoom | Arrows = pan | F = wireframe | L = lighting | R = reset | ESC = quit")

    @staticmethod
    def _compute_smooth_normals(positions: np.ndarray, triangles: np.ndarray) -> np.ndarray:
        normals = np.zeros_like(positions, dtype=np.float32)
        p0 = positions[triangles[:, 0]]
        p1 = positions[triangles[:, 1]]
        p2 = positions[triangles[:, 2]]
        fn = np.cross(p1 - p0, p2 - p0)
        np.add.at(normals, triangles[:, 0], fn)
        np.add.at(normals, triangles[:, 1], fn)
        np.add.at(normals, triangles[:, 2], fn)
        lengths = np.linalg.norm(normals, axis=1, keepdims=True)
        valid = lengths > 1e-12
        normals = np.where(valid, normals / np.maximum(lengths, 1e-12), np.array([0.0, 0.0, 1.0], dtype=np.float32))
        return np.ascontiguousarray(normals, dtype=np.float32)

    def _on_resize(self, window, width: int, height: int) -> None:
        self.width = width
        self.height = max(1, height)
        glViewport(0, 0, self.width, self.height)

    def _on_key(self, window, key, scancode, action, mods) -> None:
        if action != glfw.PRESS:
            return
        step = max(self.scene_radius * 0.05, 0.02)
        if key == glfw.KEY_ESCAPE:
            glfw.set_window_should_close(window, True)
        elif key == glfw.KEY_R:
            self.distance = self.scene_radius * 2.5
            self.offset_x = 0.0
            self.offset_y = 0.0
        elif key == glfw.KEY_L:
            self.use_lighting = not self.use_lighting
        elif key == glfw.KEY_F:
            self.draw_wireframe = not self.draw_wireframe
        elif key == glfw.KEY_UP:
            self.offset_y += step
        elif key == glfw.KEY_DOWN:
            self.offset_y -= step
        elif key == glfw.KEY_LEFT:
            self.offset_x -= step
        elif key == glfw.KEY_RIGHT:
            self.offset_x += step

    def _on_mouse_button(self, window, button, action, mods) -> None:
        if button == glfw.MOUSE_BUTTON_LEFT:
            self.mouse_down = action == glfw.PRESS

    def _on_cursor_move(self, window, xpos: float, ypos: float) -> None:
        if not self.mouse_down:
            self.last_cursor = (xpos, ypos)
            return
        dx = xpos - self.last_cursor[0]
        dy = ypos - self.last_cursor[1]
        self.last_cursor = (xpos, ypos)
        self.yaw += float(dx) * 0.35
        self.pitch = max(-89.9, min(89.9, self.pitch + float(dy) * 0.35))

    def _on_scroll(self, window, xoffset: float, yoffset: float) -> None:
        self.distance = max(self.scene_radius * 0.05, min(self.scene_radius * 40.0, self.distance * math.pow(0.92, yoffset)))

    def _render(self) -> None:
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)

        glMatrixMode(GL_PROJECTION)
        glLoadIdentity()
        padding = max(self.scene_radius * 0.25, 0.1)
        near = max(0.01, self.distance - self.scene_radius - padding)
        far = max(near + 1.0, self.distance + self.scene_radius + padding)
        gluPerspective(45.0, self.width / self.height, near, far)

        glMatrixMode(GL_MODELVIEW)
        glLoadIdentity()
        glTranslatef(self.offset_x, self.offset_y, -self.distance)

        if self.use_lighting:
            glEnable(GL_LIGHTING)
            glEnable(GL_LIGHT0)
            glEnable(GL_COLOR_MATERIAL)
            glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE)
            glEnable(GL_NORMALIZE)
            glLightfv(GL_LIGHT0, GL_POSITION, (GLfloat * 4)(1.0, 1.5, 2.0, 0.0))
            glLightfv(GL_LIGHT0, GL_AMBIENT, (GLfloat * 4)(0.18, 0.18, 0.18, 1.0))
            glLightfv(GL_LIGHT0, GL_DIFFUSE, (GLfloat * 4)(0.75, 0.75, 0.75, 1.0))
        else:
            glDisable(GL_LIGHTING)

        glRotatef(self.pitch, 1.0, 0.0, 0.0)
        glRotatef(self.yaw, 0.0, 1.0, 0.0)
        glTranslatef(-float(self.scene_center[0]), -float(self.scene_center[1]), -float(self.scene_center[2]))

        glEnableClientState(GL_VERTEX_ARRAY)
        if self.use_lighting:
            glEnableClientState(GL_NORMAL_ARRAY)
        else:
            glDisableClientState(GL_NORMAL_ARRAY)

        for mesh in self.meshes:
            glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo)
            glVertexPointer(3, GL_FLOAT, 0, None)
            if self.use_lighting:
                glBindBuffer(GL_ARRAY_BUFFER, mesh.nbo)
                glNormalPointer(GL_FLOAT, 0, None)
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo)

            glColor4f(*mesh.color)
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL)
            glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, None)

            if self.draw_wireframe:
                if self.use_lighting:
                    glDisable(GL_LIGHTING)
                glColor4f(*WIREFRAME_COLOR)
                glPolygonMode(GL_FRONT_AND_BACK, GL_LINE)
                glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, None)
                if self.use_lighting:
                    glEnable(GL_LIGHTING)

        glDisableClientState(GL_VERTEX_ARRAY)
        glDisableClientState(GL_NORMAL_ARRAY)
        glBindBuffer(GL_ARRAY_BUFFER, 0)
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0)

    def _main_loop(self) -> None:
        while not glfw.window_should_close(self.window):
            self._render()
            glfw.swap_buffers(self.window)
            glfw.poll_events()

    def _cleanup(self) -> None:
        for mesh in self.meshes:
            glDeleteBuffers(1, [mesh.vbo])
            glDeleteBuffers(1, [mesh.ebo])
            glDeleteBuffers(1, [mesh.nbo])
        if self.window:
            glfw.destroy_window(self.window)
        glfw.terminate()


def main(argv: list[str] | None = None) -> int:
    if argv is None:
        argv = sys.argv[1:]
    if len(argv) != 1:
        print("Usage: python 11_walk_scene_viewer.py path/to/assembly.pdf")
        return 1

    AssemblyViewer(argv[0]).run()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
