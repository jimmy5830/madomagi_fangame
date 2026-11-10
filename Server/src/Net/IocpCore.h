#pragma once

// Thin owner of the I/O Completion Port and its worker thread pool.
// Completions are forwarded through a plain function pointer (no std::function in the hot path).

#include <WinSock2.h>

#include <thread>
#include <vector>

namespace server::network
{

class IocpCore
{
public:
    using DispatchFn = void (*)(void* context, OVERLAPPED* overlapped, DWORD bytesTransferred, bool success);

    IocpCore() = default;
    ~IocpCore() { Stop(); }
    IocpCore(const IocpCore&) = delete;
    IocpCore& operator=(const IocpCore&) = delete;

    // workerCount == 0 -> NumCores * 2 (per project spec).
    [[nodiscard]] bool Start(unsigned workerCount, DispatchFn dispatch, void* context);
    void Stop();

    [[nodiscard]] bool Register(HANDLE handle) const noexcept;
    [[nodiscard]] unsigned WorkerCount() const noexcept { return static_cast<unsigned>(m_workers.size()); }

private:
    void WorkerLoop();

    HANDLE m_iocp = nullptr;
    DispatchFn m_dispatch = nullptr;
    void* m_context = nullptr;
    std::vector<std::thread> m_workers;
};

} // namespace server::network
