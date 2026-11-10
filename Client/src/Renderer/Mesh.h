#pragma once

// Procedural primitives and their GPU-resident (DEFAULT heap) vertex/index buffers.

#include "Renderer/D3D12Common.h"

#include <cstdint>
#include <vector>

namespace client::renderer
{

class GpuDevice;

struct Vertex
{
    float position[3];
    float normal[3];
};

struct MeshData
{
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
};

// Unit cube centered at the origin (edge length 1). 24 vertices so each face has a flat normal.
[[nodiscard]] MeshData GenerateCube();
// Unit-radius UV sphere centered at the origin.
[[nodiscard]] MeshData GenerateSphere(std::uint32_t slices, std::uint32_t stacks);

struct GpuMesh
{
    ComPtr<ID3D12Resource> vertexBuffer;
    ComPtr<ID3D12Resource> indexBuffer;
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    D3D12_INDEX_BUFFER_VIEW ibv{};
    UINT indexCount = 0;
};

// Copies `data` into DEFAULT-heap buffers through a staging UPLOAD buffer. Blocks until the copy finishes;
// meant for load time only.
[[nodiscard]] bool UploadMesh(GpuDevice& device, const MeshData& data, GpuMesh& out);

} // namespace client::renderer
