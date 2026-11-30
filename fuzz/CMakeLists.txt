# The readers' fuzz target (clang only).
add_executable(fuzz_read fuzz_read.cpp)
target_link_libraries(fuzz_read PRIVATE wsiannotations_core)
target_compile_options(fuzz_read PRIVATE -fsanitize=fuzzer,address,undefined)
target_link_options(fuzz_read PRIVATE -fsanitize=fuzzer,address,undefined)
