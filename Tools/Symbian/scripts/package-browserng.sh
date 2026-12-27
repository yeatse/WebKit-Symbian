#!/usr/bin/env bash
# Package the engine for the Nokia 808's own browser, after
# "ENGINE=1 build-browser.sh":
#   brwebkit.sis       the engine process and its resources
#   browserengine.zip  the DLLs that replace files of the ROM
#
# The installer refuses to put a file of the ROM's name in \sys\bin, so the
# archive has to be extracted to the root of C: with a file manager.
#
# FACADE_DLL  BrowserEngine.dll, built from browser/browserng/facade
# SSL_DLL     nnproject's ssl.dll with patches/nnproject-ssl-overlapping-send.patch
. "$(dirname "$0")/common.sh"
out=$WORK/sis
version=${SIS_VERSION:-0.1.0}
resource='c:\resource\brwebkit'
facade=${FACADE_DLL:?set FACADE_DLL to the built BrowserEngine.dll}
ssl=${SSL_DLL:?set SSL_DLL to the patched ssl.dll}
mkdir -p "$out"

python3 "$REPO/scripts/make-sis.py" \
  --uid 0xE1A5C013 --name "WebKit for the phone's browser" --vendor symbian-webkit \
  --version "$version" --output "$out/brwebkit.sis" \
  --platform 0x20022E6D=S60ProductID --platform 0x20032DE7=S60ProductID \
  --file "$BROWSER_BUILD-engine/e32/browser.exe=c:\\sys\\bin\\brwebkit.exe" \
  --file "$ICU_DIR/install/share/icu/icudt70l.dat=$resource\\icudt70l.dat" \
  --file "$REPO/browser/browserng/package/fonts.conf=$resource\\fonts.conf"

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/sys/bin"
cp "$facade" "$root/sys/bin/BrowserEngine.dll"
cp "$ssl" "$root/sys/bin/ssl.dll"
rm -f "$out/browserengine.zip"
(cd "$root" && zip -qrX "$out/browserengine.zip" sys)
ls -l "$out/brwebkit.sis" "$out/browserengine.zip"
