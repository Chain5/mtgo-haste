#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <vector>

#include "pipe/pipe_client.h"

namespace {

using Bytes = std::vector<std::uint8_t>;

void check(bool isTrue, const char* promise) {
    if (!isTrue) {
        std::fprintf(stderr, "pipe test: broken: %s (error %lu)\n", promise, GetLastError());
        std::exit(1);
    }
}

HANDLE waitForClient() {
    const HANDLE pipe = CreateNamedPipeW(L"\\\\.\\pipe\\__haste", PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
    check(pipe != INVALID_HANDLE_VALUE, "the test can create the pipe");
    check(ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED, "the client connects");
    return pipe;
}

void sendToClient(HANDLE pipe, const Bytes& bytes) {
    DWORD size = 0;
    check(WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &size, nullptr), "the test can write");
}

void expectInInbox(haste::Inbox& inbox, const Bytes& expected) {
    bool isNewConnection = false;
    Bytes received;
    for (int attempt = 0; attempt < 500 && received.size() < expected.size(); ++attempt) {
        const haste::Inbox::Content content = inbox.take();
        isNewConnection = isNewConnection || content.isNewConnection;
        received.insert(received.end(), content.bytes.begin(), content.bytes.end());
        Sleep(10);
    }
    check(isNewConnection, "a new connection is announced");
    check(received == expected, "the bytes arrive");
}

} // namespace

int main() {
    // A wait that never ends is the failure this test is for.
    CreateThread(nullptr, 0, [](void*) -> DWORD {
        Sleep(30'000);
        std::fputs("pipe test: stuck\n", stderr);
        ExitProcess(1);
    }, nullptr, 0, nullptr);

    haste::Inbox inbox;
    std::optional<haste::PipeClient> pipeClient(inbox);

    HANDLE pipe = waitForClient();
    sendToClient(pipe, {1, 2, 3});
    expectInInbox(inbox, {1, 2, 3});

    // The client is waiting for more, and must be able to write all the same.
    pipeClient->send({7, 8, 9});
    std::array<std::uint8_t, 16> buffer = {};
    DWORD size = 0;
    check(ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr), "the client writes while it reads");
    check(size == 3 && buffer[0] == 7 && buffer[2] == 9, "what it writes arrives");

    CloseHandle(pipe); // MTGO closes
    pipe = waitForClient();
    sendToClient(pipe, {4});
    expectInInbox(inbox, {4});

    pipeClient->reconnect(); // after a gap in the updates
    check(!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr), "the client leaves");
    CloseHandle(pipe);
    pipe = waitForClient();
    sendToClient(pipe, {5});
    expectInInbox(inbox, {5});

    pipeClient.reset(); // with a read pending
    std::puts("pipe test: OK");
    return 0;
}
