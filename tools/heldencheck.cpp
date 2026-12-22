// ============================================================
//  heldencheck.cpp (1.48.0) - "stimmt jede Heldenanimation, und passen die
//  Clips so zusammen, dass sie sauber ineinander uebergehen?"
//
//  castool --heldencheck <spiel> [held ...] [--cache f] [--clipcache f] [--log f] [--alle] [--ganz] [--detail wort]
//
//  Je Held dieselbe Clipauswahl wie das Animationsfenster (Name im Clip
//  ODER Zuordnung des Spiels, ohne Ich-Ansicht) und dieselbe Skelettwahl wie
//  der Import (fbauswahl::SkelettFuer). Jeder Clip wird entpackt und Key fuer
//  Key per Vorwaertskinematik auf das Skelett gelegt - genau wie im Import
//  (additiv: Drehung = Ruhe * Delta, Verschiebung = Ruhe + Delta).
//
//  Gemessen je Clip:
//   * fremde Kanaele: Knochennamen, die das Skelett nicht hat
//   * Streckung: |t| der Clipknochen gegen die Ruhelage (falsches Rig)
//   * Boden: Hoehe des tiefsten Fusspunkts (Zehe/Knoechel) ueber alle Keys
//   * Sprung am Anfang/Ende: erster und letzter Bildschritt gegen den Median
//   * Loop-Naht: erste gegen letzte Pose bei Schleifen (Idle, Loop, Run ...)
//   * additiv: Betrag der Deltas (ein additiver Clip mit Absolutwerten
//     verdreht alles)
//  Je Held die Ketten Enter->Loop->Exit, Start->Loop->End, StrikeN ->
//  StrikeN_BackToIdle und StrikeN -> StrikeN+1: Abstand letzte Pose von A
//  zur ersten Pose von B. Dazu Anfang/Ende jedes Aktionsclips gegen die
//  Ruhepose des Helden (sein Stand-Idle).
//
//  Abstand zweier Posen = groesster Winkel ueber die Koerperknochen (Huefte,
//  Wirbelsaeule, Hals, Kopf, Arme, Beine) in Grad, dazu die Huefte relativ
//  zur Trajektorie in cm.
// ============================================================
#include "fbanim.h"
#include "fbauswahl.h"
#include "fbebx.h"
#include "fbgame.h"
#include "fbindex.h"
#include "fbzuordnung.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

using M3 = std::array<double, 9>;          // Zeile*3+Spalte, Spaltenvektoren
using V3 = std::array<double, 3>;

std::string Klein(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

M3 Mal(const M3& a, const M3& b) {
    M3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    return r;
}
V3 Mal(const M3& a, const V3& v) {
    return { a[0] * v[0] + a[1] * v[1] + a[2] * v[2], a[3] * v[0] + a[4] * v[1] + a[5] * v[2], a[6] * v[0] + a[7] * v[1] + a[8] * v[2] };
}
M3 Trans(const M3& a) { return { a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8] }; }
M3 AusQuat(const float* q) {
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    const double a = n > 1e-9 ? x / n : 0, b = n > 1e-9 ? y / n : 0, c = n > 1e-9 ? z / n : 0, d = n > 1e-9 ? w / n : 1;
    return { 1 - 2 * (b * b + c * c), 2 * (a * b - c * d), 2 * (a * c + b * d),
             2 * (a * b + c * d), 1 - 2 * (a * a + c * c), 2 * (b * c - a * d),
             2 * (a * c - b * d), 2 * (b * c + a * d), 1 - 2 * (a * a + b * b) };
}
// Winkel der Drehung zwischen a und b in Grad
double Winkel(const M3& a, const M3& b) {
    double tr = 0;
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < 3; ++i) tr += a[k * 3 + i] * b[k * 3 + i];
    const double c = std::max(-1.0, std::min(1.0, (tr - 1.0) / 2.0));
    return std::acos(c) * 57.29577951308232;
}
double Laenge(const V3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

struct Skel {
    std::string name;
    std::vector<std::string> namen, klein;
    std::vector<int> eltern;
    std::vector<M3> ruheR;
    std::vector<V3> ruheT;
    std::map<std::string, int> nach;           // klein -> Index
    std::vector<int> koerper, fuesse;
    int traj = -1, huefte = -1;
    double ruheFuss = 0.0;                     // Hoehe des tiefsten Fusspunkts in der Ruhelage
    std::vector<char> schiebt;                 // 1.48.0: ueber Verschiebung animiert (Gesicht, Muskelbeulen, Teleskoparme)
    double fkFehler = 0.0;                     // Ruhe-FK gegen ModelPose (Selbsttest)
};

bool LadeSkel(fbgame::Spiel& spiel, const fbindex::Index& idx, const std::string& pfad, Skel& s) {
    auto it = idx.ebx.find(pfad);
    if (it == idx.ebx.end()) {
        const std::string k = Klein(pfad);
        for (auto j = idx.ebx.begin(); j != idx.ebx.end(); ++j) if (Klein(j->first) == k) { it = j; break; }
    }
    if (it == idx.ebx.end()) return false;
    std::vector<uint8_t> roh;
    std::string f;
    fbebx::Datei e;
    if (!spiel.HoleNachSha1(it->second.sha1, roh, f) || !e.Lies(roh, f)) return false;
    const fbebx::Skelett sk = fbebx::LiesSkelett(e);
    if (sk.namen.empty() || sk.lokal.size() != sk.namen.size()) return false;
    s.name = it->first;
    for (size_t i = 0; i < sk.namen.size(); ++i) {
        s.namen.push_back(sk.namen[i]);
        s.klein.push_back(Klein(sk.namen[i]));
        s.eltern.push_back(i < sk.hierarchie.size() ? sk.hierarchie[i] : -1);
        const fbebx::Lage& L = sk.lokal[i];
        s.ruheR.push_back({ L.right[0], L.up[0], L.forward[0], L.right[1], L.up[1], L.forward[1], L.right[2], L.up[2], L.forward[2] });
        s.ruheT.push_back({ L.trans[0], L.trans[1], L.trans[2] });
        s.nach[s.klein.back()] = static_cast<int>(i);
    }
    static const char* const koerper[] = { "hips", "spine", "spine1", "spine2", "spine3", "neck", "neck1", "head",
                                            "leftshoulder", "leftarm", "leftforearm", "lefthand", "rightshoulder", "rightarm",
                                            "rightforearm", "righthand", "leftupleg", "leftleg", "leftfoot", "lefttoebase",
                                            "rightupleg", "rightleg", "rightfoot", "righttoebase" };
    for (const char* k : koerper) { const auto f2 = s.nach.find(k); if (f2 != s.nach.end()) s.koerper.push_back(f2->second); }
    for (const char* k : { "lefttoebase", "righttoebase", "leftfoot", "rightfoot", "lefttoe", "righttoe" }) {
        const auto f2 = s.nach.find(k);
        if (f2 != s.nach.end()) s.fuesse.push_back(f2->second);
    }
    for (const char* k : { "trajectory", "reference" }) { const auto f2 = s.nach.find(k); if (f2 != s.nach.end()) { s.traj = f2->second; break; } }
    { const auto f2 = s.nach.find("hips"); if (f2 != s.nach.end()) s.huefte = f2->second; }
    // Selbsttest: Ruhe-FK gegen ModelPose
    std::vector<M3> wr(s.namen.size());
    std::vector<V3> wt(s.namen.size());
    for (size_t i = 0; i < s.namen.size(); ++i) {
        const int p = s.eltern[i];
        if (p >= 0 && static_cast<size_t>(p) < i) { wr[i] = Mal(wr[p], s.ruheR[i]); const V3 t = Mal(wr[p], s.ruheT[i]); wt[i] = { t[0] + wt[p][0], t[1] + wt[p][1], t[2] + wt[p][2] }; }
        else { wr[i] = s.ruheR[i]; wt[i] = s.ruheT[i]; }
        if (i < sk.modell.size()) {
            const fbebx::Lage& m = sk.modell[i];
            s.fkFehler = std::max(s.fkFehler, Laenge({ wt[i][0] - m.trans[0], wt[i][1] - m.trans[1], wt[i][2] - m.trans[2] }));
        }
    }
    // Knochen, die gewollt ueber ihre Verschiebung animiert werden: Gesicht,
    // Muskelbeulen, Hydraulik - und Geschwister eines Hydraulik-Knochens
    // (Grievous: *BackHand gleitet mit *BackForeArmHydraulicRoot am Unterarm).
    s.schiebt.assign(s.namen.size(), 0);
    for (size_t i = 0; i < s.namen.size(); ++i) {
        const std::string& k = s.klein[i];
        if (k.find("facial") != std::string::npos || k.find("bulge") != std::string::npos || k.find("hydraulic") != std::string::npos) {
            s.schiebt[i] = 1;
            if (k.find("hydraulic") != std::string::npos)
                for (size_t j = 0; j < s.namen.size(); ++j) if (s.eltern[j] == s.eltern[i]) s.schiebt[j] = 1;
        }
    }
    s.ruheFuss = 1e9;
    for (int fz : s.fuesse) s.ruheFuss = std::min(s.ruheFuss, wt[fz][1]);
    if (s.fuesse.empty()) s.ruheFuss = 0.0;
    if (s.koerper.size() < 4) {
        // Kein Menschenskelett: alle Knochen ausser Hilfsknochen gelten als Koerper.
        s.koerper.clear();
        for (size_t i = 0; i < s.klein.size(); ++i) {
            const std::string& k = s.klein[i];
            bool raus = false;
            for (const char* w : { "trajectory", "reference", "ik_", "aux", "effector", "wep", "prop", "twist", "roll", "face", "camera" })
                if (k.find(w) != std::string::npos) raus = true;
            if (!raus) s.koerper.push_back(static_cast<int>(i));
        }
    }
    return true;
}

// Eine Pose: lokale Drehung/Verschiebung je Knochen
struct Pose { std::vector<M3> r; std::vector<V3> t; };

struct Weltpose { std::vector<M3> r; std::vector<V3> t; };
Weltpose Welt(const Skel& s, const Pose& p) {
    Weltpose w;
    w.r.resize(s.namen.size());
    w.t.resize(s.namen.size());
    for (size_t i = 0; i < s.namen.size(); ++i) {
        const int e = s.eltern[i];
        if (e >= 0 && static_cast<size_t>(e) < i) {
            w.r[i] = Mal(w.r[e], p.r[i]);
            const V3 t = Mal(w.r[e], p.t[i]);
            w.t[i] = { t[0] + w.t[e][0], t[1] + w.t[e][1], t[2] + w.t[e][2] };
        } else { w.r[i] = p.r[i]; w.t[i] = p.t[i]; }
    }
    return w;
}

// Huefte relativ zur Trajektorie (cm-Vergleiche unabhaengig von der Wurzelbewegung)
V3 HuefteRel(const Skel& s, const Weltpose& w) {
    if (s.huefte < 0) return { 0, 0, 0 };
    V3 d = w.t[s.huefte];
    if (s.traj >= 0) {
        d = { d[0] - w.t[s.traj][0], d[1] - w.t[s.traj][1], d[2] - w.t[s.traj][2] };
        d = Mal(Trans(w.r[s.traj]), d);
    }
    return d;
}

struct Abstand { double grad = 0; std::string knochen; double huefteCm = 0; };
Abstand PosenAbstand(const Skel& s, const Pose& a, const Weltpose& wa, const Pose& b, const Weltpose& wb) {
    Abstand d;
    for (int k : s.koerper) {
        if (k == s.huefte) continue;                  // die Huefte zaehlt ueber ihre Lage (Drehung siehe unten)
        const double g = Winkel(a.r[k], b.r[k]);
        if (g > d.grad) { d.grad = g; d.knochen = s.namen[k]; }
    }
    if (s.huefte >= 0) {
        // Drehung der Huefte relativ zur Trajektorie
        M3 ra = wa.r[s.huefte], rb = wb.r[s.huefte];
        if (s.traj >= 0) { ra = Mal(Trans(wa.r[s.traj]), ra); rb = Mal(Trans(wb.r[s.traj]), rb); }
        const double g = Winkel(ra, rb);
        if (g > d.grad) { d.grad = g; d.knochen = s.namen[s.huefte]; }
        const V3 ha = HuefteRel(s, wa), hb = HuefteRel(s, wb);
        d.huefteCm = 100.0 * Laenge({ ha[0] - hb[0], ha[1] - hb[1], ha[2] - hb[2] });
    }
    return d;
}

// Kompakte Koerperpose je Key (fuer Ketten: lokale Koerperdrehungen + Huefte relativ zur Trajektorie)
struct KPose { std::vector<M3> r; M3 hr{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }; V3 hp{}; };
KPose Kompakt(const Skel& s, const Pose& p, const Weltpose& w) {
    KPose k;
    k.r.reserve(s.koerper.size());
    for (int b : s.koerper) k.r.push_back(p.r[b]);
    if (s.huefte >= 0) {
        k.hr = w.r[s.huefte];
        if (s.traj >= 0) k.hr = Mal(Trans(w.r[s.traj]), k.hr);
        k.hp = HuefteRel(s, w);
    }
    return k;
}
Abstand KAbstand(const Skel& s, const KPose& a, const KPose& b) {
    Abstand d;
    for (size_t i = 0; i < s.koerper.size() && i < a.r.size() && i < b.r.size(); ++i) {
        if (s.koerper[i] == s.huefte) continue;
        const double g = Winkel(a.r[i], b.r[i]);
        if (g > d.grad) { d.grad = g; d.knochen = s.namen[s.koerper[i]]; }
    }
    if (s.huefte >= 0) {
        const double g = Winkel(a.hr, b.hr);
        if (g > d.grad) { d.grad = g; d.knochen = s.namen[s.huefte]; }
        d.huefteCm = 100.0 * Laenge({ a.hp[0] - b.hp[0], a.hp[1] - b.hp[1], a.hp[2] - b.hp[2] });
    }
    return d;
}
// Gewicht fuer "passt": 30 Grad oder 15 cm Huefte = 1
double Guete(const Abstand& d) { return std::max(d.grad / 30.0, d.huefteCm / 15.0); }

// Clip -> Posen je Key auf dem Skelett (wie LokalBei im Import)
struct Befund {
    std::vector<std::string> fremdNamen;       // Knochen, die das Skelett nicht hat
    size_t keys = 0;
    size_t fremd = 0, spuren = 0;
    double streck = 0; std::string streckKnochen;
    double deltaMedian = 0;                    // additiv: Median |Delta| in Grad
    double ruheMedian = 0;                     // absolut: Median Abstand zur Ruhelage
    double bodenMin = 0, bodenMax = 0;         // tiefster Fusspunkt relativ zur Ruhelage (cm)
    double schrittMedian = 0, schrittAnfang = 0, schrittEnde = 0;
    std::string anfangKnochen, endeKnochen;
    Abstand naht;                              // erste gegen letzte Pose
    double gierAnfang = 0;                     // Blickrichtung der Huefte zu Beginn (Grad, um Y)
};

bool Posen(const Skel& s, const fbanim::Clip& c, std::vector<Pose>& aus, Befund& b) {
    struct Sp { const fbanim::Kanal* q = nullptr; const fbanim::Kanal* t = nullptr; };
    std::vector<Sp> sp(s.namen.size());
    for (const fbanim::Kanal& k : c.kanaele) {
        const std::string n = Klein(k.name);
        if (n.size() < 3) continue;
        const std::string end = n.substr(n.size() - 2);
        if (end != ".q" && end != ".t") continue;
        const auto f = s.nach.find(n.substr(0, n.size() - 2));
        if (f == s.nach.end()) { ++b.fremd; b.fremdNamen.push_back(k.name.substr(0, k.name.size() - 2)); continue; }
        ++b.spuren;
        if (end == ".q" && k.art == 'q' && k.komponenten == 4) sp[f->second].q = &k;
        if (end == ".t" && k.art == 't' && k.komponenten == 3) sp[f->second].t = &k;
    }
    const size_t keys = std::max<size_t>(1, c.zeiten.size());
    b.keys = c.zeiten.size();
    aus.assign(keys, Pose());
    std::vector<double> streck, delta, ruhe;
    for (size_t key = 0; key < keys; ++key) {
        Pose& p = aus[key];
        p.r = s.ruheR;
        p.t = s.ruheT;
        for (size_t i = 0; i < s.namen.size(); ++i) {
            if (const fbanim::Kanal* q = sp[i].q) {
                const size_t o = q->konstant ? 0 : 4 * key;
                if (o + 4 <= q->werte.size()) {
                    const M3 r = AusQuat(&q->werte[o]);
                    p.r[i] = c.additiv ? Mal(s.ruheR[i], r) : r;
                    if (key == 0) {
                        if (c.additiv) delta.push_back(Winkel(r, { 1, 0, 0, 0, 1, 0, 0, 0, 1 }));
                        else ruhe.push_back(Winkel(r, s.ruheR[i]));
                    }
                }
            }
            if (const fbanim::Kanal* t = sp[i].t) {
                const size_t o = t->konstant ? 0 : 3 * key;
                if (o + 3 <= t->werte.size()) {
                    const V3 v = { t->werte[o], t->werte[o + 1], t->werte[o + 2] };
                    p.t[i] = c.additiv ? V3{ s.ruheT[i][0] + v[0], s.ruheT[i][1] + v[1], s.ruheT[i][2] + v[2] } : v;
                    // Streckung: nur echte Knochen (keine Wurzel, Huefte, IK-/Hilfsknochen, Waffen)
                    const std::string& k = s.klein[i];
                    const double rl = Laenge(s.ruheT[i]);
                    bool zaehlt = rl > 0.02 && static_cast<int>(i) != s.huefte && static_cast<int>(i) != s.traj && !s.schiebt[i];
                    for (const char* w : { "trajectory", "reference", "ik_", "aux", "effector", "wep", "prop", "camera", "root", "attach", "hand_", "connect" })
                        if (k.find(w) != std::string::npos) zaehlt = false;
                    if (k.size() > 3 && k.compare(k.size() - 3, 3, "end") == 0) zaehlt = false;     // Endknochen (Head_End ...)
                    if (zaehlt) {
                        const double v2 = std::fabs(Laenge(p.t[i]) / rl - 1.0);
                        if (v2 > b.streck) { b.streck = v2; b.streckKnochen = s.namen[i]; }
                    }
                }
            }
        }
    }
    auto median = [](std::vector<double> v) { if (v.empty()) return 0.0; std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
    b.deltaMedian = median(delta);
    b.ruheMedian = median(ruhe);
    return true;
}

// Zeichen fuer Schleifen/Ketten
std::vector<std::string> Teile(const std::string& n) {
    std::vector<std::string> v;
    size_t a = 0;
    for (size_t i = 0; i <= n.size(); ++i) if (i == n.size() || n[i] == '_') { v.push_back(n.substr(a, i - a)); a = i + 1; }
    return v;
}
std::string Verbinde(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? "_" : "") + v[i];
    return s;
}
bool HatTeil(const std::string& n, const char* t) { for (const std::string& x : Teile(n)) if (x == t) return true; return false; }

bool IstSchleife(const std::string& k) {
    for (const char* w : { "enter", "exit", "start", "_end", "stop", "_to_", "transition", "turn", "intro", "outro", "backtoidle", "strike",
                           "attackloop", "1p", "_in_", "_out_", "eor_", "victory", "ui_", "cin_", "battle_hero_intro",
                           // 1.48.0: einmalige Clips mit Lauf-Woertern im Namen (Treffer im Sprint, Sprung aus dem Lauf, Anhalten)
                           "hitreact", "jump", "tostand", "toidle", "tosprint", "torun", "towalk", "catch", "throw", "stagger", "death", "land" })
        if (k.find(w) != std::string::npos) return false;
    for (const char* w : { "loop", "idle", "_run", "_walk", "sprint", "_jog", "cycle", "strafe" })
        if (k.find(w) != std::string::npos) return true;
    return false;
}

// Namen wie im Animationsfenster (swbf2import_animfenster.cpp, PasstZuFigur)
bool AmWortanfang(const std::string& text, const std::string& wort) {
    for (size_t p = text.find(wort); p != std::string::npos; p = text.find(wort, p + 1)) {
        const char v = p == 0 ? ' ' : text[p - 1];
        if (!((v >= 'a' && v <= 'z') || (v >= '0' && v <= '9'))) return true;
    }
    return false;
}
bool NameTrifft(const std::string& suchtext, const std::string& schluessel) {
    if (schluessel.size() >= 5 ? suchtext.find(schluessel) != std::string::npos : AmWortanfang(suchtext, schluessel)) return true;
    static const char* const titel[] = { "darth", "count", "general", "captain", "emperor", "princess", "commander", "admiral", "lord" };
    for (const char* t : titel) {
        const size_t n = std::strlen(t);
        if (schluessel.size() >= n + 4 && schluessel.compare(0, n, t) == 0 && AmWortanfang(suchtext, schluessel.substr(n))) return true;
    }
    return false;
}
bool IchClip(const std::string& klein) {
    for (const std::string& t : Teile(klein)) if (t == "1p") return true;
    return false;
}

double Gier(const Skel& s, const Weltpose& w) {
    if (s.huefte < 0) return 0.0;
    // Vorwaertsachse der Huefte (Spalte 2 = forward) in der Waagerechten
    const M3& r = w.r[s.huefte];
    return std::atan2(r[2], r[8]) * 57.29577951308232;
}

} // namespace

int HeldenCheck(int argc, char** argv) {
    const auto t0 = std::chrono::steady_clock::now();
    const std::string spielordner = argv[2];
    std::string cache, clipCache, logPfad = "heldencheck.log";
    bool alle = false;
    bool ganz = false;                         // 1.48.0: --ganz = ohne Spielbereich (TrimOffset/TrimmedDuration)
    std::string detail;
    std::vector<std::string> helden;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--alle") == 0) { alle = true; continue; }
        if (std::strcmp(argv[i], "--ganz") == 0) { ganz = true; continue; }
        if (i + 1 < argc && std::strcmp(argv[i], "--cache") == 0) { cache = argv[++i]; continue; }
        if (i + 1 < argc && std::strcmp(argv[i], "--clipcache") == 0) { clipCache = argv[++i]; continue; }
        if (i + 1 < argc && std::strcmp(argv[i], "--log") == 0) { logPfad = argv[++i]; continue; }
        if (i + 1 < argc && std::strcmp(argv[i], "--detail") == 0) { detail = Klein(argv[++i]); continue; }
        helden.push_back(Klein(argv[i]));
    }
    if (helden.empty())
        helden = { "anakin", "bobafett", "bossk", "captainphasma", "chewbacca", "countdooku", "darthmaul", "darthvader", "finn",
                   "generalgrievous", "hansolo", "iden", "kyloren", "lando", "leia", "luke", "obiwan", "palpatine", "rey", "yoda" };
    FILE* log = std::fopen(logPfad.c_str(), "wb");
    auto Z = [&](const char* fmt, ...) {
        char b[2048];
        va_list a;
        va_start(a, fmt);
        std::vsnprintf(b, sizeof b, fmt, a);
        va_end(a);
        std::fputs(b, stdout);
        std::fputs("\n", stdout);
        if (log) { std::fputs(b, log); std::fputs("\n", log); std::fflush(log); }
    };
    fbgame::Spiel spiel;
    std::string fehler, grund;
    if (!spiel.Oeffne(spielordner, fehler)) { std::fprintf(stderr, "%s\n", fehler.c_str()); return 1; }
    fbindex::Index idx;
    if (cache.empty() || !fbindex::LadeIndex(idx, cache, spiel.Kopfnummer(), grund))
        if (!fbindex::BaueIndex(spiel, idx, fehler)) { std::fprintf(stderr, "%s\n", fehler.c_str()); return 1; }
    fbanim::Quelle q;
    if (clipCache.empty() || !q.Lade(spiel, clipCache, spiel.Kopfnummer(), grund)) {
        if (!q.Baue(spiel, idx, fehler)) { std::fprintf(stderr, "%s\n", fehler.c_str()); return 1; }
        if (!clipCache.empty()) q.Speichere(clipCache, spiel.Kopfnummer(), fehler);
    }
    const auto& clips = q.Clips();
    std::vector<std::string> suchtext;
    suchtext.reserve(clips.size());
    for (const auto& c : clips) suchtext.push_back(Klein(c.anzeige + "|" + c.name + "|" + q.BankName(c.bank)));
    const std::vector<fbauswahl::Figur> figuren = fbauswahl::Figuren(idx);
    const std::vector<std::string>& automaten = fbzuordnung::AutomatenWurzeln(q);

    size_t gesamtClips = 0, gesamtBefunde = 0, gesamtKetten = 0, gesamtKettenAuff = 0;
    for (const std::string& held : helden) {
        // Skelett wie der Import: erste Figur (keine Ich-Ansicht) unter characters/<art>/<held>/
        std::string skelPfad, herkunft;
        for (const fbauswahl::Figur& fi : figuren) {
            if (fi.erstePerson) continue;
            const std::string n = Klein(fi.name);
            if (n.find("characters/") == std::string::npos || n.find("/" + held + "/") == std::string::npos) continue;
            skelPfad = fbauswahl::SkelettFuer(idx, fi.name, herkunft);
            break;
        }
        if (skelPfad.empty()) skelPfad = fbauswahl::kGemeinsamesSkelett;
        Skel s;
        if (!LadeSkel(spiel, idx, skelPfad, s)) { Z("== HELD %s: Skelett %s nicht lesbar", held.c_str(), skelPfad.c_str()); continue; }

        // Clips wie im Fenster
        std::set<std::string> vomSpiel;
        {
            const fbzuordnung::Wurzeln w = fbzuordnung::LiesWurzeln(spiel, idx, q, held);
            std::vector<std::string> wurzeln = w.keys;
            for (const std::string& a2 : automaten) wurzeln.push_back(a2);
            if (!wurzeln.empty() && !w.zustaende.empty()) vomSpiel = q.FolgeFuerZustaende(wurzeln, w.zustaende, 400000).clipsHeld;
        }
        std::vector<size_t> liste;
        size_t ausName = 0, ausSpiel = 0;
        {
            std::set<std::string> gesehen;
            for (size_t i = 0; i < clips.size(); ++i) {
                const std::string an = Klein(clips[i].anzeige);
                const bool name = NameTrifft(suchtext[i], held);
                const bool spielT = vomSpiel.count(clips[i].key) != 0 && fbzuordnung::PasstZumSkelett(held, an);
                if (!name && !spielT) continue;
                if (IchClip(an)) continue;
                if (!clips[i].key.empty() && !gesehen.insert(clips[i].key).second) continue;
                if (!gesehen.insert("#" + an).second) continue;             // gleicher Name in mehreren Baenken
                liste.push_back(i);
                if (name) ++ausName; else ++ausSpiel;
            }
        }
        Z("");
        Z("== HELD %s  Skelett %s (%zu Knochen, %zu Koerper, Ruhe-FK %.4f m)  Clips %zu (Name %zu, Spiel %zu)", held.c_str(), s.name.c_str(),
          s.namen.size(), s.koerper.size(), s.fkFehler, liste.size(), ausName, ausSpiel);

        struct Info { size_t i; std::string name, klein; fbanim::Clip c; Befund b; std::vector<KPose> kp; bool ok = false; std::string fehler; };
        std::vector<Info> infos;
        infos.reserve(liste.size());
        size_t befunde = 0, beschnitten = 0;
        std::map<std::string, size_t> fremdJeKnochen;
        for (size_t i : liste) {
            Info in;
            in.i = i;
            in.name = clips[i].anzeige.empty() ? clips[i].name : clips[i].anzeige;
            in.klein = Klein(in.name);
            std::string f;
            if (!q.Entpacke(clips[i], in.c, f)) { in.fehler = f; infos.push_back(std::move(in)); continue; }
            double vornWeg = 0.0, hintenWeg = 0.0;
            if (!ganz && fbanim::Beschneide(in.c, vornWeg, hintenWeg)) ++beschnitten;   // wie im Spiel (und im Import)
            std::vector<Pose> posen;
            Posen(s, in.c, posen, in.b);
            for (const std::string& fn : in.b.fremdNamen) ++fremdJeKnochen[fn];
            std::vector<Weltpose> welt;
            welt.reserve(posen.size());
            for (const Pose& p : posen) welt.push_back(Welt(s, p));
            // Boden (nur absolute Clips mit Fuessen)
            if (!in.c.additiv && !s.fuesse.empty()) {
                double lo = 1e9, hi = -1e9;
                for (const Weltpose& w : welt) {
                    double m = 1e9;
                    for (int fz : s.fuesse) m = std::min(m, w.t[fz][1]);
                    if (s.traj >= 0) m -= w.t[s.traj][1];
                    lo = std::min(lo, m);
                    hi = std::max(hi, m);
                }
                in.b.bodenMin = 100.0 * (lo - s.ruheFuss);
                in.b.bodenMax = 100.0 * (hi - s.ruheFuss);
            }
            // Schritte
            std::vector<double> schritte;
            for (size_t k = 1; k < posen.size(); ++k) {
                const Abstand a = PosenAbstand(s, posen[k - 1], welt[k - 1], posen[k], welt[k]);
                schritte.push_back(a.grad);
                if (k == 1) { in.b.schrittAnfang = a.grad; in.b.anfangKnochen = a.knochen; }
                if (k + 1 == posen.size()) { in.b.schrittEnde = a.grad; in.b.endeKnochen = a.knochen; }
            }
            if (!schritte.empty()) {
                std::vector<double> s2 = schritte;
                std::sort(s2.begin(), s2.end());
                in.b.schrittMedian = s2[s2.size() / 2];
            }
            in.b.naht = PosenAbstand(s, posen.front(), welt.front(), posen.back(), welt.back());
            if (!detail.empty() && in.klein.find(detail) != std::string::npos) {
                Z("  DETAIL %s  %s %s keys %zu  Zeiten %.0f..%.0f  Ende %d  Kanaele %zu (fremd %zu)", in.name.c_str(), in.c.codec.c_str(),
                  in.c.additiv ? "add" : "abs", posen.size(), in.c.zeiten.empty() ? 0.0 : in.c.zeiten.front(), in.c.zeiten.empty() ? 0.0 : in.c.zeiten.back(),
                  in.c.endFrame, in.c.kanaele.size(), in.b.fremd);
                // Knochenlaengen in Key 0 gegen die Ruhelage (ab 5 % Abweichung, ab 2 cm Laenge)
                for (size_t kn = 0; kn < s.namen.size(); ++kn) {
                    const double rl = Laenge(s.ruheT[kn]), cl = Laenge(posen.front().t[kn]);
                    if (rl < 0.02 || std::fabs(cl / rl - 1.0) < 0.05) continue;
                    const int e = s.eltern[kn];
                    Z("    Laenge %-28s (Eltern %-24s) Ruhe %.4f m (%+.3f %+.3f %+.3f), Clip %.4f m (%+.3f %+.3f %+.3f) = %+.0f %%", s.namen[kn].c_str(),
                      e >= 0 ? s.namen[e].c_str() : "-", rl, s.ruheT[kn][0], s.ruheT[kn][1], s.ruheT[kn][2], cl, posen.front().t[kn][0], posen.front().t[kn][1],
                      posen.front().t[kn][2], 100.0 * (cl / rl - 1.0));
                }
                for (size_t k = 0; k < posen.size(); ++k) {
                    if (k > 12 && k + 6 < posen.size()) continue;
                    double m = 1e9;
                    for (int fz : s.fuesse) m = std::min(m, welt[k].t[fz][1]);
                    const V3 h = HuefteRel(s, welt[k]);
                    const Abstand a = k ? PosenAbstand(s, posen[k - 1], welt[k - 1], posen[k], welt[k]) : Abstand();
                    const Abstand r = PosenAbstand(s, posen[k], welt[k], posen.front(), welt.front());
                    Z("    Key %3zu t %6.1f  Schritt %5.1f (%-14s)  zu Key0 %5.1f  Fuss %+6.1f cm  Huefte %6.1f %6.1f %6.1f cm", k,
                      k < in.c.zeiten.size() ? in.c.zeiten[k] : 0.0f, a.grad, a.knochen.c_str(), r.grad, 100 * (m - s.ruheFuss), 100 * h[0], 100 * h[1], 100 * h[2]);
                }
            }
            in.b.gierAnfang = Gier(s, welt.front());
            in.kp.reserve(posen.size());
            for (size_t k = 0; k < posen.size(); ++k) in.kp.push_back(Kompakt(s, posen[k], welt[k]));
            in.c.kanaele.clear();               // Speicher: nur noch Kopfdaten noetig
            in.c.kanaele.shrink_to_fit();
            in.ok = true;
            infos.push_back(std::move(in));
        }
        // Befunde je Clip
        for (const Info& in : infos) {
            ++gesamtClips;
            if (!in.ok) { ++befunde; Z("  NICHT ENTPACKBAR %s: %s", in.name.c_str(), in.fehler.c_str()); continue; }
            const Befund& b = in.b;
            std::vector<std::string> was;
            char t[200];
            if (b.fremd > 0 && b.fremd * 4 > b.spuren) { std::snprintf(t, sizeof t, "fremde Kanaele %zu (eigene %zu)", b.fremd, b.spuren); was.push_back(t); }
            if (b.streck > 0.15) { std::snprintf(t, sizeof t, "Streckung %.0f %% (%s)", 100 * b.streck, b.streckKnochen.c_str()); was.push_back(t); }
            if (in.c.additiv && b.deltaMedian > 30) { std::snprintf(t, sizeof t, "additiv mit grossen Deltas (Median %.0f Grad)", b.deltaMedian); was.push_back(t); }
            if (!in.c.additiv && b.ruheMedian > 60) { std::snprintf(t, sizeof t, "absolut weit von der Ruhelage (Median %.0f Grad)", b.ruheMedian); was.push_back(t); }
            if (in.klein.rfind("add_", 0) == 0 && !in.c.additiv) was.push_back("heisst Add_, ist aber absolut");
            if (!in.c.additiv && !s.fuesse.empty() && b.bodenMin < -5.0) { std::snprintf(t, sizeof t, "Fuss %.0f cm unter dem Boden", -b.bodenMin); was.push_back(t); }
            const double grenze = std::max(10.0, 4.0 * b.schrittMedian);
            if (b.keys > 3 && b.schrittAnfang > grenze) { std::snprintf(t, sizeof t, "Sprung am Anfang %.0f Grad (%s, Median %.1f)", b.schrittAnfang, b.anfangKnochen.c_str(), b.schrittMedian); was.push_back(t); }
            if (b.keys > 3 && b.schrittEnde > grenze) { std::snprintf(t, sizeof t, "Sprung am Ende %.0f Grad (%s, Median %.1f)", b.schrittEnde, b.endeKnochen.c_str(), b.schrittMedian); was.push_back(t); }
            const bool schleife = IstSchleife(in.klein) && b.keys > 3;
            if (schleife && b.naht.grad > 2.5 * b.schrittMedian + 3.0) {
                std::snprintf(t, sizeof t, "Loop-Naht %.0f Grad (%s), Huefte %.1f cm, Bildschritt %.1f", b.naht.grad, b.naht.knochen.c_str(), b.naht.huefteCm, b.schrittMedian);
                was.push_back(t);
            }
            if (!was.empty()) ++befunde;
            if (!was.empty() || alle) {
                std::string z;
                for (const std::string& w : was) z += (z.empty() ? "" : "; ") + w;
                Z("  CLIP %-58s %-4s %s keys %4zu  Boden %+5.1f..%+5.1f cm  Schritt %4.1f/%4.1f/%4.1f  %s%s", in.name.c_str(), in.c.codec.c_str(),
                  in.c.additiv ? "add" : "abs", b.keys, b.bodenMin, b.bodenMax, b.schrittAnfang, b.schrittMedian, b.schrittEnde,
                  schleife ? "Schleife " : "", z.empty() ? "ok" : z.c_str());
            }
        }
        // Ketten
        std::map<std::string, size_t> nachName;
        for (size_t k = 0; k < infos.size(); ++k) if (infos[k].ok) nachName[infos[k].klein] = k;
        struct Kette { size_t a, b; };
        std::vector<Kette> ketten;
        std::set<std::pair<size_t, size_t>> schon;
        auto paar = [&](size_t a, const std::string& bName) {
            const auto f = nachName.find(bName);
            if (f == nachName.end() || f->second == a) return;
            if (schon.insert({ a, f->second }).second) ketten.push_back({ a, f->second });
        };
        for (size_t k = 0; k < infos.size(); ++k) {
            if (!infos[k].ok) continue;
            const std::vector<std::string> t = Teile(infos[k].klein);
            static const char* const tausch[][2] = { { "enter", "loop" }, { "loop", "exit" }, { "start", "loop" }, { "loop", "end" }, { "loop", "stop" },
                                                     { "intro", "loop" }, { "loop", "outro" }, { "in", "loop" }, { "loop", "out" } };
            for (size_t j = 0; j < t.size(); ++j)
                for (const auto& p : tausch) {
                    if (t[j] != p[0]) continue;
                    std::vector<std::string> u = t;
                    u[j] = p[1];
                    paar(k, Verbinde(u));
                }
            // Start -> End ohne Loop, Enter -> Exit ohne Loop
            for (size_t j = 0; j < t.size(); ++j) {
                const char* von[] = { "start", "enter" };
                const char* nach[] = { "end", "exit" };
                for (int v = 0; v < 2; ++v) {
                    if (t[j] != von[v]) continue;
                    std::vector<std::string> u = t;
                    u[j] = "loop";
                    if (nachName.count(Verbinde(u))) continue;
                    u[j] = nach[v];
                    paar(k, Verbinde(u));
                }
            }
            // Strike -> Strike_BackToIdle und StrikeN -> StrikeN+1
            paar(k, infos[k].klein + "_backtoidle");
            for (size_t j = 0; j < t.size() && infos[k].klein.find("backtoidle") == std::string::npos; ++j) {
                if (t[j].size() == 7 && t[j].compare(0, 6, "strike") == 0 && t[j][6] >= '1' && t[j][6] <= '8') {
                    std::vector<std::string> u = t;
                    u[j] = "strike" + std::string(1, static_cast<char>(t[j][6] + 1));
                    paar(k, Verbinde(u));
                }
            }
        }
        // Der Uebergang A -> B muss nicht am Clipende liegen: Kombo-Schlaege wechseln im Kombo-Fenster
        // mitten im Schlag, Loops an jeder Stelle. Gemessen wird deshalb das Clipende UND der beste
        // Key von A (der Anfang von B gegen jeden Key von A); auffaellig ist nur, wenn kein Key passt.
        size_t auff = 0, amEnde = 0, mittendrin = 0;
        std::vector<double> kettenWerte;
        for (const Kette& kt : ketten) {
            const Info& A = infos[kt.a];
            const Info& B = infos[kt.b];
            if (A.c.additiv != B.c.additiv || A.kp.empty() || B.kp.empty()) continue;
            const Abstand ende = KAbstand(s, A.kp.back(), B.kp.front());
            Abstand best = ende;
            size_t bestK = A.kp.size() - 1;
            for (size_t k = 0; k < A.kp.size(); ++k) {
                const Abstand d = KAbstand(s, A.kp[k], B.kp.front());
                if (Guete(d) < Guete(best)) { best = d; bestK = k; }
            }
            kettenWerte.push_back(best.grad);
            const bool schlecht = Guete(best) > 1.0;
            const bool endeGut = Guete(ende) <= 1.0;
            if (schlecht) ++auff; else if (endeGut) ++amEnde; else ++mittendrin;
            if (schlecht || alle || !endeGut)
                Z("  KETTE %-46s -> %-46s Ende %5.1f Grad/%4.1f cm | bester Key %3zu/%3zu (%3.0f %%) %5.1f Grad (%s), Huefte %4.1f cm%s", A.name.c_str(), B.name.c_str(),
                  ende.grad, ende.huefteCm, bestK, A.kp.size() - 1, A.kp.size() > 1 ? 100.0 * static_cast<double>(bestK) / static_cast<double>(A.kp.size() - 1) : 100.0,
                  best.grad, best.knochen.c_str(), best.huefteCm, schlecht ? "  <-- auffaellig" : (endeGut ? "" : "  (Wechsel mitten im Clip)"));
            if (schlecht) {
                // Woher kommt der Anfang von B wirklich? Alle Clips des Helden, jeder Key.
                Abstand g;
                g.grad = 1e9;
                size_t gC = 0, gK = 0;
                for (size_t c = 0; c < infos.size(); ++c) {
                    if (!infos[c].ok || c == kt.b || infos[c].c.additiv != B.c.additiv) continue;
                    for (size_t k = 0; k < infos[c].kp.size(); ++k) {
                        const Abstand d = KAbstand(s, infos[c].kp[k], B.kp.front());
                        if (Guete(d) < Guete(g)) { g = d; gC = c; gK = k; }
                    }
                }
                if (g.grad < 1e8)
                    Z("        Anfang von B passt am besten zu %s Key %zu/%zu: %.1f Grad (%s), Huefte %.1f cm", infos[gC].name.c_str(), gK, infos[gC].kp.size() - 1,
                      g.grad, g.knochen.c_str(), g.huefteCm);
            }
        }
        // Gegen das Stand-Idle des Helden
        int idle = -1;
        {
            size_t beste = 0;
            for (size_t k = 0; k < infos.size(); ++k) {
                const Info& in = infos[k];
                if (!in.ok || in.c.additiv) continue;
                const std::string& n = in.klein;
                if (n.find("idle") == std::string::npos || n.find("1p") != std::string::npos) continue;
                bool raus = false;
                for (const char* w : { "enter", "exit", "_to", "toidle", "tostand", "idleto", "standto", "attack", "strike", "fidget", "break", "turn", "crouch",
                                       "ui_", "eor", "cin_", "jump", "air", "block", "taunt" })
                    if (n.find(w) != std::string::npos) raus = true;
                if (raus) continue;
                size_t wert = in.b.keys + (n.find("standidle") != std::string::npos || n.find("stand_idle") != std::string::npos ? 100000 : 0) +
                              (n.rfind("c_", 0) == 0 ? 50000 : 0);
                if (wert > beste) { beste = wert; idle = static_cast<int>(k); }
            }
        }
        // Nur Clips, die laut Name ins Idle muenden (...BackToIdle, ...ToIdle, ...ToStand) oder aus
        // ihm kommen (StandTo..., IdleTo...): deren Ende bzw. Anfang gegen den naechsten Idle-Key.
        size_t naheIdle = 0, mittelIdle = 0, weitIdle = 0, gemessenIdle = 0;
        std::vector<std::pair<double, std::string>> weitListe;
        if (idle >= 0) {
            const Info& I = infos[static_cast<size_t>(idle)];
            for (const Info& in : infos) {
                if (!in.ok || in.c.additiv || &in == &I || in.kp.empty()) continue;
                const std::string& n = in.klein;
                const bool hinein = n.find("toidle") != std::string::npos || n.find("tostand") != std::string::npos;
                const bool heraus = n.find("idleto") != std::string::npos || n.find("standto") != std::string::npos ||
                                    n.find("stand_to") != std::string::npos || n.find("idle_to") != std::string::npos;
                for (int ende = 0; ende < 2; ++ende) {
                    if (ende ? !hinein : !heraus) continue;
                    const KPose& p = ende ? in.kp.back() : in.kp.front();
                    Abstand d = KAbstand(s, p, I.kp.front());
                    for (const KPose& ik : I.kp) { const Abstand d2 = KAbstand(s, p, ik); if (Guete(d2) < Guete(d)) d = d2; }
                    ++gemessenIdle;
                    if (Guete(d) <= 0.5) ++naheIdle; else if (Guete(d) <= 1.0) ++mittelIdle;
                    else {
                        ++weitIdle;
                        // Passt ein ANDERES Idle/Stand-Clip des Helden? (z.B. Kampf-Idle statt Grund-Idle)
                        std::string anders;
                        Abstand g;
                        g.grad = 1e9;
                        for (const Info& kand : infos) {
                            if (!kand.ok || kand.c.additiv || &kand == &in || kand.kp.empty()) continue;
                            const std::string& kn = kand.klein;
                            if (kn.find("idle") == std::string::npos && kn.find("stand") == std::string::npos) continue;
                            if (kn.find("toidle") != std::string::npos || kn.find("idleto") != std::string::npos || kn.find("tostand") != std::string::npos ||
                                kn.find("standto") != std::string::npos || kn.find("strike") != std::string::npos)
                                continue;
                            for (const KPose& ik : kand.kp) {
                                const Abstand d2 = KAbstand(s, p, ik);
                                if (Guete(d2) < Guete(g)) { g = d2; anders = kand.name; }
                            }
                        }
                        char z[200] = "";
                        if (!anders.empty()) std::snprintf(z, sizeof z, " | bestes anderes Idle/Stand: %s %.1f Grad, Huefte %.0f cm", anders.c_str(), g.grad, g.huefteCm);
                        weitListe.push_back({ d.grad, in.name + (ende ? " (Ende)" : " (Anfang)") + " " + d.knochen + ", Huefte " +
                                                          std::to_string(static_cast<int>(d.huefteCm + 0.5)) + " cm" + z });
                    }
                }
            }
        }
        std::sort(weitListe.rbegin(), weitListe.rend());
        std::vector<double> kw = kettenWerte;
        std::sort(kw.begin(), kw.end());
        Z("  KETTEN %zu, bester Uebergang Median %.1f Grad: passt am Clipende %zu, Wechsel mitten im Clip %zu, auffaellig (kein Key unter 30 Grad/15 cm) %zu",
          kettenWerte.size(), kw.empty() ? 0.0 : kw[kw.size() / 2], amEnde, mittendrin, auff);
        if (idle >= 0)
            Z("  IDLE %s: Uebergaenge ins/aus dem Idle %zu: bis 15 Grad/7 cm %zu, bis 30 Grad/15 cm %zu, darueber %zu", infos[static_cast<size_t>(idle)].name.c_str(),
              gemessenIdle, naheIdle, mittelIdle, weitIdle);
        for (size_t k = 0; k < weitListe.size() && k < 8; ++k) Z("    weit vom Idle: %5.1f Grad  %s", weitListe[k].first, weitListe[k].second.c_str());
        if (!fremdJeKnochen.empty()) {
            std::vector<std::pair<size_t, std::string>> fl;
            for (const auto& kv : fremdJeKnochen) fl.push_back({ kv.second, kv.first });
            std::sort(fl.rbegin(), fl.rend());
            std::string z;
            for (size_t k = 0; k < fl.size() && k < 25; ++k) z += " " + fl[k].second + "(" + std::to_string(fl[k].first) + ")";
            Z("  FREMDE KNOCHEN %zu verschiedene, haeufigste:%s", fl.size(), z.c_str());
        }
        Z("  BEFUNDE %zu von %zu Clips (%zu auf den Spielbereich geschnitten)", befunde, infos.size(), beschnitten);
        gesamtBefunde += befunde;
        gesamtKetten += ketten.size();
        gesamtKettenAuff += auff;
    }
    Z("");
    Z("HELDENCHECK %zu Helden, %zu Clips, %zu mit Befund, %zu Ketten (%zu auffaellig) in %.0f s", helden.size(), gesamtClips, gesamtBefunde, gesamtKetten,
      gesamtKettenAuff, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    if (log) std::fclose(log);
    return 0;
}
