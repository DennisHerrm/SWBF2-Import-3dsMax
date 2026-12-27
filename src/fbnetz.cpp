// ============================================================
//  fbnetz.cpp - siehe fbnetz.h
// ============================================================
#include "fbnetz.h"

#include <cstring>

namespace fbanim {
namespace {

size_t Streu(uint64_t k) { k *= 0x9E3779B97F4A7C15ull; return static_cast<size_t>(k ^ (k >> 32)); }

template <class T>
void SchreibeFeld(std::vector<uint8_t>& b, const std::vector<T>& v) {
    const uint64_t n = v.size();
    const uint8_t* z = reinterpret_cast<const uint8_t*>(&n);
    b.insert(b.end(), z, z + 8);
    const uint8_t* d = reinterpret_cast<const uint8_t*>(v.data());
    if (n != 0) b.insert(b.end(), d, d + v.size() * sizeof(T));
}

template <class T>
bool LiesFeld(const std::vector<uint8_t>& b, size_t& p, std::vector<T>& v) {
    uint64_t n = 0;
    if (p > b.size() || b.size() - p < 8) return false;
    std::memcpy(&n, b.data() + p, 8);
    p += 8;
    if (n > (b.size() - p) / sizeof(T)) return false;
    v.resize(static_cast<size_t>(n));
    if (n != 0) std::memcpy(v.data(), b.data() + p, v.size() * sizeof(T));
    p += v.size() * sizeof(T);
    return true;
}

template <class T>
void SchreibeReihe(std::vector<uint8_t>& b, const Reihe<T>& r) { SchreibeFeld(b, r.ab); SchreibeFeld(b, r.werte); }

template <class T>
bool LiesReihe(const std::vector<uint8_t>& b, size_t& p, Reihe<T>& r, size_t plaetze) {
    if (!LiesFeld(b, p, r.ab) || !LiesFeld(b, p, r.werte)) return false;
    if (r.ab.size() != plaetze + 1 || r.ab.front() != 0 || r.ab.back() != r.werte.size()) return false;
    for (size_t i = 0; i < plaetze; ++i) if (r.ab[i] > r.ab[i + 1]) return false;
    return true;
}

} // namespace

bool KeyAusText(const std::string& text, uint64_t& aus) {
    if (text.size() != 16) return false;
    uint64_t v = 0;
    for (char c : text) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint64_t>(c - 'a' + 10);
        else return false;
    }
    aus = v;
    return true;
}

std::string KeyAlsText(uint64_t key) {
    static const char* const z = "0123456789abcdef";
    std::string s(16, '0');
    for (size_t i = 16; i-- > 0; key >>= 4) s[i] = z[key & 15];
    return s;
}

uint32_t Netz::Nummer(uint64_t k) const {
    if (tafel_.empty()) return kOhne;
    const size_t maske = tafel_.size() - 1;
    for (size_t i = Streu(k) & maske; tafel_[i] != 0; i = (i + 1) & maske)
        if (key[tafel_[i] - 1] == k) return tafel_[i] - 1;
    return kOhne;
}

uint32_t Netz::Nummer(const std::string& text) const {
    uint64_t k = 0;
    return KeyAusText(text, k) ? Nummer(k) : kOhne;
}

uint32_t Netz::KlasseNr(const char* gesucht) const {
    for (size_t i = 0; i < klassen.size(); ++i) if (klassen[i] == gesucht) return static_cast<uint32_t>(i);
    return kOhne;
}

void Netz::BaueSuche() {
    size_t n = 64;
    while (n < key.size() * 2) n *= 2;
    tafel_.assign(n, 0);
    for (size_t k = 0; k < key.size(); ++k) {
        size_t i = Streu(key[k]) & (n - 1);
        while (tafel_[i] != 0) i = (i + 1) & (n - 1);
        tafel_[i] = static_cast<uint32_t>(k + 1);
    }
}

void Netz::Schreibe(std::vector<uint8_t>& b) const {
    SchreibeFeld(b, key);
    SchreibeFeld(b, klasse);
    SchreibeFeld(b, name);
    SchreibeFeld(b, zahl);
    SchreibeFeld(b, fremd);
    std::vector<char> t(texte.begin(), texte.end()), k;
    for (const std::string& s : klassen) { k.insert(k.end(), s.begin(), s.end()); k.push_back('\0'); }
    SchreibeFeld(b, t);
    SchreibeFeld(b, k);
    SchreibeReihe(b, kanten);
    SchreibeReihe(b, dofs);
    SchreibeReihe(b, slots);
    SchreibeFeld(b, rigKey);
    SchreibeReihe(b, rigDofs);
    SchreibeReihe(b, rigStarts);
    SchreibeReihe(b, rigSets);
}

bool Netz::Lies(const std::vector<uint8_t>& b, size_t& p) {
    std::vector<char> t, k;
    if (!LiesFeld(b, p, key) || !LiesFeld(b, p, klasse) || !LiesFeld(b, p, name) || !LiesFeld(b, p, zahl) || !LiesFeld(b, p, fremd) ||
        !LiesFeld(b, p, t) || !LiesFeld(b, p, k)) return false;
    const size_t n = key.size();
    if (n >= kNummer || klasse.size() != n || name.size() != n || zahl.size() != n) return false;
    if (!LiesReihe(b, p, kanten, n) || !LiesReihe(b, p, dofs, n) || !LiesReihe(b, p, slots, n)) return false;
    if (!LiesFeld(b, p, rigKey)) return false;
    if (!LiesReihe(b, p, rigDofs, rigKey.size()) || !LiesReihe(b, p, rigStarts, rigKey.size()) || !LiesReihe(b, p, rigSets, rigKey.size())) return false;
    texte.assign(t.begin(), t.end());
    klassen.clear();
    for (size_t a = 0; a < k.size();) {
        size_t e = a;
        while (e < k.size() && k[e] != '\0') ++e;
        klassen.emplace_back(k.data() + a, e - a);
        a = e + 1;
    }
    // Eine beschaedigte Datei darf nirgends daneben greifen.
    if (!texte.empty() && texte.back() != '\0') return false;
    for (uint16_t x : klasse) if (x >= klassen.size()) return false;
    for (uint32_t x : name) if (x != kOhne && x >= texte.size()) return false;
    for (uint32_t x : slots.werte) if (x >= texte.size()) return false;
    for (uint32_t x : kanten.werte) {
        const uint32_t art = x >> 28, z = x & kNummer;
        if (z >= n + fremd.size() || (z >= n && art != kAuswahl && art != kAnim)) return false;
    }
    BaueSuche();
    return true;
}

} // namespace fbanim
