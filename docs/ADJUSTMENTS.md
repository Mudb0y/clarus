# Editing acoustic targets and voice adjustments

A sound has a sequence of acoustic targets. A change of voice can move
some targets and leave others alone. The German nasal adjustment is a
short example from [targets.rules](../lang/dede/data/targets.rules).
The [shared sound groups](GROUPS.md) select `G m n` by nasal class.

```text
adjust FNP FNZ
when sound=nasals voice=female -> +50Hz*2 +100Hz
when sound=nasals -> keep*2 keep
otherwise -> keep*2 keep*2
```

FNP is the nasal pole frequency and FNZ the nasal zero frequency.
For a female voice, raise both pole targets by 50 Hz and the single
zero target by 100 Hz. For other voices the same nasal has two pole
targets and one zero at the original frequencies. A different sound
keeps two points on each track.

The number of points matters even for **keep**. Clarus first computes
the usual shared voice adjustment. If the number of points on a track
differs from what the rule expects, that shared result stands. With
matching counts each point uses the rule on its original value, followed
by the shared track-specific transformations. A voice that only needs
the shared adjustments bypasses these programs altogether.

## Finding a sound in the source

If you know the phrase, [find the sound by ear](RHYTHM.md#finding-a-rule-by-ear).
Build with `zig build -Doptimize=ReleaseSmall` for this option. For
example, use `kokr F2 --text '통신합니다.' --segment 3` to inspect
the second formant of the `S` after `ng`.

### Looking up a feature or entry number

Run `zig build host -Doptimize=ReleaseSmall` once. The [source viewer](../tools/dev/rule_view.py)
uses Python 3.10 or later. List the tracks for a language with `targets`,
then use a track name to inspect an input or a diagnostic entry.

```sh
python3 tools/dev/rule_view.py jajp targets
python3 tools/dev/rule_view.py jajp A2F --entry 6
python3 tools/dev/rule_view.py enus B1 --entry 0
python3 tools/dev/rule_view.py enus AV.voice --entry 0
python3 tools/dev/rule_view.py dede FNZ.voice snd=m v_class=1
```

Every language has 27 acoustic tracks. Available voice adjustments vary by
language. A name ending in `.voice` selects an adjustment. A plain name
selects the initial targets. With `--entry`, the viewer constructs one input
for that diagnostic number from `targets.layout` and asks the compiler which
lines supplied the answer. A `>` marks each winning line. The display also
includes the enclosing conditions, sound groups and named levels they use.
Earlier alternatives can still take priority on other inputs.

For Japanese A2F, entry 6 selects `k` before `a`. The heading gives four
columns in order, `A1F A2F A5F AB`. The `open-velar` row supplies
`0dB 70dB 0dB 0dB`. Preview a softer burst in just the second column.

```sh
python3 tools/dev/rule_view.py jajp A2F --try open-velar=35dB
```

One of 18 sampled entries changes. The four successive **points on A2F**
go from `0 0 70 70` to `0 0 35 35`. The other three columns in the
source stay untouched. To keep this edit, follow the
[Japanese example](FRICATION.md#a-softer-japanese-k).

| Setting | Tracks | Example |
|---|---|---|
| Level in dB | AV, AH, TL, AF, A1F through A5F, AB | `engb AF --try hiss=60dB` |
| Open quotient and irregularity | OQ, DI | `enus OQ --try modal=48` |
| Named frequency | F1 through F5 | `fifi F1 --try a-high=740Hz` |

Use whole numbers from 0 to 100 for the first two rows. A dash omits a
column. Edit a literal to keep formulas such as `third(modal)` intact.
For example, the OQ edit above changes the derived value from 18 to 16.
Use `--uses NAME` for direct references to an acoustic level or a duration.
Use `--entry` to follow the whole chain behind a particular result.

To preview a time on AV or AH, use `--try-time POINT=TIME` with
a spoken segment, an entry or a feature context. For example,
`eses AH --entry 122 --try-time 2=A+12` also moves point 3 because
it follows point 2 by one millisecond. See
[Moving a level change](EXCITATION.md#moving-a-level-change).

For the first two rows, `--scope` shows which sounds and stress values
can select an answer. Give a level name to include answers that use it
through other declarations. A line number isolates one answer.
Use `entry:NUMBER` to find the answer line for a representative input
even after edits have moved the line.

```sh
python3 tools/dev/rule_view.py enus AV --scope primary-vowel-drop
python3 tools/dev/rule_view.py zhcn AV --scope diphthong-drop
python3 tools/dev/rule_view.py itit AV --scope entry:261
```

In the Mandarin example 252 written answers cover 381 diagnostic
entries. Of those, 24 also reach at least one answer outside this set.
These entries are marked partial. A single test phrase or reference
sample can miss them. For the Italian [attack](EXCITATION.md#choosing-the-first-time),
the same line can win for both `i` and `u`.

Try this example with the original Mandarin settings.

```sh
python3 tools/dev/rule_view.py zhcn AV --try diphthong-drop=3dB
python3 tools/dev/rule_view.py zhcn AV snd=_B snd_prev=_w snd_prev2=_@
python3 tools/dev/rule_view.py zhcn AV snd=_B snd_prev=_w snd_prev2=_E
```

The preview shows 357 changed samples. The last two commands
illustrate one of the 24 partial entries it misses. Both probes
select entry 1539, with 47 dB at S+1 and 45 dB at R. With `_@`
two sounds back, the answer uses a literal `down 2dB`. With `_E`
it uses `down diphthong-drop`. Change the declaration to 3 dB
and only the second probe changes, ending at 44 dB. The sample
chosen by `--entry 1539` uses `_@`.

The compiler checks all signed 32-bit feature combinations. This
includes diagnostic inputs that never occur in ordinary speech.
The two lists summarize sound and stress separately. A value in one
list can be restricted to a subset of the other list. Other integer
values include inputs outside the inventory or stress vocabulary.
The report counts where a setting is used. Whether a change affects
the final audio also depends on the later synthesis stages.

A preview edits a temporary copy and compares one sample per reachable
diagnostic entry for the selected track. It cannot prove equivalence for
other inputs. To compare all the programs with the original measurements,
run `zig build check-rules`. The compiler also checks other tracks that
share a [sound group](GROUPS.md). For example, try the following in a
temporary preview.

```sh
python3 tools/dev/rule_view.py jajp AF --try-group 'stops=class=stop except g'
python3 tools/dev/rule_view.py jajp AF --try-group 'stops=class=stop except k'
```

The first changes 3 of 200 AF samples and warns about unreachable rules
elsewhere. A normal build rejects those rules. The second stops at
`formant-3.rules`. For `k` after `N` and before `m` the modified F3 program
needs two points for unequal endpoints. The compiler reports a concrete
input. Both previews leave the source files untouched.

## Try an edit

Trace a nasal in German with the following
command at the root of the checkout in Bash.

```sh
zig build host
zig-out/host/clarus-datac --explain targets/FNZ.voice \
    lang/dede/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,targets.layout,targets.rules} tests/expected/dede/targets.expected \
    snd=m v_class=1
```

The trace shows record `2 100 0`, original entry 1 of 3, and the line
of the first rule in `targets.rules`. Change `+100Hz` to `+75Hz` in
that file and run the command again. The record becomes `2 75 0`.
The pole remains unchanged. The two surrounding numbers identify
a linear adjustment with no tilt contribution.

`zig build` accepts a deliberate edit. `zig build check-rules`
compares it with the original measurements and will print a differing
context. Restore the original frequency for an exact match.

## Adjusting bandwidths

B1 through B5 control the widths of the five formants. A wider band
gives a less sharply resonant peak. The rules here change the width
when changing voices. Set the base bandwidths, nasal frequencies
and upper formant frequencies in the [acoustic rules](BANDS.md).

This [British English rule](../lang/engb/data/targets.rules) uses
`group nasals where class=nasal` from [groups.rules](../lang/engb/data/groups.rules).

```text
adjust B1
when voice!=female -> keep*2
when sound=b,d,s -> idle*2
when before=nasals next-join=none -> idle+150Hz*2
when sound=G -> narrow(30Hz)*2
otherwise -> idle*2
```

For a female voice, start with the voice's idle width. Add 150 Hz
before a nasal in the same syllable unless the current sound is b, d
or s. On G away from this context, subtract 30 Hz for the regular
female voice or 20 Hz for small female and whisper voices. The
subtraction stops at zero. Shared bandwidth adjustments for voice
and head size still apply.

`narrow(NHz)*2` expresses the recurring two-thirds relationship.
Use it in a single-track B1 block with a positive multiple of three,
at most 32766. Classes below 2 get the full reduction, classes 2 and
above get two thirds. Handle male voices separately with `keep*2`
where needed. The compiler expands the line into two rows with the
same source location. If only one class can reach this line, use
`idle-NHz*2` for the exact reduction instead. Several French and
US English exceptions work this way.

Try the following commands. Both refer to the same rule, with
reductions of 30 and 20 Hz and diagnostic entries 6 and 7.

```sh
for class in 1 2; do
    zig-out/host/clarus-datac --explain targets/B1.voice \
        lang/engb/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,targets.layout,targets.rules} tests/expected/engb/targets.expected \
        snd=G v_class="$class"
done
```

Change `30Hz` to `27Hz` on this line. The two reductions become
27 and 18 Hz. The trace reports the width change before the shared
transformations. In [Mandarin](../lang/zhcn/data/targets.rules),
watch for a single `keep` after _V before a pause. Its conditions
differ across the five bands. Adding `*2` would change the point count.

## Adjusting the upper formants

F4 and F5 are the fourth and fifth resonant frequencies. In
[German](../lang/dede/data/targets.rules) they usually move together.
These lines from the start of the paired adjustment handle s and z.

```text
adjust F4 F5
when voice!=female -> keep*2 keep*2
when sound=s,z formants=under-4 -> keep*2 keep*2
when sound=s,z rate!=8k -> keep*2 keep*2
when sound=s before!=paired-reset -> idle*2 idle,keep
when sound=s,z -> idle*2 idle*2
```

In the fourth row, an 8 kHz female voice with at least four formants
resets both F4 points to the idle frequency. F5 starts at idle and
keeps its original second point. The named group tests the following
sound. Try the exception with o following s.

```sh
zig-out/host/clarus-datac --explain targets/F5.voice \
    lang/dede/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,targets.layout,targets.rules} tests/expected/dede/targets.expected \
    snd=s snd_next=o v_class=1 v_rate8k=1 v_nf=4
```

Change `idle,keep` to `keep,idle` and inspect the same case again.
F5 now resets at the second point. The F4 rule still resets both points.
Each track has its own diagnostic number.

For these two tracks, `idle` starts with the male or female idle
frequency. Both `keep` and `idle` then apply the usual formant
transformations, including head size and any female frequency mapping.
`idle-capped` scales the idle frequency for head size, limits the
result to the idle value and bypasses female remapping. At 8 kHz
it also limits F4 to 3900 Hz. Use `shared` for a whole track to leave
the shared adjustment in effect regardless of how many points it has.
The [Mandarin rules](../lang/zhcn/data/targets.rules) use this option
for F4 on _y after _i.

## Adjusting the voice source

To edit the initial OQ and DI points, see the
[glottal source rules](GLOTTAL.md). The adjustments below apply
to the resulting sequence, including any coincident points.

The open quotient (OQ) describes the fraction of a cycle for which
the glottis is open. DI controls the degree of irregularity. The rules
adjust the targets of these tracks when the voice changes. A glottal
onset can have its own points before the vowel's points. Write each
track's actions in time order, using a comma between them. For OQ and
DI, use up to four points in total. For example, `keep*2,idle*2`
preserves the first two points and resets the last two to idle.

The [British English program](../lang/engb/data/targets.rules) uses
three different ways to lower the open quotient of a glottal onset.

| Action | How Clarus changes the point |
|---|---|
| `third` | Divide the selected voice's idle OQ by three, discarding the remainder |
| `third(85)` | Subtract 57 from idle, taking 85 to 28 |
| `third(100)` | Subtract 67 from idle, taking 100 to 33 |

With a written reference level N from 3 to 100, the compiler computes
the fixed offset `floor(N / 3) - N`. The resulting level is clamped
at zero. Changing the voice can make the distinction audible. With an
idle level of 70, `third` gives 23 and `third(85)` gives 13.

Trace the following short glottal onset twice. With four formants it
uses the 85-point calibration. With five it uses the 100-point one.

```sh
for count in 4 5; do
    zig-out/host/clarus-datac --explain targets/OQ.voice \
        lang/engb/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,targets.layout,targets.rules} tests/expected/engb/targets.expected \
        snd=a snd_prev=pause v_class=1 v_nf="$count" onset=2 stress=1 interior=35
done
```

Changing `third(85)` to `third(90)` makes the first offset −60 and
leaves the second at −67. Set `interior=51` in the same example and
the onset takes one live third followed by two idle points. With
`snd=i` at 35 ms, the rule instead gives two live thirds followed
by two idle points.

In [Mandarin](../lang/zhcn/data/targets.rules) the male OQ adjustment
follows voice tilt. `tilt(51)` adds 51 times the voice tilt term
divided by 40 to the original point. Division truncates toward zero.
The final level cannot fall below zero. The coefficient can be 1
through 32767. Compare the single point after _V before a pause
with the two points in [Taiwanese Mandarin](../lang/zhtw/data/targets.rules).
The tilt term is the intermediate T in [voice.c](../src/model/voice.c).

### A Korean glottal onset

The [Korean OQ program](../lang/kokr/data/targets.rules) describes
three-point changes that depend on the preceding sound. For the male
voice, a preceding stop gives two points with tilt coefficient 19,
then one with coefficient 51. After a pause, an interior at least
51 ms long gives one point at 19 and two at 51. Compare the records
and their entry numbers with these commands.

```sh
for left in kk pause; do
    zig-out/host/clarus-datac --explain targets/OQ.voice \
        lang/kokr/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,targets.layout,targets.rules} tests/expected/kokr/targets.expected \
        snd=_a onset=2 snd_prev="$left" v_class=0 interior=51
done
```

Shorter interiors can use two fixed adjustments from idle. Try
`snd_prev=pause snd_next=_a next_lead=15 interior=50` with that
sound and voice. The actions are `idle-34,idle+12`. Changing the
second to `idle+7` reduces the second point by five. OQ offsets
are signed percentage points, with a magnitude from 1 through 100.
The adjustment clamps the result at zero.

### Finnish irregularity and open quotient

In the [Finnish DI program](../lang/fifi/data/targets.rules), two
points move together when there is no glottal onset. The low phrase
tone has a separate block. For a glottal onset at a pause or the
edge, an interior shorter than 51 ms gets two points, otherwise
three. After another sound there are four points. In one exception
the regular female voice keeps all four. To hear where the change
can apply, first trace `snd=a snd_prev=e snd_prev2=s snd_next3=t
v_class=1 onset=2` with `syl_to_end=2`, then with `syl_to_end=3`.
The latter keeps the last two points at their original values.

Use the language's [code inventory](../lang/fifi/data/codes.tsv) for
word and phrase codes. In Finnish, word type 3 marks a rise and
phrase tone 0 is low. The model also distinguishes word type 4.
The inventory gives no name for it, so the rule retains its number.

The male OQ program also responds to the sequence after `s e`. With
a glottal onset away from phrase position `first`, try the same
three-syllable context with `v_class=0 v_nf=4 v_rate8k=1`. Increasing
`lead` from 49 to 50 ms changes the four tilt coefficients from
18, 18, 48, 48 to 19, 19, 51, 51. At five formants the change applies
at either rate. The diagnostic IDs are 551 and 730 at four formants
and 8 kHz.

## Adjusting frication levels

The [frication rules](FRICATION.md) set the base levels and timing
for five frequency bands and the bypass. The voice can then adjust
A2F through A5F. In [Mandarin](../lang/zhcn/data/targets.rules) and
[Taiwan Mandarin](../lang/zhtw/data/targets.rules), speech sound
`_s` has the same response across all four bands. This excerpt
shows the start of the program.

```text
adjust A2F A3F A4F A5F
within sound=_s
    when voice!=female -> keep*2 keep*2 keep*2 keep*2
    when after=stops -> keep*2 keep*2 +8dB*2 keep*2
    otherwise -> -55dB*2 -55dB*2 +3dB*2 -50dB*2
end
```

In the female classes, a preceding stop raises only the fourth
band. Change `+8dB*2` to `+11dB*2` to raise it by another 3 dB.
Trace `snd=_s snd_prev=_b v_class=1` before and after the edit.
Use `snd_prev=_V` to hear the other response. The two languages
have different point counts outside this block.

An offset such as `+50dB` adds to the original level and clamps the
result at zero. An absolute level such as `set(50dB)` replaces the
original value. Compare German A3F on `snd=z v_class=2 tail=2` with
Brazilian Portuguese A3F on `snd=s v_class=2 v_nf=3`. Both mention
50 dB but perform different operations.

In [German](../lang/dede/data/targets.rules), A2F and A3F share a
tilt adjustment. The first pair stays unchanged. For points three
and four the adjustment is the product of the tilt and a coefficient
divided by 40, rounded toward zero. Add it to the original level
and clamp at zero. Try this case with four and then five formants.

    zig-out/host/clarus-datac --explain targets/A3F.voice \
      lang/dede/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv} \
      lang/dede/data/targets.layout tests/expected/dede/targets.expected lang/dede/data/targets.rules \
      snd=k snd_next=l snd_prev=I of=J tail=3 next_dur=33 v_class=1 v_nf=4

The coefficient changes from −4 to −3. A stop can have a fifth
point too. For example, on `snd=d v_class=2 of=s` German A4F uses
`keep*2,-52dB*2,keep`. Only the middle pair changes.

### Overall frication

AF controls the overall level. The [noise rules](NOISE.md) place
up to six points before the voice adjustment. In
[Brazilian Portuguese](../lang/ptbr/data/targets.rules), for instance,
the adjustment expects four points on `t` with a 16 ms tail and six
with a 17 ms tail. On `r` before a pause the second pair follows
tilt. Small and whisper voices get an additional 9 dB reduction.

The following pattern appears in German, both English variants and
both French variants. Each language chooses its own contexts for
applying the pattern.

```text
pattern frication-tilt AF
    when voice!=female -> tilt(-8)*2
    when voice=regular-female -> full-tilt(-8)*2
    when formants=under-4 -> tilt(-10@18)*2
    otherwise -> tilt(-8@18)*2
end
```

`full-tilt` uses the tilt before the 8 kHz adjustment. A number after
`@` specifies a calibration used only by the compiler. For coefficient
`c`, calibration `b` and voice tilt `T`, compute
`max(0, original + trunc(c × b / 40) + trunc(c × T / 40))`.
Truncate each product toward zero separately. With no calibration
the first term added to the original is zero.

Try `snd=z snd_prev=f v_class=2 v_nf=3` on German `AF.voice`.
Changing `tilt(-10@18)` to `tilt(-10@22)` changes the fixed term from
−4 to −5 dB. The live coefficient stays −10. At four formants
the last row still gives −3 dB and a coefficient of −8.

Stress at the edge needs special care. In British English try
`snd=F snd_next=m snd_next3=edge`. With `stress_prev=edge` the
adjustment keeps two points at entry 94. With `stress_prev=0`
it keeps four at entry 100. In US Spanish compare the same two
stress values with `snd=S snd_next=e snd_next2=G ju_after=2`.
The change is from two points at entry 30 to three at entry 32.

## Adjusting voicing amplitude

For the initial AV points, see [voicing and aspiration](EXCITATION.md).
AV sets the level of the voiced source. Its adjustment rules can specify one
to twelve points or use `shared`. In [Korean](../lang/kokr/data/targets.rules)
try `snd=p snd_next=_a v_class=1`. The action `-10dB*2,keep*4`
reduces the first pair and leaves four later points alone. Change
the class to zero to keep all six. In both English variants,
`snd=d snd_next=pause tail=3` selects eight unchanged points.

The [Finnish program](../lang/fifi/data/targets.rules) handles tails
of 3 ms and longer first. That block chooses two, four or six points.
On shorter tails `R` can have twelve points. Compare the following
query at 70 and 71 ms.

    zig-out/host/clarus-datac --explain targets/AV.voice \
      lang/fifi/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv} \
      lang/fifi/data/targets.layout tests/expected/fifi/targets.expected lang/fifi/data/targets.rules \
      snd=R v_class=1 ju_before=1 stress=0 pos_phrase=2 tail=2 interior=71

At 70 ms the program keeps six points at entry 258. At 71 ms it
keeps twelve at entry 259. To lower only the final pair, change
`keep*12` to `keep*10,-3dB*2` on the line ending in
`phrase=mid -> keep*12`. The 70 ms case stays unchanged.

Missing class and stress values can matter independently of the
neighboring sound. For Finnish `snd=u snd_next=s v_class=1 onset=1
snd_prev=i`, `cls_prev=edge` applies −10 and −6 dB to two points.
With `cls_prev=0` those adjustments follow two unchanged points.
In [Canadian French](../lang/frca/data/targets.rules) compare
`stress_next=edge` with `stress_next=0` on `snd=a snd_next=R v_class=1`.
The former lowers both points by 1 dB and the latter only the first.

In [Brazilian Portuguese](../lang/ptbr/data/targets.rules), the two
points can respond differently to the same voice. Try

    zig-out/host/clarus-datac --explain targets/AV.voice \
      lang/ptbr/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv} \
      lang/ptbr/data/targets.layout tests/expected/ptbr/targets.expected lang/ptbr/data/targets.rules \
      snd=u~ v_class=3

Entry 2942 selects `tilt(-2)-4dB,-1dB`. The first point adds
`trunc(-2 * tilt / 40) - 4` dB to the original level. The second
loses 1 dB regardless of tilt. To change only the fixed part of
the first point, edit the offset after the closing parenthesis.
Use either an explicit offset or a calibration such as `tilt(-8@18)`
on any one point. Both occupy the same field in the compiled record.

Try `snd=e snd_next2=S syl_from_end=1 of=0` and change `of` to
`inserted`. The first query adjusts the first point by tilt at
entry 2899. The second keeps both points at entry 2865. This
distinction survives even when the sound itself is identical.

## Adjusting spectral tilt

The [tilt rules](TILT.md) set the base intervals before these adjustments.
TL describes the drop in dB at 3 kHz. A larger value means a steeper
drop. The voice supplies a live tilt term `T` and an idle level `I`.
The small female voice adds 18 to `T` to obtain `I`. For the other
voices they are equal. A sound can also have its own measured level.

All 15 languages use a pair of formulas. Each file defines the
`formant-tilt` pattern so that its two branches can be edited locally.
The surrounding rules decide when to apply it.

    pattern formant-tilt TL
        when formants=under-4 -> idle+tilt(10)+4dB*2
        otherwise -> tilt(50)*2
    end

With fewer than four active formants, both points use
`I + trunc(T / 4) + 4`. With four or more, each point adds
`trunc(5 * T / 4)` to its own measured level. The result is
clamped at zero. An edit to one branch leaves the other intact.
Some sounds use only one of these formulas under a different
condition. Those rules spell out the action directly.

Try a voiced sibilant in [Japanese](../lang/jajp/data/targets.rules).

    zig-out/host/clarus-datac --explain targets/TL.voice \
      lang/jajp/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv} \
      lang/jajp/data/targets.layout tests/expected/jajp/targets.expected lang/jajp/data/targets.rules \
      snd=Z v_class=1 v_rate8k=1 v_nf=3

| Sampling rate flag | Formants | Entry | Result at both points |
|---|---|---|---|
| 0 | 3 | 17 | Idle level |
| 1 | 3 | 18 | Idle level plus a quarter of live tilt and 4 dB |
| 1 | 4 | 19 | Measured level plus five quarters of live tilt |

Change `idle+tilt(10)+4dB*2` to `idle+tilt(12)+3dB*2` in the
pattern to give entry 18 a stronger response to live tilt with
one decibel less fixed boost. Entries 17 and 19 keep their values.

### Zero, floor and threshold

An idle level of zero has special meaning for some sounds. These
examples show the result for three possible idle levels in dB.

| Rule | Idle 0 | Idle 3 | Idle 12 |
|---|---:|---:|---:|
| `idle+5dB@zero(15dB)` | 15 | 8 | 17 |
| `idle-1dB@floor(5dB)` | 5 | 5 | 11 |
| `nonzero-idle+1dB` | 0 | 4 | 13 |
| `idle-from(10dB)-5dB` | 0 | 0 | 7 |

The first row occurs on Brazilian Portuguese `snd=N v_class=1`
at entry 74. At zero, the replacement stands alone. The second row
occurs on Finnish `snd=o snd_prev=n stress=1 v_class=1` at entry
143. The floor supplies the level at zero and bounds the adjusted
level from below elsewhere. A point may use a zero replacement, a
floor or a live tilt term. Choose one since they share an operand.
The last two rows use fixed thresholds. Their optional signed offset
applies only when the threshold is met.

## Adjusting aspiration

To change the initial AH points, edit [the aspiration program](EXCITATION.md).
AH gives the amplitude of aspiration noise in dB. Its adjustment accepts a
sequence of up to twelve points, including the idle and tilt
expressions used on TL. Idle refers to the selected track. For AH
this is the voice's idle aspiration level.

### A stop release

The [Polish program](../lang/plpl/data/targets.rules) uses the same
release pattern after either two or four unchanged points. To hear
a stronger or weaker release, edit the coefficient in the branch
for the desired voice. Here is the full pattern.

    pattern aspirated-release AH
        when voice=regular-female rate=8k -> tilt(-25)*2
        when voice!=small-or-whisper -> tilt(-20)*2
        when formants=under-4 -> tilt(-25@18)*2
        otherwise -> tilt(-20@18)*2
    end

For example, try a k followed by a pause.

    zig-out/host/clarus-datac --explain targets/AH.voice \
      lang/plpl/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv} \
      lang/plpl/data/targets.layout tests/expected/plpl/targets.expected lang/plpl/data/targets.rules \
      snd=k snd_next=pause v_rate8k=1 v_class=2 v_nf=3

| Voice class | Formants | Entry | Final two points |
|---|---|---|---|
| 0 | Any | 2 | `tilt(-20)` |
| 1 | Any | 3 | `tilt(-25)` |
| 2 | 3 | 4 | `tilt(-25@18)` |
| 2 | 4 | 5 | `tilt(-20@18)` |

These are the 8 kHz cases. At the higher rate, class 1 takes the
second branch. The calibration at 18 contributes −11 or −9 dB
after truncation. It stays separate from the live tilt term.

### Breath response

Some aspiration points follow breathiness only after full-rate tilt
becomes positive. The expression `breath(-5dB+tenth(idle-1dB))`
keeps the measured level when full-rate tilt is zero. Otherwise it
adds `-5 + trunc((I - 1) / 10)` dB to that level and clamps at zero.
Here `I` is idle aspiration at the selected sampling rate. With
`I = 20`, the result is 4 dB below the measured level. Omitting
the inner offset gives `breath(-5dB+tenth(idle))`, a 3 dB reduction
at the same setting. The two offsets use signed nonzero dB values.

Compare Polish `snd=E snd_next2=edge v_class=1` with class 2.
Both set the opening pair to idle minus 2 dB with a 3 dB floor.
Only class 1 subtracts 1 dB inside the tenth on the final pair.
The diagnostic entries are 133 and 135.

### An unsettled sound

In [Canadian French](../lang/frca/data/targets.rules), try
`snd=E snd_next=n snd_next2=A v_class=1 stress=1`. Add
`snd_next3=notyet` for a sound the engine has yet to produce.
The adjustment is −5 dB relative to idle at entry 1163. With
`snd_next3=edge` the stretch has ended. The adjustment becomes
−8 dB at entry 1164. The three-sound lookahead in both French
variants uses this distinction.

## Sharing point sequences

Write `...` where a nested answer should go. In the following
example the first four points stay unchanged. The pattern supplies
the fifth and sixth points.

    within sound=g before=r
        apply aspirated-release -> keep*4,...
    end

An enclosing condition can supply the opening or closing points
for several different answers. The compiler fills gaps from the
inside out. For example, this block gives `keep,+2dB,+2dB,idle`
when the next sound is s and `keep,-1dB,idle` elsewhere on t.

    within sound=t -> keep,...,idle
        when before=s -> +2dB*2
        otherwise -> -1dB
    end

Each such `within` or `apply` takes one sequence track, exactly one
gap and at least one surrounding point. Multiple columns, held
tracks, fixed-width frequency adjustments and `shared` cannot be
combined with gaps. Repeat counts and the track's point limit
apply to the complete sequence. Expansion happens during compilation.

## Sharing conditions

Write a condition once with `within` to apply it to several rows. This
short example uses the Japanese threshold for a long following pause.

```text
adjust F4
within voice=regular-female
    within interior=at-least-4ms
        when pause-length=under-700ms -> idle*2
        when duration=under-54ms -> idle
    end
    otherwise -> keep
end
otherwise -> keep*2
```

Each enclosed line must satisfy all its enclosing conditions. If no
line in a block matches, reading continues after its `end`. The inner
`otherwise` here covers the remaining regular female cases. The final
one covers all other voices. Close each `within` with `end`, even when
it has a local `otherwise`. Indentation is for the reader. The compiler
adds the conditions to the rows and shares repeated prefixes between
adjacent rows. The VM needs no block stack. The trace shows the entire
matching row, including conditions from enclosing blocks.
See [Japanese](../lang/jajp/data/targets.rules) for the full program,
including the sound-specific exceptions.

### Moving a pattern along the sounds

The [Brazilian Portuguese rules](../lang/ptbr/data/targets.rules)
use the first `s` from two sounds back to the current sound, in that
order. When nine to eleven words follow outside the comma class, the
next sound after that `s` and the sound three places later determine
both adjustments. The two programs have different voice gates.

```text
pattern around-s DI OQ
    when sound=s before=E -> keep*2 tilt(48)*2
    when sound=s three-ahead=s -> keep*2 tilt(48)*2
    when sound=s -> idle*2 tilt(51)*2
end
```

Declare a pattern before use with one to four track names. Close it
with `end`. Inside each applicable `adjust` block, write the following
three lines in order.

```text
apply around-s at -2
apply around-s at -1
apply around-s
```

At offset −2, `sound`, `before` and `three-ahead` refer to `two-back`,
`after` and `before`. At −1 they refer to `after`, `sound` and
`two-ahead`. The last line has offset zero. With no match, the
next line runs. A pattern with an outer `otherwise` ends the current
block when applied. The compiler copies only the columns needed by
the caller, by track name. It keeps enclosing conditions fixed and
reports the original pattern line in `--explain`.

Nonzero offsets only work on sound tests. The resulting positions must
fit the window from two sounds back through three ahead. A pattern can
contain `within` blocks but cannot apply another pattern. Unshifted
patterns can also test timing, voice and phrase features. For example,
in `long-comma`, change the `sound=c syllables-left=under-10` threshold
to `under-9`. Test with `snd=c syl_to_end=9 p_type=1 w_nsyl=4 w_to_end=2`.
Regular female DI (`v_class=1`) now keeps both points and male OQ
(`v_class=0`) uses 48 instead of 51. Entry numbers 127 and 109 stay
the same. Use `--check` to see where this edit diverges from the model.

## Holding tracks over a shared time span

The [British English program](../lang/engb/data/targets.rules) sets
flutter (FL), the tracheal pole frequency (FTP) and the tracheal zero
frequency (FTZ) over the same interval. These are targets of the
default voice, before the adjustments described above.

```text
hold FL=0 FTP=250Hz FTZ=250Hz
when join=none,pause after!=pause -> omit
when next-join=none -> transition-end..syllable-end
otherwise -> transition-end..release
```

If a sound follows another within a syllable or across a pause boundary,
skip these points unless the preceding sound is a pause. When another
sound follows within the same syllable, hold the levels until the end of
the syllable. Otherwise end them at the start of the release. A sound
with no release uses its own end time for that anchor.

A `hold` block names one to three tracks. Give FL an integer level and
FTP and FTZ a frequency in Hz. Levels are in the range 0 to 32767.
`omit` emits an empty point list. The four available intervals combine
either `start` or `transition-end` with either `release` or
`syllable-end`. Each produces two equal values at the named times.
The usual point timing adjustments in [targets.c](../src/model/targets.c)
still apply.

A line can override any subset of the levels. The German pause
exception raises both frequencies to 500 Hz. Inspect it using

```sh
zig-out/host/clarus-datac --explain targets/FTP \
    lang/dede/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,targets.layout,targets.rules} tests/expected/dede/targets.expected \
    snd=0 ju_before=2 ju_after=2
```

Try replacing `FTP=500Hz` with `FTP=425Hz` in that rule. The zero
stays at 500 Hz. The compiler shares a single program between outputs
with identical instructions, values and diagnostic mappings. An edit
that changes only the pole automatically separates the two programs.

Use `--symbols` when passing sound names to `--eval` or `--explain`
with a compiled `--pack`. For source files the compiler already knows
the vocabulary. Source inspection also shows the line that won.

## Syntax

Each file declares `kind adjustments` and `origin measured` with source
and corpus headers. Use one to four tracks on the `adjust`
line. Each subsequent voice rule supplies one answer per track in that order.
All conditions on a line must hold. The first matching line wins.
An `otherwise` outside any `within` ends the program. The compiler rejects
unreachable lines, repeated tracks, duplicate predicates on a line and
unknown names. Each track supports 65535 compiled rows and 32768 distinct
tests including diagnostics. Each row or diagnostic path can use up
to 128 tests. At most 65535 diagnostic entries can be retained.

| Condition | Meaning |
|---|---|
| `sound=m`, `after=d`, `before=p` | Current, preceding or following sound in the language inventory |
| `two-back=m`, `two-ahead=n`, `three-ahead=Z` | Sound at the stated distance |
| `sound=nasals` | Membership in a previously defined group |
| `three-ahead=notyet` | A sound that has yet to be produced, represented by 65533 |
| `phoneme=C,J` | Underlying phoneme from the phone inventory, before sound realization |
| `phoneme=inserted` | Sound with no underlying phoneme, represented by 65534 |
| `voice=female` | Voice class at least 1, including small female and female whisper |
| `voice=regular-female` | Voice class 1 only |
| `voice=small-or-whisper` | Voice class at least 2 |
| `rate=8k`, `formants=under-4` | Sampling rate of 8000 Hz or fewer than four active formants, respectively |
| `stress=primary`, `previous-stress=secondary`, `next-stress=none` | Current, preceding or following syllable, using none, primary, secondary or mandarin |
| `class=nasal`, `next-class=vowel`, `previous-class=stop` | Manner class of this sound or a neighbor |
| `previous-stress=edge`, `next-class=edge` | Missing stress or manner class, distinct from `none` |
| `word=first` | First sound in a word with multiple sounds. Other positions are only, mid and last |
| `first-word=yes`, `last-syllable=no` | First word of the phrase, or any syllable before the last in the word, respectively |
| `place=labial,velar` | Place of articulation. Other names are none, labiodental, dental, alveolar, postalveolar, retroflex, palatal, uvular and glottal |
| `next-closing=yes` | A closing pause follows before the next speech sound |
| `nucleus=yes` | Current sound is the syllable nucleus |
| `same-syllable-before=yes` | The current and immediately preceding sounds belong to the same syllable |
| `same-word-before=yes` | Compare the current sound and the immediately preceding sound for word membership |
| `same-word-after=yes` | The current and immediately following sounds belong to the same word |
| `word-step=none` | Test the word step code in the language inventory |
| `same-syllable-ahead=yes`, `same-word-ahead=no` | Compare the current sound and the sound two places ahead |
| `syllable-size=under-5` | Syllable contains fewer than five segments |
| `segment-index=under-2` | First or second segment in the syllable, counting from zero |
| `word-size=at-least-3` | Word contains three or more syllables |
| `syllable-index=under-1`, `syllable-from-end=under-1` | First or last syllable in the word, counting from zero |
| `syllables-left=at-least-3` | At least three more syllables follow in the phrase |
| `words-left=under-2` | Zero or one word follows in the phrase |
| `phrase-type=1` | Signed 16-bit phrase code, the comma class in Brazilian Portuguese |
| `word-accent=-1` | Exact signed 16-bit word accent value |
| `word-type=3`, `phrase-tone=0` | Language-specific word type and phrase tone codes, signed 16-bit values |
| `phrase-type=3,9`, `nuclear-tone=3` | A list of alternative phrase codes, or a nuclear tone code. See the language's `codes.tsv` |
| `duration=under-54ms` | Current segment lasts less than 54 ms |
| `previous-duration=under-36ms` | Previous segment lasts less than 36 ms |
| `next-duration=at-least-118ms` | Following segment lasts at least 118 ms |
| `interior=under-148ms` | Current duration minus its lead is below 148 ms |
| `transition=under-119ms` | Current segment's lead is below 119 ms |
| `tail=under-3ms` | Current segment's tail is shorter than 3 ms |
| `next-transition=under-43ms` | Following segment's lead is below 43 ms |
| `pause-length=at-least-700ms` | Following pause lasts at least 700 ms |
| `next-pause=boundary` | Following pause kind, using none, boundary, annotation or voice |
| `carry=after-one` | Preceding syllable relative to the phrase nucleus, using before, on, after-one or after-two (two or more) |
| `join=syllable` | A syllable boundary just before this sound |
| `join=internal` | No boundary or a syllable boundary just before this sound |
| `join=none,pause` | No boundary or a pause boundary before the sound |
| `join=none,word,pause` | Also include a word boundary |
| `next-join=none` | No boundary after the sound |
| `syllable=only`, `syllable=first`, `syllable=mid,last` | The sound is alone, first of several, or later in its syllable |
| `phrase=first` | The sound is first in a phrase of several sounds |
| `onset=none`, `next-onset=h` | Current or next folded onset, using none, h, glottal or hh. Use `next-onset=edge` when there is no next segment |
| `sound=pause`, `after=pause`, `before=pause` | Test the pause sound of this inventory |

Use `!=` to negate a test. For a list of sounds or named categories,
separate alternatives with commas and no spaces. For example,
`sound!=b,d,s` excludes all three sounds. The names for joins are
none, syllable, word, phrase, pause and edge. Manner classes are none,
vowel, diphthong, glide, liquid, nasal, fricative, affricate, stop, flap,
glottal, syllabic and pause. Numeric thresholds range from 0 to 32767.
Use `under-` for strict less than and `at-least-` for greater than or
equal. Only time thresholds take the mandatory `ms` suffix.

Named sounds use the inventory's spellings
and escapes, including `\xA4` for the pause in Chinese. A [shared group](GROUPS.md) selects inventory sounds by their features.
Combine disjoint groups and individual sounds in one list, as in
`before=stops,fricatives,pause`. A local group can list `edge` and `notyet` explicitly. `group other except m n`
includes every inventory sound except m and n. `group left context-except
m n` also includes the edge. Negating membership in either group
includes out-of-inventory values. This distinction preserves the original
fallback for unusual inputs. In a sound list, `unlisted` matches any
integer outside the inventory except the edge. This already includes
`notyet`, so listing both in one set is an error. For example,
`sound=G,edge,unlisted` handles G and any out-of-inventory value.
In symbolic queries use `snd_next=pause` for the pause sound and
`snd_prev=edge` for a missing neighbor. A literal inventory name
takes precedence over either alias in a query.

| Answer | Effect on one point |
|---|---|
| `keep` | Keep the default voice's target before shared track transformations |
| `idle` | Start from the chosen voice's idle value for OQ, DI, TL, AH, B1 through B5, F4 or F5 |
| `idle-capped` | Use the capped idle frequency on F4 or F5 |
| `keep,idle` | Give F4 or F5 two separate point actions, separated by a comma |
| `shared` | Emit an empty adjustment for F4, F5, AV, TL, AH, AF or a frication band and use the shared result |
| `+3dB`, `-55dB` | Add a nonzero signed 16-bit offset to a voicing, tilt, aspiration or frication level, clamping the result at zero |
| `set(50dB)` | Set one of these levels to a value from 0 to 32767 dB |
| `tilt(-4)` | Adjust one of these levels by a tilt coefficient from −60 to 60, excluding zero |
| `idle+tilt(10)+4dB` | On TL or AH, start from idle and add a live tilt term and optional signed offset |
| `full-idle-1dB` | Use idle TL or AH without 8 kHz scaling, then subtract 1 dB |
| `idle+5dB@zero(15dB)`, `idle@floor(5dB)` | Supply an idle-zero replacement or floor on TL or AH from 0 to 32767 dB |
| `nonzero-idle`, `idle-from(10dB)` | On TL or AH, return zero below 1 or 10 dB respectively. Otherwise use idle with an optional signed offset |
| `breath(-5dB+tenth(idle))` | On AH, add a fixed offset and a tenth of idle when full-rate tilt is positive |
| `tilt(-2)-4dB` | Apply a nonzero signed 16-bit offset in addition to the live tilt term |
| `tilt(-20@18)` | Add a separately calculated fixed tilt adjustment. Calibration must be 1 through 32767 and the resulting offset must fit a signed 16-bit value |
| `full-tilt(-8)` | Use tilt without sample rate scaling. Accepts the same optional calibration |
| `third`, `third(85)` | Use a live or calibrated third of idle on OQ |
| `tilt(51)` | Adjust OQ by a multiple of the voice tilt term |
| `idle-34`, `idle+12` | Subtract or add percentage points to idle OQ |
| `idle+150Hz`, `idle-40Hz` | Add a signed, nonzero 16-bit offset to the voice's idle bandwidth and clamp at zero |
| `narrow(30Hz)*2` | Reduce both B1 idle widths by 30 Hz or 20 Hz according to voice class |
| `+50Hz`, `-50Hz` | Add a signed, nonzero 16-bit offset to FNP, FNZ or a bandwidth, clamping the result at zero |

Append `*2` for two identical adjustments. OQ and DI allow up to four
points. A2F through A5F allow up to five, AF allows six, TL allows eight
and AV and AH allow twelve. Counts include all repetitions
in a comma-separated sequence. The rules here describe the measured
choices of adjustment. The arithmetic for a particular voice lives in
[voice.c](../src/model/voice.c).

## Exceptions worth hearing

- [US English](../lang/enus/data/targets.rules) preserves both zero
  targets after a glottal stop. After d, the following sound also matters.
- [Finnish](../lang/fifi/data/targets.rules) can lower the zero before an
  unstressed p. A preceding syllable boundary changes the result on m.
- [Japanese](../lang/jajp/data/targets.rules) lowers the pole on m after N.
  It lowers the zero on m after any nasal for a female voice.
- [Brazilian Portuguese](../lang/ptbr/data/targets.rules) distinguishes
  two-point M from single-point nasals and applies the larger shift to
  the small and whisper classes.

## Origin and verification

The groups, formulas, paired rules and exceptions were written from the conditions
and measured records of the local Clarus `targets.clm` files at commit
`36d248a`. The common pole and zero shifts are an interpretation of those
records. Their earlier training history has not been independently
verified. No external implementation material was consulted for this work.

The [target layouts](LAYOUTS.md) supply feature bindings, time shapes
and diagnostic entry numbers. The compiler builds the record pools from
the rules. `--check` compares the outputs with the flat records in
`tests/expected/<tag>/targets.expected`.
The current files replace 288 outputs across 15 languages. These include
all 28 nasal voice outputs, all 30 open quotient and irregularity adjustments,
all 75 bandwidth voice outputs, all 30 upper formant voice outputs,
all 23 frication band adjustments, all 14 AF voice adjustments,
all 13 AV voice adjustments and all 30 TL and AH voice adjustments.
The 15 shared spans account for the remaining 45. In US English the original
two branches for syllabic L and other sounds agree. A single timing
rule covers both and inspection preserves the separate entry numbers.

For the bandwidths, we grouped regions with equal measured actions,
merged adjacent groups and removed redundant conditions. The adjustments
always use a single operation across both endpoints, with five
one-point exceptions in the Mandarin model. Comparing reductions
across voice classes yielded the two-thirds formula in 62 source
lines. These are exact descriptions of the measured choices. Some
long sets of contexts, particularly in German and Brazilian Portuguese,
still lack a phonetic explanation.

For F4 and F5 we compared the action at each endpoint, keeping empty
records separate. We merged contexts with the same actions, removing
conditions only where the remaining rows still chose the same records.
German and US English share conditions between tracks. In Japanese,
organizing the exceptions by voice class keeps the two tracks easier to
edit separately. These exceptions are empirical. The rules describe how
to adjust existing targets. [The F4 and F5 rules](BANDS.md) supply
the initial frequencies and timing.

On the source tracks we compared the number and order of actions
across glottal onsets, voice classes and duration ranges. The offsets
−57 and −67 produce the same levels as division by three at the two
common female idle values. This observation motivated the calibrated
third notation. We preserve the measured offsets even when the idle
value differs. German also needs a word accent test. The two English
programs distinguish short and long interiors at 51 ms in several
contexts, with separate exceptions for syllabic L in US English.
For Korean, comparing voice classes revealed the two complementary
three-point patterns. The synthesis rules preserve all 578 diagnostic
entries. For Finnish DI, we compared groupings by glottal onset,
duration and phrase tone. Separating the four-point cases first
exposed the exception after s e. Comparing Finnish OQ conditions at
adjacent positions revealed the repeated pause pattern. In Brazilian
Portuguese we separated the comma class, word lengths and distances
from the phrase end. Comparing DI and OQ within each region revealed
the common 15-row decision for long words in comma phrases and the
moving test around s. Most phonetic exceptions in short words are
still empirical. These programs replace voice adjustments only. The
underlying OQ and DI targets come from [glottal rules](GLOTTAL.md).

For frication we compared point counts separately from the changed
levels. This exposed the common four-band response to `_s`, the 3 dB
increases on several languages' second bands and the German tilt
coefficients. The model check covers the unchanged points, including
fifth points on German stops. Some sound groups still describe
empirical exceptions. Edit the base levels in the [frication rules](FRICATION.md).

Comparing the AF records revealed that coefficients −8, −10 and
−20 occur with offsets −3, −4 and −9 dB respectively. Calibration
at 18 reproduces all three measurements under integer division.
This is a way to edit the relationship without changing the existing
records. The measurements alone cannot identify a unique historical
formula. The comparison also found separate responses for missing
stress and explicit zero stress in British English and US Spanish.

For AV we compared sequences in time order, including unchanged
points. Grouping by tail duration exposed the short and long cases
in Finnish and Italian. The English variants share the eight-point
release on F, b, d and g in some contexts. In Brazilian Portuguese
we grouped measured outcomes by which point changes with tilt.
The `release-tilt` pattern shares one correction across three contexts.
The phrase codes come from the local [code table](../lang/ptbr/data/codes.tsv).
Many of the sound groups still describe empirical exceptions. Their
names identify where the rules use them and imply no phonetic class.

For TL we compared the measured records on either side of the
four-formant boundary. We combined a pair only when both branches
were reachable and the two formulas covered the whole context.
The pattern has 54 uses across the 15 languages. The special cases
on German z and Spanish G illustrate why the pattern alone cannot
describe all the adjustments.

For AH we compared the points in time order, factored recurring
opening and closing pairs, and identified the same calibrated
release in nine languages. The two offsets in the breath response
come from the local voice records and the arithmetic in
[voice.c](../src/model/voice.c). Many language-specific conditions
remain empirical, particularly on Finnish h onsets.

The compiler partitions each signed input at every threshold and on both
sides of equality and membership values. It joins ranges on an axis only
when every reference and authored predicate has the same truth value.
It then splits regions only on unresolved tests that can affect the
reference, selected rule or diagnostic entry. When all three are fixed,
one example covers that region. The verifier limits a feature to 64
distinct truth patterns and a program to one million regions.

During checking, the source must select the reference record. The
compiler reopens the serialized model and compares every element,
record width, time anchor and entry number, with and without tracing.
A mismatch reports the source line and a concrete input.

For a second comparison, use one host build to compile the recorded
answers and the speech rules separately.

```sh
zig build host
python3 tools/dev/compare_targets.py zig-out zig-out
```

This compiles two separate packs in a temporary directory for each
language. It checks every local record output in both packs with the
same numeric inputs and compares the values and diagnostic entry
numbers. The default 512 contexts per language include threshold
neighbors and signed extremes. Use `--language engb` to isolate one
inventory or `--samples 2048` for more coverage. This sampled check
supplements the compiler's exhaustive region check.

Several diagnostic entries can give the same adjustment. In a separate
program the diagnostic clauses preserve the original numbering. Once a
guard has been tried, later rows sharing the same prefix can assume it
failed. The compiler checks the answer and entry for every region.
[Ordered rows](LAYOUTS.md) can return both with a single scan.
