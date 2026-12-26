# nanoprc

**Zero-dependency C99 & WebAssembly SDK for parsing, tessellating, and rendering 3D PDF (PRC) files in the browser.**

[![Live Demo](https://shields.io)](https://nanoprc.org)
[![License: AGPL v3](https://shields.io)](https://github.com)
[![Commercial License](https://shields.io)](https://cascadiavoxel.com)

> **Dual Licensing Notice:** `nanoprc` is dual-licensed by **Cascadia Voxel LLC**. It is free for open-source projects under **AGPL-3.0-or-later**. If you are integrating `nanoprc` into a proprietary web app, SaaS platform, or closed-source product, **[purchase a Commercial License](https://cascadiavoxel.com)** or contact `sales@cascadiavoxel.com`.

---

## Features
* **Full 3D PDF & PRC Support:** Extracts PRC streams from encrypted or unencrypted `.pdf` files, or loads standalone `.prc` models directly in the browser.
* **Built-in B-Rep & NURBS Tessellation:** Automatically tessellates exact CAD geometry when pre-built triangle meshes are not stored in the file.
* **Interactive WebGL2 / OpenGL ES 3.0 Viewer:** Supports assembly trees, part isolation & visibility toggling, cross-sections, PMI markup, and saved PDF camera views.
* **TypeScript Ready:** Ships with full `.d.ts` type definitions and clean async helpers (`loadUrl`, `loadFile`, `loadBuffer`).
* **Hardened C99 Core:** Continuously fuzz-tested (`PRC_ENABLE_UNZIPPED_FUZZ`) for memory safety on untrusted 3D PDFs.

---

## Install

```bash
npm install nanoprc
```

---

## Quick Start (ES Modules / TypeScript / Vite / React)

Ensure `mobile_viewer.wasm` and `mobile_viewer.data` are copied to your public static folder (or configure `locateFile`):

```ts
import { createNanoPRCViewer } from "nanoprc";

const canvas = document.getElementById("viewer-canvas") as HTMLCanvasElement;

const viewer = await createNanoPRCViewer({
  canvas,
  locateFile: (path) => `/assets/nanoprc/${path}`,
});

// Load from a URL:
await viewer.loadUrl("/models/assembly.pdf");

// Or load from an <input type="file"> / drag-and-drop File object:
// await viewer.loadFile(file);

// Or load from an ArrayBuffer / Uint8Array:
// viewer.loadBuffer(uint8Array, "part.prc");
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

### `NanoPRCViewer` Methods
* **`viewer.loadUrl(url: string): Promise<void>`** — Fetches a `.pdf` or `.prc` file over HTTP and renders it.
* **`viewer.loadFile(file: File | Blob): Promise<void>`** — Loads a user-selected browser `File` or `Blob`.
* **`viewer.loadBuffer(data: ArrayBuffer | Uint8Array, filename?: string): void`** — Loads raw binary `.pdf` or `.prc` bytes directly from memory.
* **`viewer.pause()` / `viewer.resume()`** — Pauses or resumes the `requestAnimationFrame` render loop.

---

## Commercial Licensing & Custom Engineering
* **Startup / SaaS Web License:** Embed `nanoprc` in closed-source web applications without AGPLv3 source-disclosure requirements or provenance marks.
* **Enterprise OEM License:** Full C99 source access (`libnanoprc`), Python bindings (`nanoprc-py`), native desktop/server builds, and priority support.
* **Custom Integration Sprints:** Need a custom glTF/STEP pipeline, headless server converter, or bespoke viewer UI? Contact `sales@cascadiavoxel.com`.

## Links
* **Live Interactive Demo:** [nanoprc.org](https://nanoprc.org)
* **Commercial Licensing:** [cascadiavoxel.com](https://cascadiavoxel.com)
* **Source Code & C99 API:** [https://github.com](https://github.com)
