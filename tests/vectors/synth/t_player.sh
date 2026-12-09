#!/bin/sh
# t_player.sh BUILD_DIR -- clarus-synth plays, emits, and verifies frame files (docs/LEVELS.md section 5),
# checking deterministic sample outputs, trailing frame periods, noise/source state lifetimes,
# WAV headers, --split behaviour, and --gen determinism.
set -u
B=${1:?usage: t_player.sh BUILD_DIR}
E=$B/tools/clarus-synth
D=$B/tests/vectors/synth/player
[ -x "$E" ] || { echo "t_player: $E has not been built" >&2; exit 1; }
rm -rf "$D"
mkdir -p "$D"
. tests/vectors/synth/cases.sh

fail=0
n=0
complain() { echo "t_player: $*" >&2; fail=1; }
same() {        # same WHAT GOT WANT
    n=$((n + 1))
    [ "$2" = "$3" ] || complain "$1: got \`$2', expected \`$3'"
}
play() {        # play NAME: NAME.frames -> NAME.raw, NAME.emit; fails the test if refused
    "$E" --raw32 "$D/$1.raw" --emit "$D/$1.emit" "$D/$1.frames" 2> "$D/$1.err" ||
        complain "$1 was refused: $(head -n 1 "$D/$1.err")"
}
samples() {     # samples FILE FIRST COUNT: 32-bit values from index FIRST, on one line
    od -An -v -td4 -j $(($2 * 4)) -N $(($3 * 4)) "$1" | tr -s ' \n' '  ' | sed -e 's/^ //' -e 's/ $//'
}
count() { echo $(($(wc -c < "$1") / 4)); }
zeros() {       # zeros FILE FIRST COUNT: 1 if those samples are all nought
    [ -z "$(od -An -v -td4 -j $(($2 * 4)) -N $(($3 * 4)) "$1" | tr -s ' \n' '\n\n' | grep -v '^0$' | grep -v '^$')" ] && echo 1 || echo 0
}

voiced=$(sc_row UI=5 F0=1000 AV=60 OQ=50)
noise=$(sc_row UI=5 AF=70 AB=60)

# ---- glottal pulse worked example ----------------------------------------------------------------
{ sc_head OS=1; sc_hdr; echo "# open"; echo "$voiced"; echo "$voiced"; echo "$voiced"; } > "$D/pulse.frames"
play pulse
same "pulse: samples delivered" "$(count "$D/pulse.raw")" 165
same "pulse: the first ten" "$(samples "$D/pulse.raw" 0 10)" "0 385 750 1092 1414 1714 1992 2248 2483 2696"
same "pulse: the instant of closure" "$(samples "$D/pulse.raw" 54 1)" "-10140"
same "pulse: 56 samples of closed phase" "$(zeros "$D/pulse.raw" 55 56)" 1
same "pulse: the second pulse" "$(samples "$D/pulse.raw" 111 3)" "0 392 763"
# --emit: the same file with the three leading columns filled in
same "emit: the header row" "$(grep -v '^#' "$D/pulse.emit" | head -n 1 | cut -f1-4)" "$(printf 'frame\toffset\tlength\tUI')"
same "emit: the rows" "$(grep -v '^#' "$D/pulse.emit" | tail -n 3 | cut -f1-3 | tr '\t\n' ' ,')" "0 0 55,1 55 55,2 110 55,"
grep -v '^#' "$D/pulse.frames" > "$D/pulse.rows"
grep '^#' "$D/pulse.frames" > "$D/pulse.calls"
same "emit: the parameters untouched" "$(grep -v '^#' "$D/pulse.emit" | cut -f4- | cmp -s - "$D/pulse.rows" && echo same)" same
same "emit: the other lines untouched" "$(grep '^#' "$D/pulse.emit" | cmp -s - "$D/pulse.calls" && echo same)" same
# what was emitted plays to the same samples, passes --check, and is emitted again unchanged
cp "$D/pulse.emit" "$D/pulse2.frames"
"$E" --check --raw32 "$D/pulse2.raw" --emit "$D/pulse2.emit" "$D/pulse2.frames" 2> "$D/pulse2.err"
same "--check on what --emit wrote" $? 0
same "the emitted file gives the same samples" "$(cmp -s "$D/pulse.raw" "$D/pulse2.raw" && echo same)" same
same "the emitted file is emitted unchanged" "$(cmp -s "$D/pulse2.frames" "$D/pulse2.emit" && echo same)" same
# a wrong leading column is ignored without --check and is status 4 with it, nothing written
sed 's/^1	55	55	/1	56	55	/' "$D/pulse.emit" > "$D/wrong.frames"
"$E" --raw32 "$D/wrong.raw" "$D/wrong.frames" 2> /dev/null
same "wrong leading columns, unchecked" "$? $(cmp -s "$D/pulse.raw" "$D/wrong.raw" && echo same)" "0 same"
rm -f "$D/wrong.raw"
"$E" --check --raw32 "$D/wrong.raw" "$D/wrong.frames" 2> "$D/wrong.err"
same "wrong leading columns, checked" "$? $([ -e "$D/wrong.raw" ] && echo written)" "4 "
same "--check names the row" "$(grep -c 'wrong.frames:14:.*offset=56.*offset=55' "$D/wrong.err")" 1

# ---- samples per frame at both rates -------------------------------------------------------------
for sr in 8000 11025; do
    { sc_head SR=$sr; sc_hdr; echo "# open"; for ui in 1 2 3 4 5 10 20 0; do sc_row UI=$ui; done; } > "$D/len$sr.frames"
    play len$sr
done
same "frame lengths at 8,000 Hz" "$(grep -v '^#' "$D/len8000.emit" | sed 1d | cut -f3 | tr '\n' ' ')" "8 16 24 32 40 80 160 0 "
same "frame lengths at 11,025 Hz" "$(grep -v '^#' "$D/len11025.emit" | sed 1d | cut -f3 | tr '\n' ' ')" "11 22 33 44 55 110 220 0 "
same "offsets add up" "$(grep -v '^#' "$D/len11025.emit" | sed 1d | cut -f2 | tr '\n' ' ')" "0 11 33 66 110 165 275 495 "
same "silence is nought" "$(count "$D/len11025.raw") $(zeros "$D/len11025.raw" 0 495)" "495 1"
{ sc_head time_scale=37; sc_hdr; echo "# open"; sc_row UI=5; sc_row UI=40; } > "$D/scale.frames"
play scale
same "time_scale 37" "$(grep -v '^#' "$D/scale.emit" | sed 1d | cut -f3 | tr '\n' ' ')" "20 163 "

# ---- bypass noise, volume scaling, and configure/open state lifecycle ----------------------------
{ sc_head; sc_hdr; echo "# open"; echo "$noise"; echo "$noise"; echo "$noise"; } > "$D/noise.frames"
play noise
same "bypass noise" "$(samples "$D/noise.raw" 0 8)" "-36 -15 -76 112 -40 99 8 -97"
{ sc_head volume=50; sc_hdr; echo "# open"; echo "$noise"; } > "$D/vol50.frames"
play vol50
same "volume 50, from the head" "$(samples "$D/vol50.raw" 0 8)" "-18 -7 -38 56 -20 49 4 -48"
{ sc_head; sc_hdr; echo "# open"; echo "# volume=-150"; echo "$noise"; } > "$D/volm150.frames"
play volm150
same "volume -150, from a volume line" "$(samples "$D/volm150.raw" 0 8)" "54 22 114 -168 60 -148 -12 145"
{ sc_head; sc_hdr; echo "# open"; sc_row UI=5 AF=70 AB=60 AV=60; } > "$D/closed.frames"
play closed
same "noise halved while the source is closed" "$(samples "$D/closed.raw" 0 8)" "-18 -8 -38 56 -20 49 4 -49"
# close and open leave the generators alone
{ sc_head; sc_hdr; echo "# open"; echo "$noise"; echo "$noise"; echo "# close"; echo "# open"; echo "$noise"; } > "$D/reopen.frames"
play reopen
same "noise carries on across close and open" "$(cmp -s "$D/noise.raw" "$D/reopen.raw" && echo same)" same
# configure starts them again, with a close before it or without
{ sc_head; sc_hdr; echo "# open"; echo "$noise"; echo "# configure"; echo "# open"; echo "$noise"; echo "# close"; echo "# configure"; echo "# open"; echo "$noise"; } > "$D/reconf.frames"
play reconf
same "noise starts again after configure" "$(samples "$D/reconf.raw" 55 8) / $(samples "$D/reconf.raw" 110 8)" "-36 -15 -76 112 -40 99 8 -97 / -36 -15 -76 112 -40 99 8 -97"
# create: a second synthesiser says what the first said, and is silent until its volume is set
all9="SR=11025 NF=5 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0 time_scale=100"
{ sc_head; sc_hdr; echo "# open"; echo "$noise"; echo "# create"; echo "# configure $all9"; echo "# open"; echo "$noise";
  echo "# volume=100"; echo "$noise"; echo "# create"; echo "# configure $all9"; echo "# volume=100"; echo "# open"; echo "$noise"; } > "$D/create.frames"
play create
same "create: no volume, no sound" "$(zeros "$D/create.raw" 55 55)" 1
same "create: the state ran on underneath" "$(samples "$D/create.raw" 110 8)" "$(samples "$D/noise.raw" 55 8)"
same "create: a new synthesiser says what the first said" "$(samples "$D/create.raw" 165 8)" "-36 -15 -76 112 -40 99 8 -97"
same "create: the offsets run on" "$(grep -v '^#' "$D/create.emit" | tail -n 1 | cut -f1-3 | tr '\t' ' ')" "3 165 55"

# ---- cascade keep-alive timer: rings for 20 ms of blocks, then stops ------------------------------
ring=$(sc_row UI=5 F0=1000 AV=60 OQ=50 F1=500 B1=60)
quiet=$(sc_row UI=5 F0=1000 OQ=50 F1=500 B1=60)
for sr in 8000 11025; do
    { sc_head SR=$sr NF=1; sc_hdr; echo "# open"; i=0; while [ $i -lt 10 ]; do echo "$ring"; i=$((i + 1)); done
      i=0; while [ $i -lt 20 ]; do echo "$quiet"; i=$((i + 1)); done; } > "$D/ring$sr.frames"
    play ring$sr
done
same "ringing at 11,025 Hz: 275 samples, then nought" "$(zeros "$D/ring11025.raw" 805 20) $(zeros "$D/ring11025.raw" 825 825)" "0 1"
same "ringing at 8,000 Hz: 160 samples, then nought" "$(zeros "$D/ring8000.raw" 540 20) $(zeros "$D/ring8000.raw" 560 640)" "0 1"

# ---- the wave: a canonical header, the low sixteen bits wrapped, --split ---------------------------
{ sc_head OS=1 volume=1000; sc_hdr; echo "# open"; echo "$voiced"; } > "$D/loud.frames"
"$E" -o "$D/loud.wav" --raw32 "$D/loud.raw" -v "$D/loud.frames" 2> "$D/loud.err" || complain "loud was refused"
same "the 32-bit value is beyond sixteen bits" "$(samples "$D/loud.raw" 54 1)" "-101400"
same "the wave holds its low sixteen bits, wrapped" "$(od -An -v -td2 -j $((44 + 108)) -N 2 "$D/loud.wav" | tr -d ' ')" "29672"
same "the wave's header" "$(od -An -v -tx1 -N 44 "$D/loud.wav" | tr -s ' \n' '  ' | sed -e 's/^ //' -e 's/ $//')" \
     "52 49 46 46 92 00 00 00 57 41 56 45 66 6d 74 20 10 00 00 00 01 00 01 00 11 2b 00 00 22 56 00 00 02 00 10 00 64 61 74 61 6e 00 00 00"
same "-v says what was played" "$(grep -c 'rows=1 samples=55 create=1 configure=1 open=1 waves=1 ' "$D/loud.err")" 1
{ sc_head; sc_hdr; echo "# utterance=1"; echo "# open"; echo "$voiced"; echo "$voiced"; echo "# close"; echo "# utterance=2"; echo "# configure SR=8000";
  echo "# open"; echo "$voiced"; echo "# close"; echo "# utterance=9"; echo "# open"; echo "$voiced"; echo "$voiced"; echo "$voiced"; echo "# close"; } > "$D/split.frames"
"$E" -o "$D/a.b.wav" --split "$D/split.frames" 2> /dev/null; rc=$?
rate() { od -An -v -tu4 -j 24 -N 4 "$1" | tr -d ' '; }
same "--split: three waves, named and sized" "$rc $(wc -c < "$D/a.b.wav" | tr -d ' ') $(wc -c < "$D/a.b.2.wav" | tr -d ' ') $(wc -c < "$D/a.b.3.wav" | tr -d ' ')" "0 264 124 284"
same "--split: each at its own rate" "$(rate "$D/a.b.wav") $(rate "$D/a.b.2.wav") $(rate "$D/a.b.3.wav")" "11025 8000 8000"
"$E" -o "$D/plain" --split "$D/split.frames" 2> /dev/null
same "--split: a name without an extension" "$(ls "$D" | grep -c '^plain\(\.[23]\)\{0,1\}$')" 3
"$E" -o "$D/a.b.wav" "$D/split.frames" 2> /dev/null
same "one wave cannot change its rate" $? 2

# ---- standard input and output, and line ends ---------------------------------------------------------
same "the samples on standard output" "$("$E" --raw32 - "$D/pulse.frames" | cmp -s - "$D/pulse.raw" && echo same)" same
same "the frame file on standard input" "$("$E" --emit - - < "$D/pulse.frames" | cmp -s - "$D/pulse.emit" && echo same)" same
same "the wave on standard output" "$("$E" -o - "$D/loud.frames" | cmp -s - "$D/loud.wav" && echo same)" same
sed "s/\$/$(printf '\r')/" "$D/pulse.frames" > "$D/crlf.frames"
play crlf
same "carriage returns are dropped" "$(cmp -s "$D/pulse.raw" "$D/crlf.raw" && cmp -s "$D/pulse.emit" "$D/crlf.emit" && echo same)" same

# ---- --gen: seeded, the same everywhere, and every file one that plays -----------------------------------
"$E" --gen 7 > "$D/g7a.frames"; "$E" --gen 7 > "$D/g7b.frames"; "$E" --gen 8 > "$D/g8.frames"
same "--gen: the same seed, the same file" "$(cmp -s "$D/g7a.frames" "$D/g7b.frames" && echo same)" same
same "--gen: another seed, another file" "$(cmp -s "$D/g7a.frames" "$D/g8.frames" || echo differ)" differ
same "--gen: the format's name and our stamp" "$(sed -n 2p "$D/g7a.frames")" "# clarus=1"
same "--gen: 400 rows unless told" "$(grep -v '^#' "$D/g7a.frames" | grep -c .)" 401
same "--gen -n: as many rows as asked" "$("$E" --gen 7 -n 37 | grep -v '^#' | grep -c .)" 38
for p in speech edge wild slow; do
    for seed in 1 2 3 4 5 6; do
        "$E" --gen $seed:$p -n 150 > "$D/gen.frames" || complain "--gen $seed:$p failed"
        if grep -q "^frame	" "$D/gen.frames"; then
            "$E" --check --raw32 "$D/gen.raw" "$D/gen.frames" 2> "$D/gen.err"
        else
            "$E" --raw32 "$D/gen.raw" "$D/gen.frames" 2> "$D/gen.err"
        fi
        same "--gen $seed:$p plays, and its own columns are true" "$? $(head -n 1 "$D/gen.err")" "0 "
    done
done
# Regression guard: detects any unintended change in generated frame file format or seeding.
same "--gen 1 -n 60 is the file it was" "$("$E" --gen 1 -n 60 | cksum)" "1365194713 17321"

if [ $fail -eq 0 ]; then
    echo "t_player: $n checks"
fi
exit $fail
