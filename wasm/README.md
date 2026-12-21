# nanoprc

WebAssembly viewer and bindings for reading, rendering, and inspecting PRC and PDF-embedded PRC 3D data with **nanoPRC**.

For project details, see [nanoprc.org](https://nanoprc.org). For commercial licensing, see [cascadiavoxel.com](https://cascadiavoxel.com) or contact `sales@cascadiavoxel.com`.

## Features

- Parse and load standalone `.prc` and PDF-embedded PRC 3D models in the browser
- Interactive WebGL / OpenGL ES 3.0 3D viewer (`NanoPRCViewerModule`)
- Model tree, views, cross-sections, and face-level geometry inspection

## Install

```bash
npm install nanoprc
```

## Quick Start

Serve `mobile_viewer.js`, `mobile_viewer.wasm`, and `mobile_viewer.data` from the same directory (or configure `locateFile` to point to your static asset path):

```html
<canvas id="canvas" width="800" height="600"></canvas>
<script src="./mobile_viewer.js"></script>
<script>
  NanoPRCViewerModule({
    canvas: document.getElementById("canvas"),
    locateFile: (path) => `./${path}`,
  }).then((instance) => {
    console.log("nanoPRC WASM viewer initialized", instance);
  });
</script>
```

## Included Files

- `mobile_viewer.js` — Emscripten JavaScript module loader (`NanoPRCViewerModule`)
- `mobile_viewer.wasm` — Compiled WebAssembly binary
- `mobile_viewer.data` — Preloaded virtual filesystem assets

## License

nanoPRC is dual-licensed by **Cascadia Voxel LLC**:

- **Open Source:** Licensed under the **GNU Affero General Public License v3.0 (`AGPL-3.0-or-later`)**. See `LICENSE` for full terms and `THIRD_PARTY_NOTICES.md` for third-party attribution and license summaries.
- **Commercial:** For commercial integrations, closed-source applications, or embedded enterprise platforms where AGPLv3 compliance is not viable, a proprietary B2B OEM Commercial License is available from [Cascadia Voxel LLC](https://cascadiavoxel.com) (`sales@cascadiavoxel.com`).

## Links

- Homepage: https://nanoprc.org
- Commercial Licensing: https://cascadiavoxel.com
- Source Repository: https://github.com/CascadiaVoxel/nanoPRC
- Issue Tracker: https://github.com/CascadiaVoxel/nanoPRC/issues
- WASM Build Docs: `mobile_viewer/README.md` (`scripts/build_wasm.ps1`)