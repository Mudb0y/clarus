#!/bin/sh
# t_carried.sh BUILD_DIR -- the real back end for kind dict (tools/datac/kind_dict.c) refuses what a
# compiler must not forgive and takes what is good: a hand-written entry needs its `cite:`, the
# source it names is registered and not in copyright, and a file that a caller's loader would
# quietly cut or drop is a fault here, with its file and line.
set -u
B=${1:?usage: t_carried.sh BUILD_DIR}
DC=$B/host/clarus-datac
T=$B/tests/tmp/dict-carried
R=$T/root
D=$T/d/lang/enus/data
tab=$(printf '\t')
fail=0
rm -rf "$T"
mkdir -p "$R/notices/cite" "$D"
printf 'PD-test\n' > "$R/notices/LICENCES"
printf 'Citation: A. Author, A Pronouncing Dictionary, 1890.\nStatus: public-domain\n' > "$R/notices/cite/old1890.txt"
printf 'Citation: B. Author, A Dictionary, 2001.\nStatus: in-copyright\n' > "$R/notices/cite/new2001.txt"

mk() {      # mk NAME ORIGIN: the entries on standard input, under a header
    { printf '#: clarus-data 1\n#: kind dict\n#: lang enus\n#: origin %s\n' "$2"
      case $2 in authored) printf '#: source own\n#: rule entries taken one for one from the cited source\n' ;;
                 *) printf '#: source cite old1890 the whole of it\n#: rule entries taken one for one from the cited source\n' ;; esac
      cat; } > "$D/$1"
}
expect() {  # expect WANT NAME [ERROR-TEXT]: WANT is ok or bad
    out=$("$DC" --root "$R" --check "$D/$2" 2>&1); rc=$?
    case $1 in
    ok)  [ $rc -eq 0 ] || { echo "FAIL $2 was refused: $out"; fail=1; } ;;
    bad) if [ $rc -eq 0 ]; then echo "FAIL $2 was taken"; fail=1
         elif [ -n "${3:-}" ] && ! printf '%s' "$out" | grep -q "$3"; then echo "FAIL $2 was refused for another reason: $out"; fail=1; fi ;;
    esac
}

printf 'ab\tcd\tcite:old1890\nef\tgh\tcite:old1890\n' | mk main-good.dict authored
expect ok main-good.dict
printf 'ab\tcd\n' | mk main-nocite.dict authored
expect bad main-nocite.dict ':7:'
printf 'ab\tcd\tcite:new2001\n' | mk main-copyright.dict authored
expect bad main-copyright.dict 'copyright'
printf 'ab\tcd\tcite:nowhere\n' | mk main-unregistered.dict authored
expect bad main-unregistered.dict 'not registered'
printf 'ab\tcd\nno tab here\n' | mk main-notab.dict literature
expect bad main-notab.dict ':8:'
printf 'ab\tcd\nab\tef\n' | mk main-twice.dict literature
expect bad main-twice.dict ''
printf 'ab cd\tef\n' | mk main-space.dict literature
expect bad main-space.dict ':7:'
printf 'ab\t\n' | mk main-empty.dict literature
expect ok main-empty.dict          # an empty translation silences the word
printf 'ab\tcd\n' | mk what-not-a-volume.dict literature
expect bad what-not-a-volume.dict 'main-<source>'
k=$(printf 'k%.0s' $(seq 1 100))
printf '%s\tcd\n' "$k" | mk main-long.dict literature
expect bad main-long.dict ':7:'
printf '# a comment\nab\tcd\n' | mk main-comment.dict literature
expect ok main-comment.dict
[ $fail -eq 0 ] && echo "t_carried: 10 cases held"
exit $fail
