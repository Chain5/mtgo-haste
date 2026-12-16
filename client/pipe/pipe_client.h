#pragma once

#include <atomic>
#include <thread>

#include "core/inbox.h"

namespace haste {

// Reads the agent's pipe on its own thread, and connects again whenever it breaks.
class PipeClient {
public:
    explicit PipeClient(Inbox& inbox) : inbox_(inbox), thread_([this] { run(); }) {}
    ~PipeClient();
    PipeClient(const PipeClient&) = delete;
    PipeClient& operator=(const PipeClient&) = delete;

    bool isConnected() const { return isConnected_; }

    // The agent greets every new connection with a snapshot.
    void reconnect();

private:
    void run();
    void readUntilBroken(void* pipe);

    Inbox& inbox_;
    std::atomic<bool> isStopping_ = false;
    std::atomic<bool> isStopped_ = false;
    std::atomic<bool> mustReconnect_ = false;
    std::atomic<bool> isConnected_ = false;
    std::thread thread_; // last: it uses the others from its first instruction
};

} // namespace haste
