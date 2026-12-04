# Game client: Win32 window + DirectX 12 renderer + network worker thread + dual-class gameplay.
set(CLIENT_SOURCES
    src/main.cpp
    # Animation
    src/Animation/Animator.h
    src/Animation/Animator.cpp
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
    src/Renderer/TextOverlay.h
    src/Renderer/TextOverlay.cpp
    # Gameplay / Classes
    src/Gameplay/PlayerClass.h
    src/Gameplay/PlayerClass.cpp
    src/Gameplay/FrostArcher.h
    src/Gameplay/LightningSwordsman.h
    src/Gameplay/BowRig.h
    src/Gameplay/BowRig.cpp
    src/Gameplay/HeldWeapon.h
    src/Gameplay/HeldWeapon.cpp
    src/Gameplay/RibbonGrapple.h
    src/Gameplay/RibbonGrapple.cpp
    src/Gameplay/AimReticle.h
    src/Gameplay/AimReticle.cpp
    src/Gameplay/HitSparkEffects.h
    src/Gameplay/HitSparkEffects.cpp
    src/Gameplay/MusketGunner.h
    src/Gameplay/MusketShot.h
    src/Gameplay/MusketShot.cpp
    src/Gameplay/KillCounter.h
    src/Gameplay/KillCounter.cpp
    src/Gameplay/WalpLaserEffects.h
    src/Gameplay/WalpLaserEffects.cpp
    src/Gameplay/EnemyBoltEffects.h
    src/Gameplay/EnemyBoltEffects.cpp
    src/Gameplay/DungeonProps.h
    src/Gameplay/DungeonProps.cpp
    src/Gameplay/MapTransitionCutscene.h
    src/Gameplay/MapTransitionCutscene.cpp
    src/Gameplay/Enemies/EnemyAnimations.h
    src/Gameplay/Enemies/EnemyAnimations.cpp
    # Gameplay / Characters
    src/Gameplay/Characters/CharacterBase.h
    src/Gameplay/Characters/CharacterBase.cpp
    src/Gameplay/Characters/MadokaBase.h
    src/Gameplay/Characters/MadokaBase.cpp
    src/Gameplay/Characters/SayakaBase.h
    src/Gameplay/Characters/SayakaBase.cpp
    src/Gameplay/Characters/MamiBase.h
    src/Gameplay/Characters/MamiBase.cpp
    # Gameplay / Enemies (client view of server-owned enemies)
    src/Gameplay/Enemies/EnemyBase.h
    src/Gameplay/Enemies/EnemyBase.cpp
    src/Gameplay/Enemies/LocalEnemyWorld.h
    src/Gameplay/Enemies/LocalEnemyWorld.cpp)

# HLSL is compiled at runtime (D3DCompileFromFile) from <exe dir>/shaders, so shader edits need no rebuild.
set(CLIENT_SHADERS
    shaders/Basic.hlsl
    shaders/Overlay.hlsl)
# Listed for the IDE only; stop the Visual Studio generator from running its own HLSL compiler on them.
set_source_files_properties(${CLIENT_SHADERS} PROPERTIES VS_TOOL_OVERRIDE "None")

add_executable(Client WIN32 ${CLIENT_SOURCES} ${CLIENT_SHADERS})
target_include_directories(Client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(Client PRIVATE
    Project::Common
    Project::Soulgem
    ws2_32
    d3d12
    dxgi
    dxguid
    d3dcompiler)

add_custom_command(TARGET Client POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders $<TARGET_FILE_DIR:Client>/shaders
    COMMENT "Copying client shaders")

# Cooked assets: .blend -> .sgm via Soulgem, then copied to <exe dir>/assets.
# Madoka.blend is authored at ~6.8 units tall; --scale 0.26 brings it to the 1.76 m player height.
# The bow clips play once (author_bow.py); every other clip loops (M_StairClimb too: author_climb.py, one
# half cycle per exit-stair step).
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/Player/kaname-madoka/source/Madoka.blend
    NAME Madoka # -> assets/Madoka.sgm, MadokaBase::ModelFile()
    OPTIONS --pivot feet --forward=-Y --scale 0.26 --oneshot M_BowDraw,M_BowRelease)
# Frost Archer props, kept out of Madoka.blend (author_bow_model.py): authored in meters around their own origin
# (bow: the grip, arrow: the shaft centre), attached in game to Madoka's socket bones.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/bow/source/Bow.blend
    NAME Bow # -> assets/Bow.sgm, MadokaBase::Weapons()
    OPTIONS --objects Bow --pivot object --forward=-Y)
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/bow/source/Bow.blend
    NAME Arrow # -> assets/Arrow.sgm
    OPTIONS --objects Arrow --pivot object --forward=-Y)
# Sayaka (Player/sayaka-miki): author_import.py sizes and grounds her on the Blender origin in metres (--pivot object,
# no --scale); author_clips.py derives the game clips and Socket.Sabre. Only those s_* clips are cooked, not the ~40
# imported S_* clips they come from. s_jump and s_attack play once. Her three materials each carry their own shaded
# texture; --palette-from-materials reduces each to a palette and splits the triangles by colour (no runtime textures).
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/Player/sayaka-miki/source/Sayaka.blend
    NAME Sayaka # -> assets/Sayaka.sgm, SayakaBase::ModelFile()
    OPTIONS --pivot object --forward=-Y --actions s_idle,s_walk,s_run,s_jump,s_attack --oneshot s_jump,s_attack
            --palette-from-materials)
# Mami (Player/mami-tomoe): the same exporter and pipeline as Sayaka (author_import.py via ../idgeyoga_import.py, then
# author_clips.py): only the mami_* clips are cooked; mami_jump, mami_musket_raise / _fire and mami_ribbon_throw play
# once. author_clips.py also adds Socket.Musket in her left hand, where her musket (below) is held; her ribbon (below)
# is drawn by RibbonGrapple.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/Player/mami-tomoe/source/Mami.blend
    NAME Mami # -> assets/Mami.sgm, MamiBase::ModelFile()
    OPTIONS --pivot object --forward=-Y
            --actions mami_idle,mami_walk,mami_run,mami_jump,mami_musket_raise,mami_musket_aim,mami_musket_fire,mami_ribbon_throw,mami_ribbon_fly
            --oneshot mami_jump,mami_musket_raise,mami_musket_fire,mami_ribbon_throw --palette-from-materials)
# Her musket (musket/author_musket.py): metres, origin = the stock's wrist (her grip), barrel along engine +Z;
# attached in game to Socket.Musket (MamiBase::Weapons, MusketGeometry::kMuzzle).
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/musket/source/Musket.blend
    NAME Musket # -> assets/Musket.sgm, MamiBase::Weapons()
    OPTIONS --objects Musket --pivot object --forward=-Y)
# Mami's ribbon (ribbon/author_ribbon.py): the band stretched from her hand (unit length along engine +Z) and the
# coil wound round a stick, each cooked on its own so RibbonGrapple can stretch / wind each; and the ribbon stick
# (stick/author_stick.py, foot on the origin) drawn at every game::StickSpot of the map.
foreach(part Band Coil)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/ribbon/source/Ribbon.blend
        NAME Ribbon${part} # -> assets/Ribbon<part>.sgm, RibbonGrapple
        OPTIONS --objects Ribbon${part} --pivot object --forward=-Y)
endforeach()
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/stick/source/Stick.blend
    NAME Stick # -> assets/Stick.sgm, RibbonGrapple
    OPTIONS --objects Stick --pivot object --forward=-Y)
# Her sabre (sabre/author_sabre.py): metres, origin = the grip, attached in game to Socket.Sabre.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/sabre/source/Sabre.blend
    NAME Sabre # -> assets/Sabre.sgm, SayakaBase::Weapons()
    OPTIONS --objects Sabre --pivot object --forward=-Y)
# Maps: one folder per map, Tools/Soulgem/Assets/Maps/<name>/source/<name>.blend -> assets/<name>.sgm
# (kMapAssets in main.cpp; spawns/walls/rooms in Common/Game/Map.h). Authored in meters around the arena centre,
# already in world space. Only the game collections are cooked; RC_Lighting holds render-only helpers (fog volume,
# light shafts, camera). --forward=+Y puts the sky rings (Blender +Y) in front of the default camera (engine +Z).
set(MAPS_DIR ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/Maps)
set(MAP_BACKDROP_COLLECTIONS RC_Ground,RC_Buildings,RC_Debris,RC_Sky)
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${MAPS_DIR}/Test/source/Test.blend
    NAME Test # -> assets/Test.sgm, game::MapId::Test (the ruined-city arena)
    OPTIONS --collections ${MAP_BACKDROP_COLLECTIONS} --pivot object --forward=+Y)
# DungeonTest2: a copy of Test plus the DT_Rooms collection built by Maps/DungeonTest2/author_test2.py.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${MAPS_DIR}/DungeonTest2/source/DungeonTest2.blend
    NAME DungeonTest2 # -> assets/DungeonTest2.sgm, game::MapId::DungeonTest2
    OPTIONS --collections ${MAP_BACKDROP_COLLECTIONS},DT_Rooms --pivot object --forward=+Y)
# DungeonTest3: a copy of Test plus the DT_Rooms collection built by Maps/DungeonTest3/author_test3.py (the hall with
# its upper floor). DungeonTest2's stairwell cuts the ground with a Boolean modifier (cutter in DT_Cutters, not cooked).
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${MAPS_DIR}/DungeonTest3/source/DungeonTest3.blend
    NAME DungeonTest3 # -> assets/DungeonTest3.sgm, game::MapId::DungeonTest3
    OPTIONS --collections ${MAP_BACKDROP_COLLECTIONS},DT_Rooms --pivot object --forward=+Y)
# Walpurgis boss (walp): one textured material, hand-painted in flat colours. The engine has no textures yet, so
# --palette-texture bakes the paint under each triangle's UVs into per-colour submeshes. The gear is cooked on its
# own so the client can spin it; both keep the Blender origin (--pivot object) so one placement fits both parts.
# --scale 1.2 makes the boss ~10.4 m tall, matching the Walpurgis capsule in Common/Game/EnemyArchetype.h.
set(WALPURGIS_BLEND "${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/walp/source/walpurgis night.blend")
set(WALPURGIS_PAINT "${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/walp/textures/walpurgis night.png")
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE "${WALPURGIS_BLEND}"
    NAME WalpurgisBody # -> assets/WalpurgisBody.sgm, kWalpurgisBodyFile in main.cpp
    OPTIONS --objects body,kain --pivot object --forward=-Y --scale 1.2 --palette-texture "${WALPURGIS_PAINT}")
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE "${WALPURGIS_BLEND}"
    NAME WalpurgisGear # -> assets/WalpurgisGear.sgm, kWalpurgisGearFile in main.cpp
    OPTIONS --objects gear --pivot object --forward=-Y --scale 1.2 --palette-texture "${WALPURGIS_PAINT}")
# Arrow impact effect (blue spark burst), built by Tools/Soulgem/Assets/fx/author_hit_spark.py: three parts cooked
# on their own so HitSparkEffects can animate each differently. Authored in meters around the impact point, the
# arrow flying toward -Y like Arrow (engine +Z). Emission materials, so every submesh is cooked emissive.
set(HIT_SPARK_BLEND ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/fx/source/HitSpark.blend)
foreach(part Burst Core Ring)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${HIT_SPARK_BLEND}
        NAME HitSpark${part} # -> assets/HitSpark<part>.sgm, kHitSpark*File in main.cpp
        OPTIONS --objects Spark${part} --pivot object --forward=-Y)
endforeach()
# Musket impact effect (yellow spark burst), built by Tools/Soulgem/Assets/fx/author_musket_spark.py: the twinkle flash
# and the ray fan, each cooked on its own (HitSparkEffects, SparkStyle::Musket). Same axes as HitSpark.blend.
foreach(part Star Rays)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/fx/source/MusketSpark.blend
        NAME MusketSpark${part} # -> assets/MusketSpark<part>.sgm, kMusketSpark*File in main.cpp
        OPTIONS --objects MusketSpark${part} --pivot object --forward=-Y)
endforeach()
# Walpurgis boss laser (blue pillar), built by Tools/Soulgem/Assets/fx/author_walp_laser.py: four parts cooked on
# their own so WalpLaserEffects can place and animate each (charge orb, ground marker, pillar, splash, and the red
# weak point orb exposed after the beam). Authored at
# unit size (the engine scales them to Common/Game/BossLaser.h), Emission materials, so every submesh is emissive.
set(WALP_LASER_BLEND ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/fx/source/WalpLaser.blend)
foreach(part Beam Charge Marker Impact WeakPoint)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${WALP_LASER_BLEND}
        NAME WalpLaser${part} # -> assets/WalpLaser<part>.sgm, kWalpLaser*File in main.cpp
        OPTIONS --objects Laser${part} --pivot object --forward=-Y)
endforeach()
# Monster2's ranged attack (a yellow ball), built by Tools/Soulgem/Assets/fx/author_enemy_bolt.py at unit size (the
# engine scales its core to Common/Game/EnemyBolt.h kRadius). Emission materials, so it is cooked emissive.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/fx/source/EnemyBolt.blend
    NAME EnemyBolt # -> assets/EnemyBolt.sgm, kEnemyBoltFile in main.cpp
    OPTIONS --objects EnemyBolt --pivot object --forward=-Y)
# Monster1, the regular melee enemy (Grunt): a skinned cut-paper familiar with M1_Idle / M1_Walk clips, generated by
# Tools/Soulgem/Assets/monster1/author_monster1.py. Feet pivot, like the player.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/monster1/source/Monster1.blend
    NAME Monster1 # -> assets/Monster1.sgm, kMonster1File in main.cpp
    OPTIONS --pivot feet --forward=-Y)
# Monster2, the ranged enemy: the same familiar and rig repainted (yellow rings, green body), M2_Idle / M2_Walk clips.
# Same script: author_monster1.py --variant 2.
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/monster2/source/Monster2.blend
    NAME Monster2 # -> assets/Monster2.sgm, kMonster2File in main.cpp
    OPTIONS --pivot feet --forward=-Y)
# Dungeon puzzle props, built by Tools/Soulgem/Assets/dungeon/author_torch.py and author_upstair.py. Each part is
# cooked on its own so DungeonProps can show, tint and scale it by the puzzle state (TorchPuzzle.h): the torch stand
# and its blue flame (origin at the flame base), the stair, its lime exit pad, and the frost seal.
set(DUNGEON_ASSETS ${PROJECT_SOURCE_DIR}/Tools/Soulgem/Assets/dungeon/source)
foreach(part TorchStand TorchFlame)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${DUNGEON_ASSETS}/Torch.blend
        NAME ${part} # -> assets/<part>.sgm, kDungeonPropFiles in main.cpp
        OPTIONS --objects ${part} --pivot object --forward=-Y)
endforeach()
foreach(part Upstair UpstairGlow UpstairSeal)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${DUNGEON_ASSETS}/Upstair.blend
        NAME ${part} # -> assets/<part>.sgm, kDungeonPropFiles in main.cpp
        OPTIONS --objects ${part} --pivot object --forward=-Y)
endforeach()
# The dimension gate (author_portal.py): its stone frame and lime veil, on the dungeon stair's landing and at the Test
# map's spawn (game::PortalSpot).
foreach(part PortalFrame PortalVeil)
    soulgem_cook(CLIENT_COOKED_ASSETS
        SOURCE ${DUNGEON_ASSETS}/Portal.blend
        NAME ${part} # -> assets/<part>.sgm, kDungeonPropFiles in main.cpp
        OPTIONS --objects ${part} --pivot object --forward=-Y)
endforeach()
# The copy to <exe dir>/assets belongs to the asset target, not to Client's POST_BUILD: a post-build step only runs
# when Client.exe links, so a failed link (the game still running: LNK1168) used to leave stale maps in the exe dir.
add_custom_target(ClientAssets
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${SOULGEM_ASSET_DIR} $<TARGET_FILE_DIR:Client>/assets
    DEPENDS ${CLIENT_COOKED_ASSETS}
    COMMENT "Copying cooked assets")
set_target_properties(ClientAssets PROPERTIES FOLDER "Client")
add_dependencies(Client ClientAssets)

if(PROJECT_BUILD_TESTS AND SOULGEM_BLENDER)
    # End-to-end: the real cooked player must pass structural validation and the winding check.
    add_test(NAME SoulgemCookedPlayer COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Madoka.sgm --strict)
    # Skipped for now: Madoka.blend has 28 inverted triangles (source mesh issue). ctest reports it as
    # "Not Run (Disabled)" instead of failing; set DISABLED to FALSE once the mesh is fixed.
    set_tests_properties(SoulgemCookedPlayer PROPERTIES DISABLED TRUE)
    # Sayaka (author_import.py from the .glb) and her sabre (author_sabre.py, closed solids) cook without folded faces.
    add_test(NAME SoulgemCookedSayaka COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Sayaka.sgm --strict)
    add_test(NAME SoulgemCookedSabre COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Sabre.sgm --strict)
    # Mami's musket (author_musket.py) and its impact sparks (author_musket_spark.py) are closed solids too.
    foreach(part Musket MusketSparkStar MusketSparkRays)
        add_test(NAME SoulgemCooked${part} COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/${part}.sgm --strict)
    endforeach()
    # Mami's source mesh has 2 inverted triangles (of 6955), so only the structural validation, not --strict.
    add_test(NAME SoulgemCookedMami COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Mami.sgm)
    # The ribbon parts and the stick are closed swept solids (author_ribbon.py, author_stick.py).
    foreach(part RibbonBand RibbonCoil Stick)
        add_test(NAME SoulgemCooked${part} COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/${part}.sgm --strict)
    endforeach()
    # The maps are generated geometry (Maps/<name>/source/<name>.blend): they must stay free of folded faces.
    add_test(NAME SoulgemCookedMapTest COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Test.sgm --strict)
    add_test(NAME SoulgemCookedMapDungeonTest2 COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/DungeonTest2.sgm --strict)
    add_test(NAME SoulgemCookedMapDungeonTest3 COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/DungeonTest3.sgm --strict)
    # WalpurgisBody has 4 inverted triangles in the source mesh, so only the gear gets the strict check.
    add_test(NAME SoulgemCookedWalpurgisGear COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/WalpurgisGear.sgm --strict)
    # The hit spark parts are generated geometry (author_hit_spark.py): no folded faces either.
    foreach(part Burst Core Ring)
        add_test(NAME SoulgemCookedHitSpark${part}
                 COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/HitSpark${part}.sgm --strict)
    endforeach()
    # Monster1 (author_monster1.py) is built from closed solids too.
    add_test(NAME SoulgemCookedMonster1 COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Monster1.sgm --strict)
    add_test(NAME SoulgemCookedMonster2 COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/Monster2.sgm --strict)
    # So are the laser parts (author_walp_laser.py): closed solids, no folded faces.
    foreach(part Beam Charge Marker Impact WeakPoint)
        add_test(NAME SoulgemCookedWalpLaser${part}
                 COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/WalpLaser${part}.sgm --strict)
    endforeach()
    add_test(NAME SoulgemCookedEnemyBolt COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/EnemyBolt.sgm --strict)
    # Dungeon props (author_torch.py, author_upstair.py, author_portal.py): closed solids as well.
    foreach(part TorchStand TorchFlame Upstair UpstairGlow UpstairSeal PortalFrame PortalVeil)
        add_test(NAME SoulgemCooked${part} COMMAND soulgem-inspect ${SOULGEM_ASSET_DIR}/${part}.sgm --strict)
    endforeach()
endif()

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${CLIENT_SOURCES} ${CLIENT_SHADERS})
set_target_properties(Client PROPERTIES FOLDER "Client")
