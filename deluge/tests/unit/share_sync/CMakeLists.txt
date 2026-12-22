# The share sync (Dex xdxkitf0): the share folder and the engine's card kept in step at their boundaries. ShareSync is
# the planner, the manifest and the executor over both sides (the card through FatFs); the engine (HostHeadlessProfile's
# share_sync_engine.cpp) links it. ShareSyncTests runs it on its own: the planner, and the executor end to end on a temp
# share folder and a temp FAT image made with mkfs.fat, read back with mtools (test_card_image.cpp is its disk).
add_library(ShareSync STATIC EXCLUDE_FROM_ALL share_sync_plan.cpp)
target_include_directories(ShareSync PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/fatfs)
set_target_properties(ShareSync PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

add_executable(ShareSyncTests ../RunAllTests.cpp share_sync_plan_tests.cpp)
target_link_libraries(ShareSyncTests PRIVATE ShareSync CppUTest)
target_compile_definitions(ShareSyncTests PRIVATE CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
set_target_properties(ShareSyncTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME ShareSyncTests COMMAND ShareSyncTests)
