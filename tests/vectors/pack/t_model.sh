#!/bin/sh
# t_model.sh BUILD_DIR -- what clarus-datac checks in a model's text form (*.clm), and what it
# answers when asked about a compiled one.
#
# The engine's feature lists depend on the active build, so to keep this test invariant, the
# models here use standalone schema lists supplied via --schema, paired with the fixture pack
# tests/vectors/pack/packs/all. Every case creates temporary valid and invalid models under the
# build directory and checks that invalid models fail with file, line, and clear diagnostics
# (docs/FORMATS.md):
#   - all referenced symbols declared (vocabularies, sets, shapes, anchors, records, pools, tables,
#     feature sets, tracks, inventory phonemes/sounds, language code categories);
#   - every feature exists with expected kind and vocabulary;
#   - totality (both branches covered, full sound vocabularies, complete table grids);
#   - range limits (16-bit record values, non-negative durations, max 8 points per shape, unit
#     time-form fractions, valid form expressions);
#   - no unused declarations, plus model check lines;
#   - measured model '#: output' statistics: entries count match, quarter-entry/context limit,
#     unseen_exact, and unseen_n floor.
# Also checks name-based feature binding across schema permutations and --explain output.
set -u
B=${1:?usage: t_model.sh BUILD_DIR}
DATAC=$B/host/clarus-datac
BASE=tests/vectors/pack/packs/all
T=$B/tests/tmp/pack-model
P=$T/p/tests/vectors/pack/packs/x       # the model that compiles, in a fixture pack's place
tab=$(printf '\t')
fail=0
n=0
k=0
rm -rf "$T"
mkdir -p "$P"

# ---- the lists, and four other states of them --------------------------------------------------------
cat > "$T/schema-a.txt" <<'EOF'
# SET NAME int | SET NAME cat VOCABULARY, in the order of the list
local ph cat sound
local next cat sound
local stress cat stress
local dur int
local pos cat pos
local kind cat code
local len int
local prev cat phoneme
pause len int
EOF
sed '2a\
local newfeat int' "$T/schema-a.txt" > "$T/schema-added-before.txt"
{ sed 's/^local pos cat pos$/local place cat place/' "$T/schema-a.txt"; echo 'local extra cat bool'; } > "$T/schema-added-after.txt"
grep -v '^local dur int$' "$T/schema-a.txt" > "$T/schema-removed.txt"
sed 's/^local dur int$/local dur cat stress/' "$T/schema-a.txt" > "$T/schema-kind.txt"
sed 's/^local stress cat stress$/local stress cat pos/' "$T/schema-a.txt" > "$T/schema-vocab.txt"
sed 's/^local next cat sound$/local following cat sound/' "$T/schema-a.txt" > "$T/schema-renamed.txt"

# ---- the model that compiles ----------------------------------------------------------------------------
for f in "$BASE"/*; do
    case $f in *.clm) ;; *) cp "$f" "$P"/ ;; esac
done
cat > "$P/m.clm" <<'EOF'
#: clarus-data 1
#: kind model
#: lang zz
#: origin authored
#: source own invention: a model for the tests of the compiler
vocab snd sound \xA4=0 a=1 i=2 t=3 tx=4 n=5
special snd edge=-1
vocab st stress none=0 primary=1 secondary=2
vocab ptype code:p_type statement=1 yes-no=2
vocab phn phoneme a=0 i=1 t=2 n=3 ng=4
uses local ph cat snd
uses local next cat snd
uses local stress cat st
uses local dur int
uses local kind cat ptype
uses local prev cat phn
set vowels snd a i
set stops snd t tx edge
shape flat S
shape rise S A>B@1/3 B-5
pool marks shaped
    rec low flat 100
    rec up rise 100 250 300
end
pool pairs plain snd
    rec ab a i
end
tree lead local ms
    ? ph in vowels
    | ? dur < 50
    | | = 10
    | | = 20
    | ? next in stops
    | | = 30
    | | ? stress is primary
    | | | = 40
    | | | = 50
end
tree F1 local record marks track
    ? ph in vowels
    | = up
    | = low
end
tree pair local record pairs
    = ab
end
table bykind int by local kind
    row statement 7
    row yes-no 9
end
table grid ms by local stress kind
    cols statement yes-no
    row none 1 2
    row primary 3 4
    row secondary 5 6
end
table speed int
    row 0 100
    row 1 80
end
form scale 2
    lookup speed $1
    scale $0 100
end
tree bias local int
    ? prev is ng
    | = 1
    | = 0
end
check lead ph=a dur=49 -> 10 @0
check lead ph=t next=tx -> 30 @2
check lead ph=t next=a stress=primary -> 40 @3
check lead ph=n next=edge -> 30 @2
check F1 ph=i -> up @0
check bykind kind=yes-no -> 9 @1
check grid stress=primary kind=yes-no -> 4 @3
check scale $0=50 $1=1 -> 40
EOF

# ln PATTERN: the line of the model that compiles on which PATTERN first stands
ln() { grep -n -e "$1" "$P/m.clm" | head -n 1 | cut -d: -f1; }

run() {     # run ARGS...: clarus-datac with the lists of schema-a; output in $out, status in $rc
    out=$("$DATAC" --schema "$T/schema-a.txt" "$@" 2>&1); rc=$?
}
copy() {    # a fresh copy of the model that compiles and its files; its directory is in $d
    k=$((k + 1))
    d=$T/c$k/tests/vectors/pack/packs/x
    mkdir -p "$d"
    cp "$P"/* "$d"/
}
refuse() {  # refuse WHAT FRAGMENT: the files of $d are refused with a message that holds FRAGMENT
    n=$((n + 1))
    run --check "$d"/*
    if [ $rc -ne 1 ]; then
        echo "FAIL $1: exit status $rc where a refusal (1) was expected"; echo "$out" | sed 's/^/    /'; fail=1
        return
    fi
    case $out in
        *"$2"*) ;;
        *) echo "FAIL $1: refused, but not for the reason expected ('$2'):"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}
bad() {     # bad WHAT FRAGMENT SED-SCRIPT: the model edited so is refused for FRAGMENT
    copy
    sed "$3" "$P/m.clm" > "$d/m.clm"
    refuse "$1" "$2"
}
has() {     # has WHAT FRAGMENT: $out holds FRAGMENT
    n=$((n + 1))
    case $out in
        *"$2"*) ;;
        *) echo "FAIL $1: '$2' is not in:"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}

n=$((n + 1))
run -o "$T/a.pack" "$P"/*
[ $rc -eq 0 ] || { echo "FAIL the model that compiles: refused:"; echo "$out" | sed 's/^/    /'; echo "t_model: nothing else can be tried"; exit 1; }

# ---- every symbol used is declared --------------------------------------------------------------------
bad "a vocabulary that is not declared" "m.clm:$(ln '^uses local ph'): vocabulary 'sounds' is not declared" 's/^uses local ph cat snd$/uses local ph cat sounds/'
bad "a set over a vocabulary that is not declared" "m.clm:$(ln '^set vowels'): 'set' is followed by a name, a vocabulary declared above" 's/^set vowels snd/set vowels sndx/'
bad "a set that is not declared" "m.clm:$(ln '? ph in vowels'): set 'vowelz' is not declared" "$(ln '? ph in vowels')s/vowels/vowelz/"
bad "a shape that is not declared" "m.clm:$(ln 'rec up'): shape 'risen' is not declared" 's/rec up rise /rec up risen /'
bad "an anchor the list lacks" "m.clm:$(ln '^shape rise'): 'Q' is not an anchor" 's/^shape rise S A>B/shape rise S Q>B/'
bad "a second anchor the list lacks" "m.clm:$(ln '^shape rise'): 'BB' is not an anchor" 's/^shape rise S A>B@/shape rise S A>BB@/'
bad "a record that is not in the pool" "m.clm:$(ln '| = up'): record 'upp' is not in pool 'marks'" 's/| = up$/| = upp/'
bad "a pool that is not declared" "m.clm:$(ln '^tree F1'): pool 'marx' is not declared" 's/^tree F1 local record marks/tree F1 local record marx/'
bad "a feature set the engine lacks" "m.clm:$(ln '^tree lead'): 'locale' is not a feature set of the engine" 's/^tree lead local ms/tree lead locale ms/'
bad "a table that is not declared" "m.clm:$(ln 'lookup speed'): 'lookup' is followed by a table declared above" 's/lookup speed /lookup speedy /'
bad "a track no frame has" "m.clm:$(ln '^tree F1'): 'G9' is not a track" 's/^tree F1 local/tree G9 local/'
bad "a track's tree named for a position no track drives" "'B6' is not a track" 's/^tree F1 local/tree B6 local/'
bad "a sound the inventory lacks" "m.clm:$(ln '^vocab snd'): sound 'q' is not declared in the inventory" 's/ a=1 / q=1 /'
bad "a phoneme the inventory lacks" "m.clm:$(ln '^vocab phn'): phoneme 'ngx' is not declared in the inventory" 's/ ng=4$/ ngx=4/'
bad "a sound numbered otherwise than the inventory numbers it" "sound 'a' is number 1 in the inventory; the model assumes 2: it was fitted against another inventory" 's/ a=1 i=2 / a=2 i=1 /'
bad "a category the codes lack" "m.clm:$(ln '^vocab ptype'): category 'question' of column 'p_type' is not in the language's codes" 's/ statement=1 / question=1 /'
bad "a category numbered otherwise than the codes number it" "category 'statement' of column 'p_type' is 1 in the language's codes; the model assumes 3" 's/ statement=1 / statement=3 /'
bad "a member that is no symbol of its vocabulary" "m.clm:$(ln '^set vowels'): 'ii' is neither a symbol of vocabulary 'snd' nor a number" 's/^set vowels snd a i$/set vowels snd a ii/'
bad "a check of an output that is not defined" "'check' is followed by an output defined above" 's/^check lead ph=a /check leed ph=a /'
bad "a vocabulary the engine lacks" "m.clm:$(ln '^vocab st '): 'stresses' is not a vocabulary of the engine's feature lists" 's/^vocab st stress /vocab st stresses /'
bad "a statement that is none" "'frobnicate' does not begin a statement of a model" '$a\
frobnicate x'
copy; rm "$d/phones.tsv" "$d/phones-features.tsv" "$d/mouth.tsv"
refuse "a vocabulary of sounds with no inventory" "a vocabulary of sounds is held to the inventory, and no file of kind inventory was given"

# ---- every feature named exists, with the kind and the vocabulary assumed -----------------------------
bad "a feature the lists lack" "m.clm:$(ln '^uses local dur'): the model reads feature 'length' of set 'local', which the engine's lists do not have" 's/^uses local dur int$/uses local length int/'
bad "a feature of another kind" "m.clm:$(ln '^uses local dur'): feature 'dur' of set 'local' is an integer in the engine's lists; the model assumes a category" 's/^uses local dur int$/uses local dur cat st/'
bad "a feature of another vocabulary" "m.clm:$(ln '^uses local stress'): feature 'stress' of set 'local' has the vocabulary 'stress' in the engine's lists; the model assumes 'sound'" 's/^uses local stress cat st$/uses local stress cat snd/'
bad "a feature of another set" "the model reads feature 'dur' of set 'pause', which the engine's lists do not have" 's/^uses local dur int$/uses pause dur int/'
bad "a feature read and not listed" "m.clm:$(($(ln '? dur < 50') - 1)): feature 'dur' of set 'local' is read here and no 'uses' line names it" '/^uses local dur int$/d'
bad "a feature listed twice" "feature 'dur' of set 'local' is listed twice" 's/^uses local dur int$/&\n&/'
bad "an order test on a category" "m.clm:$(ln '? dur < 50'): feature 'stress' is a category: it is tested with 'in' or 'is', not '<'" 's/? dur < 50/? stress < 50/'
bad "a set of one vocabulary tested on a feature of another" "set 'vowels' is over vocabulary 'snd', and feature 'stress' has another" "$(ln '? ph in vowels')s/? ph in vowels/? stress in vowels/"
bad "a set tested on an integer" "set 'vowels' is over vocabulary 'snd', and feature 'dur' is an integer" "$(ln '? ph in vowels')s/? ph in vowels/? dur in vowels/"

# ---- totality ------------------------------------------------------------------------------------------
bad "a test with one branch" "tree 'lead' is not complete: 1 of its tests has no second branch" '/| | | = 50/d'
bad "a node written at another depth than its place" "m.clm:$(ln '| | = 20'): the node is written at depth 1 and the order of the tree puts it at depth 2" 's/    | | = 20$/    | = 20/'
bad "a node after the tree is complete" "m.clm:$(($(ln '| = low') + 1)): the tree is complete above; this node has no place in it" 's/    | = low$/&\n    | = low/'
bad "a tree of no node" "tree 'pair' is not complete" '/^    = ab$/d'
bad "a vocabulary of sounds that lacks one" "m.clm:$(ln '^vocab snd'): vocabulary 'snd' has no place for sound 'n' of the inventory" 's/ n=5$//'
bad "a vocabulary of phonemes that lacks one" "m.clm:$(ln '^vocab phn'): vocabulary 'phn' has no place for phoneme 'n' of the inventory" 's/ t=2 n=3 ng=4$/ t=2 ng=4/'
bad "a table with no row for a member of its key" "m.clm:$(ln '^table bykind'): table 'bykind' has no row for 'yes-no' of vocabulary 'ptype'" '/^    row yes-no 9$/d'
bad "a table with no row for a member of its first key" "table 'grid' has no row for 'secondary' of vocabulary 'st'" '/^    row secondary 5 6$/d'
bad "a table with no column for a member of its second key" "table 'grid' has no column for 'yes-no' of vocabulary 'ptype'" 's/^    cols statement yes-no$/    cols statement/;s/^    row none 1 2$/    row none 1/;s/^    row primary 3 4$/    row primary 3/;s/^    row secondary 5 6$/    row secondary 5/'
bad "a block with no end" "the block that begins here has no 'end'" '/^tree bias local int$/,/^end$/{/^end$/d;}'
bad "a table with no row" "table 'speed' has no row" '/^    row [01] [0-9]*$/d'
bad "a form with no step" "form 'scale' has no step" '/^    lookup speed/d;/^    scale \$0 100$/d'

# ---- ranges --------------------------------------------------------------------------------------------
bad "a record value beyond 16 bits" "m.clm:$(ln 'rec up'): value 40000 of record 'up' does not fit in 16 bits" 's/rec up rise 100 250 300/rec up rise 100 250 40000/'
bad "a record value below 16 bits" "value -32769 of record 'up' does not fit in 16 bits" 's/rec up rise 100 250 300/rec up rise 100 250 -32769/'
bad "a negative duration in a leaf" "m.clm:$(ln '| | = 10'): a duration is not negative, and this leaf is -10" 's/    | | = 10$/    | | = -10/'
bad "a negative duration in a cell" "m.clm:$(ln 'row none 1 2'): a duration is not negative, and this cell is -1" 's/row none 1 2/row none -1 2/'
bad "a shape of nine points" "m.clm:$(ln '^shape flat'): shape 'flat' has 9 points; a track writes at most 8 for one segment" 's/^shape flat S$/shape flat S S S S S S S S S/'
bad "a record that has not a value for each point" "shape 'flat' has 1 points and the record gives 2 values" 's/rec low flat 100$/rec low flat 100 200/'
bad "a fraction above one" "m.clm:$(ln '^shape rise'): the way from one anchor to the other is a fraction NUM/DEN" 's|A>B@1/3|A>B@3/2|'
bad "a denominator above the limit" "is a fraction NUM/DEN with DEN from 1 to 100" 's|A>B@1/3|A>B@1/101|'
bad "a denominator of nought" "is a fraction NUM/DEN" 's|A>B@1/3|A>B@1/0|'
bad "a percentage where a fraction is asked" "is a fraction NUM/DEN" 's|A>B@1/3|A>B@33|'
bad "a second anchor and no fraction" "a time form that goes towards a second anchor says how far" 's|A>B@1/3|A>B|'
bad "an offset that is no number" "'-x' is not an offset in milliseconds" 's/ B-5$/ B-x/'
bad "a form of nine steps" "a form has at most 8 steps" 's/^    scale \$0 100$/&\n    add 1\n    add 1\n    add 1\n    add 1\n    add 1\n    add 1\n    add 1/'
bad "a form of nine inputs" "'form' is followed by a name and the number of its inputs, at most 8" 's/^form scale 2$/form scale 9/'
bad "an input the form has not" "'\$2' is not an operand" 's/^    scale \$0 100$/    scale $2 100/'
bad "a division by nought" "'scale' divides by its second operand, and it is 0" 's/^    scale \$0 100$/    scale $0 0/'
bad "an empty range" "'clamp' to an empty range: 5 is above 1" 's/^    scale \$0 100$/&\n    clamp 5 1/'
bad "a step that is none" "'divide' is not a step of a form" 's/^    scale \$0 100$/    divide $0 100/'
bad "a lookup with a key too many" "table 'speed' has one key" 's/lookup speed \$1$/lookup speed $1 $0/'
bad "a row key twice" "row key 'statement' is given twice" 's/^    row yes-no 9$/    row statement 9/'
bad "a row with a value too few" "m.clm:$(ln 'row none 1 2'): a row is its key and 2 values" 's/row none 1 2/row none 1/'
bad "rows before the columns are named" "a table with two keys names its columns ('cols') before its rows" '/^    cols statement yes-no$/d'
bad "a member twice in a set" "'a' is in set 'vowels' already" 's/^set vowels snd a i$/set vowels snd a i a/'
bad "a number twice in a vocabulary" "vocabulary 'st' already has the symbol 'secondary' or the number 1" 's/ secondary=2$/ secondary=1/'
bad "an output defined twice" "output 'pair' is defined twice" 's/^tree pair local record pairs$/tree pair local int\n    = 1\nend\n&/'
bad "a pooled row written twice" "record 'low2' repeats record 'low'" 's/^    rec low flat 100$/&\n    rec low2 flat 100/;s/^tree pair local record pairs$/tree F2 local record marks track\n    = low2\nend\n&/'
bad "a model's name that cannot name a section" "cannot name a model" 's/^#: kind model$/#: kind model A_Model/'

# ---- nothing declared and left unused -----------------------------------------------------------------
bad "a feature listed and not read" "feature 'len' is listed and nothing reads it" 's/^uses local dur int$/&\nuses local len int/'
bad "a set no tree tests" "set 'spare' is declared and no tree tests it" 's/^set vowels snd a i$/&\nset spare snd n/'
bad "a shape no record has" "shape 'extra' is declared and no record has it" 's/^shape flat S$/&\nshape extra B/'
bad "a record no leaf names" "record 'spare' is declared and no leaf names it" 's/^    rec low flat 100$/&\n    rec spare flat 5/'

# ---- the model's own check lines ----------------------------------------------------------------------
bad "a check line with another answer" "m.clm:$(ln '^check lead ph=a'): check: 'lead' answers 10 (entry 0), and the line says 11" 's/^check lead ph=a dur=49 -> 10 @0$/check lead ph=a dur=49 -> 11 @0/'
bad "a check line with another entry" "check: 'lead' answers from entry 0, and the line says entry 1" 's/^check lead ph=a dur=49 -> 10 @0$/check lead ph=a dur=49 -> 10 @1/'
bad "a check line with another record" "check: tree 'F1' does not answer record 'low' here" 's/^check F1 ph=i -> up @0$/check F1 ph=i -> low/'
bad "a check line with another value of a form" "check: form 'scale' gives 40, and the line says 41" 's/-> 40$/-> 41/'
bad "a check line where the form has no value" "check: form 'scale' gives no value for these inputs" 's/^check scale \$0=50 \$1=1 -> 40$/check scale $0=50 $1=7 -> 40/'
bad "a check line where the table has no answer" "check: 'bykind' has no answer for these features" 's/^check bykind kind=yes-no -> 9 @1$/check bykind kind=5 -> 9/'
bad "a check line with a feature the model does not use" "feature 'durr' of set 'local' is not one the model uses" 's/^check lead ph=a dur=49 /check lead ph=a durr=49 /'
bad "a check line with a value that is none" "'zz' is not a value of feature 'ph'" 's/^check lead ph=a dur=49 /check lead ph=zz dur=49 /'
bad "a check line of a table no feature keys" "table 'speed' is not keyed by features" '$a\
check speed -> 100'

# ---- a measured model says how much of a model it is --------------------------------------------------
M=$T/m/lang/enus/data
mkdir -p "$M"
cat > "$M/timing.clm" <<'EOF'
#: clarus-data 1
#: kind model
#: lang enus
#: origin measured
#: source measured parameters
#: corpus made up for this test n=9000
#: tool none @ 0
#: output lead class=tree observations=9000 contexts=40 entries=3 unseen_n=1000 unseen_exact=1.000000
#: output base class=constant observations=9000 contexts=1 entries=1 unseen_n=1000 unseen_exact=1.0
#: output grid class=table observations=9000 contexts=100 entries=4 unseen_n=5000 unseen_exact=0.99
#: output rate class=form observations=9000 contexts=50 entries=2 unseen_n=1000 unseen_exact=1 fit_exact=1
#: result fit_exact=1.000000
uses local dur int
uses local len int
tree lead local ms
    ? dur < 50
    | = 10
    | ? dur < 100
    | | = 20
    | | = 30
end
tree base local int
    = 5
end
table grid int by local dur len
    cols 0 1
    row 0 1 2
    row 1 3 4
end
form rate 1
    scale 3 4
    add 1
end
EOF
measured() {    # measured WHAT FRAGMENT SED-SCRIPT: the measured model edited so is refused for FRAGMENT
    k=$((k + 1))
    d=$T/c$k/lang/enus/data
    mkdir -p "$d"
    sed "$3" "$M/timing.clm" > "$d/timing.clm"
    refuse "$1" "$2"
}
n=$((n + 1))
run --check "$M/timing.clm"
[ $rc -eq 0 ] || { echo "FAIL a measured model with nothing wrong: refused:"; echo "$out" | sed 's/^/    /'; fail=1; }
measured "an output the header does not describe" "timing.clm:29: output 'rate' of a measured model has no '#: output' line" '/^#: output rate /d'
measured "entries that are not the body's (a tree's leaves)" "timing.clm:8: the header says output 'lead' spends 2 entries, and the model spends 3" '8s/entries=3/entries=2/'
measured "entries that are not the body's (a table's cells)" "the header says output 'grid' spends 3 entries, and the model spends 4" '10s/entries=4/entries=3/'
measured "entries that are not the body's (a form's steps)" "the header says output 'rate' spends 1 entries, and the model spends 2" '11s/entries=2/entries=1/'
measured "a class that is not the body's" "the header says output 'lead' is of class table, and the model defines it as a tree" '8s/class=tree/class=table/'
measured "a constant that is a tree of three leaves" "the header says output 'lead' is of class constant, and the model defines it as a tree" '8s/class=tree/class=constant/'
measured "a tree that spends more than a quarter of an entry a context" "timing.clm:8: output lead: 3 entries for 11 distinct contexts is more than a quarter" '8s/contexts=40/contexts=11/'
measured "a table that spends more than a quarter of an entry a context" "output grid: 4 entries for 15 distinct contexts is more than a quarter" '10s/contexts=100/contexts=15/'
# The least tree, two leaves and one test, is what the quarter does not judge over three contexts
# or more; a tree of more leaves, or two over fewer contexts, is judged as ever.
LEAST='/^    | ? dur < 100$/d; /^    | | = 20$/d; s/^    | | = 30$/    | = 30/'
measured_ok() {  # measured_ok WHAT SED-SCRIPT: the measured model edited so compiles
    k=$((k + 1))
    d=$T/c$k/lang/enus/data
    mkdir -p "$d"
    sed "$2" "$M/timing.clm" > "$d/timing.clm"
    n=$((n + 1))
    run --check "$d/timing.clm"
    [ $rc -eq 0 ] || { echo "FAIL $1: refused:"; echo "$out" | sed 's/^/    /'; fail=1; }
}
measured_ok "the least tree (two leaves) over three contexts" "$LEAST; 8s/contexts=40/contexts=3/; 8s/entries=3/entries=2/"
measured_ok "the least tree over fifteen contexts" "$LEAST; 8s/contexts=40/contexts=15/; 8s/entries=3/entries=2/"
measured "two leaves over two contexts" "timing.clm:8: output lead: 2 entries for 2 distinct contexts is more than a quarter" "$LEAST; 8s/contexts=40/contexts=2/; 8s/entries=3/entries=2/"
measured "three leaves over three contexts" "timing.clm:8: output lead: 3 entries for 3 distinct contexts is more than a quarter" '8s/contexts=40/contexts=3/'
# The second ground (docs/FORMATS.md): a tree over the quarter stands when its header
# says ground=supportN with N at least 25, and is refused as ever with less, or with no ground.
measured_ok "a tree over the quarter on the second ground (support25)" '8s/contexts=40/contexts=11/; 8s/$/ ground=support25/'
measured "a tree over the quarter with support24" "timing.clm:8: output lead: 3 entries for 11 distinct contexts is more than a quarter" '8s/contexts=40/contexts=11/; 8s/$/ ground=support24/'
measured "a ground not of the form supportN" "timing.clm:8: output lead: ground=lots is not of the form supportN" '8s/$/ ground=lots/'
measured "a tree of one leaf that says it is a tree, over three contexts" "output base: 1 entries for 3 distinct contexts is more than a quarter" '9s/class=constant/class=tree/; 9s/contexts=1 /contexts=3 /'
measured "no unseen_exact" "timing.clm:8: output lead: no unseen_exact=" '8s/ unseen_exact=1.000000//'
measured "unseen_n below the floor of a tree" "timing.clm:8: output lead: unseen_n=999 is below 1000, the least an output of class tree must have been tried on" '8s/unseen_n=1000/unseen_n=999/'
measured "unseen_n below the floor of a constant" "output base: unseen_n=10 is below 1000, the least an output of class constant" '9s/unseen_n=1000/unseen_n=10/'
measured "unseen_n below the floor of a table" "output grid: unseen_n=0 is below 1000, the least an output of class table" '10s/unseen_n=5000/unseen_n=0/'
measured "unseen_n below the floor of a form" "output rate: unseen_n=1 is below 1000, the least an output of class form" '11s/unseen_n=1000/unseen_n=1/'
measured "no unseen_n at all" "output lead: unseen_n=0 is below 1000" '8s/ unseen_n=1000//'
measured "more contexts than observations" "output lead: 40 distinct contexts cannot come from 30 observations" '8s/observations=9000/observations=30/'
measured "an output line for an output the model has not" "timing.clm:12: the header describes an output 'ghost' and the model has none of that name" '11s/.*/&\n#: output ghost class=tree observations=9 contexts=8 entries=1 unseen_n=1000 unseen_exact=1/'
measured "an output described twice" "output 'lead' is described twice" '8s/.*/&\n&/'
measured "a share above one" "output lead: unseen_exact=1.5 is not a share between 0 and 1" '8s/unseen_exact=1.000000/unseen_exact=1.5/'
measured "a class that is none" "output lead: class= must be constant, tree, form or table" '8s/class=tree/class=forest/'
measured "no observations" "output lead: observations=, contexts= and entries= must each be given" '8s/ observations=9000//'
measured "a word that is no key=value" "output lead: 'exact' is not of the form key=value" '8s/$/ exact/'

# ---- a tree's depth, written three ways ---------------------------------------------------------------
# The nodes of a tree may say how deep they lie by a run of `|` words (as the model above does), by
# one word `|N`, or not at all (the order of a tree with both branches to every test fixes it): the
# tree is written in the style its second node is. All three are the same model and the same compiled
# model. restyle MODE: the model that compiles, its trees' nodes written so, line for line.
restyle() {
    awk -v mode="$1" '{
        if (match($0, /^    (\| )*[?=] /)) {
            s = substr($0, 5); n = 0
            while (substr(s, 1, 2) == "| ") { n++; s = substr(s, 3) }
            if (mode == "number" && n > 0) print "    |" n " " s
            else print "    " s
        } else print
    }' "$P/m.clm"
}
restyle number > "$T/m-number.clm"
restyle none > "$T/m-none.clm"
"$DATAC" --schema "$T/schema-a.txt" --dump "$T/a.pack" --as model > "$T/depth-bars.txt" 2>&1
for style in number none; do
    copy
    cp "$T/m-$style.clm" "$d/m.clm"
    n=$((n + 1))
    run -o "$T/d-$style.pack" "$d"/*
    if [ $rc -ne 0 ]; then
        echo "FAIL the model with its depth written as $style: refused:"; echo "$out" | sed 's/^/    /'; fail=1
        continue
    fi
    "$DATAC" --schema "$T/schema-a.txt" --dump "$T/d-$style.pack" --as model > "$T/depth-$style.txt" 2>&1
    n=$((n + 1))
    cmp -s "$T/depth-bars.txt" "$T/depth-$style.txt" ||
        { echo "FAIL the model with its depth written as $style compiles to another model"; fail=1; }
done
n=$((n + 1))
grep -q '^    |2 ' "$T/m-number.clm" && ! grep -q '|' "$T/m-none.clm" ||
    { echo "FAIL the restyled models are not written as they should be"; fail=1; }
badx() {    # badx WHAT FRAGMENT SOURCE SED-SCRIPT: SOURCE edited so is refused for FRAGMENT
    copy
    sed "$4" "$3" > "$d/m.clm"
    refuse "$1" "$2"
}
copy; sed 's/^    ? ph in vowels$/    |0 ? ph in vowels/' "$T/m-number.clm" > "$d/m.clm"
n=$((n + 1)); run --check "$d"/*
[ $rc -eq 0 ] || { echo "FAIL a root written |0: refused:"; echo "$out" | sed 's/^/    /'; fail=1; }
badx "a number that is not the depth" "m.clm:$(ln '| | = 20'): the node is written at depth 3 and the order of the tree puts it at depth 2" "$T/m-number.clm" 's/^    |2 = 20$/    |3 = 20/'
badx "a number that is not the depth, below it" "m.clm:$(ln '| | = 20'): the node is written at depth 1 and the order of the tree puts it at depth 2" "$T/m-number.clm" 's/^    |2 = 20$/    |1 = 20/'
badx "a root at another depth than nought" "m.clm:$(ln '? ph in vowels'): the node is written at depth 1 and the order of the tree puts it at depth 0" "$T/m-number.clm" 's/^    ? ph in vowels$/    |1 ? ph in vowels/'
badx "a root written with bars" "m.clm:$(ln '? ph in vowels'): the first node of a tree is at depth 0: it is written with no depth, or |0" "$T/m-number.clm" 's/^    ? ph in vowels$/    | ? ph in vowels/'
badx "bars in a tree of numbers" "m.clm:$(ln '| | = 20'): this node gives its depth as bars, and the tree, from its second node on, as a number |N" "$T/m-number.clm" 's/^    |2 = 20$/    | | = 20/'
badx "no depth in a tree of numbers" "m.clm:$(ln '| | = 20'): this node gives its depth as no depth, and the tree, from its second node on, as a number |N" "$T/m-number.clm" 's/^    |2 = 20$/    = 20/'
badx "a number in a tree of bars" "m.clm:$(ln '| | = 20'): this node gives its depth as a number |N, and the tree, from its second node on, as bars" "$P/m.clm" 's/^    | | = 20$/    |2 = 20/'
badx "no depth in a tree of bars" "m.clm:$(ln '| | = 20'): this node gives its depth as no depth, and the tree, from its second node on, as bars" "$P/m.clm" 's/^    | | = 20$/    = 20/'
badx "a depth in a tree written without" "m.clm:$(ln '| | = 20'): this node gives its depth as a number |N, and the tree, from its second node on, as no depth" "$T/m-none.clm" 's/^    = 20$/    |2 = 20/'
badx "bars in a tree written without" "m.clm:$(ln '| | = 20'): this node gives its depth as bars, and the tree, from its second node on, as no depth" "$T/m-none.clm" 's/^    = 20$/    | | = 20/'
badx "a depth with a sign" "m.clm:$(ln '| | = 20'): a depth is written as one word |N" "$T/m-number.clm" 's/^    |2 = 20$/    |-2 = 20/'
badx "a depth that is no number" "m.clm:$(ln '| | = 20'): a depth is written as one word |N" "$T/m-number.clm" 's/^    |2 = 20$/    |two = 20/'
badx "a depth with a leading nought" "m.clm:$(ln '| | = 20'): a depth is written as one word |N" "$T/m-number.clm" 's/^    |2 = 20$/    |02 = 20/'
badx "a depth of ten digits" "m.clm:$(ln '| | = 20'): a depth is written as one word |N" "$T/m-number.clm" 's/^    |2 = 20$/    |1234567890 = 20/'
badx "a depth and bars together" "m.clm:$(ln '| | = 20'): a node is '? FEATURE in SET'" "$T/m-number.clm" 's/^    |2 = 20$/    |2 | = 20/'
badx "a node after the tree, written without depth" "m.clm:$(($(ln '| = low') + 1)): the tree is complete above; this node has no place in it" "$T/m-none.clm" 's/^    = low$/&\n    = low/'
badx "a test with one branch, written without depth" "tree 'lead' is not complete: 1 of its tests has no second branch" "$T/m-none.clm" '/^    = 50$/d'

# ---- binding by name -----------------------------------------------------------------------------------
# The same text compiles wherever its features stand in the lists ...
"$DATAC" --schema "$T/schema-a.txt" --dump "$T/a.pack" --as model > "$T/a.txt" 2>&1
out=$(cat "$T/a.txt")
has "the model binds dur where the lists have it" "uses local dur at 3 int"
has "the model binds kind where the lists have it" "uses local kind at 5 cat code"
n=$((n + 1))
if "$DATAC" --schema "$T/schema-added-before.txt" -o "$T/b.pack" "$P"/* 2> "$T/b.err"; then
    out=$("$DATAC" --schema "$T/schema-added-before.txt" --dump "$T/b.pack" --as model 2>&1)
    has "a feature added before it: ph has not moved" "uses local ph at 0 cat sound"
    has "a feature added before it: next has moved" "uses local next at 2 cat sound"
    has "a feature added before it: dur has moved" "uses local dur at 4 int"
    # ... and gives the same answers there.
    cat > "$T/q.txt" <<'EOF'
lead ph=1 dur=49
lead ph=1 dur=50
lead ph=3 next=4
lead ph=3 next=1 stress=1
lead ph=5 next=5 stress=2
F1 ph=2
F1 ph=0
bykind kind=2
grid stress=2 kind=1
scale $0=50 $1=1
EOF
    "$DATAC" --schema "$T/schema-a.txt" --eval m --pack "$T/a.pack" < "$T/q.txt" > "$T/qa.txt" 2>&1
    "$DATAC" --schema "$T/schema-added-before.txt" --eval m --pack "$T/b.pack" < "$T/q.txt" > "$T/qb.txt" 2>&1
    n=$((n + 1))
    printf '= 10 @0\n= 20 @1\n= 30 @2\n= 40 @3\n= 50 @4\n= 1 100 250 300 @0\n= 0 100 @1\n= 9 @1\n= 5 @4\n= 40\n' > "$T/qwant.txt"
    cmp -s "$T/qa.txt" "$T/qwant.txt" || { echo "FAIL --eval: not the answers worked out by hand:"; diff "$T/qwant.txt" "$T/qa.txt" | sed 's/^/    /'; fail=1; }
    n=$((n + 1))
    cmp -s "$T/qa.txt" "$T/qb.txt" || { echo "FAIL a feature added before it: the model answers otherwise:"; diff "$T/qa.txt" "$T/qb.txt" | sed 's/^/    /'; fail=1; }
else
    echo "FAIL a feature added before it: the model no longer compiles:"; sed 's/^/    /' "$T/b.err"; fail=1
fi
# ... and is refused, with the file and the feature named, when one is gone or has changed.
schema_refuses() {  # schema_refuses WHAT SCHEMA FRAGMENT
    n=$((n + 1))
    out=$("$DATAC" --schema "$T/$2" --check "$P"/* 2>&1); rc=$?
    [ $rc -eq 1 ] || { echo "FAIL $1: exit status $rc where a refusal (1) was expected"; fail=1; }
    case $out in
        *"$3"*) ;;
        *) echo "FAIL $1: not refused for '$3':"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}
schema_refuses "a feature removed" schema-removed.txt "m.clm:$(ln '^uses local dur'): the model reads feature 'dur' of set 'local', which the engine's lists do not have"
schema_refuses "a feature renamed" schema-renamed.txt "m.clm:$(ln '^uses local next'): the model reads feature 'next' of set 'local', which the engine's lists do not have"
schema_refuses "a feature that changed kind" schema-kind.txt "m.clm:$(ln '^uses local dur'): feature 'dur' of set 'local' is a category in the engine's lists; the model assumes an integer"
schema_refuses "a feature that changed vocabulary" schema-vocab.txt "m.clm:$(ln '^uses local stress'): feature 'stress' of set 'local' has the vocabulary 'pos' in the engine's lists; the model assumes 'stress'"

# A pack compiled by another build is refused only if a feature it reads has moved or changed.
dump_with() {       # dump_with WHAT SCHEMA|- STATUS FRAGMENT
    n=$((n + 1))
    if [ "$2" = - ]; then out=$("$DATAC" --dump "$T/a.pack" 2>&1); rc=$?
    else out=$("$DATAC" --schema "$T/$2" --dump "$T/a.pack" 2>&1); rc=$?; fi
    [ $rc -eq "$3" ] || { echo "FAIL $1: exit status $rc, expected $3"; echo "$out" | sed 's/^/    /'; fail=1; }
    case $out in
        *"$4"*) ;;
        *) echo "FAIL $1: '$4' is not in:"; echo "$out" | sed 's/^/    /'; fail=1 ;;
    esac
}
dump_with "the lists it was compiled against" schema-a.txt 0 "model: binds to the feature lists given"
dump_with "a feature added after those it reads, and one it does not read renamed" schema-added-after.txt 0 "model: binds to the feature lists given"
dump_with "a feature it reads has moved" schema-added-before.txt 1 "model: reads feature 'next' at position 1 of set 'local', where the lists have 'newfeat'"
dump_with "a feature it reads has another name, and nothing else has changed" schema-renamed.txt 1 "model: reads feature 'next' at position 1 of set 'local', where the lists have 'following'"
dump_with "a feature it reads is gone" schema-removed.txt 1 "model: does not bind to the feature lists given"
dump_with "a feature it reads changed kind" schema-kind.txt 1 "model: feature 'dur' of set 'local' has changed its kind or its vocabulary"
dump_with "a feature it reads changed vocabulary" schema-vocab.txt 1 "model: feature 'stress' of set 'local' has changed its kind or its vocabulary"
n=$((n + 1))
out=$("$DATAC" --schema "$T/schema-added-before.txt" --eval m --pack "$T/a.pack" < "$T/q.txt" 2>&1); rc=$?
[ $rc -eq 1 ] || { echo "FAIL a pack whose features have moved was evaluated (status $rc)"; fail=1; }
has "a pack whose features have moved is not evaluated" "the model does not bind to the feature lists in force"

# ---- --explain names the entry ---------------------------------------------------------------------------
# From the text: in the symbols of the model, with the lines of the file.
run --explain m/lead "$P"/* ph=t next=a stress=primary
[ $rc -eq 0 ] || { echo "FAIL --explain from the text: status $rc"; fail=1; }
has "--explain names the value, the entry and its line" "model/m lead: 40  (entry 3 of 5; $P/m.clm:$(ln '| | | = 40'))"
has "--explain names the first test and how it went" "m.clm:$(ln '? ph in vowels')  ? ph in set 0  (ph = 3: no)"
has "--explain names the last test and how it went" "m.clm:$(ln '? stress is primary')  ? stress is 1  (stress = 1: yes)"
has "--explain ends at the leaf" "m.clm:$(ln '| | | = 40')  = 40"
run --explain m/lead "$P"/* ph=a dur=50
has "--explain, another way through the tree" "model/m lead: 20  (entry 1 of 5; $P/m.clm:$(ln '| | = 20'))"
has "--explain names an integer test" "? dur < 50  (dur = 50: no)"
run --explain m/F1 "$P"/* ph=i
has "--explain names a record and its entry" "model/m F1: record 1 100 250 300  (entry 0 of 2; $P/m.clm:$(ln '| = up'))"
run --explain m/grid "$P"/* stress=primary kind=yes-no
has "--explain names a table's cell" "model/m grid: 4  (entry 3 of 6: row 1, column 1; $P/m.clm:$(ln 'row primary 3 4'))"
run --explain m/scale "$P"/* '$0=50' '$1=1'
has "--explain gives a form's value" "model/m scale: 40  (a form of 2 steps)"
# From a pack: in numbers, with no lines to name.
run --explain m/lead --pack "$T/a.pack" ph=3 next=1 stress=1
[ $rc -eq 0 ] || { echo "FAIL --explain from a pack: status $rc"; fail=1; }
has "--explain from a pack names the entry" "model/m lead: 40  (entry 3 of 5)"
has "--explain from a pack names the nodes" "node 6  ? stress is 1  (stress = 1: yes)"
run --explain m/bykind --pack "$T/a.pack" kind=7
[ $rc -eq 1 ] || { echo "FAIL --explain of a key the table lacks: status $rc"; fail=1; }
has "--explain says when there is no value" "model/m bykind: no value (CLARUS_E_DATA)"
run --explain m/nope --pack "$T/a.pack"
[ $rc -eq 1 ] || { echo "FAIL --explain of an output that is not there: status $rc"; fail=1; }
has "--explain lists the outputs there are" "has no output 'nope'; it has: lead F1 pair bykind grid speed scale bias"
run --explain m/lead --pack "$T/a.pack" bogus=1
has "--explain refuses a feature the model does not read" "the model reads no feature 'bogus' for this output"
run --explain m/lead --pack "$T/a.pack" ph=a
has "--explain of a pack knows no symbols" "'a' is not a value of feature 'ph'"
run --explain other/lead --pack "$T/a.pack"
has "--explain of a model the pack lacks" "the pack has no section 'model/other'"

[ $fail -eq 0 ] && echo "t_model: $n cases"
exit $fail
