#include "pipe/pipe_client.h"

#include <windows.h>

#include <array>

namespace haste {

namespace {

constexpr wchar_t PipeName[] = L"\\\\.\\pipe\\__haste";
constexpr DWORD RetryDelayMs = 250;

} // namespace

PipeClient::~PipeClient() {
    isStopping_ = true;
    while (!isStopped_) {
        // Again and again: a cancel that arrives just before the read starts is lost.
        CancelSynchronousIo(reinterpret_cast<HANDLE>(pthread_gethandle(thread_.native_handle())));
        Sleep(1);
    }
    thread_.join();
}

void PipeClient::reconnect() {
    mustReconnect_ = true; // Seen at the next bytes, and a gap is noticed only while bytes are coming.
}

void PipeClient::run() {
    while (!isStopping_) {
        const HANDLE pipe = CreateFileW(PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(RetryDelayMs); // MTGO is not open, or the agent is not in it yet.
            continue;
        }
        mustReconnect_ = false;
        inbox_.startConnection();
        isConnected_ = true;
        readUntilBroken(pipe);
        isConnected_ = false;
        CloseHandle(pipe);
    }
    isStopped_ = true;
}

void PipeClient::readUntilBroken(void* pipe) {
    std::array<std::uint8_t, 64 * 1024> buffer;
    while (!isStopping_ && !mustReconnect_) {
        DWORD readSize = 0;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &readSize, nullptr) || readSize == 0) {
            return;
        }
        inbox_.append({buffer.data(), readSize});
    }
}

} // namespace haste
