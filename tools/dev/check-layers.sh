#!/bin/sh
# check-layers.sh [BUILD_DIR] -- enforce the module include DAG defined in mk/layers.txt
# (and documented in docs/DESIGN.md).
#
# Only quoted includes are looked at: "dir/file.h" names a module of src/, "clarus.h" and "eci.h"
# the published headers; <...> is the C library and the platform.
# CLARUS_CHECK_ROOT, if set, names another directory to check in place of the checkout: the
# fixtures of tests/vectors/base/t_layers.sh are small trees this script must refuse.
set -eu
[ -z "${CLARUS_CHECK_ROOT:-}" ] || cd "$CLARUS_CHECK_ROOT"
rules=mk/layers.txt
fail=0
if [ ! -f "$rules" ]; then echo "check-layers: $rules, the include rule, is missing" >&2; exit 1; fi

allowed_for() {     # allowed_for KEY -> the words after "KEY :" in the rules; status 3 if no line
    awk -v d="$1" -F: '!/^#/ && NF >= 2 { k = $1; gsub(/[ \t]/, "", k);
                                          if (k == d) { print $2; found = 1 } }
                       END { if (!found) exit 3 }' "$rules"
}

includes_of() {     # includes_of FILE -> each quoted include, one to a line
    sed -n 's/^[[:space:]]*#[[:space:]]*include[[:space:]]*"\([^"]*\)".*/\1/p' "$1"
}

complain() { echo "check-layers: $1 includes \"$2\"" >&2; fail=1; }

# private_ok FILE INCLUDE OWN_DIR: a module's private header (<dir>/<name>_int.h) is included only
# from inside src/<dir>. (The module's own unit tests may include it too; they are not checked.)
private_ok() {
    case $2 in
        */*_int.h) [ "${2%%/*}" = "$3" ] || {
                       echo "check-layers: $1 includes \"$2\", which is private to src/${2%%/*}" >&2; fail=1; } ;;
    esac
}

# src/<dir>/*: own directory, plus what the rules allow.
for dir in src/*/; do
    d=$(basename "$dir")
    if ! allow=$(allowed_for "$d"); then
        echo "check-layers: src/$d has no line in $rules" >&2; fail=1; continue
    fi
    for f in "$dir"*.c "$dir"*.h; do
        [ -f "$f" ] || continue
        for inc in $(includes_of "$f"); do
            case $inc in */*) top=${inc%%/*} ;; *) top=$inc ;; esac
            ok=0
            [ "$top" = "$d" ] && ok=1
            for a in $allow; do [ "$a" = "$top" ] && ok=1; done
            [ $ok -eq 1 ] || complain "$f" "$inc"
            if { [ "$d" = eci ] || [ "$d" = api ]; } && [ "$inc" = engine/trace.h ]; then
                echo "check-layers: $f includes engine/trace.h (tools and tests only)" >&2; fail=1
            fi
            private_ok "$f" "$inc" "$d"
        done
    done
done

# lang/<dir>/src/*: what the rules allow, plus, by bare name and only by bare name, a header of
# the file's own directory or of a directory that shares its sources with the file's language.
# Which directories those are is what the build's include path is made from: LANG_SHARED_<tag> in
# lang/<tag>/module.mk (the Makefile compiles lang/<tag>/src with -Ilang/<d>/src for each). A
# shared directory (lang/en) has no module.mk and sees its own headers only.
shared_of() {       # shared_of DIR -> the words of LANG_SHARED_<DIR> in lang/<DIR>/module.mk
    [ -f "lang/$1/module.mk" ] || return 0
    sed -n "s/^[[:space:]]*LANG_SHARED_$1[[:space:]]*:*=[[:space:]]*\(.*\)\$/\1/p" "lang/$1/module.mk" | sed 's/#.*//'
}
if ! allow=$(allowed_for "lang/*"); then
    echo "check-layers: lang/* has no line in $rules" >&2; fail=1; allow=
fi
for f in lang/*/src/*.c lang/*/src/*.h; do
    [ -f "$f" ] || continue
    own=${f#lang/}; own=${own%%/*}
    for inc in $(includes_of "$f"); do
        case $inc in
            */*) top=${inc%%/*}; ok=0
                 for a in $allow; do [ "$a" = "$top" ] && ok=1; done ;;
            *)   ok=0
                 [ -f "lang/$own/src/$inc" ] && ok=1
                 for d in $(shared_of "$own"); do [ -f "lang/$d/src/$inc" ] && ok=1; done ;;
        esac
        [ $ok -eq 1 ] || complain "$f" "$inc"
        private_ok "$f" "$inc" ""
    done
done

# The programs and the interface tests: the one public header of their interface from include/
# (clarus.h for cli/ and tests/api/, eci.h for cli/eci/ and tests/eci/), plus headers of their own
# directory by bare name.
for f in cli/*.c cli/*.h tests/api/*.c tests/api/*.h cli/eci/*.c cli/eci/*.h tests/eci/*.c tests/eci/*.h; do
    [ -f "$f" ] || continue
    case $f in cli/eci/*|tests/eci/*) pub=eci.h ;; *) pub=clarus.h ;; esac
    own=${f%/*}
    for inc in $(includes_of "$f"); do
        [ "$inc" = "$pub" ] && continue
        case $inc in */*) ;; *) [ -f "$own/$inc" ] && continue ;; esac
        complain "$f" "$inc"
    done
done

[ $fail -eq 0 ] && echo "check-layers: ok"
exit $fail
