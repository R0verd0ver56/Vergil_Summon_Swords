# Vergil's Summoned Swords (SKSE plugin)

Source of `SummonedSwords.dll`, the SKSE plugin of
[Vergil's Summoned Swords](https://www.nexusmods.com/skyrimspecialedition/mods/99230) on Nexus Mods.
The plugin implements every technique, hit and trick of the mod natively (no Papyrus scripts).

The DLL alone does nothing: it looks up forms in `SummonSwords.esp`, which ships with the Nexus release
together with the meshes, sounds, textures and `SummonSwords.ini`.

## Runtime requirements
- Skyrim Anniversary Edition 1.7.x (built and tested on 1.7.104). 1.6.x and SE 1.5.97 are not supported; ports welcome
  (see [Porting](#porting)).
- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [True Directional Movement](https://www.nexusmods.com/skyrimspecialedition/mods/51614) (lock-on target)
- [SKSE Menu Framework](https://www.nexusmods.com/skyrimspecialedition/mods/120352) (in-game settings and input pages)

## Building
Requirements:
- [XMake](https://xmake.io) 3.0.0+
- MSVC with C++23 support (Visual Studio 2022 17.x or newer)

```bat
git clone --recurse-submodules <this repository's URL>
cd <repository folder>
xmake f -m releasedbg -y
xmake
```

The DLL and PDB end up in `build\windows\x64\releasedbg\`.
If the environment variable `XSE_TES5_MODS_PATH` points to a mod manager's `mods` folder, `xmake install`
copies them into the mod folder `Vergil's Summoned Swords` there (another name: `xmake f --mod_name="<name>"`).

## Layout
| File | Contents |
|---|---|
| `src/main.cpp` | SKSE entry point, messaging |
| `src/settings.cpp` | reads/writes `SummonSwords.ini`, applies values to forms, input bindings |
| `src/menu.cpp` | SKSE Menu Framework pages (Settings, Inputs) |
| `src/input.cpp` | input sink, technique selection, trick flag abilities |
| `src/swords.cpp` | all techniques: summoning, firing, hits, stuck swords, tricks |
| `src/tdm.cpp` | True Directional Movement API (lock-on target) |
| `src/API/` | third-party API headers (SKSE Menu Framework, True Directional Movement) |
| `lib/commonlibsse` | [libxse CommonLibSSE](https://github.com/libxse/commonlibsse) (submodule) |

## Porting
The plugin is built against [libxse CommonLibSSE](https://github.com/libxse/commonlibsse), which uses the 1.7.x struct layouts only.
SKSE for 1.6.x would load the DLL (it uses Address Library), but members that moved in 1.7 would be read from the wrong place.
- 1.6.1170: build against a CommonLib that targets it (an older libxse commit, or
  [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG), which handles SE/AE/VR at runtime; with NG, replace the
  libxse-specific `REX::` logging and Win32 calls).
- SE 1.5.97: CommonLibSSE-NG only; every engine function and hook used needs an SE equivalent.

## License
GPL-3.0 with the modding exceptions in [`EXCEPTIONS`](EXCEPTIONS) (from the libxse plugin template).
The headers in `src/API/` belong to their authors and are under their own terms.
