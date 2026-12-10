#!/bin/sh
# check-lexline.sh [BUILD_DIR] -- prevent hand-written lexicons from overfitting spec cases.
#
# Guard behind check-provenance.sh: cases under lang/<tag>/cases/*.tsv marked with source "spec:NN..."
# are refused by provenance checks, and additionally no key in a hand-written data file may equal
# a TARGET of such a case in that language. A spec-sourced case must succeed through rules or
# open-data derivations rather than hand-entered entries targeting the case itself.
#
# Hand-written files: every *.dict and *.tsv of lang/<tag>/data whose kind is dict, lexicon, lts
# or table and whose origin is authored or literature, unless its header has a "#: rule" line
# (`make rederive-check` verifies rule-derived files against their registered open-data source).
# Keys: the first field of each line.
# Targets: the words a case line names in a field "target: word word ..."; a line with no such
# field makes every word of its input a target, so a case with carrier words names its target and
# frees them. A multi-word target is checked as a whole phrase as well ("New York" against a
# two-word key). Both sides are compared case-insensitively (including Windows-1252 letters), with
# whitespace collapsed and surrounding punctuation (including trailing periods) stripped.
#
# Cases not yet covered by rules or open data remain pending with reason "lexicon-line". Entries
# derived from open data are checked by `make rederive-check`.
# CLARUS_CHECK_ROOT, if set, names another directory to check in place of the checkout (used by the
# negative fixtures in tests/vectors/base/t_lexline.sh).
set -eu
[ -z "${CLARUS_CHECK_ROOT:-}" ] || cd "$CLARUS_CHECK_ROOT"
fail=0
tmp=${TMPDIR:-/tmp}/clarus-lexline.$$
trap 'rm -f "$tmp.words" "$tmp.keys" "$tmp.k" "$tmp.at"' EXIT
# Folds letter case byte by byte: ASCII and the letters of the Windows Western code page.
fold() {
    LC_ALL=C tr 'A-Z\300-\326\330-\336\212\214\216\237' 'a-z\340-\366\370-\376\232\234\236\377'
}
# Strips the punctuation around a word, one word a line; a line may be left empty by it.
bare() {
    # (In a bracket expression "[" may not stand before ".", ":" or "=", so "(" follows it.)
    LC_ALL=C sed -e 's/^[][(){}<>.,;:!?"`'"'"'-]*//' -e 's/[][(){}<>.,;:!?"`'"'"'-]*$//'
}
for dir in lang/*/; do
    tag=$(basename "$dir")
    [ -d "lang/$tag/cases" ] && [ -d "lang/$tag/data" ] || continue
    : > "$tmp.words"; : > "$tmp.keys"
    for c in lang/"$tag"/cases/*.tsv; do
        [ -f "$c" ] || continue
        LC_ALL=C awk -F'\t' '/^#/ || /^!/ { next }
            $3 ~ /^spec:/ {
                src = $1
                for (i = 4; i <= NF; i++) if ($i ~ /^target:/) { src = $i; sub(/^target:[ ]*/, "", src) }
                n = split(src, w, /[ \t]+/)
                whole = ""; k = 0
                for (i = 1; i <= n; i++) if (w[i] != "") { print w[i]; whole = whole (k++ ? " " : "") w[i] }
                if (k > 1) print whole
            }' "$c" | fold | bare | LC_ALL=C sed -e '/^$/d' >> "$tmp.words"
    done
    [ -s "$tmp.words" ] || continue
    LC_ALL=C sort -u -o "$tmp.words" "$tmp.words"
    for d in lang/"$tag"/data/*.dict lang/"$tag"/data/*.tsv; do
        [ -f "$d" ] || continue
        LC_ALL=C grep -q '^#: origin[[:space:]][[:space:]]*\(authored\|literature\)' "$d" || continue
        LC_ALL=C grep -q '^#: kind[[:space:]][[:space:]]*\(dict\|lexicon\|lts\|table\)' "$d" || continue
        LC_ALL=C grep -q '^#: rule[[:space:]]' "$d" && continue
        # A table of kind ipa is keyed by symbols of the International Phonetic Alphabet, which the
        # SSML reader converts; no token of text is looked up in it, so an IPA "a" is not the token a.
        LC_ALL=C grep -q '^#: kind[[:space:]][[:space:]]*table[[:space:]][[:space:]]*ipa[[:space:]]*$' "$d" && continue
        # The keys of the file, one a line, and beside them where each stands: a key holds no
        # tab and bare() drops no line, so the two lists stay line for line.
        LC_ALL=C awk -F'\t' '/^#/ || NF < 2 { next } { print $1 }' "$d" |
            LC_ALL=C sed -e 's/[[:space:]][[:space:]]*/ /g' | fold | bare > "$tmp.k"
        LC_ALL=C awk -F'\t' -v d="$d" '/^#/ || NF < 2 { next } { print d ":" NR }' "$d" > "$tmp.at"
        LC_ALL=C paste "$tmp.k" "$tmp.at" | LC_ALL=C awk -F'\t' '$1 != ""' >> "$tmp.keys"
    done
    [ -s "$tmp.keys" ] || continue
    hits=$(LC_ALL=C sort "$tmp.keys" | LC_ALL=C join -t "$(printf '\t')" - "$tmp.words" | head -n 20)
    if [ -n "$hits" ]; then
        echo "check-lexline: hand-written entries keyed by the target of a specification example ($tag):" >&2
        echo "$hits" | LC_ALL=C sed 's/^/    /' >&2
        fail=1
    fi
done
[ $fail -eq 0 ] && echo "check-lexline: no hand-written entry is keyed by the target of a specification example"
exit $fail
