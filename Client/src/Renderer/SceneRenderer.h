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
    Player,  // first selectable character's cooked Soulgem model (CharacterBase::ModelFile); falls back to Cube
    Player2, // second selectable character's (all loaded up front, so switching never touches the GPU); Cube
    Player3, // third selectable character's; Cube
    Bow,     // held bow (CharacterBase::Weapons); falls back to Cube, check HasModel
    Sabre,   // held sword (CharacterBase::Weapons); falls back to Cube, check HasModel
    Musket,  // held musket (CharacterBase::Weapons); falls back to Cube, check HasModel
    Arrow,  // nocked and flying arrows; falls back to Cube, check HasModel
    Grid,   // ground grid (SceneModels::grid), already in world space: draw with an identity world matrix
    MapTest,         // cooked level backdrops (game::MapId), already in world space (identity world);
    MapDungeonTest2, // no fallback, check HasModel
    MapDungeonTest3,
    WalpurgisBody, // boss body (EnemyModel::Walpurgis); falls back to Cube, check HasModel
    WalpurgisGear, // boss gear, same origin as the body, spun about its vertical axis; falls back to Cube
    HitSparkBurst, // arrow impact effect parts (HitSpark.blend, HitSparkEffects); no fallback, check HasModel
    HitSparkCore,
    HitSparkRing,
    MusketSparkStar, // musket impact effect parts (MusketSpark.blend, HitSparkEffects); no fallback, check HasModel
    MusketSparkRays,
    WalpLaserBeam,   // Walpurgis laser parts (WalpLaser.blend, WalpLaserEffects); no fallback, check HasModel
    WalpLaserCharge,
    WalpLaserMarker,
    WalpLaserImpact,
    WalpLaserWeakPoint, // the red orb exposed after the beam
    Monster1,           // regular melee enemy (EnemyModel::Monster1), skinned; no fallback, check HasModel
    Monster2,           // ranged enemy (EnemyModel::Monster2), same rig repainted; no fallback, check HasModel
    EnemyBolt,          // Monster2's yellow ball (EnemyBolt.blend, EnemyBoltEffects); no fallback, check HasModel
    TorchStand,  // dungeon puzzle props (Torch.blend / Upstair.blend, DungeonProps); no fallback, check HasModel
    TorchFlame,
    Upstair,
    UpstairGlow,
    UpstairSeal,
    PortalFrame, // dimension gate (Portal.blend, DungeonProps); no fallback, check HasModel
    PortalVeil,
    RibbonBand, // Mami's ribbon (Ribbon.blend, RibbonGrapple): the stretched band and the coil round a stick;
    RibbonCoil, // no fallback, check HasModel
    Stick,      // ribbon stick (Stick.blend) at every game::StickSpot; no fallback, check HasModel
    Count
};

// Cooked model files per MeshId; an empty path leaves that mesh on the cube fallback (the map stays empty).
struct SceneModels
{
    std::filesystem::path player;
    std::filesystem::path player2;
    std::filesystem::path player3;
    std::filesystem::path bow;
    std::filesystem::path sabre;
    std::filesystem::path musket;
    std::filesystem::path arrow;
    std::filesystem::path mapTest;
    std::filesystem::path mapDungeonTest2;
    std::filesystem::path mapDungeonTest3;
    std::filesystem::path walpurgisBody;
    std::filesystem::path walpurgisGear;
    std::filesystem::path hitSparkBurst;
    std::filesystem::path hitSparkCore;
    std::filesystem::path hitSparkRing;
    std::filesystem::path musketSparkStar;
    std::filesystem::path musketSparkRays;
    std::filesystem::path walpLaserBeam;
    std::filesystem::path walpLaserCharge;
    std::filesystem::path walpLaserMarker;
    std::filesystem::path walpLaserImpact;
    std::filesystem::path walpLaserWeakPoint;
    std::filesystem::path monster1;
    std::filesystem::path monster2;
    std::filesystem::path enemyBolt;
    std::filesystem::path torchStand;
    std::filesystem::path torchFlame;
    std::filesystem::path upstair;
    std::filesystem::path upstairGlow;
    std::filesystem::path upstairSeal;
    std::filesystem::path portalFrame;
    std::filesystem::path portalVeil;
    std::filesystem::path ribbonBand;
    std::filesystem::path ribbonCoil;
    std::filesystem::path stick;
    GridDesc grid; // the caller sizes it to the play area
};

// Exponential distance fog: color = lerp(lit, fogColor, 1 - exp(-density * max(distance - start, 0))).
// Emissive submeshes are fogged less, so glowing landmarks stay visible far away. density 0 = no fog.
struct Atmosphere
{
    DirectX::XMFLOAT3 fogColor{0.0f, 0.0f, 0.0f}; // match the clear color so geometry fades into the sky
    float fogDensity = 0.0f;                       // per metre
    float fogStart = 0.0f;                         // metres from the camera with no fog
};

// A thin segment drawn as a square prism of half-width `radius` (world space). Lit like everything else, or
// self-illuminated with `emissive` 1 (arrow trails, hit sparks).
struct Beam
{
    DirectX::XMFLOAT3 a;
    DirectX::XMFLOAT3 b;
    float radius;
    DirectX::XMFLOAT4 color;
    float emissive = 0.0f;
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
    float farZ = 1000.0f; // covers the map backdrop (ground +-300 m, sky landmark ~200 m up); reverse-Z keeps precision
};

class SceneRenderer
{
public:
    // Bow string (2) + arrow trails (3 per arrow in flight; a musket ball's tracer, sharing the pool, takes 2)
    // + hit spark streaks (HitSparkEffects::kMaxStreaks)
    // + boss laser aim lines (WalpLaserEffects::kMaxLasers) + dungeon torch embers (DungeonProps::kMaxEmberBeams).
    static constexpr std::size_t kMaxBeams = 656 + 48;

    [[nodiscard]] bool Initialize(GpuDevice& device, const std::filesystem::path& shaderDirectory,
                                  const SceneModels& models);

    [[nodiscard]] const GpuMesh& Mesh(MeshId id) const noexcept { return m_meshes[static_cast<std::size_t>(id)]; }
    // True when the cooked model loaded; false = the mesh is the cube stand-in.
    [[nodiscard]] bool HasModel(MeshId id) const noexcept { return m_loaded[static_cast<std::size_t>(id)]; }

    void SetAtmosphere(const Atmosphere& atmosphere) noexcept { m_atmosphere = atmosphere; }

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
        DirectX::XMFLOAT3 fogColor;
        float fogDensity;
        float fogStart;
        float framePad[3];
    };
    // Must match cbuffer ObjectConstants in Basic.hlsl.
    struct ObjectConstants
    {
        DirectX::XMFLOAT4X4 world;
        DirectX::XMFLOAT4 color;
        float emissive;
        float objectPad[3];
    };
    static constexpr UINT64 kFrameConstantsStride = 256;
    static_assert(sizeof(FrameConstants) <= kFrameConstantsStride);
    static constexpr UINT kObjectConstantDwords = sizeof(ObjectConstants) / 4;

    // Palettes are bound as a root CBV (256-byte aligned). The shader declares kMaxBones entries but only reads the
    // bones the mesh's vertices name, so each skinned draw takes just its own bone count, rounded up to 256 bytes:
    // the player (~100 bones) plus a full pool of 9-bone enemies fits one region. The ring carries kPaletteBytes of
    // tail padding so a palette near the end of the last region never lies past the buffer.
    static constexpr UINT64 kPaletteBytes = soulgem::kSgmMaxBones * sizeof(DirectX::XMFLOAT4X4); // 16 KiB
    static constexpr UINT64 kPaletteAlignment = 256;
    static constexpr UINT64 kPaletteRegionBytes = 64 * 1024; // per frame in flight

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

    Atmosphere m_atmosphere;
    GpuMesh m_meshes[static_cast<std::size_t>(MeshId::Count)];
    bool m_loaded[static_cast<std::size_t>(MeshId::Count)] = {};
};

} // namespace client::renderer
