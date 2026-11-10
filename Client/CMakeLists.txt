# Game client: Win32 window + DirectX 12 renderer + network worker thread + dual-class gameplay.
set(CLIENT_SOURCES
    src/main.cpp
    # Platform
    src/Platform/Window.h
    src/Platform/Window.cpp
    src/Platform/Input.h
    src/Platform/Input.cpp
    src/Platform/Clock.h
    # Renderer
    src/Renderer/D3D12Common.h
    src/Renderer/GpuDevice.h
    src/Renderer/GpuDevice.cpp
    src/Renderer/Mesh.h
    src/Renderer/Mesh.cpp
    src/Renderer/SceneRenderer.h
    src/Renderer/SceneRenderer.cpp
    # Gameplay / Classes
    src/Gameplay/PlayerClass.h
    src/Gameplay/PlayerClass.cpp
    src/Gameplay/FrostArcher.h
    src/Gameplay/LightningSwordsman.h)

# HLSL is compiled at runtime (D3DCompileFromFile) from <exe dir>/shaders, so shader edits need no rebuild.
set(CLIENT_SHADERS
    shaders/Basic.hlsl)
# Listed for the IDE only; stop the Visual Studio generator from running its own HLSL compiler on them.
set_source_files_properties(${CLIENT_SHADERS} PROPERTIES VS_TOOL_OVERRIDE "None")

add_executable(Client WIN32 ${CLIENT_SOURCES} ${CLIENT_SHADERS})
target_include_directories(Client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(Client PRIVATE
    Project::Common
    ws2_32
    d3d12
    dxgi
    dxguid
    d3dcompiler)

add_custom_command(TARGET Client POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders $<TARGET_FILE_DIR:Client>/shaders
    COMMENT "Copying client shaders")

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${CLIENT_SOURCES} ${CLIENT_SHADERS})
set_target_properties(Client PROPERTIES FOLDER "Client")
