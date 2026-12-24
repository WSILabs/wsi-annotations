add_executable(unit_tests test_main.cpp test_geometry.cpp test_predicates.cpp test_json.cpp test_capi.cpp test_ml.cpp
  test_numbers.cpp)
target_include_directories(unit_tests PRIVATE ${PROJECT_SOURCE_DIR}/third_party/doctest ${PROJECT_SOURCE_DIR}/core/src)
target_link_libraries(unit_tests PRIVATE wsiannotations_core wsiannotations yyjson)
wsiannotations_warnings(unit_tests)
target_compile_definitions(unit_tests PRIVATE WSIANNOTATIONS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME unit_tests COMMAND unit_tests)

# The conformance corpus (corpus/README.md, "Runner contract"): one line per case.
add_executable(corpus_runner corpus_runner.cpp)
target_link_libraries(corpus_runner PRIVATE wsiannotations_core yyjson)
wsiannotations_warnings(corpus_runner)
add_test(NAME corpus COMMAND corpus_runner ${PROJECT_SOURCE_DIR})
add_test(NAME corpus_comma_locale COMMAND corpus_runner --comma-locale ${PROJECT_SOURCE_DIR})
set_tests_properties(corpus_comma_locale PROPERTIES SKIP_RETURN_CODE 77)

# The C API's DLL next to the test executables on Windows.
if(WIN32 AND WSIANNOTATIONS_SHARED)
  add_custom_command(TARGET unit_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:wsiannotations> $<TARGET_FILE_DIR:unit_tests>)
endif()
