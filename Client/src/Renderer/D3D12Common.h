#pragma once

// Shared DX12 includes and small helpers. No d3dx12.h: every descriptor is spelled out
// so the pipeline setup stays explicit and readable.

#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdio>
#include <filesystem>

namespace client::renderer
{

using Microsoft::WRL::ComPtr;

// Logs a failed HRESULT with its call site to the debugger output and returns false.
inline bool CheckHr(HRESULT hr, const char* expr, const char* file, int line) noexcept
{
    if (SUCCEEDED(hr))
    {
        return true;
    }
    char message[512];
    std::snprintf(message, sizeof(message), "[D3D12] %s failed (hr=0x%08X) at %s:%d\n", expr,
                  static_cast<unsigned>(hr), file, line);
    OutputDebugStringA(message);
    return false;
}

#define RENDERER_CHECK(expr) ::client::renderer::CheckHr((expr), #expr, __FILE__, __LINE__)

[[nodiscard]] inline D3D12_HEAP_PROPERTIES HeapProps(D3D12_HEAP_TYPE type) noexcept
{
    D3D12_HEAP_PROPERTIES props{};
    props.Type = type;
    props.CreationNodeMask = 1;
    props.VisibleNodeMask = 1;
    return props;
}

[[nodiscard]] inline D3D12_RESOURCE_DESC BufferDesc(UINT64 size) noexcept
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}

[[nodiscard]] inline D3D12_RESOURCE_BARRIER TransitionBarrier(ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                                                              D3D12_RESOURCE_STATES after) noexcept
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

[[nodiscard]] constexpr UINT64 AlignUp(UINT64 value, UINT64 alignment) noexcept
{
    return (value + alignment - 1) & ~(alignment - 1);
}

// Compiles one entry point of an HLSL file at runtime (shaders live next to the exe, so edits need no rebuild).
// Compiler errors go to the debugger output.
[[nodiscard]] inline bool CompileShader(const std::filesystem::path& path, const char* entry, const char* target,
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

} // namespace client::renderer
