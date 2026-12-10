#!/bin/sh
# t_exports.sh BUILD_DIR -- tools/dev/check-exports.sh refuses a shared library that exports extra
# or missing symbols, a list not matching the ABI export count, or a missing/wrong soname.
#
# Each case builds a small shared library in a temporary directory from synthetic symbols using
# tools/dev/gen-map.sh and points the check at it via CLARUS_CHECK_ROOT.
set -u
top=$(pwd)
check="$top/tools/dev/check-exports.sh"
genmap="$top/tools/dev/gen-map.sh"
work=$(mktemp -d "${TMPDIR:-/tmp}/clarus-exports-test.XXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT
fails=0
cc=${CC:-cc}
# On an Apple host the library is libeci.1.dylib and what callers load it by is its install name
# (mk/host-darwin.mk); a soname libeci.so.N of the cases below is the install name
# @rpath/libeci.N.dylib there.
if [ "$(uname -s)" = Darwin ]; then
    darwin=1; libfile=libeci.1.dylib; noname="has no install name @rpath/libeci.1.dylib"
else
    darwin=; libfile=libeci.so.1; noname="has no soname libeci.so.1"
fi

names() {   # names FIRST LAST: made-up names, one a line
    i=$1
    while [ "$i" -le "$2" ]; do printf 'madeUp%02d\n' "$i"; i=$((i + 1)); done
}
tree() {    # a new tree whose list is the names FIRST to LAST (default: the 72)
    rm -rf "$work/t"; mkdir -p "$work/t/src/eci" "$work/t/b"
    cd "$work/t" || exit 1
    {   printf '# the exported names, one a line\n\n'
        names "${1:-1}" "${2:-72}"
        printf '\n   \n# the end\n'
    } > src/eci/exports.txt
}
library() { # library SONAME FIRST LAST [MAP]: b/libeci.so.1 defining the names FIRST to LAST, with
            # SONAME (none if empty), exporting what the list says (or what the list MAP says).
            # It defines one global function more, which no list has: the engine behind the names.
    names "$2" "$3" | sed 's/.*/int &(void); int &(void) { return 0; }/' > lib.c
    printf 'int notPublished(void); int notPublished(void) { return 1; }\n' >> lib.c
    if [ -n "$darwin" ]; then
        # ld64 refuses to export a name the library does not define, where GNU ld lets it be:
        # the list given to it is cut to the names lib.c defines.
        names "$2" "$3" > lib.def
        sed -e '/^[[:space:]]*$/d' -e '/^#/d' "${4:-src/eci/exports.txt}" | grep -x -F -f lib.def | sed 's/^/_/' > lib.exp
        inst=${1:+@rpath/libeci.${1#libeci.so.}.dylib}
        set -- "$cc" -dynamiclib ${inst:+-install_name "$inst"} -Wl,-exported_symbols_list,lib.exp -o "b/$libfile" lib.c
    else
        "$genmap" "${4:-src/eci/exports.txt}" > lib.map
        # shellcheck disable=SC2086
        set -- "$cc" -shared -fPIC ${1:+-Wl,-soname,$1} -Wl,--version-script=lib.map -o "b/$libfile" lib.c
    fi
    if ! "$@" > cc.log 2>&1; then
        echo "FAIL the fixture: $cc would not make a library:"; sed 's/^/    /' cc.log; fails=$((fails + 1))
    fi
}
expect() {  # expect accept|refuse NAME [TEXT]: run the check on the tree; TEXT must be in its complaint
    out=$(CLARUS_CHECK_ROOT="$work/t" "$check" b 2>&1); rc=$?
    cd "$top" || exit 1
    case $1 in
        accept) [ $rc -eq 0 ] || { echo "FAIL $2: a library with nothing wrong was refused:"; echo "$out" | sed 's/^/    /'; fails=$((fails + 1)); } ;;
        refuse) if [ $rc -eq 0 ]; then echo "FAIL $2: accepted"; fails=$((fails + 1))
                elif [ -n "${3:-}" ] && ! printf '%s' "$out" | grep -q -F -- "$3"; then
                    echo "FAIL $2: refused, but not for the reason expected ('$3'):"; echo "$out" | sed 's/^/    /'
                    fails=$((fails + 1))
                fi ;;
    esac
}

# 0. nothing wrong: the 72 names of the list and no other, under the soname. (The library holds
#    one global function more; the version script keeps whatever the list does not name local,
#    which is the half of this the build does.)
tree; library libeci.so.1 1 72
expect accept "a library with nothing wrong"
# ... and the build directory may be named from anywhere.
tree; library libeci.so.1 1 72
out=$(CLARUS_CHECK_ROOT="$work/t" "$check" "$work/t/b" 2>&1) || { echo "FAIL a build directory named in full: $out"; fails=$((fails + 1)); }
cd "$top" || exit 1

# 1. a name too many: the library exports what the list does not have
tree; names 1 73 > more.txt; library libeci.so.1 1 73 more.txt
expect refuse "a library that exports a name too many" "> madeUp73"

# 2. a name too few: the list has what the library does not export
tree; library libeci.so.1 1 71
expect refuse "a library that lacks a name" "< madeUp72"
tree; names 2 72 > fewer.txt; library libeci.so.1 1 72 fewer.txt
expect refuse "a library that keeps a name to itself" "< madeUp01"

# 3. a list that is not of 72 names, whatever the library does
tree 1 71; library libeci.so.1 1 71
expect refuse "a list of 71 names" "lists 71 names, not 72"
tree 1 73; library libeci.so.1 1 73
expect refuse "a list of 73 names" "lists 73 names, not 72"
tree 1 71; names 71 71 >> src/eci/exports.txt; library libeci.so.1 1 71
expect refuse "a list of 72 lines, one name twice" "lists 71 names, not 72"

# 4. the soname callers load the library by
tree; library libeci.so.2 1 72
expect refuse "a library with another soname" "$noname"
tree; library libeci.so.10 1 72
expect refuse "a library whose soname only begins as it should" "$noname"
tree; library "" 1 72
expect refuse "a library with no soname" "$noname"

# 5. nothing to look at
tree
expect refuse "no library" "there is no b/$libfile"
tree; library libeci.so.1 1 72; rm src/eci/exports.txt
expect refuse "no list" "src/eci/exports.txt"

if [ $fails -ne 0 ]; then echo "$fails case(s) failed"; exit 1; fi
echo "check-exports refuses each of its fixtures and accepts a library with nothing wrong"
exit 0
