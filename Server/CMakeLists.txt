# Dedicated server: WinSock2 + IOCP room server with authoritative, class-specific hit validation.

# Server logic lives in a library so tests can link it without the executable entry point.
set(SERVER_CORE_SOURCES
    # Net (IOCP engine)
    src/Net/IocpCore.h
    src/Net/IocpCore.cpp
    src/Net/PacketHandler.h
    src/Net/SendBufferPool.h
    src/Net/Session.h
    src/Net/Session.cpp
    src/Net/NetworkServer.h
    src/Net/NetworkServer.cpp
    # Game / Room (authoritative world, room thread)
    src/Game/Room/GameRoom.h
    src/Game/Room/GameRoom.cpp
    src/Game/Room/GameRoomHandler.h
    src/Game/Room/GameRoomHandler.cpp)
# Hit validation (Common/Combat) and the enemy pool + FSM (Common/Game) are shared with the offline client.

add_library(ServerCore STATIC ${SERVER_CORE_SOURCES})
add_library(Project::ServerCore ALIAS ServerCore)
target_include_directories(ServerCore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(ServerCore PUBLIC Project::Common ws2_32 mswsock)
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${SERVER_CORE_SOURCES})
set_target_properties(ServerCore PROPERTIES FOLDER "Server")

add_executable(Server src/main.cpp)
target_link_libraries(Server PRIVATE Project::ServerCore)
set_target_properties(Server PROPERTIES FOLDER "Server")

if(PROJECT_BUILD_TESTS)
    add_subdirectory(tests)
endif()
