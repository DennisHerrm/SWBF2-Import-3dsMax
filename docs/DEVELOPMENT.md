# Development notes

This page is for people who want to build or change the plugin. If you only
want to use it, see the [README](../README.md).

Identifiers and code comments are in German. The file map below explains what
each file does.

## Building

Requirements:

- Visual Studio 2022 or 2026 with the C++ workload and CMake
- the 3ds Max SDKs you want, installed in
  `C:\Program Files\Autodesk\3ds Max <year> SDK\maxsdk`
- for releases, [Inno Setup 6](https://jrsoftware.org/isinfo.php)

| Script | What it does |
|---|---|
| `BUILD.bat [year]` | Builds `SWBF2Import.dlu` for every installed SDK (or one year) into `output\<year>\` and installs the package. The log is `BUILD.log`. |
| `START.bat` | Full developer run: also builds `fbdump.exe` and cross-checks the readers against the Python reference tool *fbtools* (not part of this repo; those steps are skipped if it isn't found). |
| `INSTALLIERE.bat` | Copies `output\` into the package and installs it to `%ProgramData%` (or `%AppData%` without admin rights). |
| `installer\BAUE_RELEASE.bat [dir]` | Builds `dist\SWBF2Import-<version>-Setup.exe`, the ZIP and `SHA256SUMS.txt` from `output\` (or `dir\<year>\SWBF2Import.dlu`). Set `SWBF2_SIGNTOOL` to sign. |
| `ANIMLAB.bat`, `BERICHT.bat`, `FAHRZEUGE.bat` | Research tools built on `castool`: animation codec lab, a report on whether every character or vehicle gets animations, and the vehicle list. They need `index.fbidx` from `START.bat`. |

To build one year by hand:

```bat
cmake -S . -B build_2025 -G "Visual Studio 17 2022" -A x64 ^
      -DSWBF2_BUILD_PLUGIN=ON -DSWBF2_BUILD_TOOL=OFF ^
      -D3DSMAX_SDK_DIR="C:\Program Files\Autodesk\3ds Max 2025 SDK\maxsdk" -DMAX_VERSION=2025
cmake --build build_2025 --config Release
```

The code is C++17 so it also compiles against older SDK headers. It is linked
with `/MD` in every configuration. It needs the VC++ runtime 14.50 or newer.

### Releasing a new version

1. Raise the version in `src/swbf2import.h`, `src/swbf2import.rc`,
   `scripts/EAfrontImport.mcr` and `package/SWBF2Import/PackageContents.xml`.
   PackageContents.xml needs a new `ProductCode`. The `UpgradeCode` never
   changes, and the setup uses it as its AppId.
2. Run `BUILD.bat`, then `installer\BAUE_RELEASE.bat`.
3. Upload the Setup.exe, the ZIP and `SHA256SUMS.txt` to a GitHub release.

## How the data gets from the game into Max

The plugin reads the Frostbite files of the installed game directly. No
extraction step is needed.

```
layout.toc / cas.cat ──► catalog: SHA-1 → cas file, offset, size (+ patches)
        │
   bundles (DbObject) ──► index over all bundles (cached as index.fbidx)
        │
   EBX assets ─────────► skeleton (*_ske), MeshSet, materials, textures
        │
   MeshSet + chunks ───► meshes, bone indices and weights, LODs
        │
   figure model ───────► skeleton, skin, materials in 3ds Max
        │
   GD banks (anim) ────► clips (RAW, FRAME, DCT, VBR, CURV) → keys on the bones
```

Worth knowing:

- Encrypted files (`0x01CED100` / `0x03CED100` header) start at `0x22C`.
- Blocks can be raw, zlib, lz4, zstd or zstd with a dictionary. There is also a
  delta path for patches.
- `cas_01.cas` exists in almost every catalog, so every entry remembers which
  catalog it came from.
- Some MeshSets have an all-zero `chunkId`. Their buffers are inside the `.res`
  file, at the offset and size given by the first 8 bytes of `resMeta`.
- Bone indices with bit `0x8000` are procedural bones. They are resolved per
  mesh (see `LoeseProzeduraleBones` in `fbfigur.cpp`).
- Characters share `Characters/Rigs/Humanoids/Walrus_HumanMale` unless their
  folder has its own `*_ske` (see `fbauswahl::SkelettFuer`).
- Animations are assigned the way the game does it: from the hero or class
  specialization, through the animation state machine, down to the clip
  controllers (see `fbzuordnung`).

## Source map

| File | Purpose |
|---|---|
| `src/fbdatei.*` | File access with Unicode paths and 64-bit offsets |
| `src/fbcas.*` | Decryption, `cas.cat` catalog, block decompression |
| `src/fbdb.*` | DbObject, Frostbite's tree format (`layout.toc`, manifests) |
| `src/fbgame.*` | The game as a whole: paths, superbundles, patches |
| `src/fbbundle.*` | Reading one bundle (EBX, RES and chunk lists) |
| `src/fbindex.*` | Index over all bundles: name → SHA-1 → location |
| `src/fbebx.*` | EBX reader (objects with names) |
| `src/fbmeshset.*` | MeshSet reader: vertex declarations, sections, LODs |
| `src/fbteile.*` | Composite MeshSets, e.g. binding AT-AT parts to bones |
| `src/fbfigur.*` | Assembles one character: skeleton, meshes, bind pose |
| `src/fbauswahl.*` | The model list and skeleton lookup |
| `src/fbfahrzeug.*` | Vehicles: finding their MeshSets and skeletons |
| `src/fbmaterial.*`, `src/fbbeipack.*` | Which texture belongs to which mesh |
| `src/fbtextur.*` | Texture header, mip 0 decoding (BCn via bcdec), PNG output |
| `src/fbgesicht.*` | Face pose of a character |
| `src/fbgd.*`, `src/fbgdwerte.*` | GD banks (EA GenericData) holding the animations |
| `src/fbanim.*` | Animation clips: find, name and decode RAW, FRAME, DCT, VBR, CURV |
| `src/fbnetz.*` | The ANT asset graph in memory (links, conditions, DOF ids, slot names) |
| `src/fbkennung.*` | The file GUIDs of all EBX files, read once and cached (EBX files refer to each other by GUID) |
| `src/fbparallel.h` | A loop on several cores, with a memory limit |
| `src/fbzuordnung.*` | Assigning animations to a character like the game |
| `src/fbdump.*` | `.fbmodel` / `.fbanim` dump format (read and write) |
| `src/swbf2import_max.cpp` | Everything that talks to the 3ds Max SDK: nodes, Skin, materials, keys |
| `src/swbf2import_fenster.*` | Model window (Win32, no SDK calls) |
| `src/swbf2import_animfenster.*` | Animation window (Win32, no SDK calls) |
| `src/swbf2import_ui.h` | Shared drawing that follows the Max theme colors |
| `src/swbf2import_ablage.h` | Where the plugin stores files (`SWBF2IMPORT_ABLAGE` overrides it) |
| `src/swbf2import_dll.cpp`, `swbf2import.def` | DLL entry points, `LibVersion` etc. |
| `scripts/` | MacroScripts and the "EAfront Tool" menu (old and new menu system) |
| `tools/castool.cpp` and friends | Command-line research and test tools on the same readers |
| `tools/sdkstub/` | A stub of the Max SDK headers, for compiling without an SDK |
| `vendor/` | lz4, miniz, zstd (decompression only) and bcdec, see `vendor/HERKUNFT.md` |

## Rules for plugin code

The rules come from the Autodesk SDK docs and from bugs we hit in earlier
plugins:

- **Heap:** classes shared with Max derive from `MaxHeapOperators`. Don't write
  your own `operator new`. Use the `/MD` runtime everywhere, because debug and
  release runtimes have separate heaps.
- **No exceptions** may leave the plugin. Catch everything at the SDK boundary.
- **Threads:** the windows do their work (reading the game, building the index,
  decoding) on one worker thread that never calls the SDK. Nodes, bones and
  keys are created on the main thread only.
- **Keys:** `Control::SetValue` only creates a key while animating. Wrap it in
  `SuspendAnimate` + `AnimateOn`. Don't conjugate quaternions for
  `CTRL_ABSOLUTE`, but keep their sign continuous. `ClearKeys` must walk into
  sub-controllers.
- **Decimal comma:** 3ds Max sets the C runtime to the user's locale, so
  `printf("%f")` writes `1,000000` on a German Windows. Anything written to a
  file uses a forced decimal point (`MaxLocaleHandler` or `std::to_chars`).
  Readers accept both.
- **Parsers read untrusted files:** check every size and offset against the
  buffer before reading. The build uses `/guard:cf` and MSVC STL hardening.
- **Menus:** 3ds Max 2025+ uses the new menu system (`cuiRegisterMenus`,
  `scripts/EAfrontMenu_2025_2027.ms`). 2016–2024 uses the old MenuMan
  (`EAfrontMenu_2016_2024.ms`).
- **Package:** `PackageContents.xml` must sit directly in
  `ApplicationPlugins\SWBF2Import\`, not one level deeper.

## Testing

- `tools/fenster_probe.cpp` shows the real model window without Max and
  without the game.
- `castool --clipcheck`, `--skeletttest --alle`, `--meshprobe` and
  `--teilbones` check animations, skeletons and meshes against the game
  from the command line.
- The plugin writes a detailed log to `Downloads\Import swbf2.log`
  (`SWBF2IMPORT_PROTOKOLL` overrides the path).
- Version 1.43.0 was tested in 3ds Max 2025. The test imported one
  representative of every hero, all 97 vehicles and pilots, and every soldier
  class of each era and side, then loaded all of their animations.
- Version 1.44.0 fixes DCT-compressed clips (about 4,000 clips, for example
  Darth Vader's backwards run): they jumped every 8 frames because the
  decoder used half the weight for DCT coefficients 1-7. Checked with
  `castool --clipcheck` over all clips (the new "Blockgrenze" value is the
  step at block boundaries divided by the step inside a block, 1 = smooth)
  and in 3ds Max 2027.
- Version 1.45.0 fixes the soldier class entries in the animation window.
  "Soldier: Heavy" now lists its own LMG walk and run clips (`C_HM_Lmg_*`);
  before, it only showed the HeavyBlaster clips. "Soldier: Specialist" now
  lists the rifle walk and run clips: the game has no separate body set for
  sniper rifles, only hand poses per weapon. Assault and Specialist also list
  the rifle walk and run clips that have no class word in their names
  (`WalkFwdReady`, `WalkFwdLeft45Ready`, `WalkBwdReadyLeft45`,
  `Loco_Combat_Stand_*` and others). Before, these were only listed under
  "All characters".
- Version 1.46.0 fixes the key times of VBR clips. The `KeyTimeSize` bytes are
  alternating run lengths in frames: frames with a key, then frames without a
  key, and so on. Before, each byte was read as the gap to the next key, so
  the keys of 1,152 VBR clips sat on the wrong frames (276 of them ran past
  the clip end). Checked over every VBR clip with key times: the bytes at even
  positions add up to `NumKeys`, all bytes add up to `EndFrame` + 1. Rotation
  tracks with no data (all values near 0) are dropped, so those bones keep
  their rest pose. Two clips with a constant palette larger than 256 values
  that decoded to broken rotations are now reported as not decodable. In the
  animation window, Iden no longer takes the vehicle path of the Trident
  droid ("tr-iden-t") and gets the clips the game assigns to her again.
- Version 1.47.0 assigns Palpatine's clips through the game's own name for
  him (`emperor`) and adds a "Jetpack trooper" class entry, so all four
  jetpack characters list their clips.
- Version 1.48.0 decodes every animation clip in the game (22,046; before,
  45 failed and 33 banks were skipped):
  - Banks without the 36-byte header (they start with `00 00 00 02 GD.STRM`)
    and banks with a `GD.DATA` block are read. In `GD.DATA`, pointers count
    from the block start + 16.
  - Arrays of GD sub-structures use the C size of the struct as their stride:
    the class "size" field is its alignment. Before, every stride was rounded
    up to 8 bytes, which misread 4-byte structs such as `ChannelGroup`.
  - CURV clips (`CurveAnimationAsset`, 40 clips: dwarf spider droid, homing
    spider droid, SPHA-T, Trade Federation core ship legs, some faces) are
    decoded. Each DOF has 4 slots. Rotations are Euler angles in radians,
    R = Rz·Ry·Rx (Maya XYZ), and translations are in metres. Keys are frame
    numbers per channel group, and values are linearly interpolated to every
    frame. Checked against 4 skeletons: median error 0.00 degrees.
  - VBR clips with a constant palette of more than 256 values (38 clips, for
    example 21 General Grievous get-ups) are decoded. The exporter reverses
    the bytes of each block after its 3 header bytes. With 2-byte palette
    indices it placed every reversal exactly `palette size` bytes too early.
    The decoder now undoes the misplaced reversals and applies the correct
    ones. Compared with the RAW original of the same get-up: median 0.3
    degrees.
  - Every clip carries `TrimOffset` and `TrimmedDuration`, and the game plays
    only that range. 1,209 clips are trimmed by at least one frame at the
    start (up to 14.5) and 440 at the end. Before the trimmed range, the clip
    is often in a different pose. In `A_Vader_Jump_Fwd_01` the left hand turns
    151 degrees from frame 0 to frame 1. The animation window cuts clips to
    this range by default (*Game range* button), with interpolated boundary
    keys.
  - `castool --heldencheck` checks the animations of 20 heroes (3,737 clips):
    ground contact, jumps at the start and end, loop seams, bone stretch,
    additive flags, and whether chained clips fit together (Enter -> Loop ->
    Exit, StrikeN -> StrikeN+1, -> BackToIdle). Chains are compared at the
    clip end and at the best-matching key of the first clip, because combo
    strikes switch in the middle of a strike. The remaining differences
    (for example, the first frame of some strike clips) are in the game
    data, which the game covers by blending.
  - Tested in 3ds Max 2027.
- Version 1.49.0 finds characters and animations much faster. All results are
  identical to 1.48.0 (checksums over the index, the model list, all clips, all
  bone names, 3,675 decoded clips and the clip lists of 43 figures):
  - While the clip catalog is built, the links between the ANT assets are
    collected into a compact graph (`src/fbnetz.*`) and stored in
    `clips.fbclips` (cache version 5). The clip assignment and the bone names
    used to unpack the animation banks again and again (30 to 55 seconds for
    the first character of every session). They now use the graph and take
    about 0.1 to 0.3 seconds.
  - Banks, bundles and catalogs are read on several cores. A memory limit
    keeps the peak at about 1.2 GB while the clip catalog is built.
  - The vehicle list, texture counts and clip counts split each name once
    instead of once per vehicle or character.
  - Measured with a filled cache: model window 6.3 to 0.6 s, animation window
    5.4 to 0.8 s. Without a cache: 12.4 to 2.0 s and 12.0 to 4 s.
  - A damaged clip cache is rejected and rebuilt (tested with 520 damaged
    files).
  - The model import is faster too. The material search used to open every EBX
    file of all bundles involved, on every import, just to learn its GUID. The
    GUIDs are now read once (`src/fbkennung.*`) and cached. First import, before
    and after: Obi-Wan 43 to 86 s, now 8 s; Anakin 39 to 76 s, now 2.5 s; Yoda
    16 to 38 s, now 1.6 s; AT-ST 6 to 8 s, now 1.1 s. The memory peak fell from
    14 to 0.9 GB. Meshes, materials and pictures are identical.
  - The "1st person" button of the animation window works again (its control id
    was used twice).
  - Skin: Max measures the text width of all bone names after every added bone.
    `schnellkeys::SkinAnmelden` switches that off while the bones are registered
    and restores the setting afterwards.
