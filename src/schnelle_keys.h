// schnelle_keys.h - Keys eines Knochens sammeln und am Stueck in die Linear-Controller schreiben.
// Gemeinsame Datei aller Importer; Vorlage: C:\Claude Projekte\schnelle_keys.h
//
// Control::SetValue legt je Aufruf EINEN Key an: Max sucht die Stelle, sortiert ein und meldet die
// Aenderung an alle Abhaengigen (Kinder, Skin). Bei "Load all to timeline" sind das Hunderttausende
// Aufrufe, und sie werden mit jedem Key langsamer. Hier entstehen die Controller, ohne an einem Knoten
// zu haengen, bekommen alle Keys mit IKeyControl auf einmal und werden erst dann eingehaengt.
//
// Drehkeys der Linear-Controller sind absolut (ILinRotKey::val); relativ zum vorigen Key speichert nur TCB.
//
// Ueberfluessige Keys fallen weg: steht der Wert ueber mehrere aufeinanderfolgende Bilder still, bleiben
// der erste und der letzte Key - dazwischen haelt der Linear-Controller denselben Wert. "Still" heisst
// bitgenau gleich, die Bewegung bleibt also dieselbe. (Eine Toleranz von 0,0001 war nicht schneller und
// ergab an Knochen unter skalierten Eltern 0,001 Abweichung.) An Luecken in der Zeitleiste (Anfang/Ende
// eines Clips) bleibt immer ein Key stehen.
//
// Gebrauch (KeySetzer des Importers erbt von KnochenSpur):
//     KeySetzer ks;
//     if (!ks.Beginne(ip, knoten)) continue;     // frische Controller, noch nicht eingehaengt
//     ks.Setze(0, ruhe);                         // Grundwert ohne Key
//     ks.Sammle();                               // ab jetzt Keys sammeln
//     ... ks.Setze(t, lage) ...
//     ks.Schreibe(GetTicksPerFrame());           // alle Keys am Stueck
//     // am Ende des Blocks (auch bei continue) haengt der Destruktor die Controller ein
#pragma once
#include <max.h>
#include <istdplug.h>
#include <stdmat.h>
#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace schnellkeys {

// Nur fuer Vergleichsmessungen: im Testbau (SCHNELLKEYS_MESSUNG) schaltet die Umgebungsvariable
// SCHNELLKEYS_ALT auf den alten Weg zurueck (Controller sofort einhaengen, jeder Key einzeln).
#ifdef SCHNELLKEYS_MESSUNG
inline bool AlterWeg() { return GetEnvironmentVariableW(L"SCHNELLKEYS_ALT", nullptr, 0) > 1; }
#else
constexpr bool AlterWeg() { return false; }
#endif

struct KeySammler {
    template <class W> struct Key { TimeValue t; W v; };
    std::vector<Key<Quat>> rot;
    std::vector<Key<Point3>> pos;
    std::vector<Key<ScaleValue>> scl;

    template <class W> static void Dazu(std::vector<Key<W>>& l, TimeValue t, const W& v) {
        if (!l.empty() && l.back().t == t) { l.back().v = v; return; }
        l.push_back({ t, v });
    }
    static bool Gleich(const Quat& a, const Quat& b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }
    static bool Gleich(const Point3& a, const Point3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
    static bool Gleich(const ScaleValue& a, const ScaleValue& b) { return Gleich(a.s, b.s) && Gleich(a.q, b.q); }

    // aufsteigend nach der Zeit, je Zeitpunkt ein Key (der zuletzt gesetzte Wert gilt, wie bei SetValue)
    template <class W> static void Ordne(std::vector<Key<W>>& l) {
        std::stable_sort(l.begin(), l.end(), [](const Key<W>& a, const Key<W>& b) { return a.t < b.t; });
        size_t m = 0;
        for (size_t i = 0; i < l.size(); ++i) {
            if (m > 0 && l[m - 1].t == l[i].t) l[m - 1] = l[i];
            else l[m++] = l[i];
        }
        l.erase(l.begin() + static_cast<std::ptrdiff_t>(m), l.end());
    }

    // q und -q sind dieselbe Drehung, aber der Linear-Controller nimmt das Vorzeichen woertlich: wechselt es von einem
    // Bild zum naechsten, dreht sich der Knochen dazwischen einmal ganz herum (auf den Bildern stimmt die Lage). Keys,
    // die hoechstens ein Bild auseinanderliegen, bekommen deshalb dasselbe Vorzeichen; ueber groessere Luecken bleibt
    // das Verhaeltnis der beiden Keys, wie der Importer es vorgibt.
    static void Vorzeichen(std::vector<Key<Quat>>& l, TimeValue schritt) {
        bool dreht = false;
        Quat vorher;
        for (size_t i = 0; i < l.size(); ++i) {
            const Quat q = l[i].v;
            if (i > 0 && l[i].t - l[i - 1].t <= schritt && q.x * vorher.x + q.y * vorher.y + q.z * vorher.z + q.w * vorher.w < 0.0f) dreht = !dreht;
            vorher = q;
            if (dreht) l[i].v = Quat(-q.x, -q.y, -q.z, -q.w);
        }
    }

    template <class W> static void Ausduennen(std::vector<Key<W>>& l, TimeValue schritt) {
        Ordne(l);
        if (l.size() < 3) return;
        std::vector<Key<W>> r;
        r.reserve(l.size());
        r.push_back(l.front());
        size_t erster = 0;                    // erster Key der stillstehenden Strecke
        for (size_t i = 1; i + 1 < l.size(); ++i) {
            const bool dicht = l[i].t - l[i - 1].t <= schritt && l[i + 1].t - l[i].t <= schritt;
            if (dicht && Gleich(l[i].v, l[erster].v) && Gleich(l[i + 1].v, l[erster].v)) continue;
            r.push_back(l[i]);
            erster = i;
        }
        r.push_back(l.back());
        l.swap(r);
    }

    // Setzt alle Keys (vorhandene werden ERSETZT) und leert den Sammler
    void Schreibe(Control* r, Control* p, Control* s, TimeValue schritt) {
        Ordne(rot);
        if (!AlterWeg()) Vorzeichen(rot, schritt);
        Ausduennen(rot, schritt);
        Ausduennen(pos, schritt);
        Ausduennen(scl, schritt);
        Setze<ILinRotKey>(r, rot);
        Setze<ILinPoint3Key>(p, pos);
        Setze<ILinScaleKey>(s, scl);
        rot.clear();
        pos.clear();
        scl.clear();
    }

    // K passend zum Controller: ILinRotKey, ILinPoint3Key, ILinScaleKey, ILinFloatKey
    template <class K, class W> static void Setze(Control* c, const std::vector<Key<W>>& l) {
        if (c == nullptr || l.empty()) return;
        IKeyControl* ik = GetKeyControlInterface(c);
        if (ik == nullptr) {                  // kein Key-Zugriff: einzeln
            SuspendAnimate();
            AnimateOn();
            for (const Key<W>& k : l) { W v = k.v; c->SetValue(k.t, &v, 1, CTRL_ABSOLUTE); }
            ResumeAnimate();
            return;
        }
        ik->SetNumKeys(static_cast<int>(l.size()));
        for (size_t i = 0; i < l.size(); ++i) {
            K key;
            key.time = l[i].t;
            key.flags = 0;
            key.val = l[i].v;
            ik->SetKey(static_cast<int>(i), &key);
        }
        ik->SortKeys();
        c->NotifyDependents(FOREVER, PART_ALL, REFMSG_CHANGE);
    }
};

// Fuer Importer, deren Keys in Max' eigenen Kurven stehen (Position XYZ, Euler XYZ, Bezier): die vorhandenen
// Controller fuer viele SetValue vom Knoten loesen und danach wieder einhaengen. Sonst benachrichtigt jeder einzelne
// Key Knoten, Kinder und Skin. Es bleiben dieselben Controller, Keys und Tangenten.
class Geloest {
public:
    Control* pos = nullptr;
    Control* rot = nullptr;
    Control* scl = nullptr;

    Geloest() = default;
    Geloest(const Geloest&) = delete;
    Geloest& operator=(const Geloest&) = delete;
    ~Geloest() { HaengeEin(); }

    // pos/rot/scl zeigen danach auf die Controller des Knotens, auch wenn nichts geloest wurde
    void Loese(INode* n) {
        HaengeEin();
        Control* tmc = n != nullptr ? n->GetTMController() : nullptr;
        if (tmc == nullptr) { pos = rot = scl = nullptr; return; }
        pos = tmc->GetPositionController();
        rot = tmc->GetRotationController();
        scl = tmc->GetScaleController();
        if (AlterWeg() || tmc->ClassID() != Class_ID(PRS_CONTROL_CLASS_ID, 0)) return;
        knoten = n;
        Control* c[3] = { pos, rot, scl };
        for (int i = 0; i < 3; ++i) if (c[i] != nullptr) { warGesperrt[i] = c[i]->TestAFlag(A_LOCK_TARGET) != 0; c[i]->SetAFlag(A_LOCK_TARGET); }   // sonst loescht Max sie ohne Besitzer
        if (pos != nullptr) tmc->SetPositionController(NewDefaultPositionController());
        if (rot != nullptr) tmc->SetRotationController(NewDefaultRotationController());
        if (scl != nullptr) tmc->SetScaleController(NewDefaultScaleController());
    }
    void HaengeEin() {
        if (knoten == nullptr) return;
        Control* tmc = knoten->GetTMController();
        knoten = nullptr;
        if (pos != nullptr) tmc->SetPositionController(pos);
        if (rot != nullptr) tmc->SetRotationController(rot);
        if (scl != nullptr) tmc->SetScaleController(scl);
        Control* c[3] = { pos, rot, scl };
        for (int i = 0; i < 3; ++i) if (c[i] != nullptr && !warGesperrt[i]) c[i]->ClearAFlag(A_LOCK_TARGET);
    }

private:
    INode* knoten = nullptr;
    bool warGesperrt[3] = { false, false, false };
};

// Drehung, Position und Skalierung eines Knotens mit frischen Linear-Controllern
struct KnochenSpur {
    Control* rot = nullptr;
    Control* pos = nullptr;
    Control* scl = nullptr;

    KnochenSpur() = default;
    KnochenSpur(const KnochenSpur&) = delete;
    KnochenSpur& operator=(const KnochenSpur&) = delete;
    ~KnochenSpur() { HaengeEin(); }

    // mitSkala = false: der vorhandene Skalierungs-Controller des Knotens bleibt
    bool Beginne(Interface* ip, INode* n, bool mitSkala = true) {
        if (n == nullptr || n->GetTMController() == nullptr) return false;
        rot = static_cast<Control*>(ip->CreateInstance(CTRL_ROTATION_CLASS_ID, Class_ID(LININTERP_ROTATION_CLASS_ID, 0)));
        pos = static_cast<Control*>(ip->CreateInstance(CTRL_POSITION_CLASS_ID, Class_ID(LININTERP_POSITION_CLASS_ID, 0)));
        if (mitSkala) scl = static_cast<Control*>(ip->CreateInstance(CTRL_SCALE_CLASS_ID, Class_ID(LININTERP_SCALE_CLASS_ID, 0)));
        knoten = n;
        if (AlterWeg()) HaengeEin();
        return rot != nullptr && pos != nullptr;
    }
    // An vorhandene Keys anhaengen: es bleiben die Controller des Knotens n, ihre Keys werden eingelesen und mit den
    // neuen zusammen geschrieben (dafuer kurz geloest, sonst meldet jeder Key die Aenderung an Knoten, Kinder und Skin).
    // false: andere Controller-Art - dann mit rot/pos einzeln weiterarbeiten.
    bool Uebernimm(INode* n, Control* r, Control* p, Control* s = nullptr) {
        uebernommen = n;
        rot = r;
        pos = p;
        scl = s;
        if (AlterWeg() || r == nullptr || p == nullptr || r->ClassID() != Class_ID(LININTERP_ROTATION_CLASS_ID, 0) ||
            p->ClassID() != Class_ID(LININTERP_POSITION_CLASS_ID, 0) ||
            (s != nullptr && s->ClassID() != Class_ID(LININTERP_SCALE_CLASS_ID, 0))) { einzeln = true; return false; }
        IKeyControl* kr = GetKeyControlInterface(r);
        IKeyControl* kp = GetKeyControlInterface(p);
        IKeyControl* ks = s != nullptr ? GetKeyControlInterface(s) : nullptr;
        if (kr == nullptr || kp == nullptr || (s != nullptr && ks == nullptr)) { einzeln = true; return false; }
        leer[0] = kr->GetNumKeys() == 0;
        leer[1] = kp->GetNumKeys() == 0;
        leer[2] = ks != nullptr && ks->GetNumKeys() == 0;
        for (int i = 0; ks != nullptr && i < ks->GetNumKeys(); ++i) { ILinScaleKey k; ks->GetKey(i, &k); keysammler.scl.push_back({ k.time, k.val }); }
        for (int i = 0; i < kr->GetNumKeys(); ++i) { ILinRotKey k; kr->GetKey(i, &k); keysammler.rot.push_back({ k.time, k.val }); }
        for (int i = 0; i < kp->GetNumKeys(); ++i) { ILinPoint3Key k; kp->GetKey(i, &k); keysammler.pos.push_back({ k.time, k.val }); }
        return true;
    }
    void Sammle() {
        sammelt = !AlterWeg() && !einzeln;
        if (!sammelt) AnimateOn();
    }
    void Schreibe(TimeValue schritt) {
        if (sammelt) {
            if (leer[0]) Grundkey(rot, keysammler.rot);
            if (leer[1]) Grundkey(pos, keysammler.pos);
            if (leer[2]) Grundkey(scl, keysammler.scl);
            Geloest frei;
            if (uebernommen != nullptr) frei.Loese(uebernommen);
            keysammler.Schreibe(rot, pos, scl, schritt);
        } else AnimateOff();
        sammelt = false;
    }
    void HaengeEin() {
        if (knoten == nullptr) return;
        Control* tmc = knoten->GetTMController();
        if (rot != nullptr) tmc->SetRotationController(rot);
        if (pos != nullptr) tmc->SetPositionController(pos);
        if (scl != nullptr) tmc->SetScaleController(scl);
        knoten = nullptr;
    }
    // ohne Sammle(): Grundwert (kein Key, solange der Animationsmodus aus ist)
    void Rot(TimeValue t, Quat q) {
        if (sammelt) KeySammler::Dazu(keysammler.rot, t, q);
        else rot->SetValue(t, &q, 1, CTRL_ABSOLUTE);
    }
    void Pos(TimeValue t, Point3 p) {
        if (sammelt) KeySammler::Dazu(keysammler.pos, t, p);
        else pos->SetValue(t, &p, 1, CTRL_ABSOLUTE);
    }
    void Skala(TimeValue t, ScaleValue s) {
        if (scl == nullptr) return;
        if (sammelt) KeySammler::Dazu(keysammler.scl, t, s);
        else scl->SetValue(t, &s, 1, CTRL_ABSOLUTE);
    }

private:
    // Uebernommener Controller ohne Keys: beginnt die Bewegung spaeter als bei 0, legt SetValue im Animationsmodus von
    // selbst einen Key mit dem bisherigen Wert bei 0 an (sonst stuende dort schon der erste neue Key).
    template <class W> static void Grundkey(Control* c, std::vector<KeySammler::Key<W>>& l) {
        if (c == nullptr || l.empty()) return;
        for (const auto& k : l) if (k.t <= 0) return;
        W v;
        Interval iv = FOREVER;
        c->GetValue(0, &v, iv, CTRL_ABSOLUTE);
        l.insert(l.begin(), KeySammler::Key<W>{ 0, v });
    }
    bool leer[3] = { false, false, false };   // Drehung, Position, Skalierung: uebernommen und ohne Keys
    INode* knoten = nullptr;              // gesetzt: Controller haengen noch nicht
    INode* uebernommen = nullptr;         // gesetzt: Controller gehoeren schon diesem Knoten
    bool sammelt = false;
    bool einzeln = false;                 // fremde Controller: jeder Key per SetValue
    KeySammler keysammler;
};

// Fuer Importer, die je Key INode::SetNodeTM mit der Weltlage aufrufen: dieselbe Zerlegung in Position, Drehung und
// Skalierung, von einem eigenen PRS-Controller gerechnet, der an keinem Knoten haengt. Die Werte gehen dann in einen
// KeySammler statt einzeln in die Szene.
class WeltZerleger {
public:
    explicit WeltZerleger(Interface* ip) {
        SuspendAnimate();
        AnimateOff();
        tm = static_cast<Control*>(ip->CreateInstance(CTRL_MATRIX3_CLASS_ID, Class_ID(PRS_CONTROL_CLASS_ID, 0)));
        if (tm == nullptr) return;
        tm->SetPositionController(static_cast<Control*>(ip->CreateInstance(CTRL_POSITION_CLASS_ID, Class_ID(LININTERP_POSITION_CLASS_ID, 0))));
        tm->SetRotationController(static_cast<Control*>(ip->CreateInstance(CTRL_ROTATION_CLASS_ID, Class_ID(LININTERP_ROTATION_CLASS_ID, 0))));
        tm->SetScaleController(static_cast<Control*>(ip->CreateInstance(CTRL_SCALE_CLASS_ID, Class_ID(LININTERP_SCALE_CLASS_ID, 0))));
    }
    WeltZerleger(const WeltZerleger&) = delete;
    WeltZerleger& operator=(const WeltZerleger&) = delete;
    ~WeltZerleger() {
        if (tm != nullptr) tm->MaybeAutoDelete();
        ResumeAnimate();
    }
    bool Bereit() const { return tm != nullptr && tm->GetPositionController() != nullptr && tm->GetRotationController() != nullptr && tm->GetScaleController() != nullptr; }
    // ergebnis: die Weltlage, die Max aus den drei Werten wieder bildet (Elternlage fuer die Kinder)
    void Zerlege(const Matrix3& welt, const Matrix3& eltern, Point3& p, Quat& q, ScaleValue& s, Matrix3& ergebnis) {
        SetXFormPacket paket(welt, eltern);
        tm->SetValue(0, &paket, 1, CTRL_ABSOLUTE);
        Interval iv = FOREVER;
        tm->GetPositionController()->GetValue(0, &p, iv, CTRL_ABSOLUTE);
        tm->GetRotationController()->GetValue(0, &q, iv, CTRL_ABSOLUTE);
        tm->GetScaleController()->GetValue(0, &s, iv, CTRL_ABSOLUTE);
        ergebnis = eltern;
        tm->GetValue(0, &ergebnis, iv, CTRL_RELATIVE);
    }

private:
    Control* tm = nullptr;
};

// Neuer Knoten; der Aufrufer benennt ihn danach. Interface::CreateObjectNode(obj) sucht erst in der ganzen Szene einen
// freien Namen ("Box001") - bei Tausenden Effektknoten dauert das Sekunden. Mit vorgegebenem Namen entfaellt die Suche.
inline INode* NeuerKnoten(Interface* ip, Object* o) {
    if (o == nullptr) return nullptr;
    Interface7* ip7 = AlterWeg() ? nullptr : GetCOREInterface7();
    return ip7 != nullptr ? ip7->CreateObjectNode(o, _T("Node")) : ip->CreateObjectNode(o);
}

// Material im Ansichtsfenster mit allen Maps zeigen (wie "Shaded Material with Maps"). Fuer eine einzelne Map
// (ActivateTexture(map, m)) rechnet Max je Material ein Vorschaubild auf dem Prozessor aus.
inline void ZeigeMaterial(Interface* ip, Mtl* m) {
    m->SetMtlFlag(MTL_TEX_DISPLAY_ENABLED, TRUE);
    ip->ActivateTexture(m, m);
}

// Die Effekte eines Ladevorgangs benutzen dieselben wenigen Bilder. Eigene Textur-Maps je Effekt laden dasselbe Bild
// hundertfach in den Grafikspeicher (Pirate Warriors 4: 4944 Maps aus 48 Dateien). Solange ein TexturenTeilen lebt,
// liefert Hole fuer gleiches Bild und gleiche art dieselbe Map; ohne eins (oder eigen = true) entsteht jedes Mal eine
// neue. art: eigene Nummer je Einstellung (Alpha als Deckkraft ...), eigen: die Map bekommt eigene Keys (UV-Lauf).
class TexturenTeilen {
public:
    TexturenTeilen() : vorher(Aktiv()) { Aktiv() = AlterWeg() ? nullptr : this; }
    ~TexturenTeilen() { Aktiv() = vorher; }
    TexturenTeilen(const TexturenTeilen&) = delete;
    TexturenTeilen& operator=(const TexturenTeilen&) = delete;

    static BitmapTex* Hole(const std::wstring& bild, int art, bool eigen = false) {
        TexturenTeilen* a = eigen ? nullptr : Aktiv();
        if (a != nullptr) {
            const auto it = a->maps.find({ bild, art });
            if (it != a->maps.end()) return it->second;
        }
        BitmapTex* bt = NewDefaultBitmapTex();
        if (bt == nullptr) return nullptr;
        bt->SetMapName(bild.c_str());
        if (a != nullptr) a->maps[{ bild, art }] = bt;
        return bt;
    }

    // Gleiches Material nur einmal (schluessel: alles, was sein Aussehen bestimmt; es darf keine eigenen Keys bekommen).
    // Das Ansichtsfenster bereitet jedes Material einzeln auf, auch das versteckter Objekte - bei allen Clips einer Figur
    // waren das Minuten.
    template <class F> static Mtl* Material(const std::wstring& schluessel, F baue) {
        TexturenTeilen* a = Aktiv();
        if (a != nullptr) {
            const auto it = a->materialien.find(schluessel);
            if (it != a->materialien.end()) return it->second;
        }
        Mtl* m = baue();
        if (a != nullptr && m != nullptr) a->materialien[schluessel] = m;
        return m;
    }

    // Gelesene Spieldaten (Effekt, Mesh ...) fuer die Dauer des Ladens merken; baue liefert shared_ptr<T>, leer = Fehler (wird nicht gemerkt)
    template <class T, class F> static std::shared_ptr<T> Merke(const std::string& schluessel, F baue) {
        TexturenTeilen* a = Aktiv();
        if (a != nullptr) {
            const auto it = a->daten.find(schluessel);
            if (it != a->daten.end()) return std::static_pointer_cast<T>(it->second);
        }
        std::shared_ptr<T> d = baue();
        if (a != nullptr && d) a->daten[schluessel] = d;
        return d;
    }

    // gemerkte Daten verwerfen (die Szene hat sich geaendert)
    static void Vergiss(const std::string& schluessel) { if (TexturenTeilen* a = Aktiv()) a->daten.erase(schluessel); }

private:
    static TexturenTeilen*& Aktiv() { static TexturenTeilen* a = nullptr; return a; }
    TexturenTeilen* vorher;
    std::map<std::pair<std::wstring, int>, BitmapTex*> maps;
    std::map<std::wstring, Mtl*> materialien;
    std::map<std::string, std::shared_ptr<void>> daten;
};

// Um die AddBoneEx-Schleife legen. Skin misst nach JEDEM angemeldeten Knochen die Textbreite aller bisherigen Knochennamen
// fuer die Liste in seinem Panel (SDK: samples\modifiers\bonesdef, AddBoneEx) - quadratisch, 1000 Knochen: 5 von 7 s.
// Nur mit "Shorten Long Names" laesst es das; hier waehrend des Anmeldens an, danach wieder aus. Die Liste entsteht beim
// Oeffnen des Panels ohnehin neu.
class SkinAnmelden {
public:
    explicit SkinAnmelden(Animatable* skin) {
        for (int i = 0; skin != nullptr && i < skin->NumParamBlocks(); ++i) {
            IParamBlock2* pb = skin->GetParamBlock(i);
            ParamBlockDesc2* d = pb != nullptr ? pb->GetDesc() : nullptr;
            const int k = d != nullptr ? d->NameToIndex(_T("shortenBoneNames")) : -1;
            if (k < 0) continue;
            const ParamID id = d->IndextoID(k);
            if (pb->GetInt(id) != 0) return;   // schon an: so lassen
            pb->SetValue(id, 0, TRUE);
            pb_ = pb;
            id_ = id;
            return;
        }
    }
    ~SkinAnmelden() { if (pb_ != nullptr) pb_->SetValue(id_, 0, FALSE); }
    SkinAnmelden(const SkinAnmelden&) = delete;
    SkinAnmelden& operator=(const SkinAnmelden&) = delete;

private:
    IParamBlock2* pb_ = nullptr;
    ParamID id_ = 0;
};

// Fortschritt hoechstens alle 100 ms zeigen (jeder Aufruf zeichnet die Leiste und arbeitet Fenstermeldungen ab);
// true = abgebrochen
struct Fortschritt {
    DWORD zuletzt = 0;
    bool Weiter(Interface* ip, size_t fertig, size_t von) {
        const DWORD t = GetTickCount();           // GetTickCount64 fehlt im SDK von Max 2016
        if (!AlterWeg() && t - zuletzt < 100 && fertig < von) return false;
        zuletzt = t;
        ip->ProgressUpdate(static_cast<int>(100.0 * static_cast<double>(fertig) / static_cast<double>(std::max<size_t>(1, von))), FALSE);
        return ip->GetCancel() != FALSE;
    }
};

// Leiste mit Abbruch fuer die Effekte einer Clipfolge: sie dauern laenger als die Keys, ohne Anzeige sieht Max aus wie
// haengen geblieben. Weiter() vor jedem Clip; true = abgebrochen (was bis dahin geladen ist, bleibt)
class EffektLeiste {
public:
    EffektLeiste(Interface* ip, const MCHAR* text) : ip_(ip) { ip_->ProgressStart(text, TRUE, Nichts, nullptr); }
    ~EffektLeiste() {
        ip_->ProgressEnd();
        if (aus_) ip_->SetCancel(FALSE);
    }
    EffektLeiste(const EffektLeiste&) = delete;
    EffektLeiste& operator=(const EffektLeiste&) = delete;
    bool Weiter(size_t fertig, size_t von) {
        if (!aus_ && fertig < von) aus_ = f_.Weiter(ip_, fertig, von);
        return aus_;
    }
    bool Abgebrochen() const { return aus_; }

private:
    static DWORD WINAPI Nichts(LPVOID) { return 0; }
    Interface* ip_;
    Fortschritt f_;
    bool aus_ = false;
};

// Keys an eine Spur anhaengen: AppendKey vergroessert die Liste jedes Mal um einen Key, hier einmal fuer alle.
// Danach SortKeys.
class KeyAnhang {
public:
    KeyAnhang(IKeyControl* ik, size_t mehr) : ik_(ik), nr_(ik->GetNumKeys()) { ik_->SetNumKeys(nr_ + static_cast<int>(mehr)); }
    void Setze(IKey* k) { ik_->SetKey(nr_++, k); }

private:
    IKeyControl* ik_;
    int nr_;
};

} // namespace schnellkeys
