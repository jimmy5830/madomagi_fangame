#pragma once

// HUD text without a font file or texture: each glyph is a 5x7 dot matrix, and every lit dot is one solid quad
// written into a per-frame dynamic vertex buffer, then drawn in screen space (Overlay.hlsl) over the 3D scene.
// The glyph table covers what the HUD prints (digits, ':', space and a few letters); unknown characters draw as
// blanks. Extend kGlyphs in TextOverlay.cpp when a new character is needed.
// The same buffer also takes simple shapes (OverlayShape: thick lines, round dots, filled rectangles), e.g. the bow
// reticle, the cutscene letterbox bars and its screen fade.

#include "Renderer/D3D12Common.h"

#include <DirectXMath.h>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace client::renderer
{

struct OverlayText
{
    std::string_view text; // must stay alive until Draw returns
    float x = 0.0f;        // pixels from the window's left edge to the first glyph's left edge
    float y = 0.0f;        // pixels from the window's top edge to the glyphs' top edge
    float dot = 4.0f;      // size of one font dot in pixels (glyph = 5 x 7 dots, advance = 6 dots)
    DirectX::XMFLOAT4 color{1.0f, 1.0f, 1.0f, 1.0f};
    bool shadow = true;    // a dark copy one dot down-right, readable over the bright grid and models
};

// A screen-space line (a thick segment, square ends) or a round dot (centred on a, `size` = radius).
struct OverlayShape
{
    enum class Kind : std::uint8_t
    {
        Line,
        Dot,
        Rect, // filled axis-aligned rectangle from a (top-left) to b (bottom-right): letterbox bars, fades
    };
    Kind kind = Kind::Line;
    DirectX::XMFLOAT2 a{};  // pixels from the top-left corner
    DirectX::XMFLOAT2 b{};  // line end (ignored for a dot)
    float size = 2.0f;      // line thickness, or dot radius, in pixels
    DirectX::XMFLOAT4 color{1.0f, 1.0f, 1.0f, 1.0f};
    float outline = 1.0f;   // pixels of dark translucent rim drawn under it (0 = none), readable over bright sky
    bool overText = false;  // drawn after the text instead of before it (a screen fade covers the HUD too)
};

class TextOverlay
{
public:
    static constexpr UINT kMaxQuads = 4096; // per frame (in quad-equivalents of vertices); anything past it is dropped

    [[nodiscard]] bool Initialize(ID3D12Device* device, const std::filesystem::path& shaderDirectory);

    // Records the shape and text draws into `list` (the frame's render target must be bound), shapes first.
    // `width` x `height` is the back buffer size in pixels.
    void Draw(ID3D12GraphicsCommandList* list, UINT frameIndex, UINT width, UINT height,
              std::span<const OverlayText> texts, std::span<const OverlayShape> shapes = {});

private:
    struct OverlayVertex
    {
        float position[2];
        float color[4];
    };
    static constexpr UINT kVerticesPerQuad = 6;
    static constexpr UINT kMaxVertices = kMaxQuads * kVerticesPerQuad;
    static constexpr UINT64 kRegionBytes = UINT64{kMaxVertices} * sizeof(OverlayVertex);

    [[nodiscard]] bool CreateRootSignature(ID3D12Device* device);
    [[nodiscard]] bool CreatePipeline(ID3D12Device* device, const std::filesystem::path& shaderPath);

    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pipeline;
    ComPtr<ID3D12Resource> m_vertexRing; // GpuDevice::kFrameCount regions
    std::byte* m_vertexRingMapped = nullptr;
};

} // namespace client::renderer
