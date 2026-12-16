#include "pipe/pipe_client.h"

#include <windows.h>

#include <array>
#include <utility>

namespace haste {

namespace {

constexpr wchar_t PipeName[] = L"\\\\.\\pipe\\__haste";
constexpr DWORD RetryDelayMs = 250;
constexpr DWORD WriteTimeoutMs = 2000;

} // namespace

PipeClient::PipeClient(Inbox& inbox)
    : inbox_(inbox), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), thread_([this] { run(); }) {}

PipeClient::~PipeClient() {
    isStopping_ = true;
    SetEvent(wake_);
    thread_.join();
    CloseHandle(wake_);
}

void PipeClient::send(std::vector<std::uint8_t> frame) {
    {
        const std::lock_guard lock(outgoingMutex_);
        outgoing_.push_back(std::move(frame));
    }
    SetEvent(wake_);
}

void PipeClient::reconnect() {
    mustReconnect_ = true;
    SetEvent(wake_);
}

void PipeClient::run() {
    while (!isStopping_) {
        // Overlapped: otherwise a write would wait for the read that is always pending. And MTGO's process may know who we
        // are, but not act as us.
        const HANDLE pipe = CreateFileW(PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            WaitForSingleObject(wake_, RetryDelayMs); // MTGO is not open, or the agent is not in it yet.
            continue;
        }
        mustReconnect_ = false;
        {
            const std::lock_guard lock(outgoingMutex_);
            outgoing_.clear(); // They were about what the old connection showed.
        }
        inbox_.startConnection();
        serve(pipe);
        CloseHandle(pipe);
    }
}

void PipeClient::serve(void* pipe) {
    const HANDLE readDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE writeDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::array<std::uint8_t, 64 * 1024> buffer;

    bool isConnected = true;
    while (isConnected) {
        OVERLAPPED read = {};
        read.hEvent = readDone;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, &read) && GetLastError() != ERROR_IO_PENDING) {
            break;
        }

        const std::array<HANDLE, 2> events = {readDone, wake_};
        while (isConnected && WaitForMultipleObjects(2, events.data(), FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            isConnected = !isStopping_ && !mustReconnect_ && writeOutgoing(pipe, writeDone);
        }
        if (!isConnected) {
            CancelIoEx(pipe, &read);
        }
        // Also after a cancel: until it is really over, Windows may still write in the buffer.
        DWORD readSize = 0;
        if (!GetOverlappedResult(pipe, &read, &readSize, TRUE) || readSize == 0) {
            break;
        }
        inbox_.append({buffer.data(), readSize});
    }
    CloseHandle(readDone);
    CloseHandle(writeDone);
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
