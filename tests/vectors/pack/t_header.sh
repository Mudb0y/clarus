#!/bin/sh
# t_header.sh BUILD_DIR -- verify clarus-datac provenance header validation (see docs/FORMATS.md).
#
# Each case creates a temporary file under the build directory with one controlled header or
# directory property, paired alongside valid baseline inputs. Directory placement rules (real
# language directory, fixture language directory, fixture pack) are simulated under $T; notices
# and citation registries are loaded from --root.
#
# All allowed (kind, origin) pairs are tested systematically below.
set -u
B=${1:?usage: t_header.sh BUILD_DIR}
DATAC=$B/host/clarus-datac
T=$B/tests/tmp/pack-header
R=$T/root
tab=$(printf '\t')
fail=0
n=0
rm -rf "$T"
mkdir -p "$R/notices/cite"

# mk FILE KIND LANG ORIGIN SOURCE [MORE HEADER LINES...]: the body is read from standard input
mk() {
    f=$1
    mkdir -p "$(dirname "$f")"
    {
        printf '#: clarus-data 1\n#: kind %s\n#: lang %s\n#: origin %s\n#: source %s\n' "$2" "$3" "$4" "$5"
        shift 5
        for l in "$@"; do printf '#: %s\n' "$l"; done
        cat
    } > "$f"
}
row() { printf 'key\tvalue\n'; }

# refuse WHAT FRAGMENT FILE...: the files are refused, with a message that holds FRAGMENT
refuse() {
    what=$1; frag=$2; shift 2
    n=$((n + 1))
    out=$("$DATAC" --root "$R" --check "$@" 2>&1); rc=$?
    if [ $rc -ne 1 ]; then
        echo "FAIL $what: exit status $rc where a refusal (1) was expected"; echo "$out" | sed 's/^/    /'; fail=1
        return
    fi
    case $out in
        *"$frag"*) ;;
        *) echo "FAIL $what: refused, but not for the reason expected ('$frag'):"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}
# accept WHAT FILE...
accept() {
    what=$1; shift
    n=$((n + 1))
    out=$("$DATAC" --root "$R" --check "$@" 2>&1); rc=$?
    if [ $rc -ne 0 ]; then echo "FAIL $what: refused (status $rc):"; echo "$out" | sed 's/^/    /'; fail=1; fi
}
# header_free WHAT FRAGMENT FILE...: whatever else is wrong with the files, no message holds FRAGMENT
header_free() {
    what=$1; frag=$2; shift 2
    n=$((n + 1))
    out=$("$DATAC" --root "$R" --check "$@" 2>&1)
    case $out in
        *"$frag"*) echo "FAIL $what: complains '$frag':"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}

# ---- the registry the cases lean on -------------------------------------------------------------
printf 'PD-test\nCC-test 1.0\n' > "$R/notices/LICENCES"
printf 'Name: set x\nVersion: 1\nLicence: PD-test\nUsed for: tests\n' > "$R/notices/setx.txt"
printf 'Name: set y\nVersion: 1\nLicence:   CC-test 1.0  \nUsed for: tests\n' > "$R/notices/sety.txt"
printf 'Citation: A. Author, A Grammar, 1890.\nStatus:   public-domain\n' > "$R/notices/cite/old1890.txt"
printf 'Citation: B. Author, A Dictionary, 2001.\nStatus: in-copyright\n' > "$R/notices/cite/new2001.txt"
printf 'Citation: C. Author, Open Lexicon.\nStatus: open-licence\nNotice: sety\n' > "$R/notices/cite/open1.txt"
printf 'Citation: D. Author.\nStatus: open-licence\n' > "$R/notices/cite/open-nonotice.txt"
printf 'Citation: E. Author.\nStatus: unknown\n' > "$R/notices/cite/badstatus.txt"
printf 'Status: public-domain\n' > "$R/notices/cite/nocitation.txt"

D=$T/a/lang/enus/data           # real language directory
Z=$T/a/lang/zz/data             # fixture language directory
F=$T/a/tests/vectors/m/packs/p  # fixture pack directory

# ---- the header's own form ------------------------------------------------------------------------
row | mk "$D/text-ok.tsv" table enus authored 'spec 07 5.1'
accept "a table with nothing wrong" "$D/text-ok.tsv"

row > "$D/text-none.tsv"
refuse "no header" "text-none.tsv:1: does not begin with the provenance header" "$D/text-none.tsv"
{ printf '#: clarus-data 2\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07 5.1\n'; row; } > "$D/text-v2.tsv"
refuse "another version of the header" "text-v2.tsv:1: does not begin with the provenance header" "$D/text-v2.tsv"
{ printf '# a comment first\n#: clarus-data 1\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07 5.1\n'; row; } > "$D/text-late.tsv"
refuse "the header not first" "does not begin with the provenance header" "$D/text-late.tsv"

for key in kind lang origin source; do
    row | mk "$D/text-x.tsv" table enus authored 'spec 07 5.1'
    grep -v "^#: $key " "$D/text-x.tsv" > "$D/text-no$key.tsv"
    refuse "no $key line" "text-no$key.tsv: the header needs one '#: $key' line" "$D/text-no$key.tsv"
done
rm -f "$D/text-x.tsv"
row | mk "$D/text-two.tsv" table enus authored 'spec 07 5.1' 'origin spec'
refuse "two origins" "the header needs one '#: origin' line and has 2" "$D/text-two.tsv"
row | mk "$D/text-key.tsv" table enus authored 'spec 07 5.1' 'licence MIT'
refuse "a line that is no header line" "text-key.tsv:6: '#: licence' is not a line of the provenance header" "$D/text-key.tsv"
{ printf '#: clarus-data 1\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07%s5.1\n' "$tab"; row; } > "$D/text-tab.tsv"
refuse "a header line with a tab" "text-tab.tsv:5: a header line holds no tab" "$D/text-tab.tsv"
{ row | mk "$D/text-after.tsv" table enus authored 'spec 07 5.1'; printf '#: note said too late\n' >> "$D/text-after.tsv"; }
refuse "a header line after the header" "text-after.tsv:7: a header line after the header's end" "$D/text-after.tsv"
row | mk "$D/text-note.tsv" table enus authored 'spec 07 5.1' 'note anything a writer wants to say'
accept "a note line" "$D/text-note.tsv"
printf '#: clarus-data 1\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07 5.1\nkey\tva\000lue\n' > "$D/text-zero.tsv"
refuse "a zero byte" "text-zero.tsv: holds a zero byte" "$D/text-zero.tsv"
refuse "a file that is not there" "text-absent.tsv: cannot be read" "$D/text-absent.tsv"
refuse "a file named twice" "is named twice" "$D/text-ok.tsv" "$D/text-ok.tsv"

row | mk "$D/text-kind.tsv" tables enus authored 'spec 07 5.1'
refuse "an unknown kind" "text-kind.tsv: unknown kind 'tables'" "$D/text-kind.tsv"
row | mk "$D/text-cases.tsv" cases enus authored 'spec 07 5.1'
refuse "a kind of test file" "kind 'cases' is a kind of test file" "$D/text-cases.tsv"
row | mk "$D/text-origin.tsv" table enus invented 'spec 07 5.1'
refuse "an origin outside the list" "unknown origin 'invented'" "$D/text-origin.tsv"
row | mk "$D/text-lang.tsv" table EN-US authored 'spec 07 5.1'
refuse "a language that is no tag" "is neither a language's tag nor -" "$D/text-lang.tsv"
row | mk "$D/text-output.tsv" table enus authored 'spec 07 5.1' 'output x class=tree observations=9 contexts=9 entries=1 unseen_n=2000 unseen_exact=1'
refuse "an output line on what is no model" "'#: output' lines belong to a model" "$D/text-output.tsv"

# ---- where a file lies ------------------------------------------------------------------------------
row | mk "$D/text-other.tsv" table engb authored 'spec 07 5.1'
refuse "a language that is not the directory's" "'#: lang engb' in the directory of language 'enus'" "$D/text-other.tsv"
row | mk "$D/text-none2.tsv" table - authored 'spec 07 5.1'
refuse "no language in a language's directory" "'#: lang -' in the directory of language 'enus'" "$D/text-none2.tsv"
row | mk "$F/text-fx.tsv" table enus authored 'spec 07 5.1'
refuse "a fixture pack of a real language" "a fixture pack uses a fixture language or none (-), not 'enus'" "$F/text-fx.tsv"
row | mk "$F/text-zz.tsv" table zz authored 'own invention'
accept "a fixture pack of the fixture language" "$F/text-zz.tsv"
row | mk "$F/text-dash.tsv" table - authored 'own invention'
accept "a fixture pack of no language" "$F/text-dash.tsv"
row | mk "$T/a/elsewhere/text-any.tsv" table enus authored 'spec 07 5.1'
accept "a file that lies in no data place" "$T/a/elsewhere/text-any.tsv"
row | mk "$D/text-one.tsv" table enus authored 'spec 07 5.1'
row | mk "$T/a/lang/engb/data/text-two.tsv" table engb authored 'spec 07 5.1'
refuse "two languages in one pack" "a pack is one language's" "$D/text-one.tsv" "$T/a/lang/engb/data/text-two.tsv"

# A kind that defines sound is hand-written only in fixture paths or non-language test packs,
# checked strictly by file path rather than self-declared header language.
for kind in model mouth presets setup codes; do
    row | mk "$D/k-$kind.x" $kind enus authored 'spec 06 6.2'
    refuse "authored $kind for a real language" "a file of kind '$kind' may not have origin 'authored' here" "$D/k-$kind.x"
    row | mk "$D/z-$kind.x" $kind zz authored 'own design'
    refuse "authored $kind that calls itself the toy language" "'#: lang zz' in the directory of language 'enus'" "$D/z-$kind.x"
    row | mk "$T/a/elsewhere/k-$kind.x" $kind zz authored 'own design'
    refuse "authored $kind in no data place" "may not have origin 'authored' here" "$T/a/elsewhere/k-$kind.x"
    row | mk "$Z/k-$kind.x" $kind zz authored 'own design'
    header_free "authored $kind of the fixture language" "may not have origin" "$Z/k-$kind.x"
    row | mk "$F/k-$kind.x" $kind zz authored 'own design'
    header_free "authored $kind in a fixture pack" "may not have origin" "$F/k-$kind.x"
done

# ---- allowed (kind, origin) pairs -----------------------------------------------------------------
source_for() {
    case $1 in
        literature) echo 'cite old1890 p. 12' ;;
        open-data)  echo 'setx 1.0 PD-test' ;;
        spec)       echo 'spec 06 7' ;;
        authored)   echo 'spec 06 7' ;;
        measured)   echo 'measured model' ;;
        readback)   echo 'readback table' ;;
        own-output) echo 'clarus-stage --emit L3' ;;
    esac
}
allowed_for() {
    case $1 in
        language)  echo "authored spec" ;;
        charset)   echo "authored spec" ;;
        inventory) echo "spec authored" ;;
        features)  echo "authored literature" ;;
        mouth)     echo "readback" ;;
        presets)   echo "spec" ;;
        setup)     echo "readback" ;;
        codes)     echo "readback" ;;
        model)     echo "measured" ;;
        dict)      echo "open-data authored literature" ;;
        lexicon)   echo "open-data authored literature" ;;
        lts)       echo "authored open-data" ;;
        table)     echo "authored literature open-data spec" ;;
    esac
}
for kind in language charset inventory features mouth presets setup codes model dict lexicon lts table; do
    for origin in literature open-data spec authored measured readback own-output; do
        row | mk "$D/o-$kind-$origin.x" $kind enus $origin "$(source_for $origin)" 'corpus made up' 'tool none' 'result none' 'rule none'
        case " $(allowed_for $kind) " in
            *" $origin "*) header_free "$kind may be $origin" "may not have origin" "$D/o-$kind-$origin.x" ;;
            *)             refuse "$kind may not be $origin" "o-$kind-$origin.x: a file of kind '$kind' may not have origin '$origin'" "$D/o-$kind-$origin.x" ;;
        esac
    done
done

# ---- the form of a source, by origin ----------------------------------------------------------------
row | mk "$D/s1.tsv" table enus spec 'spec 7 5.1'
refuse "a spec source with no two digits" "s1.tsv:5: a spec source is 'spec NN <section>'" "$D/s1.tsv"
row | mk "$D/s2.tsv" table enus spec 'the specification'
refuse "a spec source that names none" "a spec source is" "$D/s2.tsv"
row | mk "$D/s3.tsv" table enus spec 'readme segments 3.5'
accept "a value a tool description prints" "$D/s3.tsv"
row | mk "$D/s4.tsv" table enus authored 'own invention'
accept "an authored file with a plain source" "$D/s4.tsv"
row | mk "$D/s5.tsv" table enus authored 'cite '
refuse "an authored citation that names no key" "a citation begins with the key of its source" "$D/s5.tsv"
row | mk "$D/s6.tsv" table enus authored 'readme api 2'
accept "an authored file written from a tool description" "$D/s6.tsv"

row | mk "$D/c1.tsv" table enus literature 'A Grammar, 1890'
refuse "a literature source that does not cite" "c1.tsv:5: a literature source is 'cite <key> ...'" "$D/c1.tsv"
row | mk "$D/c2.tsv" table enus literature 'cite nobody1999 p. 3'
refuse "a source nothing registers" "cited source 'nobody1999' is not registered" "$D/c2.tsv"
row | mk "$D/c3.tsv" table enus literature 'cite old1890 p. 3'
accept "a registered source in the public domain" "$D/c3.tsv"
row | mk "$D/c4.tsv" table enus authored 'cite new2001 section 2'
accept "a description in copyright, cited for what it says of the language" "$D/c4.tsv"
row | mk "$D/c5.dict" dict enus literature 'cite new2001' 'rule every entry of chapter 2'
refuse "a pronunciation from a source in copyright" "source 'new2001' is in copyright" "$D/c5.dict"
row | mk "$D/c6.tsv" lexicon enus authored 'cite new2001' 'rule every entry of chapter 2'
refuse "a lexicon written from a source in copyright" "no pronunciation may be taken from it" "$D/c6.tsv"
row | mk "$D/c7.tsv" table enus literature 'cite open-nonotice'
refuse "an openly licensed source with no notice" "open-nonotice.txt: an entry gives" "$D/c7.tsv"
row | mk "$D/c8.tsv" table enus literature 'cite badstatus'
refuse "a registry entry with another status" "badstatus.txt: an entry gives" "$D/c8.tsv"
row | mk "$D/c9.tsv" table enus literature 'cite nocitation'
refuse "a registry entry with no citation" "nocitation.txt: an entry gives" "$D/c9.tsv"
row | mk "$D/c10.tsv" table enus literature 'cite ../../etc/passwd'
refuse "a key that is no key" "a citation begins with the key of its source" "$D/c10.tsv"
row | mk "$D/c11.dict" dict enus authored 'cite old1890'
refuse "hand-written pronunciations with no rule" "c11.dict: a hand-written file of kind 'dict' needs a '#: rule' line" "$D/c11.dict"

row | mk "$D/d1.tsv" table enus open-data 'setq 1.0'
refuse "open data with no notice" "data set 'setq' is third-party data and has no notice" "$D/d1.tsv"
row | mk "$D/d2.tsv" table enus open-data 'setx 1.0 PD-test'
accept "open data with its notice, its licence and its set" "$D/d2.tsv"
row | mk "$D/d3.tsv" table enus open-data '(the usual one)'
refuse "an open-data source that names no set" "an open-data source begins with the data set's name" "$D/d3.tsv"
printf 'Name: set w\nVersion: 1\nLicence: Proprietary\nUsed for: tests\n' > "$R/notices/setw.txt"
row | mk "$D/d4.tsv" table enus open-data 'setw 1'
refuse "a licence the lead has not listed" "'Proprietary', is not one of" "$D/d4.tsv"
printf 'Name: set v\nVersion: 1\nUsed for: tests\n' > "$R/notices/setv.txt"
row | mk "$D/d5.tsv" table enus open-data 'setv 1'
refuse "a notice that names no licence" "names no licence" "$D/d5.tsv"
printf 'Name: set u\nVersion: 1\nLicence: PD-test\nUsed for: tests\n' > "$R/notices/setu.txt"
row | mk "$D/d6.tsv" table enus open-data 'setu 1'
accept "open data with a notice and no opendata directory" "$D/d6.tsv"
# a notice under two licences names both, separated by a semicolon, and each must be listed
printf 'Name: set t\nVersion: 1\nLicence: PD-test; CC-test 1.0\nUsed for: tests\n' > "$R/notices/sett.txt"
row | mk "$D/d7.tsv" table enus open-data 'sett 1'
accept "a notice under two listed licences" "$D/d7.tsv"
printf 'Name: set s\nVersion: 1\nLicence: PD-test; Proprietary\nUsed for: tests\n' > "$R/notices/sets.txt"
row | mk "$D/d8.tsv" table enus open-data 'sets 1'
refuse "a notice naming a second licence that is not listed" "'Proprietary', is not one of" "$D/d8.tsv"

# What a measured file must say (the model's own lines are t_model.sh's).
model_body() { printf 'tree x pause ms\n    = 0\nend\n'; }
model_body | mk "$D/m1.clm" model enus measured 'measured parameters' 'corpus made up' \
    'output x class=tree observations=9 contexts=9 entries=1 unseen_n=2000 unseen_exact=1'
accept "a measured file with free-form source text and no tool/result lines" "$D/m1.clm"
row | mk "$D/m-nocorpus.clm" model enus measured 'measured parameters' 'tool none' 'result none'
refuse "a measured file with no corpus line" "m-nocorpus.clm: a measured file needs a '#: corpus' line" "$D/m-nocorpus.clm"
model_body | mk "$D/m2.clm" model enus measured 'measured model' 'corpus open-data setq 2026 n=5' 'tool none' 'result none' \
    'output x class=tree observations=9 contexts=9 entries=1 unseen_n=2000 unseen_exact=1'
accept "a corpus of external text needs no notice" "$D/m2.clm"
row | mk "$D/m3.clm" model enus measured 'measured model' 'corpus' 'tool none' 'result none'
refuse "a corpus line that says nothing" "m3.clm:6: '#: corpus' says nothing" "$D/m3.clm"

# What is stored as read is a handful of rows.
printf 'w_type\tname0000\t0\tsome text\n' | mk "$D/r1.tsv" codes enus readback 'measured table'
accept "a readback source with free-form source text" "$D/r1.tsv"
{ printf '#: clarus-data 1\n#: kind codes\n#: lang enus\n#: origin readback\n#: source readback table\n'
  i=0; while [ $i -lt 2200 ]; do printf 'w_type\tname%04d\t%d\tsome text that shows it\n' $i $i; i=$((i + 1)); done
} > "$D/r2.tsv"
refuse "a readback file too large to be a handful of rows" "r2.tsv: a readback file of" "$D/r2.tsv"

# ---- the notices a pack's data depends on travel in its manifest -----------------------------------
row | mk "$D/n1.tsv" table enus open-data 'setx 1.0 PD-test'
printf 'k\tv\n' | mk "$D/text-n2.tsv" table enus literature 'cite open1 section 4'
if "$DATAC" --root "$R" -o "$T/n.pack" "$D/n1.tsv" "$D/text-n2.tsv" 2> "$T/n.err"; then
    "$DATAC" --dump "$T/n.pack" > "$T/n.dump" 2>&1
    for want in 'notice setx' 'notice sety'; do
        n=$((n + 1))
        grep -q -x "$want" "$T/n.dump" || { echo "FAIL the manifest lacks '$want'"; sed 's/^/    /' "$T/n.dump"; fail=1; }
    done
    n=$((n + 1))
    [ "$(grep -c '^notice ' "$T/n.dump")" = 2 ] || { echo "FAIL the manifest names a notice nothing depends on"; fail=1; }
else
    echo "FAIL a pack of two files with third-party sources was refused:"; sed 's/^/    /' "$T/n.err"; fail=1
fi

printf 'Name: set c\nVersion: 1\nLicence: PD-test\nUsed for: corpus\n' > "$R/notices/setc.txt"
row | mk "$D/n3.tsv" table enus authored 'cite old1890; setx 1.0 PD-test; open1'
printf 'k\tv\n' | mk "$D/text-n4.tsv" table enus authored 'spec 07 5.1' 'note from sett (notices/sett.txt)'
printf 'tree x pause ms\n    = 0\nend\n' | mk "$D/timing.clm" model enus measured 'measured model' \
    'corpus open-data setc 2026 n=5' 'corpus open-data corpus-test 2026 n=5' 'tool none' 'result none' \
    'output x class=tree observations=9 contexts=9 entries=1 unseen_n=2000 unseen_exact=1' \
    'note trained on setc (notices/setc.txt)'
if "$DATAC" --root "$R" -o "$T/n2.pack" "$D/n3.tsv" "$D/text-n4.tsv" "$D/timing.clm" 2> "$T/n2.err"; then
    "$DATAC" --dump "$T/n2.pack" > "$T/n2.dump" 2>&1
    for want in 'notice setx' 'notice sety' 'notice sett'; do
        n=$((n + 1))
        grep -q -x "$want" "$T/n2.dump" || { echo "FAIL the manifest lacks '$want' from secondary/note source"; sed 's/^/    /' "$T/n2.dump"; fail=1; }
    done
    n=$((n + 1))
    if grep -q -E '^notice (setc|corpus-test)$' "$T/n2.dump"; then
        echo "FAIL the manifest emitted a corpus-only notice"; sed 's/^/    /' "$T/n2.dump"; fail=1
    fi
    n=$((n + 1))
    [ "$(grep -c '^notice ' "$T/n2.dump")" = 3 ] || { echo "FAIL unexpected notice count in n2.dump"; sed 's/^/    /' "$T/n2.dump"; fail=1; }
else
    echo "FAIL a pack with secondary, note, and corpus sources was refused:"; sed 's/^/    /' "$T/n2.err"; fail=1
fi
row | mk "$D/n5.tsv" table enus authored 'spec 07 5.1; cite nobody1999'
refuse "an unregistered secondary citation" "cited source 'nobody1999' is not registered" "$D/n5.tsv"

# ---- a kind nobody has written a back end for is a failure that names the kind ----------------------
for kind in dict lexicon lts; do
    if ! "$DATAC" --kinds | grep -q -x "$kind"; then
        row | mk "$D/b-$kind.x" $kind enus open-data 'setx 1.0 PD-test'
        refuse "a kind with no back end yet" "kind '$kind' has no back end in this build" "$D/b-$kind.x"
        break
    fi
done

[ $fail -eq 0 ] && echo "t_header: $n cases, each refused or accepted"
exit $fail
