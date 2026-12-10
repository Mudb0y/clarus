#: clarus-data 1
#: kind vector
#: lang -
#: origin authored
#: source own
#
# cases.sh -- frame files a frame player must accept or refuse. Sourced by t_refusals.sh, which
# holds clarus-synth to every status code below.
#
#   synth_cases DIR FORMAT_LINE
#
# writes DIR/<name>.frames for every case and DIR/cases.list, one line a case:
#
#   <name> <mode> <status>
#
# <mode> says how the player is run on the file: `play' (--raw32 and --emit), `check' (--check),
# `wave' (-o), `split' (-o with --split). <status> is the exit status it must end with: 0 played;
# 2 the file is malformed or asks for something outside the synthesiser's domain; 4 --check found
# a difference. FORMAT_LINE is the head line that names the format, taken from clarus-synth --gen.

SC_NAMES="UI F0 AV OQ TL FL DI AH AF F1 B1 DF1 DB1 F2 B2 F3 B3 F4 B4 F5 B5 F6 B6 F7 B7 F8 B8 FNP BNP FNZ BNZ FTP BTP FTZ BTZ A1F A2F A3F A4F A5F A6F A7F A8F AB B1F B2F B3F B4F B5F B6F B7F B8F ANV A1V A2V A3V A4V A5V A6V A7V A8V ATV"
SC_SETTINGS="SR=11025 NF=5 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0 time_scale=100 volume=100"

# The header row: 62 names, or 65 with `sc_hdr lead'.
sc_hdr() {
    [ "${1:-}" = lead ] && printf 'frame\toffset\tlength\t'
    printf '%s\n' "$SC_NAMES" | tr ' ' '\t'
}

# One row of 62 values, nought but for the NAME=VALUE given.
sc_row() {
    awk -v names="$SC_NAMES" -v sets="$*" 'BEGIN {
        n = split(names, nm, " "); m = split(sets, s, " ")
        for (i = 1; i <= m; i++) { eq = index(s[i], "="); v[substr(s[i], 1, eq - 1)] = substr(s[i], eq + 1) }
        for (i = 1; i <= n; i++) printf "%s%s", ((nm[i] in v) ? v[nm[i]] : "0"), (i < n ? "\t" : "\n")
    }'
}

# The ten settings of the head, with the NAME=VALUE given in place of the usual ones.
sc_head() {
    awk -v usual="$SC_SETTINGS" -v sets="$*" 'BEGIN {
        n = split(usual, d, " "); m = split(sets, s, " ")
        for (i = 1; i <= m; i++) { eq = index(s[i], "="); o[substr(s[i], 1, eq - 1)] = substr(s[i], eq + 1) }
        for (i = 1; i <= n; i++) { eq = index(d[i], "="); k = substr(d[i], 1, eq - 1)
                                   printf "# %s=%s\n", k, (k in o) ? o[k] : substr(d[i], eq + 1) }
    }'
}

# sc_case NAME MODE STATUS, the file on standard input.
sc_case() {
    cat > "$SC_DIR/$1.frames"
    printf '%s %s %s\n' "$1" "$2" "$3" >> "$SC_DIR/cases.list"
}

# A file that is the usual head, the header row, `# open' and the lines on standard input.
sc_std() { sc_head; sc_hdr; echo "# open"; cat; }

synth_cases() {
    SC_DIR=$1
    sc_format=$2
    mkdir -p "$SC_DIR"
    : > "$SC_DIR/cases.list"
    sc_tab=$(printf '\t')
    sc_voiced=$(sc_row UI=5 F0=1000 AV=60 OQ=50)
    sc_silent=$(sc_row UI=5)

    # ---- files that play ------------------------------------------------------------------------
    echo "$sc_voiced" | sc_std | sc_case ok-62 play 0
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t0\t55\t%s\n' "$sc_voiced"; } | sc_case ok-65 play 0
    { echo "$sc_format"; echo "# clarus=1"; echo "$sc_voiced" | sc_std; } | sc_case ok-format-line play 0
    { echo "$sc_format"; echo "$sc_format"; echo "$sc_voiced" | sc_std; } | sc_case ok-format-twice play 0
    echo "$sc_voiced" | sc_std | sed "s/\$/$(printf '\r')/" | sc_case ok-crlf play 0
    { sc_head; sc_hdr; echo "# open"; printf '%s' "$sc_voiced"; } | sc_case ok-no-final-newline play 0
    { sc_head; sc_hdr; echo "# open"; printf '%s\t\n' "$sc_voiced"; } | sc_case ok-tab-at-row-end play 0
    { sc_head; echo; sc_hdr; echo; echo "# open"; echo " "; echo "$sc_voiced"; printf '\t\n'; echo; } | sc_case ok-blank-lines play 0
    { sc_head; echo "# whatever=7"; echo "# just a comment"; echo "#"; echo "#x"; echo "# =3"; echo "## SR=8000";
      echo "# open"; echo "# configure NF=1"; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case ok-head-commentary play 0
    { sc_head | sed -e 's/^# SR/#SR/' -e 's/^# NF/#  NF/' -e "s/^# RS/#${sc_tab}RS/"; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case ok-head-spacing play 0
    { sc_head SR=011025 NF=05 GV=-0; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case ok-head-leading-zeros play 0
    sc_row UI=05 F0=01000 AV=60 OQ=50 TL=-0 | sc_std | sc_case ok-leading-zeros play 0
    sc_row UI=5 F0=1000 AV=60 OQ=50 F1=2147483647 B1=-2147483648 F2=-2147483648 B2=2147483647 DF1=-2147483648 ATV=2147483647 | sc_std | sc_case ok-any-frequency play 0
    { echo "$sc_voiced"; echo "## a comment"; echo "##"; echo "##x"; echo "## open"; echo "$sc_voiced"; } | sc_std | sc_case ok-comments play 0
    { echo "$sc_voiced"; echo "# close"; echo "# close"; echo "# open"; echo "$sc_voiced"; echo "# close"; } | sc_std | sc_case ok-close-twice play 0
    { sc_head; sc_hdr; echo "# close"; echo "# open"; echo "$sc_voiced"; } | sc_case ok-close-first play 0
    { echo "$sc_voiced"; echo "# close"; echo "#  open"; echo "$sc_voiced"; echo "#${sc_tab}close"; echo "#${sc_tab}open"; echo "$sc_voiced"; } | sc_std | sc_case ok-call-spacing play 0
    { echo "$sc_voiced"; echo "# configure"; echo "# open"; echo "$sc_voiced"; echo "# configure NF=4"; echo "# open"; echo "$sc_voiced";
      echo "# configure  NF=3 "; echo "# open"; echo "$sc_voiced"; echo "# configure${sc_tab}SR=8000${sc_tab}NF=2"; echo "# open"; echo "$sc_voiced";
      echo "# configure SR=11025 NF=5 RS=-7 GV=-5 GH=6 GF=-7 G0=4 OS=0 time_scale=200"; echo "# open"; echo "$sc_voiced"; } | sc_std | sc_case ok-configure-forms play 0
    { echo "$sc_voiced"; echo "# create"; echo "# configure SR=8000 NF=4 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0 time_scale=100"; echo "# open"; echo "$sc_voiced";
      echo "# volume=100"; echo "$sc_voiced"; } | sc_std | sc_case ok-create play 0
    { echo "$sc_voiced"; echo "# create"; echo "# configure time_scale=100 OS=0 G0=0 GF=0 GH=0 GV=0 RS=8 NF=5 SR=11025"; echo "# volume=100"; echo "# open"; echo "$sc_voiced"; } | sc_std | sc_case ok-create-any-order play 0
    { echo "# volume=007"; echo "$sc_voiced"; echo "# volume=-150"; echo "$sc_voiced"; echo "# volume=2147483647"; echo "$sc_voiced";
      echo "# volume=-2147483648"; echo "$sc_voiced"; echo "# volume=0"; echo "$sc_voiced"; } | sc_std | sc_case ok-volume-forms play 0
    { echo "# utterance=1"; echo "$sc_voiced"; echo "# utterance=02"; echo "$sc_voiced"; echo "# utterance=3${sc_tab}x"; echo "# utterance=2 wave=direct";
      echo "# utterance=2147483647"; echo "$sc_voiced"; } | sc_std | sc_case ok-utterance-forms play 0
    { sc_head; sc_hdr; } | sc_case ok-no-body play 0
    { sc_head NF=8 RS=-32768 time_scale=0 GV=100000 GH=-100000 GF=100000 G0=-100000 OS=-2147483648 volume=-2147483648; sc_hdr; echo "# open";
      echo "$sc_voiced"; sc_row UI=2147483647; } | sc_case ok-settings-at-their-ends play 0
    { sc_head NF=1 RS=32767 time_scale=100000 OS=2147483647 volume=2147483647; sc_hdr; echo "# open"; sc_row UI=1 F0=1000 AV=60 OQ=50; } | sc_case ok-settings-at-their-ends-2 play 0
    { sc_row UI=5 F0=20 AV=60 OQ=0 DI=100; sc_row UI=5 F0=10000 AV=60 OQ=100 DI=0 TL=2147483647 FL=32767;
      sc_row UI=5 AV=100000 AH=-100000 AF=100000 AB=100000 A1F=-100000 A2F=100000 A3F=-100000 A4F=100000 A5F=-100000 A6F=100000 A7F=-100000 A8F=100000;
      sc_row UI=0 F0=500 AV=60 OQ=50; sc_row UI=1947; } | sc_std | sc_case ok-frames-at-their-ends play 0
    # flutter up to the 821,217th sample of a run, and again after an open (38 x 21,465 = 815,670)
    { i=0; while [ $i -lt 38 ]; do sc_row UI=1947; i=$((i + 1)); done; sc_row UI=503; sc_row UI=5 FL=1 F0=1000 AV=60 OQ=50;
      sc_row UI=5 FL=0 F0=1000 AV=60 OQ=50; echo "# close"; echo "# open"; sc_row UI=5 FL=1 F0=1000 AV=60 OQ=50; } | sc_std | sc_case ok-flutter-in-time play 0

    # ---- order (4.1) ----------------------------------------------------------------------------
    { sc_head; sc_hdr; echo "$sc_voiced"; } | sc_case order-row-before-open play 2
    { echo "$sc_voiced"; echo "# close"; echo "$sc_voiced"; } | sc_std | sc_case order-row-after-close play 2
    { echo "$sc_voiced"; echo "# configure"; echo "$sc_voiced"; } | sc_std | sc_case order-row-after-configure play 2
    { echo "$sc_voiced"; echo "# open"; } | sc_std | sc_case order-open-while-open play 2
    { echo "$sc_voiced"; echo "# create"; echo "# open"; } | sc_std | sc_case order-open-after-create play 2
    { echo "$sc_voiced"; echo "# create"; echo "# configure NF=4"; echo "# open"; } | sc_std | sc_case order-configure-after-create-short play 2
    { echo "$sc_voiced"; echo "# create"; echo "# configure SR=11025 NF=5 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0"; echo "# configure time_scale=100"; echo "# open"; } | sc_std | sc_case order-configure-after-create-in-two play 2
    { echo "$sc_voiced"; echo "# create"; echo "$sc_voiced"; } | sc_std | sc_case order-row-after-create play 2

    # ---- settings (4.1) -------------------------------------------------------------------------
    for sc_s in SR=22050 SR=0 SR=8001 SR=-11025 NF=0 NF=9 NF=-1 RS=32768 RS=-32769 time_scale=-1 time_scale=100001 \
                GV=100001 GV=-100001 GH=100001 GH=-100001 GF=100001 GF=-100001 G0=100001 G0=-100001; do
        { sc_head $sc_s; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case "set-head-$sc_s" play 2
        { echo "$sc_voiced"; echo "# configure $sc_s"; echo "# open"; echo "$sc_voiced"; } | sc_std | sc_case "set-body-$sc_s" play 2
    done

    # ---- frames and magnitudes (4.1) ------------------------------------------------------------
    for sc_s in UI=-1 UI=-2147483648 F0=19 F0=1 F0=-1 F0=10001 F0=2147483647 OQ=101 OQ=-1 DI=101 DI=-1 TL=-1 TL=-2147483648 FL=32768 FL=-1 \
                AV=100001 AV=-100001 AH=100001 AH=-100001 AF=100001 AF=-100001 AB=100001 AB=-100001 \
                A1F=100001 A1F=-100001 A2F=100001 A3F=-100001 A4F=100001 A5F=-100001 A6F=100001 A7F=-100001 A8F=100001 A8F=-100001 \
                UI=1948 UI=2147483647; do
        { echo "$sc_voiced"; sc_row $sc_s; } | sc_std | sc_case "frame-$sc_s" play 2
    done
    { sc_head time_scale=100000; sc_hdr; echo "# open"; sc_row UI=1; sc_row UI=2; } | sc_case frame-UI-times-scale play 2
    { sc_head SR=8000 time_scale=100000; sc_hdr; echo "# open"; sc_row UI=2; sc_row UI=3; } | sc_case frame-UI-times-scale-8k play 2
    { i=0; while [ $i -lt 38 ]; do sc_row UI=1947; i=$((i + 1)); done; sc_row UI=504; sc_row UI=5 FL=1 F0=1000 AV=60 OQ=50; } | sc_std | sc_case frame-flutter-too-late play 2

    # ---- form: rows -----------------------------------------------------------------------------
    echo "$sc_voiced" | cut -f1-61 | sc_std | sc_case form-too-few play 2
    printf '%s\t7\n' "$sc_voiced" | sc_std | sc_case form-too-many play 2
    printf '%s\t\t\n' "$sc_voiced" | sc_std | sc_case form-two-tabs-at-row-end play 2
    echo "$sc_voiced" | cut -f1-61 | sed "s/\$/$sc_tab/" | sc_std | sc_case form-last-value-empty play 2
    echo "$sc_voiced" | sed "s/^5$sc_tab/+5$sc_tab/" | sc_std | sc_case form-plus-sign play 2
    echo "$sc_voiced" | sed "s/^5$sc_tab/0x5$sc_tab/" | sc_std | sc_case form-hexadecimal play 2
    echo "$sc_voiced" | sed "s/^5$sc_tab/5.0$sc_tab/" | sc_std | sc_case form-decimal-point play 2
    echo "$sc_voiced" | sed "s/^5$sc_tab/$sc_tab/" | sc_std | sc_case form-empty-value play 2
    echo " $sc_voiced" | sc_std | sc_case form-space-before play 2
    echo "$sc_voiced " | sc_std | sc_case form-space-after play 2
    echo "$sc_voiced" | tr '\t' ' ' | sc_std | sc_case form-spaces-for-tabs play 2
    sc_row UI=5 F1=2147483648 | sc_std | sc_case form-above-32-bits play 2
    sc_row UI=5 F1=-2147483649 | sc_std | sc_case form-below-32-bits play 2
    sc_row UI=5 F1=99999999999999999999 | sc_std | sc_case form-very-long-number play 2
    sc_row UI=5 F1=12a | sc_std | sc_case form-not-a-number play 2
    sc_row UI=5 F1=- | sc_std | sc_case form-lone-minus play 2
    { sc_head; sc_hdr; echo "# open"; printf '0\t0\t55\t%s\n' "$sc_voiced"; } | sc_case form-65-values-under-62-names play 2
    { sc_head; sc_hdr lead; echo "# open"; echo "$sc_voiced"; } | sc_case form-62-values-under-65-names play 2
    { sc_head; sc_hdr lead; echo "# open"; printf 'x\t0\t55\t%s\n' "$sc_voiced"; } | sc_case form-leading-not-a-number play 2
    { sc_head; sc_hdr lead; echo "# open"; printf -- '-1\t0\t55\t%s\n' "$sc_voiced"; } | sc_case form-leading-negative play 2
    { sc_head; sc_hdr lead; echo "# open"; printf '\t\t\t%s\n' "$sc_voiced"; } | sc_case form-leading-empty play 2
    { sc_head; sc_hdr lead; echo "# open"; printf '7\t9223372036854775807\t3\t%s\n' "$sc_voiced"; } | sc_case ok-leading-wrong-unchecked play 0
    { sc_head; sc_hdr lead; echo "# open"; printf '7\t0\t9223372036854775808\t%s\n' "$sc_voiced"; } | sc_case form-leading-above-63-bits play 2

    # ---- form: the head and the header row ------------------------------------------------------
    { sc_head; sc_hdr | sed "s/UI${sc_tab}F0/F0${sc_tab}UI/"; echo "# open"; echo "$sc_voiced"; } | sc_case head-names-out-of-order play 2
    { sc_head; sc_hdr | sed "s/\$/$sc_tab/"; echo "# open"; echo "$sc_voiced"; } | sc_case head-tab-after-names play 2
    { sc_head; sc_hdr | tr '\t' ' '; echo "# open"; echo "$sc_voiced"; } | sc_case head-names-with-spaces play 2
    { sc_head; sc_hdr | cut -f1-61; echo "# open"; echo "$sc_voiced"; } | sc_case head-61-names play 2
    { sc_head; sc_hdr | sed "s/\$/${sc_tab}XX/"; echo "# open"; echo "$sc_voiced"; } | sc_case head-63-names play 2
    { sc_head; printf 'frame\toffset\t'; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-two-leading-names play 2
    { sc_head; echo " # not a comment"; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-space-before-hash play 2
    sc_head | sc_case head-no-header-row play 2
    : | sc_case head-empty-file play 2
    echo "# SR=11025" | sc_case head-one-line play 2
    for sc_s in SR NF RS GV GH GF G0 OS time_scale volume; do
        { sc_head | grep -v "^# $sc_s="; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case "head-without-$sc_s" play 2
    done
    { sc_head; echo "# NF=4"; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-setting-twice play 2
    { sc_head; echo "# volume=100"; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-volume-twice play 2
    { sc_head | sed 's/^# SR=/# SR= /'; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-space-before-value play 2
    { sc_head | sed 's/^# SR=11025/# SR =11025/'; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-space-before-equals play 2
    { sc_head | sed 's/^# SR=11025/# SR=11025 /'; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-space-after-value play 2
    { sc_head | sed 's/^# SR=11025/# SR=11025 NF=5/' | grep -v '^# NF='; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-two-on-a-line play 2
    { sc_head | sed 's/^# SR=/# sr=/'; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-small-letters play 2
    { sc_head SR=+11025; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-plus-sign play 2
    { sc_head SR=abc; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-not-a-number play 2
    { sc_head SR=; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-no-value play 2
    { sc_head volume=2147483648; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-volume-above-32-bits play 2
    { echo "# format=another/1"; echo "$sc_voiced" | sc_std; } | sc_case head-another-format play 2
    { sc_head; echo "${sc_format}0"; sc_hdr; echo "# open"; echo "$sc_voiced"; } | sc_case head-another-version play 2

    # ---- form: the calls between the rows -------------------------------------------------------
    for sc_s in "# bogus" "#" "# " "#comment" "# open " "# open now" "# close now" "# create now" "# OPEN" "#open#" \
                "# volume = 50" "# volume=+5" "# volume=abc" "# volume=" "# volume=7 " "# volume=7 x" "# volume=2147483648" "# volume" \
                "# configure NF=4 NF=5" "# configure bogus=3" "# configure volume=4" "# configure NF=x" "# configure NF" "# configure NF=" \
                "# configure NF=+4" "# configurex" "# configure=NF" \
                "# utterance=abc" "# utterance= 2" "# utterance=-2 wave=direct" "# utterance=" "# utterance=0" "# utterance=2foo" \
                "# utterance=2147483648" "# utterance" "# SR=11025" "$sc_format" "# clarus=1"; do
        sc_n=$(printf '%s' "$sc_s" | tr -c 'A-Za-z0-9=\n' '_')
        { echo "$sc_voiced"; echo "# close"; printf '%s\n' "$sc_s"; } | sc_std | sc_case "call-$sc_n" play 2
    done

    # ---- --check --------------------------------------------------------------------------------
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t0\t55\t%s\n' "$sc_voiced"; printf '1\t55\t0\t%s\n' "$(sc_row UI=0)"; printf '2\t55\t55\t%s\n' "$sc_voiced";
      echo "# close"; echo "# configure SR=8000 time_scale=250"; echo "# open"; printf '3\t110\t100\t%s\n' "$sc_voiced"; } | sc_case check-true check 0
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t0\t55\t%s\n' "$sc_voiced"; printf '2\t55\t55\t%s\n' "$sc_voiced"; } | sc_case check-wrong-frame check 4
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t0\t55\t%s\n' "$sc_voiced"; printf '1\t56\t55\t%s\n' "$sc_voiced"; } | sc_case check-wrong-offset check 4
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t0\t54\t%s\n' "$sc_voiced"; } | sc_case check-wrong-length check 4
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t9223372036854775807\t55\t%s\n' "$sc_voiced"; } | sc_case check-offset-of-63-bits check 4
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t9223372036854775808\t55\t%s\n' "$sc_voiced"; } | sc_case check-offset-above-63-bits check 2
    { sc_head; sc_hdr lead; echo "# open"; printf '0000000000000000000000000\t000\t055\t%s\n' "$sc_voiced"; } | sc_case check-leading-zeros check 0
    echo "$sc_voiced" | sc_std | sc_case check-no-columns check 2
    { sc_head; sc_hdr lead; echo "# open"; printf '0\t0\t55\t%s\n' "$sc_voiced"; printf '1\t55\t55\t%s\n' "$(sc_row UI=5 OQ=101)"; } | sc_case check-refused-row check 2

    # ---- waves ----------------------------------------------------------------------------------
    { echo "$sc_voiced"; echo "$sc_silent"; } | sc_std | sc_case wave-plain wave 0
    { sc_head volume=1000; sc_hdr; echo "# open"; echo "$sc_voiced"; echo "$sc_voiced"; } | sc_case wave-beyond-sixteen-bits wave 0
    { sc_head; sc_hdr; echo "# configure SR=8000"; echo "# open"; echo "$sc_voiced"; } | sc_case wave-rate-set-before-samples wave 0
    { echo "$sc_voiced"; echo "# configure SR=8000"; } | sc_std | sc_case wave-rate-changed-after-samples wave 0
    { echo "$sc_voiced"; echo "# configure SR=8000"; echo "# open"; sc_row UI=0; } | sc_std | sc_case wave-rate-changed-and-no-sample wave 0
    { sc_head; sc_hdr; echo "# configure SR=8000"; } | sc_case wave-no-samples wave 0
    { echo "$sc_voiced"; echo "# configure SR=8000"; echo "# open"; echo "$sc_voiced"; } | sc_std | sc_case wave-rate-changed-inside wave 2
    { echo "$sc_voiced"; echo "# utterance=1"; echo "# configure SR=8000"; echo "# open"; echo "$sc_voiced"; } | sc_std | sc_case wave-rate-changed-inside-first split 2
    { sc_head; sc_hdr; echo "# utterance=1 a"; echo "# open"; echo "$sc_voiced"; echo "$sc_voiced"; echo "# close"; echo "# utterance=2 b"; echo "# configure SR=8000";
      echo "# open"; echo "$sc_voiced"; echo "# close"; echo "# utterance=7"; echo "# open"; echo "$sc_voiced"; echo "$sc_voiced"; echo "$sc_voiced"; echo "# close"; } | sc_case wave-split split 0
    { sc_head; sc_hdr; echo "# utterance=1"; echo "# utterance=2"; echo "# open"; echo "$sc_voiced"; echo "# utterance=3"; echo "# configure SR=8000"; echo "# utterance=4"; } | sc_case wave-split-empty split 0
    { echo "$sc_voiced"; echo "# utterance=1"; echo "$sc_voiced"; echo "# utterance=2"; echo "$sc_voiced"; } | sc_std | sc_case wave-split-samples-before-first split 0
    { echo "$sc_voiced"; echo "$sc_voiced"; } | sc_std | sc_case wave-split-no-utterance-line split 0
}
