#pragma once

#include <cstdint>
#include <filesystem>

namespace haste {

// Loads the bootstrap DLL into the process and calls its `Launch` export, which starts the agent.
// Throws std::runtime_error when any step fails.
void injectAgent(std::uint32_t processId, const std::filesystem::path& bootstrapPath);

} // namespace haste
