"""Follow a live segment VM choice back to the spelling and context in realise.rules."""

import csv
from dataclasses import dataclass
from pathlib import Path
import re
import subprocess
import tempfile
import textwrap

from inventory import CATEGORIES, rows


def symbol(names, index):
    if not 0 <= index < len(names):
        raise ValueError(f"unknown inventory or category index {index}")
    return names[index]


def context(row, phones):
    """Translate the live input to the named fields of --explain segments/seg."""
    stress = ("none", "primary", "secondary", "mandarin")
    position = ("only", "first", "mid", "last")
    fields = [
        ("phone", "ph", phones), ("previous", "ph_prev", phones), ("next", "ph_next", phones),
        ("boundary", "ju_before", CATEGORIES["juncture"]), ("stress", "stress", stress),
        ("next-class", "cls_next", CATEGORIES["class"]),
    ]
    if row["kind"] == "instruction":
        fields.extend([
            ("two-back", "ph_prev2", phones), ("two-ahead", "ph_next2", phones),
            ("three-ahead", "ph_next3", phones), ("previous-class", "cls_prev", CATEGORIES["class"]),
            ("after", "ju_after", CATEGORIES["juncture"]), ("previous-stress", "stress_prev", stress),
            ("next-stress", "stress_next", stress), ("in-syllable", "pos_syl", position),
            ("in-word", "pos_word", position), ("in-phrase", "pos_phrase", position),
            ("syllable-size", "syl_nph", None), ("phone-index", "ph_in_syl", None),
        ])
    elif row["kind"] != "clause":
        raise ValueError(f"unknown segment decision {row['kind']}")
    for name, field, labels in fields:
        value = int(row[field])
        if labels is not None:
            value = "edge" if value == 65535 else symbol(labels, value)
        yield f"{name}={value}"


def spelling(record, phones, sounds):
    """Decode the full result including the marked source and the rule's link flag."""
    if not record or not 0 <= record[0] <= 3 or len(record) != 1 + record[0] * 3:
        raise ValueError(f"invalid segment record {record}")
    for i in range(1, len(record), 3):
        sound, source, flags = record[i:i + 3]
        name = symbol(sounds, sound)
        origin = "-" if source == -1 else "inserted" if source == -2 else symbol(phones, source)
        onset = symbol(("-", "h", "glottal", "hh", "-"), flags)
        suffix = symbol(("", "/aspirate", "/glottal", "/double-h", "/linked"), flags)
        marked = name if source == -1 else f"{name}={origin}"
        yield (name, origin, onset), marked + suffix


@dataclass
class Phone:
    number: int
    stretch: int
    name: str
    segments: range
    start: int | None
    output: str
    decision: str
    inputs: tuple[str, ...]
    record: tuple[int, ...]

    def summary(self):
        time = "-" if self.start is None else str(self.start)
        ids = ",".join(map(str, self.segments)) or "-"
        return f"{self.number:5}  {self.name:7} {ids:13} {time:>8}  {self.output}"


def inventory(base):
    entries = list(rows(base / "phones.tsv"))
    return tuple([r[1] for r in entries if r[0] == kind] for kind in ("phoneme", "sound"))


def read_phones(plan, trace, base):
    """Use recorded ranges, including empty ones. Check each sound against L3."""
    phones, sounds = inventory(base)
    pending = {}
    with plan.open(encoding="latin1", newline="") as source:
        for seg in csv.DictReader(source, delimiter="\t", quoting=csv.QUOTE_NONE):
            if seg["syll"] != "-":
                key = int(seg["seg"])
                if key in pending:
                    raise ValueError(f"duplicate segment {key}")
                pending[key] = seg
    records = {}
    with trace.open(encoding="ascii", newline="") as source:
        for number, row in enumerate(csv.DictReader(source, delimiter="\t", quoting=csv.QUOTE_NONE)):
            record = tuple(map(int, row["record"].split(",")))
            first = int(row["first_seg"])
            output = []
            start = None
            for index, (expected, marked) in enumerate(spelling(record, phones, sounds), first):
                seg = pending.pop(index, None)
                if (not seg or (seg["utt"], seg["stretch"]) != (row["utt"], row["stretch"]) or
                        (seg["sound"], seg["of"], seg["onset"]) != expected):
                    raise ValueError(f"phone {number} disagrees with segment {index}, check the build and inventory")
                if index == first:
                    start = int(seg["start_ms"])
                output.append(marked)
            records[number] = Phone(number, int(row["stretch"]), symbol(phones, int(row["ph"])),
                                    range(first, first + record[0]), start, " ".join(output) or "silent",
                                    f"{row['kind']} {int(row['decision'])}", tuple(context(row, phones)), record)
    if pending:
        raise ValueError(f"missing phone for segment {min(pending)}, rebuild clarus-stage with the rule VM")
    if not records:
        raise ValueError("the text produced no input phones")
    return records


def query(prefix, base, path, phone, *, verify):
    command = [prefix / "host/clarus-datac", "--explain", "segments/seg",
               base / "phones.tsv", base / "mouth.tsv", path, *phone.inputs]
    lines = subprocess.check_output(command, text=True).splitlines()
    record = tuple(map(int, lines[-1].removeprefix("record ").split()))
    if verify and (record != phone.record or not any(line.startswith(phone.decision + "  ") for line in lines)):
        raise ValueError(f"phone {phone.number} disagrees with the source, rebuild clarus-stage")
    locations = {}
    for line in lines:
        kind, _, location = line.partition(" ")
        if kind in ("spelling", "apply", "within", "action"):
            locations[int(location.rsplit(":", 1)[1])] = kind
    if "spelling" not in locations.values():
        raise ValueError("the compiler did not report a spelling")
    return locations, record


def show_source(path, lines, locations):
    """Include the enclosing phone block and definitions of the selected groups."""
    groups = {}
    block = None
    selected = locations.copy()
    for i, line in enumerate(lines, 1):
        words = line.split()
        if words[:1] == ["group"]:
            groups[words[1]] = i
        if words and words[0] in ("on", "pattern"):
            block = i, words[0]
        if i in locations and block is not None:
            selected[block[0]] = block[1]
    pending = list(selected)
    while pending:
        code = lines[pending.pop() - 1].partition("#")[0]
        for name in re.findall(r"\$([^,\s]+)", code):
            if name in groups and groups[name] not in selected:
                selected[groups[name]] = "group"
                pending.append(groups[name])
    print(f"\n{path}")
    for i in sorted(selected):
        print(f"{selected[i]:9} {i:5}  {lines[i - 1]}")


def edit(lines, locations, phone, action, replacement):
    """Change one answer or split one phone out of a shared copy/prefix declaration."""
    kind = "action" if action is not None else "spelling"
    value = action if action is not None else replacement
    if not value.strip() or len(value.splitlines()) != 1 or any(c in value for c in "\r\n#\0"):
        raise ValueError("write one nonempty answer without comments")
    number = next((i for i, role in locations.items() if role == kind), None)
    if number is None:
        raise ValueError("this phone uses its default spelling, use --try-spelling")
    original, _, comment = lines[number - 1].partition("#")
    suffix = "  #" + comment if comment else ""
    if kind == "action":
        left, arrow, _ = original.partition("->")
        if not arrow and original.split()[:1] != ["otherwise"]:
            raise ValueError(f"no editable action at line {number}")
        before = left + arrow if arrow else original[:original.index("otherwise")] + "otherwise"
        changed = [before + " " + value.strip() + suffix]
    else:
        words = original.split()
        changed = []
        if words[0] in ("copy", "prefix"):
            first = 2 if words[0] == "prefix" else 1
            rest = [w for w in words[first:] if w != phone.name]
            if rest:
                changed.append(" ".join(words[:first] + rest) + suffix)
                suffix = ""
        if value.strip() == "silent":
            changed.append(f"silent {phone.name}" + suffix)
        else:
            op = "trace" if words[0] == "trace" else "spell"
            changed.append(f"{op} {phone.name} {value.strip()}" + suffix)
    return number, changed


def local_action(lines, locations, action_line, changed):
    """Replace one apply statement with an edited copy of its pattern body."""
    site = next((i for i, role in locations.items() if role == "apply"), None)
    if site is None:
        raise ValueError("this action is not in an applied pattern, use --try-action")
    call = lines[site - 1]
    name = call.split()[1]
    indent = call[:len(call) - len(call.lstrip())]
    first = None
    depth = 0
    for i, row in enumerate(lines, 1):
        words = row.partition("#")[0].split()
        if first is None:
            if words == ["pattern", name]:
                first = i
        elif words[:1] == ["within"]:
            depth += 1
        elif words == ["end"]:
            if depth:
                depth -= 1
            elif first < action_line < i:
                body = lines[first:action_line - 1] + changed + lines[action_line:i - 1]
                return site, textwrap.indent(textwrap.dedent("\n".join(body)), indent).splitlines()
            else:
                break
    raise ValueError(f"cannot locate action {action_line} in pattern {name}")


def explain_phone(prefix, base, records, number, action=None, replacement=None, *, local=False):
    """Check the selected spelling and preview edits in the recorded input contexts."""
    selected = records[number]
    path = base / "realise.rules"
    lines = path.read_text(encoding="utf-8").splitlines()
    locations, _ = query(prefix, base, path, selected, verify=True)
    print(f"\nVerified {selected.decision}")
    print(textwrap.fill(" ".join(selected.inputs), width=88, break_on_hyphens=False))
    show_source(path, lines, locations)
    if action is None and replacement is None:
        return
    line, changed = edit(lines, locations, selected, action, replacement)
    winner = line
    if local:
        line, changed = local_action(lines, locations, winner, changed)
    print(f"\nPreview of line {line}")
    for row in changed:
        print(row)
    phones, sounds = inventory(base)
    count = affected = 0
    with tempfile.TemporaryDirectory() as tmp:
        revised = Path(tmp) / path.name
        revised.write_text("\n".join(lines[:line - 1] + changed + lines[line:]) + "\n", encoding="utf-8")
        # A pattern or link-next list can put one action at several offsets.
        multiple = ("apply" in locations.values() or
                    lines[winner - 1].partition("#")[0].rstrip().endswith("link-next"))
        for phone in records.values():
            if replacement is not None and phone.name != selected.name:
                continue
            if action is not None and not multiple and phone.decision != selected.decision:
                continue
            if phone is not selected:
                other, _ = query(prefix, base, path, phone, verify=True)
                if action is not None and other.get(winner) != "action":
                    continue
                if local and other.get(line) != "apply":
                    continue
            _, record = query(prefix, base, revised, phone, verify=False)
            count += 1
            if record != phone.record:
                output = " ".join(mark for _, mark in spelling(record, phones, sounds)) or "silent"
                print(f"  phone {phone.number} ({phone.name})  {phone.output} -> {output}")
                affected += 1
    print(f"{affected} of {count} uses in this text change before timing")
