# 3dProject — DX12 Action Tech Demo (Client + IOCP Server)

## Layout
```
Common/                         static lib shared by Client + Server
  include/Common/
    Core/SpscRingBuffer.h       lock-free SPSC queue (net thread -> game thread)
    Net/Protocol.h, Packets.h   4B header framing, class-specific combat packets
    Math/MathTypes.h            Vec3, Quat
    Collision/Shapes.h          Segment, Sphere, Capsule, Obb
    Collision/Intersect.h       swept sphere vs capsule (Archer), OBB vs capsule (Swordsman)
    Game/CombatClass.h          ClassType + shared tuning (both sides read the same numbers)
    Game/SimConfig.h            shared tick rate (client prediction == server GameRoom dt)
  tests/                        CommonTests + header-only TestHarness
Server/
  src/Game/Combat/HitValidator  authoritative arrow sweep / slash arc / chain lightning
  src/main.cpp                  (IOCP engine, sessions, GameRoom: next)
  tests/                        ServerTests
Tools/Soulgem/                  offline asset cooker: .blend -> .sgm (see Tools/Soulgem/README.md)
  cook/soulgem_cook.py          runs inside headless Blender at build time
  include/Soulgem/              .sgm format + validating zero-copy reader (linked by Client)
  inspect/                      soulgem-inspect CLI (dump + winding check)
Assets/Models/                  source .blend files (cooked into build/<preset>/assets)
Client/
  src/Gameplay/                 PlayerClass, FrostArcher, LightningSwordsman (attack intent -> packet)
  src/Platform/                 Window (Win32 WndProc, DPI, resize), Input (Raw Input), Clock (QPC)
  src/Renderer/                 GpuDevice (device, triple-buffered swap chain, reverse-Z depth, fences),
                                Mesh (cube/sphere -> DEFAULT heap), SceneRenderer (root sig, PSO, draw list)
  shaders/                      HLSL, copied next to the exe and compiled at runtime
  src/main.cpp                  fixed-timestep loop @60Hz, player cube + orbit camera (net worker: next)
```

## Build (CMake is the source of truth)
```
cmake --preset vs2026
cmake --build --preset debug
ctest --preset debug
```

## IDE: JetBrains Rider
1. Run `cmake --preset vs2026` once.
2. Open `build/vs2026/3dProject.sln` in Rider (ReSharper C++ engine, MSVC toolchain/debugger).
3. Edit `CMakeLists.txt` to add files; the `ZERO_CHECK` project regenerates the solution on build.

Requirements: Visual Studio 2026 Build Tools (MSVC, Windows SDK), CMake 3.28+.
Optional: Blender (any recent version, auto-detected) to cook `.blend` assets; without it the client uses primitives.
