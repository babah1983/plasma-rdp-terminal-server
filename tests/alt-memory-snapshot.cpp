// SPDX-License-Identifier: GPL-2.0-or-later
#include "../runtime/alt-freememorynotifier/memorysnapshot.h"
#include <cassert>
#include <iostream>
using PlasmaRdp::readMemorySnapshot;
auto snapshot(const std::string &s, bool swap = false) { std::istringstream in(s); return readMemorySnapshot(in, swap); }
int main() {
    auto normal = snapshot("MemTotal: 4194304 kB\nMemFree: 10 kB\nCached: 20 kB\nMemAvailable: 2200000 kB\n");
    assert(normal && normal->totalKiB == 4194304 && normal->availableKiB == 2200000);
    auto low = snapshot("MemTotal: 4194304 kB\nMemAvailable: 0 kB\nCached: 999999 kB\n");
    assert(low && low->availableKiB == 0);
    auto fallback = snapshot("MemTotal: 1000 kB\nMemFree: 100 kB\nCached: 300 kB\nBuffers: 50 kB\nSReclaimable: 25 kB\nShmem: 75 kB\n");
    assert(fallback && fallback->availableKiB == 400);
    auto swap = snapshot("MemTotal: 1000 kB\nMemAvailable: 500 kB\nSwapTotal: 100 kB\nSwapFree: 50 kB\n", true);
    assert(swap && swap->totalKiB == 1100 && swap->availableKiB == 550);
    assert(!snapshot("MemFree: 100 kB\n"));
    assert(!snapshot("MemTotal: 0 kB\nMemAvailable: 100 kB\n"));
    assert(!snapshot("MemTotal: -10 kB\n"));
    assert(!snapshot("MemTotal: 18446744073709551616 kB\n"));
    assert(!snapshot("MemTotal: 10 MB\n"));
    auto clamped = snapshot("MemTotal: 100 kB\nMemAvailable: 1000 kB\n");
    assert(clamped && clamped->availableKiB == 100);
    std::cout << "memory_snapshot: container totals, MemAvailable/zero, fallback, swap, malformed input and clamping passed\n";
}
