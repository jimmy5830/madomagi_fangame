#include "Renderer/TextOverlay.h"

#include "Renderer/GpuDevice.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace client::renderer
{

namespace
{

// 5x7 glyphs, one byte per row (top to bottom), bit 4 = leftmost column.
struct Glyph
{
    char c;
    std::array<std::uint8_t, 7> rows;
};

constexpr Glyph kGlyphs[] = {
    {'0', {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110}},
    {'1', {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}},
    {'2', {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111}},
    {'3', {0b11111, 0b00010, 0b00100, 0b00010, 0b00001, 0b10001, 0b01110}},
    {'4', {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010}},
    {'5', {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110}},
    {'6', {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110}},
    {'7', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000}},
    {'8', {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110}},
    {'9', {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100}},
    {':', {0b00000, 0b01100, 0b01100, 0b00000, 0b01100, 0b01100, 0b00000}},
    {'/', {0b00001, 0b00010, 0b00010, 0b00100, 0b01000, 0b01000, 0b10000}},
    {'A', {0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
    {'B', {0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110}},
    {'C', {0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110}},
    {'D', {0b11100, 0b10010, 0b10001, 0b10001, 0b10001, 0b10010, 0b11100}},
    {'E', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111}},
    {'G', {0b01110, 0b10001, 0b10000, 0b10111, 0b10001, 0b10001, 0b01111}},
    {'H', {0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
    {'I', {0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}},
    {'L', {0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111}},
    {'N', {0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001}},
    {'O', {0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
    {'P', {0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000}},
    {'R', {0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001}},
    {'S', {0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110}},
    {'T', {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100}},
    {'n', {0b00000, 0b00000, 0b10110, 0b11001, 0b10001, 0b10001, 0b10001}},
    {'o', {0b00000, 0b00000, 0b01110, 0b10001, 0b10001, 0b10001, 0b01110}},
    {'t', {0b01000, 0b01000, 0b11100, 0b01000, 0b01000, 0b01001, 0b00110}},
    {'u', {0b00000, 0b00000, 0b10001, 0b10001, 0b10001, 0b10011, 0b01101}},
};

constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;
constexpr int kAdvance = kGlyphWidth + 1; // one blank column between glyphs
constexpr float kShadowColor[4] = {0.0f, 0.0f, 0.0f, 0.85f};

[[nodiscard]] const Glyph* FindGlyph(char c) noexcept
{
    const auto it = std::ranges::find(kGlyphs, c, &Glyph::c);
    return it != std::end(kGlyphs) ? &*it : nullptr;
}

} // namespace

bool TextOverlay::Initialize(ID3D12Device* device, const std::filesystem::path& shaderDirectory)
{
    if (!CreateRootSignature(device) || !CreatePipeline(device, shaderDirectory / L"Overlay.hlsl"))
    {
        return false;
    }
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = BufferDesc(kRegionBytes * GpuDevice::kFrameCount);
    if (!RENDERER_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                        IID_PPV_ARGS(&m_vertexRing))))
    {
        return false;
    }
    const D3D12_RANGE noRead{0, 0};
    return RENDERER_CHECK(m_vertexRing->Map(0, &noRead, reinterpret_cast<void**>(&m_vertexRingMapped)));
}

bool TextOverlay::CreateRootSignature(ID3D12Device* device)
{
    D3D12_ROOT_PARAMETER param{};
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; // b0: viewport size
    param.Constants.ShaderRegister = 0;
    param.Constants.Num32BitValues = 2;
    param.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 1;
    desc.pParameters = &param;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS;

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

bool TextOverlay::CreatePipeline(ID3D12Device* device, const std::filesystem::path& shaderPath)
{
    ComPtr<ID3DBlob> vs;
    ComPtr<ID3DBlob> ps;
    if (!CompileShader(shaderPath, "VSMain", "vs_5_1", vs) || !CompileShader(shaderPath, "PSMain", "ps_5_1", ps))
    {
        return false;
    }

    const D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(OverlayVertex, position),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(OverlayVertex, color),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = m_rootSignature.Get();
    desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    desc.InputLayout = {inputLayout, static_cast<UINT>(std::size(inputLayout))};
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; // flat quads, winding does not matter
    desc.RasterizerState.DepthClipEnable = TRUE;

    // Straight alpha blending so the shadow can be translucent.
    D3D12_RENDER_TARGET_BLEND_DESC& blend = desc.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    desc.DepthStencilState.DepthEnable = FALSE; // always on top of the scene
    desc.DSVFormat = GpuDevice::kDepthFormat;    // the frame's depth buffer stays bound

    desc.SampleMask = UINT_MAX;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = GpuDevice::kBackBufferFormat;
    desc.SampleDesc.Count = 1;

    return RENDERER_CHECK(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_pipeline)));
}

void TextOverlay::Draw(ID3D12GraphicsCommandList* list, UINT frameIndex, UINT width, UINT height,
                       std::span<const OverlayText> texts, std::span<const OverlayShape> shapes)
{
    if ((texts.empty() && shapes.empty()) || width == 0 || height == 0)
    {
        return;
    }

    const UINT64 regionOffset = static_cast<UINT64>(frameIndex) * kRegionBytes;
    auto* out = reinterpret_cast<OverlayVertex*>(m_vertexRingMapped + regionOffset);
    UINT vertices = 0;

    // Everything is triangles; a primitive that does not fit whole is dropped.
    const auto emitTriangles = [&](const float (*corners)[2], UINT count, const float (&color)[4]) {
        if (vertices + count > kMaxVertices)
        {
            return;
        }
        for (UINT i = 0; i < count; ++i)
        {
            out[vertices++] = {{corners[i][0], corners[i][1]}, {color[0], color[1], color[2], color[3]}};
        }
    };
    const auto emitQuad = [&](float x0, float y0, float x1, float y1, const float (&color)[4]) {
        const float corners[6][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y0}, {x1, y1}, {x0, y1}};
        emitTriangles(corners, 6, color);
    };
    // A segment widened by `half` on each side (and past each end, so joints and outlines close).
    const auto emitLine = [&](const DirectX::XMFLOAT2& a, const DirectX::XMFLOAT2& b, float half,
                              const float (&color)[4]) {
        float dx = b.x - a.x;
        float dy = b.y - a.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length < 1e-3f)
        {
            dx = 1.0f;
            dy = 0.0f;
        }
        else
        {
            dx /= length;
            dy /= length;
        }
        const float ax = a.x - dx * half, ay = a.y - dy * half; // extended ends
        const float bx = b.x + dx * half, by = b.y + dy * half;
        const float nx = -dy * half, ny = dx * half;           // side offset
        const float corners[6][2] = {{ax + nx, ay + ny}, {bx + nx, by + ny}, {bx - nx, by - ny},
                                     {ax + nx, ay + ny}, {bx - nx, by - ny}, {ax - nx, ay - ny}};
        emitTriangles(corners, 6, color);
    };
    const auto emitDot = [&](const DirectX::XMFLOAT2& c, float radius, const float (&color)[4]) {
        constexpr int kSegments = 16;
        float corners[kSegments * 3][2];
        for (int i = 0; i < kSegments; ++i)
        {
            const float a0 = 6.2831853f * static_cast<float>(i) / kSegments;
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / kSegments;
            const float tri[3][2] = {{c.x, c.y},
                                     {c.x + std::cos(a0) * radius, c.y + std::sin(a0) * radius},
                                     {c.x + std::cos(a1) * radius, c.y + std::sin(a1) * radius}};
            std::memcpy(corners[i * 3], tri, sizeof(tri));
        }
        emitTriangles(corners, kSegments * 3, color);
    };

    // Shapes: every outline first, then every shape on top, so one shape's rim never covers another's body.
    for (const OverlayShape& shape : shapes)
    {
        if (shape.outline <= 0.0f)
        {
            continue;
        }
        const float rim[4] = {kShadowColor[0], kShadowColor[1], kShadowColor[2], kShadowColor[3] * shape.color.w * 0.6f};
        if (shape.kind == OverlayShape::Kind::Dot)
        {
            emitDot(shape.a, shape.size + shape.outline, rim);
        }
        else if (shape.kind == OverlayShape::Kind::Rect)
        {
            emitQuad(shape.a.x - shape.outline, shape.a.y - shape.outline, shape.b.x + shape.outline,
                     shape.b.y + shape.outline, rim);
        }
        else
        {
            emitLine(shape.a, shape.b, shape.size * 0.5f + shape.outline, rim);
        }
    }
    const auto emitShape = [&](const OverlayShape& shape) {
        const float color[4] = {shape.color.x, shape.color.y, shape.color.z, shape.color.w};
        if (shape.kind == OverlayShape::Kind::Dot)
        {
            emitDot(shape.a, shape.size, color);
        }
        else if (shape.kind == OverlayShape::Kind::Rect)
        {
            emitQuad(shape.a.x, shape.a.y, shape.b.x, shape.b.y, color);
        }
        else
        {
            emitLine(shape.a, shape.b, shape.size * 0.5f, color);
        }
    };
    for (const OverlayShape& shape : shapes)
    {
        if (!shape.overText)
        {
            emitShape(shape);
        }
    }
    const auto emitText = [&](const OverlayText& text, float offset, const float (&color)[4]) {
        float penX = text.x + offset;
        const float top = text.y + offset;
        for (const char c : text.text)
        {
            if (const Glyph* glyph = FindGlyph(c))
            {
                for (int row = 0; row < kGlyphHeight; ++row)
                {
                    for (int col = 0; col < kGlyphWidth; ++col)
                    {
                        if ((glyph->rows[static_cast<std::size_t>(row)] >> (kGlyphWidth - 1 - col)) & 1u)
                        {
                            const float x = penX + static_cast<float>(col) * text.dot;
                            const float y = top + static_cast<float>(row) * text.dot;
                            emitQuad(x, y, x + text.dot, y + text.dot, color);
                        }
                    }
                }
            }
            penX += static_cast<float>(kAdvance) * text.dot;
        }
    };

    for (const OverlayText& text : texts)
    {
        if (text.shadow)
        {
            emitText(text, std::max(1.0f, text.dot * 0.5f), kShadowColor);
        }
        const float color[4] = {text.color.x, text.color.y, text.color.z, text.color.w};
        emitText(text, 0.0f, color);
    }
    for (const OverlayShape& shape : shapes)
    {
        if (shape.overText)
        {
            emitShape(shape);
        }
    }
    if (vertices == 0)
    {
        return;
    }

    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetPipelineState(m_pipeline.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const float viewport[2] = {static_cast<float>(width), static_cast<float>(height)};
    list->SetGraphicsRoot32BitConstants(0, 2, viewport, 0);

    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = m_vertexRing->GetGPUVirtualAddress() + regionOffset;
    view.SizeInBytes = vertices * static_cast<UINT>(sizeof(OverlayVertex));
    view.StrideInBytes = sizeof(OverlayVertex);
    list->IASetVertexBuffers(0, 1, &view);
    list->DrawInstanced(vertices, 1, 0, 0);
}

} // namespace client::renderer
