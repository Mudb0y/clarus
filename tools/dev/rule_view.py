#!/usr/bin/env python3
"""Inspect a phoneme, sound length, acoustic track or pitch height and preview edits in a temporary copy.

    python3 tools/dev/rule_view.py fifi F1 snd=a onset=1 onset_next=1 interior=16
    python3 tools/dev/rule_view.py fifi F1 --entry 5433
    python3 tools/dev/rule_view.py fifi F1 --try a-high=740Hz
    python3 tools/dev/rule_view.py ptbr F5 --try entry:162=3651Hz
    python3 tools/dev/rule_view.py enus AV --scope primary-vowel-drop
    python3 tools/dev/rule_view.py eses AH --entry 122 --try-time 2=A+12
    python3 tools/dev/rule_view.py eses nucleus --try entry:11577=+4ms
    python3 tools/dev/rule_view.py fifi F3 --try entry:4.1=2550Hz

    python3 tools/dev/rule_view.py jajp targets
    python3 tools/dev/rule_view.py jajp A2F --try open-velar=35dB
    python3 tools/dev/rule_view.py engb AF --uses hiss
    python3 tools/dev/rule_view.py enus AV.voice --entry 0
    python3 tools/dev/rule_view.py enus B1 --entry 0
    python3 tools/dev/rule_view.py enus OQ --try modal=48

    python3 tools/dev/rule_view.py enus phones --text 'A bottle of water.'
    python3 tools/dev/rule_view.py enus phones --text 'A bottle of water.' --segment 3 --try-action 'from d'
    python3 tools/dev/rule_view.py frca phones --text 'Un homme arrive avec une bonne idée.' --phone 2 --try-action 'link m'
    python3 tools/dev/rule_view.py fifi phones --text 'Hän haluaa huomenna hyvää kahvia.' --phone 1 --try-local-action plain
    python3 tools/dev/rule_view.py kokr segments --text '통신합니다.' --wav korean.wav
    python3 tools/dev/rule_view.py kokr consonant --text '통신합니다.' --segment 3
    python3 tools/dev/rule_view.py kokr F2 --text '통신합니다.' --segment 3
    python3 tools/dev/rule_view.py kokr transition --entry 192
    python3 tools/dev/rule_view.py kokr transition --try sound-_a=42ms
    python3 tools/dev/rule_view.py kokr transition --uses sound-_a
    python3 tools/dev/rule_view.py jajp groups --uses unvoiced-or-pause
    python3 tools/dev/rule_view.py frfr groups --members --uses unvoiced-except-glottal
    python3 tools/dev/rule_view.py jajp nucleus --try-group "unvoiced-or-pause=!voiced except pause"
    python3 tools/dev/rule_view.py zhcn nuclear.3 --entry 27
    python3 tools/dev/rule_view.py zhcn nuclear.3 --try entry:27=72
    python3 tools/dev/rule_view.py zhcn nuclear.3 --try rise=1487,900
    python3 tools/dev/rule_view.py zhcn pitch --text '你好。' --wav hello.wav
    python3 tools/dev/rule_view.py zhcn pitch --text '你好。' --point 103

Run from the checkout with Python 3.10+ and a host build of clarus-datac.
For --text, build clarus-stage from the same sources with zig build.
The compiler resolves conditions. The source view shows the enclosing
blocks of the winning lines. Earlier alternatives can affect the result.
"""

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess
import tempfile

from compare_targets import entry_queries, evaluate_sources, stage_rules


DURATIONS = {"transition": "lead", "consonant": "span", "nucleus": "nucleus"}
FORMANTS = ("F1", "F2", "F3", "F4", "F5")
LEVELS = {
    "AV": "voicing", "AH": "aspiration", "TL": "tilt", "AF": "noise",
    "OQ": "glottal", "DI": "glottal",
    **dict.fromkeys(("A1F", "A2F", "A3F", "A4F", "A5F", "AB"), "frication"),
}
ACOUSTICS = {
    **LEVELS,
    **{f: f"formant-{f[1]}" for f in FORMANTS},
    **dict.fromkeys(("B1", "B2", "B3", "B4", "B5", "FNP", "FNZ"), "bands"),
    **dict.fromkeys(("FL", "FTP", "FTZ"), "targets"),
}
ROLES = {"ordinary": "o", "first": "f", "only": "fl", "nuclear": "n", "final": "l", "nuclear-final": "nl"}
HEIGHTS = {f"{role}.{rank + 1}": f"h-{code}{rank}" for role, code in ROLES.items() for rank in range(4)}


def height_files(base):
    for path in sorted(base.glob("heights*.rules")):
        with path.open(encoding="utf-8") as source:
            for line in source:
                words = line.split()
                if words and words[0] in HEIGHTS:
                    for name in words:
                        yield name, path


def height_source(base, heading):
    for name, path in height_files(base):
        if name == heading:
            return path
    raise ValueError(f"no editable height program for {heading} in {base}")


def length_names(line):
    """Find both the base and any adjustment in a duration expression."""
    answer = line.partition("#")[0].partition("->")[2].split()
    if not answer:
        return
    action = answer[0]
    if action.startswith("by-head(") and action.endswith(")"):
        action = action[8:-1]
    for part in action.split(","):
        if part and part[0].islower():
            yield re.split(r"[+-](?=[0-9])", part, maxsplit=1)[0]
    if len(answer) == 3 and answer[1] == "with":
        yield answer[2]


def duration_uses(lines, name):
    if not any(line.split()[:2] in (["length", name], ["adjustment", name]) for line in lines):
        raise ValueError(f"unknown length or adjustment {name!r}")
    return {i for i, line in enumerate(lines, 1) if name in length_names(line)}


SOUND_TEST = re.compile(r"(?<!\S)(?:sound|after|before|two-back|two-ahead|three-ahead)!?=(\S+)")


def definitions(base):
    path = base / "groups.rules"
    result = {}
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        words = line.split()
        if words[:1] == ["group"] and len(words) >= 4:
            result[words[1]] = (number, line)
    return result


def sound_terms(line):
    for value in SOUND_TEST.findall(line):
        yield from value.split(",")


def group_uses(base, name, limit, prefix=None):
    shared = definitions(base)
    if name and name not in shared:
        raise ValueError(f"unknown shared group {name!r}")
    members = {}
    if prefix is not None:
        files = [base / f for f in ("phones.tsv", "mouth.tsv", "phones-features.tsv", "groups.rules")]
        command = [prefix / "host/clarus-datac", "--list-groups", *files]
        reply = subprocess.run(command, check=True, text=True, stdout=subprocess.PIPE)
        for row in reply.stdout.splitlines():
            group, *sounds = row.split("\t")
            members[group] = sounds
        if members.keys() != shared.keys():
            raise ValueError("the compiler returned different sound groups from the source")
    counts = Counter()
    files = Counter()
    examples = []
    for stage in ("timing", "targets"):
        for path in stage_rules(base, stage):
            if path.suffix != ".rules" or path.name == "groups.rules":
                continue
            local = set()
            used = set()
            with path.open(encoding="utf-8") as source:
                for i, line in enumerate(source, 1):
                    words = line.split(None, 2)
                    if not words or words[0].startswith("#"):
                        continue
                    if words[0] == "group":
                        if len(words) < 3:
                            raise ValueError(f"{path}:{i}  incomplete local group")
                        local.add(words[1])
                        continue
                    for group in sound_terms(line):
                        if group not in shared or group in local:
                            continue
                        counts[group] += 1
                        used.add(group)
                        if group == name and len(examples) < limit:
                            examples.append(f"{path.name}:{i}  {line.strip()}")
            files.update(used)
    for key in [name] if name else sorted(shared):
        number, line = shared[key]
        print(f"groups.rules:{number}  {line}  ({counts[key]} tests in {files[key]} files)")
        if key in members:
            print(f"  {len(members[key])} sounds  {' '.join(members[key])}")
    for example in examples:
        print(example)


def acoustic_sources(base):
    """List the tracks defined by this language, including the available voice adjustments."""
    result = {}
    with (base / "targets.layout").open(encoding="utf-8") as layout:
        for i, line in enumerate(layout, 1):
            words = line.split()
            if words[:1] != ["map"]:
                continue
            if len(words) < 2 or words[1].removesuffix(".voice") not in ACOUSTICS:
                raise ValueError(f"{base}/targets.layout:{i} unknown acoustic track")
            track = words[1]
            stem = "targets" if track.endswith(".voice") else ACOUSTICS[track]
            result[track] = base / f"{stem}.rules"
    return result


def level_columns(lines, track):
    """Match only the selected column, including files with several independent programs."""
    column = None
    for i, line in enumerate(lines, 1):
        words = line.partition("#")[0].split()
        if not words:
            continue
        if words[0] in ("glottal", "frication", "excitation", "tilt"):
            column = words.index(track) + 1 if track in words[1:] else None
        elif column is not None:
            yield i, words, column


def formant_operands(lines, track):
    """Yield the declarations and level results for one formant, excluding span decisions."""
    column = None
    for i, line in enumerate(lines, 1):
        words = line.partition("#")[0].split()
        if not words:
            continue
        if words[0] == "frequency":
            yield i, words[1], words[2]
        elif words[0] in ("level", "span"):
            column = words.index(track) if words[0] == "level" and track in words else None
        elif column is not None:
            if words[0] == "alternate":
                # 'first' and 'last' can themselves be the name of the frequency.
                index = 2 if words[1] in ("first", "last") and words[2] not in ("when", "unless") else 1
                yield i, None, words[index]
            elif "->" in words:
                yield i, None, words[words.index("->") + column].partition("@")[0]


def level_names(lines, track):
    """Find a level's definition and direct dependencies, scoped to one track."""
    levels = {}
    references = {}
    if track in FORMANTS:
        for i, name, token in formant_operands(lines, track):
            names = {key for key in re.findall(r"(?:^|[(,])([a-z][a-z0-9-]*)(?=[,)]|$)", token) if key in levels}
            if names:
                references[i] = names
            if name is not None:
                levels[name] = (i, 2)
        return levels, references
    for i, words, column in level_columns(lines, track):
        if words[0] == "level":
            if column >= len(words):
                raise ValueError(f"line {i} missing {track} level")
            tokens = [words[column]]
            levels[words[1]] = (i, column)
        elif "->" in words:
            tokens = words[words.index("->") + 1:]
        else:
            continue
        for token in tokens:
            if token.startswith("third(") and token.endswith(")"):
                token = token[6:-1]
            if token not in levels:
                token = re.sub(r"[+-][0-9]+dB$", "", token)
            if token in levels:
                references.setdefault(i, set()).add(token)
    return levels, references


def level_uses(lines, track, name, limit, base):
    levels, references = level_names(lines, track)
    if name not in levels:
        raise ValueError(f"unknown level {name!r} for {track}")
    refs = [i for i, names in references.items() if name in names]
    print(f"{len(refs)} source lines directly use {name} on {track}, showing {min(limit, len(refs))}")
    source_view(lines, set(refs[:limit]), base, track)


def scope_lines(lines, track, name):
    """Follow a declaration through later aliases to the answers that use it."""
    if track in DURATIONS.values():
        if name.isdecimal():
            number = int(name)
            if not 1 <= number <= len(lines) or "->" not in lines[number - 1].partition("#")[0].split():
                raise ValueError(f"line {number} is not a duration answer")
            return {number}
        return duration_uses(lines, name)
    if name.isdecimal():
        number = int(name)
        if track in FORMANTS:
            answers = (i for i, key, _ in formant_operands(lines, track) if key is None)
        else:
            answers = (i for i, words, _ in level_columns(lines, track) if "->" in words)
        if number not in answers:
            raise ValueError(f"line {number} is not an answer for {track}")
        return {number}
    levels, references = level_names(lines, track)
    if name not in levels:
        raise ValueError(f"unknown level {name!r} for {track}")
    number, column = levels[name]
    if lines[number - 1].split()[column] == "-":
        raise ValueError(f"{name} omits {track} on line {number}")
    linked = {name}
    for level, (i, _) in levels.items():
        if references.get(i, set()) & linked:
            linked.add(level)
    declarations = {i for i, _ in levels.values()}
    return {i for i, names in references.items() if i not in declarations and names & linked}


def coverage(rows, selected, labels):
    """Project winning cells onto an inventory and keep partial entries distinct."""
    inside, outside, values = set(), set(), set()
    extra = False
    for row in rows:
        line, entry, low, high = map(int, row.split())
        if line not in selected:
            outside.add(entry)
            continue
        inside.add(entry)
        values.update(range(max(low, 0), min(high + 1, len(labels))))
        extra |= low < 0 or high >= len(labels)
    names = [labels[i] for i in sorted(values)]
    if extra:
        names.append("(other integer values)")
    return inside, inside & outside, names


def level_scope(prefix, inputs, lines, track, name):
    from inventory import rows
    selected = scope_lines(lines, track, name)
    sounds = ["pause" if "pause" in flags.split() else symbol
              for kind, symbol, flags in rows(inputs[-1].with_name("phones.tsv")) if kind == "sound"]
    stresses = ["none", "primary", "secondary", "mandarin"]
    summary = None
    for feature, labels in (("snd", sounds), ("stress", stresses)):
        command = [prefix / "host/clarus-datac", "--coverage", f"{track}/{feature}", *inputs]
        result = subprocess.run(command, check=True, stdout=subprocess.PIPE)
        entries, partial, values = coverage(result.stdout.splitlines(), selected, labels)
        if summary is None:
            summary = entries, partial
            print(f"{track} {name}  answer lines {len(selected)}, diagnostic entries {len(entries)} "
                  f"({len(partial)} partial)")
        elif summary != (entries, partial):
            raise ValueError("coverage differs between sound and stress reports")
        print(f"  {feature}  {' '.join(values) or '(no values)'}")


def uses(lines, name, limit, base):
    refs = sorted(duration_uses(lines, name))
    print(f"{len(refs)} source lines use {name}, showing {min(limit, len(refs))}")
    source_view(lines, set(refs[:limit]), base)


def source_view(lines, selected, base, track=None):
    """Show the enclosing conditions and the definitions used by these lines."""
    levels, dependencies = level_names(lines, track) if track in LEVELS or track in FORMANTS else ({}, {})
    scopes = []
    shown = set()
    groups = {}
    accent = track is not None and track.startswith("law-")
    shared = {} if accent or track in HEIGHTS.values() else definitions(base)
    referenced = set()
    lengths = {}
    section = None
    patterns = set()
    for i, line in enumerate(lines, 1):
        words = line.split()
        if not words or words[0].startswith("#"):
            continue
        if words[0] == "frequency":
            section = None
        elif words[0] in ("length", "adjustment"):
            lengths[words[1]] = i
        elif words[0] == "group":
            groups[words[1]] = i
        elif words[0] in ("levels", "classes"):
            groups["$" + words[1]] = i
        elif words[0] == "decline":
            section = None
        elif words[0] == "pattern":
            scopes.append(i)
            section = None
        elif accent and words[0] in ("height", "time"):
            section = i
        elif words[0] in HEIGHTS or words[0] in (
            "contour", "span", "hold", "adjust", "glottal", "frication", "excitation", "tilt", *DURATIONS
        ) or (words[0] == "level" and track not in LEVELS):
            section = i
        elif words[0] == "within" or (accent and words[0] == "if"):
            scopes.append(i)
        elif words[0] == "end":
            scopes.pop()
        if i in selected and scopes:
            top = lines[scopes[0] - 1].split()
            if top[0] == "pattern":
                patterns.add(top[1])
        caller = False
        if words[0] == "apply" and words[1] in patterns and section is not None:
            heading = lines[section - 1].split()
            caller = (any(HEIGHTS.get(name) == track for name in heading) or
                      (heading[0] == "adjust" and track.removesuffix(".voice") in heading[1:]))
        if i in selected or caller:
            if section is not None:
                shown.add(section)
            shown.update(scopes)
            shown.add(i)
    pending = list(shown)
    while pending:
        i = pending.pop()
        line = lines[i - 1].strip()
        for name in dependencies.get(i, ()):
            number, _ = levels[name]
            if number not in shown:
                shown.add(number)
                pending.append(number)
        if accent:
            continue
        if track in HEIGHTS.values():
            shown.update(groups[key] for key in re.findall(r"=\s*(\$\S+)", line) if key in groups)
            continue
        for name in sound_terms(line):
            if name in groups:
                shown.add(groups[name])
            elif name in shared:
                referenced.add(shared[name])
        if lengths:
            for name in length_names(line):
                number = lengths.get(name)
                if number is not None and number not in shown:
                    shown.add(number)
                    pending.append(number)
    for number, line in sorted(referenced):
        print(f"  groups.rules:{number}  {line}")
    for i in sorted(shown):
        mark = ">" if i in selected else " "
        print(f"{mark} {i:6}  {lines[i - 1]}")


def time_edit(line, change):
    """Replace one written point in a single-track excitation answer."""
    number, _, value = change.partition("=")
    if not re.fullmatch(r"[1-8]", number) or not re.fullmatch(
            r"(?:[A-Z][A-Z0-9]*(?:>[A-Z][A-Z0-9]*@[0-9]+/[0-9]+)?(?:[+-][0-9]+)?|\+[0-9]+ms)", value):
        raise ValueError("use POINT=TIME, for example 2=A+12 or 3=+1ms")
    # Levels start with a digit or a lowercase name. Both holds and
    # ordinary answers write one time token per emitted point.
    code = line.partition("#")[0]
    answer = code.partition("->")[2]
    times = [m for m in re.finditer(r"\S+", answer)
             if re.match(r"[A-Z+]|\battack\(", m.group())]
    if int(number) > len(times):
        raise ValueError(f"the winning answer has {len(times)} points")
    i = int(number) - 1
    if not i and value.startswith("+"):
        raise ValueError("the first point needs an absolute time anchor")
    token = times[i]
    offset = len(code) - len(answer)
    return line[:offset + token.start()] + value + line[offset + token.end():]


def excitation_points(reply, track):
    return re.findall(rf"^  {track} point (\d+), (\d+) at (\S+)$", reply, re.M)


def preview_time(command, lines, selected, track, before, change):
    if len(selected) != 1:
        raise ValueError("expected one winning excitation answer")
    number, = selected
    revised = lines.copy()
    revised[number - 1] = time_edit(lines[number - 1], change)
    with tempfile.TemporaryDirectory() as tmp:
        edited = Path(tmp) / command[-1].name
        edited.write_text("\n".join(revised) + "\n", encoding="utf-8")
        after = subprocess.run([*command[:-1], edited], check=True, text=True, stdout=subprocess.PIPE).stdout
    old, new = excitation_points(before, track), excitation_points(after, track)
    if (not old or [p[:2] for p in old] != [p[:2] for p in new] or
            before.splitlines()[0].partition("(entry ")[2] != after.splitlines()[0].partition("(entry ")[2]):
        raise ValueError("a time edit changed the levels or diagnostic entry")
    print(f"\nPreview for this input, line {number}  {revised[number - 1].strip()}")
    changes = 0
    for (index, level, earlier), (_, _, later) in zip(old, new):
        if earlier != later:
            print(f"  {track} point {index}, {level} dB  {earlier} -> {later}")
            changes += 1
    if not changes:
        print("  All point times are unchanged for this input")


def entry_context(layout, track, entry):
    """Use the same representative input for inspection, previews and scope queries."""
    from layout import Layout
    witness = next((v for i, v in Layout(layout).witnesses(track) if i == entry), None)
    if witness is None:
        raise ValueError(f"no reachable entry {entry} on {track}")
    return [f"{k}={v}" for k, v in witness.items()]


def explanation(prefix, inputs, track, context, entry):
    stage = inputs[-2].stem
    command = [prefix / "host/clarus-datac", "--explain", f"{stage}/{track}", *context, *inputs]
    reply = subprocess.run(command, check=True, text=True, stdout=subprocess.PIPE).stdout
    if not reply.strip():
        raise ValueError("the compiler did not explain this input")
    if entry is not None and f"(entry {entry} of " not in reply.splitlines()[0]:
        raise ValueError(f"expected entry {entry}, got {reply.splitlines()[0]}")
    return command, reply


def entry_line(prefix, inputs, track, lines, selector):
    """Resolve a diagnostic entry to the current answer line, preserving any endpoint."""
    if not selector.startswith("entry:"):
        return selector
    match = re.fullmatch(r"entry:([0-9]+)(\.[12])?", selector)
    if not match or (match[2] and track not in FORMANTS):
        raise ValueError("use entry:NUMBER with an optional .1 or .2 for a formant endpoint")
    entry = int(match[1])
    context = entry_context(inputs[-2], track, entry)
    _, reply = explanation(prefix, inputs, track, context, entry)
    # A formant can report both level and span. Tonal heights can
    # report a contour as well as an adjustment and a decline.
    if track in FORMANTS:
        label = r"^  level \S+"
    elif track in HEIGHTS.values() and "#: kind heights percent" not in lines:
        label = r", contour"
    else:
        label = r"^  (?:rule|otherwise) [0-9]+"
    pattern = label + r" \(" + re.escape(str(inputs[-1])) + r":([0-9]+)\)"
    matches = re.findall(pattern, reply, re.MULTILINE)
    if len(matches) != 1:
        raise ValueError(f"cannot identify one answer line for {track} entry {entry}, inspect --entry {entry}")
    print(f"{track} entry {entry} sample selects {inputs[-1]} line {matches[0]}")
    return matches[0] + (match[2] or "")


def explain(prefix, inputs, track, context, lines, entry, recorded=None, try_time=None):
    rules = inputs[-1]
    command, reply = explanation(prefix, inputs, track, context, entry)
    summary = reply.splitlines()[0]
    if recorded is not None:
        unit = "%" if track.startswith("law-") else ""
        if not summary.startswith(f"model/pitch {track}: {recorded}{unit} "):
            raise ValueError(f"recorded height {recorded}{unit} disagrees with {summary}, rebuild clarus-stage")
    print(summary)
    selected = set()
    for line in reply.splitlines():
        locations = re.findall(r"(?: \(|, |; )" + re.escape(str(rules)) + r":(\d+)\)", line)
        matches = {int(number) for number in locations}
        if matches:
            if line != summary:
                print(line)
            selected.update(matches)
    if not selected:
        raise ValueError("the compiler did not report source locations")
    if track in ("AV", "AH"):
        for index, level, time in excitation_points(reply, track):
            print(f"  {track} point {index}, {level} dB at {time}")
    print("\nWinning lines (>) and their enclosing conditions")
    source_view(lines, selected, rules.parent, track)
    if try_time is not None:
        preview_time(command, lines, selected, track, reply, try_time)


def timing_units(directory):
    for line in (directory / "timing.rules").read_text(encoding="utf-8").splitlines():
        words = line.split()
        if words[:1] == ["units-per-ms"] and len(words) > 1:
            units = int(words[1])
            if not 1 <= units <= 2147483647:
                raise ValueError("invalid units-per-ms setting")
            return units
    return 1


def duration_text(ticks, units):
    whole, remainder = divmod(int(ticks), units)
    if not remainder:
        return f"{whole}ms"
    fraction, extra = divmod(remainder * 10, units)
    return f"{ticks} ticks" if extra else f"{whole}.{fraction}ms"


def duration_amount(value, units):
    """Return whether this changes an adjustment instead of the base."""
    ratio = re.fullmatch(r"\*([0-9]+)/([0-9]+)", value)
    if ratio:
        if not all(1 <= int(part) <= 2147483647 for part in ratio.groups()):
            raise ValueError("use positive ratio terms up to 2147483647")
        return True
    m = re.fullmatch(r"([+-]?)([0-9]+)(?:\.([0-9]))?ms", value)
    if not m:
        raise ValueError("use NUMBERms, +NUMBERms, -NUMBERms or *NUM/DEN")
    ticks, remainder = divmod((int(m[2]) * 10 + int(m[3] or "0")) * units, 10)
    if remainder or ticks > 2147483647:
        raise ValueError(f"use an exact duration in whole ticks at {units} ticks/ms")
    return bool(m[1])


def duration_edit(lines, change, units):
    """Edit a literal base or an inline adjustment. Shared adjustments have their own names."""
    target, _, value = change.partition("=")
    if not re.fullmatch(r"[1-9][0-9]*", target) or int(target) > len(lines):
        raise ValueError("use LINE=VALUE for a duration answer")
    number = int(target)
    line = lines[number - 1]
    answer = re.search(r"->\s+(\S+)(?:\s+([+*-]\S+)\s+if\s+\S+|\s+with\s+(\S+))?\s*$", line.partition("#")[0])
    if not answer:
        raise ValueError(f"line {number} is not a duration answer")
    if duration_amount(value, units):
        if answer[3]:
            raise ValueError(f"edit the shared adjustment with --try '{answer[3]}={value}'")
        if not answer[2]:
            raise ValueError(f"line {number} has no conditional adjustment")
        start, end = answer.span(2)
    else:
        if not re.fullmatch(r"[0-9]+(?:\.[0-9])?ms", answer[1]):
            raise ValueError(f"line {number} has no literal base, edit the named length or the adjustment")
        start, end = answer.span(1)
    lines[number - 1] = line[:start] + value + line[end:]
    return f"line {number}  {line.strip()} -> {lines[number - 1].strip()}"


def decline_edit(lines, change):
    """Edit a file-local curve. Only the selected point is sampled."""
    m = re.fullmatch(r"([a-z][a-z0-9-]*)=([0-9]+),([0-9]+)", change)
    if not m or not 8 <= int(m[3]) <= int(m[2]) <= 2040:
        raise ValueError("use NAME=START,END in tenths of Hz with 8 <= END <= START <= 2040")
    name, start, end = m.groups()
    for i, line in enumerate(lines):
        words = line.split()
        if words[:2] == ["decline", name] and len(words) == 4:
            lines[i] = f"decline {name} {start} {end}"
            return (f"line {i + 1}  {name}  {words[2]},{words[3]} -> {start},{end}  "
                    "(curve shared within file, previewing one point)")
    raise ValueError(f"unknown decline curve {name!r} in this file")


def percent_edit(lines, change):
    """Edit a one-column pitch window level or one conditional change."""
    number, _, value = change.partition("=")
    if not re.fullmatch(r"[1-9][0-9]*", number) or int(number) > len(lines):
        raise ValueError("use LINE=HEIGHT% or LINE=+SHIFTpp")
    i = int(number) - 1
    match = re.fullmatch(r"(\s*(?:when .+|otherwise) -> )(-?[0-9]+%)(?: ([+-][0-9]+pp) if (\S+))?", lines[i])
    if not match:
        raise ValueError("choose a single pitch percentage on a result line")
    prefix, base, step, test = match.groups()
    if re.fullmatch(r"-?[0-9]+%", value):
        old, base = base, value
    elif step and re.fullmatch(r"[+-][0-9]+pp", value):
        old, step = step, value
    else:
        raise ValueError("use a whole percentage or a signed shift on a conditional height")
    level = int(base[:-1])
    delta = int(step[:-2]) if step else 0
    if (step and not delta) or max(abs(level), abs(level + delta)) > 32767:
        raise ValueError("use a nonzero shift and two heights between -32767% and 32767%")
    lines[i] = prefix + base + (f" {step} if {test}" if step else "")
    return f"line {number}  {old} -> {value}"


def contour_edit(lines, track, change):
    """Select the H column belonging to this pitch target on the given line."""
    line, _, value = change.partition("=")
    if (not re.fullmatch(r"[1-9][0-9]*", line) or int(line) > len(lines)
            or not re.fullmatch(r"-?[0-9]+", value) or not -16 <= int(value) <= 492 or int(value) % 4):
        raise ValueError("use LINE=H with a contour line and a multiple of four from -16 to 492")
    index = int(line) - 1
    headings = []
    for row in lines[:index]:
        words = row.split()
        if words and words[0] == "contour":
            headings = words[1:]
        elif words and (words[0] in HEIGHTS or words[0] == "pattern"):
            headings = []
    fields = lines[index].split()
    if (not fields or fields[0] not in ("when", "otherwise") or "->" not in fields
            or fields.index("->") + len(headings) + 1 != len(fields)):
        raise ValueError("choose a contour result line reported by --entry")
    for j, heading in enumerate(headings):
        if HEIGHTS.get(heading) == track:
            column = fields.index("->") + 1 + j
            old = fields[column]
            fields[column] = value
            lines[index] = " ".join(fields)
            return f"line {line}  {heading}  H {old} -> {value}"
    raise ValueError(f"line {line} does not control this pitch target")


def formant_edit(lines, track, change):
    """Edit a literal frequency on a selected level line, preserving any signed transform."""
    match = re.fullmatch(r"([1-9][0-9]*)(?:\.([12]))?=([0-9]+Hz)", change)
    if not match or int(match[1]) > len(lines) or int(match[3][:-2]) > 32767:
        raise ValueError("use LINE=NUMBERHz or LINE.ENDPOINT=NUMBERHz with a frequency from 0 to 32767 Hz")
    number, endpoint, value = match.groups()
    index = int(number) - 1
    for i in range(index - 1, -1, -1):
        header = lines[i].split()
        if header and header[0] in ("level", "span", "pattern"):
            break
    else:
        header = []
    line = lines[index]
    result = re.match(
        r"\s*(?:alternate\s+(?:(?:first|last)\s+(?!(?:when|unless)\b))?"
        r"|(?:when\s+.+?|otherwise)\s+->\s+)([^\s@]+)", line,
    )
    if header != ["level", track] or not result:
        raise ValueError(f"choose a level result for {track} reported by --entry")
    token = result[1]
    start = result.start(1)
    if token.startswith("glide("):
        start += len("glide(")
        token = token[len("glide("):].rsplit(",", 1)[0]
    points = token.split(",")
    if len(points) == 2 and not endpoint:
        raise ValueError("choose the first or last endpoint with LINE.1=NUMBERHz or LINE.2=NUMBERHz")
    if len(points) == 1 and endpoint:
        raise ValueError("use LINE=NUMBERHz for a single frequency")
    if endpoint == "2":
        start += len(points[0]) + 1
    point = points[1 if endpoint == "2" else 0]
    if point.startswith("alt(") and point.endswith(")"):
        start += len("alt(")
        point = point[len("alt("):-1]
    if re.fullmatch(r"[a-z][a-z0-9-]*", point) and point != "omit":
        raise ValueError(f"try {point}={value} to keep the shared frequency")
    if not re.fullmatch(r"[0-9]+Hz", point):
        raise ValueError(f"line {number} has no literal Hz value at that endpoint")
    lines[index] = line[:start] + value + line[start + len(point):]
    return f"line {number}  {line.strip()} -> {lines[index].strip()}"


def level_edit(lines, track, change):
    """Edit a literal in one column. Leave linked values to the compiler."""
    name, sep, value = change.partition("=")
    unit = "" if track in ("OQ", "DI") else "dB"
    literal = r"[0-9]{1,3}" + unit
    if not sep or not re.fullmatch(literal, value) or int(value.removesuffix(unit)) > 100:
        raise ValueError(f"use NAME=NUMBER{unit} with a level from 0 to 100")
    levels, _ = level_names(lines, track)
    if name not in levels:
        raise ValueError(f"unknown level {name!r} for {track}")
    number, column = levels[name]
    line = lines[number - 1]
    field = list(re.finditer(r"\S+", line))[column]
    old = field.group()
    if old == "-":
        raise ValueError(f"{name} omits {track} on line {number}")
    if not re.fullmatch(literal, old):
        raise ValueError(f"change the source of {old} on {track} to keep its relationship intact")
    lines[number - 1] = line[:field.start()] + value + line[field.end():]
    return f"line {number}  {track} {name}  {old} -> {value}"


def named_edit(source, lines, change, group, timing, units):
    name, sep, value = change.partition("=")
    kind = "length" if timing else "frequency"
    if group:
        if not sep or not value.strip() or len(value.splitlines()) != 1:
            raise ValueError("use NAME=FEATURES with one line of conditions")
        if any(line.split()[:2] == ["group", name] for line in lines):
            raise ValueError(f"{name} has a local definition in {source}")
        kind = "group"
        source = source.with_name("groups.rules")
        lines = source.read_text(encoding="utf-8").splitlines()
        value = "where " + value.strip()
    elif timing:
        for i, line in enumerate(lines):
            if line.split()[:2] == ["adjustment", name]:
                if not duration_amount(value, units):
                    raise ValueError("use a signed duration or *NUM/DEN for an adjustment")
                field = list(re.finditer(r"\S+", line))[2]
                lines[i] = line[:field.start()] + value + line[field.end():]
                return source, lines, f"line {i + 1}  {name}  {field.group()} -> {value}"
        if not sep or not re.fullmatch(r"[0-9]+(?:\.[0-9])?ms", value):
            raise ValueError("use NAME=NUMBERms with at most one decimal place")
        whole, _, fraction = value[:-2].partition(".")
        ticks, remainder = divmod((int(whole) * 10 + int(fraction or "0")) * units, 10)
        if remainder or not 1 <= ticks <= 2147483647:
            raise ValueError(f"use a positive length expressible in whole ticks at {units} ticks/ms")
    elif not sep or not re.fullmatch(r"[0-9]+Hz", value) or int(value[:-2]) > 32767:
        raise ValueError("use NAME=NUMBERHz with a frequency from 0 to 32767 Hz")
    for number, line in enumerate(lines):
        words = line.split()
        if words[:2] == [kind, name]:
            break
    else:
        raise ValueError(f"unknown {kind} {name!r} in {source}")
    if not group and not timing and not re.fullmatch(r"[0-9]+Hz", words[2]):
        raise ValueError(f"change an endpoint of {words[2]} to keep its relationship intact")

    lines[number] = f"{kind} {name} {value}"
    return source, lines, f"line {number + 1}  {name}  {' '.join(words[2:])} -> {value}"


def preview(prefix, inputs, track, lines, change, limit, group=False):
    height = track in HEIGHTS.values()
    timing = track in DURATIONS.values()
    stage = inputs[-2].stem
    source = inputs[-1]
    units = timing_units(source.parent) if timing else 1
    decline = height and change[:1].isalpha()
    percent = height and "#: kind heights percent" in lines
    if percent:
        note = percent_edit(lines, change)
    elif height:
        note = decline_edit(lines, change) if decline else contour_edit(lines, track, change)
    elif timing and not group and change[:1].isdigit():
        note = duration_edit(lines, change, units)
    elif track in FORMANTS and not group and change[:1].isdigit():
        note = formant_edit(lines, track, change)
    elif track in LEVELS and not group:
        note = level_edit(lines, track, change)
    else:
        source, lines, note = named_edit(source, lines, change, group, timing, units)
    queries, entries, skipped = entry_queries(inputs[-2], [(track, None)])
    batch = "".join(queries).encode()
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        edited = base / source.name
        edited.write_text("\n".join(lines) + "\n", encoding="utf-8")
        before = evaluate_sources(prefix, inputs, stage, batch)
        revised = [edited if path == source else path for path in inputs]
        after = evaluate_sources(prefix, revised, stage, batch, preview=group)
    print(f"{source} {note}")
    changes = Counter()
    examples = {}
    for entry, a, b in zip(entries, before, after, strict=True):
        x, y = a.decode().split(), b.decode().split()
        if (min(len(x), len(y)) < 3 or x[0] != "=" or y[0] != "=" or x[-1] != f"@{entry}" or x[-1] != y[-1]
                or ((timing or height) and (len(x) != 3 or len(y) != 3))
                or (not height and not timing and not group and (len(x) != len(y) or x[1] != y[1]))):
            raise ValueError(f"shape or diagnostic changed at entry {entry}  {a!r} -> {b!r}")
        if x != y:
            if timing:
                pair = (duration_text(x[1], units), duration_text(y[1], units))
            elif percent:
                pair = (f"{x[1]}%", f"{y[1]}%")
            elif decline:
                old, new = int(x[1]), int(y[1])
                if (old & 127) != (new & 127):
                    raise ValueError(f"unexpected change to H at entry {entry}")
                pair = (f"v10 {(old >> 7) * 8}", f"v10 {(new >> 7) * 8}")
            elif height:
                old, new = int(x[1]), int(y[1])
                if old >> 7 != new >> 7:
                    raise ValueError(f"unexpected change to v10 at entry {entry}")
                pair = (f"H {(old & 127) * 4 - 16}", f"H {(new & 127) * 4 - 16}")
            elif group:
                pair = ("shape " + " ".join(x[1:-1]), "shape " + " ".join(y[1:-1]))
            else:
                pair = (" ".join(x[2:-1]), " ".join(y[2:-1]))
            changes[pair] += 1
            examples.setdefault(pair, entry)
    print(f"{changes.total()} of {len(entries)} reference samples changed, {skipped} unreachable reference entries")
    for pair, count in changes.most_common(limit):
        unit = "case" if count == 1 else "cases"
        print(f"  {pair[0]} -> {pair[1]}   ({count} {unit}, example --entry {examples[pair]})")
    if len(changes) > limit:
        print(f"  {len(changes) - limit} more changes grouped by value")


def pitch_source(rule, outputs, constants):
    """Decode CLARUS_PITCH_RULE in model/pitch.h and the rank fallback in pitch.c."""
    roles = ("ordinary", "first", "nuclear", "final", "nuclear-final", "only", "pause")
    cls, entry = divmod(rule, 65536)
    role, rank = divmod(cls, 4)
    if not 0 <= role < len(roles):
        raise ValueError(f"unknown pitch class {cls}")
    target = f"{roles[role]}.{rank + 1}"
    if entry == 65534:
        return target, "accents.rules", None
    if entry == 65535:
        return target, "forced", None
    for i in range(rank, -1, -1):
        heading = f"{roles[role]}.{i + 1}"
        key = HEIGHTS.get(heading)
        if key and key in outputs and "t" + key[1:] in outputs:
            if heading in constants:
                return target, "pitch.rules", None
            return target, heading, entry
    raise ValueError(f"no height and placement for {target}, rebuild clarus-stage")


def spoken_rows(records, number):
    """Keep local times visibly attached to the stretch where the clock started."""
    separate = len({record.stretch for record in records.values()}) > 1
    previous = None
    for record in records.values() if number is None else [records[number]]:
        if separate and record.stretch != previous:
            print(f"# Stretch {record.stretch} (times from the start of this stretch)")
            previous = record.stretch
        yield record


def pitch_view(base, points, number):
    if number is not None and number not in points:
        raise ValueError(f"no pitch point {number} in this text")
    with (base / "pitch.layout").open(encoding="utf-8") as layout:
        outputs = {row.split()[1] for row in layout if row.startswith("map ")}
    settings = (base / "pitch.rules").read_text(encoding="utf-8")
    constants = {f"{role}.3" for role in re.findall(r"^(\w+)-third-height ", settings, re.M)}
    files = dict(height_files(base))
    print("point  time_ms     Hz    seg  target            height source            entry")
    for pt in spoken_rows(points, number):
        target, source, entry = pitch_source(pt.rule, outputs, constants)
        label = "-" if entry is None else str(entry)
        file = source
        if entry is not None:
            if source not in files:
                raise ValueError(f"no editable height program for {source} in {base}")
            file = files[source].name
            if source != target:
                file += f" ({source})"
        print(f"{pt.number:5}  {pt.time:7} {pt.tenths / 10:6.1f}  {pt.segment:5}  {target:16}  {file:23}  {label}")
        if number is not None:
            if entry is not None:
                return source, entry
            if source == "accents.rules":
                if pt.height is None:
                    raise ValueError("missing accent inputs, rebuild clarus-stage")
                return pt.height.source, None
            elif source == "pitch.rules":
                return target.split(".")[0] + ".3", None
    return "pitch", None


def spoken_context(parser, args, base):
    from spoken import trace

    listing = args.track in ("phones", "segments", "pitch")
    if args.track in ("segments", "pitch") and args.segment is not None:
        parser.error("select a duration or acoustic track with --segment")
    if not listing and args.track not in DURATIONS and args.track.removesuffix(".voice") not in ACOUSTICS:
        parser.error("--text requires phones, segments, pitch, a duration or an acoustic track")
    if not listing and args.segment is None:
        parser.error("select --segment N from the segments listing")
    try:
        records = trace(args.prefix, args.language, args.text, args.wav,
                        pitch=args.track == "pitch", phones=args.track == "phones")
        if args.language == "plpl":
            print("Polish inputs only. The default voice blends these with a US English rendering.")
        if args.track == "phones":
            from phone_view import explain_phone
            number = args.phone
            if args.segment is not None:
                number = next((n for n, phone in records.items() if args.segment in phone.segments), None)
                if number is None:
                    raise ValueError(f"no phone produced segment {args.segment}, pauses have no input phone")
            if number is not None and number not in records:
                raise ValueError(f"no phone {number} in this text")
            print("phone  input   segments      start_ms  sounds")
            for phone in spoken_rows(records, number):
                print(phone.summary())
            if number is not None:
                local = args.try_local_action is not None
                explain_phone(args.prefix, base, records, number,
                              args.try_local_action if local else args.try_action, args.try_spelling, local=local)
            return []
        if args.track == "pitch":
            args.track, args.entry = pitch_view(base, records, args.point)
            if args.track == "pitch":
                return []
            height = records[args.point].height
            args.recorded = height.value
            print("\nHeight selected with the inputs from this recording")
            return height.context(base / "pitch.layout")
        if args.segment is not None and args.segment not in records:
            raise ValueError(f"no segment {args.segment} in this text")
        print("  seg  sound    start_ms  dur_ms lead_ms  duration   transition")
        for segment in spoken_rows(records, args.segment):
            print(segment.summary())
        if listing:
            return []
        segment = records[args.segment]
        if args.track.endswith(".voice"):
            print("Voice code for this input. The voice may use the shared adjustment instead.")
        stage = "timing" if args.track in DURATIONS else "targets"
        return segment.context(base / f"{stage}.layout", args.track)
    except subprocess.CalledProcessError:
        parser.exit(1, f"{parser.prog} failed  a trace or compiler command reported an error\n")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{parser.prog} failed  {exc}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("language", help="language directory name, e.g. fifi")
    parser.add_argument("track", help="transition, consonant, nucleus, pitch role.rank, acoustic track, "
                                     "track.voice, targets, groups, pitch or segments")
    parser.add_argument("context", nargs="*", help="feature=value pairs for clarus-datac")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--text", help="trace plain text with the installed clarus-stage")
    parser.add_argument("--wav", type=Path, help="save the same --text rendition to a new WAV file")
    parser.add_argument("--phone", type=int, help="input number from the phones listing for --text")
    pronunciation = parser.add_mutually_exclusive_group()
    pronunciation.add_argument("--try-action", metavar="ACTION", help="preview a phoneme rule answer in this text")
    pronunciation.add_argument("--try-local-action", metavar="ACTION", help="preview a change at just this apply site")
    pronunciation.add_argument("--try-spelling", metavar="SOUNDS", help="preview a base spelling or silent in this text")
    parser.add_argument("--segment", type=int, help="sound number from the segments listing for --text")
    parser.add_argument("--point", type=int, help="point number from the pitch listing for --text")
    parser.add_argument("--try-time", metavar="POINT=TIME",
                        help="preview a time on the winning AV or AH answer for this input")
    mode.add_argument("--entry", type=int, help="inspect one feasible input for a diagnostic entry")
    mode.add_argument("--try", dest="change", metavar="NAME=VALUE",
                      help="preview a level, length, frequency by name or LINE[.1|.2]=NUMBERHz, "
                           "duration LINE=[+|-]NUMBERms, adjustment NAME=*NUM/DEN or NAME=+NUMBERms, "
                           "pitch LINE=NUMBER%% or LINE=+SHIFTpp, "
                           "contour LINE=H or decline NAME=START,END. Use entry:NUMBER in place of LINE "
                           "to select the answer for one matching input")
    mode.add_argument("--try-group", metavar="NAME=FEATURES", help="preview a shared group on this track")
    mode.add_argument("--uses", metavar="NAME", help="show references to a level, frequency, length, adjustment or shared group")
    mode.add_argument("--scope", metavar="NAME_OR_LINE",
                      help="show possible sounds and stresses for a level, frequency, duration, answer line or entry:NUMBER")
    parser.add_argument("--limit", type=int, default=8, help="number of changes or references to show")
    parser.add_argument("--members", action="store_true", help="show the sounds in each shared group")
    parser.add_argument("--prefix", type=Path, default=Path("zig-out"), help="installation with host/clarus-datac")
    args = parser.parse_intermixed_args()
    if args.phone is not None and args.segment is not None:
        parser.error("select either --phone or --segment")
    if args.phone is not None and args.track != "phones":
        parser.error("--phone requires the phones listing")
    if any(v is not None for v in (args.try_action, args.try_local_action, args.try_spelling)):
        if args.track != "phones" or (args.phone is None and args.segment is None):
            parser.error("a pronunciation preview requires phones --text with --phone or --segment")
    if args.try_time is not None and (args.track not in ("AV", "AH") or
                                      any(x is not None for x in (args.change, args.try_group, args.uses, args.scope))):
        parser.error("--try-time requires AV or AH with an entry, spoken segment or feature context")
    if args.members and args.track != "groups":
        parser.error("--members applies to groups")
    if args.scope is not None and args.track not in LEVELS and args.track not in FORMANTS and args.track not in DURATIONS:
        parser.error("--scope requires a timed acoustic track, formant or duration")
    if args.context and any(x is not None for x in (args.text, args.entry, args.change, args.try_group, args.uses, args.scope)):
        parser.error("a feature context cannot be combined with --text, --entry, --try, --try-group, --uses or --scope")
    if args.limit < 1 or not re.fullmatch(r"[a-z]{4}", args.language):
        parser.error("use a positive limit and a four-letter language directory name")
    if any(not re.fullmatch(r"\w+=\S+", s) for s in args.context):
        parser.error("expected feature=value")
    base = Path("lang") / args.language / "data"
    inputs = [base / f for f in ("phones.tsv", "mouth.tsv", "codes-core.tsv", "codes.tsv")]
    args.recorded = None
    if args.point is not None and args.track != "pitch":
        parser.error("--point requires the pitch listing")
    if args.text is None:
        if args.track in ("phones", "segments", "pitch") or args.segment is not None or args.wav is not None:
            parser.error("phones, segments, pitch, --phone, --segment, --point and --wav require --text")
    else:
        args.context = spoken_context(parser, args, base)
        if args.track in ("phones", "segments", "pitch"):
            return
    if args.track == "targets":
        if args.context or args.change is not None or args.try_group is not None or args.entry is not None or args.uses is not None:
            parser.error("targets lists the available tracks, select a track to inspect it")
        try:
            files = {}
            for track, source in acoustic_sources(base).items():
                files.setdefault(source.name, []).append(track)
            for name, tracks in files.items():
                print(f"{name:20} {' '.join(tracks)}")
        except (OSError, ValueError) as exc:
            parser.exit(1, f"{parser.prog} failed  {exc}\n")
        return
    if args.track == "groups":
        if args.context or args.change is not None or args.try_group is not None or args.entry is not None:
            parser.error("groups accepts --uses NAME, --members and --limit")
        try:
            group_uses(base, args.uses, args.limit, args.prefix if args.members else None)
        except (OSError, ValueError, subprocess.CalledProcessError) as exc:
            parser.exit(1, f"{parser.prog} failed  {exc}\n")
        return
    if args.track in DURATIONS:
        stage, source = "timing", base / f"{args.track}.rules"
        args.track = DURATIONS[args.track]
    elif args.recorded is not None and args.track.startswith("law-"):
        stage, source = "pitch", base / "accents.rules"
    elif args.recorded is not None and args.entry is None:
        stage, source = "pitch", base / "pitch.rules"
        args.track = HEIGHTS[args.track]
        args.context = []
    elif args.track in HEIGHTS:
        if args.uses is not None or args.try_group is not None:
            parser.error("pitch heights accept --entry, --try with a height or curve, or a feature context")
        try:
            stage, source = "pitch", height_source(base, args.track)
        except (OSError, ValueError) as exc:
            parser.exit(1, f"{parser.prog} failed  {exc}\n")
        args.track = HEIGHTS[args.track]
    else:
        if args.track.removesuffix(".voice") not in ACOUSTICS:
            parser.error(f"unknown track {args.track!r}")
        try:
            source = acoustic_sources(base).get(args.track)
        except (OSError, ValueError) as exc:
            parser.exit(1, f"{parser.prog} failed  {exc}\n")
        if source is None:
            parser.error(f"{args.language} has no {args.track} program")
        stage = "targets"
        if args.uses is not None and args.track not in LEVELS and args.track not in FORMANTS:
            parser.error("--uses applies to groups, sound lengths, frequencies and named acoustic levels")
        if args.change is not None and args.track not in LEVELS and args.track not in FORMANTS:
            parser.error("--try requires a named level, frequency, duration or pitch setting")
    inputs.extend(path for path in stage_rules(base, stage) if path != source)
    inputs.extend([base / f"{stage}.layout", source])
    try:
        lines = inputs[-1].read_text(encoding="utf-8").splitlines()
        if args.scope is not None:
            selector = entry_line(args.prefix, inputs, args.track, lines, args.scope)
            level_scope(args.prefix, inputs, lines, args.track, selector)
            return
        if args.uses is not None:
            if args.track in LEVELS or args.track in FORMANTS:
                level_uses(lines, args.track, args.uses, args.limit, base)
            else:
                uses(lines, args.uses, args.limit, base)
            return
        if args.try_group is not None:
            preview(args.prefix, inputs, args.track, lines, args.try_group, args.limit, group=True)
            return
        if args.change is not None:
            change = args.change
            if args.track not in LEVELS:
                target, sep, value = change.partition("=")
                change = entry_line(args.prefix, inputs, args.track, lines, target) + sep + value
            preview(args.prefix, inputs, args.track, lines, change, args.limit)
            return
        if args.entry is not None and args.recorded is None:
            args.context = entry_context(inputs[-2], args.track, args.entry)
            print("One matching input  " + (" ".join(args.context) or "default feature values"))
        explain(args.prefix, inputs, args.track, args.context, lines, args.entry, args.recorded, args.try_time)
    except subprocess.CalledProcessError:
        parser.exit(1, f"{parser.prog} failed  clarus-datac reported an error\n")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{parser.prog} failed  {exc}\n")


if __name__ == "__main__":
    main()
