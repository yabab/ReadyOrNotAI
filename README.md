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
