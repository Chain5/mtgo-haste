#include "pipe/pipe_client.h"

#include <array>
#include <system_error>
#include <utility>

#include <windows.h>

namespace haste {

namespace {

constexpr wchar_t PipeName[] = L"\\\\.\\pipe\\__haste";
constexpr DWORD RetryDelayMs = 250;
constexpr DWORD WriteTimeoutMs = 2000;

// Throws instead of starting the thread: without this event, the thread could neither wait between connection attempts
// nor be stopped.
HANDLE createWakeEvent() {
    const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (event == nullptr) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "CreateEventW");
    }
    return event;
}

// Overlapped, because a synchronous write would block behind the pending read. SECURITY_IDENTIFICATION lets MTGO's
// process identify us but not impersonate us. Returns null on failure, not INVALID_HANDLE_VALUE.
HANDLE openPipe() {
    const HANDLE pipe = CreateFileW(PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    return pipe == INVALID_HANDLE_VALUE ? nullptr : pipe;
}

} // namespace

void PipeClient::HandleCloser::operator()(void* handle) const {
    CloseHandle(handle);
}

PipeClient::PipeClient(Inbox& inbox) : inbox_(inbox), wake_(createWakeEvent()), thread_([this] { run(); }) {}

PipeClient::~PipeClient() {
    isStopping_ = true;
    SetEvent(wake_.get());
    thread_.join();
}

void PipeClient::send(std::vector<std::uint8_t> frame) {
    {
        const std::lock_guard lock(outgoingMutex_);
        outgoing_.push_back(std::move(frame));
    }
    SetEvent(wake_.get());
}

void PipeClient::reconnect() {
    mustReconnect_ = true;
    SetEvent(wake_.get());
}

void PipeClient::run() {
    while (!isStopping_) {
        // Manual-reset: ReadFile and WriteFile reset them when each operation starts.
        const UniqueHandle readDone(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        const UniqueHandle writeDone(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        const UniqueHandle pipe(openPipe());
        if (!readDone || !writeDone || !pipe) {
            // Usually MTGO is not running or the agent is not loaded yet. A failed event creation is retried the same
            // way, as a failed connection attempt.
            WaitForSingleObject(wake_.get(), RetryDelayMs);
            continue;
        }
        mustReconnect_ = false;
        {
            // Drop commands queued for the previous connection: they refer to a table that no longer exists.
            const std::lock_guard lock(outgoingMutex_);
            outgoing_.clear();
        }
        inbox_.startConnection();
        serve(pipe.get(), readDone.get(), writeDone.get());
    }
}

void PipeClient::serve(void* pipe, void* readDone, void* writeDone) {
    std::array<std::uint8_t, 64 * 1024> buffer;

    bool isConnected = true;
    while (isConnected) {
        OVERLAPPED read = {};
        read.hEvent = readDone;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, &read) && GetLastError() != ERROR_IO_PENDING) {
            break;
        }

        const std::array<HANDLE, 2> events = {readDone, wake_.get()};
        while (isConnected && WaitForMultipleObjects(2, events.data(), FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            isConnected = !isStopping_ && !mustReconnect_ && writeOutgoing(pipe, writeDone);
        }
        if (!isConnected) {
            CancelIoEx(pipe, &read);
        }
        // Wait even after a cancel: until the I/O completes, Windows may still write to the buffer.
        DWORD readSize = 0;
        if (!GetOverlappedResult(pipe, &read, &readSize, TRUE) || readSize == 0) {
            break;
        }
        inbox_.append({buffer.data(), readSize});
    }
}

bool PipeClient::writeOutgoing(void* pipe, void* writeDone) {
    std::vector<std::vector<std::uint8_t>> frames;
    {
        const std::lock_guard lock(outgoingMutex_);
        frames = std::exchange(outgoing_, {});
    }
    for (const std::vector<std::uint8_t>& frame : frames) {
        OVERLAPPED write = {};
        write.hEvent = writeDone;
        if (!WriteFile(pipe, frame.data(), static_cast<DWORD>(frame.size()), nullptr, &write) && GetLastError() != ERROR_IO_PENDING) {
            return false;
        }
        if (WaitForSingleObject(writeDone, WriteTimeoutMs) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &write);
        }
        DWORD writtenSize = 0;
        if (!GetOverlappedResult(pipe, &write, &writtenSize, TRUE) || writtenSize != frame.size()) {
            return false;
        }
    }
    return true;
}

} // namespace haste
