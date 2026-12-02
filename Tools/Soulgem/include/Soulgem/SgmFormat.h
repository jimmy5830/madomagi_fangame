#pragma once

// Soulgem Mesh (.sgm) v2 - the cooked, engine-ready skinned mesh + animation clips produced by soulgem_cook.py.
//
// Design goals:
//   - Zero parsing at runtime: one file read, validation, then spans straight into the buffers.
//     Vertex/index sections are uploaded to the GPU as-is (no per-vertex conversion on load).
//   - Already in engine space: left-handed, +Y up, +Z forward, meters, clockwise front faces.
//   - Every offset is 16-byte aligned and bounds-checked by the reader before use.
//
// Skinning:
//   - Each vertex has up to 4 influences: joints[k] indexes the skeleton, weights[k] is an unorm8 weight
//     (weights sum to exactly 255). Joint indices are into the *deform* bone list (palette), not Blender's.
//   - Bones are stored in parent-before-child order (parentIndex < own index, -1 for roots).
//   - inverseBind maps the bind-pose space into bone space. Matrices use the row-vector convention of
//     DirectXMath / HLSL row_major: point' = point * M.
//
// Clips:
//   - Per deform bone, the local transform relative to its parent bone, sampled at a fixed 30 fps.
//     Translation (xyz) + rotation quaternion (xyzw, DirectXMath convention). Scale is always 1.
//   - Root motion is removed at cook time: the character is moved by gameplay code, not by the clip.
//   - Frame-major key layout: key(frame, bone) = keys[frame * boneCount + bone].
//
// File layout (little-endian):
//
//   ┌────────────────────┐ 0
//   │ SgmHeader (128 B)  │
//   ├────────────────────┤ vertexOffset    SgmVertex[vertexCount]            (32 B each)
//   ├────────────────────┤ indexOffset     u16 or u32 [indexCount]           (u32 iff kSgmFlagIndex32)
//   ├────────────────────┤ submeshOffset   SgmSubmesh[submeshCount]          (64 B each)
//   ├────────────────────┤ boneOffset      SgmBone[boneCount]                (112 B each)
//   ├────────────────────┤ clipOffset      SgmClip[clipCount]  (directory)   (64 B each)
//   ├────────────────────┤ clip keys       SgmBoneKey[frameCount * boneCount] per clip, at SgmClip::keyOffset
//   └────────────────────┘ fileSize
//
// The Python writer (Tools/Soulgem/cook/soulgem_cook.py) mirrors these structs with `struct` and numpy
// dtypes; the static_asserts below pin the sizes both sides rely on.

#include <cstdint>

namespace soulgem
{

inline constexpr std::uint32_t kSgmMagic = 0x4D454753; // "SGEM" read as little-endian u32
inline constexpr std::uint16_t kSgmVersionMajor = 2;   // v2: skinning + clips (v1 static meshes are not readable)
inline constexpr std::uint16_t kSgmVersionMinor = 2;   // bumped on additive changes (1: bindHead, 2: emissive)
inline constexpr std::uint32_t kSgmSectionAlignment = 16;
inline constexpr std::uint32_t kSgmMaxNameLength = 36;     // mesh material names (40 before v2.2, see SgmSubmesh)
inline constexpr std::uint32_t kSgmMaxBoneNameLength = 32; // bone and clip names
inline constexpr std::uint32_t kSgmMaxBones = 256;         // u8 joint indices; also the GPU palette size
inline constexpr std::uint32_t kSgmClipSampleRate = 30;    // fixed key rate, frames per second
inline constexpr std::uint8_t kSgmWeightSum = 255;         // unorm8 weights of one vertex sum to this

enum SgmFlags : std::uint32_t
{
    kSgmFlagIndex32 = 1u << 0, // indices are u32 (otherwise u16)
};

enum SgmClipFlags : std::uint32_t
{
    kSgmClipFlagLoop = 1u << 0, // wraps back to frame 0 after the last frame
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
    std::uint32_t boneCount; // deform bones (palette size), at least 1
    std::uint32_t clipCount;
    float boundsMin[3]; // axis-aligned bounds of the bind pose in engine space (after pivot)
    float boundsMax[3];
    std::uint64_t vertexOffset;
    std::uint64_t indexOffset;
    std::uint64_t submeshOffset;
    std::uint64_t boneOffset;
    std::uint64_t clipOffset;
    std::uint64_t fileSize;
    std::uint32_t sourceHash; // CRC-32 of the source .blend bytes, to trace a cooked file back to its source
    std::uint32_t reserved;
    std::uint64_t reserved2;
};

struct SgmVertex
{
    float position[3]; // bind pose
    float normal[3];   // bind pose
    std::uint8_t joints[4];  // palette indices (< boneCount)
    std::uint8_t weights[4]; // unorm8, sum == kSgmWeightSum
};

struct SgmSubmesh
{
    std::uint32_t indexStart;
    std::uint32_t indexCount;
    float baseColor[4];           // linear RGBA from the material's Principled BSDF (or Emission color)
    char name[kSgmMaxNameLength]; // material name, UTF-8, NUL-padded
    // v2.2: 0 = lit, 1 = unlit (self-illuminated, e.g. glowing sky rings). Before v2.2 these 4 bytes were the
    // tail of a 40-byte name, so older files still read their (first 36 bytes of) name unchanged; read this field
    // through SgmView::SubmeshEmissive, which returns 0 for those files.
    float emissive;
};

struct SgmBone
{
    char name[kSgmMaxBoneNameLength]; // NUL-padded
    std::int32_t parentIndex;         // -1 for a root, otherwise an earlier bone (parent < own index)
    // v2.1: engine-space bind-pose position of the bone head (zero in v2.0 files). Rigid attachments (a bow on a
    // socket bone) are placed in the bind pose from it, then follow the bone through the skinning palette.
    float bindHead[3];
    float inverseBind[16]; // row-major, row-vector convention: point_bone = point_engine_bind * inverseBind
};

struct SgmClip
{
    char name[kSgmMaxBoneNameLength]; // NUL-padded, e.g. "Run"
    std::uint32_t frameCount;         // at least 1
    std::uint32_t boneCount;          // must equal the header's boneCount
    std::uint32_t sampleRate;         // must equal kSgmClipSampleRate
    std::uint32_t flags;              // SgmClipFlags
    std::uint64_t keyOffset;          // 16-byte aligned, SgmBoneKey[frameCount * boneCount]
    std::uint64_t reserved;
};

struct SgmBoneKey
{
    float translation[3]; // local to the parent bone, engine units
    float rotation[4];    // unit quaternion (x, y, z, w), DirectXMath convention
    float pad;
};

static_assert(sizeof(SgmHeader) == 128, "keep in sync with HEADER_FORMAT in soulgem_cook.py");
static_assert(sizeof(SgmVertex) == 32, "keep in sync with VERTEX_DTYPE in soulgem_cook.py");
static_assert(sizeof(SgmSubmesh) == 64, "keep in sync with SUBMESH_FORMAT in soulgem_cook.py");
static_assert(sizeof(SgmBone) == 112, "keep in sync with BONE_FORMAT in soulgem_cook.py");
static_assert(sizeof(SgmClip) == 64, "keep in sync with CLIP_FORMAT in soulgem_cook.py");
static_assert(sizeof(SgmBoneKey) == 32, "keep in sync with BONE_KEY_DTYPE in soulgem_cook.py");

} // namespace soulgem
