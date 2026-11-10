#include "Net/IocpCore.h"

#include <algorithm>

namespace server::network
{

namespace
{
constexpr ULONG_PTR kShutdownKey = static_cast<ULONG_PTR>(-1);
constexpr ULONG_PTR kSocketKey = 1;
} // namespace

bool IocpCore::Start(unsigned workerCount, DispatchFn dispatch, void* context)
{
    if (m_iocp != nullptr || dispatch == nullptr)
    {
        return false;
    }

    m_iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
    if (m_iocp == nullptr)
    {
        return false;
    }

    m_dispatch = dispatch;
    m_context = context;

    if (workerCount == 0)
    {
        workerCount = std::max(2u, std::thread::hardware_concurrency() * 2);
    }

    m_workers.reserve(workerCount);
    for (unsigned i = 0; i < workerCount; ++i)
    {
        m_workers.emplace_back([this] { WorkerLoop(); });
    }
    return true;
}

void IocpCore::Stop()
{
    if (m_iocp == nullptr)
    {
        return;
    }

    for (std::size_t i = 0; i < m_workers.size(); ++i)
    {
        PostQueuedCompletionStatus(m_iocp, 0, kShutdownKey, nullptr);
    }
    for (std::thread& worker : m_workers)
    {
        worker.join();
    }
    m_workers.clear();

    CloseHandle(m_iocp);
    m_iocp = nullptr;
}

bool IocpCore::Register(HANDLE handle) const noexcept
{
    return CreateIoCompletionPort(handle, m_iocp, kSocketKey, 0) == m_iocp;
}

void IocpCore::WorkerLoop()
{
    for (;;)
    {
        DWORD bytes = 0;
        ULONG_PTR key = 0;
        OVERLAPPED* overlapped = nullptr;

        const BOOL ok = GetQueuedCompletionStatus(m_iocp, &bytes, &key, &overlapped, INFINITE);
        if (overlapped == nullptr)
        {
            // Either a posted shutdown packet or the port itself failed: leave in both cases.
            break;
        }
        m_dispatch(m_context, overlapped, bytes, ok != FALSE);
    }
}

} // namespace server::network
