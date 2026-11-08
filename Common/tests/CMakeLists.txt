add_executable(CommonTests CommonTests.cpp)
target_link_libraries(CommonTests PRIVATE Project::Common)
set_target_properties(CommonTests PROPERTIES FOLDER "Tests")

add_test(NAME CommonTests COMMAND CommonTests)
