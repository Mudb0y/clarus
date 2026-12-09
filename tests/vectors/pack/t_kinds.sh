#!/bin/sh
# t_kinds.sh BUILD_DIR -- what clarus-datac checks in the body of each kind of data file whose
# layout is PACK's: language, charset, inventory, features, mouth, presets, setup, codes, table.
# (The header is t_header.sh's and the model is t_model.sh's.)
#
# Every case is the fixture pack tests/vectors/pack/packs/all, which compiles, copied under the
# build directory with one thing made wrong in it; the copy must be refused with a message that
# names the file, the line where there is one, and the thing. Nothing wrong is tracked.
#
# Verifies bounds across kinds stored directly (docs/FORMATS.md; src/pack/schema.h): mouth rows
# referencing missing/non-output sounds; setups for invalid presets, rates, or > 16 setups;
# unknown code columns, reserved rows in the wrong file, duplicate rows, or category overflow.
# Tagged [bound].
set -u
B=${1:?usage: t_kinds.sh BUILD_DIR}
DATAC=$B/host/clarus-datac
BASE=tests/vectors/pack/packs/all
T=$B/tests/tmp/pack-kinds
tab=$(printf '\t')
fail=0
n=0
k=0
rm -rf "$T"
mkdir -p "$T"

# copy: a fresh copy of the fixture in a fixture pack's place; its directory is in $d
copy() {
    k=$((k + 1))
    d=$T/c$k/tests/vectors/pack/packs/x
    mkdir -p "$d"
    cp "$BASE"/* "$d"/
}
# refuse WHAT FRAGMENT: the files of $d are refused, with a message that holds FRAGMENT
refuse() {
    n=$((n + 1))
    out=$("$DATAC" --check "$d"/* 2>&1); rc=$?
    if [ $rc -ne 1 ]; then
        echo "FAIL $1: exit status $rc where a refusal (1) was expected"; echo "$out" | sed 's/^/    /'; fail=1
        return
    fi
    case $out in
        *"$2"*) ;;
        *) echo "FAIL $1: refused, but not for the reason expected ('$2'):"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}
accept() {
    n=$((n + 1))
    out=$("$DATAC" --check "$d"/* 2>&1); rc=$?
    if [ $rc -ne 0 ]; then echo "FAIL $1: refused (status $rc):"; echo "$out" | sed 's/^/    /'; fail=1; fi
}
# bad WHAT FRAGMENT FILE SED-SCRIPT: the fixture with FILE edited is refused for FRAGMENT
bad() {
    copy
    sed "$4" "$d/$3" > "$d/$3.new" && mv "$d/$3.new" "$d/$3"
    refuse "$1" "$2"
}
# add WHAT FRAGMENT FILE ROW: the fixture with ROW appended to FILE is refused for FRAGMENT
add() {
    copy
    printf '%s\n' "$4" >> "$d/$3"
    refuse "$1" "$2"
}

copy
accept "the fixture as it stands"

# ---- language ---------------------------------------------------------------------------------------
f=language.tsv
bad "a language word with a code-set byte" "$f:7: id is the published language word" $f "7s/0x00630000/0x00630100/"
bad "a tag that is not the file's language" "$f:8: tag 'zy' is not the file's own language 'zz'" $f "8s/zz/zy/"
bad "a frame period of 3" "$f:9: period_ms is 5, or 1" $f "9s/5\$/3/"
bad "an unknown encoding" "$f:10: encoding is cp1252, utf8-mapped or converter" $f "10s/cp1252/latin1/"
bad "an unknown dictionary volume" "$f:11: 'extra' is not one of the dictionary volumes" $f "11s/abbv/extra/"
bad "SSML features beyond a byte" "$f:12: ssml_features is" $f "12s/3\$/256/"
bad "an unknown flag" "$f:13: 'loud' is not one of the language flags" $f "13s/quoted-first/loud/"
add "an unknown fact" "$f:14: 'colour' is not a fact of a language" $f "colour${tab}blue"
add "a fact twice" "$f:14: 'id' is given twice" $f "id${tab}0x00630000"
bad "no language word" "$f: the language's facts lack 'id'" $f "/^id${tab}/d"
bad "a period of 1 ms without the later lineage" "a period of 1 ms and the flag later-lineage go together" $f "9s/5\$/1/"
bad "a converter with no romaniser" "encoding converter needs the flag romaniser" $f "10s/cp1252/converter/"
bad "a row of three fields" "$f:8: a row is a key, a tab and its value" $f "8s/\$/${tab}more/"
copy; sed "13s/\$/ no-digits/" "$d/$f" > "$d/$f.new" && mv "$d/$f.new" "$d/$f"
accept "language flag no-digits"
copy; sed "13s/\$/ tone-stress/" "$d/$f" > "$d/$f.new" && mv "$d/$f.new" "$d/$f"
accept "language flag tone-stress"

# ---- charset ----------------------------------------------------------------------------------------
f=charset.tsv
bad "no row that names the columns" "$f:7: the first row names the columns" $f "7d"
bad "an unknown column" "$f:7: 'bass' is not a column of the alphabet" $f "7s/base/bass/"
bad "a column twice" "$f:7: column 'lower' is named twice" $f "7s/base/lower/"
bad "a row with a field too few" "$f:8: a row has the byte and 5 more fields" $f "8s/${tab}0x20\$//"
bad "a byte that is none" "$f:8: '0x120' is not a byte" $f "8s/^0x20/0x120/"
bad "a surrogate for a scalar" "$f:8: 'U+D800' is not a Unicode scalar value" $f "8s/U+0020/U+D800/"
bad "a scalar not written as one" "$f:8: a scalar is written U+0041" $f "8s/U+0020/32/"
bad "an unknown class" "$f:8: 'blank' is not a class of character" $f "8s/space/blank/"
bad "an unknown flag" "$f:9: 'dictionary' is not a flag of a character" $f "9s/dict/dictionary/"
bad "a small letter that is no byte" "$f:10: lower is a byte" $f "10s/0x61/a/"
bad "two bytes for one scalar" "bytes 0x41 and 0x80 both stand for U+0041" $f "13s/U+20AC/U+0041/"
add "a column said twice of one byte, in two files" "charset-tidy.tsv:11: byte 0x09 already has its tidy" charset-tidy.tsv "0x09${tab}0x0A"

# ---- inventory --------------------------------------------------------------------------------------
f=phones.tsv
bad "a row that is neither" "$f:7: a row begins 'phoneme' or 'sound', not 'phone'" $f "7s/^phoneme/phone/"
bad "a symbol too long" "$f:7: a symbol is 1 to 5 bytes" $f "7s/${tab}a${tab}/${tab}abcdef${tab}/"
bad "a symbol twice" "$f:8: symbol 'a' is declared twice" $f "8s/${tab}i${tab}/${tab}a${tab}/"
bad "typable and report-only" "$f:11: symbol 'ng' cannot be both typable and report-only" $f "11s/report-only/typable report-only/"
bad "an unknown flag" "$f:9: 'typeable' is not a flag here" $f "9s/typable/typeable/"
copy; printf 'phoneme\tx\tnucleus typable second\n' >> "$d/$f"
printf 'phoneme\tx\tvowel\theight=3 back=central voiced\n' >> "$d/phones-features.tsv"
accept "a vowel flagged second, the second half of a two-vowel nucleus"
bad "second on a symbol that is no nucleus" "$f:9: symbol 't' is flagged second but is not a nucleus" $f "9s/typable/typable second/"
copy; printf 'phoneme\tI\ttypable trailing\n' >> "$d/$f"
printf 'phoneme\tI\tvowel\theight=3 back=central voiced\n' >> "$d/phones-features.tsv"
accept "a symbol flagged trailing, taken only after a short vowel"
bad "trailing on a nucleus" "$f:7: symbol 'a' is flagged trailing and is a nucleus" $f "7s/nucleus typable/nucleus typable trailing/"
bad "a sound's name too long" "$f:16: a sound's name is 1 to 4 bytes" $f "16s/${tab}tx${tab}/${tab}txxxx${tab}/"
bad "the first sound not the pause" "$f:12: the pause is the first sound declared" $f "12s/pause/reply/"
bad "a second pause" "$f:13: the pause is the first sound declared" $f "13s/reply/pause/"
bad "a sound called _" "$f:16: '_' is how level files print the pause" $f "16s/${tab}tx${tab}/${tab}_${tab}/"
bad "a sound twice" "$f:14: sound 'a' is declared twice" $f "14s/${tab}i${tab}/${tab}a${tab}/"
bad "no sound at all" "an inventory has at least one symbol and the pause" $f "12,17d"
bad "a row of four fields" "$f:7: a row is 'phoneme' or 'sound', a symbol or a name, and flags" $f "7s/\$/${tab}more/"

# ---- features ---------------------------------------------------------------------------------------
f=phones-features.tsv
copy; rm "$d/phones.tsv"
refuse "features with no inventory" "$f: features are said of an inventory, and no file of kind inventory was given"
bad "a symbol the inventory lacks" "$f:7: phoneme 'q' is not declared in the inventory" $f "7s/${tab}a${tab}/${tab}q${tab}/"
bad "a symbol said twice" "$f:8: phoneme 'a' already has its class and features" $f "8s/${tab}i${tab}/${tab}a${tab}/"
bad "an unknown class" "$f:9: 'plosive' is not a class of sound" $f "9s/stop/plosive/"
bad "an unknown place" "$f:9: 'place=nowhere' is not a feature" $f "9s/place=alveolar/place=nowhere/"
bad "a feature twice" "$f:7: 'voiced' is not a feature, or is given twice" $f "7s/voiced/voiced voiced/"
bad "the class pause for a sound that is not the pause" "$f:13: the class pause is the pause's" $f "13s/vowel/pause/"
bad "a sound with no class (totality)" "$f: sound 'tx' of the inventory has no class and features" $f "/^sound${tab}tx${tab}/d"
bad "a symbol with no class (totality)" "$f: symbol 'ng' of the inventory has no class and features" $f "/^phoneme${tab}ng${tab}/d"

# ---- mouth ------------------------------------------------------------------------------------------
f=mouth.tsv
bad "[bound] a mouth row for a sound the inventory lacks" "$f:7: sound 'q' is not declared in the inventory" $f "7s/^a${tab}/q${tab}/"
add "[bound] a mouth row for a sound no reply names" "$f:11: sound 'tx' is never named by a reply" $f "tx${tab}1${tab}2${tab}3${tab}4${tab}5${tab}6${tab}7${tab}8"
add "[bound] a mouth row for the pause, which gets no reply here" "$f:11: sound '_' is never named by a reply" $f "_${tab}1${tab}2${tab}3${tab}4${tab}5${tab}6${tab}7${tab}8"
bad "a replied sound with no mouth row (totality)" "$f: sound 'n' is named by replies and has no mouth shape" $f "/^n${tab}/d"
bad "a mouth value beyond a byte" "$f:7: mouth value '256' is not a number from 0 to 255" $f "7s/${tab}200${tab}/${tab}256${tab}/"
bad "a mouth row twice" "$f:8: sound 'a' already has its mouth shape" $f "8s/^i${tab}/a${tab}/"
bad "seven mouth values" "$f:7: a row is a sound's name and the eight mouth values" $f "7s/${tab}40\$//"
copy; rm "$d/phones.tsv" "$d/phones-features.tsv"
refuse "mouth shapes with no inventory" "$f: mouth shapes are said of an inventory"

# ---- presets ----------------------------------------------------------------------------------------
f=presets.tsv
bad "a ninth voice" "$f:7: '9' is not a preset voice" $f "7s/^reported${tab}1${tab}/reported${tab}9${tab}/"
bad "a voice twice" "$f:8: reported voice 1 is given twice" $f "8s/^reported${tab}2${tab}/reported${tab}1${tab}/"
bad "a speed beyond its range" "$f:7: speed '251' is outside its published range 0..250" $f "7s/${tab}60${tab}70\$/${tab}251${tab}70/"
bad "a gender beyond its range" "$f:7: gender '2' is outside its published range 0..1" $f "7s/^reported${tab}1${tab}0${tab}/reported${tab}1${tab}2${tab}/"
bad "a negative volume" "$f:7: volume '-1' is outside its published range 0..100" $f "7s/${tab}70\$/${tab}-1/"
bad "a voice missing (totality)" "$f: intext voice 8 is missing" $f "/^intext${tab}8${tab}/d"
bad "numbers for the fresh voice" "$f:23: 'fresh' is followed by 'differs'" $f "23s/.*/fresh${tab}same${tab}0${tab}10${tab}20${tab}30${tab}40${tab}50${tab}60${tab}70/"
add "the fresh voice twice" "$f:24: the fresh voice is given twice" $f "fresh${tab}same"
bad "a fresh voice of its own in a language not of the later lineage" "'fresh differs' and a language that is not of the later lineage" $f "23s/same/differs/"
copy
sed "9s/5\$/1/;13s/stress-2/later-lineage/" "$d/language.tsv" > "$d/language.tsv.new" && mv "$d/language.tsv.new" "$d/language.tsv"
refuse "a language of the later lineage whose fresh voice is the same" "'fresh same' and a language that is of the later lineage do not go together"
sed '23s/same/differs/' "$d/$f" > "$d/$f.new" && mv "$d/$f.new" "$d/$f"
accept "a language of the later lineage whose fresh voice differs"
grep -v '^fresh' "$d/$f" > "$d/$f.new" && mv "$d/$f.new" "$d/$f"
refuse "a language of the later lineage with no word of its fresh voice" "'fresh same' and a language that is of the later lineage do not go together"
bad "a row that is none of the three" "$f:7: a row begins 'reported', 'intext' or 'fresh', not 'reporting'" $f "7s/^reported/reporting/"
bad "nine numbers" "$f:7: a row is 'reported' or 'intext', a voice 1..8 and the eight numbers" $f "7s/\$/${tab}5/"

# ---- setup ------------------------------------------------------------------------------------------
f=setup.tsv
bad "[bound] a set-up for a voice that is no preset" "$f:7: this voice is none of the language's presets" $f "7s/^voice${tab}0${tab}10${tab}/voice${tab}0${tab}99${tab}/"
bad "[bound] a set-up at a rate that is not native" "$f:7: '22050' is not a native rate" $f "7s/${tab}8000\$/${tab}22050/"
bad "[bound] a set-up at 16000 Hz" "$f:7: '16000' is not a native rate" $f "7s/${tab}8000\$/${tab}16000/"
copy
{   # seventeen set-ups: the eight reported presets at both rates, and the eighth in-text one
    sed -n '1,6p' "$BASE/$f"
    for rate in 8000 11025; do
        v=0
        while [ $v -lt 8 ]; do
            printf 'voice\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n' $((v % 2)) $((10 + v)) $((20 + v)) $((30 + v)) $((40 + v)) $((50 + v)) $((60 + v)) $((70 + v)) $rate
            sed -n '8,10p' "$BASE/$f" | sed "s/SR=8000/SR=$rate/"
            v=$((v + 1))
        done
    done
} > "$d/$f"
accept "sixteen set-ups: eight presets at two rates"
printf 'voice\t1\t17\t27\t37\t47\t57\t68\t77\t8000\n' >> "$d/$f"
sed -n '8,10p' "$BASE/$f" >> "$d/$f"
refuse "[bound] a seventeenth set-up" "$f:71: a 17th set-up"
bad "a voice and rate twice" "$f:11: this voice at this rate already has a set-up" $f "11s/${tab}11025\$/${tab}8000/;12s/SR=11025/SR=8000/"
bad "a setting missing" "$f:7: the set-up lacks the setting GV" $f "8s/ GV=60//"
bad "no volume" "$f:7: the set-up lacks its volume" $f "9d"
bad "a frame position with no value (totality)" "$f:7: the set-up lacks a value for frame position ATV" $f "10s/ ATV=[0-9]*//"
bad "a value for a position a track drives" "$f:10: F1 is driven by a track: the set-up has no value for it" $f "10s/\$/ F1=500/"
bad "a value for the frame period" "$f:10: UI is the frame period" $f "10s/\$/ UI=5/"
bad "a position twice" "$f:10: frame position ATV is given twice" $f "10s/\$/ ATV=1/"
bad "a position the frame lacks" "$f:10: 'XYZ' is not a position of the frame" $f "10s/\$/ XYZ=1/"
bad "a setting the synthesiser lacks" "$f:8: 'GX' is not a setting of the synthesiser" $f "8s/GV=60/GX=60/"
bad "a setting twice" "$f:8: the setting GV is given twice" $f "8s/\$/ GV=61/"
bad "a rate that is not the set-up's own" "$f:7: the set-up was read at 8000 Hz and its SR is 11025" $f "8s/SR=8000/SR=11025/"
bad "nine formants" "$f:7: NF is the number of formants, 1 to 8" $f "8s/NF=5/NF=9/"
bad "rows before any voice" "$f:7: a set-up begins with its 'voice' row" $f "7d"
bad "a head size beyond its range" "$f:7: head size '101' is outside its published range 0..100" $f "7s/^voice${tab}0${tab}10${tab}/voice${tab}0${tab}101${tab}/"
bad "a value that is no number" "$f:9: the volume is one whole number" $f "9s/90/loud/"
copy; rm "$d/presets.tsv"
refuse "set-ups with no presets to hold them to" "$f: a set-up is that of one of the language's presets, and no file of kind presets was given"

# ---- codes ------------------------------------------------------------------------------------------
f=codes.tsv
bad "[bound] a column that is no code column" "$f:7: 'pause_ms' is not one of the segment tool's code and level columns" $f "7s/^p_type/pause_ms/"
bad "[bound] a duration under a made-up column" "$f:7: 'p_len' is not one of the segment tool's code and level columns" $f "7s/^p_type/p_len/"
add "[bound] a reserved row in a language's own file" "$f:11: 'nuclear-min' of column 'w_accent' is a reserved row: it belongs in codes-core.tsv" $f "w_accent${tab}nuclear-min${tab}3${tab}made up"
add "[bound] a row of the language's own in the reserved file" "codes-core.tsv:8: 'content' of column 'w_type' is not a row shared code reads" codes-core.tsv "w_type${tab}content${tab}-1${tab}made up"
add "[bound] a row twice in one file" "$f:11: category 'statement' of column 'p_type' is given twice" $f "p_type${tab}statement${tab}1${tab}made up"
copy; cp "$d/$f" "$d/codes-more.tsv"
refuse "[bound] a row in two files" "codes.tsv:7: category 'statement' of column 'p_type' is given twice"
add "[bound] a reserved row twice" "codes-core.tsv:8: category 'nuclear-min' of column 'w_accent' is given twice" codes-core.tsv "w_accent${tab}nuclear-min${tab}3${tab}made up"
copy; printf 'w_accent\taccent-min\t3\tmade up\n' >> "$d/codes-core.tsv"
accept "the least accent level equal to the nuclear one, the optional reserved row"
copy; printf 'w_accent\taccent-min\t-2\tmade up\n' >> "$d/codes-core.tsv"
accept "the least accent level below the nuclear one"
add "[bound] the least accent level above the nuclear one" "'accent-min' of column 'w_accent' is 4, above 'nuclear-min' (3): the nuclear level is an accent" codes-core.tsv "w_accent${tab}accent-min${tab}4${tab}made up"
add "[bound] the optional reserved row in a language's own file" "$f:11: 'accent-min' of column 'w_accent' is a reserved row: it belongs in codes-core.tsv" $f "w_accent${tab}accent-min${tab}1${tab}made up"
add "[bound] the optional reserved row twice" "codes-core.tsv:9: category 'accent-min' of column 'w_accent' is given twice" codes-core.tsv "w_accent${tab}accent-min${tab}1${tab}made up
w_accent${tab}accent-min${tab}2${tab}made up"
bad "a name that begins clarus-" "$f:7: name 'clarus-stmt' is reserved" $f "7s/statement/clarus-stmt/"
bad "a reserved name in another column" "$f:10: name 'nuclear-min' is reserved" $f "10s/content/nuclear-min/"
copy
{ sed -n '1,6p' "$BASE/$f"; i=0; while [ $i -lt 256 ]; do printf 'w_type\tc%d\t%d\tmade up\n' $i $i; i=$((i + 1)); done; } > "$d/$f"
refuse "[bound] more rows than a plan has categories" "$f:262: more than 256 rows"
bad "a number that is none" "$f:7: 'one' is not a whole number" $f "7s/${tab}1${tab}/${tab}one${tab}/"
bad "no text that shows the number" "$f:7: a row is the tool's column, our name for the category" $f "7s/${tab}made up\$//"
bad "a name too long" "$f:7: a column is 1 to 11 printable characters and a name 1 to 15" $f "7s/statement/a-name-of-sixteen/"

# ---- table ------------------------------------------------------------------------------------------
f=text-abbr.tsv
bad "a row with a field too few" "$f:8: the row has 2 fields and the table has 3" $f "8s/${tab}1\$//"
bad "a bad escape" "$f:8: field 2 has a bad escape" $f '8s/doctor/doc\\qtor/'
bad "an escape for the zero byte" "$f:8: field 2 has a bad escape" $f '8s/doctor/doc\\x00tor/'
copy; mv "$d/$f" "$d/text-Bad_Name.tsv"
refuse "a file whose name cannot name a table" "text-Bad_Name.tsv: 'Bad_Name' cannot name a table"
copy; sed 's/^#: kind table$/#: kind table a-name-that-is-far-too-long/' "$d/$f" > "$d/$f.new" && mv "$d/$f.new" "$d/$f"
refuse "a table name too long for a section" "cannot name a table"
# Two files of one table are merged; they must agree on the number of fields.
copy
{ sed -n '1,6p' "$BASE/$f"; printf 'Qvs\tquevns\t1\n'; } > "$d/more-abbr.tsv"
accept "two files of one table"
n=$((n + 1))
if "$DATAC" -o "$T/merged.pack" "$d"/* 2>/dev/null && "$DATAC" --dump "$T/merged.pack" --as table:abbr > "$T/merged.txt"; then
    [ "$(wc -l < "$T/merged.txt")" -eq 7 ] && grep -q "^Qvs${tab}quevns${tab}1\$" "$T/merged.txt" ||
        { echo "FAIL two files of one table: the rows of both are not in the pack:"; sed 's/^/    /' "$T/merged.txt"; fail=1; }
else
    echo "FAIL two files of one table: not compiled"; fail=1
fi
{ sed -n '1,6p' "$BASE/$f"; printf 'Qvs\tquevns\n'; } > "$d/more-abbr.tsv"
refuse "two files of one table that disagree" "text-abbr.tsv:7: the row has 3 fields and the table has 2"

[ $fail -eq 0 ] && echo "t_kinds: $n cases, each refused or accepted for its own reason"
exit $fail
