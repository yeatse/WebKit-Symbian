#!/usr/bin/env bash
# Package the engine for the Nokia 808, after "ENGINE=1 build-browser.sh", with
# the phone's own browser around it:
#
# integrated, in the browser of the ROM
#   brwebkit.sis       the engine process and its resources
#   browserengine.zip  the DLL that replaces the ROM's. The installer refuses to
#                      put a file of the ROM's name in \sys\bin, so extract the
#                      archive to the root of C: with a file manager.
# standalone, in a copy of that browser that is a program of its own
#   wkbrowser.sis      everything; the phone's browser stays as it is
#
# FACADE_DLL  BrowserEngine.dll, built from browser/browserng/facade
# ROM_DRIVE   the phone's Z: drive, from which the standalone package takes the
#             browser; without it, there is only the integrated one. The result
#             contains the phone's software: it is for the owner of the ROM.
. "$(dirname "$0")/common.sh"
out=$WORK/sis
version=${SIS_VERSION:-0.1.0}
facade=${FACADE_DLL:?set FACADE_DLL to the built BrowserEngine.dll}
engine=$BROWSER_BUILD-engine/e32/browser.exe
icu=$ICU_DIR/install/share/icu/icudt70l.dat
package=$REPO/browser/browserng/package
mkdir -p "$out"
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT

make_sis() {
  python3 "$REPO/scripts/make-sis.py" --vendor symbian-webkit --version "$version" \
    --platform 0x20022E6D=S60ProductID --platform 0x20032DE7=S60ProductID "$@"
}

integrated() {
  local resource='c:\resource\brwebkit'
  make_sis --uid 0xE1A5C013 --name "WebKit for the phone's browser" --output "$out/brwebkit.sis" \
    --file "$engine=c:\\sys\\bin\\brwebkit.exe" \
    --file "$icu=$resource\\icudt70l.dat" \
    --file "$package/fonts.conf=$resource\\fonts.conf"
  mkdir -p "$root/sys/bin"
  cp "$facade" "$root/sys/bin/BrowserEngine.dll"
  rm -f "$out/browserengine.zip"
  (cd "$root" && zip -qrX "$out/browserengine.zip" sys)
}

standalone() {
  local source=$REPO/browser/browserng/standalone shell=$root/shell resource='c:\resource\wkbrowserengine'
  python3 "$source/make-shell.py" "$ROM_DRIVE" "$shell"
  python3 "$REPO/scripts/e32_identity.py" "$engine" 0xE1A5C005 "$shell/wkbrowserengine.exe"
  sed 's/E1A5C003/E1A5C005/' "$package/fonts.conf" > "$shell/fonts.conf"
  python3 "$REPO/scripts/make-mif.py" "$shell/wkbrowser_aif.mif" "$source/wkbrowser_aif.svg"
  for name in wkbrowser_reg wkbrowser_loc; do
    "$SDK/bin/clang" -E -P -x c -I "$SDK/include/platform" -I "$SDK/include/native" \
      "$source/$name.rss" -o "$shell/$name.rpp"
    "$SDK/bin/rcomp" -u "-s$shell/$name.rpp" "-o$shell/$name.rsc" "-h$shell/$name.rsg"
  done
  make_sis --uid 0xE1A5C014 --name "WebKit Browser" --output "$out/wkbrowser.sis" \
    --file "$shell/wkbrowser.exe=c:\\sys\\bin\\wkbrowser.exe" \
    --file "$facade=c:\\sys\\bin\\BrowserWebKit.dll" \
    --file "$shell/wkbrowserengine.exe=c:\\sys\\bin\\wkbrowserengine.exe" \
    --file "$icu=$resource\\icudt70l.dat" \
    --file "$shell/fonts.conf=$resource\\fonts.conf" \
    --file "$shell/wkbrowser_loc.rsc=c:\\resource\\apps\\wkbrowser_loc.rsc" \
    --file "$shell/wkbrowser_aif.mif=c:\\resource\\apps\\wkbrowser_aif.mif" \
    --file "$shell/e1a5c004_360x640_v1.mbm=c:\\resource\\splashscreen\\e1a5c004_360x640_v1.mbm" \
    --file "$shell/e1a5c004_640x360_v1.mbm=c:\\resource\\splashscreen\\e1a5c004_640x360_v1.mbm" \
    --file "$shell/e1a5c004.txt=c:\\private\\10202be9\\e1a5c004.txt" \
    --file "$shell/wkbrowser_reg.rsc=c:\\private\\10003a3f\\import\\apps\\wkbrowser_reg.rsc"
}

integrated &
pid=$!
if [ -n "${ROM_DRIVE:-}" ]; then
  standalone
fi
wait $pid
ls -l "$out"
