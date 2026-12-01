# Common: protocol, math, collision and class definitions shared by Client and Server.
set(COMMON_SOURCES
    # Core
    include/Common/Core/SpscRingBuffer.h
    include/Common/Core/LockFreeIndexStack.h
    include/Common/Core/BoundedMpmcQueue.h
    # Net
    include/Common/Net/Protocol.h
    include/Common/Net/Packets.h
    src/Net/Protocol.cpp
    # Math
    include/Common/Math/MathTypes.h
    # Collision
    include/Common/Collision/Shapes.h
    include/Common/Collision/Intersect.h
    src/Collision/Intersect.cpp
    # Combat (hit validation: server authority + offline client)
    include/Common/Combat/HitValidator.h
    src/Combat/HitValidator.cpp
    # Game
    include/Common/Game/CombatClass.h
    include/Common/Game/EnemyArchetype.h
    include/Common/Game/Enemy.h
    include/Common/Game/EnemyFsm.h
    src/Game/EnemyFsm.cpp
    include/Common/Game/EnemyPool.h
    src/Game/EnemyPool.cpp
    include/Common/Game/Movement.h
    include/Common/Game/Projectile.h
    src/Game/Projectile.cpp
    include/Common/Game/SimConfig.h)

add_library(Common STATIC ${COMMON_SOURCES})
add_library(Project::Common ALIAS Common)

target_include_directories(Common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(Common PUBLIC project_options)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${COMMON_SOURCES})
set_target_properties(Common PROPERTIES FOLDER "Engine")
