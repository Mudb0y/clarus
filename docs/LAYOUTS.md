# Building speech rules without reference trees

To change a sound, edit the [speech rules](RULES.md) and rebuild with
`zig build install`. This works without any `.clm` files. Leave the
inventories, vocabulary, dictionaries and other language data in place.
The segment program declares its own interface. Timing, pitch and targets
each have a `.layout` file alongside their rules. [Voice setup](VOICE.md)
compiles directly from shared and local settings.

A layout tells the compiler which features an output reads, how to
interpret its result and which diagnostic entry to report. For example,
the [Korean transition edit](RHYTHM.md#lengthening-a-korean-transition)
changes a length from 36 to 38 ms while keeping entry 192 of 620.
An entry identifies an input context. Several entries can use one
shared length. Edit the length in `transition.rules`. Changing a number
in a map could break traces for other users of that length.

## Compile and verify a single stage

Run these commands in Bash from the checkout. The first build, query
and audit use the Korean inventory, [sound groups](GROUPS.md), rules and timing layout. Only
the last command reads reference predictions.

```bash
zig build host -Doptimize=ReleaseSmall
d=lang/kokr/data
inputs=("$d"/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,timing.rules,transition.rules,consonant.rules,nucleus.rules})
dc=zig-out/host/clarus-datac
"$dc" -o timing.pack "${inputs[@]}" "$d/timing.layout"
"$dc" --explain timing/lead snd=8 onset=1 --pack timing.pack
"$dc" --audit-rules timing.pack
"$dc" --check --against timing.pack "${inputs[@]}" "$d/timing.clm"
```

The query prints 360 ticks at entry 192. The audit checks the pack for
remaining trees. The last command checks the rules against the reference
and compares the resulting timing section byte for byte with the one in
`timing.pack`. An intentional change can still build, and the comparison
will identify the disagreement. Passing a layout to `--check` is an error.

For all languages, run `zig build check-rules`. This verifies
the reference comparisons, pack audits and section comparisons together.
It includes diagnostic entries and self-tests. Source manifests differ
because each compiler invocation reads different files. The reference
build with `-Drule-vm=false` uses the original models.

## Fusing rule answers with diagnostic maps

For the later migration of voice setup, pitch adjustments and English
verb families, see the [comparison with `74a9578`](COMPATIBILITY.md).

The compiler can emit one program to select a result and another
to identify its diagnostic entry. With `-Dfuse-rules`, it can make
one decision supply both. Editable `ReleaseSmall` builds enable fusion
by default. Other optimisation modes keep separate programs by default.
The installed library still needs
only the rules, layouts and usual supporting data to build. The
separate check uses the references.

```sh
zig build -Doptimize=ReleaseSmall -Dfuse-rules=false --prefix zig-out/ordinary -j1
zig build -Doptimize=ReleaseSmall --prefix zig-out/fused -j1
zig build check-rules -Doptimize=ReleaseSmall -j1
python3 -B tools/dev/compare_speech.py zig-out/ordinary zig-out/fused --voice-sweep --jobs 1
python3 -B tools/dev/bench_speech.py zig-out/ordinary zig-out/fused --language fi-FI
```

For a single stage add `--fuse-rules` to both the `-o` and `--check`
commands above. Keep using the source viewer to find a rule by
line number. The viewer compiles its inputs in source order and
checks the answer and entry. A query against a fused pack shows
the compiled branch path.

The compiler partitions the inputs wherever a rule or layout test
changes truth value. During this check it records the answer at
each reached entry, after resolving contours, record numbers and
span choices. If every region reaching a given entry yields the
same result, the compiler can store that result there. A
[format 4 index](FORMATS.md#59-compiled-clm-layout) tracks diagnostic
entry numbers in the branch bytecode. An impossible path keeps its
ordinal and reuses a valid neighbouring operand. No input selects it.

An edit can introduce a new distinction. In Canadian French
[`transition-target`](../lang/frca/data/timing.rules), change the
head-size threshold from 65 to 64. With `snd_prev=38 p_type=8
snd_next=0`, sizes 63 and 64 still reach entry 6 of `lead.target`.
Now 63 turns the target off and 64 turns it on. The compiler retains
both programs for that output. Other outputs can still fuse. The
[regression test](../tests/vectors/pack/t_fuse.zig) also changes an
answer without splitting an entry and checks that fusion still works.

The compiler tries selectors with at least two diagnostic
entries. Constant selectors, fixed settings,
accent tables and the phoneme VM keep their existing representations.
The branch representation saves space on disk. It can cost more to
open a language. At load time each 64-byte block of branch instructions
gets a four-byte checkpoint. The compressed branch stream carries
neither the checkpoints nor the original per-test counts.

### Measurements for the first fused build

The comparison used all languages on native x86-64 Linux, Zig 0.17.1,
`-Doptimize=ReleaseSmall -Dwerror`. The ordinary build used Clarus
`1ef04e1`. The reference build used `-Drule-vm=false` at `1da6ec7`.
The change between these two commits affects only editable phone
programs, their tools, tests and guides. The reference build reads
the same original measurements. Historical training provenance
remains unverified.

| Measurement | Ordinary rules | Fused rules | Reference |
|---|---:|---:|---:|
| Shared library bytes on disk | 12,017,464 | 9,850,376 | 9,750,312 |
| First engine CPU time, sum in ms | 1,744.9 | 2,107.0 | 2,090.3 |
| Warm utterance CPU time, sum in ms | 67.13 | 65.33 | 65.67 |
| Largest warm anonymous memory increase, KiB | 23,260 | 24,128 | 24,160 |

Run [the Linux benchmark](../tools/dev/bench_speech.py) with the
three prefixes, `--rounds 6 --repeats 12`. We pinned it to one CPU.
It rotates the builds and uses a fresh process for each language
and round. Timing starts after loading the library. Each process
speaks one warm-up sentence, then repeats the same sentence 12
times with audio discarded. Each sum uses a single median per
language. Memory is the change in anonymous resident pages since
loading the library, measured after speaking. These short samples
do not estimate peak memory or predict speed on every machine.

| Stage | Outputs | Fused | Diagnostic entries in fused outputs |
|---|---:|---:|---:|
| Timing | 231 | 101 | 580,779 |
| Pitch | 606 | 349 | 217,287 |
| Acoustic targets | 648 | 472 | 830,316 |

The selector checks compared 2,547,870 regions. All 15 languages
passed the comparison of the four program sections against a build
with reference checks enabled. In particular, 378 unreachable
entries in the selector maps retain their positions. The compiled
values for such entries carry no claim about historical predictions.
The voice sweep matched original Clarus `36d248a` on all 576 WAV
and event pairs. All five Linux 7.3.9 x86-64 kernel self-test hashes
matched in QEMU.

All eleven compressed language families got smaller. Together they
fell from 10,845,716 to 8,678,612 bytes. Their expanded pools grew
from 52,843,792 to 56,619,536 bytes. The engine loads families as
needed. The median per-language increase after speaking was 868 KiB.
The original branch counts alone occupied 6,509,840 bytes across all
45 model sections. Of 1,627,460 counts, 5,655 exceeded 255.

An earlier prototype assigned record numbers in encounter order and
produced a 9,843,784-byte library. A layout and a reference can
introduce equivalent records in different orders. The integrated
compiler keeps the deterministic assignment used in the ordinary
build, so the complete sections remain comparable byte for byte.
The prototype also lacked the origin marker for the pack audit.

### Compact diagnostic entries

The next experiment kept the entire 8,587,474-byte instruction stream
unchanged. One option was to group 128 subtree counts, using byte
tags for small values and a local overflow table. That would have
taken 1,727,900 bytes including group offsets. A bitmap of leaf
positions with one cumulative count per 128 bytes took 1,342,280
bytes and two bit counts per lookup. Its prototype averaged about
21 ns per lookup.

The chosen index stores a local entry number and a short distance
back to an instruction boundary. Each lookup counts leaves from
there or from the start of the current output, whichever is later.
The table below gives the total index bytes across 45 sections.
Times are from a single-core GCC 16.2 `-O2` microbenchmark using
all 1,628,382 leaf positions once each in shuffled order. The
starting position was known. These times exclude the decision walk
and apply only to calls requesting entry numbers.

| Bytes between checkpoints | Index bytes | Mean lookup time in ns |
|---:|---:|---:|
| 16 | 2,146,968 | 53 |
| 32 | 1,073,540 | 73 |
| 64 | 536,820 | 104 |
| 128 | 268,456 | 186 |
| 256 | 134,284 | 338 |

We chose 64 bytes to keep the scan under 75 bytes while removing
over 91% of the original index. The reconstructed model dumps
matched the first fused build (`7446942`) in all 45 sections.
Across the eleven families, the expanded pools fell from 56,619,536
to 50,646,512 bytes. The compressed branch stream stayed at
2,932,713 bytes. With other bundle data included the language
payload fell by 1,785 bytes. Reader code and alignment consumed
1,081 of those bytes, leaving a 704-byte reduction in the library.

We repeated the six-round benchmark above with all four builds
rotating on the same core. The first three builds use the same
commits as above. The fourth uses the 64-byte checkpoints.
Adding the reader also grew the current ordinary library by 1,104
bytes to 12,018,568. The table keeps the previous ordinary build
as the baseline.

| Measurement | Ordinary rules | Reference | First fusion | Indexed fusion |
|---|---:|---:|---:|---:|
| Shared library bytes on disk | 12,017,464 | 9,750,312 | 9,850,376 | 9,849,672 |
| First engine CPU time, sum in ms | 1,729.3 | 2,092.0 | 2,099.9 | 2,117.9 |
| Warm utterance CPU time, sum in ms | 66.83 | 64.85 | 65.25 | 65.23 |
| Median warm anonymous memory increase, KiB | 5,340 | 6,528 | 6,364 | 5,648 |
| Largest warm anonymous memory increase, KiB | 23,260 | 24,160 | 24,128 | 23,480 |

Comparing like languages before taking the median, the new index
saved 648 KiB after speech against the first fusion. Compared with
ordinary rules, it cost 220 KiB after speech and 28.5 ms to open
a language. Warm speech times were close. The largest measured
memory increase with respect to the ordinary build was 548 KiB for
Finnish. The engine can keep temporary allocation pages resident
even after a smaller language pool has been reconstructed.

For the indexed build we left all 60 reference files out of a
source copy. The complete generated language bundle matched byte
for byte. A build from that copy for `x86-linux-musl` also matched
the original 64-bit Clarus on one sample per language under
`qemu-i386` at L3, L5, L6, events and WAV output. On native x86-64
the 576 voice cases matched all 47,866,670 WAV bytes and 847,161
event bytes. The kernel test in QEMU matched the five expected
audio hashes on Linux 7.3.9 x86-64.

### Sharing repeated decisions

[The branch benchmark](../tools/dev/bench_branches.py) tries common
subexpression elimination on complete ordered subtrees. It reads
trusted local compiler output. To reproduce the experiment, run
these commands from the repository root in Bash. The output should
list 45 sections.

```bash
mkdir -p zig-out
zig build check-rules -Doptimize=ReleaseSmall -Dfuse-rules -j1 >zig-out/branches.log 2>&1
mapfile -t packs < <(sed -n 's/: [0-9][0-9]* fused rule maps.*//p' zig-out/branches.log)
python3 -B tools/dev/bench_branches.py "${packs[@]}" --scope family model global
```

All variants write the original predicates and answers in preorder
and omit jumps. The decoder recovers each jump from the byte
length of its first child after expansion. A subtree has a key made
of its predicate, its child keys and the difference between the
first answers of the two children. Equal keys mean that all answers
differ by one constant. Equal first answers also imply identical
subtrees. Keys retain the order of the children and every leaf
position, even where sibling answers agree.

The exact variant can replace a subtree with byte 224 and a
variable-length distance to a completed test in postorder. The
offset variant also allows byte 225, a distance and a signed
difference encoded with zigzag and unsigned LEB128. The encoder
keeps a reference only if it is shorter than the literal subtree.
The offset can act on numeric record IDs during reconstruction.
An offset in IDs implies no acoustic relationship between records.
Across models the decoder always restores the destination model's
operands and bindings. In the first run at `f3b8161`, every variant
verified all 8,587,474 bytes of reconstructed instructions, including
the jumps.

| Scope of shared dictionary | Literal bytes after LZMA | Exact bytes after LZMA | With offsets after LZMA |
|---|---:|---:|---:|
| Each model | 3,598,498 | 3,688,875 | 3,861,272 |
| Each language family | 3,583,917 | 3,679,378 | 3,867,261 |
| All languages at once | 3,577,965 | 3,687,916 | 3,922,976 |

The experiment uses raw LZMA1 at preset 6 on each group of branch
programs in isolation. It omits container headers, index space and
decoder code. A single global dictionary also loses independent
loading by family. With family dictionaries the exact graph cut
the number of literal tests from 1,627,460 to 1,461,110 and the
offset graph to 1,358,908. Uncompressed bytes dropped from 6,899,349
to 6,364,479 and 6,240,838 respectively. After compression both
graphs cost more than the literal programs. The branch stream at
`99c466f` used 2,932,713 bytes with its specialised predictors.
A different encoding of graph references could change the result.

We repeated the comparison after lowering the cutoff to two entries.
Each variant reconstructed 8,597,210 bytes across the 45 sections.
Sharing identical subtrees within families removed 166,602 literal
tests but added 95,514 bytes after LZMA. A single global dictionary
saved just 5,659 bytes over family dictionaries on literal programs.
The release keeps independent family loading and uses 2,917,994
bytes for the specialised branch streams.

| Scope with two-entry cutoff | Literal bytes after LZMA | Exact bytes after LZMA | With offsets after LZMA |
|---|---:|---:|---:|
| Each model | 3,602,484 | 3,692,986 | 3,865,623 |
| Each language family | 3,587,809 | 3,683,323 | 3,871,785 |
| All languages at once | 3,582,150 | 3,692,094 | 3,927,369 |

### Predicting longer arguments

The compiler emits 1,627,460 tests in the 45 fused sections. Of these,
272,035 use a multi-byte argument. The older compressor let every
set test share the same prediction for each byte after the first.
The [new encoding](FORMATS.md#32-inspecting-the-reconstruction-rules)
uses the feature to select that prediction. The highest feature
number in this sample was 74. Reusing the top 32 of 128 contexts for
each test type left room for all of these features. Larger feature
numbers still work and share some prediction counts. The bytecode
retains the original feature numbers.

We extracted the six input streams from each compiled model and
reproduced the exact starting size with the production encoder.
Each successful trial passed a full encode and decode comparison.
Except for the last row, the following experiments vary just one
part of the existing encoder. Sizes include the predictor headers.

| Experiment | Branch stream bytes |
|---|---:|
| Existing four encodings | 2,932,713 |
| Use the same context for the first and all later argument bytes | 2,991,642 |
| Predict later bytes from the low four bits of the preceding byte | 2,937,984 |
| Give each test type eight additional contexts for later bytes | 2,927,949 |
| Give each test type 32 or 64 additional contexts | 2,927,100 |
| Halve the history counts at 15 observations | 2,970,715 |
| Halve at 40 observations | 2,924,464 |
| Share 128 contexts, halve at 36 and reduce the shared opcode and argument weights | 2,914,085 |

The compiler tries the last combination as a fifth option in format
4. All 45 models selected it. It adds no predictor arrays and saves
18,628 bytes of compressed instructions. The compiler measures the
cost for each edited model and keeps the previous encoding on a tie.

We repeated the same native Linux benchmark with six rounds of
twelve warm utterances per language. The fourth column is the
checkpoint implementation at `99c466f`. The last column includes
feature-specific argument coding.

| Measurement | Ordinary rules | Reference | Checkpoints | New compressor |
|---|---:|---:|---:|---:|
| Shared library bytes on disk | 12,017,464 | 9,750,312 | 9,849,672 | 9,830,776 |
| First engine CPU time, sum in ms | 1,748.1 | 2,099.4 | 2,112.0 | 2,103.4 |
| Warm utterance CPU time, sum in ms | 67.10 | 64.76 | 64.89 | 65.29 |
| Median warm anonymous memory increase, KiB | 5,340 | 6,528 | 5,648 | 5,652 |
| Largest warm anonymous memory increase, KiB | 23,260 | 24,160 | 23,480 | 23,484 |

Relative to the checkpoint build the median paired difference was
−0.73 ms to open a language, +0.009 ms per warm utterance and +4 KiB
after speech. These small differences do not establish a speed change.
Compared with the ordinary rules baseline, the new compressor and
fusion together saved 2,186,688 bytes on disk. Median paired costs
were 26.6 ms at first use and 224 KiB after speech. The library was
still 80,464 bytes larger than the same-platform reference.

With the new reader the ordinary build measured 12,018,760 bytes.
The benchmark uses the original ordinary build as its fixed baseline.
Every standalone language pack matched `99c466f` byte for byte.
The 576 voice and event comparisons and all five Linux kernel
audio hashes matched. The 32-bit Linux build, made with the 60
reference files absent, produced the same bundle as the native
build. The stage and WAV comparison passed for all 15 languages
under `qemu-i386`. Its library measured 9,688,868 bytes, which is
specific to that target.

### Sharing resonator coefficients

The six decay and cosine tables originally occupied 71,892 bytes.
All 8,982 entries at 11,025 Hz matched the even frequencies of the
corresponding wideband curves. We retained one copy of those values.
Storing each block as a [slope with a one-bit correction per entry](../tools/gen/README)
reduced the four remaining arrays to 7,992 bytes. A 32-entry block
failed to fit the 8 kHz cosine with one correction bit. Shortening
that block to 16 worked. Reconstructing the six arrays reproduced
every one of the original 35,946 signed values, including the first
ten wideband cosine entries.

The unarchived native fused library shrank from 9,830,776 bytes
at `76eb586` to 9,767,032 bytes. In the same six-round test, paired
medians rose by 1.20 ms at first use and 0.107 ms per warm utterance.
The sum of warm utterance medians rose from 64.73 to 66.27 ms.
The integer lookup costs a multiply, shifts and additions in the
resonator setup. The tables stay read-only and require no new
runtime allocation.

### English spelling cues

The shared English reader used 2,563 string pointers in 68 membership
lists. The [editable word groups](RULES.md#english-word-groups)
occupy 10,930 bytes as [five-bit keys](DESIGN.md#82-files-of-a-language).
The list whose positions identify the different homographs stays in
its original order in the reader. A migration check compared each
list with its source and matched 149,139 lookups, including misses.

Storing each word in ASCII with a 16-bit offset and one end offset
per group would take 18,742 bytes. An estimate for front coding
stores a one-byte prefix and suffix length pair, a five-bit packed
suffix rounded up to bytes, and a 16-bit offset per block plus a final
offset per group. With blocks of eight it takes 11,033 bytes. With
blocks of sixteen it takes 10,565 bytes, saving 365 bytes at the cost
of reading up to fifteen preceding spellings. The chosen length index
allows a binary search directly in the read-only array.

On native x86-64 Linux, eliminating 2,563 relocations saved 61,512
bytes in `.rela.dyn`. The library shrank by 81,440 bytes in total.

The [six-round benchmark](#measurements-for-the-first-fused-build)
rotated all six builds on one CPU. Initialisation and warm speech are
sums of the 15 per-language medians. Memory columns report the median
and largest increase in anonymous resident pages after speaking.

| All-language library | File bytes | First engine ms | Warm speech ms | Median KiB | Largest KiB |
|---|---:|---:|---:|---:|---:|
| Ordinary at `1ef04e1` | 12,017,464 | 1,751.0 | 67.29 | 5,340 | 23,260 |
| Reference at `1da6ec7` | 9,750,312 | 2,108.8 | 65.25 | 6,528 | 24,160 |
| Fused at `12a9cf4` | 9,767,032 | 2,113.0 | 66.81 | 5,644 | 23,480 |
| Ordinary with cues | 11,873,576 | 1,725.7 | 67.61 | 5,332 | 23,256 |
| Reference with cues | 9,606,184 | 2,077.0 | 66.25 | 6,524 | 24,156 |
| Fused with cues | 9,685,592 | 2,095.2 | 66.34 | 5,648 | 23,480 |

The fused library is 64,720 bytes smaller than the earlier reference.
The coefficient and cue changes also benefit the reference compiler.
With the same reader and synthesiser, the editable version still costs
79,408 bytes on disk. Of these, 64,524 belong to the compressed language
data. The median paired difference against the current reference is
+0.95 ms at first use, −0.004 ms per warm utterance and −676 KiB after
speech. Against ordinary rules built from the same source, fusion
saves 2,187,984 bytes, adds 28.1 ms at first use and adds 224 KiB
after speech. These timing differences describe one machine.

The compiled packs still matched `76eb586`. All 200 Linux tests ran
and passed. All 576 voice and event comparisons and five kernel
audio hashes matched. The reference-free x86 Linux build produced
the same embedded data and matched the original speech samples for
all 15 languages under QEMU. In a separate build, adding one
[instrument to the cues](RULES.md#english-word-groups) changed the
reading of *bass clarinet* in both dialects. The fish sentence and
*bass player* retained their original audio.

### Sharing Japanese accent fields

The compiled Japanese dictionary has 325,144 spellings and 425,189
analyses. Just 648 distinct endings cover the final three accent
fields. The [grouped dictionary format](FORMATS.md#31-embedded-language-families)
stores each ending once. The leading class number of each analysis
also predicts its cost and accent. Grouping by class preserves the
sequence of similar spellings within each group. The encoder checks
the entire 16,935,032-byte table after reconstruction.

For comparison, compressing just the three original accent streams
together took 205,394 bytes. Grouping each stream by class took
171,046. Joining the fields into a dictionary and grouping its indices
took 128,505 with variable-length indices. We used two byte planes
for direct indexing. Including the trial directory and string lengths,
frequency order took 132,292 bytes against 135,422 for encounter
order and 176,142 for lexical order. Using byte offsets directly
took at least 163,703 bytes across those orders.

The original cost stream compressed to 502,234 bytes on its own.
Grouping by class took 483,056. Keeping adjacent bytes of each
cost together took 487,854. Further grouping by ending took 485,097.
The selected approach uses one shared ordering for costs and indices.

Across the whole Japanese family the filtered input shrank by
1,960,723 bytes. The stored family shrank from 2,486,222 bytes to
2,395,060. At the original 16-entry fusion cutoff the all-language
library measured 9,594,968 bytes. The decoder and alignment cost
538 bytes, leaving a net saving of 90,624. This benefits both the
reference and editable builds.

### Choosing the release build

We varied the minimum number of entries eligible for fusion in
`fuse_rules` in [the model compiler](../tools/datac/kind_model.c).
Each trial used an otherwise identical source copy without any of
the 60 stage references. This table counts every language. Library
bytes include the loader, reader, synthesiser and data.

| Minimum entries | Library bytes | Stored data bytes | Expanded family bytes |
|---:|---:|---:|---:|
| 16 | 9,594,968 | 8,566,568 | 50,646,512 |
| 8 | 9,591,800 | 8,563,412 | 50,641,104 |
| 4 | 9,591,240 | 8,562,828 | 50,638,872 |
| 2 | 9,589,880 | 8,561,459 | 50,638,200 |
| 1 | 9,590,520 | 8,562,104 | 50,638,144 |

Two entries gave the smallest library. Fusing constant selectors
reduced the expanded size slightly and cost 640 bytes on disk.
The [French timing test](../tests/vectors/pack/t_fuse.zig) now
checks nine fused outputs and eight after an edit splits one entry.

We also tested `-Dprocedural` independently on the English cue build
at `b6ff9ba`. Calculating 8,705 acoustic midpoints saved 3,690 bytes
in the streams and 1,584 in the library. With the new dictionary
layout and cutoff the same 8,705 midpoints saved 3,688 stream bytes
and 2,416 library bytes, producing a 9,587,464-byte library.
The option remains off by default because the small saving requires
a further 32 KiB temporary index and extra work when opening a language.
In a separate six-round comparison against the release, the median
paired differences were +0.36 ms at first use, +0.028 ms per warm
utterance and 0 KiB after speaking. Both builds matched the original
576 WAV and event pairs.

The default `ReleaseSmall` build and the two-entry trial without
the reference files had byte-identical bundles. The compiler fused
126 of 231 timing outputs, 445 of 606 pitch outputs and 641 of 648
acoustic outputs. Their 1,630,497 diagnostic entries use 537,428
bytes of expanded checkpoints. The original source programs and the
fused answers agreed in 2,547,870 comparison regions. The four stages
of each language matched the separate reference check.

The following [six-round run](#measurements-for-the-first-fused-build)
used the same native Linux target and benchmark as before. Opening
and speaking times are sums of the 15 per-language medians. Memory
columns measure anonymous resident pages after speaking.

| All-language library | File bytes | First engine ms | Warm speech ms | Median KiB | Largest KiB |
|---|---:|---:|---:|---:|---:|
| Ordinary at `1ef04e1` | 12,017,464 | 1,729.7 | 66.38 | 5,340 | 23,260 |
| Reference at `1da6ec7` | 9,750,312 | 2,089.5 | 64.33 | 6,528 | 24,160 |
| Fused at `b6ff9ba` | 9,685,592 | 2,080.0 | 65.77 | 5,648 | 23,480 |
| Current `-Dfuse-rules=false` | 11,782,968 | 1,717.9 | 67.13 | 5,336 | 23,256 |
| Current `-Drule-vm=false` | 9,515,560 | 2,077.8 | 67.15 | 6,528 | 24,156 |
| Current release | 9,589,880 | 2,056.8 | 64.37 | 5,644 | 23,484 |

Use the median of paired differences to compare like languages.
Against the same compiler with fusion off, the release saves
2,193,088 bytes on disk and adds 24.7 ms at first use and 228 KiB
after speech. Warm utterances took 0.148 ms less CPU time in this
run. Against the current reference it used 672 KiB less after speech,
1.43 ms less at first use and 0.175 ms less per warm utterance.
Small timing differences can reflect variation between runs.

The editable release beats the earlier reference by 160,432 bytes.
Compared with the current reference, it needs 74,320 more bytes,
including 59,394 in language data. The original Clarus library at
`36d248a` measured 11,961,688 bytes. The release saves 2,371,808
bytes against that build.

The release contains 8,561,459 bytes of compressed language data,
including 2,917,994 bytes of branch streams. The other 1,028,421 bytes
include code, constant tables, ELF metadata and alignment. Holding
that part fixed, reaching 7,000,000 bytes would require saving another
2,589,880 bytes of language data. Reaching 5,000,000 would require
saving 4,589,880. Even removing all branch streams would leave
6,671,886 bytes and lose the corresponding speech decisions.
These figures describe the current design and give no lower bound
on other lossless representations.

### Release checks

The Linux distribution passed all 200 tests with ECI and Speech
Dispatcher enabled. The source viewer passed its 26 tests. A
reference-free edit changed the musical reading in both English
dialects while preserving the two controls. The 576 voice cases
matched all 47,866,670 WAV bytes and 847,161 event bytes from
original Clarus. The release retained all 39 original public symbol
names and versions. Both kernel modules built with warnings treated
as errors. The five audio hashes matched in a Linux 7.3.9 x86-64
guest under QEMU.

Each runtime comparison below used one sample per language and
compared the segment file (L3), parameter track points (L5),
frames (L6), events and WAV output with `36d248a`. The
32-bit x86 build omitted the 60 stage reference files. Its generated
bundle and the cue and coefficient tables matched the native build.

| Target | Library bytes | Check |
|---|---:|---|
| x86-64 Linux | 9,589,880 | Native, 15 matches |
| x86-64 Linux with `-Dprocedural` | 9,587,464 | Native, 15 matches |
| x86 Linux musl | 9,500,372 | QEMU, 15 matches |
| ARM64 Linux musl | 9,551,280 | QEMU, 15 matches |
| Windows x64 with ECI | 9,652,224 | Cross-compiled `clarus.dll` |

The separate Windows `eci.dll` occupied 9,659,904 bytes. Neither
Windows DLL was exercised on Windows in this run. Only x86-64 kernel
build headers were available. The 32-bit tests cover user space.
The x86 filter, cue and branch decoder objects had no unresolved
64-bit division or remainder helpers.

## Reading a layout

Each file starts with the [data header](FORMATS.md) and `#: kind layout`
followed by `timing`, `pitch` or `targets`. Feature declarations
(`vocab`, `special`, `uses` and `set`) and named time shapes (`shape`)
use the model syntax. A `pool` declares a record type. The rule programs
supply its values. There are no `rec` rows in a layout.

```text
map NAME FEATURE_SET int|ms [track]
map NAME FEATURE_SET record POOL [track]
```

The lines after `map` number entries consecutively from zero. Each row
starts with one number or an inclusive range followed by zero or more
tests. Write `feature@set` for membership, `feature=value` for equality
and `feature<limit` for a strict upper bound. End the map with `end`.

To read a map by hand, start with an empty list of conditions. Append
the tests on the next row. For each number on that row, check whether
all the current conditions hold. The first match wins. If the conditions
fail, drop the last condition and try the next number. The last entry
has no conditions and covers the remaining inputs.

For example, given a sound set `s0`, this illustrative map has three entries.

```text
map example local ms
  0 snd@s0 v_head<65
  1..2
end
```

| Entry | Context |
|---|---|
| 0 | Sound in `s0` and `v_head` below 65 |
| 1 | Sound in `s0` and `v_head` at least 65 |
| 2 | Sound outside `s0` |

The compiler checks consecutive numbering, valid feature and set names,
a maximum nesting depth of 128 and a single final fallback. Every map
requires a corresponding rule program. Even a constant has an entry 0.
The compiler resolves record references before emitting the final program.
In pools used entirely by selectors, frequently returned records get
shorter operands. Fixed-width band references do not affect that ranking.

An accent map binds its output to a group of fields, as in this excerpt
from the [Italian pitch layout](../lang/itit/data/pitch.layout).

```text
pool law plain
  fields rh 8
end

map law-h pitch record law
  0 rh
end
```

The group declares the field count. [Accent rules](ACCENTS.md) give the
ordered rows and values. A `probe NAME FEATURE=VALUE ... [@N]` stores a
self-test input and an optional expected entry. The compiler computes
the expected result from the rules. Five timing layouts also retain the
existing `form speed 2` integer scaling formula and its numerical `check`.
Those formulas were already independent of tree predictions.

## Provenance and reproducibility

[The exporter](../tools/dev/layout.py) reads the Clarus references at
`3e41be0` in this repository. It preserves vocabulary, shape identifiers,
input tests, entry order, accent field signatures and check inputs.
It discards the tree answers and record values. Numbering includes
unreachable entries so later IDs stay stable. These measured boundaries
still encode much of the original decision structure. They do not
establish an independent linguistic explanation for every exception.

Run `python3 tools/dev/layout.py` with Python 3.10 or later to compare all
45 files with a fresh export. Add `--check-entries` to verify that the
viewer can reproduce a reference input for every reachable diagnostic
entry and agrees on which entries are impossible. Narrow the comparison
with `--language kokr --stage timing`. Use `--write` only to regenerate a
layout from its reference. If that reference changes, review the
provenance header and rerun the comparisons before committing the change.
Normal speech edits do not require regeneration.
