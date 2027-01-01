#!/usr/bin/env bash
# Packages the browser, after build-browser.sh:
#
#   symbian-webkit.sis          all of it: the browser, the engine and what puts
#                               the engine into the phone's own browser
#   symbian-webkit-engine.sis   the engine alone, for a phone whose own browser
#                               gets the library below by hand
#   BrowserEngine.zip           that library, sys\bin\BrowserEngine.dll
#
# The packages both have brwebkit.exe, so a phone takes one or the other.
# Their programs are compressed page by page, like the ones of the phone's
# firmware; COMPRESS= packages them as they are.
# SIS_CERTIFICATE and SIS_KEY select a PEM certificate and RSA signing key.
. "$(dirname "$0")/common.sh"
out=$WORK/sis
mkdir -p "$out"
version=$(package_version)
browser=$BROWSER_BUILD/e32
library=${FACADE_DLL:-$REPO/browser/facade/prebuilt/BrowserEngine.dll}
if [ -z "${FACADE_DLL:-}" ]; then python3 "$REPO/browser/facade/prebuilt/update.py" --check; fi

programs=$browser
if [ -n "${COMPRESS-1}" ]; then
  programs=$out/programs
  mkdir -p "$programs"
  "${HOST_CXX:-c++}" -std=c++20 -O2 -pthread "$REPO/scripts/e32-compress.cpp" -o "$out/e32-compress"
  for program in brwebkit wkbrowser brwebkitsetup; do
    cp "$browser/$program.exe" "$programs/"
    "$out/e32-compress" "$programs/$program.exe"
  done
fi

sign=()
if [ -n "${SIS_CERTIFICATE:-}" ] || [ -n "${SIS_KEY:-}" ]; then
  sign=(--certificate "${SIS_CERTIFICATE:?SIS_KEY needs SIS_CERTIFICATE}" --key "${SIS_KEY:?SIS_CERTIFICATE needs SIS_KEY}")
fi
# Symbian^3/Anna and Belle target device IDs.
common=(--vendor yeatse --version "$version" ${sign[@]+"${sign[@]}"}
  --platform 0x20022E6D=S60ProductID --platform 0x20032DE7=S60ProductID)

# Everything goes to C:. From the mass-memory drive (E:), a phone's loader
# rejects executables with more than about 12 MiB of code with KErrNoMemory.
engine=(
  --file "$programs/brwebkit.exe=c:\\sys\\bin\\brwebkit.exe"
  --file "$REPO/browser/engine/fonts.conf=c:\\resource\\brwebkit\\fonts.conf")
case "$ICU_DATA" in
  file) engine+=(--file "$ICU_DIR/install/share/icu/icudt70l.dat=c:\\resource\\brwebkit\\icudt70l.dat") ;;
  static) ;;
  *) echo "ICU_DATA must be file or static" >&2; exit 1 ;;
esac

files=(
  --file "$programs/wkbrowser.exe=c:\\sys\\bin\\wkbrowser.exe"
  --file "$browser/wkbrowser_reg.rsc=c:\\private\\10003a3f\\import\\apps\\wkbrowser_reg.rsc"
  --file "$browser/wkbrowser_aif.mif=c:\\resource\\apps\\wkbrowser_aif.mif"
  --file "$programs/brwebkitsetup.exe=c:\\sys\\bin\\brwebkitsetup.exe"
  # The installer refuses the name of a file in ROM; brwebkitsetup.exe does not.
  --file "$library=c:\\sys\\bin\\BrowserWebKit.dll"
  --file "$browser/wkbrowser.rsc=c:\\resource\\apps\\wkbrowser.rsc")
# Chinese as in Taiwan, Hong Kong and the PRC.
for language in 29 30 31; do
  files+=(--file "$browser/wkbrowser.r31=c:\\resource\\apps\\wkbrowser.r$language")
done
# Frame-rate benchmarks, opened from file:///C:/Data/WebKit/bench/index.html.
for page in "$REPO"/tests/benchmarks/*.html "$REPO"/tests/benchmarks/*.js; do
  files+=(--file "$page=c:\\data\\webkit\\bench\\$(basename "$page")")
done

python3 "$REPO/scripts/make-sis.py" --uid 0xE1A5C012 --name "WebKit for Symbian" \
  "${common[@]}" "${engine[@]}" "${files[@]}" --output "$out/symbian-webkit.sis"
python3 "$REPO/scripts/make-sis.py" --uid 0xE1A5C013 --name "WebKit engine for Symbian" \
  "${common[@]}" "${engine[@]}" --output "$out/symbian-webkit-engine.sis"
python3 - "$library" "$out/BrowserEngine.zip" <<'EOF'
import sys
import zipfile

entry = zipfile.ZipInfo("sys/bin/BrowserEngine.dll")
entry.compress_type = zipfile.ZIP_DEFLATED
with zipfile.ZipFile(sys.argv[2], "w") as archive:
    archive.writestr(entry, open(sys.argv[1], "rb").read())
EOF
ls -l "$out"/symbian-webkit.sis "$out"/symbian-webkit-engine.sis "$out"/BrowserEngine.zip
