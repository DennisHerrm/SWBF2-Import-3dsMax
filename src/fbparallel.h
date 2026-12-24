// ============================================================
//  fbparallel.h (1.49.0) - eine Schleife auf mehreren Kernen
// ============================================================
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <thread>
#include <vector>

namespace fbparallel {

// fn(i) fuer i = 0..zahl-1 auf der Haelfte der Kerne, hoechstens acht. Jeder Platz schreibt nur in seine eigenen Felder.
inline void Parallel(size_t zahl, const std::function<void(size_t)>& fn) {
    const size_t kerne = std::min<size_t>(8, std::max<size_t>(1, std::thread::hardware_concurrency() / 2));
    const size_t faeden = std::min(kerne, zahl);
    std::atomic<size_t> naechster{ 0 };
    auto arbeite = [&]() { for (size_t i = naechster++; i < zahl; i = naechster++) fn(i); };
    std::vector<std::thread> weitere;
    try { for (size_t k = 1; k < faeden; ++k) weitere.emplace_back(arbeite); } catch (...) { }   // ohne weitere Faeden rechnet dieser allein
    arbeite();
    for (std::thread& t : weitere) t.join();
}

} // namespace fbparallel
