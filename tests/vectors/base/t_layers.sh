#!/bin/sh
# t_layers.sh BUILD_DIR -- tools/dev/check-layers.sh refuses invalid includes: an include of a
# header from a disallowed layer, another module's private header, or anything other than the
# public header of its interface or same-directory headers from a program or interface test
# (mk/layers.txt): clarus.h for cli/ and tests/api/, eci.h for cli/eci/ and tests/eci/.
#
# Each case creates a small temporary source tree and points the script at it via CLARUS_CHECK_ROOT.
set -u
top=$(pwd)
check="$top/tools/dev/check-layers.sh"
work=$(mktemp -d "${TMPDIR:-/tmp}/clarus-layers-test.XXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT
tab=$(printf '\t')
fails=0

src() {     # src FILE INCLUDE...: a source file that includes just those, each as "..." unless written <...>
    mkdir -p "$(dirname "$1")"
    f=$1; shift
    for inc in "$@"; do
        case $inc in "<"*) printf '#include %s\n' "$inc" ;; *) printf '#include "%s"\n' "$inc" ;; esac
    done > "$f"
    printf 'int placeholder_%s;\n' "$(basename "$f" | tr -c 'a-z0-9\n' '_')" >> "$f"
}
template() {    # base tree: five modules, two language directories, two programs, and two tests
    mkdir -p "$work/template/mk" "$work/template/include"
    cd "$work/template" || exit 1
    cat > mk/layers.txt <<'END'
# directory : may include from
base    : plat.h
seam    : base
engine  : base seam
# the layers that see the published headers
api     : clarus.h base engine
eci     : eci.h base engine
lang/*  : base seam
END
    src include/clarus.h
    src include/eci.h
    src src/base/base.h "<stdint.h>"
    src src/base/a.c base/base.h plat.h "<stdio.h>"
    src src/seam/s.h base/base.h
    src src/seam/s_int.h seam/s.h
    src src/seam/s.c seam/s.h seam/s_int.h base/base.h
    src src/engine/engine.h seam/s.h
    src src/engine/trace.h engine/engine.h
    src src/engine/e.c engine/engine.h engine/trace.h seam/s.h base/base.h
    src src/api/engine.c clarus.h base/base.h engine/engine.h
    src src/eci/api.c eci.h base/base.h engine/engine.h
    src lang/en/src/en.h base/base.h
    src lang/en/src/word.c en.h seam/s.h
    mkdir -p lang/xx
    printf '# xx shares the sources of en\nLANG_SHARED_xx := en   # and no other\n' > lang/xx/module.mk
    src lang/xx/src/xx.h en.h
    src lang/xx/src/lang_xx.c xx.h en.h base/base.h
    src cli/clarus.c clarus.h "<stdio.h>"
    src tests/api/table.h clarus.h
    src tests/api/t_a.c clarus.h table.h "<string.h>"
    src cli/eci/common.h eci.h
    src cli/eci/clarus-events.c eci.h common.h "<stdio.h>"
    src tests/eci/t_e.c eci.h "<string.h>"
    # What the check does not hold to any layer: unit tests and developer programs.
    src tests/unit/t_seam_x.c seam/s_int.h engine/trace.h eci.h clarus.h
    src tools/dev/clarus-thing.c engine/trace.h seam/s_int.h
    cd "$top" || exit 1
}
tree() {    # a new copy of that tree, to do one thing wrong in
    rm -rf "$work/t"; cp -R "$work/template" "$work/t"
    cd "$work/t" || exit 1
}
template
expect() {  # expect accept|refuse NAME [TEXT]: run the check on the tree; TEXT must be in its complaint
    out=$(CLARUS_CHECK_ROOT="$work/t" "$check" 2>&1); rc=$?
    cd "$top" || exit 1
    case $1 in
        accept) [ $rc -eq 0 ] || { echo "FAIL $2: a tree with nothing wrong was refused:"; echo "$out" | sed 's/^/    /'; fails=$((fails + 1)); } ;;
        refuse) if [ $rc -eq 0 ]; then echo "FAIL $2: accepted"; fails=$((fails + 1))
                elif [ -n "${3:-}" ] && ! printf '%s' "$out" | grep -q -F -- "$3"; then
                    echo "FAIL $2: refused, but not for the reason expected ('$3'):"; echo "$out" | sed 's/^/    /'
                    fails=$((fails + 1))
                fi ;;
    esac
}

# 0. nothing wrong
tree
expect accept "a tree with nothing wrong"

# 1. a module that includes from a layer above it or beside it, in a source or in a header
tree; src src/base/a.c base/base.h seam/s.h
expect refuse "the lowest layer includes the one above" 'src/base/a.c includes "seam/s.h"'
tree; src src/seam/s.h base/base.h engine/engine.h
expect refuse "a header includes from a layer above" 'src/seam/s.h includes "engine/engine.h"'
tree; src src/engine/e.c engine/engine.h eci.h
expect refuse "the core includes the published header" 'src/engine/e.c includes "eci.h"'
tree; src src/engine/e.c engine/engine.h clarus.h
expect refuse "the core includes the API's header" 'src/engine/e.c includes "clarus.h"'
tree; src src/api/engine.c clarus.h eci.h
expect refuse "the API's layer includes the ECI header" 'src/api/engine.c includes "eci.h"'
tree; src src/seam/s.c s.h
expect refuse "a module's own header by bare name" 'src/seam/s.c includes "s.h"'
tree; src src/seam/s.c ../engine/engine.h
expect refuse "a path that climbs out of the module" 'src/seam/s.c includes "../engine/engine.h"'
# ... however the directive is spaced.
tree; printf '  #   include   "seam/s.h"   /* indented */\n' >> src/base/a.c
expect refuse "an include with blanks in it" 'src/base/a.c includes "seam/s.h"'
tree; printf '%s#%sinclude%s"seam/s.h"\n' "$tab" "$tab" "$tab" >> src/base/a.c
expect refuse "an include with tabs in it" 'src/base/a.c includes "seam/s.h"'
tree; printf '#include"seam/s.h"\n' >> src/base/a.c
expect refuse "an include with no blank in it" 'src/base/a.c includes "seam/s.h"'

# 2. a directory of src/ the rule does not know
tree; src src/newmod/n.c base/base.h
expect refuse "a module with no line in the rule" "src/newmod has no line in mk/layers.txt"

# 3. another module's private header; the tracing header from the layer of the interface
tree; src src/engine/e.c engine/engine.h seam/s_int.h
expect refuse "another module's private header" 'src/engine/e.c includes "seam/s_int.h", which is private to src/seam'
tree; src src/eci/api.c eci.h engine/trace.h
expect refuse "the tracing header from the interface's layer" "src/eci/api.c includes engine/trace.h"
tree; src src/api/engine.c clarus.h engine/trace.h
expect refuse "the tracing header from the API's layer" "src/api/engine.c includes engine/trace.h"

# 4. a language: what the rule allows, and by bare name only what its directory has or shares
tree; src lang/xx/src/lang_xx.c xx.h engine/engine.h
expect refuse "a language that includes the engine" 'lang/xx/src/lang_xx.c includes "engine/engine.h"'
tree; printf '# shares nothing\n' > lang/xx/module.mk
expect refuse "a header of a directory the language does not share" 'lang/xx/src/lang_xx.c includes "en.h"'
tree; src lang/en/src/word.c en.h xx.h
expect refuse "a shared directory that includes a header of a language" 'lang/en/src/word.c includes "xx.h"'
tree; src lang/xx/src/lang_xx.c xx.h seam/s_int.h
expect refuse "a language that includes a private header" "which is private to src/seam"
tree; grep -v '^lang' mk/layers.txt > mk/layers.new; mv mk/layers.new mk/layers.txt
expect refuse "a rule with no line for the languages" "lang/* has no line in mk/layers.txt"

# 5. a program and an interface test see the published header of their interface and
#    same-directory headers only
tree; src cli/clarus.c clarus.h base/base.h
expect refuse "a program that includes a header of the core" 'cli/clarus.c includes "base/base.h"'
tree; src cli/clarus.c clarus.h eci.h
expect refuse "a program of the API that includes the ECI header" 'cli/clarus.c includes "eci.h"'
tree; src cli/eci/clarus-events.c eci.h clarus.h
expect refuse "an ECI program that includes the API's header" 'cli/eci/clarus-events.c includes "clarus.h"'
tree; src cli/eci/clarus-events.c eci.h engine/engine.h
expect refuse "an ECI program that includes a header of the core" 'cli/eci/clarus-events.c includes "engine/engine.h"'
tree; src tests/api/t_a.c clarus.h engine/engine.h
expect refuse "an interface test that includes a header of the core" 'tests/api/t_a.c includes "engine/engine.h"'
tree; src tests/api/t_a.c clarus.h eci.h
expect refuse "an API test that includes the ECI header" 'tests/api/t_a.c includes "eci.h"'
tree; src tests/eci/t_e.c eci.h clarus.h
expect refuse "an ECI test that includes the API's header" 'tests/eci/t_e.c includes "clarus.h"'
tree; src tests/api/t_a.c clarus.h ../unit/test.h
expect refuse "an interface test that includes the unit tests' harness" 'tests/api/t_a.c includes "../unit/test.h"'
tree; src tests/api/t_a.c clarus.h missing.h
expect refuse "an interface test that includes a header its directory lacks" 'tests/api/t_a.c includes "missing.h"'
tree; src tests/api/table.h clarus.h base/base.h
expect refuse "a header of the interface tests that includes the core" 'tests/api/table.h includes "base/base.h"'
tree; src cli/clarus.c clarus.h table.h; src cli/table.h clarus.h
expect accept "a program that includes a header of its own directory"
tree; src cli/eci/clarus-events.c eci.h ../table.h
expect refuse "an ECI program that includes a header of cli/" 'cli/eci/clarus-events.c includes "../table.h"'
tree; src cli/clarus.c clarus.h missing.h
expect refuse "a program that includes a header its directory lacks" 'cli/clarus.c includes "missing.h"'
tree; src cli/clarus.c clarus.h table.h; src cli/table.h clarus.h base/base.h
expect refuse "a header of the programs that includes the core" 'cli/table.h includes "base/base.h"'

# 6. no rule at all
tree; rm mk/layers.txt
expect refuse "a tree with no rule" "mk/layers.txt"

if [ $fails -ne 0 ]; then echo "$fails case(s) failed"; exit 1; fi
echo "check-layers refuses each of its fixtures and accepts a clean tree"
exit 0
