#!/bin/sh
# gen-def.sh dll EXPORTS_TXT                    -- the module-definition file of eci.dll
# gen-def.sh implib EXPORTS_TXT NM OBJECT...    -- the one its import library is made from
#
# Both list the names of src/eci/exports.txt, one per line, in its order, and nothing else: the
# library exports exactly those 72 names undecorated. The DLL's file is the plain names. The import
# library's is the names callers link against: on a 32-bit build each is the symbol the compiler made
# of a __stdcall function, _name@N with N the bytes its arguments take, which is read from the
# objects (so a declaration that disagrees with the definition shows as a name with no symbol, and
# the build stops); with --kill-at the import then asks the DLL for the plain name. On 64 bits the
# symbol is the name itself.
set -eu
mode=${1:?usage: gen-def.sh dll|implib EXPORTS_TXT [NM OBJECT...]}
list=${2:?usage: gen-def.sh dll|implib EXPORTS_TXT [NM OBJECT...]}
shift 2
names=$(grep -v '^[[:space:]]*\(#\|$\)' "$list" | sed 's/[[:space:]].*//')
printf 'EXPORTS\n'
case $mode in
dll)
    for n in $names; do printf '    %s\n' "$n"; done ;;
implib)
    nm=${1:?need the nm to read the objects with}; shift
    syms=$("$nm" -g --defined-only "$@" | awk 'NF == 3 && $2 == "T" { print $3 }')
    for n in $names; do
        # A decorated symbol (i386) or the bare one (x86-64).
        hit=$(printf '%s\n' "$syms" | grep -x "_${n}@[0-9]*" || true)
        if [ -z "$hit" ]; then hit=$(printf '%s\n' "$syms" | grep -x "$n" || true); fi
        if [ -z "$hit" ]; then echo "gen-def.sh: no definition of $n in the objects" >&2; exit 1; fi
        case $hit in _*) hit=${hit#_} ;; esac
        printf '    %s\n' "$hit"
    done ;;
*)  echo "gen-def.sh: mode is dll or implib" >&2; exit 2 ;;
esac
