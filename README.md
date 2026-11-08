# 3dProject — DX12 Action Tech Demo (Client + IOCP Server)

## Layout
```
Common/   protocol (PacketHeader, packets), lock-free SPSC ring buffer  -> static lib
  tests/  CommonTests (no third-party framework, run via CTest)
Server/   WinSock2 + IOCP dedicated server
Client/   Win32 + DirectX 12 client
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
