#!/bin/sh
# t_roundtrip.sh BUILD_DIR -- a generated pack of every kind of section PACK compiles is read
# back identically, and a pack is the same bytes however it is written.
#
# Data files of every kind are generated here, under the build directory, by rules (no number in
# them is anyone's but the rule's), in the form `clarus-datac --dump PACK --as KIND` prints. They
# are compiled into a pack as a file (-o), and each kind is read back out of the pack and must
# be the rows that went in, byte for byte: a whole alphabet, an inventory of a hundred symbols
# and sounds with their classes, features and mouth rows, sixteen set-ups, the codes of two
# files merged and sorted, a table of five hundred rows given out of order.
#
# A model cannot be printed back as its text (a compiled model holds no names of sets or
# records), so it is read back by what it answers: a generated tree of 64 leaves, a chain of 50
# records, a table of 200 cells, forms and shapes are compiled and every leaf, record, cell and
# time form is asked for through --eval and must be what the generator put there.
#
# Then: compiling twice gives the same bytes; --embed writes the same bytes as a C array; the
# manifest's hashes are the files' SHA-256; no files give the empty pack, the one
# tools/dev/gen-empty-pack.sh writes; a pack cut short or changed in one byte is refused.
set -u
B=${1:?usage: t_roundtrip.sh BUILD_DIR}
DATAC=$B/host/clarus-datac
T=$B/tests/tmp/pack-roundtrip
G=$T/g/tests/vectors/pack/packs/gen     # a fixture pack's place: hand-made throughout
tab=$(printf '\t')
fail=0
n=0
rm -rf "$T"
mkdir -p "$G"

hdr() {     # hdr KIND [NAME]: the header of a generated file
    printf '#: clarus-data 1\n#: kind %s\n#: lang zz\n#: origin authored\n#: source own rule, in tests/vectors/pack/t_roundtrip.sh\n' "$1${2:+ $2}"
}
body() { grep -v '^#' "$1"; }
same() {    # same WHAT WANT GOT: two files are the same bytes
    n=$((n + 1))
    if ! cmp -s "$2" "$3"; then
        echo "FAIL $1: read back otherwise than written:"; diff "$2" "$3" | head -n 12 | sed 's/^/    /'; fail=1
    fi
}

# ---- the data files, by rule ----------------------------------------------------------------------------
{ hdr language
  printf 'id\t0x00640000\ntag\tzz\nperiod_ms\t1\nencoding\tutf8-mapped\ndict_volumes\tmain root abbv\nssml_features\t255\n'
  printf 'flags\tlater-lineage stress-at-vowel space-groups needs-bounds needs-primary pitch-accent\n'
} > "$G/language.tsv"

{ hdr charset
  awk 'BEGIN {
      split("other space letter digit mark symbol", class, " ")
      printf "byte\tscalar\tclass\tflags\tlower\tbase\ttidy\n"
      for (b = 0; b < 256; b++) {
          f = ""; m = b % 8
          if (m >= 4) { m -= 4; d = 1 } else d = 0
          if (m >= 2) { m -= 2; o = 1 } else o = 0
          if (m >= 1) f = "upper"
          if (o) f = f (f == "" ? "" : " ") "own"
          if (d) f = f (f == "" ? "" : " ") "dict"
          if (f == "") f = "-"
          printf "0x%02X\tU+%04X\t%s\t%s\t0x%02X\t0x%02X\t0x%02X\n", b, 256 + b, class[b % 6 + 1], f,
                 (b * 7 + 3) % 256, (b * 13 + 5) % 256, (b * 29 + 11) % 256
      }
  }'
} > "$G/charset.tsv"

# The inventory: 63 symbols and 41 sounds. NPH and NSN are shared by the files that follow it.
inventory='
function phsym(i) {
    if (i == 60) return "\\xE9t"            # a high byte
    if (i == 61) return "q\\\\"             # a backslash
    if (i == 62) return "\\sx"              # a space that begins it
    return "p" i
}
function snname(i) { return i == 0 ? "\\xA4" : "s" (i - 1) }
BEGIN { NPH = 63; NSN = 41 }'

{ hdr inventory
  awk "$inventory"'
  BEGIN {
      split("- nucleus typable nucleus_typable report-only", pf, " ")
      for (i = 0; i < NPH; i++) { f = pf[i % 5 + 1]; gsub("_", " ", f); printf "phoneme\t%s\t%s\n", phsym(i), f }
      for (i = 0; i < NSN; i++) printf "sound\t%s\t%s\n", snname(i), (i == 0 ? "pause" : (i % 2 ? "reply" : "-"))
  }'
} > "$G/phones.tsv"

{ hdr features
  awk "$inventory"'
  function feats(i,    s, b, k) {
      s = ""
      if (i % 11) s = "place=" place[i % 11 + 1]
      if (i % 6) s = s (s == "" ? "" : " ") "height=" (i % 6 > 5 ? 5 : i % 6)
      if (i % 4) s = s (s == "" ? "" : " ") "back=" back[i % 4 + 1]
      b = (i * 37) % 256
      for (k = 1; k <= 8; k++) { if (b % 2) s = s (s == "" ? "" : " ") bit[k]; b = int(b / 2) }
      return s == "" ? "-" : s
  }
  BEGIN {
      split("none vowel diphthong glide liquid nasal fricative affricate stop flap glottal syllabic", class, " ")
      split("none labial labiodental dental alveolar postalveolar retroflex palatal velar uvular glottal", place, " ")
      split("none front central back", back, " ")
      split("voiced rounded nasalised long rhotic reduced lateral sibilant", bit, " ")
      for (i = 0; i < NPH; i++) printf "phoneme\t%s\t%s\t%s\n", phsym(i), class[i % 12 + 1], feats(i)
      printf "sound\t%s\tpause\t-\n", snname(0)
      for (i = 1; i < NSN; i++) printf "sound\t%s\t%s\t%s\n", snname(i), class[(i * 5) % 12 + 1], feats(i + 100)
  }'
} > "$G/phones-features.tsv"

{ hdr mouth
  awk "$inventory"'
  BEGIN {
      for (i = 1; i < NSN; i += 2) {
          printf "%s", snname(i)
          for (k = 0; k < 8; k++) printf "\t%d", (i * 31 + k * 17) % 256
          printf "\n"
      }
  }'
} > "$G/mouth.tsv"

voices='
function voice(set, k, j) {         # number j (0..7) of voice k (0..7) as reported (0) or in the text (1)
    if (j == 0) return (k + set) % 2
    if (j == 6) return (k * 31 + 7 + set * 3) % 251
    return (k * (11 + 2 * j) + j + set * 5) % 101
}'
{ hdr presets
  awk "$voices"'
  BEGIN {
      for (s = 0; s < 2; s++)
          for (k = 0; k < 8; k++) {
              printf "%s\t%d", s ? "intext" : "reported", k + 1
              for (j = 0; j < 8; j++) printf "\t%d", voice(s, k, j)
              printf "\n"
          }
      printf "fresh\tdiffers\n"
  }'
} > "$G/presets.tsv"

{ hdr setup
  awk "$voices"'
  BEGIN {
      nk = split("DF1 DB1 F6 B6 F7 B7 F8 B8 BNP BNZ BTP BTZ A6F A7F A8F B1F B2F B3F B4F B5F B6F B7F B8F " \
                 "ANV A1V A2V A3V A4V A5V A6V A7V A8V ATV", konst, " ")
      for (r = 0; r < 2; r++)
          for (k = 0; k < 8; k++) {
              rate = r ? 11025 : 8000; q = r * 8 + k
              printf "voice"
              for (j = 0; j < 8; j++) printf "\t%d", voice(r, k, j)
              printf "\t%d\n", rate
              printf "cfg\tSR=%d NF=%d RS=%d GV=%d GH=%d GF=%d G0=%d OS=%d time_scale=%d\n", rate, k + 1,
                     q * 3 - 20, 50 + q, 60 - q, q * q, -q, q % 2, 80 + q * 5
              printf "volume\t%d\n", 100 - q * 6
              printf "konst\t"
              for (j = 1; j <= nk; j++) printf("%s%s=%d", (j > 1 ? " " : ""), konst[j], (q * 131 + j * 977) % 20001 - 10000)
              printf "\n"
          }
  }'
} > "$G/setup.tsv"

{ hdr codes; printf 'w_accent\tnuclear-min\t-3\tby rule\n'; } > "$G/codes-core.tsv"
{ hdr codes
  awk 'BEGIN {
      nc = split("w_type p_break w_accent p_type w_emph w_step p_phrase w_accent2 p_nuclear w_break p_boundary", col, " ")
      for (j = 4; j >= 0; j--)
          for (c = 1; c <= nc; c++) printf "%s\tn%d-%s\t%d\tby rule\n", col[c], j, col[c], c * 100 + j - 250
  }'
} > "$G/codes.tsv"

{ hdr table
  awk 'BEGIN {
      nt = split("|a\\tb|\\\\|\\sx\\s|caf\\xE9|two words|x\\ny|#", text, "|")
      for (i = 0; i < 500; i++) {
          r = (i * 37) % 500                # every row once, out of order
          printf "k%04d\tv%d\t%s\t%d\n", r * 3, r, text[r % nt + 1], r * r - 1000
      }
      printf "a\tthe shortest\t\t0\nabc\tlonger\t\t0\nab\tbetween\t\t0\n"
  }'
} > "$G/text-big.tsv"
{ hdr table small; printf 'only\trow\n'; } > "$G/anything.tsv"

# ---- compiled, and each kind read back ------------------------------------------------------------------
n=$((n + 1))
if ! "$DATAC" -o "$T/gen.pack" "$G"/* 2> "$T/gen.err"; then
    echo "FAIL the generated files do not compile:"; sed 's/^/    /' "$T/gen.err"
    echo "t_roundtrip: nothing else can be tried"; exit 1
fi
for pair in language:language.tsv charset:charset.tsv inventory:phones.tsv features:phones-features.tsv \
            mouth:mouth.tsv presets:presets.tsv setup:setup.tsv table:small:anything.tsv; do
    kind=${pair%:*}; file=${pair##*:}
    "$DATAC" --dump "$T/gen.pack" --as "$kind" > "$T/back.txt" 2>&1
    body "$G/$file" > "$T/want.txt"
    same "kind $kind" "$T/want.txt" "$T/back.txt"
done
# The codes of two files, merged and in the order of column, then name; a row's text stays behind.
"$DATAC" --dump "$T/gen.pack" --as codes > "$T/back.txt" 2>&1
{ body "$G/codes-core.tsv"; body "$G/codes.tsv"; } | cut -f1-3 | LC_ALL=C sort -t "$tab" -k1,1 -k2,2 > "$T/want.txt"
same "kind codes" "$T/want.txt" "$T/back.txt"
n=$((n + 1)); [ "$(wc -l < "$T/back.txt")" -eq 56 ] || { echo "FAIL kind codes: not 56 rows"; fail=1; }
# A table, sorted bytewise by its first field, a shorter key before a longer one it begins.
"$DATAC" --dump "$T/gen.pack" --as table:big > "$T/back.txt" 2>&1
body "$G/text-big.tsv" | LC_ALL=C sort -t "$tab" -k1,1 > "$T/want.txt"
same "kind table" "$T/want.txt" "$T/back.txt"
n=$((n + 1)); [ "$(wc -l < "$T/back.txt")" -eq 503 ] || { echo "FAIL kind table: not 503 rows"; fail=1; }
n=$((n + 1))
[ "$(sed -n '1,3p' "$T/back.txt" | cut -f1 | tr '\n' ' ')" = "a ab abc " ] || { echo "FAIL kind table: a key does not stand before the longer key it begins"; fail=1; }

# ---- a generated model, read back by what it answers ---------------------------------------------------
printf 'local x int\nlocal y int\n' > "$T/schema.txt"
{ hdr model; } > "$G/big.clm"
awk -v model="$G/big.clm" -v queries="$T/q.txt" -v want="$T/qwant.txt" '
function leafval(i) { return (i * 7919) % 1000 - 500 }
# a balanced tree over x: leaf i answers for 10 i <= x < 10 (i + 1); the first and last are open
function tree(lo, hi, depth,    mid, bars, k) {
    bars = "   "; for (k = 0; k < depth; k++) bars = bars " |"
    if (lo == hi) { print bars " = " leafval(lo) >> model; return }
    mid = int((lo + hi + 1) / 2)
    print bars " ? x < " mid * 10 >> model
    tree(lo, mid - 1, depth + 1)
    tree(mid, hi, depth + 1)
}
function trunc(a, b) { return int(a / b) }      # awk truncates toward zero, as the forms do
BEGIN {
    NLEAF = 64; NREC = 50; NROW = 20; NCOL = 10
    print "uses local x int\nuses local y int" >> model

    print "tree leaves local int" >> model
    tree(0, NLEAF - 1, 0)
    print "end" >> model
    for (i = 0; i < NLEAF; i++) {
        print "leaves x=" i * 10 >> queries;        print "= " leafval(i) " @" i >> want
        print "leaves x=" i * 10 + 9 >> queries;    print "= " leafval(i) " @" i >> want
    }
    print "leaves x=-2000000000" >> queries;        print "= " leafval(0) " @0" >> want
    print "leaves x=2000000000 y=5" >> queries;     print "= " leafval(NLEAF - 1) " @" NLEAF - 1 >> want

    # a chain of records: record i for y = i, and one for every other y; record i has i mod 5
    # values after its own number
    print "pool recs plain" >> model
    for (i = 0; i <= NREC; i++) {
        row = i
        for (k = 0; k < i % 5; k++) row = row " " (i * 131 + k * 977) % 65536 - 32768
        rec[i] = row
        print "    rec r" i " " row >> model
    }
    print "end\ntree chain local record recs" >> model
    bars = "   "
    for (i = 0; i < NREC; i++) {
        print bars " ? y is " i * 3 - 60 >> model
        bars = bars " |"
        print bars " = r" i >> model
    }
    print bars " = r" NREC "\nend" >> model
    for (i = 0; i < NREC; i++) { print "chain y=" i * 3 - 60 " x=" i >> queries; print "= " rec[i] " @" i >> want }
    print "chain y=1" >> queries;   print "= " rec[NREC] " @" NREC >> want
    print "chain" >> queries;       print "= " rec[20] " @20" >> want       # y = 0 is 20 * 3 - 60

    # a table of two keys, its rows and columns written out of order
    print "table cells ms by local x y" >> model
    cols = "    cols"
    for (c = 0; c < NCOL; c++) { ck[c] = ((c * 7) % NCOL) * 5 - 20; cols = cols " " ck[c] }
    print cols >> model
    for (r = 0; r < NROW; r++) {
        rk[r] = ((r * 9) % NROW) * 100 - 700
        row = "    row " rk[r]
        for (c = 0; c < NCOL; c++) { val[rk[r], ck[c]] = (rk[r] * 31 + ck[c] * 17 + 30000) % 5000; row = row " " val[rk[r], ck[c]] }
        print row >> model
    }
    print "end" >> model
    for (r = 0; r < NROW; r++)
        for (c = 0; c < NCOL; c++) {
            # the entry of a cell counts rows and columns in the order of their keys
            print "cells x=" rk[r] " y=" ck[c] >> queries
            print "= " val[rk[r], ck[c]] " @" ((rk[r] + 700) / 100) * NCOL + (ck[c] + 20) / 5 >> want
        }
    print "cells x=50 y=0" >> queries;      print "! CLARUS_E_DATA" >> want
    print "cells x=0 y=1" >> queries;       print "! CLARUS_E_DATA" >> want

    # forms
    print "table steps int\n    row 3 30\n    row 1 10\n    row 2 20\nend" >> model
    print "form ramp 3\n    scale $1 $2\n    add -$0\n    clamp -1000 1000\n    select x 0 -$0 x\nend" >> model
    print "form look 1\n    lookup steps $0\n    scale 7 3\nend" >> model
    for (a = -50; a <= 50; a += 7)
        for (b = -9; b <= 9; b += 3)
            for (c = -4; c <= 4; c += 2) {
                print "ramp $0=" a " $1=" b " $2=" c >> queries
                if (c == 0) { print "! CLARUS_E_DATA" >> want; continue }
                x = trunc(a * b, c) - a; if (x < -1000) x = -1000; if (x > 1000) x = 1000
                x = x < 0 ? -a : x
                print "= " x >> want
            }
    for (a = 0; a <= 4; a++) {
        print "look $0=" a >> queries
        if (a >= 1 && a <= 3) print "= " trunc(a * 10 * 7, 3) >> want; else print "! CLARUS_E_DATA" >> want
    }

    # shapes: the pool that holds them, a tree that names its record, and their times
    print "shape eight S S+7 S>B@1/2 B>S@1/2 A>NB@3/8-2 B>A@99/100 YS>YB@1/3+1 B-40" >> model
    print "shape one R>S@2/5" >> model
    print "pool marks shaped\n    rec all eight 1 2 3 4 5 6 7 8\n    rec single one -9\nend" >> model
    print "tree F2 local record marks track\n    ? x < 0\n    | = single\n    | = all\nend" >> model
    for (k = 0; k < 40; k++) {
        S = k * 13 - 100; A = S + k % 7; Bn = A + (k * 5) % 91; NB = Bn + 3 * k; YS = S - k; YB = Bn + 200 - 9 * k; R = Bn - k % 4
        print "shape 0 S=" S " A=" A " B=" Bn " NB=" NB " YS=" YS " YB=" YB >> queries
        print "= " S " " S + 7 " " S + trunc(Bn - S, 2) " " Bn + trunc(S - Bn, 2) " " A + trunc(3 * (NB - A), 8) - 2 " " \
              Bn + trunc(99 * (A - Bn), 100) " " YS + trunc(YB - YS, 3) + 1 " " Bn - 40 >> want
        print "shape 1 S=" S " R=" R >> queries
        print "= " R + trunc(2 * (S - R), 5) >> want
    }
    print "shape 0 S=1 B=2" >> queries
    print "= 1 8 1 2 !CLARUS_E_STATE !CLARUS_E_STATE !CLARUS_E_STATE -38" >> want
    print "F2 x=5" >> queries;  print "= 0 1 2 3 4 5 6 7 8 @1" >> want
    print "F2 x=-5" >> queries; print "= 1 -9 @0" >> want
}'
n=$((n + 1))
if "$DATAC" --schema "$T/schema.txt" -o "$T/model.pack" "$G"/* 2> "$T/model.err"; then
    "$DATAC" --schema "$T/schema.txt" --eval big --pack "$T/model.pack" < "$T/q.txt" > "$T/qgot.txt" 2>&1
    same "the generated model, by what it answers" "$T/qwant.txt" "$T/qgot.txt"
    n=$((n + 1))
    [ "$(wc -l < "$T/qwant.txt")" -gt 500 ] || { echo "FAIL the generated model: too few questions to mean anything"; fail=1; }
    # ... and from its text, in the same run that compiled it
    "$DATAC" --schema "$T/schema.txt" --eval big "$G"/* < "$T/q.txt" > "$T/qgot2.txt" 2>&1
    same "the generated model, asked in the run that compiled it" "$T/qwant.txt" "$T/qgot2.txt"
    out=$("$DATAC" --schema "$T/schema.txt" --dump "$T/model.pack" 2>&1)
    n=$((n + 1))
    case $out in *"model: 7 outputs, 0 of 0 checks hold"*"model: binds to the feature lists given"*) ;;
        *) echo "FAIL the listing of the pack does not say the model binds:"; echo "$out" | grep -A3 'model/' | sed 's/^/    /'; fail=1 ;; esac
else
    echo "FAIL the generated model does not compile:"; sed 's/^/    /' "$T/model.err"; fail=1
fi

# ---- the same bytes, however written ---------------------------------------------------------------------
"$DATAC" --schema "$T/schema.txt" -o "$T/model2.pack" "$G"/* 2>/dev/null
same "compiling twice" "$T/model.pack" "$T/model2.pack"
"$DATAC" --schema "$T/schema.txt" --embed clarus_pack_test -o "$T/model.c" "$G"/* 2>/dev/null
od -An -v -tu1 "$T/model.pack" | tr -s ' ' '\n' | grep -v '^$' > "$T/bytes-file.txt"
sed -n '/^_Alignas(8) const unsigned char clarus_pack_test\[[0-9]*\] = {$/,/^};$/p' "$T/model.c" | sed '1d;$d' |
    tr -s ', ' '\n\n' | grep -v '^$' > "$T/bytes-c.txt"
same "the pack as a C array" "$T/bytes-file.txt" "$T/bytes-c.txt"
n=$((n + 1))
size=$(wc -c < "$T/model.pack" | tr -d ' ')
grep -q "^const size_t clarus_pack_test_size = $size;\$" "$T/model.c" || { echo "FAIL --embed: the array's size is not the pack's"; fail=1; }
n=$((n + 1))
grep -q '^extern const unsigned char clarus_pack_test\[\];$' "$T/model.c" || { echo "FAIL --embed: the array is not declared as the language modules expect it"; fail=1; }

# The manifest: every source file with the hash of its bytes, and its header as it stands.
"$DATAC" --schema "$T/schema.txt" --dump "$T/model.pack" > "$T/list.txt" 2>&1
if command -v sha256sum >/dev/null 2>&1; then
    for f in "$G"/*; do
        n=$((n + 1))
        sum=$(sha256sum "$f" | cut -d' ' -f1)
        grep -q "^file $(basename "$f") sha256:$sum 5\$" "$T/list.txt" ||
            { echo "FAIL the manifest has not the SHA-256 of $(basename "$f") ($sum)"; fail=1; }
    done
fi
n=$((n + 1))
[ "$(grep -c '^#: source own rule, in tests/vectors/pack/t_roundtrip.sh$' "$T/list.txt")" -eq "$(ls "$G" | wc -l)" ] ||
    { echo "FAIL the manifest has not the header of every file"; fail=1; }

# No data file: the empty pack, which is the one the build embeds for a language without data.
n=$((n + 1))
"$DATAC" -o "$T/empty.pack" 2> "$T/empty.err" || { echo "FAIL no files: refused"; sed 's/^/    /' "$T/empty.err"; fail=1; }
od -An -v -tu1 "$T/empty.pack" | tr -s ' ' '\n' | grep -v '^$' > "$T/empty-file.txt"
tools/dev/gen-empty-pack.sh zz | sed -n '/= {$/,/^};$/p' | sed '1d;$d' | sed 's|/\*[^*]*\*/||g' |
    tr -s ', ' '\n\n' | grep -v '^$' | while read -r v; do
        printf '%d\n' "${v%\'}"         # 'E' is read as the character's number; 0xC5 and 32 as written
    done > "$T/empty-script.txt"
same "the empty pack and the one the build embeds" "$T/empty-script.txt" "$T/empty-file.txt"
n=$((n + 1))
out=$("$DATAC" --dump "$T/empty.pack" 2>&1) && case $out in "pack: 32 bytes, format 1, 0 sections") ;; *) false ;; esac ||
    { echo "FAIL the empty pack is not listed as one: $out"; fail=1; }

# ---- a pack that is not whole is refused -----------------------------------------------------------------
refused() {     # refused WHAT FILE FRAGMENT
    n=$((n + 1))
    out=$("$DATAC" --dump "$2" 2>&1); rc=$?
    [ $rc -eq 1 ] || { echo "FAIL $1: listed (status $rc)"; fail=1; }
    case $out in *"$3"*) ;; *) echo "FAIL $1: not refused for '$3': $out"; fail=1 ;; esac
}
size=$(wc -c < "$T/gen.pack" | tr -d ' ')
for cut in 0 1 31 32 40 200 $((size / 2)) $((size - 8)) $((size - 1)); do
    # (BSD head refuses a count of 0.)
    if [ "$cut" -eq 0 ]; then : > "$T/cut.pack"; else head -c "$cut" "$T/gen.pack" > "$T/cut.pack"; fi
    refused "a pack cut to $cut bytes of $size" "$T/cut.pack" "not a pack"
done
{ cat "$T/gen.pack"; printf '\0\0\0\0\0\0\0\0'; } > "$T/long.pack"
refused "a pack with eight bytes after its end" "$T/long.pack" "not a pack"
# one byte changed, in a section: the directory still stands, the content hash does not
{ head -c $((size - 20)) "$T/gen.pack"; printf 'X'; tail -c 19 "$T/gen.pack"; } > "$T/flip.pack"
refused "a pack with one byte changed" "$T/flip.pack" "a damaged pack"
refused "a file that is no pack" "$G/language.tsv" "not a pack"
refused "a file that is not there" "$T/absent.pack" "cannot be read"

[ $fail -eq 0 ] && echo "t_roundtrip: $n comparisons, every one the same bytes"
exit $fail
