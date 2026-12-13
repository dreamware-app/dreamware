#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Compila core + dwcli + test sul PC (MSYS2 UCRT64) ed esegue i test.
# Uso (da PowerShell):
#   $env:MSYSTEM='UCRT64'; & C:\msys64\usr\bin\bash.exe -l "<progetto>/scripts/build-pc.sh"
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH=/ucrt64/bin:$PATH
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
