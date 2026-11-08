# Dedicated server: WinSock2 + IOCP room server.
add_executable(Server
    src/main.cpp)

target_link_libraries(Server PRIVATE
    Project::Common
    ws2_32
    mswsock)

set_target_properties(Server PROPERTIES FOLDER "Apps")
