# Common: protocol definitions and lock-free primitives shared by Client and Server.
add_library(Common STATIC
    include/Common/Protocol.h
    include/Common/Packets.h
    include/Common/SpscRingBuffer.h
    src/Protocol.cpp)

add_library(Project::Common ALIAS Common)

target_include_directories(Common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(Common PUBLIC project_options)

set_target_properties(Common PROPERTIES FOLDER "Engine")
