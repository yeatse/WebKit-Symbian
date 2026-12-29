#!/usr/bin/env python3
"""Lists ICU data unused by the Symbian browser/JSC, for icupkg --remove.

Usage: icu-filter.py LIST [LANG ...]

LIST is the output of `icupkg -l`. Charset converters WebKit does not open,
character names, transliterators, spell-out rules, spoof checking and legacy StringPrep data
are always dropped. Keep uts46.nrm: WTF URLParser uses ICU UTS #46 for domain
names, independently of the selected UI/Intl languages. With LANG arguments,
locale data for every other language is dropped as well, and the word
dictionaries of scripts that only such languages use; build-icu.sh then
rewrites each tree's res_index to match.
"""
import sys

TREES = ("", "brkitr/", "coll/", "curr/", "lang/", "region/", "unit/", "zone/")
# Lowercase items in the root tree that are tables rather than locales.
NOT_LOCALES = {"root", "pool", "res_index", "plurals", "metadata", "icustd", "icuver", "zoneinfo64"}

# What TextCodecICU.cpp and EncodingTables.cpp of PAL open, by the names ICU's
# aliases lead to, and the tables that windows-949 and windows-950 extend.
# Pages in an encoding without its converter are empty.
CONVERTERS = {name + ".cnv" for name in (
    "ibm-912_P100-1995", "ibm-914_P100-1995", "ibm-915_P100-1995", "iso-8859_10-1998",
    "ibm-921_P100-1995", "iso-8859_14-1998", "ibm-923_P100-1998", "ibm-878_P100-1996",
    "ibm-5346_P100-1998", "ibm-5347_P100-1998", "ibm-5350_P100-1998", "ibm-9448_X100-2005",
    "ibm-5354_P100-1998", "macos-0_2-10.2", "macos-6_2-10.4", "macos-7_3-10.2", "macos-29-10.2",
    "macos-35-10.2", "euc-jp-2007", "windows-949-2000", "ibm-1363_P11B-1998", "windows-950-2000",
    "ibm-1373_P100-2002", "gb18030")}

# Without its dictionary, ICU breaks a run of such text only at spaces.
DICTIONARIES = {"brkitr/burmesedict.dict": {"my"}, "brkitr/cjdict.dict": {"zh", "ja"},
                "brkitr/khmerdict.dict": {"km"}, "brkitr/laodict.dict": {"lo"},
                "brkitr/thaidict.dict": {"th"}}


def unused(name):
    return (name.endswith((".spp", ".cfu")) or name == "unames.icu"
            or name.endswith(".cnv") and name not in CONVERTERS or name.startswith(("translit/", "rbnf/")))


def locale_of(name):
    tree, _, base = name.rpartition("/")
    tree = tree + "/" if tree else ""
    if tree not in TREES or not base.endswith(".res"):
        return None, None
    locale = base[:-4]
    language = locale.split("_")[0]
    if locale in NOT_LOCALES or not (language.isalpha() and language.islower()):
        return None, None
    return tree, locale


def main():
    keep = set(sys.argv[2:])
    for name in (line.strip() for line in open(sys.argv[1])):
        if not name:
            continue
        if unused(name):
            print(name)
            continue
        if keep and not keep & DICTIONARIES.get(name, keep):
            print(name)
            continue
        tree, locale = locale_of(name)
        if tree is not None and keep and locale.split("_")[0] not in keep:
            print(name)


main()
