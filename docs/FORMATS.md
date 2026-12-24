# Formats

This document specifies Clarus's per-language text data files, their provenance headers, the binary `.pack` container, the model container, and the `clarus-datac` host compiler (`src/pack/`, `tools/datac/`). See [docs/DESIGN.md](DESIGN.md) section 8 for the architectural overview.

## 1. Data files and pack sections

Language source data lives in text files under `lang/<tag>/data/`. At build time, `clarus-datac` validates the selected sources and compiles each language into a binary *pack*. The library embeds the packs in a shared pool and opens data in memory. The default build takes the speech programs from `.rules` files. Use `zig build check-rules` to compare the compiled programs with their reference results.

| File | Kind | Section in pack |
|---|---|---|
| `language.tsv` | `language` | `language` |
| `charset.tsv`, `charset-tidy.tsv` | `charset` | `charset` |
| `phones.tsv` | `inventory` | `phonemes`, `sounds` |
| `phones-features.tsv` | `features` | merged into `phonemes`, `sounds` |
| `mouth.tsv` | `mouth` | merged into `sounds` |
| `presets.tsv` | `presets` | `presets` |
| `setup.tsv` (optional / fixtures) | `setup` | `setup` |
| `codes-core.tsv`, `codes.tsv` | `codes` | `codes` |
| `text-*.tsv`, `ssml-ipa.tsv` | `table` | `table/<name>` |
| [`lang/en/verbs.rules`](VERBS.md) | `verbs` | `table/verbs` in both English dialects |
| [`realise.rules`](RULES.md) | `segments` | `rules/seg` |
| [`timing.rules`](RULES.md#duration-settings) | `duration` | Fixed outputs, guarded reductions, [pause lengths](PAUSES.md), [transition decisions](RULES.md#transition-decisions) and [releases](RULES.md#consonant-releases) in `model/timing` |
| [`transition.rules`, `consonant.rules`, `nucleus.rules`](RHYTHM.md) | `rhythm` | Contextual sound lengths in `model/timing` |
| [`pitch.rules`](RULES.md#pitch-settings) | `pitch` | Fixed settings and conditional target ownership in `model/pitch` |
| [`counts.rules`](COUNTS.md) | `counts` | Number of pitch targets per syllable in `model/pitch` |
| [`heights*.rules`](HEIGHTS.md) | `heights` | Pitch window percentages or tonal pairs in `model/pitch` |
| [`placement*.rules`](PLACEMENT.md) | `placement` | Pitch target times in `model/pitch` |
| [`accents.rules`](ACCENTS.md) | `accents` | Ordered pitch target programs in `model/pitch` |
| [`targets.rules`](ADJUSTMENTS.md) | `adjustments` | Shared spans and voice adjustments in `model/targets` |
| [`bands.rules`, `formant-4.rules`, `formant-5.rules`](BANDS.md) | `bands` | Bandwidths, nasal frequencies and upper formants in `model/targets` |
| [`groups.rules`](GROUPS.md) | `groups` | Sound sets in timing and acoustic programs |
| [`*.layout`](LAYOUTS.md) | `layout` | Declarations and entry numbering in `model/timing`, `model/pitch` and `model/targets` |
| [`lang/voice.rules` and local `voice.rules`](VOICE.md) | `voice` | `model/voice` |
| `*.dict` | `dict` | `dict/main`, `dict/root`, `dict/abbv`, `dict/ext` |
| `lexicon*.tsv` | `lexicon` | `lexicon` |
| `lts*.tsv` | `lts` | `lts` |
| (all inputs) | — | `manifest` |

The [regression files](../tests/expected/README.md) live separately in `tests/expected/<tag>/`. The four `.expected` files have kind `expected` with the stage name. The `voice.clm` file has kind `model` and contains arithmetic and tables. None of these files is an input to an installed pack.

A file's kind is determined by its `#: kind` header rather than its filename; the filenames above are the standard conventions in `lang/<tag>/data/`. Two names carry special meaning: `codes-core.tsv` holds reserved shared code rows (section 4.8), and `table` or `model` files derive their section `<name>` from the filename unless `#: kind <kind> <name>` overrides it (sections 4.9, 5).

## 2. Data file headers (`#: clarus-data 1`)

Every data file compiled by `clarus-datac` begins with a `#:` provenance header (`tools/datac/dc_header.c`):

```text
#: clarus-data 1
#: kind model
#: lang enus
#: origin measured
#: source measured formant targets
#: corpus natural text corpus (fit split)
#: output F2 class=tree observations=412233 contexts=20871 entries=1904 unseen_n=58210 unseen_exact=1.000000
```

**Syntax.** The header is the contiguous run of lines starting with `#:` at the top of the file. Line 1 must be `#: clarus-data 1`. Subsequent lines have the form `#: KEY rest` with no tab characters (keeping headers distinct from tab-delimited dictionary entries). Any `#:` line appearing after the header ends is an error. After the header, lines starting with `#` are comments in every non-dictionary format (and in `.dict` files when they contain no tab).

| Key | Cardinality | Value |
|---|---|---|
| `kind` | exactly 1 | Data kind, optionally followed by section name for `table` or `model` (`#: kind table ipa`) |
| `lang` | exactly 1 | Language tag (`2`–`7` lowercase ASCII letters), or `-` for language-neutral fixtures |
| `origin` | exactly 1 | One of the seven origins below |
| `source` | exactly 1 | Source description conforming to the origin rules below |
| `corpus` | any; `>= 1` for `measured` | Non-empty corpus description for `measured` files |
| `tool` | optional | Tool metadata line (accepted for compatibility) |
| `result` | optional | Fit summary metadata line (accepted for compatibility) |
| `output` | one per output in `measured` models | Model size and generalisation bounds (below) |
| `rule` | required in non-test `dict`/`lexicon` with `authored`/`literature` origin | Rule by which entries were extracted from the source |
| `note` | any | Free-form notes; any referenced `notices/<name>.txt` in non-`measured` files is recorded in the manifest |

Unknown `#:` keys are rejected.

**Kinds and allowed origins.** `clarus-datac` checks the data kinds listed in section 1 (test-only header kinds `cases`, `vector`, `session`, `text`, `selfhash`, `baseline`, `mask` are rejected if passed to `clarus-datac`). Each data kind permits only specific origins:

| Kind | Permitted origins |
|---|---|
| `language` | `authored`, `spec` |
| `charset` | `authored`, `spec` |
| `inventory` | `spec`, `authored` |
| `features` | `authored`, `literature` |
| `mouth` | `readback` |
| `presets` | `spec` |
| `setup` | `readback` |
| `codes` | `readback` |
| `model`, `layout`, `groups`, `voice` | `measured` |
| `duration` | `measured` |
| `rhythm` | `measured` |
| `pitch` | `measured` |
| `counts`, `heights`, `placement` | `measured` |
| `accents` | `measured` |
| `adjustments`, `bands`, `excitation`, `glottal`, `frication`, `tilt` | `measured` |
| `segments` | `authored`, `measured` |
| `dict`, `lexicon` | `open-data`, `authored`, `literature` |
| `lts`, `verbs` | `authored`, `open-data` |
| `table` | `authored`, `literature`, `open-data`, `spec` |

Sound-defining kinds (`model`, `layout`, `voice`, `groups`, `duration`, `rhythm`, `pitch`, `counts`, `heights`, `placement`, `accents`, `adjustments`, `bands`, `excitation`, `glottal`, `frication`, `tilt`, `mouth`, `presets`, `setup`, `codes`) require a documented source in real languages. Only test locations allow `authored` for all kinds.

**File location rules.** Whether a file is test-only is determined from its filesystem path rather than its header:

- `.../lang/<tag>/data/<file>`: `#: lang` must equal `<tag>`.
- `.../tests/vectors/<module>/packs/<name>/<file>`: a test fixture pack (`#: lang` must be `-` or a test-only language tag).
- Anywhere else: treated as non-test data with `#: lang` taken as written.

All inputs to one `clarus-datac` pack compilation must share the same language (with `-` compatible with any language).

**Source validation by origin:**

| Origin | `source` requirements | Additional constraints |
|---|---|---|
| `literature` | `cite KEY ...` | `notices/cite/KEY.txt` must exist with `Citation:` and `Status:` (`public-domain`, `in-copyright`, or `open-licence` with valid `Notice:`). `in-copyright` is rejected for `dict` and `lexicon`. |
| `spec` | `spec NN ...` (two digits) or `readme TOOL ...` | |
| `authored` | Non-empty description; if starting with `cite`, must be `cite KEY ...` | Registered `KEY` checked as above (`in-copyright` rejected for `dict`/`lexicon`) |
| `open-data` | Begins with dataset name (`[A-Za-z0-9._-]+`) | `notices/NAME.txt` must exist and declare a `Licence:` listed in `notices/LICENCES` |
| `measured` | Non-empty description | Requires at least one non-empty `#: corpus` line and `#: output` line per output |
| `readback` | Non-empty description | File size must not exceed `65,536` bytes (`READBACK_MAX`) |
| `own-output` | Non-empty description | Not permitted as a compiled data-pack origin |

Semicolon-separated secondary sources on `#: source` and `notices/<name>.txt` mentions in `#: note` lines (outside `measured` files) are also validated and added to the pack manifest. `notices/` is resolved relative to the current working directory or `--root DIR`.

**`#: output` lines.** Every output (`tree`, `table`, `form`) in a `measured` model requires a line:

```text
#: output NAME class=K observations=N contexts=N entries=N unseen_n=N unseen_exact=X [ground=supportN] [extra=...]
```

- `class` must be `constant`, `tree`, `form`, or `table`.
- `observations`, `contexts`, and `entries` must be positive integers with `contexts <= observations`.
- `unseen_exact` must be in `[0, 1]`, and `unseen_n` must be at least `1000` for every class.
- For `table` outputs, and for `tree` outputs (other than single-leaf trees or two-leaf trees over 3+ contexts), `entries <= contexts / 4` (integer division) unless `ground=supportN` with `N >= 25` (`SUPPORT_LEAST` in `tools/datac/kind_model.c`) is present.
- `clarus-datac` verifies that the model body matches every declared output's name, class, and exact entry count.

*Tested by* `tests/vectors/pack/t_header.zig` and `tests/vectors/pack/t_model.zig`.

## 3. The binary `.pack` container

Declared in `src/pack/pack.h`. A pack is a single contiguous, little-endian, pointer-free byte block, 8-byte aligned and padded to an 8-byte multiple:

```text
offset 0    header      32 bytes
offset 32   directory   40 bytes per section
after dir   sections    8-byte aligned in directory order; padding bytes are zero
```

**Header (`clarus_pk_header`):** `magic` `"CLPK"`, `format` `1` (`CLARUS_PACK_FORMAT`), `total_size` in bytes, `nsection`, `content_hash` (32-bit FNV-1a with offset basis `2166136261` and prime `16777619` over all bytes following the header), and three zero reserved `uint32_t` words.

**Directory entries (`clarus_pk_dirent`):** `name` (24-byte NUL-padded string, 1–23 chars), `offset`, `size`, `count` (element count for array sections, else `0`), and `schema` (feature-binding hash for `model/*` sections; `CLARUS_PK_LAYOUT = 1` for structured core sections). Entries are sorted strictly ascending bytewise with unique names.

**Opening and verifying.** `clarus_pack_open` validates the header and directory table in $O(\text{nsection})$ time so opening a pack is constant-cost with respect to data size. `clarus_pack_verify` additionally verifies `content_hash` and ensures all inter-section padding bytes are zero.

**Empty pack.** A 32-byte header with `nsection = 0` and the FNV-1a basis hash (what `build.zig` embeds for a language with no data files yet).

**Embedded C array.** `clarus-datac --embed SYMBOL -o FILE.c` generates:

```c
extern const unsigned char SYMBOL[];
extern const size_t SYMBOL_size;
_Alignas(8) const unsigned char SYMBOL[N] = { ... };
const size_t SYMBOL_size = N;
```

**Section layouts** (`src/pack/schema.h`):

| Section | Layout |
|---|---|
| `language` | Single `clarus_pk_lang` (32 bytes) |
| `charset` | 256 `clarus_pk_char` structs (12 bytes each), indexed by byte |
| `phonemes` | `count` `clarus_pk_phoneme` structs (16 bytes each), indexed by phoneme ID |
| `sounds` | `count` `clarus_pk_sound` structs (24 bytes each), indexed by sound ID (`0` is pause) |
| `presets` | Single `clarus_pk_presets` (288 bytes) |
| `setup` | `count` `clarus_pk_setup` structs (308 bytes each) |
| `codes` | `count` `clarus_pk_code` structs (32 bytes each), sorted by `(column, name)` |
| `table/<name>` | `clarus_pk_table` header, `nrow * ncol` `(offset, length)` cells, and NUL-terminated string pool; rows sorted bytewise by key (`count == nrow`) |
| `rules/seg` | [Shared onset rules](RULES.md#bytecode-and-limits) or [per-phone contexts](SEGMENTS.md#packed-program) |
| `model/<name>` | Compiled rule and model data (section 5.9) |
| `manifest` | Text manifest (below) |

**Manifest section** format:

```text
clarus-manifest 1
lang TAG
file NAME sha256:HEX N
#: clarus-data 1
...
notice NAME
```

`file` entries preserve input file order with their SHA-256 digests and verbatim `#:` headers. `notice` lines list every referenced `notices/<name>.txt` (from `open-data` sources, `open-licence` citations, and non-`measured` notes) in sorted unique order.

*Tested by* `tests/unit/t_pack_open.c`, `t_pack_table.c`, `t_pack_tablegen.c`, `t_pack_fixture.c`, and `tests/vectors/pack/t_roundtrip.zig`.

### 3.1 Embedded language families

`clarus-datac --bundle` groups packs by language family, shares identical sections within the
family and writes a comment with the byte counts above each generated C array. The following
encoding is private to the compiled library. The source data, standalone `.pack` files, model
formats and public API are unchanged.

An embedded `CLPK` header names its family in the first reserved
word. Format `0x504C4332` places the directory after that header.
Format `0x504C4333` stores only the 32-byte header. The two remaining
words identify the last chunk of the bundle and the byte offset of
this directory within it. That chunk is a separate compressed stream of
unaltered 40-byte directory entries. The reader checks the entry
boundary, remaining length and directory hash before requesting the
family. It releases the shared directory with the cached families.
The family byte counts exclude both forms of directory. The library
size includes them.

When Polish is included, the compiler adds an internal `enus_acoustic`
directory for its first voice. It points into the US English family
at the sound inventory, voice settings and acoustic programs. Polish
supplies its own words and segments. The English lexicon and spelling
weights can stay compressed until an English reader requests them.
This directory adds no selectable language.

Families with a segment VM program place source manifests last in the
shared pool. This keeps changes to rule file hashes out of the compression
history for the programs. The manifest still records every source in order.

Each compressed family contains a compressed prefix followed by `tree_size` bytes of coded
instructions, masks and optional spelling weights. Both count towards `comp_size`.
The prefix expands to `filt_size` bytes of `CF01` or `CF02`.
A zero `filt_size` means that the prefix directly yields the original pool. A zero `comp_size`
means that the pool is stored verbatim.

The low nibble of `lzma_prop` gives the literal context width `lc`.
Bits 4 and 5 give the position width `pb`. With both high flags
clear, the prefix is a raw LZMA1 stream.

Bit 6 stores runs of bytes outside the compressed stream. The prefix
starts with two u32le fields giving the total number of literal bytes
and the offset of the compressed stream from the start of the prefix.
Between this header and the stream, each run has a u32le offset in
the reconstructed output, a positive u32le length and that many
literal bytes. Runs are ordered and disjoint. They must fit the
output and sum to the declared total, leaving a nonempty stream.
The loader expands the stream at the end of the destination buffer.
It moves each intervening span left and copies in the next run.
This needs no second buffer.

The compiler tries this layout on long stretches of nearly uniform
bytes such as entropy-coded dictionary columns. It keeps the result
only when the complete prefix shrinks and the decoded bytes match.

Bit 7 selects binary rANS with 16-bit refills for the compressed
stream. The compiler prices a single sequence of LZMA1 literals,
matches and repeats, then tries both entropy coders on that sequence.
For filtered data it can replay the sequence with fewer literal
contexts and separate counts for even and odd positions. The stored
`lc` and `pb` describe the winning stream. The compiler sets bit 7
only if that word stream is smaller than the raw stream. This choice is
independent of bit 6 and also applies to the shared directory.

The word stream starts with a u32le state `x >= 65536` followed by
zero or more u16le words. Each LZMA1 context starts with a zero
frequency `p = 4096` out of 8192. For each bit, let `q = x >> 13`
and `s = x & 8191`.

* If `s < p`, read a zero, set `x = q*p + s` and add
  `(8192 - p) >> 5` to `p`.
* Otherwise read a one, set `x = x - q*p - p` and subtract
  `p >> 5` from `p`.
* A direct distance bit skips the frequency calculation. Read
  `x & 1` and shift `x` right by one.

After any of these steps, if `x < 65536`, read one word and set
`x = (x << 16) | word`. At the exact output length the state must
be 65536 and all words must have been consumed. The empty stream
has no bytes.

On first use the runtime reserves the whole eight-byte-aligned pool
and expands the shared LZ stream. A locale such as `en-US` needs
only the sections referenced by its own directory. For an
independent section used solely by another locale, the loader can
keep a copy of the small filtered prefix and a pointer into the
embedded instruction stream. It can also keep a short lexicon in its
filtered form. When the primary version 3 dictionary is open, a
deferred rewrite script reads its pronunciations directly from the
immutable pool. The reader skips spelling records and resets the
phone prefix at each block head. Otherwise the script keeps a private
copy of the base pronunciation stream from the temporary LZ buffer.
For a base encoded by spelling, that copy includes the spelling column.
If the saved data and bookkeeping would take as much space as the
section or allocation fails, the loader expands the section at once.

Opening another locale in the same family finishes any sections its
directory touches. This includes partial overlaps. The cache lock
protects deferred work and the loader never changes bytes already
published to an engine. A complete family can bypass the lock.
Shutdown frees any remaining copies along with the pool. Host verification
always expands and compares the entire family.

The [host compressor](../tools/datac/dc_lzma.c) can reuse a matching
sequence interrupted by one different byte. For example, after storing
`abcXdef` it can encode `abcYdef` as a three-byte match, a literal `Y`
and a three-byte repeat at the same distance. The encoder considers
the combined price when the cheapest prefix alone would discard that
distance. It bounds the combined length by the existing 273-byte match
limit. The decoder reads ordinary LZMA1 symbols. This optimization
changes neither the pool contents nor the decoder's memory requirements.

If the distance is already the most recent one, the encoder can also
start at `Y` and price just the literal and the repeat of `def` together.
It tries this when the literal alone would lose to another path. A zero
first length marks this pair in the encoder's temporary path. Both
symbols written to the stream have positive lengths.

The parser keeps one path at each byte position. Introducing a new
distance pushes out the oldest of four saved distances. The parser
charges half a bit for that possible future loss. This estimate was
chosen on the 11 local Clarus language families. It only influences
path selection. Both coders still use the actual probabilities.

**CF02.** Two adjacent compact dictionaries can share their spelling
columns. The compiler compares complete LZ streams with and without
sharing. It requires exact recovery of both dictionary payloads and
checks the decoded family against the full pool.

Section codec `LEX_PAIR` (12) groups the two dictionaries in one CF02
record. Its raw length includes the eight-byte alignment padding of
each dictionary. Its encoded length covers the entire record including
the trailer. The inner directory has exactly two entries, `LEX_LETTERS`
or `LEX_SHORT` followed by `LEX_SHORT_RULES`. There is no nesting of pairs.
Earlier bundles can wrap the entire family in CF02 instead.

The reader can hold this record until either dictionary is requested.
Offsets in its trailer are relative to the start of the record. The
reader restores both spelling columns in place, then only expands
the requested dictionaries. It can borrow scratch space from a
requested dictionary inside this range. Sections published by a
previous open stay unchanged.

The temporary buffer begins with CF01 data with the magic replaced
by `CF02`. The first spelling column is zero-filled. The second holds
the rANS stream of the first column with zero padding to its original
length. An edit list and six u32le fields follow the original pool.
In order, the fields give the CF01 length, first column offset and
length, second column offset and length, and rANS byte count. Both
offsets are from byte zero. The columns must be disjoint and in order.

The [word decoder](../src/pack/tree.c) reads a five-bit drop count
bounded by the previous word length, one or more suffix letters and
the number of extra readings (zero to three). An apostrophe sorts before a through z. A
changed letter sorts strictly above the first discarded one. There is
one continuation bit after each letter. The maximum length is 31.
The decoder restores the compact headers and ASCII suffixes in the first
slot. Only the stored symbols determine the spellings.

**Dictionary column headers.** The spelling, letter and tag streams
share the same rANS header. Two leading zero bytes introduce the
fixed encoding with word refills. Read a full big-endian u32 state
at offset two, then big-endian u16 words. The initial state must be
at least 65,536. Refill once whenever the state falls below 65,536.
The stream ends with all bytes consumed and the state back at 65,536.

Earlier streams start directly with a big-endian u32. Bit 31 selects
the fixed encoding when set and the original encoding when clear.
Remove that bit and check that the state is at least `2^23`. This lower
bound rules out two leading zero bytes. Refill one byte at a time
below `2^23` and require `2^23` as the final state.

**Spelling frequencies.** In the original encoding,
suffix letters use increasing alphabetic order and the variant count
uses two bits. The four counts per split cover the field and three
local contexts, with a limit of 14 observations.

In the fixed encoding, the first letter counts back from z to the smallest
legal letter. Further letters use the zero-based ranks in
`qj'xvzwpfbmukhycdgtolirsane`. Both versions omit a bit if just one
half of the five-bit range contains legal letters. Variant counts use
`0`, `10`, `110`, `111` in order. The four counts now use a limit of
21 observations. The [spelling coefficients](../src/pack/column_weights.h)
combine them in the following order, then add a constant.

| Field | First context | Second | Third | Fourth |
|---|---|---|---|---|
| Drop | Last letter and preceding suffix length | Word length | Hash of last three letters in reverse | Penultimate letter and word length group |
| First letter | Length group and discarded letter | Length group and last letter | Last pair | Last and discarded letters |
| Further letter | Last letter and suffix position | Length group and last letter | Last pair | Hash of last three letters |
| Continuation | Hash of last four letters | Length group and last letter | Last pair | Last three letters |
| Extra readings | Whole field | Word length | Shared length | Last pair |

Length groups and the preceding suffix length saturate at seven,
and the suffix position at three. Missing letters contribute zero.

Each edit gives three ULEB128 lengths for common bytes to copy, bytes
to skip in the first column and literal bytes to append from the
edit list. The literals immediately follow those lengths. Apply edits
until the trailer, then copy the remaining common tail, which must
have the same length in both columns. Restore the CF01 magic and
original pool length before loading or deferring either dictionary.

**CF01.** The magic is followed by a little-endian 32-bit section count, one nine-byte entry
per section (one codec byte and two little-endian 32-bit lengths, original and encoded),
then the encoded sections in directory order. The lengths exclude alignment padding and the
separate rANS streams. The compiler tests each section with the runtime decoder and can fall
back to raw bytes. It also decodes the completed family and compares the entire pool including
padding before emitting the bundle.

**Sorted spelling lists.** In large, strictly increasing UTF-8 columns the compiler
can use `TCOL_BLOCKED_SORTED` (7). It retains whole Unicode scalars from the previous
spelling. The first changed scalar is stored as a positive difference. A word extending
its predecessor has no difference to store. Remaining letters are ranked by decreasing
frequency in the suffixes, breaking ties by scalar value.

The header holds two little-endian 32-bit byte lengths for spans and differences and a
16-bit alphabet size. Spans come first. The high nibble is the common prefix length
and the low nibble is the word length, both in scalars. A byte of 255 introduces two
separate length bytes in that order. Next come ULEB128 differences, the 16-bit
little-endian alphabet and ULEB128 ranks starting at zero. Each word has at most
42 basic multilingual plane scalars so its UTF-8 byte length fits a single ULEB128
byte. The compiled table retains its original bytes and block offsets.

**Ranked character differences.** In large sorted columns the next
character after a shared prefix can skip thousands of rarely used
characters. Mode `TCOL_BLOCKED_RANKED` (8) changes just the differences
in mode 7. Spans, suffix letters and the reconstructed UTF-8 table are
the same. The compiler counts the first changed character on rows
that share at least one scalar with the preceding word. It splits the
4,096 most frequent choices into bands of 512, 1,536 and 2,048, breaking
frequency ties by scalar value. Within each band sort by scalar value.

The differences start with a little-endian 32-bit length for the
following body. The body contains the three bands and one code per
non-initial change. Each band is a sequence of positive ULEB128
differences starting from zero. For a change after a prefix, let
`x` be the old scalar. Codes below 4,096 select the band containing
that index. Skip letters at or below `x` in the band, then advance
by the code minus the band's starting index. For a code of 4,096
or more, use `x + 1 + code - 4096`. Reject out-of-range indices or
scalars. The remaining bytes after the body store first-character
changes in row order as the positive difference minus one. Both
sequences of change codes use ULEB128. A row extending the previous
word has no change code.

The loader creates a temporary 32 KiB index including the three
bands. Each band has a starting position per block of 16 scalar
values. This bounds the search for the first eligible letter.

**Grouping by common prefix.** Mode `TCOL_BLOCKED_GROUPED` (13)
keeps the bands of mode 8 and changes the order of the codes for
noninitial characters. After the three alphabets come 16 little-endian
32-bit byte lengths followed by 16 runs of ULEB128 codes. The body
length includes the 16 lengths and all runs. The separate sequence
of initial changes and the spelling suffixes stay in row order.

Let d be the shared prefix length, starting at one for a change in
the second character. At the first change after this prefix, two
continuations are already known. Add one for each following row that
keeps exactly d letters, stopping before a row that keeps fewer. Use
group 0 for 2–3 continuations, 2 for 4–7, 4 for 8–15 and so on up to
14 for 256 or more. Add one when d is one. Codes in a group stay
in spelling order. The reader remembers where the prefix ends and
its group, so it only scans each span once per depth. All groups
must end exactly on their respective limits.

**Remembering spelling suffixes.** Mode `TCOL_BLOCKED_SUFFIX` (15)
keeps the groups of mode 13. After the suffix alphabet, four u32le
byte lengths precede four runs of ULEB128 suffix codes. At zero-based
letter position i, use run 0 for final letters and 1 for internal
letters. Add 2 if i exceeds 2. Consume all four runs exactly.

Decode the suffix letters in spelling order. The preceding character
is the previous BMP code point in this word, or zero at position zero.
Its value times 97 plus one for an internal letter, modulo 4,096,
selects a list of the 16 most recent ranks, initially empty. A code
below 16 selects a populated slot, most recent first. Otherwise
subtract 16 to obtain the original alphabet rank. Move a selected
rank to the front, or insert a literal at the front and discard any
seventeenth rank. Neither copied prefixes nor change codes touch
these lists. The loader releases the 128 KiB of history after this
column.

**Looking up compressed spellings.** The Japanese and Mandarin
dictionaries can keep sorted keys in `CLARUS_PK_COL_FRONT` (5). The
standalone packs still expose UTF-8 cells. The compiler tests that
one set of difference, alphabet and suffix streams reconstructs both
layouts by changing only the output header.

The column uses the BLOCKED offsets, measured in bytes. At the start
of each block store the character count in one byte and all characters
as big-endian 16-bit integers. Within a block use the span byte from
the sorted format, with the same escape, followed by just the characters
after the shared prefix. Complete characters in the basic multilingual
plane sort in the same order as their UTF-8 spellings.

Binary search compares the first key of each block. Within the selected
block track the number of characters matching the query. A longer
retained prefix leaves the mismatch unchanged. A shorter one means the
query has been passed. Only equal lengths require comparing the suffix.
A separate prefix result tells the Japanese lattice when to stop
extending a word. The private key column is available by lookup only,
since most spellings no longer have contiguous bytes. Value columns
still return pointers into the immutable table.

**Dictionary indices by spelling length.** When the first column
uses mode 7 or 8, subsequent dictionary columns can use
`TCOL_DICT_LENGTH` (9). It stores lengths and strings as in
`TCOL_DICT_COMPACT` (4). Group the eight- or sixteen-bit indices
by spelling length in scalars, preserving row order within each
group. Emit the groups for lengths 1, 2, 3, 4 and 5 or more, in
that order. For sixteen-bit indices write the complete low byte
plane first, followed by the high byte plane. The spelling spans
supply the group sizes. No extra directory is needed.

**Paired word scores and tags.** In an embedded three-column
dictionary, `CLARUS_PK_COL_PAIRED` (7) lets the two value columns
share a 16-bit index per word. The low nine bits select a score,
the high seven a part of speech. Both descriptors point to the same
index and use shifts of zero and nine respectively. Each column has
its own string pool ordered by decreasing frequency, with ties
broken by the original index. Lookup returns the original text.

Both columns use `TCOL_PAIRED` (12). The score dictionary lengths
and strings come first, followed by two byte streams of one byte per
row, then the tag dictionary lengths and strings. The second stream
holds the high bytes in the same five spelling length groups as mode
9. The first stream holds the low bytes in that order, further grouped
by tag, preserving order within each tag. Tags 0 through 15 have one
group each. The rest share group 16. The decoder counts the high
bytes by tag and length and uses these counts to restore both indices
in spelling order. The compiler compares every value cell and the
complete decoded table before accepting a smaller encoding.

With `FRONT` spellings, both value columns may instead use `TCOL_TAGS`
(14). The low byte stream is identical. Replace the high byte stream
with a little-endian 32-bit byte length and a binary rANS stream in
spelling order. For each high byte, move its low bit (the ninth
score bit) to the top to obtain a value `x` in 0..255. The dictionary
column header selects the tag encoding.

In the original encoding, use Elias gamma coding for `x + 1`. The three
contexts are the whole dictionary, the preceding value and shared
spelling prefix length within the block, and the final character.
The last two include the word length capped at five. The decoder
adjusts three integer weights after each bit.

In the fixed encoding, use `1` for zero, `01` for one and `00` followed
by the gamma code for `x − 1` for all larger values. The maximum
code length remains 17 bits. The [fixed coefficients](../src/pack/column_weights.h)
use the length group (one to five characters, including longer words
in the last group) and the zero-based bit position capped at seven.
The four contexts are the whole dictionary, the previous value with
the length group, the final character and the penultimate character.
Use zero for a missing previous value or penultimate character.

The [tag decoder](../src/pack/tree.c) starts each dictionary with
empty counts. Both encodings track the tag code prefix in each
context and halve counts after 14 observations. The decoder requires
exact consumption of the stream and the original rANS state at the end.
It fills the high byte of each word index before restoring the low
bytes. These counts and weights are temporary.

**Hexadecimal character keys.** The embedded Han character, Big5
and GB 2312 tables can use `CLARUS_PK_COL_HEX` (6) for the first
column. The standalone keys must be increasing uppercase hexadecimal
strings of four or five digits. The column parameter gives this width.
The unique count gives the number of groups of 32 consecutive
numbers, starting with group zero. A little-endian 32-bit mask in
each group marks present keys, lowest bit first. The index stores
the number of present keys in all earlier groups in 16 bits.

`TCOL_HEX_KEYS` (10) stores only the masks. The loader reconstructs
the index and checks the total against the row count. The row of a
present key is its group's index plus the count of earlier set bits
in its mask. For a shorter prefix, compare the counts before and
after its numeric range. The compiler checks every full key with the
runtime reader. As with FRONT, lookup replaces direct key cell access.

**Alternate readings.** `TCOL_ALTERNATES` (11) represents a BLOCKED
column of lists directly after a compact dictionary with 16-bit
indices. Each row has a zero-terminated string. An empty string stands
for a single dash in the text table. Otherwise the reader prepends the
preceding column's cell for this row and a comma. The compiler checks
this prefix and the 127-byte limit on each complete list before
selecting the encoding. The decoded cells retain the original ordering
and punctuation.

**Grouped dictionary entries.** In a table cell that lists analyses
separated by `;`, each analysis can have several fields separated by
`|`. The Japanese dictionary often repeats the same three accent
fields together. When the last two or more fields are literal strings,
the encoder can keep their separators and encode them as a single
ending. A literal ending still works if the dictionary does not fit.

`FMODE_UTF8_PAGE` (6) fits fields of up to 126 characters drawn from
one aligned block of 128 three-byte UTF-8 characters. The little-endian
16-bit block number gives the common upper bits of each scalar. A byte
in 128–254 retains its low seven bits' worth of characters from the
previous nonempty field. Each following byte below 128 appends one
character with those low seven bits. A byte of 255 emits an empty
field without replacing the previous nonempty value. Other alphabets
and longer fields can still use the ordinary string encodings.

The final field mode `FMODE_GROUPED_TAIL` requires a first field in
`FMODE_S16_LE` with class numbers from 0 to 2047. The encoder groups
the indices for the ending and all `FMODE_S16_SPLIT` values by ascending
class. Within a class, the order is the original entry order. The
reader counts classes and keeps one running position per class in
8 KiB of temporary storage. The row counts, class numbers and
front-coded pronunciations stay in their original order.

Bit 7 of the field count marks a grouped dictionary with packed
class numbers. The analysis counts are omitted. In their place, the
low bit of each class code is 1 if another analysis follows for the
same word. The upper eleven bits give the original class. The first
field has a 32-bit byte length, then 240 little-endian 16-bit codes
and one reference per analysis. A byte below 240 indexes that list.
Otherwise its low nibble followed by the next byte gives a literal
12-bit code. The loader checks the number of rows, the end of the
last row and the 255-analysis limit while counting classes.

`FMODE_COST_DELTA` (7) is available with packed class numbers. The
32-bit payload length includes 2,048 little-endian 16-bit class
baselines followed by one unsigned LEB128 value per analysis in
spelling order. The compiler uses the most frequent cost for each
class, breaking ties by first occurrence. Unused baselines are zero.
Subtract the class baseline from each cost. For the first analysis
of a spelling, predict this residual from the first analysis of the
previous spelling, initially zero. For each additional analysis use
the preceding residual. Zigzag the signed 16-bit difference between
the residual and its prediction. All additions and subtractions
wrap at 16 bits. The decoder rejects values above 65,535.

`FMODE_COST_PAIRS` (9) uses the same framing and signed differences
with 16,384 baselines. Take the previous cost and class from the first
analysis of the previous spelling or, within a spelling, from the
preceding analysis. The initial cost is zero. Let `p` be the previous
class plus one, initially zero, and `c` the current class. Compute
`v = (2048 * p + c) * 2 + first`, where `first` is one at the start of
a spelling. The high 14 bits of the low 32 bits of `v * 2654435761`
select a baseline. Each baseline is the most frequent cost change
in its slot, or zero for fewer than 16 observations. Add the baseline
and decoded difference to the previous cost, wrapping at 16 bits.
Sharing a slot affects only the size of the encoded differences.
The compiler checks both filtered and compressed lengths before
selecting this mode.

`FMODE_COST_SCRIPT` (12) can replace pair mode in a compact dictionary
with kana endings or fragments. The 16,384 pair baselines are followed
by four groups of 2,048 little-endian 16-bit class costs. Select the
group by the initial spelling character. Group 1 covers U+3041…3096,
group 2 covers U+30A0…30FF, group 3 covers U+3400…9FFF and group 0
covers the rest. The value in each slot is the most frequent cost,
or zero for fewer than 16 observations. A pair baseline of `0x8000`
selects the class cost in this group as the absolute prediction.
Other baselines are added to the previous cost as in mode 9. In both
cases add the signed correction modulo 65,536. The resulting cost
becomes the reference for later analyses.

`FMODE_COST_GROUPS` (13) has the same baselines as mode 12.
Immediately after them come 64 little-endian 32-bit byte lengths,
then that many groups of direct corrections. A direct cost takes
its next correction from group `class % 64`. Changes from previous
costs take theirs from a single stream after the groups. Within each
stream the corrections retain spelling and analysis order. Every
stream must end exactly at its declared boundary. The compiler compares
the compressed sizes including the directory and checks the chosen
column against the original costs.

The ending field has a 32-bit payload length followed by a 16-bit count
of distinct endings, that count plus one 16-bit byte offsets, the
concatenated strings and a 16-bit index per entry. The offsets start
at zero, never decrease and end at the string byte count. Indices
use a low byte plane followed by a high byte plane. Zero selects the
most frequent ending. Ties use bytewise lexical order. The reader
checks the field position, class range, lengths, offsets and indices.
The compiler verifies that decoding reproduces the original table.

**Japanese analyses.** A standalone `table/dict` still holds the seven
text fields. The bundle can request `CLARUS_PK_COL_ANALYSES` (4) for
the final column of a two-column table. Its filter streams use packed
classes, a repeated right class, cost differences, kana on the U+3080
page and grouped accent endings. The bundler independently compiles
the text into the compact layout. It verifies both the standalone and
the compact result with the runtime decoder.

Use the BLOCKED row index and byte lengths. Each analysis starts with
three little-endian 16-bit words. Bits 0–10 of the first give both
context classes and bits 11–15 give the character count. The second
is the signed cost and the third indexes the accent ending. Follow
with that many bytes relative to U+3080, or none if the spelling
supplies the reading. The next analysis starts immediately. Row order
and analysis order are unchanged.

`pool_off` gives the byte length of the row stream as for BLOCKED.
Immediately after it come `nuniq + 1` little-endian 16-bit offsets,
then the shared accent strings. Each string still holds
`ATYPE|ACON|AMOD`, including any alternate types and empty fields.
A reading outside the page or longer than 31 characters, differing
context classes or an unrepresentable cost keeps the source layout.

**Kana endings.** With FRONT spellings and ANALYSES values the compiler
can replace the reading stream with `FMODE_KANA_ENDING` (8). It tries
this only when all readings use relative katakana bytes 32…127.
Convert U+3041…U+3096 to katakana by adding 96 when comparing the
written ending with the reading. The stem is what remains after the
copied ending is removed.

Read one header per analysis. A 255 means no reading and leaves the
previous nonempty reading intact. For 128…253 subtract 128, use the
upper bits as the length to keep from the previous reading and the
low three bits as the ending code. A 254 introduces two separate
bytes in that order. Ending code 0 copies nothing, 1 copies the full
trailing run of written kana and larger values copy the code minus
one characters. Every copied character must be katakana after
conversion.

After the retained prefix, append literal bytes 32…127 followed by
an optional byte 0…3. This selects a recent pair for the last written
character of the stem. Use the low twelve bits of its original scalar
to select a bucket. The bucket holds up to four pairs, most recent
first. After every nonempty reading with a written stem and at least
two pronounced stem characters, move the last two pronounced stem
characters to the front, dropping the oldest if necessary. Finally
append the copied ending. Reject missing pairs, invalid lengths and
readings outside 1…31 characters.

**Reading fragments.** The same spelling and reading columns also
allow `FMODE_KANA_PARTS` (10). The [compiler](../tools/datac/dc_kana.h)
normalizes hiragana as above and collects readings for words containing
one kanji and matching kana. It then finds a minimum-cost partition of
each reading across the written characters. Another pass takes the
frequencies from compounds into account. Each character keeps at most
15 choices. The decoder only needs these choices and the selected
indices. Partitions are for compression and do not claim to mark
linguistic boundaries.

The first two little-endian 16-bit integers give the number of characters
(up to 8,192) and the fragment pool size in bytes. Character keys are
in ascending order, given as positive differences from the previous
key, starting at zero. Values 1…127 fit one byte. A byte of 128
introduces a little-endian 16-bit difference. One byte per key then
gives its number of choices. The pool follows in key order. Mark the
first byte of each fragment with bit 7 and use 128 alone for the empty
fragment. All other symbols are katakana bytes 32…127.

Read a column of one header per analysis, then a column of extra data.
Header 0 gives an absent reading. Header 1 takes a byte length and
literal reading from the extra data. Header 2 takes a choice byte per
written character. For higher headers subtract 3 and use the high
nibble as a character position and the low nibble as its choice.
Other positions use choice zero. Choices index the frequency list
with the preceding selection moved to the front when the same
character occurs at the same position in the previous aligned entry.
Absent and literal readings leave those selections intact.

The compiler compares the original, ending and fragment encodings
with the family LZ settings and checks the chosen result against
the complete compact table.

With either kana encoding, a compact analysis column can also use
`FMODE_MORA_TAIL` (11) in place of `FMODE_GROUPED_TAIL`. The string pool
and split ID bytes are unchanged. Stably order each byte stream by
`16 * (class % 512) + min(15, length)`. Count the characters of the
reading, or the kana-normalized spelling if the reading is absent,
excluding ァィゥェォャュョヮ. This approximates the number of morae for
compression only. During expansion the decoder writes each group number
in the accent slot and counts the groups. A second pass replaces those
numbers with the exact IDs in group order. No counts are stored.

**Spelling weights.** Codec `WEIGHTS` (8) applies to version 3 `lts`
sections when the first ten matrices all use weights in −32…31. The
transition matrix, scales, biases, vocabulary and section header remain
literal in the LZ input. A section outside the supported range can
always use the raw codec.

The encoded prefix begins with the separate stream length and the
offset of the first weight, both little-endian 32-bit numbers. Next
come 63 little-endian 16-bit cumulative counts. Implicit endpoints
0 and 4,096 enclose 64 intervals in signed order. The counts never
decrease. Each observed value receives one slot, plus a share of
the remaining slots in proportion to its occurrence count. Round
the cumulative shares to the nearest integer, with ties rounded up.
The rest of the prefix is the original section with just those
matrices removed. Subtract this literal byte count from the original
section length to recover the number of weights.

The separate stream starts with a little-endian 32-bit rANS state
between `2^23` inclusive and `2^31` exclusive. For each weight, the
low 12 bits select a slot. Emit its interval number minus 32 as a
signed byte. Multiply the upper bits by the interval width, then add
the slot offset within the interval. While the new state is below
`2^23`, shift left eight bits and append the next byte. After the last
weight the decoder must have consumed the entire stream and returned
to state `2^23`. The loader can defer an unused locale's stream.

**Cost matrices.** The table filter recognises dictionaries of equal-width rows of three-character
CODE64 values, including the Japanese connection costs. The compiler samples up to
96 adjacent differences to choose a column with similar differences.
It then chooses rows using those column pairs and refines the column
choices using the selected row pairs. The score sums the bit lengths of
absolute residuals after wrapping to signed 16 bits. Each pass samples at
most `floor(96 * 4096² / n²)` differences per candidate on an axis of length
`n`. This covers every pair on the other axis in the shipped table.
For row `i` and column `j` with parents `p` and `q`, the prediction is

```text
M[p,j] + M[i,q] - M[p,q]
```

Terms involving a missing parent at either edge are zero. Each cell stores the exact difference
from the prediction modulo 65536. The compiler folds signed differences with zigzag encoding,
then assigns each row and column a class from 0 to 7 based on the mean bit length. Column
mode `TCOL_DICT_MATRIX` stores a 16-bit column count, 16-bit parent lists (rows then columns,
omitting the first of each), one class byte per row and column, then the low and high byte
planes of the differences. Within each plane, group cells by class pair in row-major order.
The mean bit lengths separating the eight classes are ¼, ½, 1, 1½, 2½,
4 and 7. Dictionary indices follow as in `TCOL_DICT_COMPACT`.

Text columns require backward references. Within each class pair
visit cells in ordinary row-major order, then expand the original
CODE64 text in place from the end. Numeric columns can reference later
rows or columns too. On each axis the compiler starts at index zero
and adds the cheapest remaining pair with exactly one endpoint
already covered. To derive the visit order, start with zero and
consider each index in ascending order. Follow references to a
previously visited index, appending the new indices in reverse.
Reject cycles and out-of-range references. Use these row and column
orders within each class pair. The decoder writes every cost at its
original position, restoring both differences in one pass.

For Japanese `table/conn` the bundler verifies that the keys are the
five-digit row numbers starting at zero, the values are canonical
CODE64 triples representing unsigned 16-bit integers and all rows have
the same length. In that case the embedded table uses column mode
`CLARUS_PK_COL_COSTS` (3). It has the same layout as DICT with a pool
of little-endian 16-bit values. Its byte offsets reflect the shorter
rows. The lattice indexes a row directly by right class and subtracts
32768 from the value at the left class. Standalone packs keep the
text, as do embedded tables that fail the checks.

**Ordered rules and legacy trees.** Section codec `TREE` (4) prefixes the usual `CLM2` payload with a little-endian
32-bit byte count for its separate instruction stream. It keeps the model header and seven counts,
moving the six node streams (shape, opcode, membership, threshold, equality and leaf) to the
family suffix in section order. Models with fewer than 256 tests keep their inline streams.
For formats 2–4 the decoder reconstructs jumps and any `YES` counts or
checkpoints as for `CLM2`. For [formats 5–15](#59-compiled-clm-layout) the six
columns describe guards and answers. For bit-packed rows, two more
little-endian 32-bit counts immediately follow the seven counts. They
give the lengths in bits of the guard and answer streams in `NODE`.
With bit 12 set, 104 bytes of code lengths follow the counts, two
four-bit lengths per byte, even symbol first. Zero means unused.
The decoder writes the final streams directly, buffering at most 1,024
local answer IDs. Byte-oriented rows interleave the columns. Both forms
rebuild the block index and share the entropy coder. It can use
the nested prefixes as prediction contexts during compression and expansion.

Formats 5–15 reserve the first 127 set IDs for frequently used masks. The
compiler orders the remaining masks by first use. In the filtered membership
column, 0 through 126 are literal, 127 introduces the next mask (starting
at ID 127) and higher values denote the ID plus one. Only the marker
advances the counter. This encoding also applies to the inline columns.
The expanded program always contains ordinary set IDs. In formats 6–15 a short
guard occupies one byte in the opcode column, with no extension byte or
argument. The dictionary stays in the section's `INT` table.

The compiler walks nodes in pre-order, predicting shape from the last eight shape bits,
opcodes from the parent test and arguments from the feature. A move-to-front list holds the
last 16 leaf records. On a miss the stream includes the literal record. The compiler encodes
these binary decisions in reverse with rANS (12-bit frequencies, four-byte big-endian initial
state, byte or word renormalisation). The decoder reads them forward, updating the same integer
counts after each bit. Each model starts with fresh counts. Both paths use the same traversal
in `src/pack/tree.c`. No external model or training corpus is needed.

### 3.2 Inspecting the reconstruction rules

Run `zig build rules` to write `zig-out/rules.txt` for the languages selected by the build.
For example, `zig build rules -Dlangs="enus engb"` shows which pronunciation edits the two
English lexicons share and which instruction encodings the compiler chose. The report comes from the
same verified pass that produces the bundle. The last line gives total stored family bytes
and the portion used by separate instruction streams. The preceding line gives the
separate spelling weight total when present. Small inline streams stay in the main payload. Rebuild after editing the inputs. The engine never reads the report.

**Pronunciation rewrites.** When two sibling lexicons are adjacent, the compiler aligns their
spellings and pairs variants in order. It finds a short substitution between the common prefix
and suffix of each pair. A pure insertion includes a neighbouring character to anchor it.
An ordinary rule replaces the first occurrence of its search string.
For example, the rule `replace first "R" with "x"` can derive
`.1a.0kx` from `.1a.0kR`. The compiler compares the complete target
pronunciation before choosing a rule. The report counts readings, so a
word with multiple pronunciations can contribute more than once.

For US to British English, the [non-rhotic defaults](../src/pack/lex_rewrite.h)
first change unstressed R to schwa, link r into a following vowel-initial
syllable, drop r after a or c and use a schwa glide after E, I, U, Y or i.
For example, `.1kart` yields `.1kat` and `.0dR.1e` yields `.0dx.1re`.
The compiler can then replace the first or last occurrence of a short
sequence. Each correction must lengthen the prefix matching the original
British reading. If three changes do not suffice it keeps a literal.
These rules affect storage only and never apply to unknown spellings.

Section codec `LEX_RULES` (5) keeps the target's `LEX_V2` spelling, variant-count and tag streams.
The pronunciation section starts with a byte counting the rules. Each rule has two byte
lengths, then the search and replacement bytes. Each side is at most eight bytes and the
search string must have at least one byte. Up to 64 rules used at least eight times each
are chosen by frequency. Instructions copy a base pronunciation (0), skip one (1), insert
a target literal (2), consume a base entry and emit a literal (3), or consume a base entry
and apply rule `opcode - 4`. Literals use the previous target as the prefix reference.
The base must be the immediately preceding `LEX_V2`, `LEX_SHORT` or
`LEX_LETTERS` section.

Bit 7 of the rule count enables the non-rhotic defaults and a
separate operation column. After the rules, a 32-bit little-endian
length gives the number of bytes of operations. The literal column
follows. In this layout opcode 0 takes the default reading. Codes
4–67 apply a rule from the left, and 68–127 apply one of the first
60 rules from the right. Bit 7 on a rule code continues editing the
same reading. The report counts each changed reading once and lists
each individual substitution separately. Neither the defaults nor
the edits can change the next source prefix.

**Short lexicons.** Section codecs `LEX_SHORT` (9) and `LEX_SHORT_RULES` (10)
keep the 32-byte `CLLX` header and three little-endian 32-bit lengths for
spellings, tags and pronunciations. Tags have length zero. Each spelling
starts with a byte whose high bit is set. Bits 6–5 give the number of
readings minus one. Bits 4–0 give the number of bytes to drop from the
previous spelling. Append ASCII bytes up to the next high bit or the end
of the spelling column. The first spelling drops zero bytes.

In `LEX_SHORT`, the high nibble of a pronunciation header counts symbols
to retain and the low nibble counts new symbols. A header of 255 introduces
two full count bytes in that order. Each new symbol gives a phone byte
in the range 64–127 as its low six bits plus 64. High bits 0, 1, 2 and 3
respectively indicate no marker, `.0`, `.1` or `.2` before the phone.
For example, the first symbol of `.1kat` includes the k and its stress.
`LEX_SHORT_RULES` uses the ordinary rewrite stream above. Rewrites see
the restored bytes. Dictionaries with tags, other alphabets or larger
fields can still use the original codecs.

**English spelling alignment.** Codec `LEX_LETTERS` (11) keeps the short
header and spelling column. The [compiler](../tools/datac/dc_align.h)
aligns each dictionary reading to its spelling. Each letter contributes
zero, one or two symbols in the short phone alphabet. For example, the
two sounds of x can travel together, and the final e of *hope* can be
silent. Each context gets a list of the fragments that actually occur,
most frequent first. The stream specifies the exact choice for every
letter that needs one. These choices do not affect unknown words.

A context combines the preceding position (start, repeated letter,
after a vowel including y, or other), the current letter, and the next
letter or end. The alphabet is apostrophe followed by a–z. End sorts
last. The context index is `(position * 27 + current) * 28 + next`.
The pronunciation column holds, in order,

1. A little-endian 32-bit count of letter choices to read.
2. One byte per context giving the length of its list, 3,024 bytes in all.
3. All lists in context order. Each fragment has a one-byte length and
   two symbol bytes, padded with zeroes.
4. One four-bit code per reading giving how many letters to drop from
   the shared spelling prefix. For another variant the shared part is
   the whole word. Retain the previous alignment up to that point.
5. The indicated number of four-bit list indices, one per remaining
   letter. Each four-bit column starts in the low nibble of a new byte.
6. Escape bytes in decoding order. A nibble of 15 takes its full value
   from here. A drop of 255 gives a literal reading, a byte count and
   that many packed phones. It consumes no list indices and leaves no
   reusable alignment.

An optional rANS stream replaces columns 4 and 5 together. Its size
occupies the unused tag length at offset 36. If nonzero, its bytes
follow the spelling column, before column 1. The pronunciation length
at offset 40 excludes this stream. List counts, choices and escapes
are unchanged. The compiler compares the two compressed sizes and
verifies the selected representation against the original dictionary.

The stream interleaves each drop with the ranks that follow it. Zero
bits count up to the desired value. Stop on a one or at 15, whichever
comes first. A list index also stops at the last available choice, so
a single-choice letter needs no bits. For shared prefixes of 1–14
letters, drop zero stays zero, dropping the whole prefix uses code one
and other positive drops use their value plus one. Literal readings
still use an escape.

The [integer coder](../src/pack/tree.c) counts drops by shared length
and by the letters around the spelling change. For ranks it uses the
spelling context, remaining length, previous phone, earlier rank in
the overlap and whether a primary stress mark has already occurred.
Counts start afresh at each dictionary. The decoder rejects a truncated
stream, unused bytes or an incorrect terminal state.

**Letter frequencies.** The dictionary column header selects the
frequency calculation. The original encoding uses adaptive
coefficients and a count limit of 14. The fixed encoding uses the
[letter coefficients](../src/pack/column_weights.h) and a count limit
of 21. Both use a quarter observation on each side and shorten a run
to six on its first exception. The two counts share one byte by
numbering pairs in order of total count, then zero count.

The fixed form has four groups of ranks and one group of drops.
For ranks, distinguish the first change in the shared prefix, the
rest of that prefix, the first new letter and the remaining suffix.
Use the unary bit position capped at five to select a row in that
group. The row scales the overall log odds, four local log odds and
a constant. Counts still change after each bit. For drops, the
first local count uses the two letters where the spellings diverge
and the length of the new suffix capped at seven. For ranks, combine
the choice list separately with remaining length and stress, the
previous packed phone, and the letter two places ahead. The fourth
key combines the old rank with stress and position group.

The writer retains the longest prefix with unchanged sounds. At the
first change, omit the old rank from the unary code if it still refers
to the same list. Keep the bit positions of all other ranks. When
omitting the last rank, its predecessor needs no stop bit. A rank of
15 can stand for several choices and is never omitted. Forget the
rank just before a changed suffix because its following letter can
change its list, even when its sound stays the same. After an escaped
drop forget all ranks because the reading may have been literal.

The decoder reconstructs the original packed readings before applying
the 16-word block boundaries. A British-first load can walk this same
stream directly to obtain the inputs to its pronunciation rewrites.

**Lookup in packed pronunciation blocks.** The embedded English
lexicons can use `CLLX` version 3. Standalone packs keep version 2.
Both have the same header layout, block offsets and spelling records.
Version 3 holds up to 31 packed phone symbols per pronunciation, using
the stress bits described above. All tags are zero. Within each
16-word block the first pronunciation starts from an empty prefix.
Subsequent entries can retain a prefix of the preceding pronunciation,
including across word boundaries. Bit 7 of the entry header signals
another variant of this spelling. The next three bits count retained
symbols and the low four count new symbols. If the low seven bits are
127, use two following bytes for the counts instead. The new symbols
follow the header.

The primary compressed input can share prefixes across block
boundaries. On loading, the decoder restores complete pronunciations
at block starts. Lookup expands only the requested pronunciation into
the result's own buffer. The original, tagged and long-entry formats
remain available for dictionaries that cannot use this representation.

**Leaf steps.** The compiler counts differences between consecutive compact leaf values
in pre-order when the new value is absent from the recent list. The most common absolute
differences become candidate rules such as `answer = previous +/- 3`. Both values must have
the canonical one- or two-byte encoding. For record-valued outputs the arithmetic is on
record indices. The counts measure how the compiler reconstructs the model. They do
not represent the frequency of sounds in speech.

A second encoding uses the last three shape bits to predict the rank in the recent list.
It tries up to 15 step sizes, each seen at least eight times. The initial reference is
zero. A five-bit code of zero means a literal, otherwise the upper four bits are a
one-based step number and the low bit selects subtraction. With no step table, or after
a longer leaf, misses are literal. A byte with bit 7 set before the rANS state gives
the step count in bits 0–3, followed by little-endian 16-bit steps. Bit 4 enables
branch prediction. Bit 6 enables shared predictions. Setting bit 6
with bit 4 clear selects depth groups in guard-indexed sections and
is invalid elsewhere. With bit 6 set, bit 5 enables feature-specific
argument continuations on formats 4–15. With bit 6 clear, bit 5
selects open-guard discounts on dense guard-indexed sections. In
that case bit 4 selects feature-specific continuations. All other
uses of bit 5 are invalid. Byte streams reserve bit 7 of the first state byte.
In discount mode that bit marks masks introduced with their guards.
Clear it before checking the initial state. Word streams carry the same
information in the extension marker below. The compiler compares all applicable encodings including the
headers and keeps the smallest. Each stream decodes to the original six byte
sequences, retaining the exact order of tests and the identity of every leaf.

**Branch prediction.** Repeated decisions about the same feature can have similar
outcomes. For example, an interior-length test often selects a flat pair of formant
targets on its yes branch and two different targets on its no branch. The third
encoding adds counts specific to the parent opcode and branch for the next test
opcode, the decision to end here and the signed step code. Recent-list ranks share
counts across both branches of a parent opcode. The parent opcode uses its original
low seven bits, including the escape for extended feature IDs. A root uses parent
zero and the no side. The high bit of a test opcode is always set, so this mode
only codes the low seven bits.

For formats 2–5 each local count pair `z,o` uses the normal six-bit count update. With `s` the
ordinary 12-bit prediction for zero, the adjusted split is
`(s * (128 - z - o) + 4096 * z + 64) >> 7`. Local end counts also use the last
four shape bits. The extra counters occupy 64 KiB of temporary decoder storage.
They are released after a model is unpacked. This encoding affects model loading
only. The uncompressed packs and the synthesis routines keep their existing formats.

**Shared predictions.** The fourth encoding starts each context with observations
from the same field elsewhere in the model. For opcodes the shared prediction has
the weight of 64 observations. Recent-list ranks use 8. First argument bytes of the
same test type and end decisions with the same four shape bits use 4. The decoder
mixes these observations with the context counts before applying branch history.
For a weight `w` and shared split `s` the integer prediction is

`((w * s + 4096 * z) * floor(524288 / (w + z + o)) + 262144) >> 19`

clamped to 2 through 4094. That leaves both rANS frequencies positive even after
the branch update. The split for an individual count pair is
`floor(4096 * (k * z + 1) / (k * (z + o) + 2))`. If both counts are positive,
`k = 1`. Otherwise `k = 3 + floor((z + o) / 8)`. On the first exception to a run,
the existing count is capped at eight before the usual update. The decoder builds
the transition and reciprocal tables once per model. The tables and extra counts
take less than 19 KiB and are freed with the other predictions.

**Feature-specific argument continuations.** The fifth encoding uses
the feature number to predict the higher bits of long test arguments.
For each of the three test types it divides the same 128 byte contexts
into two groups. Given feature number `f`, the first LEB128 byte uses
context `f % 96`. Every later byte uses `96 + (f % 32)`. Only the
first byte borrows observations from other features. The shared
weights are 32 for opcodes, 2 for first argument bytes, 8 for recent
leaf ranks and 4 for shape. Count pairs halve both counts, rounding
down, when their sum reaches 36 before an increment. Older encodings
retain a threshold of 63. The rule for the first exception to a run
still applies before halving. The header records the choice for each
model and the decoder uses the same amount of predictor storage.

**Local answers (formats 9–13 and 15).** The filtered columns always contain the
original format 2 literal bytes. Omit the expanded `BITS` table. During
loading, rebuild each group of local answers in first-use order and
write their IDs to `NODE`. This preserves the history available to the
entropy coder, including repetitions across group boundaries.

**Short guards (formats 6–15).** The section version selects these changes to
the predictions above. Short codes (224–255 through format 9 and in format 14, and 152–255 in formats 10–13 and 15)
participate in the opcode history like other guards. In formats 10–13 and 15, use
the three-bit feature slot for the argument context, or the full feature
byte for an escape. The rank context uses two preceding shape bits and
the full previous rank, including 16 for a miss. Literal continuation
bytes share observations with weight 4. Count pairs halve at 30. With
shared predictions enabled the first exception caps a run at six.
The split formula uses `k = 2` when both counts are positive and
`k = 2 + floor((z + o) / 4)` otherwise.

The shared weights for opcode, first argument byte, rank and shape
are 48, 2, 8 and 8. Branch history uses the same integer mixing formula
as shared predictions, with the current split as the prior. Its weights
are 32 for the opcode, 16 for shape and step, and 64 for rank (16
without shared predictions). These counts are discarded after unpacking.

**Depth groups.** This variant retains branch and shared predictions,
with three changes. First, for the seven opcode bits, pool the base
counts by the number of open guards divided by eight, rounding down.
Keep the local counts specific to the parent opcode and side. Use
weights 24 and 16 for shared and local mixing. Second, predict shape
using the next outer guard (including its side bit, or zero when
fewer than two guards are open) in place of the four-bit shared
history, with shared weight 24. Third, index the local rank counts
by the number of immediately preceding consecutive answers modulo
128, starting at zero and resetting on every guard. This run can
cross output boundaries. Either choice of argument continuation
remains available.

**Longer answer history.** For depth groups with compact guards and
no procedural midpoints, the high bit of the first step selects a
second list. Clear it before validating the step. The usual 16-entry
list and the 64-entry older list start with zero answers.

* A zero bit selects the recent list followed by a four-bit position.
  A one selects the older list. A second zero and six position bits
  retrieve an older answer. A second one selects the usual step or
  literal. Position bits run from most to least significant.
* Move the answer to the front of the recent list. When it came from
  outside that list, remove it from the older list if present, or
  drop the oldest entry on a miss. Put the evicted recent answer at
  the front of the older list.
* For the first list, use position 16 for a miss. Mix global counts
  with counts for the last two shape bits, the previous position
  and a group for the position before that (0, 1, miss or other).
  The local context uses the earlier position clipped to four and
  the number of answers since the nearest open guard, clipped to
  seven. Use zero at a root. The weights are 8 and 48.
* For probes of the second list, group its last result as a miss,
  a hit below 16 or another hit. Combine that group with the last
  two shape bits. Blend the global and group counts with weight 16
  for the miss indicator and 32 for position bits.

The writer tries this variant on the winning depth-group mode. It
counts the step distances again after both lists miss, then compares
the original step list with just the most common remaining step
when it occurs at least eight times. The report counts actual uses
of the selected steps.

**Open-guard discounts.** Start with the depth groups. Change only
the seven bits of each opcode. The low 24 tags have explicit
operands. The other 104 represent whole conditions. Once one of
these is open, discount that tag until both sides finish. Track
nested occurrences so a repeat remains legal. Keep these counts
in the existing temporary branch workspace.

Each tag starts with mass one. Before adding the 33rd tag and every
32 thereafter, replace each mass `m` with `1 | (m >> 1)`. Add two
to the observed tag. For each bit prefix, sum both the total mass
and the available mass (excluding open short tags). Both sums fit
in a byte because the total cannot exceed 254.

The [integer coder](../src/pack/tree.c) tabulates log odds in
1/32 bits. For opcode counts only, halve at 14 observations instead
of 30. Let `L` denote the log table and `R(z,o) = L(2z+1) - L(2o+1)`.
For each bit, use the following terms in sixteenths of a log unit.

* Take eight times the log odds of the depth-group split.
* Add twice the shared R for an uninterrupted run, zero otherwise.
* Add three times R for the depth group and three times R for the
  parent and side. For an uninterrupted run use four instead of three.
* For each next bit let `M = 10 L(total) + 16 (L(available) - L(total))`.
  Use −192 for the difference when no mass is available. Add M
  for bit zero and subtract M for bit one.

Round the magnitude to the nearest unit, ties up, capped at 352.
Use the tabulated lower tail for negative scores and its complement
otherwise. The exact rounding of both tables is in `start_history`.
An empty side still has a positive frequency. These estimates affect
compression only.

**Column extensions.** In compact depth groups with at least one
step, an optional little-endian word appears just before the step
list. Its high byte selects the stream format. All three values are
beyond the largest valid step. The low
byte combines 1 for ending counts, 2 for relative arguments,
4 for guard calibration, 8 for implied comparisons, 16 for
short set contexts, 32 for recent answer counts, 64 for counting
answer ranks by enclosing guard and 128 for the outer guard.
The low byte must be nonzero.
The marker does not count as a step and leaves the first step's
older-list flag available.

| High byte | Refill | Initial and final state rules | Masks introduced with guards |
|---|---|---|---|
| `0x50` | One byte at a time | Start in `[2^23, 2^31)`, finish at `2^23` | High state bit in discount mode |
| `0x51` | Big-endian 16-bit word | Start in `[2^16, 2^32)`, finish at `2^16` | No |
| `0x52` | Big-endian 16-bit word | Start in `[2^16, 2^32)`, finish at `2^16` | Yes, requires discounts |

Without an extension, use the byte stream rules. In either format,
after decoding a bit, append input to the low end of the state until
it reaches the lower bound. Word streams need at most one refill.
The state before each bit is at least `2^16`, and even a frequency
of one leaves a positive quotient after division by 4096.
The writer shifts out a word before encoding a bit of frequency
`f` if the state is at least `f × 2^20`. Both ends use all 32 bits of
the state. The initial state still uses big-endian byte order.
The decoder requires exact consumption of the input.

**Endings in context.** Bit 0 changes only the shape bits.
Both sides track seven counts
using the ordinary compact transitions.

* Use the last eight shape bits for the recent count.
* Use the three nearest enclosing guards for three separate counts.
  Include the side bit and substitute zero for a missing guard.
* Count by depth, by the nearest guard in each band of four levels
  (all levels from 28 share the final band), and across all shapes.

Use the tabulated log odds of each ordinary compact split. Weight the
recent count by seven, the nearest two guards by six each, and the
third, depth and band counts by four each. Subtract twelve times the
overall log odds to account for the trend shared by the counts. Use
the same rounding and tail table as for open-guard discounts. The
other columns retain their own count histories.

**Relative arguments.** Bit 1 distinguishes extended features
from the ordinary tags before selecting argument counts. For an
escape, add the escape tag (7 or 31) to its extension byte.

* For IN, code one bit for a new mask (first byte 127). Mix counts
  for the initial byte context with shared counts of weight eight.
  If set, restore byte 127. Otherwise read the ordinary argument,
  whose first byte must differ from 127.
* For LT, find the nearest open explicit LT on the same feature.
  On its yes side, subtract the current threshold from the earlier
  one. On its no side, subtract the earlier from the current.
  With no such guard, use the threshold itself. Calculate modulo
  2³², then use the signed zigzag code and canonical unsigned LEB128.
  This permits both repeated and reversed bounds. Reverse the
  subtraction before writing the original argument bytes.
* Of the 128 threshold contexts use the first 64 for literals and
  the rest for differences. In each half the first byte uses the
  feature number modulo 56. Later bytes use 56 plus the feature
  number modulo eight. First bytes share the usual threshold prior.
  EQ retains its ordinary byte coding.

**Guard calibration.** Bit 2 requires open-guard discounts. Retain
the difference of the two mass terms but replace the other terms
in the opcode estimate. Each bit prefix has five signed weights,
initially `(640, 640, 640, 0, 0)`. For each bit take these five inputs.

* The shared, depth-group and parent values of R, each multiplied
  by three when both counts are positive or by four otherwise.
* Four times the difference between L of the total mass for zero
  and L of the total mass for one.
* The constant 128.

Add the sum of input times weight divided by 512, rounded toward
zero, to the mass difference. Use the usual rounding and tail table.
After observing the bit, take the difference between the observed
zero frequency (4096 for zero or 0 for one) and the estimated split.
For each input add the difference times that input divided by 32768
to its weight. Round the change to nearest, breaking ties toward
positive values. Limit each resulting weight to −8192 through 8192.
Both sides start fresh for each section.

**Implied comparisons.** Bit 3 requires bit 0, open-guard discounts
and the dense dictionary. Before reading the first opcode, restore
the feature map and short tests from INT. For each side of an open
guard reduce the available mass of other tests of the same feature.

- True equality discounts every other known tag for the feature.
- True `x < a` discounts short `x < b` and `x == b` when `b >= a`.
  The false side discounts thresholds at or below `a` and equalities
  strictly below `a`. Compare signed arguments.
- With scoped masks, compare short set tests in the first 127 masks.
  Membership discounts disjoint sets and supersets. Non-membership
  discounts subsets.

Visit sides in byte order (false 0–127 then true 128–255), then other
tags in increasing order. Skip the tag itself and entries with a literal
feature extension. Cache the first 1,500 implied tags. Count overlapping
discounts and restore the current mass when the last discount expires.
Use `M = 9 L(total) + 14 (L(available) - L(total))` in this mode,
with −768 as the difference for an empty side. Even a discounted
comparison has a positive probability.

**Counting uses of recent answers.** Bit 5 requires both the second
answer list and open-guard discounts. Replace the first list's code
with the following prefixes. Append a binary position within each
range, most significant bit first.

| Prefix | Position | Additional bits |
|---|---|---:|
| `0` | 0–1 | 1 |
| `11` | Miss | 0 |
| `100` | 2–3 | 1 |
| `1010` | 4–7 | 2 |
| `1011` | 8–15 | 3 |

Keep a count for each position, initially zero. A miss has a fixed
count of four. After each answer move its count to the front, using
zero for a newly inserted answer. Increment that count up to 15.
Halve all 16 counts, rounding down, after the first answer and every
16 answers thereafter.

For each bit begin with the ordinary first-list blend at its split
between positions. Convert that frequency into log odds. Add a
correction with five weights per split and two-bit shape history,
initially zero. The first three inputs are four times the log odds
of the individual shared, rank and span estimates. The fourth is
four times the difference between L of one plus the summed counts
on the zero side and L of one plus the summed counts on the one
side. The last is 128. Use the same scaling, rounding and updates
as for guard calibration.

<a id="counting-by-enclosing-guard"></a>

**Counting by enclosing guard.** Bit 6 requires bit 5. Keep the
same position code and count updates, with a fixed miss count of
one. Replace the span estimate by compact counts for the low seven
bits of the nearest guard (zero at the root) and the two preceding
shape bits. As before, each boundary has its own counts.

Use the three preceding shape bits and the boundary group to select
a row of five signed bytes from `rank_weights` in the
[coefficient tables](../src/pack/column_weights.h). Boundaries before positions
1, 2, 16, 4 and 8 have groups 0 through 4 respectively. Remaining
splits of two, eight and four positions have groups 5, 6 and 7
respectively. Multiply the row by these five inputs and sum.

1. Log odds of the shared count.
2. Log odds from the recent ranks and shape.
3. Log odds from the enclosing guard and shape.
4. The difference in L of the summed usage counts with one added
   on each side.
5. The constant 32.

Use the usual rounding and saturation for the resulting sixteenths
of a log unit. The weights stay fixed throughout the stream. This
changes only the frequencies used for lossless coding.

<a id="outer-guard"></a>

**Outer guard.** Bit 7 requires bits 2 and 3. Replace the five
adaptive weights of guard calibration with a fixed row per opcode
prefix and a single adaptive offset. Retain the same discounts for
open and implied comparisons. For every prefix, beginning with 1,
multiply the corresponding row of `guard_weights` in the
[coefficient tables](../src/pack/column_weights.h) by these inputs.

1. R of the shared count. Rescale at six observations. On a first
   exception, limit the old run to one observation.
2. R of the depth-group count.
3. R of the parent count, including the side bit.
4. R of the next enclosing guard's count. Use that guard's opcode
   with its side bit, shifted right by one. Use zero if absent.
5. L of the total mass for zero minus L of the total mass for one.
6. The same difference for available mass. Use −320 for L of zero.
7. The constant 32.

Counts 2 through 4 rescale at 18 observations, limiting runs to six
on the first exception. Each prefix starts with offset `B = 4096 × 512`.
Add `floor(B / 256) − 8192` to the sum and use the usual rounding
and tail table for the zero frequency `F`. After coding bit `v`, set
`B = B − floor(B / 512) + (2 − v) × 4096 − F`.

The compiler tries each extension on the best complete encoding so
far. All enabled extensions share the same two bytes.

**Direct masks.** Without the state flag, for formats 7–14, `CLM2` and `TREE` store masks as byte
columns in the usual position of the set descriptors. Formats 11–13 use
six columns. Formats 7–10 and 14 use eight. Byte zero of every mask
comes first, then byte one of every mask and so on. There is no separate
`BITS` payload.

On formats 7–14, `TREE_SETS` (6) moves the masks into the rANS stream
after the instructions. The compiler uses this for sections with
at least 256 masks and a separate instruction stream. A union of all
masks (48 bits in formats 11–13 and 64 otherwise) indicates the active
columns in order from the low bit to the high bit. Each union
bit starts with equal probabilities. Other columns are always zero.

Format 15 stores the category map in `INT` and the active width
in the header. `CLM2` and `TREE` copy the packed mask bytes directly.
`TREE_SETS` skips the union bits and visits exactly the specified
number of columns. All three keep the original set IDs.

Visit each mask in set ID order, then each active column in bit order.
The history and number of ones start at zero on every mask. For active
column number `j`, starting at zero, blend three estimates in order.

1. Use the split for this column across all earlier masks.
2. Mix in counts for this column and density
   `min(7, floor(16 * ones / (j + 2)))`.
3. Mix in counts for this column and the last six active bits of this
   mask. The newest bit is the low bit.

Both blends use the shared prediction formula with weight 12. All
three counts start fresh after the instructions and update after
each membership bit. The same scratch space serves both passes.

**Masks introduced with their guards.** With the state flag set,
read the first 127 masks before the first instruction. Use the
declared width in format 15 and the complete 48 or 64 bits otherwise.
There is no union bitmap. Each explicit IN operand of 127 introduces
one more mask, in order, immediately after the operand. Smaller
operands are literal indices. Larger ones mean the operand minus one
and must refer to an earlier mask. The decoder requires at least
128 masks and exactly the declared number of introductions.

Begin with every category allowed. Intersect the masks of all open
explicit IN guards on the same feature. Take the complement for an
open guard on its second side. Match the seven local feature tags
directly and keep extended feature numbers separate. With bit 4 of
the extension, include short IN guards whose set ID is below 127.
Match the original feature ID via the IN slot map or the extended
operand. This option requires bit 3 and the state flag.
If the intersection of 64-bit words is
not all ones, read one exception bit with its own count pair. A one
restores the full width for this mask.

Visit just the allowed bits, leaving all others zero. Start with
empty history for each mask. After `n` allowed bits with `k` ones,
use the smaller of 7 and `floor(12 (k+1)/(n+2))` as the density
group. Mix the column prior with the density group at weight 4,
then with the last four allowed bits at weight 16. The decoder
keeps counts across all masks in the section. The temporary counts
and active masks fit in the original branch workspace.

With bit 4, replace the column prior with a shared count selected
by the previous allowed bit, `min(k, 3)` and the number of allowed
positions after this one, capped at seven. The previous bit is zero
at the start. Use weights 8 and 24 for the two mixes.

**Earlier set representations.** In formats 2–6, `TREE_SETS` derives the masks used in categorical tests.
The declared bit count implies the highest member. For masks of 1 to 64 bits, remove
that member and read the rest in byte order, most significant byte first, with the
partial byte last. Adjacent sets often have the same prefix because the model compiler
sorts most sets by their bytes. Given a previous key of the same width, retain the
common prefix, flip the first differing bit, and take only the remaining low bits
from the stream. The rule works for changes in either direction.

The `BITS` payload starts with one width byte per set. Zero repeats the key. A positive
width `w` flips bit `w - 1` and consumes `w - 1` literal bits, least significant first.
The reference is zero at the start and after a size change. The descriptor also
indicates whether to restore a single additional member 65535. Other sets can use
width 255, which aligns to the next byte, copies the full original set and resets
the reference. The decoder requires zero padding and checks the output length.

**Pitch, band and duration programs.** `CONTOURS` (7) uses the `CLM2` layout for
a format 3 model with an empty node stream. It separates pitch and duration programs
into columns. Bit 6 (`BANDS`) adds band programs to those columns.
On `TREE` and `TREE_SETS` the same bit enables the columns for a format
3 or 4 model that also has trees. Bit 7 for calculated midpoints is independent.
Only the `INT` payload changes. The decoder reconstructs exactly the same
bytes as a standalone pack. The engine runs the ordinary VM after loading.

The compiler starts the payload with four zero bytes. Count the leading zeros to
select a layout. The first column always contains at least one program
header, so its unsigned LEB128 length starts with a nonzero byte.

| Leading zeros | Block encoding | Predicate IDs |
|---|---|---|
| 4 | Paired markers | Raw synthesis IDs, relative diagnostic references, two-bit count groups |
| 3 | Paired markers | Raw synthesis IDs, relative diagnostic references, four-bit counts |
| 2 | Paired markers | Joined, predicted IDs |
| 1 | Paired markers | Separate, predicted IDs |
| 0 | Forward instructions | Separate, predicted IDs |

Reject any longer prefix. The loader accepts all five layouts. Layouts 3 and 4 both use relative references.

Next come 14 unsigned LEB128 byte lengths followed by the 14 columns
in the following order. Columns after the first can be empty. Read the
output directory in order. For types 11, 12, 13 and 15, plus type 14 when
`BANDS` is set, `a` and `b` give the start and size in `INT` words.
Write each distinct range once.
A reference to a range wholly within the reconstructed prefix costs
no bytes. Reject ranges crossing the end of this prefix. A flagged
section must contain at least one band program.

| Column | Contents |
|---|---|
| 1 | Literal gaps, program headers, block byte lengths, complete type 11 diagnostic tails with padding, and the final literal suffix |
| 2–5 | One column per byte of each predicate, in storage order |
| 6 | Two-bit markers packed four per byte, low pair first |
| 7 | Counts, duration ticks, placement record indices and band row and column indices as unsigned LEB128 |
| 8–9 | Low and high bytes of each zigzag height, before adding the result tag |
| 10 | Diagnostic references in the relative layouts. Empty with joined IDs. Synthesis predicate IDs with separate IDs |
| 11 | One unsigned LEB128 synthesis byte length per distinct program in the relative and joined layouts. Empty with separate IDs and paired markers. Forward instructions use this column for skip lengths |
| 12 | Raw synthesis IDs in the relative layouts. Earlier layouts store diagnostic IDs here, preceded by the synthesis IDs of the same program in the joined layout |
| 13 | Number of clauses emitted at each trace step, low bits first |
| 14 | Empty in layout 4. In older layouts, one full byte per escape value 15 in column 13 |

In layout 4, read two bits at a time from column 13. Start the count
at zero, add each pair's value, and stop at the first value below 3.
Reject a missing terminator or a sum above 128. For example, 3 takes
the pairs `3,0` and 8 takes `3,3,2`. A byte of `d5` followed by `00`
in hex gives four counts of 1, 1, 1 and 3, with three unused pairs
if the trace ends there. Counts 0, 1 and 2 each take one pair.

Layouts 0 through 3 use four bits per count. A nibble of 15 takes
the next byte from column 14, which must be in the range 15 to 128.

For type 14, copy the complete level-by-span table into column 1
after the program header. Store the level block first, then the span
block. Each has its own byte length. Both share predicate IDs and
one prediction history. A single diagnostic trace follows both blocks.

In the paired layout each block program ends with an unconditional
return. Store its value first, without a marker. Visit the rest of the
program backwards. Column 6 describes matching pairs of opening and
closing markers. The return values follow that same reverse order.

| Marker | Action when rebuilding the program from the end |
|---|---|
| 0 | Save the current position. This block shares another block's return. |
| 1 | Save the current position, then prepend a return with the next value. |
| 2 | Take the most recently saved position and prepend a test of the next predicate. |
| 3 | As for 2, with a negated test. |

For either test, subtract the current write position from the saved
position to obtain the original forward skip in bytes. Prepend the skip
before prepending the test. Each skip must be positive. The stack may
hold at most 128 positions and must be empty when the block's byte
length is exhausted. This stack is local to loading. Synthesis still
uses the original forward jumps.

For example, two nested conditions with one shared return produce
markers 0, 1, the inner test and the outer test. The two saved positions
are equal. The outer skip also covers the inner test and its operand.
In the earlier layout read instructions forwards. Marker 0 returns,
1 tests, 2 negates a test and 3 is invalid. Each test consumes one
length from column 11.

In the relative and joined layouts reverse the order of the synthesis
numbers across the whole program, preserving the bytes inside each
unsigned LEB128. Column 11 bounds the run in column 12. Consume each
number from the end, starting at a byte below 128 and taking every
preceding byte with its continuation bit set. Reject an unterminated
or overlong number, a code above 65535, an ID outside the predicate
table or any unconsumed bytes in the run.

Both relative layouts store the synthesis IDs directly. For types 12
through 15, restore `c - 1` diagnostic IDs by reading unsigned LEB128
tokens forwards from column 10. Reset the cursor to byte zero of the
current synthesis run for each program.

* For a token below 32768, decode it as a zigzag signed byte offset.
  Add it to the cursor. Require a position inside this run at byte
  zero or immediately after a byte below 128. Read one unsigned
  LEB128 ID forwards there and move the cursor just past that ID.
* For a token of 32768 or more, subtract 32768 to obtain a literal ID.
  Keep the cursor unchanged. All IDs must index this program's table.

For example, the synthesis run `80 01 00` in hex contains 128 then 0.
The loader consumes 0 then 128 when rebuilding the block. The trace
tokens 4, 32895, 5, 0 read 0 from byte two, supply 127 literally, go
back three bytes to read 128, then read 0. Long matching sequences
therefore use successive zero tokens. The compiler looks ahead by up
to two more IDs to choose between repeated occurrences. A match at
the cursor needs no search. Otherwise the compiler scores the zigzag
offset plus one, multiplied by 64 for a single ID, 8 for a pair or 1
for a triple. It picks the lowest score. This allows nearby matches
to compete with longer sequences far from the cursor. These weights
are an encoder choice. Decoding requires only the run and cursor.

Earlier layouts predict ID zero at the start of each program, then
one past the largest ID seen so far. Synthesis and diagnostics have
independent histories. Zero means the prediction was correct, otherwise
subtract one to get the ID. With joined IDs the `c - 1` diagnostic IDs
of types 12 through 15 follow the synthesis run in column 12. For
example, synthesis IDs 0 then 127 in consumption order become `00`
and `80 01` in hex. Column 11 gives length 3 and column 12 stores
`80 01 00` followed by the trace. With separate IDs, read both
columns forwards.

The packed bit columns continue across program boundaries. Unused high
bits of the final byte must be zero. Types 12 through 15 restore up to
three zero padding bytes after their trace. All columns must end
exactly at their declared lengths.

*Tested by* `tests/unit/t_pack_filter.c` and the build-time bundle round trip.

### 3.3 Experimental speech rules

Run `zig build install rules -Dprocedural -Doptimize=ReleaseSmall` to try
additional reconstruction rules when bundling packs. All builds use
explicit segment programs.

**Historical segment experiment.** The compiler first checks the original `realise` model normally.
For `zhcn`, `zhtw` and `jajp`, it also tries to spell each phoneme in the
language's sound inventory using `tools/datac/dc_procedural.c`. For example,
Mandarin `q` yields `_q` and `_x`. Japanese `h` before an `a`, `e` or `o`
in either case contributes an onset to that vowel and has no separate segment.
Other Japanese `h` phones produce `c`. These spellings refer to the symbols
in the Clarus inventories.

A candidate must have just the `seg` output and use only `ph`, `ph_prev`
and `ph_next`. For an inventory of N phonemes the compiler compares all
N × (N + 1)² records, including the absent neighbour on each side.
It compares the length and every field, including source and onset flags.
An unknown spelling, unsupported input or single disagreement retains
`model/realise`. The inventory limit of 64 bounds the cost of this check.

On success the pack substitutes `inv/seg` for `model/realise`. Its layout
version is `CLARUS_PK_LAYOUT`, its count is N and it holds two bytes per
phoneme, indexed in inventory order. The low seven bits of each byte give
the first and optional second sound IDs. Zero in the second means a single
sound. The high bit of the first byte marks a vowel accepting the onset and
the high bit of the second marks the phone supplying it. The compiler and
engine use the same evaluator in `src/model/segment_rule.h`.

**Acoustic targets.** A glide with endpoints 501 and 600 can predict a
steady record of 550 and 550 on the same time anchors. The compiler tries
this identity on adjacent leaf references in the target model. It checks
the exact record ID, retains exceptions and avoids replacing recent repeats.
This is a storage rule. It makes no claim that adjacent leaves always refer
to the same kind of acoustic event.

Bit 7 of the CF01 section codec enables the rule for `TREE` or `TREE_SETS`.
In the rank stream, 17 stands for a midpoint and leaves the recent list
unchanged. It expands to the temporary two-byte placeholder `7c 00`. The
compiler excludes pools larger than 19,504 records and streams that would
conflict with this tag. The following literal reference gives a record
`(shape, x, y)`. During unpacking, the decoder finds the row
`(shape, floor((x + y) / 2), floor((x + y) / 2))` in the same pool.
It requires a two-byte index and rejects missing rows, malformed references
and dangling instructions. The temporary index costs 32 KiB. Collisions
can prevent a substitution but cannot change a record. The original CLM
bytecode, checks, entry numbers and target values are restored before use.

The compiler compares tree stream sizes and verifies reconstruction byte
for byte. The counts in `rules.txt` cover only selected encodings. The final
library size also includes the C code, alignment and changes in family
compression.

## 4. Data file formats by kind

**Tabular syntax.** Rows have single-tab-separated fields. Blank lines and `#` comments are skipped. Integers accept decimal or `0x` hex with optional sign. *Escaped text* supports `\\`, `\t`, `\n`, `\s` (space, useful at field edges or in single-token fields), and `\xHH` (for non-zero bytes). `clarus-datac --dump PACK --as KIND` prints canonical escaped text (`\xHH` uppercase for `< 0x20` or `> 0x7E`, flags in canonical bit order) that round-trips identically.

### 4.1 `language`

`key<TAB>value` rows, each key once:

| Key | Value | Required |
|---|---|---|
| `id` | Dialect word with zero code-set byte, e.g. `0x00010000` | yes |
| `tag` | Language tag matching `#: lang` | yes |
| `period_ms` | Frame period: `5` or `1` | yes |
| `encoding` | `cp1252`, `utf8-mapped`, or `converter` | yes |
| `dict_volumes` | Subset of `main root abbv ext`, or `-` | no (none) |
| `ssml_features` | Bitmask from `src/ssml/ssml.h` (`0..255`) | no (`0`) |
| `flags` | Subset of `later-lineage stress-at-vowel space-groups stress-2 needs-bounds needs-primary romaniser pitch-accent quoted-first strict-syllables no-digits tone-stress`, or `-` | no (none) |

`period_ms` `1` requires `later-lineage` (and vice versa); `encoding converter` requires `romaniser`.

### 4.2 `charset`

One row per byte of the 8-bit internal alphabet. Row 1 declares columns: `byte`, followed by one or more of `scalar`, `class`, `flags`, `lower`, `base`, `tidy`. Multiple `charset` files merge column by column, allowing base alphabet definitions (`charset.tsv`) and input-tidying mappings (`charset-tidy.tsv`) to reside in separate files without column conflicts.

| Column | Value | Default when omitted |
|---|---|---|
| `byte` | `0x00`..`0xFF` | — |
| `scalar` | `U+HHHH` Unicode scalar, or `-` | `0` |
| `class` | `other space letter digit mark symbol` | `other` |
| `flags` | Subset of `upper own dict`, or `-` | none |
| `lower` | Byte value of lowercase letter | itself |
| `base` | Byte value of unaccented base letter | itself |
| `tidy` | Byte value produced by input tidying | itself |

No Unicode scalar may map to more than one byte.

### 4.3 `inventory`

`phoneme<TAB>SYMBOL<TAB>FLAGS` and `sound<TAB>NAME<TAB>FLAGS` rows in ID order (first `phoneme` is ID `0`; first `sound` is ID `0`, which must be the pause with flag `pause`).

- **Phoneme symbols:** Escaped text of 1–5 bytes (multi-character symbols written without enclosing apostrophes); flags from `nucleus typable report-only second trailing`, or `-` (`CLARUS_PHF_*`). `typable` and `report-only` are mutually exclusive; `second` requires `nucleus`; `trailing` cannot combine with `nucleus`. `second` marks a vowel acting as the second half of a two-vowel nucleus (such as British English centring diphthongs, `src/pack/schema.h`). `trailing` marks a non-nucleus phoneme (such as Finnish `I`, `U`, `Y`) permitted in typed annotations only immediately after a short vowel.
- **Sound names:** Escaped text of 1–4 bytes; flags from `reply pause`, or `-`. `_` is reserved for pauses in level files and cannot be declared as a sound name.

### 4.4 `features`

`phoneme<TAB>SYMBOL<TAB>CLASS<TAB>FEATURES` and `sound<TAB>NAME<TAB>CLASS<TAB>FEATURES` rows, covering every phoneme and sound in the inventory exactly once.

`CLASS` is one of `none vowel diphthong glide liquid nasal fricative affricate stop flap glottal syllabic pause` (`pause` applies only to the pause sound). `FEATURES` is `-` or unique tokens from `place=` (`labial labiodental dental alveolar postalveolar retroflex palatal velar uvular glottal`), `height=1`..`height=5`, `back=` (`front`, `central`, `back`), and booleans `voiced rounded nasalised long rhotic reduced lateral sibilant` (`CLARUS_FT_*` in `src/pack/schema.h`).

### 4.5 `mouth`

Rows `NAME<TAB>h<TAB>w<TAB>u<TAB>j<TAB>tu<TAB>tl<TAB>tg<TAB>lt` giving the eight `0..255` `ECIMouthData` bytes (`mouthHeight` through `lipTension`) for every sound with the `reply` flag. Unknown sound names or sounds without `reply` are rejected.

### 4.6 `presets`

```text
reported<TAB>N<TAB>gender<TAB>head_size<TAB>pitch_baseline<TAB>pitch_fluctuation<TAB>roughness<TAB>breathiness<TAB>speed<TAB>volume
intext<TAB>N<TAB>(same 8 values)
fresh<TAB>differs|same
```

Covers all eight presets `1..8` for both `reported` and `intext` within ECI ranges (`gender` `0..1`, `speed` `0..250`, others `0..100`). `fresh differs` marks `later-lineage` languages whose fresh instances start in an unparameterised default voice; omitted defaults to `fresh same`.

### 4.7 `setup`

Groups beginning with `voice` followed by `cfg`, `volume`, and `konst`:

```text
voice<TAB>(8 voice params)<TAB>RATE
cfg<TAB>SR=.. NF=.. RS=.. GV=.. GH=.. GF=.. G0=.. OS=.. time_scale=..
volume<TAB>N
konst<TAB>NAME=VALUE ...
```

Each voice must match one of the language's presets (`reported` or `intext`), `RATE` must be `8000` or `11025` (matching `SR`), `NF` is `1..8`, and `konst` must supply each of the 33 non-driven, non-`UI` frame positions (`src/seam/frame.h`) exactly once. At most 16 setups (`8` presets × `2` native rates) are allowed.

### 4.8 `codes`

Rows `COLUMN<TAB>NAME<TAB>NUMBER<TAB>TEXT`: maps an internal category name (1–15 printable characters) in one of the 11 plan columns (`w_accent w_accent2 w_type w_step w_emph w_break p_type p_nuclear p_phrase p_boundary p_break`, `CLARUS_CODE_COLUMNS`) to its integer code (`TEXT` is documentation-only and not embedded in the pack). At most 256 rows total.

Reserved names (`w_accent` / `nuclear-min`, and optional `w_accent` / `accent-min` with `accent-min <= nuclear-min`) must live in `codes-core.tsv` alone; language-specific names in `codes.tsv` may not start with `clarus-` or reuse reserved names.

### 4.9 `table`

Uniformly wide rows of tab-separated escaped text, compiled into `table/<name>`, where `<name>` is the second word of `#: kind table <name>` or else the filename stem after stripping any `<prefix>-` (`text-abbr.tsv` becomes `table/abbr`; `1..17` characters of `[a-z0-9-]`). Multiple files targeting the same section name merge into one sorted table (`clarus_pk_table_find`, `clarus_pk_table_cell`).

### 4.10 `dict`, `lexicon`, `lts`

Compiled by `tools/datac/kind_dict.c`, `kind_lexicon.c`, and `kind_lts.c` (`src/text/dict_format.h`, `src/text/lexdata.h`). Non-test `dict` and `lexicon` files of origin `authored` require a `#: rule` header and a trailing `cite:<key>` field on every pronunciation entry, where `<key>` is registered in `notices/cite/` and is not `in-copyright`.

Versions 1 and 2 of `lts` store spelling programs. Both English packs use version 3.
Their `g2p` headers, output chunks and weights supply a [fixed-point neural network
and CRF](../src/text/g2p.c) for pronunciation and stress when earlier lookups fail.

*Tested by* `tests/vectors/pack/t_kinds.zig`, `t_roundtrip.zig`, and `t_backend.zig`.

## 5. Model data

The compiler binds rules to [diagnostic layouts](LAYOUTS.md) and writes `model/<name>` sections for `src/pack/clm.c`. The statements below describe the shared declarations, arithmetic, tables and test fixtures. They also document the host tool’s historical text import syntax.

### 5.1 Statements

Line-oriented text with space/tab-separated tokens, blank lines and `#` comments ignored, and `end` closing `pool`, `rows`, `tree`, `table`, and `form` blocks:

```text
vocab NAME DOMAIN[:COLUMN] SYMBOL=NUMBER ...
special NAME SYMBOL=NUMBER ...
uses SET FEATURE int
uses SET FEATURE cat VOCAB
set NAME VOCAB MEMBER ...
shape NAME TIMEFORM ...
pool NAME shaped            |   pool NAME plain [VOCAB]
    rec NAME SHAPE VALUE ...    |       rec NAME VALUE ...
end
rows NAME SET int|ms [track]    |   rows NAME SET record POOL [track]
    ORDINAL [GUARD ...] -> VALUE
end
tree NAME SET int|ms [track]    |   tree NAME SET record POOL [track]
    (nodes)
end
table NAME int|ms [by SET FEATURE [FEATURE]]
    cols KEY ...
    row KEY VALUE ...
end
form NAME NARGS
    (steps)
end
check OUTPUT INPUT=VALUE ... -> ANSWER [@ENTRY]
```

- **`vocab` / `special`:** Declares categorical domains (`sound phoneme class place bool stress pos onset juncture code pause carry`: `clarus_feat_domain`). `sound` and `phoneme` vocabularies must match the language's inventory in total; `code:COLUMN` vocabularies must match declared codes. `special` registers out-of-inventory sentinel symbols (such as edge/none markers) exempt from totality checks.
- **`uses`:** Declares each feature read by name, set (`realise local dur pause pitch`), kind (`int`/`cat`), and vocabulary. `clarus-datac` resolves each name against `src/model/feat_schema.c`.
- **`set`:** Named categorical subsets used by `in` tests.
- Every declared feature, set, shape, and record must be used; every output name must be unique.

### 5.2 Shapes, time forms, and pools

Time forms specify point timestamps in milliseconds relative to segment/syllable anchors (`clarus_anchor`, `src/pack/clm.h`):

```text
A
A+N   A-N
A>B@NUM/DEN
A>B@NUM/DEN+N
```

`DEN` is `1..100` and `NUM` is `0..DEN`. Supported anchors (`clarus_feat_anchors`): `S A F R B M PA NA NF NB N2A N2B N3A YNA YS YB NUS NUA NUB WS WB HS`. A `shape` holds at most `8` (`CLARUS_CLM_SHAPE_MAX`) time forms. `shaped` pools pair a shape name with integer values; `plain` pools hold integer/vocabulary tuples. All row values fit in `int16_t`, and identical rows are deduplicated across pools.

### 5.3 Ordered rows and historical imports

Fixture packs can combine a diagnostic map with literal answers. For example, with integer feature `duration` in set `local` the first matching row gives the result and diagnostic entry.

```text
rows lead local ms
    0 duration<40 -> 20
    1 duration<60 -> 30
    2 -> 40
end
```

A guard can be `feature@set`, `feature=value` or `feature<limit`. Each row adds guards to the active prefix. After a result, drop the last guard before reading the next row. An empty prefix with no added guards supplies the final fallback. Language layouts use `map` for numbering and keep answers in separate rule files. Run `python3 tools/dev/layout.py --check-entries` to validate diagnostic numbering, or `python3 tools/dev/rule_view.py eses AH --entry 122` to inspect one answer.

The host compiler can still read a historical `tree` block. It checks the input order and writes only ordered rows. Both the release audit and synthesis reject imported outputs.

Pre-order binary decision trees over one feature set:

```text
[DEPTH] ? FEATURE in SET
[DEPTH] ? FEATURE < NUMBER
[DEPTH] ? FEATURE is VALUE
[DEPTH] = VALUE
```

Three equivalent depth notations are accepted (all nodes after the root must agree on one style): `|` bar tokens per level, `|N` integer depth prefix (most compact for deep trees), or omitted depth. Leaf entries are numbered `0, 1, ...` in pre-order. `ms` trees forbid negative leaves; `track` trees must be named after one of the 28 driven frame parameters.

### 5.4 Tables

1D or 2D integer lookup tables (`cols` required for 2D). `by SET FEATURE [FEATURE]` exposes a table as a stage output keyed by feature vector; otherwise only `form` steps can look it up. Cell entry indices follow `r * ncol + c` in ascending numeric key order.

### 5.5 Forms

Integer expressions of `0..8` inputs (`$0..$7`) and `1..8` sequential steps over accumulator `x` (initialized to `$0`, or `0` if `NARGS == 0`):

| Step | Semantics |
|---|---|
| `scale P Q` | `x = trunc(x * P / Q)` |
| `add P` | `x = x + P` |
| `clamp LO HI` | `x = max(LO, min(HI, x))` |
| `select A B C D` | `x = (A < B) ? C : D` |
| `lookup TABLE K [K2]` | `x = TABLE[K]` or `TABLE[K, K2]` |
| `dscale P K` | `x = round_half_away_from_zero(x * P / 10^K)` (`0 <= K <= 9`) |

Operands may be integer literals, `x`, `$N`, `-x`, or `-$N`.

### 5.6 Check lines

```text
check OUTPUT FEATURE=VALUE ... -> ANSWER [@ENTRY]
check OUTPUT $0=NUMBER ... -> ANSWER
```

`clarus-datac` verifies every `check` line through the C evaluator (`src/pack/clm.c`) at compile time and embeds the check vectors into the compiled `.clm` blob; `zig build test` (`tests/unit/t_feat_packs.c`) re-runs `clarus_clm_selfcheck` across every embedded language pack.

### 5.7 Entries and 5.8 Evaluation

- **Entry counts:** Tree leaves plus distinct referenced pool records; table cells; form steps.
- **Evaluation:** Exact 64-bit intermediate / 32-bit checked integer arithmetic. Time forms compute `a + trunc(NUM * (b - a) / DEN) + N`; unset anchors yield `CLARUS_E_STATE` and out-of-range values yield `CLARUS_E_LIMIT`.

### 5.9 Compiled `.clm` layout

The header in `src/pack/clm_int.h` contains `magic` (`"CLMB"`), `format`,
`size`, the `bound` feature hash and one `(offset, count)` pair per
table. The tables follow on four-byte boundaries. `clarus-datac`
first selects format 12 if a larger guard dictionary and six-byte masks
both save space and the record pool fits 16-bit offsets. Format 11
keeps wide offsets for larger pools or sections without records.
It uses format 10 for full-width masks,
format 9 when the smaller dictionary, direct masks, page index and
local answer lists fit and save space. It uses format 8 for literal
answers, format 7 for a wider index, format 6
for general sets, format 5 for rows without a dictionary and format 3
for the rest. If sharing check inputs saves space, it upgrades format 8
to 14 and format 12 to 13. A format 11 section without records also
qualifies for 13. Host tools can read all fifteen formats. Synthesis omits
the legacy branch decoder. Byte 7 of an ordered output descriptor is zero
for normal rows, 2 for test answers and 3 for historical text imports.
Only the host can use the latter two. The release audit rejects both
and rejects all binary trees, including previously fused programs.

| Format | Header | Tables | Instructions |
|---|---|---|---|
| 1 | 128 bytes | 14 (0–13) | `NODE` holds 12-byte `clm_node`s; a leaf's `no` is its number among the tree's leaves |
| 2 | 128 bytes | 14 (0–13) | `NODE` holds bytecode (`clm_v2_decode_node`): variable-length tests whose jump gives the size of the "yes" subtree, and leaves of 1–5 bytes. `SET` is `clm_set_v2` (loose values follow the bit words in `BITS`); `CHECK` is a byte stream. A leaf's number is found by counting the leaves of every subtree the walk passes over, so it costs the size of the tree |
| 3 | 136 bytes | 15 (0–14) | Format 2, plus table 14, `YES` |
| 4 | 136 bytes | 15 (0–14) | Format 3 with bytecode checkpoints in `YES` |
| 5 | 136 bytes | 15 (0–14) | Ordered conditions and results in `NODE`, with a block index in `YES` |
| 6 | 136 bytes | 15 (0–14) | Format 5 with 32 one-byte guard codes and a dictionary at the end of `INT` |
| 7 | 136 bytes | 15 (0–14) | Format 6 with eight bytes per categorical mask in `SET` and an empty `BITS` table |
| 8 | 136 bytes | 15 (0–14) | Format 7 with page-relative block positions and two words per block in `YES` |
| 9 | 136 bytes | 15 (0–14) | Format 8 with local answer IDs and signed values in `BITS` |
| 10 | 136 bytes | 15 (0–14) | Format 9 with local feature slots and 104 one-byte guards |
| 11 | 136 bytes | 15 (0–14) | Format 10 with six-byte sets and high category slots in `INT` |
| 12 | 136 bytes | 15 (0–14) | Format 11 with 16-bit record offsets |
| 13 | 136 bytes | 15 (0–14) | Format 12 with shared check inputs |
| 14 | 136 bytes | 15 (0–14) | Format 8 with shared check inputs |
| 15 | 136 bytes | 15 (0–14) | Format 13 with a section-specific number of bits per set |

Only formats 13, 14 and 15 admit additional flags in the format
word. Bit 8 (`0x100`) indexes guards using instruction number plus
prefix length. Bit 9 (`0x200`) selects compact time forms and shape ends
independently. Bit 10 (`0x400`) packs ordered rows into bit streams.
It requires bit 8 and format 13 or 15. Bit 11 (`0x800`) selects
adaptive answer tables. Bit 12 (`0x1000`) selects variable-length
guard prefixes. Both require bit 10. No other flags are defined.

For format 3 and 4 branch programs (integer type 1 and record type 2),
byte 7 of the 20-byte output descriptor records whether the compiler
[fused a rule program with its diagnostic map](LAYOUTS.md#fusing-rule-answers-with-diagnostic-maps).
The old compiler wrote 1 for a fused output and zero otherwise. The
marker is for auditing. It changes neither the instruction format
nor the evaluator. The diagnostic map supplies the tests and ordinal
positions. The rules supply the results.

**Ordered rows (formats 5–15).** Output types 16 and 17 return an integer and
a pooled record respectively. For either type `a` gives the byte offset
unless bit 10 is set, `b` the starting instruction number and `c` the
number of rows. These
outputs occupy `NODE` consecutively in output order. Each starts with an
empty list of conditions. Read zero or more guards and an answer. The first
answer whose conditions all hold wins. Each non-final answer removes the
last condition before the next row extends the list. Only the last row
can have no conditions. There are exactly `2*c - 1` instructions.

For example, the stream `A B 90 C 80 70 60` means these four rows.

| Entry | Required conditions | Answer |
|---:|---|---:|
| 0 | A and B | 90 |
| 1 | A and C | 80 |
| 2 | A | 70 |
| 3 | always | 60 |

In formats 5–9 and 14 an ordinary guard starts with `1kkfffff`. Values 0, 1 and 2 of `kk` test membership,
strict upper bound and equality. Feature 31 introduces a full feature byte.
The unsigned LEB128 operand is a set ID or a zigzag-encoded signed integer.
Answers use format 2 literals in formats 5–8 and 14 and local IDs in formats 9–13 and 15.
There are no jump operands.
Before reading a winning answer, subtract the active condition count from
the number of instructions already consumed in this output and divide by
two to obtain the entry number.

**Guard dictionary (formats 6–9).** Bytes `0xe0` through `0xff` each encode
one complete condition. The low five bits index the last 32 words of
`INT`. Each word holds a feature byte, an operation byte (1 for membership,
2 for strict upper bound, 3 for equality) and a little-endian 16-bit
operand. This is a set ID in 0–126 or a signed integer in −63–63.
For example, the word `07 02 fd ff` tests whether feature 7 is below −3.
It replaces the ordinary instruction `a7 05`. Dictionary entries cannot
refer to other entries.

The compiler counts bytes saved by each candidate, one for each ordinary
two-byte instruction and two for each three-byte instruction. It selects
the 32 largest savings, breaking ties by operation, feature and encoded
operand. It numbers the winners in that same key order. It retains
format 5 if there are fewer than 32 candidates or the total saving is
at most the dictionary's 128 bytes. Only byte offsets change. The
instruction numbers, block membership and diagnostic entries stay fixed.

**Local features (formats 10–13 and 15).** The final 110 words of `INT` hold
three eight-byte feature maps followed by 104 guard words in the same
layout as format 6. Tags `0x98` through `0xff` select those guards in order.
Tags `0x80` through `0x97` form groups of eight for membership, strict
upper bound and equality respectively. The low three bits select a
feature from that operator's map. Slot 7 instead reads a full feature
byte from the instruction. An unsigned LEB128 operand follows as before.

The compiler sets aside the 104 most frequent eligible comparisons
and selects up to seven features per operator from the rest. It then
ranks all eligible comparisons by the bytes saved with this assignment,
including the cost of a feature escape. For formats 10–13 and 15 it assigns
the winners by feature, then operator, then encoded operand. This
keeps related opcodes close in the compressed stream. The reader
uses the recorded dictionary order. It retains format 9 if the new
instructions save at most 312 bytes, the extra cost of the maps and
dictionary. The set order, comparison order and entry numbers stay fixed.

**Direct masks (formats 7–10).** One set occupies two little-endian 32-bit
words, low word first. Bits 0 through 58 represent the corresponding
nonnegative integers. In order, bits 59 through 63 represent −2, −1,
65533, 65534 and 65535. Other signed inputs always miss. For example,
the value 63 does not match bit 63. Set IDs, instruction bytes and
diagnostic positions stay unchanged. The compiler retains the general
set representation for the entire section if any set needs another
value. The `BITS` table must be empty in formats 7 and 8.

**Shared check inputs (formats 13–15).** An empty `CHECK` contains
no vectors. Otherwise it starts with the positive number of checks.
All integers use unsigned LEB128 except the feature positions, which
are single bytes. Each check starts with the output index shifted
left two bits, with two flags in the low bits.

* Bit 0 reuses the preceding feature list. It must be clear on the
  first check. When clear, read the number of inputs (0–256), then
  one position per input. Form arguments use consecutive positions
  starting at zero.
* Bit 1 reuses earlier values. When clear, read one integer per
  position. When set, read a positive byte distance back from the
  start of this check and read the integers there. The entire run
  must precede the current check. References always read literal
  integers and cannot chain.
* Decode input values by swapping codes 127 and 131070, then applying
  inverse zigzag. This gives the common missing value 65535 a one-byte
  encoding and preserves the full signed range, including −64.
* The expected answer uses ordinary zigzag. The final integer is the
  expected diagnostic entry plus one, or zero if unspecified.

**Record offsets (formats 12, 13 and 15).** Each entry of `RECOFF` holds an
unsigned 16-bit position in `RECVAL`, counted in signed 16-bit values.
Other formats use 32-bit positions. The first is zero. The last is
the total value count, at most 65,535 in formats 12, 13 and 15. Adjacent equal
offsets indicate an empty record. The count excludes alignment bytes.
The bundle continues to store unsigned differences between offsets.

**Compact time forms (bit 9).** Each little-endian 16-bit `TFORM`
entry holds `24*a + b` in the high nine bits and a position in the
low seven. The two anchor numbers retain their order.

* Equal anchors give the single anchor with a millisecond offset of
  `position - 64` and fraction `0/1`.
* Distinct anchors with positions 1 through 100 give the exact
  fraction `position/100` with zero offset. Position zero is invalid.
* For positions 101 through 127 divide `position - 101` by three.
  The quotient selects one of `1/2 1/3 2/3 1/4 3/4 1/5 2/5 3/5 4/5`,
  counting from zero. The remainder minus one is the offset in ms.

The compiler checks all five decoded fields against the source form
and keeps full-width tables if any form needs another representation.
Each little-endian 16-bit `SHAPE` entry gives an exclusive end in
`TFORM`. Starts follow the preceding end, beginning at zero. Empty
shapes repeat the preceding end. The final end equals the form count.
The family filter stores one byte per shape with the number of forms
from zero through eight. If the shape table is absent, every form is
itself a shape at the same index.

**Six-byte masks (formats 11–13).** Keep bits 0–31 of every set unchanged.
From the upper 32 positions in the full mask, take those that occur in
any set, in increasing order. Give them positions from 32 to 47 in a
little-endian six-byte mask. A 32-byte map just before the feature slots
in `INT` stores the new position or 255 for an unused category. The
compiler can use this layout for more than 16 sets with up to 16
active upper bits. Only the complete table has alignment
padding. The mask at index `i` starts at byte `6*i` in `SET`.

**Packed masks (format 15).** The low 26 bits of the `SET` count give
the number of masks. The high six bits give the width in bits. Both
must be positive. The 64 bytes immediately before the feature slots
in `INT` map the full category space from format 7 to bit positions.
Each position from zero through `width - 1` occurs exactly once.
A byte of 255 marks an unused category. A mapped category at
position `j` in set `i` occupies bit `i * width + j` in `SET`, low
bit first. Unused high bits of the final byte must be zero. The
largest possible bit offset fits in an unsigned 32-bit integer.

**Local answers (formats 9–13 and 15).** Divide the instruction stream into groups
of 1,024 guards and answers, without resetting at output boundaries. A
tag below 124 is a local answer ID. Tags 124–127 take a second byte. The
ID is then `124 + (tag - 124) * 256 + second`. Equal values in a group
share an ID, assigned in order of first use. Both integers and record
numbers must fit a signed 16-bit value.

For `g` groups, `BITS` starts with `g + 1` little-endian 32-bit offsets,
followed by the lists of signed 16-bit values. Offsets count halfwords
from the start of `BITS`. The first is `2 * (g + 1)`. The last points
just past the last value, before any alignment padding. Each list has
1 to 1,024 values. Opening checks the directory, every ID and the
resolved value for the output type.

**Bit-packed rows (bit 10).** Each section can use the byte layout
above or pack the same comparisons and local answer IDs into three
streams. `NODE` starts with three little-endian 32-bit counts giving
the instruction count, guard bit count and answer bit count. The next
eight bytes per group of 1,024 instructions describe the answer IDs
and membership operands in the group.

| Field | Bytes | Meaning |
|---|---:|---|
| bias | 4 | First answer bit position minus the group's starting global answer rank times the width, modulo 2³² |
| first_set | 2 | Next new mask ID at the group's start, initially 127 |
| width | 1 | Low bits per answer. Without bit 11 this is the bit length of the highest local ID |
| extra | 1 | High bits per exceptional answer with bit 11 set, zero otherwise |

The streams follow in order. Each starts on a byte boundary, with low
bits first and zero high padding. Four final zero bytes allow a word
load at the last bit. All four bytes count towards the length of `NODE`.

1. One bit per instruction, set for a guard and clear for an answer.
2. Without bit 12, one seven-bit tag per guard (the original byte
   less 128), followed by its operand where needed. With bit 12 use
   the prefix table below. A literal feature follows the operand in
   seven bits if this is an ordinary guard with feature slot 7.
3. One code per answer using the group's width. Without bit 11 this
   is a local ID and `BITS` keeps the same lists as for bytecode.

| Original tag | Operand, first bit to last |
|---|---|
| 128–135 | `0` and a six-bit ID, `10` and a seven-bit offset from `first_set`, or `11` and a fifteen-bit ID |
| 136–143 | `0` and a nine-bit zigzag threshold or `1` and a seventeen-bit zigzag threshold |
| 144–151 | Seven-bit zigzag equality value |
| 152–255 | None, the dictionary contains the whole comparison |

The low 24 bits of output field `a` locate its first guard bit. Its high
eight bits count previous ordered outputs. At instruction `i` with
`d` active conditions each finished output accounts for one extra
answer, so the global answer rank is `(i - d + (a >> 24)) / 2`.
Read the ID at `bias + rank * width` modulo 2³². A lookup needs only
the winning answer's ID. The compiler retains bytecode if any field
or index overflows or if packing fails to reduce the combined size.

**Guard prefixes (bit 12).** A 512-byte table between the group
descriptors and the three streams decodes the next eight guard bits.
Each of the 256 little-endian 16-bit cells contains a symbol in the
low eight bits, prefix length minus one in the next three bits and
total guard width minus one in the high five bits. Only the prefix
length counts towards the symbol. All entries with the same low
prefix bits are equal. The total width lets a failed comparison skip
guards without decoding their arguments.

Symbols 0–103 select a whole comparison from the existing dictionary.
The rest use `104 + 8 * range + slot`. Slot 7 still adds a seven-bit
feature after the operand. The other slots select the original feature
for that operator. Read operand bits low first.

| Range | Operator | Operand bits | Decoded value |
|---:|---|---:|---|
| 0 | Membership | 4 | Set ID |
| 1 | Membership | 6 | Set ID |
| 2 | Membership | 6 | `first_set` plus operand |
| 3 | Membership | 6 | `first_set` plus 64 plus operand |
| 4 | Membership | 10 | Set ID |
| 5 | Membership | 15 | Set ID |
| 6 | Strict upper bound | 4 | Threshold |
| 7 | Strict upper bound | 7 | Threshold |
| 8 | Strict upper bound | 10 | Threshold |
| 9 | Strict upper bound | 17 | Zigzag-decoded threshold |
| 10 | Equality | 5 | Operand |
| 11 | Equality | 4 | 32 plus operand |
| 12 | Equality | 7 | Zigzag-decoded operand |

The compiler chooses the first applicable range, counts symbols
and uses package-merge to limit prefix lengths to eight bits. Assign
canonical codes in increasing order of length and then symbol. For
each code, reverse the bits of its unsigned byte position starting
at zero, then advance the position by `256 >> length`. The final
position must be 256. The reader verifies the order, widths and
replicated entries before evaluating any output. The compiler counts
the full table when comparing against uniform tags.

**Adaptive answer tables (bit 11).** The compiler and family decoder
choose a layout for each group of 1,024 instructions. The family
filter still sends the actual signed values in order. With `g` groups,
`BITS` starts with `g + 1` little-endian 32-bit byte offsets. The first
is `4 * (g + 1)`. The last is the end of the last group, before four
zero bytes and zero padding to a word boundary. Groups are consecutive
and can begin at any byte. Each starts with the following fields.

| Field | Bytes | Meaning |
|---|---:|---|
| base | 2 | Smallest signed answer in the group |
| rank | 2 | Number of preceding answers modulo 65,536 |
| count | 2 | Number of table entries, zero for direct deltas |
| bits | 1 | Bit length of the largest answer minus the base |
| blocks | 1 | Number of exception masks, zero for uniform widths |

Read the low bits from `NODE` at the position given by the group's
bias and width. A table of `count` deltas follows the header in `BITS`,
each using `bits` low bits first. Tables list values by descending
frequency, breaking ties by first use. With no masks, the low bits
either index this table or give the delta directly if the table is
empty. Add the base to the delta to recover the signed answer.

For groups with exceptions, the first `2^width` table entries need
only the low bits. The table ends on a byte boundary. One ten-byte
block per 64 answers follows. Each contains the number of earlier
exceptions as a 16-bit integer, then a 64-bit mask with bit zero
for the first answer. A set bit marks an exception. Its position in
the final stream equals the block's exception count plus the number
of earlier set bits in this mask. Read `extra` high bits at that
position and append them above the low bits. If the table has
exactly `2^width` entries, the resulting number is a literal delta.
Otherwise add `2^width` to it and look up that table entry. Unused
bits at the end of each stream and mask are zero.

The writer compares the exact cost of direct deltas, a complete
table and every viable common width for exceptions with table indices
or literal deltas. Ties keep the earlier choice. Selection includes
the directory, masks, table, high bits, padding and primary stream.
If the section would grow, it retains the uniform local IDs.

The rule build extends formats 3 through 15 with output type 5
(`CLM_O_FIXED`). Its `a` field holds a signed 32-bit value,
`b` is zero and `c` is one. The output retains its feature set and unit. Durations must be nonnegative.
It returns entry zero without reading a feature and occupies no space
in `NODE` or `YES`. Host tools and rule-enabled engines read this type.
Older readers reject it.

Output type 6 (`CLM_O_GUARD`) selects one of two unsigned byte values.
Fields `a` and `b` select the starting word and length in `INT`, and
`c` counts diagnostic entries. The first word contains four bytes in
order, the matching result, fallback result, condition count and total
test count. Each count is in 1..4 and the total covers all conditions.
Each test occupies a word with an 8-bit feature index, an 8-bit opcode
and a little-endian 16-bit operand. Opcode 1 tests membership in an
unsigned set index. Opcodes 2, 3 and 4 compare against a signed integer
using less than, equality and inequality respectively.

Speech returns the fallback at the first failed condition and the
matching result when all conditions pass. Inspection evaluates all
tests, including any additional diagnostic tests. Test zero supplies
the low bit of a truth mask. That mask indexes the byte table following
the tests, one entry number per combination, padded to a whole word.
The loader checks the span, operands, feature bindings and all entry
numbers. The [vowel rules](RULES.md#vowel-reductions) use this layout.

Output type 7 (`CLM_O_MATCH`) runs [ordered accent programs](ACCENTS.md).
The output references a pooled program by record number in `a`, with
its byte count in `b` and a single diagnostic entry.

Output type 8 (`CLM_O_SELECT`) selects a record for [held levels and voice adjustments](ADJUSTMENTS.md).
Output type 9 (`CLM_O_LENGTH`) returns a [pause length](PAUSES.md)
or [consonant release](RULES.md#consonant-releases) directly.
It requires the millisecond unit and the clause stream layout. For
transitions and releases, the returned integer includes the model's
`units-per-ms` factor. Earlier readers reject this type.

Output type 10 (`CLM_O_FLAG`) returns zero or one for
[transition decisions](RULES.md#transition-decisions) and
[pitch ownership](RULES.md#pitch-ownership). The `split` and pitch outputs
retain their integer unit. The `lead.target` output retains its historical
millisecond unit even though its result is a flag. All require the
clause stream layout. Pitch outputs `d-o`, `d-n` and `d-nl` select the
current syllable with zero and the preceding syllable with one.

Output type 11 (`CLM_O_COUNT`) returns the [pitch target count](COUNTS.md)
as an integer from 0 to 8. Output type 12 (`CLM_O_PLACE`) selects a
record. In the local feature set, a [glottal source record](GLOTTAL.md)
gives a shape followed by zero to four levels in point order. A
[frication band record](FRICATION.md) has the same layout with up to
five levels. The [overall noise level](NOISE.md) allows up to six.
A burst has four points including both sides of the release.
A [spectral tilt record](TILT.md) allows up to eight levels.
A reset preserves both points at each shared interval boundary.
[Voicing and aspiration records](EXCITATION.md) have up to eight
levels each. Relative drops and pulses are expanded at compile time.
The shape has one time form per level. In the pitch feature set, the first
value in a [pitch time record](PLACEMENT.md) identifies a shape
with one time form. The second selects its reference
segment, with zero for the nucleus anchor, one for the syllable's first
segment and two for the preceding segment. Output type 13 (`CLM_O_HEIGHT`)
returns a [signed pitch height](HEIGHTS.md). Output type 14 (`CLM_O_BAND`)
combines two choices to select a [frequency record](BANDS.md).
Output type 15 (`CLM_O_DURATION`) returns a [duration](RHYTHM.md)
in integer ticks, with `MS` as its declared unit.
Types 11 through 15 allow
test opcode 5. It compares a signed 32-bit feature with an unsigned threshold from
32768 through 65535 using strict less than. Earlier readers reject
these types.

Types 8 through 15 share a header and test representation.
The start and length in `INT` words are `a` and `b`. Field `c` counts
diagnostic entries. Four header bytes give the synthesis test count,
total test count, rule count and diagnostic clause count. Test words
use the layout of type 6.

The writer puts the synthesis tests first, then any additional tests
needed for diagnostics. A synthesis program and a list of diagnostic
clauses follow the test words.
When the rule count byte is nonzero, the first two header bytes
select the operand layout.

| First byte | Total tests | Synthesis tests | Layout |
|---|---|---|---|
| 128–255 | 0–128 | Low seven bits | Narrow |
| 0 | 128 | 128 | Wide |
| 0–255 | 129–255 | First byte | Wide |
| 0–16 | 0–16 | First byte | Legacy mask |

The synthesis count cannot exceed the total. The special pair
`(0,128)` leaves the earlier encoding `(128,128)` available for
zero synthesis tests and 128 diagnostic tests. Earlier readers reject
wide programs.

A zero rule count byte introduces an extended program. A second
header word supplies the high byte of the synthesis test count,
the high byte of the total test count, then the 16-bit rule count.
The first word's first two bytes hold the corresponding low bytes.
Both counts are plain integers here. There are 1 to 65535 rules
and at most 32768 tests. At least one of the rule count and total
test count must exceed 255. Readers that only support one header
word reject the zero rule count.

For 1 through 255 diagnostic entries, the header count must equal
`c`. For 256 through 65535 entries, the header count must be zero
and `c` supplies the count. Type 15 also uses this convention for
larger counts up to the smaller of the byte length of the program and
2,147,483,647. Each diagnostic step consumes at least one byte.
The loader checks that exactly this many
clauses fit and that the last is unconditional. Earlier readers reject
the zero count.

Types 11 through 13 and 15 use one block program in place of synthesis clauses.
Type 14 starts with a table after the test words. The low 16 bits of
the first word give the number of frequency rules. A nonzero high
half gives the row count of a three-column table. A zero high half
introduces a second word with the row count in its low 16 bits and
the column count in its high 16 bits. Both dimensions are positive.
One word per cell gives a record index, in row-major order. Each
record holds a shape index and zero to two values. Omissions on F1 through F4
use an empty shape. On F1 through F5, the two points can have different
values, and the two time anchors can coincide. The compiler
limits the product of the dimensions to 98,304 cells.

Two block programs follow. The first returns a zero-based row,
the second a zero-based column. Both use the type 12 instruction tags.
The compiler numbers distinct frequency choices and distinct placements
in order of appearance. A fixed placement on a frequency yields the
same record in every column of that row. The original three-column
encoding used columns for `point`, `release` and `end` in that order.
The record itself determines the shape in both encodings. The rule
count in the header is the sum of their return counts. The programs
share the predicate dictionary and have a single diagnostic stream.

Each block program has its own length prefix. The
first unsigned LEB128 number gives its byte length, excluding the length
itself. Read each instruction as an unsigned LEB128 number.

- In type 11, values 0 through 8 return that many targets. For a value
  of 9 or more, subtract 9 to get the test operand.
- In type 12, an even value returns a record and an odd value introduces
  a test. Shift right by one to get the record number or test operand.
- Type 13 uses the same tag. For a return, shift right by one and
  decode the result with zigzag. Zero gives 0, odd numbers give
  −1, −2 and so on, and positive even numbers give 1, 2 and so on.
  The shifted value must be at most 65534. A tonal frame interprets
  the resulting integer as a pair of pitch inputs. The compiler resolves
  [Mandarin contour defaults and local steps](HEIGHTS.md#writing-a-contour)
  and [pitch curves](HEIGHTS.md#writing-a-curve) into the same pair
  as a literal `tone` rule.
- Type 15 uses the same tag. For a return, shift right by one to get
  a duration in ticks from 0 to 2,147,483,647.
- Bit zero of the test operand negates the predicate. The remaining
  bits index the synthesis tests. The next unsigned LEB128 number gives
  the byte length of a nonempty block starting immediately after this
  length. Enter the block on success or skip it on failure. A block can
  fall through to the next test or return.
- Each return ends its innermost block and counts as one rule in source
  order. The final instruction must be an unconditional return outside
  all blocks.

The compiler emits one block per shared prefix of consecutive rules.
The loader checks the rule count, instruction boundaries and nesting
to a depth of 128. It uses a bounded scratch buffer.
Execution only moves forward and uses no block stack. Diagnostic
clauses begin immediately after the program with an empty prefix.

For types 12 through 15 the compiler can renumber synthesis tests
without changing rule order or diagnostic entry numbers. In programs
with more than 32 synthesis tests it counts references in the emitted
blocks and diagnostics. A shared prefix contributes once per block.
The 32 most frequent tests get one-byte operands and the next 4,064
get two-byte operands. The bundle stores synthesis indices without
the two flag bits, so indices 32 through 127 still fit in one byte
there. Within the two-byte VM group, the compiler gives those 96 slots
to the tests used most often in synthesis alone. Original test order
breaks frequency ties.

Within each resulting range the compiler groups tests by feature,
comparison and argument, using final set numbers for membership tests.
Renumbering runs after rule validation and set interning. It leaves
the diagnostic-only suffix in place and rewrites both sets of
references. The reference check compares the emitted program, including
diagnostic entries, with the recorded results.
Readers need only the stored indices and do not assume any ranking.

Types 12 through 15 encode diagnostic clauses as `c - 1` operations followed by
an implicit unconditional clause. Each operation appends one positive
test to a prefix. Its unsigned LEB128 value shifted right by two gives
the test index. The low two bits give the number of clauses to emit.
When those bits are 3, add the following unsigned byte to 3. Emit the
current prefix and remove its final test once per emitted clause.
For example, starting with the empty prefix, appending A, B and C with
counts 0, 0 and 3 produces the clauses ABC, AB and A before the implicit
default. Depth must stay in 0 through 128 and end at zero.
The evaluator needs only the length of the mismatched suffix and the
number of clauses passed. Synthesis skips this stream entirely.

The other streamed outputs and diagnostics use the following clauses.

1. A synthesis clause has a length byte, its test operands and an
   unsigned LEB128 result. For type 8 this must be an existing record
   number. For type 9 the integer must fit in `0..INT32_MAX`. Type 10
   rejects any result above one.
2. A diagnostic clause omits the result. Its zero-based position
   in this list is the entry number. The list contains exactly `c` clauses.

Narrow operands use one byte per new test. The low seven bits give
the zero-based test index and the high bit negates it. Wide operands
use a full byte for each index. In a wide synthesis clause with `n`
new tests, `ceil(n / 8)` bytes immediately before the indices give
their negation bits, least significant bit first. Unused high bits
must be zero. Wide diagnostic clauses use only positive predicates
and omit these bytes.

Extended operands occupy two bytes each, low byte first. Bits 0 to
14 give the test index. Bit 15 negates a synthesis test and must
be zero in a diagnostic clause. The prefix length counts tests in
every layout, independent of the number of bytes each takes.

Length bytes 0 through 128 give the literal number of tests. For
larger bytes the low four bits give the number of initial tests reused
from the previous clause (1 through 15). Bits 4 through 6 count the
new tests that follow (0 through 7). For example, after a clause
testing A, B and C, the narrow bytes `92 05` in hexadecimal test A, B
and predicate 5. A wide synthesis clause uses `92 00 05` for the
same conditions or `92 01 05` to negate the last one. Reuse includes
each test's polarity. The prefix must fit
the preceding decoded clause and cannot cross a list boundary. The
decoded length must fit the applicable test count. A length byte
above 128 with a zero low nibble is invalid.

The evaluator remembers how many consecutive initial tests passed.
If the next clause reuses more tests than passed, it must fail too.
Otherwise evaluation starts at the new tests. The inspector reconstructs
the entire clause to display the inherited conditions. Readers predating
this extension reject programs that use prefix lengths. Rebuild the
compiler and runtime together when producing new packs.

In each list the first clause whose conditions all hold wins.
The last clause must be the only unconditional one. Zero bytes pad
the complete program to a word boundary. The loader verifies all spans,
features, operands, records, counts, final clauses and padding.

In the earlier mask layout, test zero sets bit zero. Each row
contains a 16-bit mask, 16-bit required bits and a 32-bit record number.
The first row with `(key & mask) == bits` wins. Diagnostic rows follow
with the same layout and return explicit entry numbers. Each list must
end in its only zero mask.

| # | Table | Contents |
|---|---|---|
| 0 | `USE` | Bound features (`set`, `kind`, `domain`, `pos`, `name`) |
| 1 | `OUT` | Outputs (`name`, `type`, `set`, `unit`, index spans `a/b/c`) |
| 2 | `NODE` | Ordered guards and answers in formats 5–15, pre-order tree nodes in earlier formats |
| 3 | `SET` | Direct masks in formats 7–15, bitset + loose-list descriptors in earlier formats |
| 4 | `BITS` | Local answer lists in formats 9–13 and 15, empty in 7, 8 and 14, general set payloads in earlier formats |
| 5 | `RECOFF` | Record offsets into `RECVAL`, 16 bits in formats 12, 13 and 15 and 32 bits otherwise |
| 6 | `RECVAL` | `int16_t` deduplicated record payloads |
| 7 | `SHAPE` | `(first, count)` slices into `TFORM`, or 16-bit ends with bit 9 |
| 8 | `TFORM` | `(a, b, num, den, offset)` entries, or 16-bit time codes with bit 9 |
| 9 | `STEP` | Form instructions and operands |
| 10 | `TABLE` | Lookup table descriptors and key/cell spans |
| 11 | `INT` | Loose set members, table keys/cells, check inputs, guarded results, ordered record, length, flag, pitch count, height or placement programs and the guard dictionary in formats 6–15 |
| 12 | `CHECK` | Embedded self-check vectors |
| 13 | `STR` | NUL-terminated string table |
| 14 | `YES` | One `uint32_t` per test in format 3 or per 64 bytes of `NODE` in format 4, three words per 32 instructions in formats 5–7, paged index in formats 8–15 |

**`YES` (formats 5–7).** Blocks span 32 instructions and can cross output
boundaries. Each holds a 32-bit start byte, a 32-bit mask of guards that
remain active at block end (first instruction in bit 31), an initial
prefix length and a minimum prefix length after a drop (one byte each,
255 for no drops), then a 16-bit distance to the next block with a
strictly lower minimum or to the end, capped at 65,535 blocks. A failed
guard that remains active at the end of its block rules out the rest
of that block. Skip subsequent blocks while their minimum exceeds the
matched prefix length, then scan within the destination block. A guard
that expires locally requires only a local scan. The loader checks the
entire index against the instructions. The filtered payload omits it.

**`YES` (formats 8–15 without bit 8).** A page covers 16 consecutive blocks of 32
instructions. Store all blocks first, each as two little-endian words,
then one 32-bit absolute byte offset into `NODE` per page. The first
word of a block is the same active-guard mask as in format 7. The
second packs these fields.

| Bits | Field |
|---|---|
| 0–11 | Byte offset from this page's first instruction |
| 12–16 | Prefix length at the start of the block |
| 17–21 | Minimum prefix length after a drop in this block |
| 22–31 | Skip distance as in format 7, capped at 1,023 blocks |

A page fits because even 512 seven-byte instructions take only 3,584
bytes. A block can reach a longer prefix internally. Only its initial
length and minimum must fit five bits. The compiler retains format 7
if either is too large or any block has no drop. A saturated skip can
land on another block that needs skipping. The evaluator checks the
minimum again before resuming the local scan. Page bases and blocks
are regenerated from the instructions and checked on open.

**`YES` (formats 13–15 with bit 8).** For instruction ordinal `k` and
the prefix length `d` just before the instruction, use `p = k + d`.
A guard advances `p` by two. An answer drops the last guard and
leaves `p` unchanged, except for the final answer in each output,
which advances `p` by one. The final instruction of the section has
depth zero, so the number of blocks is still the instruction count
divided by 32, rounded up.

Block `p / 32` contains at most sixteen guards. Store a little-endian
16-bit mask with bit `15 - ((p / 2) % 16)` set for each guard that is
still active at the end of the block. The following four bytes hold
the same position, prefix lengths and skip distance as above. Write
the six-byte blocks consecutively, two zero bytes if the block count
is odd, then the absolute page offsets. A page has up to 16 blocks.
The compiler tries this layout only if it saves space and every block
satisfies the existing depth and offset limits.

A skip remains inside the current output, where the low bit of `p`
equals the low bit of the output's starting ordinal `b`. When landing
in block `i` with starting depth `d`, restore the instruction ordinal
as `32 * i + (b & 1) - d`. Instruction and answer IDs retain their
original numbering. The loader reconstructs the full index even for
blocks that share several short outputs.

**Bit-packed row index (bit 10).** The instruction numbers and
prefix lengths are unchanged. Each block needs just the four bytes
holding its relative guard bit position, prefix lengths and skip
distance. Page bases follow in units of bits, one per eight blocks.
The shape stream supplies the positions of answers. A failed
comparison skips consecutive answers by counting clear bits and
advances past guards using the width determined by their first nine
bits, or eight with bit 12 set. The same minimum prefix length and skip distance allow the
reader to jump over blocks.

**`YES` (format 4).** Branch programs fill `NODE` in output order with
no gaps. For every byte position `b = 0, 64, 128, ...` less than the
length of `NODE`, take the instruction that contains byte `b`. Let `p`
be its starting offset and `r` the number of leaves before that
instruction in its own output. The word at index `b / 64` is
`(r << 4) | (b - p)`. A test occupies at most twelve bytes. The
old compiler fell back to format 3 for a model if any output has more
than 2²⁸ leaves. Older readers reject format 4.

The evaluator walks to a leaf without consulting the index. When a
caller requests the entry number it starts at the checkpoint for
the leaf's block, or at the root with rank zero if that root lies
in the same block as the leaf. Counting leaves up to the selected
instruction takes a scan of at most 74 bytes. It never crosses into
another output. The bundle filter omits the index. Its decoder
tracks pending children to recognise each new root and rebuilds the
words as it emits instructions. The model reader checks every word
and requires exactly `ceil(NODE.n / 64)` words.

**`YES` (format 3).** Every test has two branches, so a tree of `L` leaves has `L - 1` tests. Numbered `0..L-2` in pre-order, the tests of the "yes" subtree of test `k` are `k+1 .. k+y[k]-1` and its "no" subtree begins at test `k + y[k]`. A walk that keeps the test number `k` and the number `r` of the first leaf below it (0 at the root) goes to `k + 1` on yes and to `k + y[k]`, with `r += y[k]`, on no; at the leaf, `r` is the leaf's number, in time proportional to the depth. The runs of the trees follow each other in the order of their outputs in `OUT`, so the run of a tree output starts at the sum of `c - 1` (`c`, the leaf count) over the tree outputs before it, and `YES` holds exactly the sum over all of them. `clarus_clm_open` checks every count against its tree. The bundle's `CLM2` pre-filter does not store `YES`: the decoder rebuilds it from the node stream, and the encoder keeps the filter only where the round trip gives the same bytes.

**Feature binding hash (`bound` / directory `schema`):** 32-bit FNV-1a chained over `USE` (`set`, low/high `pos`, `kind`, `domain`, and NUL-terminated `name`). `clarus_clm_open` validates every internal table, index, forward tree jump, and feature binding once on open so evaluation is guaranteed total and memory-safe.

*Tested by* `tests/unit/t_clm_eval.c`, `t_clm_open.c`, and `tests/vectors/pack/t_model.zig`.

## 6. `clarus-datac`

```text
clarus-datac [options] -o OUT FILE...
clarus-datac [options] --embed SYMBOL -o OUT.c FILE...
clarus-datac [options] --check [--against PACK] FILE...
clarus-datac --audit-rules PACK
clarus-datac --list-groups FILE...
clarus-datac --bundle [--rules] -o OUT.c [TAG=PACK...]
clarus-datac [options] --dump PACK [--as KIND[:NAME]]
clarus-datac [options] --explain MODEL/OUTPUT (--pack PACK [--symbols] | FILE...) NAME=VALUE...
clarus-datac [options] --eval MODEL (--pack PACK [--symbols] | [--preview] FILE...)   < queries
clarus-datac --kinds
```

`--list-groups` compiles the given source files and writes a tab-separated
row for each [shared sound group](GROUPS.md). The first field is the
group name. The remaining fields are the inventory sounds in ID order,
using `pause` for silence. Supply the inventory, mouth shapes, features
and groups. Local lists belong to individual files and are omitted.
For example, the following lists the French groups.

```sh
cd lang/frfr/data
../../../zig-out/host/clarus-datac --root ../../.. --list-groups phones.tsv mouth.tsv phones-features.tsv groups.rules
```

When evaluating source files, `--eval` uses the verifier's answer for
each diagnostic entry if the answer is constant throughout that entry.
If an edit splits an entry, the compiler keeps the source decisions
needed to return the right value for each input. Use `--explain` on
the sources to see the winning clauses and their line numbers.

`--preview` works only with `--eval` on source files. It reports
unreachable selector clauses as warnings so that [group edits](GROUPS.md)
can be inspected before resolving them. Syntax, binding and diagnostic
checks still apply. The option cannot write a pack or verify a migration.

`--check` verifies rules against the [regression data](../tests/expected/README.md).
For timing, pitch or targets, supply both the layout and its matching
answer sheet. A layout alone has no expected results. A focused check
can supply just the rules being edited alongside these two files.
Any unbound outputs get test answers and a marker in their descriptors.
The segment comparison uses context masks and complete records. The
voice comparison uses the original formulas.

Add `--against PACK` to compare the verified program sections with a
separate build. This compares schema, count, size and payload for each
supplied `rules/seg`, `model/timing`, `model/pitch`, `model/targets` and
`model/voice` section. The pack may contain additional sections.
Its source manifest may differ.

`--fuse-rules` applies to `-o` and `--check`. Use the same switch on
both sides of a comparison with `--against`. The check path verifies
the answers before comparing the compiled sections.

`--audit-rules` verifies the pack and opens each `model/` section.
The rule total includes fixed settings, programmable outputs and fused
maps. For each stage with [fused maps](LAYOUTS.md#where-trees-still-run)
it reports their count, row guards, uncompressed instruction bytes and
largest output. These bytes exclude indexes, sets and pooled records.
The audit rejects all binary trees, historical text imports, test answers,
invalid models and packs without model rule outputs. It excludes tables,
formulas and the separate segment VM from the count. It examines only
the sections present. Use `--check` to compare their behavior with the
recorded answers.

When querying a compiled pack with `--symbols`, `--eval` and `--explain` accept inventory
sound and phoneme names on features of those domains. Numeric IDs take
priority in pack queries. Supplying the source files also enables source
locations and the complete feature vocabularies.

Options:
- `--schema FILE` — Substitute a custom feature list (`SET NAME int` or `SET NAME cat DOMAIN`, one per line, `#` comments) in place of the compiled-in schema.
- `--root DIR` — Base directory for resolving `notices/` (default `.`).
- `--rules` — With `--bundle`, print the reconstruction rules and exception counts to standard output.

Exit status: `0` success, `1` validation/pack error (`clarus-datac: PATH:LINE: message`), `2` CLI usage error, `3` out of memory.

Compilation starts with `language`, `charset` and `inventory`, then reads
`features` and `mouth`. The table phase includes `presets`, `codes`, `table`
and `groups`. Timing, pitch and acoustic rules compile in the `setup`
phase, before `dict`, `lexicon` and `lts`. The final phase handles
`segments`, `layout` and `model`. The compiler writes sections in sorted
name order and appends `manifest`. `clarus-datac` compiles `src/model/feat_schema.c`, `src/pack/pack.c`, and `src/pack/clm.c` directly so schema binding and model evaluation match the runtime library identically.

## 7. Adding a data back end

Each data kind is implemented in `tools/datac/kind_<name>.c`, defining `const clarus_datac_kind clarus_datac_kind_<name>` (`tools/datac/datac.h`). `build.zig` discovers `kind_*.c` automatically at build time to populate `datac_kinds.inc` (`tests/vectors/pack/t_backend.zig` verifies dynamic discovery).

## 8. Format versions

Text headers use `#: clarus-data 1`. Pack headers use `CLARUS_PACK_FORMAT`
(1) and core section structs in `src/pack/schema.h` use `CLARUS_PK_LAYOUT`
(1). Compiled models use `CLARUS_CLM_FORMAT` (3), `CLARUS_CLM_FORMAT_ROWS`
(5), `CLARUS_CLM_FORMAT_SHORT` (6), `CLARUS_CLM_FORMAT_MASKS` (7),
`CLARUS_CLM_FORMAT_PAGES` (8), `CLARUS_CLM_FORMAT_ANSWERS` (9),
`CLARUS_CLM_FORMAT_DENSE` (10), `CLARUS_CLM_FORMAT_SLIM` (11) or
`CLARUS_CLM_FORMAT_OFF16` (12).
Host tools also read formats 1, 2 and 4. Packs are compiled from source text at build time.
