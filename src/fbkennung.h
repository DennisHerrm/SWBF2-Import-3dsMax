// ============================================================
//  fbkennung.h (1.49.0) - die Datei-GUIDs aller EBX
//
//  EBX verweisen aufeinander ueber die GUID im Kopf der Zieldatei. Welcher
//  NAME dahintersteckt, sagt nur die Zieldatei selbst - deshalb oeffnete die
//  Materialzuordnung bis 1.48.0 bei jedem Import alle EBX aller beteiligten
//  Bundles (Obi-Wan: 191 Bundles, 42 s, mehrere GB). Hier werden die GUIDs
//  einmal gelesen (155 117 EBX, 3 bis 5 s auf mehreren Kernen) und abgelegt
//  (2,5 MB, gebunden an den Spielstand und an die Namen im Index).
// ============================================================
#pragma once

#include "fbgame.h"
#include "fbindex.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace fbkennung {

using Guid = std::array<uint8_t, 16>;
struct GuidStreu { size_t operator()(const Guid& g) const { uint64_t v; std::memcpy(&v, g.data(), sizeof v); return static_cast<size_t>(v); } };

// "8-4-4-4-12", Gross/klein egal, die ersten drei Gruppen klein-endig. false = keine GUID.
bool AusText(const std::string& text, Guid& aus);

// Je EBX in der Reihenfolge von idx.ebx die GUID ihrer Datei; lauter Nullen = nicht lesbar.
// Aus der Ablage, sonst neu gelesen und abgelegt. pfadUtf8 leer = nichts ablegen.
std::vector<Guid> Hole(fbgame::Spiel& spiel, const fbindex::Index& idx, const std::string& pfadUtf8);

} // namespace fbkennung
