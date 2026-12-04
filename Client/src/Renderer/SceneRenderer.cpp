#include "Renderer/SceneRenderer.h"

#include "Soulgem/SgmReader.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace client::renderer
{

using namespace DirectX;

// The cooked vertex layout is uploaded as-is, so it must be byte-identical to the renderer's.
static_assert(sizeof(Vertex) == sizeof(soulgem::SgmVertex));
static_assert(offsetof(Vertex, position) == offsetof(soulgem::SgmVertex, position));
static_assert(offsetof(Vertex, normal) == offsetof(soulgem::SgmVertex, normal));
static_assert(offsetof(Vertex, joints) == offsetof(soulgem::SgmVertex, joints));
static_assert(offsetof(Vertex, weights) == offsetof(soulgem::SgmVertex, weights));

bool SceneRenderer::Initialize(GpuDevice& device, const std::filesystem::path& shaderDirectory,
                               const SceneModels& models)
{
    ID3D12Device* d3d = device.Device();
    if (!CreateRootSignature(d3d) || !CreatePipeline(d3d, shaderDirectory / L"Basic.hlsl") ||
        !CreateFrameConstants(d3d) || !CreatePalettes(d3d) || !CreateBeamBuffer(d3d))
    {
        return false;
    }

    if (!UploadMesh(device, GenerateCube(), m_meshes[static_cast<std::size_t>(MeshId::Cube)]) ||
        !UploadMesh(device, GenerateSphere(48, 24), m_meshes[static_cast<std::size_t>(MeshId::Sphere)]) ||
        !UploadMesh(device, GenerateGrid(models.grid), m_meshes[static_cast<std::size_t>(MeshId::Grid)]))
    {
        return false;
    }

    // A missing or invalid cooked asset is not fatal: the scene still runs with the primitive stand-in.
    const std::pair<MeshId, const std::filesystem::path*> cooked[] = {
        {MeshId::Player, &models.player},
        {MeshId::Player2, &models.player2},
        {MeshId::Player3, &models.player3},
        {MeshId::Bow, &models.bow},
        {MeshId::Sabre, &models.sabre},
        {MeshId::Musket, &models.musket},
        {MeshId::Arrow, &models.arrow},
        {MeshId::WalpurgisBody, &models.walpurgisBody},
        {MeshId::WalpurgisGear, &models.walpurgisGear}};
    for (const auto& [id, path] : cooked)
    {
        const auto slot = static_cast<std::size_t>(id);
        m_loaded[slot] = !path->empty() && LoadCookedMesh(device, *path, id);
        if (!m_loaded[slot])
        {
            const std::wstring message = L"[Assets] " + path->wstring() + L" unavailable, using the cube\n";
            OutputDebugStringW(message.c_str());
            m_meshes[slot] = m_meshes[static_cast<std::size_t>(MeshId::Cube)];
        }
    }

    // Maps and effects have no stand-in: a cube the size of a level (or a cube bursting out of every hit) means
    // nothing. Callers check HasModel. Everything is loaded up front, so switching maps at run time never touches
    // GPU resources mid-frame.
    const std::pair<MeshId, const std::filesystem::path*> maps[] = {
        {MeshId::MapTest, &models.mapTest},
        {MeshId::MapDungeonTest2, &models.mapDungeonTest2},
        {MeshId::MapDungeonTest3, &models.mapDungeonTest3},
        {MeshId::HitSparkBurst, &models.hitSparkBurst},
        {MeshId::HitSparkCore, &models.hitSparkCore},
        {MeshId::HitSparkRing, &models.hitSparkRing},
        {MeshId::MusketSparkStar, &models.musketSparkStar},
        {MeshId::MusketSparkRays, &models.musketSparkRays},
        {MeshId::WalpLaserBeam, &models.walpLaserBeam},
        {MeshId::WalpLaserCharge, &models.walpLaserCharge},
        {MeshId::WalpLaserMarker, &models.walpLaserMarker},
        {MeshId::WalpLaserImpact, &models.walpLaserImpact},
        {MeshId::WalpLaserWeakPoint, &models.walpLaserWeakPoint},
        {MeshId::Monster1, &models.monster1},
        {MeshId::Monster2, &models.monster2},
        {MeshId::EnemyBolt, &models.enemyBolt},
        {MeshId::TorchStand, &models.torchStand},
        {MeshId::TorchFlame, &models.torchFlame},
        {MeshId::Upstair, &models.upstair},
        {MeshId::UpstairGlow, &models.upstairGlow},
        {MeshId::UpstairSeal, &models.upstairSeal},
        {MeshId::PortalFrame, &models.portalFrame},
        {MeshId::PortalVeil, &models.portalVeil},
        {MeshId::RibbonBand, &models.ribbonBand},
        {MeshId::RibbonCoil, &models.ribbonCoil},
        {MeshId::Stick, &models.stick}};
    for (const auto& [id, path] : maps)
    {
        const auto slot = static_cast<std::size_t>(id);
        m_loaded[slot] = !path->empty() && LoadCookedMesh(device, *path, id);
        if (!m_loaded[slot] && !path->empty())
        {
            const std::wstring message = L"[Assets] " + path->wstring() + L" unavailable, not drawn\n";
            OutputDebugStringW(message.c_str());
        }
    }
    return true;
}

bool SceneRenderer::CreateBeamBuffer(ID3D12Device* device)
{
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = BufferDesc(kBeamRegionBytes * GpuDevice::kFrameCount);
    if (!RENDERER_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        IID_PPV_ARGS(&m_beamRing))))
    {
        return false;
    }
    const D3D12_RANGE noRead{0, 0};
    return RENDERER_CHECK(m_beamRing->Map(0, &noRead, reinterpret_cast<void**>(&m_beamRingMapped)));
}

void SceneRenderer::DrawBeams(ID3D12GraphicsCommandList* list, UINT frameIndex, std::span<const Beam> beams)
{
    const std::size_t count = std::min(beams.size(), kMaxBeams);
    if (count == 0)
    {
        return;
    }

    // Square prism around a -> b: four side faces with flat outward normals, no caps (too thin to see them).
    // Written straight into this frame's write-combined region, never read back.
    const UINT64 regionOffset = static_cast<UINT64>(frameIndex) * kBeamRegionBytes;
    auto* out = reinterpret_cast<Vertex*>(m_beamRingMapped + regionOffset);
    for (std::size_t i = 0; i < count; ++i)
    {
        const Beam& beam = beams[i];
        const XMVECTOR a = XMLoadFloat3(&beam.a);
        const XMVECTOR b = XMLoadFloat3(&beam.b);
        XMVECTOR axis = XMVectorSubtract(b, a);
        axis = XMVectorGetX(XMVector3LengthSq(axis)) > 1e-12f ? XMVector3Normalize(axis)
                                                               : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        const XMVECTOR helper = std::fabs(XMVectorGetY(axis)) < 0.9f ? XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)
                                                                      : XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
        const XMVECTOR u = XMVectorScale(XMVector3Normalize(XMVector3Cross(helper, axis)), beam.radius);
        const XMVECTOR v = XMVectorScale(XMVector3Normalize(XMVector3Cross(axis, u)), beam.radius);
        const XMVECTOR sides[4] = {u, v, XMVectorNegate(u), XMVectorNegate(v)};

        Vertex* face = out + i * kBeamVertices;
        for (int s = 0; s < 4; ++s)
        {
            const XMVECTOR e0 = sides[s];
            const XMVECTOR e1 = sides[(s + 1) % 4];
            const XMVECTOR normal = XMVector3Normalize(XMVectorAdd(e0, e1));
            XMVECTOR quad[4] = {XMVectorAdd(a, e0), XMVectorAdd(a, e1), XMVectorAdd(b, e1), XMVectorAdd(b, e0)};
            // Front faces are clockwise seen from outside: cross(p1 - p0, p2 - p0) must point along the normal.
            const XMVECTOR facing =
                XMVector3Cross(XMVectorSubtract(quad[1], quad[0]), XMVectorSubtract(quad[2], quad[0]));
            if (XMVectorGetX(XMVector3Dot(facing, normal)) < 0.0f)
            {
                std::swap(quad[1], quad[3]);
            }
            constexpr int kOrder[6] = {0, 1, 2, 0, 2, 3};
            for (int k = 0; k < 6; ++k)
            {
                Vertex vertex{};
                XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(vertex.position), quad[kOrder[k]]);
                XMStoreFloat3(reinterpret_cast<XMFLOAT3*>(vertex.normal), normal);
                vertex.weights[0] = 255; // rigid: palette bone 0 (identity)
                face[s * 6 + k] = vertex;
            }
        }
    }

    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = m_beamRing->GetGPUVirtualAddress() + regionOffset;
    view.SizeInBytes = static_cast<UINT>(count * kBeamVertices * sizeof(Vertex));
    view.StrideInBytes = sizeof(Vertex);
    list->IASetVertexBuffers(0, 1, &view);
    list->SetGraphicsRootConstantBufferView(2, m_identityPalette->GetGPUVirtualAddress());

    ObjectConstants constants{};
    XMStoreFloat4x4(&constants.world, XMMatrixIdentity()); // vertices are already in world space
    for (std::size_t i = 0; i < count; ++i)
    {
        constants.color = beams[i].color;
        constants.emissive = beams[i].emissive;
        list->SetGraphicsRoot32BitConstants(1, kObjectConstantDwords, &constants, 0);
        list->DrawInstanced(kBeamVertices, 1, static_cast<UINT>(i * kBeamVertices), 0);
    }
}

bool SceneRenderer::LoadCookedMesh(GpuDevice& device, const std::filesystem::path& path, MeshId id)
{
    soulgem::SgmFile file;
    const soulgem::SgmError error = soulgem::LoadSgmFile(path, file);
    if (error != soulgem::SgmError::None)
    {
        char message[512];
        const std::string_view reason = soulgem::ToString(error);
        std::snprintf(message, sizeof(message), "[Assets] %s: %.*s\n", path.string().c_str(),
                      static_cast<int>(reason.size()), reason.data());
        OutputDebugStringA(message);
        return false;
    }

    const soulgem::SgmView& view = file.view;
    std::vector<Submesh> submeshes;
    submeshes.reserve(view.submeshes.size());
    for (std::size_t i = 0; i < view.submeshes.size(); ++i)
    {
        const soulgem::SgmSubmesh& s = view.submeshes[i];
        Submesh submesh{s.indexStart, s.indexCount};
        std::memcpy(submesh.color, s.baseColor, sizeof(submesh.color));
        submesh.emissive = view.SubmeshEmissive(i);
        submeshes.push_back(submesh);
    }

    const MeshSource source{
        .vertices = {reinterpret_cast<const Vertex*>(view.vertices.data()), view.vertices.size()},
        .indexBytes = view.indexBytes,
        .indexFormat = view.Index32() ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT,
        .submeshes = submeshes,
    };
    return UploadMesh(device, source, m_meshes[static_cast<std::size_t>(id)]);
}

bool SceneRenderer::CreatePalettes(ID3D12Device* device)
{
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RANGE noRead{0, 0};

    // Identity palette for rigid draws. Every entry is identity, so any bone index resolves to "no skinning".
    const D3D12_RESOURCE_DESC identityDesc = BufferDesc(kPaletteBytes);
    if (!RENDERER_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &identityDesc,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        IID_PPV_ARGS(&m_identityPalette))))
    {
        return false;
    }
    std::byte* identityMapped = nullptr;
    if (!RENDERER_CHECK(m_identityPalette->Map(0, &noRead, reinterpret_cast<void**>(&identityMapped))))
    {
        return false;
    }
    XMFLOAT4X4 identity;
    XMStoreFloat4x4(&identity, XMMatrixIdentity());
    for (UINT64 offset = 0; offset < kPaletteBytes; offset += sizeof(identity))
    {
        std::memcpy(identityMapped + offset, &identity, sizeof(identity));
    }

    // Per-frame ring for skinned palettes, one region per frame in flight.
    const D3D12_RESOURCE_DESC ringDesc = BufferDesc(kPaletteRegionBytes * GpuDevice::kFrameCount + kPaletteBytes);
    if (!RENDERER_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &ringDesc,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        IID_PPV_ARGS(&m_paletteRing))))
    {
        return false;
    }
    return RENDERER_CHECK(m_paletteRing->Map(0, &noRead, reinterpret_cast<void**>(&m_paletteRingMapped)));
}

bool SceneRenderer::CreateRootSignature(ID3D12Device* device)
{
    D3D12_ROOT_PARAMETER params[3]{};

    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; // b0: FrameConstants
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; // b1: ObjectConstants
    params[1].Constants.ShaderRegister = 1;
    params[1].Constants.Num32BitValues = kObjectConstantDwords;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; // b2: BonePalette (identity or a skinned pose)
    params[2].Descriptor.ShaderRegister = 2;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = static_cast<UINT>(std::size(params));
    desc.pParameters = params;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> blob;
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
    if (errors)
    {
        OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
    }
    return RENDERER_CHECK(hr) && RENDERER_CHECK(device->CreateRootSignature(0, blob->GetBufferPointer(),
                                                                            blob->GetBufferSize(),
                                                                            IID_PPV_ARGS(&m_rootSignature)));
}

bool SceneRenderer::CreatePipeline(ID3D12Device* device, const std::filesystem::path& shaderPath)
{
    ComPtr<ID3DBlob> vs;
    ComPtr<ID3DBlob> ps;
    if (!CompileShader(shaderPath, "VSMain", "vs_5_1", vs) || !CompileShader(shaderPath, "PSMain", "ps_5_1", ps))
    {
        return false;
    }

    const D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, position),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, normal),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, offsetof(Vertex, joints),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(Vertex, weights),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = m_rootSignature.Get();
    desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    desc.InputLayout = {inputLayout, static_cast<UINT>(std::size(inputLayout))};
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    desc.RasterizerState.FrontCounterClockwise = FALSE;
    desc.RasterizerState.DepthClipEnable = TRUE;

    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    desc.DepthStencilState.DepthEnable = TRUE;
    desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER; // reverse-Z
    desc.DSVFormat = GpuDevice::kDepthFormat;

    desc.SampleMask = UINT_MAX;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = GpuDevice::kBackBufferFormat;
    desc.SampleDesc.Count = 1;

    return RENDERER_CHECK(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_pipeline)));
}

bool SceneRenderer::CreateFrameConstants(ID3D12Device* device)
{
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = BufferDesc(kFrameConstantsStride * GpuDevice::kFrameCount);
    if (!RENDERER_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        IID_PPV_ARGS(&m_frameConstants))))
    {
        return false;
    }
    // Upload heaps may stay mapped for their whole lifetime; each frame writes only its own slot.
    const D3D12_RANGE noRead{0, 0};
    return RENDERER_CHECK(m_frameConstants->Map(0, &noRead, reinterpret_cast<void**>(&m_frameConstantsMapped)));
}

void SceneRenderer::Render(ID3D12GraphicsCommandList* list, UINT frameIndex, float aspectRatio, const Camera& camera,
                           std::span<const DrawItem> items, std::span<const Beam> beams)
{
    const XMVECTOR eye = XMLoadFloat3(&camera.position);
    const XMVECTOR target = XMLoadFloat3(&camera.target);
    const XMMATRIX view = XMMatrixLookAtLH(eye, target, XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    // Reverse-Z: passing (far, near) maps the near plane to depth 1 and the far plane to 0.
    const XMMATRIX proj = XMMatrixPerspectiveFovLH(camera.fovYRadians, aspectRatio, camera.farZ, camera.nearZ);

    FrameConstants frame{};
    XMStoreFloat4x4(&frame.viewProj, view * proj);
    XMStoreFloat3(&frame.lightDir, XMVector3Normalize(XMVectorSet(-0.4f, -1.0f, 0.6f, 0.0f)));
    frame.ambient = 0.25f;
    frame.cameraPos = camera.position;
    frame.rimStrength = 0.15f;
    frame.fogColor = m_atmosphere.fogColor;
    frame.fogDensity = m_atmosphere.fogDensity;
    frame.fogStart = m_atmosphere.fogStart;
    // Write-combined upload memory: one memcpy, never read back.
    const UINT64 slotOffset = static_cast<UINT64>(frameIndex) * kFrameConstantsStride;
    std::memcpy(m_frameConstantsMapped + slotOffset, &frame, sizeof(frame));

    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetPipelineState(m_pipeline.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->SetGraphicsRootConstantBufferView(
        0, m_frameConstants->GetGPUVirtualAddress() + slotOffset);

    // Skinned palettes are bump-allocated from this frame's region of the ring; the region is reused every frame.
    const UINT64 paletteRegion = static_cast<UINT64>(frameIndex) * kPaletteRegionBytes;
    UINT64 paletteUsed = 0;

    MeshId bound = MeshId::Count;
    for (const DrawItem& item : items)
    {
        const GpuMesh& mesh = m_meshes[static_cast<std::size_t>(item.mesh)];
        if (item.mesh != bound) // items are expected grouped by mesh; rebind only on change
        {
            list->IASetVertexBuffers(0, 1, &mesh.vbv);
            list->IASetIndexBuffer(&mesh.ibv);
            bound = item.mesh;
        }

        D3D12_GPU_VIRTUAL_ADDRESS paletteAddress = m_identityPalette->GetGPUVirtualAddress();
        if (!item.bones.empty())
        {
            const std::size_t count = std::min<std::size_t>(item.bones.size(), soulgem::kSgmMaxBones);
            const UINT64 bytes = (count * sizeof(XMFLOAT4X4) + kPaletteAlignment - 1) & ~(kPaletteAlignment - 1);
            if (paletteUsed + bytes > kPaletteRegionBytes)
            {
                OutputDebugStringA("[Renderer] too many skinned draws this frame; the extra draw is skipped\n");
                continue;
            }
            std::memcpy(m_paletteRingMapped + paletteRegion + paletteUsed, item.bones.data(),
                        count * sizeof(XMFLOAT4X4));
            paletteAddress = m_paletteRing->GetGPUVirtualAddress() + paletteRegion + paletteUsed;
            paletteUsed += bytes;
        }
        list->SetGraphicsRootConstantBufferView(2, paletteAddress);

        for (const Submesh& submesh : mesh.submeshes)
        {
            // Material color tinted by the per-item color (white = authored color unchanged).
            const ObjectConstants constants{
                item.world,
                {item.color.x * submesh.color[0], item.color.y * submesh.color[1], item.color.z * submesh.color[2],
                 item.color.w * submesh.color[3]},
                submesh.emissive,
            };
            list->SetGraphicsRoot32BitConstants(1, kObjectConstantDwords, &constants, 0);
            list->DrawIndexedInstanced(submesh.indexCount, 1, submesh.indexStart, 0, 0);
        }
    }

    DrawBeams(list, frameIndex, beams);
}

} // namespace client::renderer
