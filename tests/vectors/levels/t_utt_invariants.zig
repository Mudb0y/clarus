//! t_utt_invariants BUILD_DIR -- the invariants of a stretch are one list in three places.
//!
//! src/utt/utt.h lists every invariant clarus_stretch_check holds, by the words the check answers
//! with; src/utt/utt.c is the check; tests/unit/t_utt_check.c has, for each, a stretch that
//! breaks it and nothing before it. This holds the three to each other by those words, so that
//! an invariant cannot be added to the check without being listed, or listed without a fixture
//! that shows the check refusing it.

const std = @import("std");
const harness = @import("harness");

/// Quoted texts, quotes included; `sortUnique` leaves them as `sort -u` does.
const Set = std.ArrayList([]const u8);

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_utt_invariants");
    var listed: Set = .empty;
    var checked: Set = .empty;
    var fixtures: Set = .empty;

    var it = harness.lines(try t.read("src/utt/utt.h"));
    while (it.next()) |line| {
        // ^ \*   "[^"]*"
        if (quoted(line, " *   ")) |q| try listed.append(t.arena, q);
    }
    // FAIL("[^"]*"), wherever it stands, as often as it stands
    const check = try t.read("src/utt/utt.c");
    var at: usize = 0;
    while (std.mem.findPos(u8, check, at, "FAIL(")) |start| {
        at = start + 1;
        const q = quoted(check[start..], "FAIL(") orelse continue;
        const end = start + "FAIL(".len + q.len;
        if (end >= check.len or check[end] != ')') continue;
        try checked.append(t.arena, q);
        at = end + 1;
    }
    it = harness.lines(try t.read("tests/unit/t_utt_check.c"));
    while (it.next()) |line| {
        if (fixture(line)) |q| try fixtures.append(t.arena, q);
    }
    for ([_]*Set{ &listed, &checked, &fixtures }) |set| sortUnique(set);

    const n = checked.items.len;
    if (n < 30) t.reportErr("only {d} invariants found in src/utt/utt.c: the patterns of this test no longer fit", .{n});
    if (!sameKeys(&listed, &checked)) {
        t.reportErr("src/utt/utt.h and src/utt/utt.c do not list the same invariants (< listed, > checked):", .{});
        printDifference(&listed, &checked);
    }
    if (!sameKeys(&checked, &fixtures)) {
        t.reportErr("an invariant has no fixture in tests/unit/t_utt_check.c, or a fixture names none " ++
            "(< checked, > fixtures):", .{});
        printDifference(&checked, &fixtures);
    }
    t.finish("{d} invariants: listed, checked and each broken by a fixture", .{n});
}

/// `"[^"]*"` right after `prefix` at the start of `text`, quotes included.
fn quoted(text: []const u8, prefix: []const u8) ?[]const u8 {
    if (!std.mem.startsWith(u8, text, prefix)) return null;
    const rest = text[prefix.len..];
    if (rest.len == 0 or rest[0] != '"') return null;
    const close = std.mem.findScalarPos(u8, rest, 1, '"') orelse return null;
    if (std.mem.findScalar(u8, rest[1..close], '\n') != null) return null;
    return rest[0 .. close + 1];
}

/// The quoted text of a line `^    { CLARUS_CHK_[A-Z]*, *b_[a-z0-9_]*, *"[^"]*"`.
fn fixture(line: []const u8) ?[]const u8 {
    const head = "    { CLARUS_CHK_";
    if (!std.mem.startsWith(u8, line, head)) return null;
    var i = head.len;
    while (i < line.len and std.ascii.isUpper(line[i])) i += 1;
    if (i == line.len or line[i] != ',') return null;
    i += 1;
    while (i < line.len and line[i] == ' ') i += 1;
    if (!std.mem.startsWith(u8, line[i..], "b_")) return null;
    i += 2;
    while (i < line.len and (std.ascii.isLower(line[i]) or std.ascii.isDigit(line[i]) or line[i] == '_')) i += 1;
    if (i == line.len or line[i] != ',') return null;
    i += 1;
    while (i < line.len and line[i] == ' ') i += 1;
    return quoted(line[i..], "");
}

/// Sorts bytewise and drops repeats.
fn sortUnique(set: *Set) void {
    std.mem.sort([]const u8, set.items, {}, lessThan);
    var kept: usize = 0;
    for (set.items) |item| {
        if (kept != 0 and std.mem.eql(u8, set.items[kept - 1], item)) continue;
        set.items[kept] = item;
        kept += 1;
    }
    set.shrinkRetainingCapacity(kept);
}

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn contains(set: *const Set, item: []const u8) bool {
    for (set.items) |x| {
        if (std.mem.eql(u8, x, item)) return true;
    }
    return false;
}

fn sameKeys(a: *const Set, b: *const Set) bool {
    if (a.items.len != b.items.len) return false;
    for (a.items, b.items) |x, y| {
        if (!std.mem.eql(u8, x, y)) return false;
    }
    return true;
}

/// What one list has that the other lacks, as diff marks it: "< " for the first, "> " for the
/// second.
fn printDifference(a: *const Set, b: *const Set) void {
    for (a.items) |k| {
        if (!contains(b, k)) std.debug.print("< {s}\n", .{k});
    }
    for (b.items) |k| {
        if (!contains(a, k)) std.debug.print("> {s}\n", .{k});
    }
}
