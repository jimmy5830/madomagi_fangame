#pragma once

// Soulgem Mesh (.sgm) v1 - the cooked, engine-ready mesh format produced by soulgem_cook.py.
//
// Design goals:
//   - Zero parsing at runtime: one file read, header validation, then spans straight into the buffer.
//     Vertex/index sections are uploaded to the GPU as-is (no per-vertex conversion on load).
//   - Already in engine space: left-handed, +Y up, +Z forward, meters, clockwise front faces.
//   - Every offset is 16-byte aligned and bounds-checked by the reader before use.
//
// File layout (little-endian):
//
//   ┌────────────────────┐ 0
//   │ SgmHeader (96 B)   │
//   ├────────────────────┤ vertexOffset   (16-byte aligned)
//   │ SgmVertex[vertexCount]
//   ├────────────────────┤ indexOffset    (16-byte aligned)
//   │ u16 or u32 [indexCount]   (u32 iff flags & kSgmFlagIndex32)
//   ├────────────────────┤ submeshOffset  (16-byte aligned)
//   │ SgmSubmesh[submeshCount]  one per material, contiguous index ranges
//   └────────────────────┘ fileSize
//
// The Python writer (Tools/Soulgem/cook/soulgem_cook.py) mirrors these structs with `struct`
// format strings; the static_asserts below pin the sizes both sides rely on.

#include <cstdint>

namespace soulgem
{

inline constexpr std::uint32_t kSgmMagic = 0x4D454753; // "SGEM" read as little-endian u32
inline constexpr std::uint16_t kSgmVersionMajor = 1;   // bumped on incompatible layout changes
inline constexpr std::uint16_t kSgmVersionMinor = 0;   // bumped on additive changes readers may ignore
inline constexpr std::uint32_t kSgmSectionAlignment = 16;
inline constexpr std::uint32_t kSgmMaxNameLength = 40;

enum SgmFlags : std::uint32_t
{
    kSgmFlagIndex32 = 1u << 0, // indices are u32 (otherwise u16)
};

struct SgmHeader
{
    std::uint32_t magic;
    std::uint16_t versionMajor;
    std::uint16_t versionMinor;
    std::uint32_t headerSize; // sizeof(SgmHeader) at write time; lets newer readers skip appended fields
    std::uint32_t flags;      // SgmFlags
    std::uint32_t vertexCount;
    std::uint32_t vertexStride; // sizeof(SgmVertex)
    std::uint32_t indexCount;
    std::uint32_t submeshCount;
    float boundsMin[3]; // axis-aligned bounds in engine space (mesh origin = pivot chosen at cook time)
    float boundsMax[3];
    std::uint64_t vertexOffset;
    std::uint64_t indexOffset;
    std::uint64_t submeshOffset;
    std::uint64_t fileSize;
    std::uint32_t sourceHash; // CRC-32 of the source .blend bytes, to trace a cooked file back to its source
    std::uint32_t reserved;
};

struct SgmVertex
{
    float position[3];
    float normal[3];
};

struct SgmSubmesh
{
    std::uint32_t indexStart;
    std::uint32_t indexCount;
    float baseColor[4]; // linear RGBA from the material's Principled BSDF
    char name[kSgmMaxNameLength]; // material name, UTF-8, NUL-padded
};

static_assert(sizeof(SgmHeader) == 96, "keep in sync with HEADER_FORMAT in soulgem_cook.py");
static_assert(sizeof(SgmVertex) == 24, "keep in sync with VERTEX_FORMAT in soulgem_cook.py");
static_assert(sizeof(SgmSubmesh) == 64, "keep in sync with SUBMESH_FORMAT in soulgem_cook.py");

} // namespace soulgem
