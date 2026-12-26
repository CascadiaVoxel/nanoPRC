import NanoPRCViewerModule from "./mobile_viewer.js";

/**
 * Initializes an interactive nanoPRC WebAssembly 3D PDF / PRC viewer.
 *
 * @param {Object} options
 * @param {HTMLCanvasElement} options.canvas - Target WebGL2 canvas element.
 * @param {(path: string, scriptDirectory: string) => string} [options.locateFile] - Custom asset resolver for mobile_viewer.wasm and mobile_viewer.data.
 * @param {(status: string) => void} [options.onStatus] - Optional progress/status callback during WASM download.
 * @param {string[]} [options.arguments] - Optional CLI arguments passed to main() (defaults to loading preloaded /triangle.pdf).
 * @returns {Promise<NanoPRCViewer>}
 */
export async function createNanoPRCViewer(options = {}) {
    if (!options.canvas) {
        throw new Error("createNanoPRCViewer requires a 'canvas' HTMLCanvasElement.");
    }

    let dropCounter = 0;

    const moduleInstance = await NanoPRCViewerModule({
        canvas: options.canvas,
        locateFile:
            options.locateFile ||
            ((path) => new URL(`./${path}`, import.meta.url).href),
        setStatus: options.onStatus || undefined,
        arguments: options.arguments || undefined,
    });

    // Ensure /tmp exists in Emscripten MEMFS
    try {
        moduleInstance.FS.mkdir("/tmp");
    } catch {
        // Directory already exists
    }

    return {
        /** Underlying Emscripten Module instance for advanced low-level access. */
        module: moduleInstance,

        /**
         * Load a 3D PDF (.pdf) or standalone PRC (.prc) from raw bytes.
         * @param {ArrayBuffer | Uint8Array} data
         * @param {string} [filename="model.pdf"]
         */
        loadBuffer(data, filename = "model.pdf") {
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
            const response = await fetch(url);
            if (!response.ok) {
                throw new Error(`Failed to fetch model (${response.status}): ${url}`);
            }
            const buffer = await response.arrayBuffer();
            const urlName = url.split("/").pop()?.split("?")[0] || "remote.pdf";
            this.loadBuffer(buffer, urlName);
        },

        /**
         * Load a 3D PDF or .prc from a browser File or Blob object (e.g., <input type="file"> or drag-and-drop).
         * @param {File | Blob} file
         */
        async loadFile(file) {
            const buffer = await file.arrayBuffer();
            const name = "name" in file && file.name ? file.name : "upload.pdf";
            this.loadBuffer(buffer, name);
        },

        /** Pause the WebGL render loop. */
        pause() {
            moduleInstance.pauseMainLoop?.();
        },

        /** Resume the WebGL render loop. */
        resume() {
            moduleInstance.resumeMainLoop?.();
        },
    };
}

export { NanoPRCViewerModule };
export default createNanoPRCViewer;
