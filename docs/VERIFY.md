*In italiano: questa pagina spiega come controllare che i file di una versione siano quelli veri. Per installare non serve. Il controllo breve è il
passo C5 della [guida](INSTALLAZIONE.md#c5-facoltativo-controlla-che-il-file-sia-quello-vero).*

# How to verify a version

[Back to the README](../README.md)

Two things protect a version:

| What | Protected by | Who checks it |
|---|---|---|
| `dreamware.vpk` and `dreamware-update.vpk`, the files you install by hand | their SHA-256 fingerprints, written on the version page | you, with check 1 |
| The files of an update | `manifest.sig`, the signature of `manifest.txt`, which lists the size and SHA-256 of every file | the PSVITA, every time, before it changes anything; you too, with checks 2 and 3 |

The VPK files themselves are not covered by the signature. Check 3 connects the two: it compares the files inside the VPKs with the signed list.

The commands are for PowerShell on Windows. Download the files from the [latest version page](https://github.com/dreamware-app/dreamware/releases/latest) into one folder and open PowerShell there.

## 1. The fingerprints of the VPK files

```
Get-FileHash .\dreamware.vpk
Get-FileHash .\dreamware-update.vpk
```

Compare each result with the version page. Upper and lower case do not matter. On Linux or macOS use `sha256sum` or `shasum -a 256`.

If they differ, delete the file and download it again. If they still differ, do not install it and open an [issue](https://github.com/dreamware-app/dreamware/issues).

## 2. The signature

You need `openssl` (Git for Windows includes it), plus `manifest.txt` and `manifest.sig` from the version page. The public keys are in the [`chiavi/`](https://github.com/dreamware-app/dreamware/tree/main/chiavi)
folder of the repository ("chiavi" means keys): `ota-principale.pub.pem` is the main one, `ota-riserva.pub.pem` is the spare one, used only if the main one can no longer be
used. The PSVITA trusts these two and no others.

Take the key from the repository, not from the version page, and run:

```
openssl dgst -sha256 -verify ota-principale.pub.pem -signature manifest.sig manifest.txt
```

- `Verified OK`: the list was signed with that key and has not changed.
- `Verification failure`: try the spare key. If that fails too, do not use this version and open an issue.

If PowerShell does not find `openssl`, write its full path: `& "C:\Program Files\Git\mingw64\bin\openssl.exe" dgst ...`

## 3. The files inside the VPKs against the signed list

A VPK is a zip file. In the folder with the two VPKs, `manifest.txt` and `manifest.sig`, run:

```
mkdir check
Copy-Item manifest.txt, manifest.sig check
Copy-Item dreamware.vpk dreamware.zip
Copy-Item dreamware-update.vpk aggiorna.zip
Expand-Archive dreamware.zip check\dreamware
Expand-Archive aggiorna.zip check\aggiorna
Remove-Item -Recurse check\dreamware\sce_sys, check\dreamware\update, check\aggiorna\sce_sys
```

The folder names must be exactly `dreamware` and `aggiorna`: these are the names used in the list. The `sce_sys` folders (icons and app information) are not in the list, because
an update never changes them: for those only check 1 counts. The same goes for `update` inside `dreamware.vpk` (from version 1.2): it is a copy of Dreamware Update, which Dreamware installs by itself
if it is missing.

**By hand.** Each `file=` line in `manifest.txt` gives the app, the file name, the size in bytes and the SHA-256. Compare it with what you have:

```
Get-ChildItem check\dreamware, check\aggiorna -Recurse -File | Get-FileHash | Format-Table Hash, Path -Wrap
```

**With our tool.** `dwcli` repeats all the checks the PSVITA does, and compares every file. [Build it](BUILD.md#the-pc-program-and-the-tests) from the source code, then:

```
dwcli ota-verifica --dir check --pubblica
```

The last line must be `pronto da pubblicare` ("ready to publish"). Any problem gives a line that starts with `RIFIUTATO` ("refused") and the reason.

The fingerprint of a public key, the same value as the `chiave=` line in `manifest.txt`:

```
dwcli ota-chiave --pub ota-principale.pub.pem
```

## 4. Build it yourself

The same commit gives the same files in any folder and on any day, with the same compiler version. Build the version tag, then compare your files with the list:
[BUILD.md](BUILD.md#reproducible-builds).

## What the PSVITA checks by itself

Before it installs an update, Dreamware checks that:

- the signature of the list is valid, made with one of the two keys built into the program;
- the version is newer than the one installed, and meant for this software and this model;
- every file has the size and the SHA-256 written in the signed list, once after the download and again before it replaces anything.

If a check fails, nothing is changed.
