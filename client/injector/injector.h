#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace haste {

// Loads the bootstrap DLL into the process and calls its `Launch` export, which starts the agent.
// Throws std::runtime_error when any step fails.
void injectAgent(std::uint32_t processId, const std::filesystem::path& bootstrapPath);

// The its of the running processes with this executable name, case ignored.
// Empty when there's none.
std::vector<std::uint32_t> findProcesses(const std::wstring& executableName);

} // namespace haste
