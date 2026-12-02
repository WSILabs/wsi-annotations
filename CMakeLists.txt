cmake_minimum_required(VERSION 3.21)
project(wsiannotations VERSION 0.1.0 LANGUAGES C CXX)

# Targets:
#   wsiannotations_geometry  Clipper2 and our operations; no I/O. Also built for the browser.
#   wsiannotations_core      the model and canonical JSON, over the geometry
#   wsiannotations           libwsiannotations, the C API (shared by default)
# Under Emscripten only the geometry and its JavaScript binding are built (js/).

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

option(WSIANNOTATIONS_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
option(WSIANNOTATIONS_SHARED "Build libwsiannotations as a shared library" ON)
option(WSIANNOTATIONS_SANITIZE "Build with ASan and UBSan (GCC and Clang)" OFF)
option(WSIANNOTATIONS_FUZZ "Build the readers' fuzz target (clang)" OFF)

# Fuzz builds instrument every target for coverage, so libFuzzer sees which branches of the
# readers each input reaches (the fuzz target itself links the fuzzer: fuzz/CMakeLists.txt).
if(WSIANNOTATIONS_FUZZ)
  add_compile_options(-fsanitize=fuzzer-no-link)
endif()

if(WSIANNOTATIONS_SANITIZE AND NOT MSVC)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

if(MSVC)
  add_compile_options(/utf-8 /permissive-)
endif()

# C++ exceptions (Clipper2 throws on out-of-range coordinates) become JavaScript errors.
if(EMSCRIPTEN)
  add_compile_options(-fexceptions)
  add_link_options(-fexceptions)
endif()

# Warnings on our own code only; vendored code builds quietly.
function(wsiannotations_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

# ---- third party (vendored) ----
add_library(clipper2 STATIC
  third_party/clipper2/src/clipper.engine.cpp
  third_party/clipper2/src/clipper.offset.cpp
  third_party/clipper2/src/clipper.rectclip.cpp)
target_include_directories(clipper2 SYSTEM PUBLIC third_party/clipper2/include)
# clipper.core.h (2.0.1) uses std::back_inserter without including <iterator>; MSVC's
# library brings it in indirectly, libc++ (Emscripten, macOS) doesn't. Vendored unchanged.
if(NOT MSVC)
  target_compile_options(clipper2 PUBLIC -include iterator)
endif()

# ---- geometry ----
add_library(wsiannotations_geometry STATIC core/geometry/src/geometry.cpp core/geometry/src/predicates.cpp
  core/geometry/src/shapes.cpp core/geometry/src/size.cpp
  core/geometry/src/agreement.cpp
  core/geometry/src/hull_validity.cpp)
wsiannotations_warnings(wsiannotations_geometry)
target_include_directories(wsiannotations_geometry PUBLIC core/geometry/include)
target_link_libraries(wsiannotations_geometry PRIVATE clipper2)

if(EMSCRIPTEN)
  add_subdirectory(js)
  return()
endif()

add_library(yyjson STATIC third_party/yyjson/yyjson.c)
target_include_directories(yyjson SYSTEM PUBLIC third_party/yyjson)

add_library(pugixml STATIC third_party/pugixml/pugixml.cpp)
target_include_directories(pugixml SYSTEM PUBLIC third_party/pugixml)

# ---- core ----
add_library(wsiannotations_core STATIC core/src/json.cpp core/src/formats.cpp core/src/writers.cpp core/src/dicom.cpp core/src/ml.cpp core/src/wkb.cpp core/src/wkt.cpp core/src/ragged.cpp)
wsiannotations_warnings(wsiannotations_core)
target_include_directories(wsiannotations_core PUBLIC core/include)
target_link_libraries(wsiannotations_core PUBLIC wsiannotations_geometry PRIVATE yyjson pugixml)
target_compile_definitions(wsiannotations_core PRIVATE WSIANNOTATIONS_VERSION="${PROJECT_VERSION}")

# ---- C API: libwsiannotations ----
if(WSIANNOTATIONS_SHARED)
  add_library(wsiannotations SHARED capi/src/wsiannotations.cpp)
  target_compile_definitions(wsiannotations PRIVATE WSIANNOTATIONS_BUILDING)
else()
  add_library(wsiannotations STATIC capi/src/wsiannotations.cpp)
  target_compile_definitions(wsiannotations PUBLIC WSIANNOTATIONS_STATIC)
endif()
target_include_directories(wsiannotations PUBLIC capi/include)
wsiannotations_warnings(wsiannotations)
target_link_libraries(wsiannotations PRIVATE wsiannotations_core)
set_target_properties(wsiannotations PROPERTIES OUTPUT_NAME wsiannotations PREFIX lib)
if(NOT SKBUILD)
  # Not in the wheel: it would carry the .so/.dylib version symlinks as copies.
  set_target_properties(wsiannotations PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
endif()

if(SKBUILD)
  # The Python wheel (scikit-build-core): the library next to the package's modules.
  install(TARGETS wsiannotations
    RUNTIME DESTINATION wsiannotations LIBRARY DESTINATION wsiannotations)
else()
  install(TARGETS wsiannotations
    RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
  install(FILES capi/include/wsiannotations.h DESTINATION include)
endif()

if(WSIANNOTATIONS_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(WSIANNOTATIONS_FUZZ)
  add_subdirectory(fuzz)
endif()
