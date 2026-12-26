export interface NanoPRCViewerOptions {
    /** Target WebGL2 canvas element where the 3D model will be rendered. */
    canvas: HTMLCanvasElement;
    /**
     * Custom resolver for locating `mobile_viewer.wasm` and `mobile_viewer.data`
     * when served from a custom static asset path or CDN.
     */
    locateFile?: (path: string, scriptDirectory: string) => string;
    /** Optional callback for Emscripten download/initialization status updates. */
    onStatus?: (status: string) => void;
    /** Optional arguments passed to the viewer entry point. */
    arguments?: string[];
}

export interface NanoPRCViewer {
    /** Raw Emscripten WebAssembly module instance. */
    readonly module: Record<string, unknown>;
    /** Load a 3D PDF (`.pdf`) or PRC (`.prc`) model from an ArrayBuffer or Uint8Array. */
    loadBuffer(data: ArrayBuffer | Uint8Array, filename?: string): void;
    /** Fetch and load a 3D PDF or PRC model from a URL. */
    loadUrl(url: string): Promise<void>;
    /** Load a 3D PDF or PRC model from a browser `File` or `Blob`. */
    loadFile(file: File | Blob): Promise<void>;
    /** Pause the WebGL rendering loop. */
    pause(): void;
    /** Resume the WebGL rendering loop. */
    resume(): void;
}

/**
 * Initialize a nanoPRC WebAssembly 3D PDF & PRC viewer on the given canvas.
 */
export function createNanoPRCViewer(
    options: NanoPRCViewerOptions
): Promise<NanoPRCViewer>;

export function NanoPRCViewerModule(
    moduleArg?: Record<string, unknown>
): Promise<Record<string, unknown>>;

export default createNanoPRCViewer;
