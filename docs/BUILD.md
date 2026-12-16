*In italiano: questa pagina spiega come compilare Dreamware dai sorgenti. Per giocare non serve: i file pronti sono nella
[pagina dell'ultima versione](https://github.com/dreamware-app/dreamware/releases/latest).*

# How to build Dreamware

[Back to the README](../README.md)

Code comments, script messages and tool output are in Italian. The scripts are written for Windows with PowerShell.

## What you need

| Tool | Where the scripts look for it | What to install |
|---|---|---|
| Git | in the PATH | any recent version |
| [MSYS2](https://www.msys2.org) | `C:\msys64` | in the UCRT64 shell: `pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-mbedtls` |
| [Node.js](https://nodejs.org), optional | in the PATH | any recent version. It checks the images of the two bubbles and makes the copy of Dreamware Update that travels inside Dreamware's package (`update/`); without it the build only gives a warning, the copy is missing and you install both packages by hand |
| [VitaSDK](https://vitasdk.org), only for the PSVITA apps | `C:\dev\vitasdk`, or the folder in `VITASDK` | with `vdpm`: `opus taihen libvita2d` and what they depend on (FreeType, libpng, libjpeg-turbo, zlib, bzip2). Mbed TLS is built by the scripts, see below |

The published versions are built with VitaSDK 2026.08.1 (GCC 15.2.0).

Clone with the full history and the tags: the scripts use the date of the last commit and the version tags.

```
git clone https://github.com/dreamware-app/dreamware dreamware
cd dreamware
```

## The PC program and the tests

```
$env:MSYSTEM='UCRT64'; & C:\msys64\usr\bin\bash.exe -l "$PWD/scripts/build-pc.sh"
```

This builds the shared library, the command line program `dwcli` and the tests, then runs the tests. They must all pass. It does not need a PSVITA or a PS5.

To use `dwcli`:

```
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
.\build\pc\dwcli.exe
```

Without arguments it prints its commands.

## The two PSVITA apps

```
powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1
powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1 -Pubblica
```

| Build | Folder | What it is |
|---|---|---|
| no options | `build-vita` | development: includes the test tools and the test key |
| `-Pubblica` | `build-vita-pubblica` | public: the same as the published versions |

The first build also prepares Mbed TLS 3.6.8 in `build-mbedtls` (`scripts/mbedtls.ps1`): it downloads the authors' archive
(5.6 MB, the SHA-256 is checked), applies the small PSVITA changes in `third_party/mbedtls` and builds it. VitaSDK comes with 3.6.5,
which the apps no longer use. Without internet, put `mbedtls-3.6.8.tar.bz2` in `build-mbedtls` first.

The packages are in the `vita` folder inside the build folder: `dwclient.vpk` is Dreamware (`DRMW00001`), `dwaggiorna.vpk` is Dreamware Update (`DRMW00002`). On the version page they
are called `dreamware.vpk` and `dreamware-update.vpk`.

Optional: copy `locale.esempio.txt` to `locale.txt` and write the address of your PSVITA and your own test repository there. The development scripts read it and Git ignores it.

**Keep development builds on your own console.** They accept commands from the network without a password and trust a test key.

**Your own build and the official updates:** a public build trusts the keys in `chiavi/`, so it installs the official updates over your changes. To publish updates of your own version, use your own
keys and your own address.

## The two plugins

`plugins/dwps` (PS button) and `plugins/dwboot` (automatic start) are built with the apps and end up inside Dreamware's package. Every version of a plugin has a number and a fingerprint in
`plugins/impronte.txt`. If you change a plugin, raise its number and add a line: `scripts/controlla-plugin.ps1` checks this at every build. With another version of VitaSDK the fingerprints differ even
if the source code is the same: the public build stops and says so.

## Reproducible builds

The same commit gives the same files in any folder and on any day, as long as VitaSDK is the same version. To check a published version:

1. Move to its tag: `git checkout vX.Y`.
2. Run the public build.
3. Run `powershell -ExecutionPolicy Bypass -File scripts\rilascio.ps1 -Pubblica`. It puts the files of the two apps in `build-vita-pubblica\rilascio`.
4. Copy `manifest.txt` and `manifest.sig` from the version page into that folder.
5. Run `.\build\pc\dwcli.exe ota-verifica --dir build-vita-pubblica\rilascio --pubblica`. The last line must be `pronto da pubblicare` ("ready to publish").

The two VPK files come out identical too: every file in them carries the date of the commit. If only the packages differ, compare the files inside: another version of Windows can compress them differently.

If you downloaded the source code as a zip, without Git, give the date of the tag in Unix seconds: `-SourceDateEpoch 1234567890`.

## What is where

| Folder | Content |
|---|---|
| `core/` | portable library: Remote Play protocol, PSN, updates; with its tests |
| `pc/` | `dwcli`, the command line program |
| `vita/common`, `vita/client`, `vita/aggiorna` | shared PSVITA code, Dreamware, Dreamware Update |
| `plugins/` | the two plugins |
| `third_party/` | code and data by others, each with its license |
| `chiavi/` | public keys for the updates |
| `scripts/` | build and release scripts |

The design is described in [ARCHITETTURA.md](ARCHITETTURA.md), in Italian. Licenses: [LICENSE](../LICENSE) and [THIRD_PARTY.md](../THIRD_PARTY.md).
