#pragma once
// Einfache Parallelisierung: verteilt n unabhaengige Jobs auf Threads.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

namespace hp {

inline unsigned resolveThreadCount(int requested) {
    if (requested > 0) return static_cast<unsigned>(requested);
    unsigned hc = std::thread::hardware_concurrency();
    return hc == 0 ? 4u : hc;
}

template <class F>
void parallelFor(size_t n, unsigned threads, F&& fn) {
    if (n == 0) return;
    const unsigned count = static_cast<unsigned>(std::min<size_t>(std::max(1u, threads), n));
    std::atomic<size_t> nextJob{0};
    auto worker = [&]() {
        for (;;) {
            const size_t i = nextJob.fetch_add(1, std::memory_order_relaxed);
            if (i >= n) break;
            fn(i);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(count > 0 ? count - 1 : 0);
    for (unsigned t = 1; t < count; ++t) pool.emplace_back(worker);
    worker();
    for (auto& th : pool) th.join();
}

} // namespace hp
