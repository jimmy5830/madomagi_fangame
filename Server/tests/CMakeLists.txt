add_executable(ServerTests ServerTests.cpp)
target_link_libraries(ServerTests PRIVATE Project::ServerCore TestHarness)
set_target_properties(ServerTests PROPERTIES FOLDER "Tests")
add_test(NAME ServerTests COMMAND ServerTests)

# Loopback integration tests for the IOCP engine (real sockets on 127.0.0.1).
add_executable(NetTests NetTests.cpp)
target_link_libraries(NetTests PRIVATE Project::ServerCore TestHarness)
set_target_properties(NetTests PROPERTIES FOLDER "Tests")
add_test(NAME NetTests COMMAND NetTests)
set_tests_properties(NetTests PROPERTIES TIMEOUT 60)
