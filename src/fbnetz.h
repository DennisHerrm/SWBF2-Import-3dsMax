// ============================================================
//  fbnetz.h (1.49.0) - das ANT-Netz des Spiels, klein und am Stueck.
//
//  Welche Clips das Spiel einer Figur zuordnet, steht in 139 219 Assets, die
//  aufeinander verweisen, verteilt auf 646 Baenke (4,1 GB entpackt). Bis 1.48.0
//  wurde fuer jeden Schritt die passende Bank gelesen - die erste Figur nach
//  jedem Start von Max kostete 30 Sekunden, das erste Fahrzeug 55.
//
//  Quelle::Baue liest ohnehin einmal alle Baenke. Dabei wird hier genau das
//  mitgeschrieben, was die Zuordnung und die Knochennamen brauchen: Klasse,
//  Name, Verweise, DofIds und Slotnamen. Danach wird keine Bank mehr geoeffnet.
//  Das Netz liegt mit in der Clipdatei (clips.fbclips).
// ============================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fbanim {

// 16 Hexzeichen <-> Zahl. Die Reihenfolge der Zahlen ist die der Texte.
bool KeyAusText(const std::string& text, uint64_t& aus);
std::string KeyAlsText(uint64_t key);

// Je Platz eine Liste, alle hintereinander in einem Feld.
template <class T>
struct Reihe {
    std::vector<uint32_t> ab{ 0 };
    std::vector<T> werte;
    void Zu() { ab.push_back(static_cast<uint32_t>(werte.size())); }          // Liste des naechsten Platzes abschliessen
    size_t Plaetze() const { return ab.size() - 1; }
    const T* Von(size_t i) const { return werte.data() + ab[i]; }
    const T* Bis(size_t i) const { return werte.data() + ab[i + 1]; }
    size_t Laenge(size_t i) const { return ab[i + 1] - ab[i]; }
};

struct Netz {
    // Eine Kante ist Art << 28 | Nummer des Ziels.
    enum Art : uint32_t {
        kVerweis = 0,      // Key irgendwo in den Feldern, in Feldreihenfolge
        kDirekt = 1,       // dasselbe, aber als eigenes Feld eines IndexChoosers (dort steht die abgefragte Groesse)
        kWahr = 2,         // ConditionsRequiredTrue / TrueSignals
        kFalsch = 3,       // ConditionsRequiredFalse / FalseSignals
        kAuswahl = 4,      // ChoiceAssetList, Platz fuer Platz
        kAnim = 5,         // ClipControllerAsset.Anim
        kQuelle = 6,       // EnumBoolAsset.Source (nur zusammen mit Value, siehe zahl)
        kKind = 7          // LayoutAssets, dann Children
    };
    static constexpr uint32_t kNummer = 0x0FFFFFFFu;
    static constexpr uint32_t kOhne = 0xFFFFFFFFu;

    // je Asset, aufsteigend nach Key
    std::vector<uint64_t> key;
    std::vector<uint16_t> klasse;              // Platz in klassen
    std::vector<uint32_t> name;                // Versatz in texte, kOhne = kein __name
    std::vector<int32_t> zahl;                 // EnumBoolAsset.Value
    Reihe<uint32_t> kanten;
    Reihe<int64_t> dofs;                       // DofIds (ausser bei Rigs, die stehen unten)
    Reihe<uint32_t> slots;                     // LayoutAsset: Slotnamen (Versatz in texte)

    std::vector<uint64_t> fremd;               // Ziele von kAuswahl/kAnim, die in keiner Bank stehen: Nummer key.size() + i
    std::vector<std::string> klassen;
    std::string texte;                         // nullterminiert hintereinander

    // je Rig, in der Reihenfolge der Baenke
    std::vector<uint64_t> rigKey;
    Reihe<int64_t> rigDofs, rigStarts;         // DofIds, DofSetIdIndices
    Reihe<uint64_t> rigSets;                   // RigDofSets

    size_t Zahl() const { return key.size(); }
    // Nummer eines Assets, kOhne = nicht da.
    uint32_t Nummer(uint64_t k) const;
    uint32_t Nummer(const std::string& text) const;
    uint64_t KeyVon(uint32_t nummer) const { return nummer < key.size() ? key[nummer] : fremd[nummer - key.size()]; }
    const std::string& Klasse(uint32_t nummer) const { return klassen[klasse[nummer]]; }
    const char* Text(uint32_t versatz) const { return texte.c_str() + versatz; }
    uint32_t KlasseNr(const char* name) const;                               // kOhne = kommt nicht vor

    void BaueSuche();                          // nach dem Fuellen oder Laden
    void Schreibe(std::vector<uint8_t>& b) const;
    bool Lies(const std::vector<uint8_t>& b, size_t& p);                      // prueft alle Laengen und Nummern

private:
    std::vector<uint32_t> tafel_;              // Streutabelle: Nummer + 1, 0 = frei
};

} // namespace fbanim
