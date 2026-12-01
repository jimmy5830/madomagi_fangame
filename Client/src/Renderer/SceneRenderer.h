#pragma once

// Forward renderer for opaque primitives: one root signature, one PSO, per-frame constants in a
// persistently mapped upload ring and per-draw constants as root 32-bit constants (no descriptor heaps).
// Besides the static meshes it draws Beams: thin square prisms rebuilt on the CPU every frame into a
// per-frame dynamic vertex buffer (the bow string; later the chain-lightning arcs).

#include "Renderer/D3D12Common.h"
#include "Renderer/GpuDevice.h"
#include "Renderer/Mesh.h"
#include "Soulgem/SgmFormat.h"

#include <DirectXMath.h>

#include <filesystem>
#include <span>

namespace client::renderer
{

enum class MeshId : std::uint8_t
{
    Cube,
    Sphere,
    Player, // the player character's cooked Soulgem model (CharacterBase::ModelFile); falls back to Cube
    Bow,    // held bow (CharacterBase::Weapons); falls back to Cube, check HasModel
    Arrow,  // nocked and flying arrows; falls back to Cube, check HasModel
    Count
};

// Cooked model files per MeshId; an empty path leaves that mesh on the cube fallback.
struct SceneModels
{
    std::filesystem::path player;
    std::filesystem::path bow;
    std::filesystem::path arrow;
};

// A thin segment drawn as a square prism of half-width `radius` (world space, lit like everything else).
struct Beam
{
    DirectX::XMFLOAT3 a;
    DirectX::XMFLOAT3 b;
    float radius;
    DirectX::XMFLOAT4 color;
};

struct DrawItem
{
    MeshId mesh;
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4 color;
    // Skinning palette (per bone: inverse bind * global pose, row-vector convention). Empty = rigid draw.
    // Must stay alive until Render() returns (the renderer copies it into the frame's upload ring).
    std::span<const DirectX::XMFLOAT4X4> bones = {};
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
    static constexpr std::size_t kMaxBeams = 64;

    [[nodiscard]] bool Initialize(GpuDevice& device, const std::filesystem::path& shaderDirectory,
                                  const SceneModels& models);

    [[nodiscard]] const GpuMesh& Mesh(MeshId id) const noexcept { return m_meshes[static_cast<std::size_t>(id)]; }
    // True when the cooked model loaded; false = the mesh is the cube stand-in.
    [[nodiscard]] bool HasModel(MeshId id) const noexcept { return m_loaded[static_cast<std::size_t>(id)]; }

    // Beams past kMaxBeams are dropped.
    void Render(ID3D12GraphicsCommandList* list, UINT frameIndex, float aspectRatio, const Camera& camera,
                std::span<const DrawItem> items, std::span<const Beam> beams = {});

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

    // Palettes are bound as a root CBV, which must be 256-byte aligned and is always sized for kMaxBones.
    static constexpr UINT64 kPaletteBytes = soulgem::kSgmMaxBones * sizeof(DirectX::XMFLOAT4X4); // 16 KiB
    static constexpr UINT64 kMaxSkinnedDrawsPerFrame = 4;
    static constexpr UINT64 kPaletteRegionBytes = kPaletteBytes * kMaxSkinnedDrawsPerFrame;

    [[nodiscard]] bool CreateRootSignature(ID3D12Device* device);
    [[nodiscard]] bool CreatePipeline(ID3D12Device* device, const std::filesystem::path& shaderPath);
    [[nodiscard]] bool CreateFrameConstants(ID3D12Device* device);
    [[nodiscard]] bool CreatePalettes(ID3D12Device* device);
    [[nodiscard]] bool CreateBeamBuffer(ID3D12Device* device);
    void DrawBeams(ID3D12GraphicsCommandList* list, UINT frameIndex, std::span<const Beam> beams);
    [[nodiscard]] bool LoadCookedMesh(GpuDevice& device, const std::filesystem::path& path, MeshId id);

    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pipeline;

    ComPtr<ID3D12Resource> m_frameConstants; // GpuDevice::kFrameCount slots, one per frame in flight
    std::byte* m_frameConstantsMapped = nullptr;

    // Rigid draws bind an identity palette (bone 0 = identity, which is all primitives use).
    ComPtr<ID3D12Resource> m_identityPalette;
    // Skinned draws copy their palette into a bump region of the current frame's slot; reset every frame.
    ComPtr<ID3D12Resource> m_paletteRing; // GpuDevice::kFrameCount regions
    std::byte* m_paletteRingMapped = nullptr;

    // Beams: kBeamVertices per beam, non-indexed, one region of kMaxBeams beams per frame in flight.
    static constexpr UINT kBeamVertices = 24; // 4 side faces x 2 triangles
    static constexpr UINT64 kBeamRegionBytes = kMaxBeams * kBeamVertices * sizeof(Vertex);
    ComPtr<ID3D12Resource> m_beamRing;
    std::byte* m_beamRingMapped = nullptr;

    GpuMesh m_meshes[static_cast<std::size_t>(MeshId::Count)];
    bool m_loaded[static_cast<std::size_t>(MeshId::Count)] = {};
};

} // namespace client::renderer
