# The share sync (Dex xdxkitf0): the share folder and the engine's card kept in step at their boundaries. ShareSync is
# the planner, the manifest and the executor over both sides (the card through FatFs, whose ff.c the linking executable
# brings: the firmware's, in the engine); the engine (HostHeadlessProfile's share_sync_engine.cpp) links it.
# ShareSyncTests runs it on its own: the planner, and the executor end to end on a temp share folder and a temp FAT
# image made with mkfs.fat and read back with mtools (dosfstools and mtools, as in deluge-host), through the firmware's
# own ff.c over test_card_image.cpp's disk.
add_library(ShareSync STATIC EXCLUDE_FROM_ALL share_sync_plan.cpp share_sync.cpp share_sync_popup.cpp)
target_include_directories(ShareSync PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/fatfs
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../hosted) # replace_file.h
set_target_properties(ShareSync PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

set(fatfs ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/fatfs)
# The share's flushes run off the firmware's thread (std::async).
find_package(Threads REQUIRED)
target_link_libraries(ShareSync PUBLIC Threads::Threads)

# Its tests are every *_tests.cpp in this folder.
file(GLOB share_sync_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
add_executable(ShareSyncTests ../RunAllTests.cpp ${share_sync_TESTS} test_card_image.cpp
  ${fatfs}/ff.c ${fatfs}/ffunicode.c)
target_link_libraries(ShareSyncTests PRIVATE ShareSync CppUTest)
target_compile_definitions(ShareSyncTests PRIVATE CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
# Which thread puts a file in place, how much a piece reads of the share, and the share's publish and directory flush
# fault seams.
target_link_options(ShareSyncTests PRIVATE LINKER:--wrap=rename LINKER:--wrap=renameat LINKER:--wrap=renameat2
  LINKER:--wrap=fsync LINKER:--wrap=read
  # A computer that writes just as the sync asks who does, and how many reads a piece makes. By whichever name the C
  # library has for its files' offsets and times.
  LINKER:--wrap=fcntl LINKER:--wrap=fcntl64 LINKER:--wrap=__fcntl_time64
  LINKER:--wrap=pread LINKER:--wrap=pread64 LINKER:--wrap=unlinkat
  # A share that is slow, or hangs
  LINKER:--wrap=write LINKER:--wrap=openat LINKER:--wrap=openat64)
set_target_properties(ShareSyncTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME ShareSyncTests COMMAND ShareSyncTests)
