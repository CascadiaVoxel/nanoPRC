# nanoPRC

## What nanoPRC is

A 3D PDF is an ordinary PDF document that also carries a 3D model, in a 3D annotation that viewers (such as Adobe
Acrobat Reader) let the reader rotate, section and explore on the page. The PDF standard (ISO 32000) allows that 3D model
in one of two formats, U3D (ECMA-363) or PRC (ISO 14739-1). PRC is the richer of the two: it holds an assembly tree of
products and parts, triangle meshes (usually compressed), wires, colours, materials and textures, views, and 3D markup
(product and manufacturing information), and it can also hold exact B-rep and NURBS geometry.

**nanoPRC** is a C99 library that reads and writes PRC. It finds the PRC stream in a PDF, encrypted or not, or reads a bare
`.prc` file, decodes it, and gives the caller the model tree with its triangle meshes, lines, markup, materials,
textures and the visibility of each node through a C API, so that other software can display, convert or analyse the
model without a PDF viewer. Tessellating the exact geometry is currently enabled by default but remains an active
area of effort. In the other direction, it writes PRC from a product tree and meshes that the caller supplies,
and embeds it in a minimal 3D PDF, so that a program can publish its own 3D content as a 3D PDF. nanoPRC does not
draw anything itself: the viewer in `demos/viewer`, the converters to and from OBJ, PLY, glTF and STL, and a Python
binding show how the API is used.

## CI Badges

[![build](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/build.yaml/badge.svg)](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/build.yaml)
[![python-wheels](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-wheels.yaml/badge.svg)](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-wheels.yaml)
[![python-publish](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-publish.yaml/badge.svg)](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-publish.yaml)
[![python-verify-testpypi](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-verify-testpypi.yaml/badge.svg)](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-verify-testpypi.yaml)
[![python-verify-pypi](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-verify-pypi.yaml/badge.svg)](https://github.com/CascadiaVoxel/nanoPRC/actions/workflows/python-verify-pypi.yaml)

## License

nanoPRC is licensed under the GNU Affero General Public License v3.0.
See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party attribution and license summaries.
See https://nanoprc.org for more details.

## Commercial Licensing
For commercial integrations, closed-source desktop software, or embedded enterprise platform applications where AGPLv3 compliance is not viable, a proprietary B2B OEM Commercial License program is available. Please contact sales@cascadiavoxel.com for custom licensing terms and architecture verification bundles.

## Contributing

- Contribution guide: [CONTRIBUTING.md](CONTRIBUTING.md)
- Contributor legal terms and copyright assignment: [CLA.md](CLA.md)

## Building

Ensure all submodules are checked out:

```bash
git submodule update --init --recursive
```

Then, generate the build system using CMake:

```bash
mkdir build
cd build
cmake ..
```

Finally, build the project with the generated build system. You may specify your desired build system by selecting a generator via the `-G` flag when running `cmake`. For example:

```bash
cmake -G "Visual Studio 16 2019" ..
```

The build process in the case of windows is done by opening the solution file in the build directory and building the projects.

Executables are built to the `bin` directory and libraries to the `lib` directory from within the build directory.

The OBJ, PLY and glTF/GLB converters (see below) are git submodules under `tools/` and are not built by
default. To build them with the library, configure with `-DNANOPRC_BUILD_CONVERTERS=ON`; their executables land in the
same `bin` directory.

In the case of Linux, your milage may vary. 
See https://wiki.libsdl.org/SDL3/README-linux#build-dependencies for the dependencies needed for the demo viewer and your flavor of Linux.  The dependencies for just the library are very limited. You will need to make sure you have cmake installed. After the cmake .. command above, you will run make in the build directory to compile the code.  The viewer has been succesfully built and run on WSL.

On macOS, the process is the same but you should not need to do anything special with SDL dependencies. You will need to make sure you have cmake and likely the xcode tools. After the cmake .. command above you will run make in the build directory. The viewer has been built and run on Intel and Apple silicon machines.

###  quick_start
nanoPRC includes several source-code demonstrations that showcase how to use the core library.

| Location | Description |
|--------|-------------|
| demos/quick_start | A simple example on how to open, parse, and make use of the PRC contents |
| demos/viewer | A basic 3D interactive viewer to display PRC models |
| demos/json_export | A utility to create a JSON dump from a PRC model |
| demos/stl_export | A utility to create binary STL mesh files from a PRC model |
| demos/teapot_write | A utility to generate a PRC file of the Utah teapot tessellated from 32 bicubic NURBS patches, demonstrating the write API below |
| demos/stl_import | A utility to import binary or ASCII STL mesh files into PRC/PDF, with vertex welding and automatic multi-part detection |

Conversion to and from other mesh formats is in three companion repositories, each built on this library's
public API:

| Repository | Description |
|--------|-------------|
| [prc_obj_rw](https://github.com/t3dr0/prc_obj_rw) | OBJ export (with MTL and textures) and OBJ import into PRC/PDF |
| [prc_ply_rw](https://github.com/t3dr0/prc_ply_rw) | PLY export and import; mesh2ply, which converts OFF and PLY meshes to clean binary PLY; and ply_colourise, which colours a PLY's vertices by their x, y or z coordinate |
| [prc_glb_rw](https://github.com/t3dr0/prc_glb_rw) | glTF/GLB export and import, with materials, textures and vertex colours; Draco mesh compression (`KHR_draco_mesh_compression`) in both directions in a build configured with `-DPRC_GLB_WITH_DRACO=ON` |

Each is also included here as a git submodule under `tools/`, pinned to a tagged release, and built with the library
when `NANOPRC_BUILD_CONVERTERS` is ON (see Building).

### Writing PRC files

nanoPRC can also write PRC content, using only the public API in `include/prc_api.h` (see the "Write
facility" section of that header for the current, authoritative list of what is and isn't implemented).
`prc_api_write_prc_file`/`prc_api_write_prc_buffer` encode a product/part tree and tessellation data to
a PRC stream; `prc_api_pdf_embed_prc` embeds that stream in a minimal 3D-annotated PDF. Tessellation
can be written as uncompressed triangles, wire geometry, or the fully compressed format. The writing of
PMI (Product Manufacturing Information) is also possible using the nanoPRC API. Geometry is
always tessellated before writing -- PRC also supports writing exact NURBS/B-Rep surfaces directly, but
nanoPRC does not do that yet.  Each representation item can carry its own material (diffuse, ambient, specular and
emissive colours, opacity and shininess) and textures, including opacity-mask and reflection layers
(`prc_api_write_rep_item`), and a tessellation can carry per-vertex colours (`prc_api_write_tessellation`).
An item given no material is written with one shared default material.
A minimal PDF wrapper around generated PRCs allows for external testing in other viewers.

#### Provenance mark

Every file nanoPRC writes carries a provenance mark, so a file it produced can be recognised as AGPL
evidence even if the `"nanoPRC"` producer text has been edited out. The writer puts the application
identifier `"nanoPRC"` in the header's `unique_id_application`, and, separately,
a binary tag in the PRC header data structure with a checksum
of the file's section layout (sizes and offsets only, never geometry or user content).
Both fields are ones viewers ignore; the tag is not the
`"nanoPRC"` text, so a search-and-replace on the producer string leaves it in place.
A provenance verification utility is included that reads the mark from a `.prc` or an uncompressed-stream `.pdf`,
recomputing the checksum from the section layout to confirm it.
This is documented provenance evidence, not a protection measure -- nanoPRC is free (AGPL) software and
anyone may remove the mark from their own copy.

### Exact Geometry Tessellation

Some files store geometry only as exact geometry (B-rep with NURBS and other surfaces) and no
tessellation for it. nanoPRC tessellates such geometry itself, at the quality set with
`prc_api_set_exact_geom_quality` (FAST, MEDIUM or EXACT). This is on by
default. To build without it, so that exact geometry with no stored tessellation is left out, configure with:

```bash
cmake -S . -B build -DPRC_ENABLE_EXACT_GEOM_TESS=OFF
```

### Diagnostic Environment-Variable Hooks

Various internal `PRC_DIAG_*`/`PRC_TRACE_*`/`PRC_FUZZ_*` environment variables gate development-only
tracing and behavior overrides used while debugging specific issues (see inline comments at each call
site in `src/`/`demos/stl_import/` for what an individual one does). By default these hooks don't exist
in the compiled binary at all -- not just inert, actually absent, so there's no runtime cost and no
discoverable/settable surface in a normal build. Enable them at configure time if you need to use one:

```bash
cmake -S . -B build -DPRC_ENABLE_DIAG_ENV=ON
```

#### Using these hooks from Visual Studio on Windows

If you built with `cmake -G "Visual Studio 17 2022" ...` (a `build/` folder full of `.vcxproj`
files rather than a CMake "Open Folder" workspace), the option above is a CMake cache variable, not
something VS's own UI exposes -- re-run that `cmake` command with `-DPRC_ENABLE_DIAG_ENV=ON` (or `OFF`
to strip the hooks back out) against your existing build directory, then rebuild; VS picks up the
regenerated project files next time it builds.

Once the hooks are compiled in, setting the actual `PRC_DIAG_*`/`PRC_TRACE_*`/`PRC_FUZZ_*` variable for
an F5 debugging session only takes effect per-project: Solution Explorer -> right-click the startup
project -> **Properties -> Debugging -> Environment**, one `NAME=value` per line, e.g.
`PRC_DIAG_TRIM_GRID=1`. That setting lives in the project's `.vcxproj.user` file and only applies to
launches through VS's debugger, not to running the `.exe` directly. (If you do use the CMake
"Open Folder" workflow instead, the equivalent is the `"env"` object of a configuration in
`launch.vs.json`.)

For quick iteration outside the debugger, set it for just that PowerShell process instead:

```powershell
$env:PRC_DIAG_TRIM_GRID = "1"
.\build\Debug\scan_prc.exe yourfile.prc
Remove-Item Env:PRC_DIAG_TRIM_GRID
```

Most of these hooks only check whether the variable is *set at all* (`getenv(name) != NULL`), so
`PRC_DIAG_TRIM_GRID=0` still turns one on -- delete the variable entirely (remove the line in VS's
Environment field, or `Remove-Item Env:...` in PowerShell) to turn it back off. A few call sites opt
into checking for a non-`"0"` value instead (e.g. `PRC_DIAG_TESSELLATE_SURFACE`); check the inline
comment at the specific hook you're using if you're not sure which behavior it has.

#### Dumping Huffman code tables

One of these hooks is documented here rather than only in-source, because it answers a question about
the format itself rather than about a particular bug. Setting `PRC_DIAG_HUFF_DUMP` to a path makes the
decoder append, for every Huffman-coded array it reads, the producer's own stored code table together
with the symbol frequencies implied by the decoded array:

```
A <tag> <seq> <num_bits> <elem_size> <num_leaves> <max_code_length> <num_values>
L <leaf_value> <code_length> <code_value> <frequency>
```

`PRC_DIAG_HUFF_TAG` sets the label in the `A` record; the dump is appended, so a corpus can be swept
into one file by running per input with a per-input tag.

The stored table is otherwise unobservable — it is read, used to build the decoding tree, and freed —
and pairing it with the frequencies makes every array in a real file a labelled test case: *these
frequencies produced this table*. ISO 14739 §10.2 declares `HuffmanTreeCalculation` and never defines
it, so the tree an encoder is expected to build is not specified, and real files are the only evidence
available.

`tests/internal/dump_huffman_tables` drives this and reports a census of the results, including the
Kraft sum of the stored code lengths — the property that distinguishes a textbook-optimal tree (sum 1)
from the phantom-wrapped shape real PRC producers emit (sum exactly 1/2, one wasted leading bit).

#### Dumping the compressed tessellation's integer arrays

Setting `PRC_DIAG_DUMP_TESS_ARRAYS` to a path (or `-` for stdout) makes the reader append, for every
compressed tessellation it reads, each of its integer arrays as the file stores them, before any
decoding: one line per array with its name, the number of values and the values themselves, between a
`PRC_TESS_ARRAYS begin file_structure <f> tessellation <n> tolerance <t>` line and a `PRC_TESS_ARRAYS end`
line. `f` is the file structure's index in the file and `n` the tessellation's index in that file
structure's list, counting every kind of tessellation, so a record can be matched to the model tree.
Offsets (`point_array`, `normal_angle_array`, `line_attribute_array`) are printed as signed numbers;
`triangle_face_array` and `point_reference_array` are stored as differences from the value before
(ISO 14739-1 10.9 "Writecompressedindicearray"): each is printed as the reader holds it, added up, and
again on a line named `triangle_face_array.stored` or `point_reference_array.stored` with the differences
as the file stores them.
`PRC_DIAG_DUMP_TESS_ARRAYS_TAG` adds a label to the first line, for sweeping a corpus into one file. A file
nanoPRC writes is dumped by reading it back. The list of arrays is in `src/prc_parse_tess.c`.

A full dump of a large model is very large. For a sweep, set the variable to `-` and pipe the demo's
stdout into a script that reads the records as they arrive (the `PRC_TESS_ARRAYS` lines mark them off
from the demo's own output) and keeps only hashes or histograms; keep full dumps for a few models.

#### Ablating parts of the write pipeline

For measuring how much each stage of the writer contributes to a file's size, these switches turn one
off at a time. Each is on when its variable is set; every file written with them is still valid PRC,
and the writer prints the switches in use on stderr.

| Variable | Effect |
|---|---|
| `PRC_DIAG_ABLATE_NORMALS` | Supplied normals dropped: TRIANGLES entries recalculate (`must_calculate_normals`), COMPRESSED entries take their recalculated-normals path |
| `PRC_DIAG_ABLATE_COLORS` | Vertex colours dropped |
| `PRC_DIAG_ABLATE_TEXTURES` | Texture coordinates, textures and texture layers dropped; materials kept |
| `PRC_DIAG_ABLATE_TINY_TEXTURES` | Every texture image replaced by one 2 x 2 RGB image (red, green, blue, white); texture coordinates kept |
| `PRC_DIAG_ABLATE_HUFFMAN` | Huffman codes built with every value weighted equally (equal-length codes); arrays the format lets the writer leave uncoded are written plain, as they are by default |
| `PRC_DIAG_HUFFMAN_WHERE_OPTIONAL` | Arrays the format lets the writer leave uncoded are Huffman-coded, as the writer did before plain became the default. Set to `1` (or `all`, or empty) for every such array; set to a list of names, separated by commas, for those arrays only: `point_array`, `edge_status_array`, `triangle_face_array`, `normal_angle_array`, `point_color_array`, `line_attribute_array` (for `point_array` and `triangle_face_array`, only their tables of bit lengths can be Huffman-coded). A name that no array has fails the write |
| `PRC_DIAG_ABLATE_DEFLATE` | Every deflated stream stored at zlib level 0 |
| `PRC_DIAG_ABLATE_DUMP_DIR` | Each section's bytes before deflate also written to this directory, for entropy coders tried outside nanoPRC |

Because they act at `prc_api_write_prc_file`/`prc_api_write_prc_buffer`, any writer built on the public
API (`nano_prc_stl_import`, and the OBJ, PLY and glTF importers in the companion repositories) can be measured
unchanged. See
`src/prc_write_ablate.h` for the details of each.

### Deterministic Unzipped-Section Fuzzing

For robustness testing of parser error paths, you can fuzz only the unzipped PRC section buffers
(`schema_globals_unzipped`, `tree_unzipped`, `tessellation_unzipped`, `geometry_unzipped`,
`extra_geometry_unzipped`, `model_unzipped`).

Enable the feature at configure time:

```bash
cmake -S . -B build -DPRC_ENABLE_UNZIPPED_FUZZ=ON
```

Runtime controls (environment variables):

- `PRC_FUZZ_SEED`: integer seed for deterministic replay (same input + same seed = same mutations)
- `PRC_FUZZ_RATE`: average mutation spacing in bytes (default `512`; lower = more mutations)
- `PRC_FUZZ_MAX_MUTATIONS`: per-buffer mutation cap (default `64`)
- `PRC_FUZZ_SECTION`: choose which section(s) to mutate. Options: `schema`, `tree`, `tessellation`,
  `geometry`, `extra`, `model`, `all` (default). Multiple values can be comma-separated.
- `PRC_FUZZ_SECTION_MASK`: optional numeric bitmask override (`1=schema`, `2=tree`,
  `4=tessellation`, `8=geometry`, `16=extra`, `32=model`)
- `PRC_FUZZ_LOG`: optional log path (default `prc_unzipped_fuzz.log`)

Example:

```bash
PRC_FUZZ_SEED=12345 PRC_FUZZ_SECTION=model PRC_FUZZ_RATE=1024 PRC_FUZZ_MAX_MUTATIONS=32 ./your_app
```

The log records seed and per-buffer mutation events so failures can be reproduced exactly.

## Versioning (AGPL Repository)

This repository uses Git-tag-driven versioning:

- Create release tags in the format `vMAJOR.MINOR.PATCH` (example: `v1.4.0`).
- CI derives build metadata from `git describe --tags --dirty --always`.
- Local and CI CMake config generates `prc_version.h` with:
	- `PRC_VERSION`
	- `PRC_GIT_DESCRIBE`

If no matching tag is present, the fallback version is `v0.1.0`.

## Release Process

- Checklist: [RELEASE_CHECKLIST.md](RELEASE_CHECKLIST.md)
- CI tag policy guard: [.github/workflows/tag-policy.yaml](.github/workflows/tag-policy.yaml)

## Documentation

Generate API documentation locally with Doxygen:

```bash
doxygen Doxyfile
```

This writes HTML output to `docs/doxygen/html`.

For strict public API doc checks used in CI (parameter-doc focused):

```bash
doxygen Doxyfile.public
```

Warnings are written to `docs/doxygen/warnings-public.log` and fail the strict check when present.


## Mobile Development Setup (Android & iOS)

This project uses a shared, cross-platform core library (`nano_prc`) managed by CMake. Desktop viewers are developed natively, while mobile applications target Android and iOS via a modular architecture.

### Local Configuration via CMake Presets

To protect the repository from machine-specific absolute file paths, we utilize a dual-preset pattern. The global configurations
are tracked in Git via `CMakePresets.json`, while your personal local paths are isolated in a private file named
`CMakeUserPresets.json` at the root of the project.

You will need to install Android studio and add the Cmake and NDK SDK options.

1. Ensure `CMakeUserPresets.json` is added to your local `.gitignore`.
2. Create a `CMakeUserPresets.json` file at the root of your workspace.
3. Paste the following setup, updating the paths to match your local Android SDK/NDK folder location:

```json
{
  "version": 4,
  "configurePresets": [
    {
      "name": "android-arm64",
      "displayName": "Android ARM64 (Local)",
      "description": "Local build profile targeting your local Android NDK directory",
      "binaryDir": "${sourceDir}/out/build/android-arm64",
      "cacheVariables": {
        "CMAKE_SYSTEM_NAME": "Android",
        "CMAKE_SYSTEM_VERSION": "23",
        "CMAKE_ANDROID_ARCH_ABI": "arm64-v8a",
        "CMAKE_ANDROID_NDK": "C:/Users/YOUR_USERNAME/AppData/Local/Android/Sdk/ndk/YOUR_NDK_VERSION",
        "CMAKE_TOOLCHAIN_FILE": "C:/Users/YOUR_USERNAME/AppData/Local/Android/Sdk/ndk/YOUR_NDK_VERSION/build/cmake/android.toolchain.cmake",
        "CMAKE_MAKE_PROGRAM": "C:/Users/YOUR_USERNAME/AppData/Local/Android/Sdk/cmake/YOUR_CMAKE_VERSION/bin/ninja.exe"
      }
    }
  ]
}
```

### Building the Mobile Viewer in VS Code

1. Open the project root folder in **VS Code**.
2. Install the *CMake Tools* and *C/C++* extensions.
3. Press `Ctrl + Shift + P`, select **`CMake: Select Configure Preset`**, and choose your local preset.
4. Run **`CMake: Configure`**, then hit **`F7`** to build the mobile binaries.

### Windows Native Testing (GLES 3.0 Emulation)

You don't need an Android/iOS toolchain just to iterate on `mobile_viewer`'s rendering code -- a
`windows-gles-testing` preset in `CMakePresets.json` compiles it into an ordinary native Windows
executable (desktop demos/tests disabled) running against an OpenGL ES 3.0 emulation context, so you
can build and debug it directly in Visual Studio/VS Code like any other desktop target.

Command line:

```powershell
C
cmake --build out/build/windows-gles --target mobile_viewer --config Debug
```

Or without the preset, invoking CMake directly from the repo root (never configure from inside
`mobile_viewer/` itself -- it isn't a standalone project and relies on being pulled in via
`add_subdirectory` from the root `CMakeLists.txt`):

```powershell
cmake -S . -B build-mobile -DNANOPRC_BUILD_MOBILE_VIEWER=ON -DNANOPRC_BUILD_DEMOS=OFF -DNANOPRC_BUILD_TESTS=OFF
cmake --build build-mobile --target mobile_viewer
```

In VS Code: `Ctrl + Shift + P` -> **`CMake: Select Configure Preset`** -> **`Windows Desktop (GLES 3.0 Emulation)`** -> **`CMake: Configure`** -> **`F7`**.

For the Web/WASM build (Emscripten), see [mobile_viewer/README.md](mobile_viewer/README.md) instead --
it's driven by `scripts/build_wasm.ps1` rather than a CMake preset.

### macOS Configuration (For iOS Devices & Mac-based Android Builds)

When configuring your development workflow on a macOS build machine, add explicit platform definition 
tags directly inside your local `CMakeUserPresets.json` file. 

This approach configures your local environment dynamically without modifying the global Git configurations:

```json
{
  "version": 4,
  "configurePresets": [
    {
      "name": "ios-device",
      "displayName": "iOS Physical Device (Local Mac)",
      "description": "Generates a native Xcode bundle profile targeting connected iOS devices",
      "binaryDir": "${sourceDir}/out/build/ios-device",
      "cacheVariables": {
        "CMAKE_SYSTEM_NAME": "iOS",
        "CMAKE_OSX_ARCHITECTURES": "arm64",
        "CMAKE_OSX_DEPLOYMENT_TARGET": "16.0"
      }
    },
    {
      "name": "android-mac",
      "displayName": "Android ARM64 (Local Mac NDK)",
      "description": "Cross-compiles for Android from your macOS workspace",
      "binaryDir": "${sourceDir}/out/build/android-mac",
      "cacheVariables": {
        "CMAKE_SYSTEM_NAME": "Android",
        "CMAKE_SYSTEM_VERSION": "23",
        "CMAKE_ANDROID_ARCH_ABI": "arm64-v8a",
        "CMAKE_ANDROID_NDK": "/Users/YOUR_MAC_USERNAME/Library/Android/sdk/ndk/YOUR_NDK_VERSION",
        "CMAKE_TOOLCHAIN_FILE": "/Users/YOUR_MAC_USERNAME/Library/Android/sdk/ndk/YOUR_NDK_VERSION/build/cmake/android.toolchain.cmake"
		"CMAKE_MAKE_PROGRAM": "/Users/YOUR_MAC_USERNAME/Library/Android/Sdk/cmake/YOUR_CMAKE_VERSION/bin/ninja.exe"
      }
    }
  ]
}
```

### Building on macOS

1. Open the project root folder in **VS Code** on your Mac.
2. Open the Command Palette (`Ctrl + Shift + P` or `Cmd + Shift + P` on Mac).
3. Run **`CMake: Select Configure Preset`** and select `iOS Physical Device (Local Mac)`.
4. Trigger **`CMake: Configure`**. 
5. Because CMake detects Apple's ecosystem constraints through `CMAKE_SYSTEM_NAME`, 
   it will automatically select the native **Xcode Generator** backend.
6. It will output a fully linked, structured native **`nano_prc.xcodeproj`** bundle inside your local `out/build/ios-device/` directory.
7. You can then open that generated folder inside the native Apple **Xcode IDE** to apply 
   your official developer certificates, handle application code-signing entitlements, and
   push the 3D viewer directly onto a tethered physical iPhone or iPad!
   
### Rapid Prototyping & Emulator Testing

Automation scripts are isolated inside the `scripts/` directory to automatically deploy
and run graphics loop changes straight onto active emulators.

* **Windows PowerShell:**
  ```powershell
  ./scripts/deploy_android.ps1
  ```
* **macOS Terminal:**
  ```bash
  chmod +x scripts/deploy_android.sh
  ./scripts/deploy_android.sh
  ```