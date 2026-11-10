#pragma once

// DX12 device core: adapter, direct queue, triple-buffered flip swap chain, RTV/DSV heaps,
// reverse-Z depth buffer and per-frame fences.
//
// Frame pipelining (kFrameCount = 3 frames in flight, one per back buffer):
//
//   CPU  | record F0 | record F1 | record F2 | wait(F0 fence) record F0' | ...
//   GPU             |  exec F0  |  exec F1  |  exec F2                   | ...
//
// BeginFrame() blocks only when the GPU is still executing the frame recorded three frames ago,
// so the CPU can run up to two frames ahead without overwriting resources the GPU is reading.

#include "Renderer/D3D12Common.h"

#include <array>
#include <cstdint>

namespace client::renderer
{

class GpuDevice
{
public:
    static constexpr UINT kFrameCount = 3;
    static constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    static constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;
    // Reverse-Z: near plane maps to 1, far plane to 0. Spreads float precision evenly over distance.
    static constexpr float kDepthClear = 0.0f;

    GpuDevice() = default;
    ~GpuDevice();

    GpuDevice(const GpuDevice&) = delete;
    GpuDevice& operator=(const GpuDevice&) = delete;

    [[nodiscard]] bool Initialize(HWND hwnd, std::uint32_t width, std::uint32_t height);

    // Waits for this back buffer's previous use, resets the command list, binds and clears
    // the back buffer + depth. Returns the open command list for scene recording.
    [[nodiscard]] ID3D12GraphicsCommandList* BeginFrame(const float clearColor[4]);
    void EndFrame(bool vsync);

    [[nodiscard]] bool Resize(std::uint32_t width, std::uint32_t height);
    void WaitIdle();

    // One-shot command list for static resource uploads at load time (blocks until the GPU is done).
    [[nodiscard]] ID3D12GraphicsCommandList* BeginUpload();
    [[nodiscard]] bool EndUploadAndWait();

    [[nodiscard]] ID3D12Device* Device() const noexcept { return m_device.Get(); }
    [[nodiscard]] UINT FrameIndex() const noexcept { return m_frameIndex; }
    [[nodiscard]] std::uint32_t Width() const noexcept { return m_width; }
    [[nodiscard]] std::uint32_t Height() const noexcept { return m_height; }
    [[nodiscard]] float AspectRatio() const noexcept
    {
        return m_height == 0 ? 1.0f : static_cast<float>(m_width) / static_cast<float>(m_height);
    }

private:
    struct FrameContext
    {
        ComPtr<ID3D12CommandAllocator> allocator;
        UINT64 fenceValue = 0; // value signaled after this frame's submission
    };

    [[nodiscard]] bool CreateDevice();
    [[nodiscard]] bool CreateSwapChain(HWND hwnd);
    [[nodiscard]] bool CreateBackBufferViews();
    [[nodiscard]] bool CreateDepthBuffer();
    void WaitForFence(UINT64 value);
    UINT64 Signal();

    ComPtr<IDXGIFactory6> m_factory;
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_directQueue;
    ComPtr<IDXGISwapChain3> m_swapChain;

    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    ComPtr<ID3D12DescriptorHeap> m_dsvHeap;
    UINT m_rtvDescriptorSize = 0;

    std::array<ComPtr<ID3D12Resource>, kFrameCount> m_backBuffers;
    ComPtr<ID3D12Resource> m_depthBuffer;

    std::array<FrameContext, kFrameCount> m_frames;
    ComPtr<ID3D12GraphicsCommandList> m_commandList;

    ComPtr<ID3D12CommandAllocator> m_uploadAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_uploadList;

    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    UINT64 m_nextFenceValue = 1;

    UINT m_frameIndex = 0;
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    bool m_tearingSupported = false;
};

} // namespace client::renderer
