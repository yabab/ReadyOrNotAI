# NeoAI

A rewrite of the AI in Ready or Not (built against v1.6.1).

## Layout
| Folder | Contents |
| --- | --- |
| `loader/` | `version.dll` proxy that loads our DLLs into the game |
| `mod/` | `NeoAI.dll`, the game integration |
| `core/` | engine-free decision logic (`include/neoai/core.h` is the contract) |
| `tests/` | unit tests for the core |
| `scripts/` | `build.ps1`, `install.ps1`, `uninstall.ps1`; `tests/run-all.ps1` runs every check ([TESTING](docs/TESTING.md)) |
| `docs/` | how the stock AI works, design notes |
| `research/`, `tools/` | game dumps and downloads, never committed |

## Build from source
You need the Steam version of Ready or Not v1.6.1, Git, Visual Studio 2026 or its Build Tools
with "Desktop development with C++", and CMake 4.2 or later on your `PATH`.

`NeoAI.dll` compiles against an SDK dumped from your own copy of the game, which is not in this
repository. A fresh clone therefore builds twice. Run these in PowerShell, with the game closed:

    git clone --recurse-submodules https://github.com/yabab/ReadyOrNotAI.git
    cd ReadyOrNotAI
    powershell -ExecutionPolicy Bypass -File scripts\build.ps1
    powershell -ExecutionPolicy Bypass -File scripts\install.ps1 -Dump

The first build succeeds but warns `No game SDK` and makes no `NeoAI.dll`. Now start the game and
wait at the main menu until `research\sdk\dumper.log` ends with `Unloaded [Dumper-7]`, then close
it and run:

    powershell -ExecutionPolicy Bypass -File scripts\build.ps1
    powershell -ExecutionPolicy Bypass -File scripts\install.ps1

If you have the released zip installed, first delete its `version.dll` from
`ReadyOrNot\Binaries\Win64`: `install.ps1` will not overwrite one it did not put there.

Windows Defender may flag your own build as well as the released one. If it does, add exclusions
for this repository's `build` folder and the game's `NeoAI` folder, which Defender then no longer
scans.

## Use
    git submodule update --init
    powershell -File scripts\build.ps1
    powershell -File scripts\install.ps1          # add -Dump to regenerate research\sdk
    powershell -File scripts\uninstall.ps1        # removes everything install added
    powershell -File scripts\package.ps1          # the zip for Nexus Mods, in out\nexus
    scripts\disable-neoai.cmd                     # stock game, mod and settings kept (double-click)
    scripts\enable-neoai.cmd                      # the mod again

`tools/` holds the UE4SS dev build (in `tools/ue4ss/extracted`, installed only by
`scripts\install.ps1 -Ue4ss`) and repak.

## License
NeoAI's own code is under the [MIT License](LICENSE). MinHook and Dumper-7 in `third_party/` are
separate projects, and anything dumped from the game belongs to its owners: the license covers
neither.
