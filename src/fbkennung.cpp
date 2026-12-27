// ============================================================
//  fbkennung.cpp - siehe fbkennung.h
// ============================================================
#include "fbkennung.h"
#include "fbdatei.h"
#include "fbebx.h"
#include "fbparallel.h"

#include <algorithm>

namespace fbkennung {
namespace {

constexpr char kMagic[8] = { 'F', 'B', 'G', 'U', 'I', 'D', '0', '1' };
constexpr size_t kKopf = 8 + 8 + 8 + 8;                 // Kennung, Spielstand, Namenssumme, Anzahl

void Pack(std::vector<uint8_t>& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }

// Die Liste haengt an der Reihenfolge der Namen: aendert sich der Index, gilt sie nicht mehr.
uint64_t Namenssumme(const fbindex::Index& idx) {
    uint64_t h = 14695981039346656037ull;
    for (const auto& kv : idx.ebx) {
        for (const char c : kv.first) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211ull;
        h = (h ^ 0xFFu) * 1099511628211ull;
    }
    return h;
}

} // namespace

bool AusText(const std::string& text, Guid& aus) {
    if (text.size() != 36 || text[8] != '-' || text[13] != '-' || text[18] != '-' || text[23] != '-') return false;
    static const int ziel[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
    size_t p = 0;
    for (int i = 0; i < 16; ++i) {
        if (text[p] == '-') ++p;
        int v = 0;
        for (int k = 0; k < 2; ++k, ++p) {
            const char c = text[p];
            if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
            else if (c >= 'a' && c <= 'f') v = v * 16 + (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
            else return false;
        }
        aus[static_cast<size_t>(ziel[i])] = static_cast<uint8_t>(v);
    }
    return true;
}

std::vector<Guid> Hole(fbgame::Spiel& spiel, const fbindex::Index& idx, const std::string& pfadUtf8) {
    const size_t zahl = idx.ebx.size();
    std::vector<uint8_t> kopf(kMagic, kMagic + 8);
    Pack(kopf, static_cast<uint64_t>(spiel.Kopfnummer()));
    Pack(kopf, Namenssumme(idx));
    Pack(kopf, zahl);
    std::vector<Guid> aus(zahl, Guid{});
    std::string f;
    std::vector<uint8_t> d;
    if (!pfadUtf8.empty() && fbdatei::Existiert(pfadUtf8) && fbdatei::LiesAlles(pfadUtf8, d, f) && d.size() == kKopf + zahl * 16 &&
        std::equal(kopf.begin(), kopf.end(), d.begin())) {
        if (zahl != 0) std::memcpy(aus.data(), d.data() + kKopf, zahl * 16);
        return aus;
    }
    std::vector<const fbindex::Eintrag*> liste;
    liste.reserve(zahl);
    for (const auto& kv : idx.ebx) liste.push_back(&kv.second);
    const size_t kStueck = 64;
    fbparallel::Parallel((zahl + kStueck - 1) / kStueck, [&](size_t s) {
        std::vector<uint8_t> roh;
        std::string f2;
        for (size_t i = s * kStueck; i < std::min(zahl, (s + 1) * kStueck); ++i) {
            if (!spiel.HoleNachSha1(liste[i]->sha1, roh, f2) || !fbebx::KopfGuid(roh, aus[i].data())) aus[i] = Guid{};
        }
    });
    if (!pfadUtf8.empty()) {
        d = std::move(kopf);
        d.resize(kKopf + zahl * 16);
        if (zahl != 0) std::memcpy(d.data() + kKopf, aus.data(), zahl * 16);
        fbdatei::SchreibeAlles(pfadUtf8, d, f);                                  // misslingt es, wird naechstes Mal neu gelesen
    }
    return aus;
}

} // namespace fbkennung
