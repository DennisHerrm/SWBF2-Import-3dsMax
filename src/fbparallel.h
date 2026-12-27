// ============================================================
//  fbparallel.h (1.49.0) - eine Schleife auf mehreren Kernen
// ============================================================
#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace fbparallel {

// Laeuft dieser Faden schon in einer Parallel-Schleife? Dann rechnet eine innere Schleife allein weiter -
// sonst wuerden aus acht Faeden vierundsechzig.
inline thread_local bool imFaden = false;

// fn(i) fuer i = 0..zahl-1 auf der Haelfte der Kerne, hoechstens acht. Jeder Platz schreibt nur in seine eigenen Felder.
// Wirft fn, hoeren alle Faeden auf und die erste Ausnahme kommt beim Aufrufer an (im Faden endete sonst das Programm).
inline void Parallel(size_t zahl, const std::function<void(size_t)>& fn) {
    if (imFaden) { for (size_t i = 0; i < zahl; ++i) fn(i); return; }
    const size_t kerne = std::min<size_t>(8, std::max<size_t>(1, std::thread::hardware_concurrency() / 2));
    const size_t faeden = std::min(kerne, zahl);
    std::atomic<size_t> naechster{ 0 };
    std::exception_ptr fehler;
    std::mutex m;
    auto arbeite = [&]() {
        imFaden = true;
        try {
            for (size_t i = naechster++; i < zahl; i = naechster++) fn(i);
        } catch (...) {
            naechster = zahl;
            const std::lock_guard<std::mutex> sperre(m);
            if (!fehler) fehler = std::current_exception();
        }
        imFaden = false;
    };
    std::vector<std::thread> weitere;
    try { for (size_t k = 1; k < faeden; ++k) weitere.emplace_back(arbeite); } catch (...) { }   // ohne weitere Faeden rechnet dieser allein
    arbeite();
    for (std::thread& t : weitere) t.join();
    if (fehler) std::rethrow_exception(fehler);
}

// Begrenzt, wie viel Speicher die Faeden zusammen gleichzeitig belegen. Ein einzelnes Stueck darf groesser sein, dann laeuft es allein.
class Speichergrenze {
public:
    explicit Speichergrenze(size_t grenze) : grenze_(grenze) {}
    void Nimm(size_t n) {
        std::unique_lock<std::mutex> sperre(m_);
        frei_.wait(sperre, [&] { return belegt_ == 0 || belegt_ + n <= grenze_; });
        belegt_ += n;
    }
    void Gib(size_t n) {
        { const std::lock_guard<std::mutex> sperre(m_); belegt_ -= n; }
        frei_.notify_all();
    }

private:
    std::mutex m_;
    std::condition_variable frei_;
    size_t grenze_, belegt_ = 0;
};

} // namespace fbparallel
