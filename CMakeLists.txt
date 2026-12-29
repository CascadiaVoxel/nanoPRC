cmake_minimum_required(VERSION 3.16 FATAL_ERROR)

project(nano_prc VERSION 0.1.0)

find_package(Git QUIET)

set(PRC_GIT_DESCRIBE "v${PROJECT_VERSION}")
if (GIT_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
	execute_process(
		COMMAND ${GIT_EXECUTABLE} describe --tags --dirty --always --match "v[0-9]*"
		WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
		OUTPUT_VARIABLE PRC_GIT_DESCRIBE
		OUTPUT_STRIP_TRAILING_WHITESPACE
		ERROR_QUIET)
endif()

if (NOT PRC_GIT_DESCRIBE)
	set(PRC_GIT_DESCRIBE "v${PROJECT_VERSION}")
endif()

string(REGEX REPLACE "^v" "" PRC_VERSION_STRING "${PRC_GIT_DESCRIBE}")

configure_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/include/prc_version.h.in"
	"${CMAKE_CURRENT_BINARY_DIR}/generated/prc_version.h"
	@ONLY)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/bin)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)

option(PRC_ENABLE_DEBUG_MEMORY "Enable PRC debug memory tracking" OFF)
option(PRC_ENABLE_UNZIPPED_FUZZ "Enable deterministic fuzzing of unzipped PRC sections" OFF)
option(PRC_ENABLE_EXACT_GEOM_TESS "Make tessellations from exact geometry (B-rep, NURBS) where a file stores no tessellation for it; OFF leaves such geometry out" ON)
option(PRC_ENABLE_DIAG_ENV "Enable PRC_DIAG_*/PRC_TRACE_*/PRC_FUZZ_* runtime diagnostic env-var hooks; OFF removes them from the binary entirely (see include/prc_diag_env.h)" OFF)
option(NANOPRC_ENABLE_BREP "Enable B-Rep write facility (Phase 2)" OFF)
option(NANOPRC_BUILD_DEMOS "Build nanoPRC demo executables" ON)
option(NANOPRC_BUILD_TESTS "Build nanoPRC tests" ON)
option(NANOPRC_BUILD_SDL "Build SDL dependency (needed for viewer demos)" ON)
option(NANOPRC_BUILD_CONVERTERS "Build the OBJ, PLY and glTF/GLB converters in tools/ (git submodules)" OFF)
option(NANOPRC_ENABLE_WINDOWS_GAMEINPUT "Enable SDL GameInput integration on Windows (requires gameinput.h)" OFF)

if (NANOPRC_BUILD_DEMOS AND NOT NANOPRC_BUILD_SDL)
	message(FATAL_ERROR "NANOPRC_BUILD_DEMOS=ON requires NANOPRC_BUILD_SDL=ON")
endif()

if (WIN32 AND NOT NANOPRC_ENABLE_WINDOWS_GAMEINPUT)
	# SDL probes for gameinput.h and enables code paths that require it when found.
	# On clean machines this can be inconsistent across configure/build contexts;
	# force-disable unless explicitly requested.
	set(HAVE_GAMEINPUT_H FALSE CACHE INTERNAL "Disable SDL GameInput header usage" FORCE)
endif()

add_subdirectory(thirdparty) # thirdparty libraries
# demos are added after the library target so demo executables can link
# against the `nano_prc` target defined below

add_definitions(-DPRC_LITTLE_ENDIAN)

# Our source files
set(PRC_CORE_SOURCES
	"src/prc_api.c"
	"src/prc_api_debug.c"
	"src/prc_api_write.c"
	"src/prc_api_write_pdf.c"
	"src/prc_style_api.c"
	"src/prc_tri_primitives_api.c"
	"src/prc_tri_primitives_helper_api.c"
	"src/prc_uncompressed_primitives_api.c"
	"src/prc_bit.c"
	"src/prc_bit_debug.c"
	"src/prc_write_bit.c"
	"src/prc_write_common.c"
	"src/prc_write_compress_tess.c"
	"src/prc_write_tess_3d.c"
	"src/prc_write_wire_tess.c"
	"src/prc_write_markup_tess.c"
	"src/prc_write_global.c"
	"src/prc_write_tree.c"
	"src/prc_write_file_structure.c"
	"src/prc_write_model.c"
	"src/prc_write_ablate.c"
	"src/prc_write_pdf.c"
	"src/prc_write_pdf_3d.c"
	"src/prc_context.c"
	"src/prc_diag_env.c"
	"src/prc_double.c"
	"src/prc_error.c"
	"src/prc_memory.c"
	"src/prc_parse_common.c"
	"src/prc_parse_extra_geometry.c"
	"src/prc_parse_file_structure.c"
	"src/prc_parse_global.c"
	"src/prc_parse_main.c"
	"src/prc_parse_tess.c"
	"src/prc_parse_tree.c"
	"src/prc_pdf.c"
    "src/prc_pdf_dict.c"
	"src/prc_pdf_stream.c"
	"src/prc_pdf_decrypt.c"
	"src/prc_pdf_xref.c"
	"src/prc_release.c"
	"src/prc_schema.c"
	"src/prc_vector_util.c"
	"src/prc_decode_compressed_tess.c"
	"src/prc_decode_markup_tess.c"
	"src/prc_tessellation_exact_geom.c"
	"src/prc_tessellation_exact_geom_curves.c"
	"src/prc_tessellation_exact_geom_utils.c"
    "src/prc_tessellation_exact_geom_ana_iso.c"
	"src/prc_tessellation_exact_geom_core.c"
	"src/prc_tessellation_exact_geom_surfaces.c"
	"src/prc_tessellation_exact_geom_refs.c"
	"src/prc_tessellation_exact_geom_stitch.c"
	)

add_library(nano_prc SHARED ${PRC_CORE_SOURCES})

# Specify C99 Standard
set_property(TARGET nano_prc PROPERTY C_STANDARD 99)

# Make PRC_EXPORT the single gate on the exported surface, on every platform.
#
# On Windows it already is: PRC_EXPORT expands to __declspec(dllexport) and
# nothing else in the build exports anything, so a non-static function is
# simply not in the DLL. On Linux and macOS, PRC_EXPORT expands to
# visibility("default") against translation units that are default-visible
# anyway, so every non-static function in the library lands in
# libnano_prc.so's dynamic symbol table -- exported, interposable, and
# implicitly part of the ABI. The same source therefore exports very
# different sets depending on platform, and `static` rather than PRC_EXPORT
# is what actually holds the POSIX list down.
#
# Deliberately NOT set on prc_static below: tools in tests/internal link it
# and call internal functions directly by declaring them locally, which is
# the whole reason that target exists.
set_property(TARGET nano_prc PROPERTY C_VISIBILITY_PRESET hidden)

# Include directories: keep src/ strictly private; separate build vs. install interfaces
target_include_directories(nano_prc
	PRIVATE
		"${CMAKE_CURRENT_SOURCE_DIR}/src"
	PUBLIC
		"$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
		"$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/generated>"
		"$<INSTALL_INTERFACE:include>"
)

# Link zlib
target_link_libraries(nano_prc PRIVATE zlib)

# Link math library (Linux only)
if (UNIX)
	target_link_libraries(nano_prc PRIVATE m)
endif()

# Specify C99 Standard
set_property(TARGET nano_prc PROPERTY C_STANDARD 99)

target_compile_definitions(nano_prc
	PRIVATE
		PRC_BUILDING_DLL
		PRC_VERSION_STRING="${PRC_VERSION_STRING}"
		PRC_ENABLE_EXACT_GEOM_TESS=$<BOOL:${PRC_ENABLE_EXACT_GEOM_TESS}>
	PUBLIC
		PRC_BUILD_SHARED
		PRC_DEBUG_MEMORY=$<BOOL:${PRC_ENABLE_DEBUG_MEMORY}>
		PRC_ENABLE_UNZIPPED_FUZZ=$<BOOL:${PRC_ENABLE_UNZIPPED_FUZZ}>
		PRC_ENABLE_DIAG_ENV=$<BOOL:${PRC_ENABLE_DIAG_ENV}>
)

# Static twin of nano_prc, built from the same sources, for tests that need
# to call internal (non-PRC_EXPORT) functions directly -- those aren't
# visible across a shared-library boundary on Windows, since PRC_EXPORT is
# the only thing that gets dllexport'd. "src" is PUBLIC here (unlike on
# nano_prc) so test binaries can reach internal headers like prc_bit.h.
add_library(prc_static STATIC ${PRC_CORE_SOURCES})
set_property(TARGET prc_static PROPERTY C_STANDARD 99)
set_property(TARGET prc_static PROPERTY POSITION_INDEPENDENT_CODE ON)
target_include_directories(prc_static PUBLIC "include" "src" "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(prc_static PUBLIC zlib)
if (UNIX)
	target_link_libraries(prc_static PUBLIC m)
endif()
target_compile_definitions(prc_static PRIVATE PRC_VERSION_STRING="${PRC_VERSION_STRING}")
target_compile_definitions(prc_static PUBLIC PRC_STATIC PRC_DEBUG_MEMORY=$<BOOL:${PRC_ENABLE_DEBUG_MEMORY}>)
target_compile_definitions(prc_static PUBLIC PRC_ENABLE_UNZIPPED_FUZZ=$<BOOL:${PRC_ENABLE_UNZIPPED_FUZZ}>)
target_compile_definitions(prc_static PUBLIC PRC_ENABLE_DIAG_ENV=$<BOOL:${PRC_ENABLE_DIAG_ENV}>)
target_compile_definitions(prc_static PRIVATE PRC_ENABLE_EXACT_GEOM_TESS=$<BOOL:${PRC_ENABLE_EXACT_GEOM_TESS}>)

# No fused multiply-add. The compressed tessellation (decoder and writer) is specified in double precision with
# every operation rounded, in an order the specification gives, and a decision in it can turn on the last bit of a
# result: a compiler that computes a * b + c with one rounding (a fused multiply-add) gives different bits, a
# different traversal, and then a different mesh or none. x86-64 compilers do not fuse unless told to (for
# example with -mfma), but ARM64 compilers fuse by default (GCC at -ffp-contract=fast, clang within an
# expression), so on Apple silicon or ARM Linux the decoder would be wrong without this. Measured on prc-db with
# MSVC at /arch:AVX2 /fp:contract: 147 of the 166 files with compressed tessellations decode differently.
# tests/unit/test_fp_contraction.c checks that the library as built does not fuse.
foreach(prc_fp_target nano_prc prc_static)
	target_compile_options(${prc_fp_target} PRIVATE
		$<$<C_COMPILER_FRONTEND_VARIANT:MSVC>:/fp:precise>
		$<$<AND:$<C_COMPILER_ID:Clang>,$<C_COMPILER_FRONTEND_VARIANT:MSVC>>:/clang:-ffp-contract=off>
		$<$<AND:$<NOT:$<C_COMPILER_FRONTEND_VARIANT:MSVC>>,$<OR:$<C_COMPILER_ID:GNU>,$<C_COMPILER_ID:Clang>,$<C_COMPILER_ID:AppleClang>>>:-ffp-contract=off>)
endforeach()

# 1. Check the explicit System Name string set by the NDK/SDK toolchains
if (CMAKE_SYSTEM_NAME STREQUAL "Android" OR CMAKE_SYSTEM_NAME STREQUAL "iOS" OR ANDROID OR IOS)
    set(PRC_BUILDING_FOR_MOBILE TRUE)
else()
    set(PRC_BUILDING_FOR_MOBILE FALSE)
endif()

# UPDATE THIS LINE: Add "OR NANOPRC_BUILD_MOBILE_VIEWER" so Windows can step inside
if (PRC_BUILDING_FOR_MOBILE OR NANOPRC_BUILD_MOBILE_VIEWER)
	add_subdirectory(mobile_viewer)
endif()

# Only build desktop demos and tests if we aren't testing the mobile viewer layout natively
if (NANOPRC_BUILD_DEMOS AND NOT PRC_BUILDING_FOR_MOBILE AND NOT NANOPRC_BUILD_MOBILE_VIEWER)
	add_subdirectory(demos)
endif()

# The converters (prc_obj_rw, prc_ply_rw, prc_glb_rw) are git submodules under tools/. Each builds
# against the nano_prc target defined above and never contains nanoPRC itself, so the submodules do
# not nest. A clone without them still configures: a missing one is reported and skipped.
if (NANOPRC_BUILD_CONVERTERS AND NOT PRC_BUILDING_FOR_MOBILE AND NOT NANOPRC_BUILD_MOBILE_VIEWER)
	foreach(converter prc_obj_rw prc_ply_rw prc_glb_rw)
		if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/${converter}/CMakeLists.txt)
			add_subdirectory(tools/${converter})
		else()
			message(WARNING "NANOPRC_BUILD_CONVERTERS: tools/${converter} is empty; run git submodule update --init --recursive tools")
		endif()
	endforeach()
endif()

if (NANOPRC_BUILD_TESTS AND NOT PRC_BUILDING_FOR_MOBILE AND NOT NANOPRC_BUILD_MOBILE_VIEWER)
	enable_testing()
	include(tests/CMakeLists.txt)
	include(tests/internal/CMakeLists.txt)
	if (NANOPRC_BUILD_DEMOS)
		include(tests/functional/CMakeLists.txt)
	endif()
endif()

include(GNUInstallDirs)

install(TARGETS nano_prc
	EXPORT nano_prcTargets
	RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
	LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
	ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
	INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

# Install public headers (excluding .in templates) and the generated version header
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
	DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
	FILES_MATCHING PATTERN "*.h"
)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/prc_version.h"
	DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(EXPORT nano_prcTargets
	FILE nano_prcTargets.cmake
	NAMESPACE nano_prc::
	DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nano_prc
)
