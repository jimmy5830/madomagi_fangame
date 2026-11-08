# Game client: Win32 window + DirectX 12 renderer + network worker thread.
add_executable(Client WIN32
    src/main.cpp)

target_link_libraries(Client PRIVATE
    Project::Common
    ws2_32
    d3d12
    dxgi
    dxguid
    d3dcompiler)

set_target_properties(Client PROPERTIES FOLDER "Apps")
