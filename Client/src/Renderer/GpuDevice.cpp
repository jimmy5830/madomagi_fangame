#include "Renderer/GpuDevice.h"

namespace client::renderer
{

GpuDevice::~GpuDevice()
{
    if (m_device)
    {
        WaitIdle(); // never release resources the GPU may still be reading
    }
    if (m_fenceEvent != nullptr)
    {
        CloseHandle(m_fenceEvent);
    }
}

bool GpuDevice::Initialize(HWND hwnd, std::uint32_t width, std::uint32_t height)
{
    m_width = width == 0 ? 1 : width;
    m_height = height == 0 ? 1 : height;

    if (!CreateDevice() || !CreateSwapChain(hwnd))
    {
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = kFrameCount;
    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc{};
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.NumDescriptors = 1;
    if (!RENDERER_CHECK(m_device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap))) ||
        !RENDERER_CHECK(m_device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap))))
    {
        return false;
    }
    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    if (!CreateBackBufferViews() || !CreateDepthBuffer())
    {
        return false;
    }

    for (FrameContext& frame : m_frames)
    {
        if (!RENDERER_CHECK(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                             IID_PPV_ARGS(&frame.allocator))))
        {
            return false;
        }
    }
    if (!RENDERER_CHECK(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_frames[0].allocator.Get(),
                                                    nullptr, IID_PPV_ARGS(&m_commandList))))
    {
        return false;
    }
    m_commandList->Close(); // BeginFrame resets it

    if (!RENDERER_CHECK(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                         IID_PPV_ARGS(&m_uploadAllocator))) ||
        !RENDERER_CHECK(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_uploadAllocator.Get(),
                                                    nullptr, IID_PPV_ARGS(&m_uploadList))))
    {
        return false;
    }
    m_uploadList->Close();

    if (!RENDERER_CHECK(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence))))
    {
        return false;
    }
    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (m_fenceEvent == nullptr)
    {
        return false;
    }

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    return true;
}

bool GpuDevice::CreateDevice()
{
    UINT factoryFlags = 0;
#if defined(_DEBUG)
    // The debug layer validates every API call; its messages show up in the debugger output.
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
    {
        debug->EnableDebugLayer();
        factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
    }
#endif

    if (!RENDERER_CHECK(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory))))
    {
        return false;
    }

    // Prefer the discrete GPU; skip software adapters (fall back to WARP only if nothing else works).
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                           IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
         ++i)
    {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
        {
            continue;
        }
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device))))
        {
            wchar_t message[256];
            swprintf_s(message, L"[D3D12] Adapter: %ls\n", desc.Description);
            OutputDebugStringW(message);
            break;
        }
    }
    if (!m_device)
    {
        ComPtr<IDXGIAdapter> warp;
        if (!RENDERER_CHECK(m_factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) ||
            !RENDERER_CHECK(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device))))
        {
            return false;
        }
        OutputDebugStringW(L"[D3D12] Adapter: WARP (software)\n");
    }

#if defined(_DEBUG)
    ComPtr<ID3D12InfoQueue> infoQueue;
    if (SUCCEEDED(m_device.As(&infoQueue)))
    {
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
    }
#endif

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    return RENDERER_CHECK(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_directQueue)));
}

bool GpuDevice::CreateSwapChain(HWND hwnd)
{
    BOOL allowTearing = FALSE;
    m_tearingSupported = SUCCEEDED(m_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing,
                                                                  sizeof(allowTearing))) &&
                         allowTearing != FALSE;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = m_width;
    desc.Height = m_height;
    desc.Format = kBackBufferFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kFrameCount;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = m_tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

    ComPtr<IDXGISwapChain1> swapChain1;
    if (!RENDERER_CHECK(
            m_factory->CreateSwapChainForHwnd(m_directQueue.Get(), hwnd, &desc, nullptr, nullptr, &swapChain1)))
    {
        return false;
    }
    m_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER); // fullscreen is handled by the app
    return RENDERER_CHECK(swapChain1.As(&m_swapChain));
}

bool GpuDevice::CreateBackBufferViews()
{
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < kFrameCount; ++i)
    {
        if (!RENDERER_CHECK(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_backBuffers[i]))))
        {
            return false;
        }
        m_device->CreateRenderTargetView(m_backBuffers[i].Get(), nullptr, rtv);
        rtv.ptr += m_rtvDescriptorSize;
    }
    return true;
}

bool GpuDevice::CreateDepthBuffer()
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = m_width;
    desc.Height = m_height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = kDepthFormat;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clear{};
    clear.Format = kDepthFormat;
    clear.DepthStencil.Depth = kDepthClear;

    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    m_depthBuffer.Reset();
    if (!RENDERER_CHECK(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                          D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear,
                                                          IID_PPV_ARGS(&m_depthBuffer))))
    {
        return false;
    }
    m_device->CreateDepthStencilView(m_depthBuffer.Get(), nullptr, m_dsvHeap->GetCPUDescriptorHandleForHeapStart());
    return true;
}

ID3D12GraphicsCommandList* GpuDevice::BeginFrame(const float clearColor[4])
{
    FrameContext& frame = m_frames[m_frameIndex];
    WaitForFence(frame.fenceValue); // the GPU must be done with this back buffer's previous frame

    frame.allocator->Reset();
    m_commandList->Reset(frame.allocator.Get(), nullptr);

    ID3D12Resource* backBuffer = m_backBuffers[m_frameIndex].Get();
    const D3D12_RESOURCE_BARRIER toRenderTarget =
        TransitionBarrier(backBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    m_commandList->ResourceBarrier(1, &toRenderTarget);

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(m_frameIndex) * m_rtvDescriptorSize;
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();

    m_commandList->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
    m_commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, kDepthClear, 0, 0, nullptr);
    m_commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

    const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f};
    const D3D12_RECT scissor{0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height)};
    m_commandList->RSSetViewports(1, &viewport);
    m_commandList->RSSetScissorRects(1, &scissor);

    return m_commandList.Get();
}

void GpuDevice::EndFrame(bool vsync)
{
    const D3D12_RESOURCE_BARRIER toPresent = TransitionBarrier(
        m_backBuffers[m_frameIndex].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    m_commandList->ResourceBarrier(1, &toPresent);
    m_commandList->Close();

    ID3D12CommandList* lists[] = {m_commandList.Get()};
    m_directQueue->ExecuteCommandLists(1, lists);

    const UINT syncInterval = vsync ? 1 : 0;
    const UINT presentFlags = (!vsync && m_tearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    const HRESULT hr = m_swapChain->Present(syncInterval, presentFlags);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
    {
        RENDERER_CHECK(m_device->GetDeviceRemovedReason());
    }

    m_frames[m_frameIndex].fenceValue = Signal();
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
}

bool GpuDevice::Resize(std::uint32_t width, std::uint32_t height)
{
    if (width == 0 || height == 0 || (width == m_width && height == m_height))
    {
        return true;
    }

    WaitIdle(); // back buffers may still be referenced by in-flight frames
    for (ComPtr<ID3D12Resource>& buffer : m_backBuffers)
    {
        buffer.Reset();
    }

    m_width = width;
    m_height = height;
    if (!RENDERER_CHECK(m_swapChain->ResizeBuffers(kFrameCount, m_width, m_height, kBackBufferFormat,
                                                   m_tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0)))
    {
        return false;
    }
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    return CreateBackBufferViews() && CreateDepthBuffer();
}

void GpuDevice::WaitIdle()
{
    if (m_directQueue && m_fence)
    {
        WaitForFence(Signal());
    }
}

ID3D12GraphicsCommandList* GpuDevice::BeginUpload()
{
    m_uploadAllocator->Reset();
    m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);
    return m_uploadList.Get();
}

bool GpuDevice::EndUploadAndWait()
{
    if (!RENDERER_CHECK(m_uploadList->Close()))
    {
        return false;
    }
    ID3D12CommandList* lists[] = {m_uploadList.Get()};
    m_directQueue->ExecuteCommandLists(1, lists);
    WaitForFence(Signal());
    return true;
}

UINT64 GpuDevice::Signal()
{
    const UINT64 value = m_nextFenceValue++;
    m_directQueue->Signal(m_fence.Get(), value);
    return value;
}

void GpuDevice::WaitForFence(UINT64 value)
{
    if (value == 0 || m_fence->GetCompletedValue() >= value)
    {
        return;
    }
    m_fence->SetEventOnCompletion(value, m_fenceEvent);
    WaitForSingleObject(m_fenceEvent, INFINITE);
}

} // namespace client::renderer
