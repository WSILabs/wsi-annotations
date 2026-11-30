# The browser build of core/geometry: js/dist/wsiannotations-geometry.mjs and .wasm.
add_executable(wsiannotations_js src/bindings.cpp)
target_link_libraries(wsiannotations_js PRIVATE wsiannotations_geometry)
wsiannotations_warnings(wsiannotations_js)
set_target_properties(wsiannotations_js PROPERTIES
  OUTPUT_NAME wsiannotations-geometry
  SUFFIX ".mjs"
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/dist)
target_link_options(wsiannotations_js PRIVATE
  -lembind
  -sMODULARIZE=1
  -sEXPORT_ES6=1
  -sEXPORT_NAME=createGeometryModule
  -sENVIRONMENT=web,worker,node
  -sALLOW_MEMORY_GROWTH=1
  -sFILESYSTEM=0)
