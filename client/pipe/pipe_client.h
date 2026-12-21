#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "core/stream/inbox.h"

namespace haste {

// Reads and writes the agent's pipe on its own thread, and reconnects whenever the connection breaks.
class PipeClient {
public:
    // Throws std::system_error if the wake-up event cannot be created.
    explicit PipeClient(Inbox& inbox);
    ~PipeClient();
    PipeClient(const PipeClient&) = delete;
    PipeClient& operator=(const PipeClient&) = delete;

    // Never blocks. The frame is dropped if there is no connection: a stale command is worthless.
    void send(std::vector<std::uint8_t> frame);

    // The agent sends a snapshot to every new connection.
    void reconnect();

private:
    // HANDLE is void*; this keeps windows.h out of the header.
    struct HandleCloser {
        void operator()(void* handle) const;
    };
    using UniqueHandle = std::unique_ptr<void, HandleCloser>;

    void run();
    void serve(void* pipe, void* readDone, void* writeDone);
    bool writeOutgoing(void* pipe, void* writeDone);

    Inbox& inbox_;
    UniqueHandle wake_; // signaled when any of the members below changes
    std::atomic<bool> isStopping_ = false;
    std::atomic<bool> mustReconnect_ = false;
    std::mutex outgoingMutex_;
    std::vector<std::vector<std::uint8_t>> outgoing_;
    std::thread thread_; // last: the thread uses the other members from its first instruction
};

} // namespace haste
