# nanoprc (WebAssembly / TypeScript)

Client-side WebAssembly + WebGL2 viewer for **3D PDF (`.pdf`)** and **ISO 14739-1 PRC (`.prc`)** files powered by the zero-dependency C99 **nanoPRC** engine.

[![Live Demo](https://img.shields.io/badge/demo-nanoprc.org-0284c7)](https://nanoprc.org)
[![License: AGPL v3](https://img.shields.io/badge/License-AGPL%20v3-blue.svg)](https://github.com/CascadiaVoxel/nanoPRC)
[![Commercial License](https://img.shields.io/badge/Commercial-CascadiaVoxel-0f172a)](https://cascadiavoxel.com)

> **Dual Licensing Notice:** `nanoprc` is dual-licensed by **CascadiaVoxel LLC**. It is free for open-source projects under **AGPL-3.0-or-later**. If you are integrating `nanoprc` into a proprietary web app, SaaS platform, or closed-source product, **[purchase a Commercial License](https://cascadiavoxel.com)** or contact `sales@cascadiavoxel.com`.

---

## Features
* **Full 3D PDF & PRC Support:** Extracts PRC streams from encrypted or unencrypted `.pdf` files, or loads standalone `.prc` models directly in the browser.
* **Built-in B-Rep & NURBS Tessellation:** Automatically tessellates exact CAD geometry when pre-built triangle meshes are not stored in the file.
* **Headless Viewport or Built-in Controls (`showUi`):** Embed a white-label WebGL2 viewport (`showUi: false`) driven by your own React/Vue/HTML UI, or enable the built-in ImGui control panel (`showUi: true`).
* **Programmatic Scene & Camera Control:** Query hierarchical assembly trees (`getModelTree`), toggle part visibility (`setNodeVisibility`), isolate parts (`isolateNode`), and switch saved PDF camera views (`getViews`, `setView`).
* **TypeScript Ready:** Ships with full `.d.ts` type definitions (`PRCNode`, `PRCViewInfo`, `NanoPRCViewer`, `NanoPRCViewerOptions`) and clean async helpers (`loadUrl`, `loadFile`, `loadBuffer`).
* **Hardened C99 Core:** Continuously fuzz-tested (`PRC_ENABLE_UNZIPPED_FUZZ`) for memory safety on untrusted 3D PDFs.

---

## Install

```bash
npm install nanoprc
```

---

## Quick Start (Custom HTML / React / Vue UI)

Set `showUi: false` to hide the built-in ImGui overlay and control camera views, assembly visibility, and part isolation from your own web application UI (see [`examples/custom-ui.html`](examples/custom-ui.html) for a complete runnable sample):

```ts
import { createNanoPRCViewer } from "nanoprc";

const canvas = document.getElementById("viewer-canvas") as HTMLCanvasElement;

const viewer = await createNanoPRCViewer({
  canvas,
  showUi: false,
  locateFile: (path) => `/assets/nanoprc/\({path}`, });  // Load from a URL (or use loadFile(file) / loadBuffer(uint8Array, "part.prc")): await viewer.loadUrl("/models/assembly.pdf");  // Inspect saved PDF camera views & assembly hierarchy: const views = viewer.getViews(); const tree = viewer.getModelTree();  if (views.length > 0) { viewer.setView(views[0].index); }  // Isolate a specific assembly node, or pass null to restore all parts: if (tree && tree.children.length > 0) { viewer.isolateNode(tree.children[0].id); }  // Clean up WebGL2 and WASM resources on component unmount: viewer.dispose(); ```  ## Quick Start (Built-in Control Overlay)  Omit `showUi` (defaults to `true`) to render the built-in interactive control panel for lighting, camera views, and assembly tree inspection:  ```ts import { createNanoPRCViewer } from "nanoprc";  const viewer = await createNanoPRCViewer({ canvas: document.getElementById("viewer-canvas") as HTMLCanvasElement, locateFile: (path) => `/assets/nanoprc/\){path}`,
});

await viewer.loadUrl("/models/assembly.pdf");
```

---

## API Reference

### `createNanoPRCViewer(options)`
Initializes the WebAssembly engine and attaches the WebGL2 renderer to `options.canvas`.

| Option | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `canvas` | `HTMLCanvasElement` | Yes | Target canvas element for WebGL2 rendering. |
| `locateFile` | `(path: string) => string` | No | Custom URL resolver for `mobile_viewer.wasm` and `mobile_viewer.data`. |
| `onStatus` | `(status: string) => void` | No | Progress callback during initial WASM binary download. |
| `showUi` | `boolean` | No | Show (`true`, default) or hide (`false`) the built-in ImGui overlay. |
| `arguments` | `string[]` | No | Optional CLI arguments forwarded to `main()`. |

### `NanoPRCViewer` Methods

#### Model Loading
* **`viewer.loadUrl(url: string): Promise<void>`** — Fetches a `.pdf` or `.prc` file over HTTP and renders it.
* **`viewer.loadFile(file: File | Blob): Promise<void>`** — Loads a user-selected browser `File` or `Blob`.
* **`viewer.loadBuffer(data: ArrayBuffer | Uint8Array, filename?: string): void`** — Loads raw binary `.pdf` or `.prc` bytes directly from memory.

#### UI Overlay Control
* **`viewer.setUiVisible(visible: boolean): void`** — Shows or hides the built-in ImGui control panel at runtime.
* **`viewer.isUiVisible(): boolean`** — Returns whether the built-in ImGui control panel is currently visible.

#### Assembly Tree & Visibility
* **`viewer.getModelTree(): PRCNode | null`** — Returns the hierarchical assembly/part tree (`{ id, name, visible, isPart, children }`).
* **`viewer.setNodeVisibility(nodeId: number, visible: boolean): void`** — Shows or hides a specific assembly or part node by ID.
* **`viewer.isolateNode(nodeId: number | null): void`** — Isolates a single node by ID, or passes `null` / `-1` to restore all parts.

#### Camera & Saved PDF Views
* **`viewer.getViews(): PRCViewInfo[]`** — Lists all saved PDF/PRC camera views (`{ index, name }`).
* **`viewer.setView(indexOrName: number | string): void`** — Smoothly transitions the camera (and applies view cross-sections and `/NA` node overrides) to a saved view by index or name.
* **`viewer.fitToView(): void`** — Resets model rotation and frames the full scene in the viewport.
* **`viewer.setOrthographic(orthographic: boolean): void`** — Toggles between orthographic (`true`) and perspective (`false`) camera projection.

#### Lifecycle
* **`viewer.pause()` / `viewer.resume()`** — Pauses or resumes the `requestAnimationFrame` render loop.
* **`viewer.dispose(): void`** — Exits the render loop and releases WebGL2 and WASM resources.

---

## Commercial Licensing & Custom Engineering
* **Single Product OEM / SaaS License:** Embed `nanoprc` in a closed-source web application or desktop/cloud product without AGPLv3 source-disclosure obligations or provenance marks.
* **Unlimited Internal Enterprise License:** Deploy across unlimited internal manufacturing, MBD, QA, and intranet pipelines.
* **Enterprise Portfolio License:** Unlimited commercial products and SaaS applications under your brand.
* **Custom Integration Sprints:** Need a custom glTF/STEP pipeline, headless server converter, or bespoke viewer UI? Contact `sales@cascadiavoxel.com`.

## Links
* **Live Interactive Demo:** [nanoprc.org](https://nanoprc.org)
* **Commercial Licensing:** [cascadiavoxel.com](https://cascadiavoxel.com)
* **Source Code & C99 API:** [github.com/CascadiaVoxel/nanoPRC](https://github.com/CascadiaVoxel/nanoPRC)
