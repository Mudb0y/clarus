#!/bin/sh
# t_backend.sh BUILD_DIR -- test clarus-datac backend pluggability and authored dict provenance rules.
#
# Rebuilds clarus-datac from a temporary copy of Makefile, tools/, and src/ under the build directory
# with a standalone mock backend tools/datac/kind_dict.c for `dict`, verifying automatic backend
# discovery, section compilation, dump output, and citation provenance checks for authored dict
# files.
set -u
B=${1:?usage: t_backend.sh BUILD_DIR}
T=$B/tests/tmp/pack-backend
R=$T/root
tab=$(printf '\t')
fail=0
n=0
rm -rf "$T"
mkdir -p "$T/tree/tools" "$R/notices/cite"

# ---- the copy, and the back end dropped into it ---------------------------------------------------------
cp Makefile "$T/tree/"
cp -R mk src "$T/tree/"
cp -R tools/datac tools/dev "$T/tree/tools/"
cat > "$T/tree/tools/datac/kind_dict.c" <<'EOF'
/* A stand-in back end for the kind `dict`, written by tests/vectors/pack/t_backend.sh: every
   line "KEY<tab>TRANSLATION[<tab>cite:<key>]" is an entry, and the section "dict/main" is the
   entries as text. It uses nothing but tools/datac/datac.h, as a back end of another package
   would. */
#include <stdio.h>
#include <string.h>

#include "datac.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    size_t cap = 1, len = 0;
    char *text;

    for (int i = 0; i < nfile; i++)
        for (int j = 0; j < file[i]->nline; j++)
            cap += file[i]->line[j].len + 2;
    text = clarus_datac_alloc(dc, cap);
    for (int i = 0; i < nfile; i++)
        for (int j = 0; j < file[i]->nline; j++) {
            clarus_datac_line *l = &file[i]->line[j];
            char *fld[4];
            int nf;

            if (strchr(l->text, '\t') == NULL)
                continue;                       /* by the published format, not an entry */
            nf = clarus_datac_split(l->text, fld, 4);
            if (nf < 2 || nf > 3) {
                clarus_datac_error(dc, file[i], l->no, "an entry is a key, a translation and perhaps a citation");
                continue;
            }
            if (clarus_datac_need_cite(dc, file[i], l->no, nf == 3 ? fld[2] : NULL) != 0)
                continue;
            len += (size_t)sprintf(text + len, "%s=%s\n", fld[0], fld[1]);
        }
    if (clarus_datac_errors(dc) != errors)
        return -1;
    return clarus_datac_emit(dc, "dict/main", text, len, 0, 7);
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, "dict/main");

    (void)arg;
    if (d != NULL)
        fwrite(clarus_pack_data(p, d), 1, d->size, stdout);
}

const clarus_datac_kind clarus_datac_kind_dict = { "dict", CLARUS_DP_WORDS, compile, dump };
EOF

n=$((n + 1))
if ! (cd "$T/tree" && env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u VARIANT -u TARGET -u ECI make LANGS=zz CONFIG=release WERROR=1 build/release/host/clarus-datac) > "$T/make.log" 2>&1; then
    echo "FAIL the compiler does not build with a back end dropped in:"; tail -n 20 "$T/make.log" | sed 's/^/    /'
    echo "t_backend: nothing else can be tried"; exit 1
fi
NEW=$T/tree/build/release/host/clarus-datac

# ---- found ------------------------------------------------------------------------------------------------
n=$((n + 1))
"$NEW" --kinds | grep -q -x dict || { echo "FAIL the new compiler does not list the kind dict:"; "$NEW" --kinds | sed 's/^/    /'; fail=1; }
n=$((n + 1))
# every kind the tree's own compiler has is still there
for kind in $("$B/host/clarus-datac" --kinds); do
    "$NEW" --kinds | grep -q -x "$kind" || { echo "FAIL the new compiler has lost the kind $kind"; fail=1; }
done

# ---- and used ---------------------------------------------------------------------------------------------
printf 'PD-test\n' > "$R/notices/LICENCES"
printf 'Name: set x\nVersion: 1\nLicence: PD-test\nUsed for: tests\n' > "$R/notices/setx.txt"
printf 'Citation: A. Author, A Pronouncing Dictionary, 1890.\nStatus: public-domain\n' > "$R/notices/cite/old1890.txt"
printf 'Citation: B. Author, A Dictionary, 2001.\nStatus: in-copyright\n' > "$R/notices/cite/new2001.txt"

D=$T/d/lang/enus/data
F=$T/d/tests/vectors/m/packs/p
mkdir -p "$D" "$F"
mk() {      # mk FILE LANG ORIGIN SOURCE [MORE HEADER LINES...]: entries from standard input
    f=$1
    { printf '#: clarus-data 1\n#: kind dict\n#: lang %s\n#: origin %s\n#: source %s\n' "$2" "$3" "$4"
      shift 4
      for l in "$@"; do printf '#: %s\n' "$l"; done
      cat
    } > "$f"
}
refuse() {  # refuse WHAT FRAGMENT FILE
    n=$((n + 1))
    out=$("$NEW" --root "$R" --check "$3" 2>&1); rc=$?
    [ $rc -eq 1 ] || { echo "FAIL $1: exit status $rc where a refusal (1) was expected"; echo "$out" | sed 's/^/    /'; fail=1; return; }
    case $out in
        *"$2"*) ;;
        *) echo "FAIL $1: refused, but not for the reason expected ('$2'):"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}

printf 'tomato\ttxmeYFo\nQv\tquevin\n' | mk "$D/main-open.dict" enus open-data 'setx 1.0 PD-test'
n=$((n + 1))
if "$NEW" --root "$R" -o "$T/open.pack" "$D/main-open.dict" 2> "$T/open.err"; then
    "$NEW" --dump "$T/open.pack" --as dict > "$T/open.txt" 2>&1
    printf 'tomato=txmeYFo\nQv=quevin\n' > "$T/open-want.txt"
    cmp -s "$T/open.txt" "$T/open-want.txt" || { echo "FAIL the dropped-in back end's section is not what it wrote:"; sed 's/^/    /' "$T/open.txt"; fail=1; }
    n=$((n + 1))
    "$NEW" --dump "$T/open.pack" | grep -q '^section dict/main  *offset [0-9]* size 25 count 0 schema 0x00000007$' ||
        { echo "FAIL the pack's directory has not the section as the back end emitted it:"; "$NEW" --dump "$T/open.pack" | sed 's/^/    /'; fail=1; }
else
    echo "FAIL a dictionary of open data is refused by the dropped-in back end:"; sed 's/^/    /' "$T/open.err"; fail=1
fi

# ---- a hand-written pronunciation says where it was taken from ---------------------------------------------
printf 'tomato\ttxmeYFo\tcite:old1890\nQv\tquevin\tcite:old1890\n' | mk "$D/main-hand.dict" enus authored 'cite old1890' 'rule every entry of the letter T'
n=$((n + 1))
out=$("$NEW" --root "$R" --check "$D/main-hand.dict" 2>&1) || { echo "FAIL hand-written entries, each with its citation: refused:"; echo "$out" | sed 's/^/    /'; fail=1; }
printf 'tomato\ttxmeYFo\tcite:old1890\nQv\tquevin\n' | mk "$D/main-nocite.dict" enus authored 'cite old1890' 'rule every entry of the letter T'
refuse "a hand-written entry with no citation" "main-nocite.dict:8: a hand-written pronunciation must say where it was taken from" "$D/main-nocite.dict"
printf 'tomato\ttxmeYFo\tsee the dictionary\n' | mk "$D/main-notcite.dict" enus authored 'cite old1890' 'rule every entry of the letter T'
refuse "a last field that is no citation" "main-notcite.dict:7: a hand-written pronunciation must say where it was taken from" "$D/main-notcite.dict"
printf 'tomato\ttxmeYFo\tcite:nobody1999\n' | mk "$D/main-unreg.dict" enus authored 'cite old1890' 'rule every entry of the letter T'
refuse "an entry from a source nothing registers" "main-unreg.dict:7: cited source 'nobody1999' is not registered" "$D/main-unreg.dict"
printf 'tomato\ttxmeYFo\tcite:new2001\n' | mk "$D/main-copy.dict" enus authored 'cite old1890' 'rule every entry of the letter T'
refuse "an entry from a source in copyright" "main-copy.dict:7: source 'new2001' is in copyright" "$D/main-copy.dict"
printf 'tomato\ttxmeYFo\tcite:new2001\n' | mk "$D/main-open2.dict" enus open-data 'setx 1.0 PD-test'
refuse "an entry from a source in copyright, in a file of another origin" "main-open2.dict:6: source 'new2001' is in copyright" "$D/main-open2.dict"
printf 'tomato\ttxmeYFo\tcite:\n' | mk "$D/main-empty.dict" enus authored 'cite old1890' 'rule every entry of the letter T'
refuse "a citation of nothing" "main-empty.dict:7: a citation begins with the key of its source" "$D/main-empty.dict"
# A made-up language has made-up words: in a fixture pack an entry needs no source. One that
# names a source is held to the registry all the same.
printf 'zzyx\tzIks\n' | mk "$F/main-fx.dict" zz authored 'own invention'
n=$((n + 1))
out=$("$NEW" --root "$R" --check "$F/main-fx.dict" 2>&1) || { echo "FAIL a made-up entry in a fixture pack: refused:"; echo "$out" | sed 's/^/    /'; fail=1; }
printf 'zzyx\tzIks\tcite:nobody1999\n' | mk "$F/main-fx2.dict" zz authored 'own invention'
refuse "a made-up entry that cites what nothing registers" "main-fx2.dict:6: cited source 'nobody1999' is not registered" "$F/main-fx2.dict"

[ $fail -eq 0 ] && echo "t_backend: $n cases with a back end that was dropped in and found"
exit $fail
