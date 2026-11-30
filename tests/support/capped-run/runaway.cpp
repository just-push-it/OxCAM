// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A program with a runaway allocation and no memory cap of its own: foundation.capped_run runs it
// through oxcam-capped-run with a 1 GB cap, which has to stop it.

#include <cstddef>
#include <cstdio>
#include <new>
#include <vector>

int main() {
    constexpr std::size_t size = std::size_t{3} * 1024 * 1024 * 1024;
    try {
        const std::vector<char> runaway(size, 'x');
        // Keep the compiler from deleting an allocation whose bytes are never read.
#if defined(__GNUC__) || defined(__clang__)
        asm volatile("" : : "r"(runaway.data()), "r"(runaway.size()) : "memory");
#else
        const volatile char touched = runaway[size / 2];
        static_cast<void>(touched);
#endif
    } catch (const std::bad_alloc&) {
        std::fprintf(stderr, "runaway allocation refused\n");
        return 1;
    }
    std::fprintf(stderr, "the memory cap did not stop the allocation\n");
    return 2;
}
