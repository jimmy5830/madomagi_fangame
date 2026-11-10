# Game client: Win32 window + DirectX 12 renderer + network worker thread + dual-class gameplay.
set(CLIENT_SOURCES
    src/main.cpp
    # Platform
    src/Platform/Window.h
    src/Platform/Window.cpp
    src/Platform/Input.h
    src/Platform/Input.cpp
    src/Platform/Clock.h
    # Gameplay / Classes
    src/Gameplay/PlayerClass.h
    src/Gameplay/PlayerClass.cpp
    src/Gameplay/FrostArcher.h
    src/Gameplay/LightningSwordsman.h)

add_executable(Client WIN32 ${CLIENT_SOURCES})
target_include_directories(Client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(Client PRIVATE
    Project::Common
    ws2_32
    d3d12
    dxgi
    dxguid
    d3dcompiler)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${CLIENT_SOURCES})
set_target_properties(Client PROPERTIES FOLDER "Client")
