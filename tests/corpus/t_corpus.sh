#!/bin/sh
# t_corpus.sh BUILD_DIR -- validate that every session file of tests/corpus is well-formed.
#
# Session files are consumed by clarus-stage and clarus-events and must list setup items in fixed
# startup order before spoken commands (`text`, `index`, `set`, `vset`, etc.). Requires only awk.
set -eu
fail=0
n=0
for f in tests/corpus/*.cls; do
    [ -f "$f" ] || continue
    n=$((n + 1))
    why=$(awk '
        BEGIN { n = split("lang default annotations real-world voice vparam buffer rate wideband ssml", o, " ")
                for (i = 1; i <= n; i++) rank[o[i]] = i
                m = split("text index set vset copy-voice dict-entry dict then stop reset", s, " ")
                for (i = 1; i <= m; i++) rank[s[i]] = n + 1
                stage = 0; bad = 0 }
        bad { next }
        /^#/ { next }
        /^$/ { print "line " NR ": an empty line"; bad = 1; next }
        { w = $1
          if (!(w in rank)) { print "line " NR ": not an item of a session: " w; bad = 1; next }
          if (rank[w] < stage) { print "line " NR ": out of the fixed order: " w; bad = 1; next }
          stage = rank[w]
          if (w == "text") texts++
          last = w }
        END { if (bad) exit
              if (texts == 0) print "no text"
              else if (last != "then" && last != "stop" && last != "reset") print "the last utterance is not ended" }' "$f")
    if [ -n "$why" ]; then
        echo "t_corpus: $f: $why" >&2
        fail=1
    fi
done
if [ "$n" -eq 0 ]; then
    echo "t_corpus: no session file under tests/corpus" >&2
    exit 1
fi
[ $fail -eq 0 ] && echo "t_corpus: $n session files, each in the one written form"
exit $fail
