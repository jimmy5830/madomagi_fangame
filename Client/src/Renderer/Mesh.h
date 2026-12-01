#pragma once

// Procedural primitives and their GPU-resident (DEFAULT heap) vertex/index buffers.

#include "Renderer/D3D12Common.h"

#include <cstdint>
#include <span>
#include <vector>

namespace client::renderer
{

class GpuDevice;

// Same byte layout as soulgem::SgmVertex (v2). Rigid primitives bind every vertex to palette bone 0 with weight 255,
// so one skinning shader serves both static primitives and the skinned player.
struct Vertex
{
    float position[3];
    float normal[3];
    std::uint8_t joints[4];
    std::uint8_t weights[4];
};
static_assert(sizeof(Vertex) == 32);

struct MeshData
{
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
};

// Unit cube centered at the origin (edge length 1). 24 vertices so each face has a flat normal.
[[nodiscard]] MeshData GenerateCube();
// Unit-radius UV sphere centered at the origin.
[[nodiscard]] MeshData GenerateSphere(std::uint32_t slices, std::uint32_t stacks);

// A contiguous index range drawn with one material color.
struct Submesh
{
    UINT indexStart = 0;
    UINT indexCount = 0;
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

struct GpuMesh
{
    ComPtr<ID3D12Resource> vertexBuffer;
    ComPtr<ID3D12Resource> indexBuffer;
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    D3D12_INDEX_BUFFER_VIEW ibv{};
    std::vector<Submesh> submeshes;
    float boundsMin[3] = {};
    float boundsMax[3] = {};
};

// Raw CPU-side mesh description; `indexBytes` holds u16 or u32 indices per `indexFormat`.
struct MeshSource
{
    std::span<const Vertex> vertices;
    std::span<const std::byte> indexBytes;
    DXGI_FORMAT indexFormat = DXGI_FORMAT_R16_UINT;
    std::span<const Submesh> submeshes;
};

// Copies the mesh into DEFAULT-heap buffers through a staging UPLOAD buffer. Blocks until the copy
// finishes; meant for load time only.
[[nodiscard]] bool UploadMesh(GpuDevice& device, const MeshSource& source, GpuMesh& out);
// Convenience for procedural primitives: a single white submesh over every index.
[[nodiscard]] bool UploadMesh(GpuDevice& device, const MeshData& data, GpuMesh& out);

} // namespace client::renderer
