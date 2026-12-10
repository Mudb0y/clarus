#!/bin/sh
# t_lexline.sh BUILD_DIR -- tools/dev/check-lexline.sh rejects any authored lexicon/dictionary
# entry whose key matches the target of a source-derived test case.
#
# Each case creates a small temporary tree and points the script at it via CLARUS_CHECK_ROOT. Words
# and pronunciations are synthetic placeholders.
set -u
top=$(pwd)
check="$top/tools/dev/check-lexline.sh"
work=$(mktemp -d "${TMPDIR:-/tmp}/clarus-lexline-test.XXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT
fails=0

header() {  # header KIND ORIGIN [RULE]: the provenance header of a data file of language xx
    printf '#: clarus-data 1\n#: kind %s\n#: lang xx\n#: origin %s\n#: source cite somebook\n' "$1" "$2"
    [ -z "${3:-}" ] || printf '#: rule %s\n' "$3"
}
tree() {    # a new tree: language xx with three cases and a hand-written lexicon that keeps clear of them
    rm -rf "$work/t"; mkdir -p "$work/t/lang/xx/cases" "$work/t/lang/xx/data" "$work/t/lang/yy/data"
    cd "$work/t" || exit 1
    {   printf '# input, expectation, where the expectation comes from, more\n'
        printf 'Zq. Blorf arrived\tz q b l\tspec:07 3.1\ttarget: Zq.\n'
        printf 'wumple there\tw u m\tself\n'
        printf '! a directive of the runner, not a case\n'
        printf 'Mr Frandle\tf r a\tspec:07 3.2\n'
        printf 'In Vex Yorb today\tv e x\tspec:07 3.3\tpending: lexicon-line\ttarget: Vex Yorb\n'
    } > lang/xx/cases/c.tsv
    {   header lexicon authored
        printf '# carrier words of a case that names its target, and the words of a case of our own\n'
        printf 'blorf\tb l o\tcite:somebook\n'
        printf 'arrived\ta r\tcite:somebook\n'
        printf 'wumple\tw u\tcite:somebook\n'
        printf 'there\tth e\tcite:somebook\n'
        printf 'in\ti n\tcite:somebook\n'
        printf 'today\tt o\tcite:somebook\n'
    } > lang/xx/data/lexicon-add.tsv
}
add() {     # add FILE KIND ORIGIN [RULE] <<entries: a data file of language xx with those entries
    f=$1; shift
    { header "$@"; cat; } > "lang/xx/data/$f"
}
expect() {  # expect accept|refuse NAME [TEXT [TEXT]]: run the check on the tree; each TEXT must be in its complaint
    out=$(CLARUS_CHECK_ROOT="$work/t" "$check" 2>&1); rc=$?
    cd "$top" || exit 1
    case $1 in
        accept) [ $rc -eq 0 ] || { echo "FAIL $2: a tree with nothing wrong was refused:"; echo "$out" | sed 's/^/    /'; fails=$((fails + 1)); } ;;
        refuse) if [ $rc -eq 0 ]; then echo "FAIL $2: accepted"; fails=$((fails + 1)); return; fi
                for text in "keyed by the target of a specification example (xx)" "${3:-}" "${4:-}"; do
                    [ -n "$text" ] || continue
                    printf '%s' "$out" | LC_ALL=C grep -a -q -F -- "$text" && continue
                    echo "FAIL $2: refused, but not for the reason expected ('$text'):"; echo "$out" | LC_ALL=C sed 's/^/    /'
                    fails=$((fails + 1)); return
                done ;;
    esac
}

# 0. nothing wrong: the lexicon holds carrier words and words of our own cases only. Entries that
#    are not hand-picked may hold a target: what a committed rule takes whole from its source,
#    and what is derived from open data. So may a file of a kind that is no road to a
#    pronunciation, a line that is no entry, and another language.
tree
printf 'zq\tz q\tcite:somebook\nfrandle\tf r\tcite:somebook\n' | add main-rule.dict dict authored "tools/x/pick.py --class titles"
printf 'zq\tz q\nmr\tm r\nvex\tv e\n' | add lexicon.tsv lexicon open-data
printf 'zq\t1\t2\n' | add codes.tsv codes readback
printf 'zq\t122\tletter\n' | add charset.tsv charset authored
printf 'zq\nfrandle\n' | add text-list.tsv table authored
{ header lexicon authored; printf 'zq\tz q\tcite:somebook\n'; } > lang/yy/data/lexicon-add.tsv
expect accept "a tree with nothing wrong"

# 1. the target of a case, as a key of a hand-written lexicon; whatever its letter case and the
#    punctuation around it, on either side
tree; printf 'zq\tz q\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "a target as a key" "zq" "lang/xx/data/lexicon-add.tsv:13"
tree; printf 'ZQ.\tz q\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "a target as a key, in capitals with its full stop" "lang/xx/data/lexicon-add.tsv:13"
tree; printf '"Zq"\tz q\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "a target as a key, in quotation marks" "lang/xx/data/lexicon-add.tsv:13"

# 2. the other roads to the same place: a carried dictionary, a table, a rule file; literature
#    as much as an implementer's own hand
tree; printf 'Zq.\tzeeque\tcite:somebook\n' | add main-x.dict dict authored
expect refuse "a target as a key of a carried dictionary" "lang/xx/data/main-x.dict:6"
tree; printf 'Zq\tzeeque\n' | add text-abbr.tsv table authored
expect refuse "a target as a key of a table" "lang/xx/data/text-abbr.tsv:6"
tree; printf 'zq\tz q\n' | add lts.tsv lts authored
expect refuse "a target as a key of the letter-to-sound rules" "lang/xx/data/lts.tsv:6"
tree; printf 'zq\tz q\n' | add lexicon-lit.tsv lexicon literature
expect refuse "a target as a key, from literature" "lang/xx/data/lexicon-lit.tsv:6"

# 3. a case that names no target: every word of its input is one
tree; printf 'frandle\tf r\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "a word of a case with no target" "frandle" "lang/xx/data/lexicon-add.tsv:13"
tree; printf 'Mr.\tm r\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "the other word of that case" "mr"

# 4. a target of several words: each of them, and the whole
tree; printf 'yorb\ty o\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "one word of a target of two" "yorb"
tree; printf 'Vex  Yorb\tv e\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "a target of two words as one key" "vex yorb"

# 5. letters beyond ASCII fold too: the Windows Western capital E acute against the small one
tree
printf '\311blorf here\te b\tspec:07 3.4\ttarget: \311blorf\n' >> lang/xx/cases/c.tsv
printf '\351blorf\te b\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "a target with a capital letter of the upper half" "lang/xx/data/lexicon-add.tsv:13"

# 6. several at once are all named
tree; printf 'zq\tz q\tcite:somebook\nmr\tm r\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect refuse "two targets as keys" "lang/xx/data/lexicon-add.tsv:13" "lang/xx/data/lexicon-add.tsv:14"

# 7. and what frees a word: the case being ours and not a specification's
tree
printf 'grobble\tg r\tself\n' >> lang/xx/cases/c.tsv
printf 'grobble\tg r\tcite:somebook\n' >> lang/xx/data/lexicon-add.tsv
expect accept "a key that is the word of a case of our own"

if [ $fails -ne 0 ]; then echo "$fails case(s) failed"; exit 1; fi
echo "check-lexline refuses each of its fixtures and accepts a clean tree"
exit 0
