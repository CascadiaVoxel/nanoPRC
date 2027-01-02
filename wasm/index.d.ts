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
export interface PRCNode {
    /** Stable node identifier within the currently loaded model. */
    id: number;
    /** Product or part name from the PRC assembly tree. */
    name: string;
    /** Whether the node is currently enabled/visible in the scene. */
    visible: boolean;
    /** True if this leaf node represents a geometry part rather than an assembly group. */
    isPart: boolean;
    /** Child nodes in the assembly hierarchy. */
    children: PRCNode[];
}

export interface PRCViewInfo {
    /** Zero-based index of the saved view. */
    index: number;
    /** Display name of the view stored in the 3D PDF or PRC file. */
    name: string;
}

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
    /**
     * Show or hide the built-in ImGui control overlay.
     * Defaults to `true`. Set to `false` when building a custom HTML/React UI.
     */
    showUi?: boolean;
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

    /** Show or hide the built-in ImGui control panel. */
    setUiVisible(visible: boolean): void;
    /** Check whether the built-in ImGui control panel is visible. */
    isUiVisible(): boolean;

    /** Return the hierarchical assembly/part tree for the loaded model. */
    getModelTree(): PRCNode | null;
    /** Show or hide a specific assembly or part node by ID. */
    setNodeVisibility(nodeId: number, visible: boolean): void;
    /** Isolate a single node by ID, or pass `null` / `-1` to restore all parts. */
    isolateNode(nodeId: number | null): void;

    /** Return all saved PDF / PRC camera views in the loaded model. */
    getViews(): PRCViewInfo[];
    /** Transition the camera (and any cross-sections/node overrides) to a saved view by index or name. */
    setView(indexOrName: number | string): void;
    /** Reset model rotation and frame the full scene in the viewport. */
    fitToView(): void;
    /** Toggle orthographic (`true`) or perspective (`false`) camera projection. */
    setOrthographic(orthographic: boolean): void;

    /** Pause the WebGL rendering loop. */
    pause(): void;
    /** Resume the WebGL rendering loop. */
    resume(): void;
    /** Shut down the viewer loop and release WebGL2 / WASM resources. */
    dispose(): void;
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
