#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "core/inbox.h"

namespace haste {

// Reads and writes the agent's pipe on its own thread, and connects again whenever it breaks.
class PipeClient {
public:
    explicit PipeClient(Inbox& inbox);
    ~PipeClient();
    PipeClient(const PipeClient&) = delete;
    PipeClient& operator=(const PipeClient&) = delete;

    // Never waits. Lost if there is no connection: a command is worth nothing later.
    void send(std::vector<std::uint8_t> frame);

    // The agent greets every new connection with a snapshot.
    void reconnect();

private:
    void run();
    void serve(void* pipe);
    bool writeOutgoing(void* pipe, void* writeDone);

    Inbox& inbox_;
    void* wake_; // set when something below has changed
    std::atomic<bool> isStopping_ = false;
    std::atomic<bool> mustReconnect_ = false;
    std::mutex outgoingMutex_;
    std::vector<std::vector<std::uint8_t>> outgoing_;
    std::thread thread_; // last: it uses the others from its first instruction
};

} // namespace haste
