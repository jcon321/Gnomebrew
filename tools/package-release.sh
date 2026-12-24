#!/usr/bin/env bash
# Package the Windows build for a GitHub release: dist/Gnomebrew-<version>-win64.zip with
# Gnomebrew.exe, release/README.txt and the bundled libraries' licenses, and a .sha256 next to it.
# Run after the Windows build (tools/cross-check-windows.sh, or the release workflow's).
#
#   tools/package-release.sh v0.1 [BUILD_DIR]      (BUILD_DIR: build-win)
#
# Checks first that Gnomebrew.exe loads nothing but Windows' own DLLs (it's linked statically), so
# a release can't need a DLL the zip doesn't have.
set -euo pipefail
cd "$(dirname "$0")/.."
version="${1:?usage: $0 VERSION [BUILD_DIR]}"
build="${2:-build-win}"
exe="$build/Gnomebrew.exe"
[[ -f "$exe" ]] || { echo "No $exe: build first" >&2; exit 1; }

objdump="$(ls -d ../toolchains/llvm-mingw-*/bin 2>/dev/null | tail -n1)/llvm-objdump"
[[ -x "$objdump" ]] || objdump="${LLVM_MINGW_ROOT:-}/bin/llvm-objdump"
if [[ -x "$objdump" ]]; then
	system='^(api-ms-win-.*|kernel32|user32|gdi32|shell32|ole32|oleaut32|advapi32|ws2_32|winmm|d3d11|dxgi|bcrypt|winhttp|uuid|comdlg32|comctl32|shlwapi|dbghelp|version|crypt32|secur32|iphlpapi|userenv|ntdll)\.dll$'
	extra="$("$objdump" -p "$exe" | awk '/DLL Name/ {print tolower($3)}' | grep -Ev "$system" || true)"
	if [[ -n "$extra" ]]; then
		echo "Gnomebrew.exe needs DLLs that aren't Windows' own: $extra" >&2
		exit 1
	fi
	echo "imports: Windows' own DLLs only"
else
	echo "warning: no llvm-objdump; Gnomebrew.exe's imports aren't checked" >&2
fi

name="Gnomebrew-$version-win64"
stage="dist/$name"
rm -rf "$stage" "dist/$name.zip"
mkdir -p "$stage/LICENSES"
cp "$exe" "$stage/Gnomebrew.exe"
sed 's/$/\r/' LICENSE > "$stage/LICENSE.txt"
sed "s/@VERSION@/$version/" release/README.txt | sed 's/$/\r/' > "$stage/README.txt"
cp third_party/freetype/FTL.TXT "$stage/LICENSES/FreeType-FTL.txt"
cp third_party/detour/License.txt "$stage/LICENSES/Detour-LICENSE.txt"
cp third_party/minimp3/LICENSE "$stage/LICENSES/minimp3-LICENSE.txt"
cp third_party/tinysoundfont/LICENSE "$stage/LICENSES/TinySoundFont-LICENSE.txt"
cat > "$stage/LICENSES/rdplib-LICENSE.txt" <<'EOF'
rdplib (third_party/rdplib: the recovered EQ RDP transport, from EQMacEmu's server/submodules/rdplib)

Copyright (c) 2026 solar
SPDX-License-Identifier: MIT

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
associated documentation files (the "Software"), to deal in the Software without restriction,
including without limitation the rights to use, copy, modify, merge, publish, distribute,
sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or
substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
EOF
cat > "$stage/LICENSES/README.txt" <<'EOF'
Gnomebrew itself: GPL-3.0-or-later (LICENSE.txt, one folder up).

Libraries built into Gnomebrew.exe:
- Detour, from Recast Navigation (the bots' routes): the zlib license (Detour-LICENSE.txt).
- FreeType 2.14.2 (text): the FreeType License (FreeType-FTL.txt). Portions of this software are
  copyright (c) The FreeType Project (www.freetype.org). All rights reserved.
- minimp3 (MP3 sounds): CC0 (minimp3-LICENSE.txt)
- TinySoundFont (the SoundFont music synth): MIT (TinySoundFont-LICENSE.txt)
- rdplib (the EQ network protocol): MIT (rdplib-LICENSE.txt)
EOF

if command -v zip >/dev/null; then
	(cd dist && zip -qr9 "$name.zip" "$name")
else
	(cd dist && python3 -m zipfile -c "$name.zip" "$name")
fi
(cd dist && sha256sum "$name.zip" > "$name.zip.sha256")
rm -rf "$stage"
echo "dist/$name.zip ($(stat -c %s "dist/$name.zip") bytes)"
cat "dist/$name.zip.sha256"
