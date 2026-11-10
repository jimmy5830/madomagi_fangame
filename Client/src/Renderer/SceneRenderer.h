#pragma once

// Forward renderer for opaque primitives: one root signature, one PSO, per-frame constants in a
// persistently mapped upload ring and per-draw constants as root 32-bit constants (no descriptor heaps).

#include "Renderer/D3D12Common.h"
#include "Renderer/GpuDevice.h"
#include "Renderer/Mesh.h"

#include <DirectXMath.h>

#include <filesystem>
#include <span>

namespace client::renderer
{

enum class MeshId : std::uint8_t
{
    Cube,
    Sphere,
    Player, // cooked by Soulgem from Assets/Models/Player.blend; falls back to Cube if missing
    Count
};

struct DrawItem
{
    MeshId mesh;
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4 color;
};

struct Camera
{
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 target;
    float fovYRadians = DirectX::XM_PIDIV4;
    float nearZ = 0.1f;
    float farZ = 500.0f;
};

class SceneRenderer
{
public:
    [[nodiscard]] bool Initialize(GpuDevice& device, const std::filesystem::path& shaderDirectory,
                                  const std::filesystem::path& assetDirectory);

    [[nodiscard]] const GpuMesh& Mesh(MeshId id) const noexcept { return m_meshes[static_cast<std::size_t>(id)]; }

    void Render(ID3D12GraphicsCommandList* list, UINT frameIndex, float aspectRatio, const Camera& camera,
                std::span<const DrawItem> items);

private:
    // Must match cbuffer FrameConstants in Basic.hlsl. Each frame slot is padded to the 256-byte CBV alignment.
    struct FrameConstants
    {
        DirectX::XMFLOAT4X4 viewProj;
        DirectX::XMFLOAT3 lightDir;
        float ambient;
        DirectX::XMFLOAT3 cameraPos;
        float rimStrength;
    };
    // Must match cbuffer ObjectConstants in Basic.hlsl.
    struct ObjectConstants
    {
        DirectX::XMFLOAT4X4 world;
        DirectX::XMFLOAT4 color;
    };
    static constexpr UINT64 kFrameConstantsStride = 256;
    static_assert(sizeof(FrameConstants) <= kFrameConstantsStride);
    static constexpr UINT kObjectConstantDwords = sizeof(ObjectConstants) / 4;

    [[nodiscard]] bool CreateRootSignature(ID3D12Device* device);
    [[nodiscard]] bool CreatePipeline(ID3D12Device* device, const std::filesystem::path& shaderPath);
    [[nodiscard]] bool CreateFrameConstants(ID3D12Device* device);
    [[nodiscard]] bool LoadCookedMesh(GpuDevice& device, const std::filesystem::path& path, MeshId id);

    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pipeline;

    ComPtr<ID3D12Resource> m_frameConstants; // GpuDevice::kFrameCount slots, one per frame in flight
    std::byte* m_frameConstantsMapped = nullptr;

    GpuMesh m_meshes[static_cast<std::size_t>(MeshId::Count)];
};

} // namespace client::renderer
