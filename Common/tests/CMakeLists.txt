# Header-only test harness shared by every test executable.
add_library(TestHarness INTERFACE)
target_include_directories(TestHarness INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(CommonTests CommonTests.cpp TestHarness.h)
target_link_libraries(CommonTests PRIVATE Project::Common TestHarness)
set_target_properties(CommonTests PROPERTIES FOLDER "Tests")

add_test(NAME CommonTests COMMAND CommonTests)
