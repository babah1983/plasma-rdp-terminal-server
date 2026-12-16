// SPDX-License-Identifier: GPL-2.0-or-later
// Codex/OpenAI: coherent, container-visible memory accounting for ALT Plasma.
#pragma once
#include <algorithm>
#include <cstdint>
#include <istream>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>

namespace PlasmaRdp {
struct MemorySnapshot { uint64_t totalKiB, availableKiB; };
inline uint64_t addMemory(uint64_t a, uint64_t b)
{
    return b > std::numeric_limits<uint64_t>::max() - a ? std::numeric_limits<uint64_t>::max() : a + b;
}
inline std::optional<MemorySnapshot> readMemorySnapshot(std::istream &input, bool swapIncluded)
{
    std::map<std::string, uint64_t> values;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::string key, number, unit;
        if (!(row >> key)) continue;
        if (key != "MemTotal:" && key != "MemAvailable:" && key != "MemFree:"
            && key != "Buffers:" && key != "Cached:" && key != "SReclaimable:"
            && key != "Shmem:" && key != "SwapTotal:" && key != "SwapFree:") continue;
        if (!(row >> number >> unit) || unit != "kB" || number.empty()
            || number.find_first_not_of("0123456789") != std::string::npos) return std::nullopt;
        try { values[key] = std::stoull(number); }
        catch (...) { return std::nullopt; }
    }
    if (!values.count("MemTotal:") || values["MemTotal:"] == 0) return std::nullopt;
    uint64_t total = values["MemTotal:"], available;
    if (values.count("MemAvailable:")) {
        available = values["MemAvailable:"]; // Zero is a real low-memory value.
    } else {
        if (!values.count("MemFree:")) return std::nullopt;
        available = addMemory(addMemory(values["MemFree:"], values["Buffers:"]),
                              addMemory(values["Cached:"], values["SReclaimable:"]));
        available = available > values["Shmem:"] ? available - values["Shmem:"] : 0;
    }
    available = std::min(available, total);
    if (swapIncluded) {
        total = addMemory(total, values["SwapTotal:"]);
        available = addMemory(available, std::min(values["SwapFree:"], values["SwapTotal:"]));
    }
    return MemorySnapshot{total, available};
}
}
