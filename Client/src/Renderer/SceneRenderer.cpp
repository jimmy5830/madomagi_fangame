#include "Renderer/SceneRenderer.h"

#include "Soulgem/SgmReader.h"

#include <d3dcompiler.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

namespace client::renderer
{

using namespace DirectX;

namespace
{

[[nodiscard]] bool CompileShader(const std::filesystem::path& path, const char* entry, const char* target,
                                 ComPtr<ID3DBlob>& out)
{
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION; // readable in PIX / RenderDoc
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, target,
                                          flags, 0, &out, &errors);
    if (errors)
    {
        OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
    }
    return RENDERER_CHECK(hr);
}

} // namespace

// The cooked vertex layout is uploaded as-is, so it must be byte-identical to the renderer's.
static_assert(sizeof(Vertex) == sizeof(soulgem::SgmVertex));
static_assert(offsetof(Vertex, position) == offsetof(soulgem::SgmVertex, position));
static_assert(offsetof(Vertex, normal) == offsetof(soulgem::SgmVertex, normal));

bool SceneRenderer::Initialize(GpuDevice& device, const std::filesystem::path& shaderDirectory,
                               const std::filesystem::path& assetDirectory)
{
    ID3D12Device* d3d = device.Device();
    if (!CreateRootSignature(d3d) || !CreatePipeline(d3d, shaderDirectory / L"Basic.hlsl") ||
        !CreateFrameConstants(d3d))
    {
        return false;
    }

    if (!UploadMesh(device, GenerateCube(), m_meshes[static_cast<std::size_t>(MeshId::Cube)]) ||
        !UploadMesh(device, GenerateSphere(48, 24), m_meshes[static_cast<std::size_t>(MeshId::Sphere)]))
    {
        return false;
    }

    // A missing or invalid cooked asset is not fatal: the scene still runs with the primitive stand-in.
    if (!LoadCookedMesh(device, assetDirectory / L"Player.sgm", MeshId::Player))
    {
        OutputDebugStringW(L"[Assets] Player.sgm unavailable, using the cube\n");
        m_meshes[static_cast<std::size_t>(MeshId::Player)] = m_meshes[static_cast<std::size_t>(MeshId::Cube)];
    }
    return true;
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
    for (const soulgem::SgmSubmesh& s : view.submeshes)
    {
        Submesh submesh{s.indexStart, s.indexCount};
        std::memcpy(submesh.color, s.baseColor, sizeof(submesh.color));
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

bool SceneRenderer::CreateRootSignature(ID3D12Device* device)
{
    D3D12_ROOT_PARAMETER params[2]{};

    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; // b0: FrameConstants
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; // b1: ObjectConstants
    params[1].Constants.ShaderRegister = 1;
    params[1].Constants.Num32BitValues = kObjectConstantDwords;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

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
                           std::span<const DrawItem> items)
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
    // Write-combined upload memory: one memcpy, never read back.
    const UINT64 slotOffset = static_cast<UINT64>(frameIndex) * kFrameConstantsStride;
    std::memcpy(m_frameConstantsMapped + slotOffset, &frame, sizeof(frame));

    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetPipelineState(m_pipeline.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->SetGraphicsRootConstantBufferView(
        0, m_frameConstants->GetGPUVirtualAddress() + slotOffset);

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
        for (const Submesh& submesh : mesh.submeshes)
        {
            // Material color tinted by the per-item color (white = authored color unchanged).
            const ObjectConstants constants{
                item.world,
                {item.color.x * submesh.color[0], item.color.y * submesh.color[1], item.color.z * submesh.color[2],
                 item.color.w * submesh.color[3]},
            };
            list->SetGraphicsRoot32BitConstants(1, kObjectConstantDwords, &constants, 0);
            list->DrawIndexedInstanced(submesh.indexCount, 1, submesh.indexStart, 0, 0);
        }
    }
}

} // namespace client::renderer
