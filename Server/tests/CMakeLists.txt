add_executable(ServerTests ServerTests.cpp)
target_link_libraries(ServerTests PRIVATE Project::ServerCore TestHarness)
set_target_properties(ServerTests PROPERTIES FOLDER "Tests")

add_test(NAME ServerTests COMMAND ServerTests)
