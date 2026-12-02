#include "Renderer/Mesh.h"

#include "Renderer/GpuDevice.h"

#include <cmath>
#include <cstring>
#include <numbers>

namespace client::renderer
{

namespace
{
// Primitives are unskinned: all weight on palette bone 0, which the renderer keeps as the identity.
constexpr std::uint8_t kRigidWeight = 255;
} // namespace

MeshData GenerateCube()
{
    struct Face
    {
        float normal[3];
        float u[3]; // in-plane axis 1
        float v[3]; // in-plane axis 2; normal x v == u, so the corner order is clockwise seen from outside (LH)
    };
    static constexpr Face kFaces[6] = {
        {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}},  {{-1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}}, {{0, 0, 1}, {-1, 0, 0}, {0, 1, 0}}, {{0, 0, -1}, {1, 0, 0}, {0, 1, 0}},
    };

    MeshData mesh;
    mesh.vertices.reserve(24);
    mesh.indices.reserve(36);
    for (const Face& face : kFaces)
    {
        const auto base = static_cast<std::uint16_t>(mesh.vertices.size());
        static constexpr float kCorners[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
        for (const auto& corner : kCorners)
        {
            Vertex vertex{};
            for (int axis = 0; axis < 3; ++axis)
            {
                vertex.position[axis] =
                    0.5f * (face.normal[axis] + corner[0] * face.u[axis] + corner[1] * face.v[axis]);
                vertex.normal[axis] = face.normal[axis];
            }
            vertex.weights[0] = kRigidWeight;
            mesh.vertices.push_back(vertex);
        }
        // DX default front face is clockwise in screen space.
        const std::uint16_t quad[6] = {0, 1, 2, 0, 2, 3};
        for (const std::uint16_t i : quad)
        {
            mesh.indices.push_back(static_cast<std::uint16_t>(base + i));
        }
    }
    return mesh;
}

MeshData GenerateSphere(std::uint32_t slices, std::uint32_t stacks)
{
    MeshData mesh;
    mesh.vertices.reserve(static_cast<std::size_t>(slices + 1) * (stacks + 1));
    for (std::uint32_t stack = 0; stack <= stacks; ++stack)
    {
        const float phi = std::numbers::pi_v<float> * static_cast<float>(stack) / static_cast<float>(stacks);
        const float y = std::cos(phi);
        const float ring = std::sin(phi);
        for (std::uint32_t slice = 0; slice <= slices; ++slice)
        {
            const float theta = 2.0f * std::numbers::pi_v<float> * static_cast<float>(slice) / static_cast<float>(slices);
            const float x = ring * std::cos(theta);
            const float z = ring * std::sin(theta);
            Vertex vertex{};
            vertex.position[0] = x;
            vertex.position[1] = y;
            vertex.position[2] = z;
            vertex.normal[0] = x;
            vertex.normal[1] = y;
            vertex.normal[2] = z;
            vertex.weights[0] = kRigidWeight;
            mesh.vertices.push_back(vertex);
        }
    }

    const std::uint32_t rowStride = slices + 1;
    for (std::uint32_t stack = 0; stack < stacks; ++stack)
    {
        for (std::uint32_t slice = 0; slice < slices; ++slice)
        {
            const auto a = static_cast<std::uint16_t>(stack * rowStride + slice);
            const auto b = static_cast<std::uint16_t>(a + rowStride);
            const auto c = static_cast<std::uint16_t>(a + 1);
            const auto d = static_cast<std::uint16_t>(b + 1);
            // Clockwise as seen from outside (top ring a,c -> bottom ring b,d).
            mesh.indices.insert(mesh.indices.end(), {a, c, b, c, d, b});
        }
    }
    return mesh;
}

MeshData GenerateGrid(const GridDesc& desc)
{
    // sRGB-as-is colors (UNORM back buffer): dim minor lines, brighter major lines, an ice-blue arena border.
    static constexpr float kMinor[4] = {0.16f, 0.18f, 0.22f, 1.0f};
    static constexpr float kMajor[4] = {0.30f, 0.34f, 0.42f, 1.0f};
    static constexpr float kBorder[4] = {0.45f, 0.70f, 1.0f, 1.0f};
    constexpr float kLift = 0.002f; // above y = 0 so the grid never fights with feet or shadows at the ground

    MeshData mesh;
    const float h = desc.halfExtent;
    const auto steps = static_cast<int>(std::lround(h / desc.spacing)); // lines at i * spacing, i in [-steps, steps]

    // One quad seen from above, clockwise (front face), normal +Y.
    const auto quad = [&](float x0, float z0, float x1, float z1) {
        const auto base = static_cast<std::uint16_t>(mesh.vertices.size());
        const float corners[4][2] = {{x0, z0}, {x0, z1}, {x1, z1}, {x1, z0}};
        for (const auto& c : corners)
        {
            Vertex v{};
            v.position[0] = c[0];
            v.position[1] = kLift;
            v.position[2] = c[1];
            v.normal[1] = 1.0f;
            v.weights[0] = kRigidWeight;
            mesh.vertices.push_back(v);
        }
        constexpr std::uint16_t kQuad[6] = {0, 1, 2, 0, 2, 3};
        for (const std::uint16_t i : kQuad)
        {
            mesh.indices.push_back(static_cast<std::uint16_t>(base + i));
        }
    };
    // Both lines (along Z at x = p, along X at z = p) of one kind, as one submesh.
    const auto lines = [&](const float (&color)[4], float width, auto&& wanted) {
        Submesh submesh{static_cast<UINT>(mesh.indices.size()), 0};
        std::memcpy(submesh.color, color, sizeof(submesh.color));
        for (int i = -steps; i <= steps; ++i)
        {
            if (!wanted(i))
            {
                continue;
            }
            const float p = static_cast<float>(i) * desc.spacing;
            const float w = 0.5f * width;
            quad(p - w, -h, p + w, h); // along Z
            quad(-h, p - w, h, p + w); // along X
        }
        submesh.indexCount = static_cast<UINT>(mesh.indices.size()) - submesh.indexStart;
        mesh.submeshes.push_back(submesh);
    };

    const auto border = [&](int i) { return i == -steps || i == steps; };
    const auto major = [&](int i) { return !border(i) && desc.majorEvery > 0 && i % static_cast<int>(desc.majorEvery) == 0; };
    lines(kMinor, desc.minorWidth, [&](int i) { return !border(i) && !major(i); });
    lines(kMajor, desc.majorWidth, major);
    lines(kBorder, desc.borderWidth, border);
    return mesh;
}

bool UploadMesh(GpuDevice& device, const MeshSource& source, GpuMesh& out)
{
    out = {};
    if (source.vertices.empty() || source.indexBytes.empty())
    {
        return false;
    }

    ID3D12Device* d3d = device.Device();
    const UINT64 vbSize = source.vertices.size_bytes();
    const UINT64 ibSize = source.indexBytes.size_bytes();
    const UINT64 ibOffset = AlignUp(vbSize, 256);

    const D3D12_HEAP_PROPERTIES defaultHeap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_HEAP_PROPERTIES uploadHeap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC vbDesc = BufferDesc(vbSize);
    const D3D12_RESOURCE_DESC ibDesc = BufferDesc(ibSize);
    const D3D12_RESOURCE_DESC stagingDesc = BufferDesc(ibOffset + ibSize);

    // Buffers are created in COMMON and promoted implicitly to COPY_DEST by the copy, then transitioned for drawing.
    ComPtr<ID3D12Resource> staging;
    if (!RENDERER_CHECK(d3d->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &vbDesc,
                                                     D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                     IID_PPV_ARGS(&out.vertexBuffer))) ||
        !RENDERER_CHECK(d3d->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &ibDesc,
                                                     D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                     IID_PPV_ARGS(&out.indexBuffer))) ||
        !RENDERER_CHECK(d3d->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &stagingDesc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&staging))))
    {
        return false;
    }

    std::byte* mapped = nullptr;
    const D3D12_RANGE noRead{0, 0};
    if (!RENDERER_CHECK(staging->Map(0, &noRead, reinterpret_cast<void**>(&mapped))))
    {
        return false;
    }
    std::memcpy(mapped, source.vertices.data(), vbSize);
    std::memcpy(mapped + ibOffset, source.indexBytes.data(), ibSize);
    staging->Unmap(0, nullptr);

    ID3D12GraphicsCommandList* list = device.BeginUpload();
    list->CopyBufferRegion(out.vertexBuffer.Get(), 0, staging.Get(), 0, vbSize);
    list->CopyBufferRegion(out.indexBuffer.Get(), 0, staging.Get(), ibOffset, ibSize);
    const D3D12_RESOURCE_BARRIER barriers[] = {
        TransitionBarrier(out.vertexBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER),
        TransitionBarrier(out.indexBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER),
    };
    list->ResourceBarrier(static_cast<UINT>(std::size(barriers)), barriers);
    if (!device.EndUploadAndWait()) // staging must outlive the copy
    {
        return false;
    }

    out.vbv.BufferLocation = out.vertexBuffer->GetGPUVirtualAddress();
    out.vbv.SizeInBytes = static_cast<UINT>(vbSize);
    out.vbv.StrideInBytes = sizeof(Vertex);
    out.ibv.BufferLocation = out.indexBuffer->GetGPUVirtualAddress();
    out.ibv.SizeInBytes = static_cast<UINT>(ibSize);
    out.ibv.Format = source.indexFormat;
    out.submeshes.assign(source.submeshes.begin(), source.submeshes.end());

    for (int axis = 0; axis < 3; ++axis)
    {
        out.boundsMin[axis] = source.vertices[0].position[axis];
        out.boundsMax[axis] = source.vertices[0].position[axis];
    }
    for (const Vertex& v : source.vertices)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            out.boundsMin[axis] = v.position[axis] < out.boundsMin[axis] ? v.position[axis] : out.boundsMin[axis];
            out.boundsMax[axis] = v.position[axis] > out.boundsMax[axis] ? v.position[axis] : out.boundsMax[axis];
        }
    }
    return true;
}

bool UploadMesh(GpuDevice& device, const MeshData& data, GpuMesh& out)
{
    const Submesh whole{0, static_cast<UINT>(data.indices.size())};
    const MeshSource source{
        .vertices = data.vertices,
        .indexBytes = std::as_bytes(std::span(data.indices)),
        .indexFormat = DXGI_FORMAT_R16_UINT,
        .submeshes = data.submeshes.empty() ? std::span(&whole, 1) : std::span<const Submesh>(data.submeshes),
    };
    return UploadMesh(device, source, out);
}

} // namespace client::renderer
