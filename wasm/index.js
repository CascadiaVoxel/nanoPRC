/* Copyright (C) 2023-2027 CascadiaVoxel LLC

    nanoPRC is free software: you can redistribute it and/or modify it under
    the terms of the GNU Affero General Public License as published by the
    Free Software Foundation, either version 3 of the License, or (at your
    option) any later version.

    nanoPRC is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
    FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
    License for more details.

    You should have received a copy of the GNU Affero General Public License
    along with nanoPRC. If not, see <https://gnu.org>.
*/

import NanoPRCViewerModule from "./mobile_viewer.js";

/**
 * Helper to call a C function returning a heap-allocated UTF-8 string,
 * decode it into a JS string, and free the C buffer immediately.
 */
function callJsonCString(moduleInstance, funcName, fallback) {
    const ptr = moduleInstance.ccall(funcName, "number", [], []);
    if (!ptr) {
        return fallback;
    }
    try {
        const jsonStr = moduleInstance.UTF8ToString(ptr);
        return JSON.parse(jsonStr);
    } catch {
        return fallback;
    } finally {
        moduleInstance._free(ptr);
    }
}

/**
 * Initializes an interactive nanoPRC WebAssembly 3D PDF / PRC viewer.
 *
 * @param {Object} options
 * @param {HTMLCanvasElement} options.canvas - Target WebGL2 canvas element.
 * @param {(path: string, scriptDirectory: string) => string} [options.locateFile] - Custom asset resolver for mobile_viewer.wasm and mobile_viewer.data.
 * @param {(status: string) => void} [options.onStatus] - Optional progress/status callback during WASM download.
 * @param {boolean} [options.showUi=true] - Whether to show the built-in ImGui control panel (set false for custom HTML/React UI).
 * @param {string[]} [options.arguments] - Optional CLI arguments passed to main() (defaults to loading preloaded /triangle.pdf).
 * @returns {Promise<NanoPRCViewer>}
 */
export async function createNanoPRCViewer(options = {}) {
    if (!options.canvas) {
        throw new Error("createNanoPRCViewer requires a 'canvas' HTMLCanvasElement.");
    }

    let dropCounter = 0;
    let disposed = false;

    const moduleInstance = await NanoPRCViewerModule({
        canvas: options.canvas,
        locateFile:
            options.locateFile ||
            ((path) => new URL(`./${path}`, import.meta.url).href),
        setStatus: options.onStatus || undefined,
        arguments: options.arguments || undefined,
    });

    // Apply initial UI visibility preference (defaults to true)
    if (typeof options.showUi === "boolean") {
        moduleInstance.ccall("NanoPRC_SetUiVisible", null, ["number"], [options.showUi ? 1 : 0]);
    }

    // Ensure /tmp exists in Emscripten MEMFS
    try {
        moduleInstance.FS.mkdir("/tmp");
    } catch {
        // Directory already exists
    }

    const assertActive = () => {
        if (disposed) {
            throw new Error("NanoPRCViewer has been disposed.");
        }
    };

    return {
        /** Underlying Emscripten Module instance for advanced low-level access. */
        module: moduleInstance,

        /**
         * Load a 3D PDF (.pdf) or standalone PRC (.prc) from raw bytes.
         * @param {ArrayBuffer | Uint8Array} data
         * @param {string} [filename="model.pdf"]
         */
        loadBuffer(data, filename = "model.pdf") {
            assertActive();
            const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
            const safeName = filename.replace(/[^a-zA-Z0-9._-]/g, "_");
            const virtualPath = `/tmp/nanoprc_${++dropCounter}_${safeName}`;

            moduleInstance.FS.writeFile(virtualPath, bytes);
            moduleInstance.ccall("OnWebFileDropped", null, ["string"], [virtualPath]);
        },

        /**
         * Fetch and load a 3D PDF or .prc file from a URL.
         * @param {string} url
         */
        async loadUrl(url) {
            assertActive();
            const response = await fetch(url);
            if (!response.ok) {
                throw new Error(`Failed to fetch model (${response.status}): ${url}`);
            }
            const buffer = await response.arrayBuffer();
            const urlName = url.split("/").pop()?.split("?")[0] || "remote.pdf";
            this.loadBuffer(buffer, urlName);
        },

        /**
         * Load a 3D PDF or .prc from a browser File or Blob object.
         * @param {File | Blob} file
         */
        async loadFile(file) {
            assertActive();
            const buffer = await file.arrayBuffer();
            const name = "name" in file && file.name ? file.name : "upload.pdf";
            this.loadBuffer(buffer, name);
        },

        /**
         * Show or hide the built-in ImGui control overlay.
         * @param {boolean} visible
         */
        setUiVisible(visible) {
            assertActive();
            moduleInstance.ccall("NanoPRC_SetUiVisible", null, ["number"], [visible ? 1 : 0]);
        },

        /**
         * Returns whether the built-in ImGui overlay is currently visible.
         * @returns {boolean}
         */
        isUiVisible() {
            assertActive();
            return moduleInstance.ccall("NanoPRC_GetUiVisible", "number", [], []) !== 0;
        },

        /**
         * Return the hierarchical assembly/part tree for the currently loaded model.
         * @returns {PRCNode | null}
         */
        getModelTree() {
            assertActive();
            return callJsonCString(moduleInstance, "NanoPRC_GetModelTreeJson", null);
        },

        /**
         * Show or hide a specific node in the assembly tree by its node ID.
         * @param {number} nodeId
         * @param {boolean} visible
         */
        setNodeVisibility(nodeId, visible) {
            assertActive();
            const rc = moduleInstance.ccall(
                "NanoPRC_SetNodeVisibility",
                "number",
                ["number", "number"],
                [nodeId, visible ? 1 : 0]
            );
            if (rc !== 0) {
                throw new Error(`Invalid nodeId: ${nodeId}`);
            }
        },

        /**
         * Isolate a single node (hiding all unrelated parts), or pass -1 / null to show all parts.
         * @param {number | null} nodeId
         */
        isolateNode(nodeId) {
            assertActive();
            const id = nodeId === null || nodeId === undefined ? -1 : nodeId;
            const rc = moduleInstance.ccall("NanoPRC_IsolateNode", "number", ["number"], [id]);
            if (rc !== 0) {
                throw new Error(`Invalid nodeId: ${nodeId}`);
            }
        },

        /**
         * Return all saved PDF / PRC camera views in the loaded document.
         * @returns {PRCViewInfo[]}
         */
        getViews() {
            assertActive();
            return callJsonCString(moduleInstance, "NanoPRC_GetViewsJson", []);
        },

        /**
         * Smoothly transition the camera (and any view cross-sections/overrides) to a saved view.
         * @param {number | string} indexOrName
         */
        setView(indexOrName) {
            assertActive();
            let targetIndex = -1;
            if (typeof indexOrName === "number") {
                targetIndex = indexOrName;
            } else if (typeof indexOrName === "string") {
                const match = this.getViews().find((v) => v.name === indexOrName);
                if (!match) {
                    throw new Error(`View not found: "${indexOrName}"`);
                }
                targetIndex = match.index;
            }
            const rc = moduleInstance.ccall("NanoPRC_SetView", "number", ["number"], [targetIndex]);
            if (rc !== 0) {
                throw new Error(`Invalid view index: ${targetIndex}`);
            }
        },

        /**
         * Reset model rotation and frame the entire scene in the camera viewport.
         */
        fitToView() {
            assertActive();
            moduleInstance.ccall("NanoPRC_FitToView", null, [], []);
        },

        /**
         * Switch between orthographic (true) and perspective (false) camera projection.
         * @param {boolean} orthographic
         */
        setOrthographic(orthographic) {
            assertActive();
            moduleInstance.ccall("NanoPRC_SetOrthographic", null, ["number"], [orthographic ? 1 : 0]);
        },

        /** Pause the WebGL render loop. */
        pause() {
            assertActive();
            moduleInstance.pauseMainLoop?.();
        },

        /** Resume the WebGL render loop. */
        resume() {
            assertActive();
            moduleInstance.resumeMainLoop?.();
        },

        /**
         * Shut down the viewer loop, release WebGL2 resources, and clean up WASM state.
         */
        dispose() {
            if (disposed) {
                return;
            }
            disposed = true;
            moduleInstance.ccall("NanoPRC_Dispose", null, [], []);
        },
    };
}

export { NanoPRCViewerModule };
export default createNanoPRCViewer;
