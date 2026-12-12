# The firmware run headless (the headless host profile, see ../firmware): start-up, scheduler, card and songs. Built
# when DELUGE_HOST_MAIN_LOOP turns it on.
if (DELUGE_HOST_MAIN_LOOP)
  add_executable(HeadlessTests headless_tests.cpp)
  target_link_libraries(HeadlessTests PRIVATE HostHeadlessProfile)
  target_link_options(HeadlessTests PRIVATE -Wl,--gc-sections)
  set_target_properties(HeadlessTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
