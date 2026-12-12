# The Push 2 surface adapter's core (pure, no I/O, no firmware sources): it builds wherever CppUTest does.
add_executable(SurfaceTests surface_tests.cpp surface_core.cpp surface_mapping.cpp)
target_link_libraries(SurfaceTests PRIVATE CppUTest)
# As the other unit tests build CppUTest: without its leak-checking operator new.
target_compile_definitions(SurfaceTests PRIVATE CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
set_target_properties(SurfaceTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME SurfaceTests COMMAND SurfaceTests)
