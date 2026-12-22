//! Test edits and first-match priority independently of the model checker.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_accents");
    const datac = t.program("host/clarus-datac");
    const es = "lang/esus/data/";
    const phones = es ++ "phones.tsv";
    const mouth = es ++ "mouth.tsv";
    const layout = es ++ "pitch.layout";
    const sheet = "tests/expected/esus/pitch.expected";
    const rules = es ++ "accents.rules";
    const source = try t.read(rules);
    const file = t.fmt("{s}/example.rules", .{t.tmp});
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const check = try t.run(&.{ datac, "--check", rules, layout, sheet, phones, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "law-l matches 8 ordered rows") == null or
        std.mem.find(u8, check.stdout, "law-fb matches 8 ordered rows") == null)
        t.report("shared reference checks {s} {s}", .{ check.stdout, check.stderr });
    const trace = try t.run(&.{ datac, "--explain", "pitch/law-l", phones, layout, sheet, mouth, rules, "words-left=1", "clash=yes" }, .{});
    if (trace.status != 0 or std.mem.find(u8, trace.stdout, "60% (entry 0 of 1, rule 1,") == null or
        std.mem.find(u8, trace.stdout, "accents.rules:") == null or std.mem.find(u8, trace.stdout, "clash=yes") == null)
        t.report("missing source or outer condition {s} {s}", .{ trace.stdout, trace.stderr });
    // Same pair of input vectors, two different layouts. The short form
    // selects a clash in US Spanish. The long form selects a German low.
    const raw = "trace=0,1,1,0,0,0,0,0,0,1,0,4,0,1,0,0" ++
        ",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0";
    const short = try t.run(&.{ datac, "--explain", "pitch/law-l", phones, layout, sheet, mouth, rules, raw }, .{});
    if (short.status != 0 or !std.mem.eql(u8, short.stdout, trace.stdout))
        t.report("short accent trace {s} {s}", .{ short.stdout, short.stderr });
    const de = "lang/dede/data/";
    const long = try t.run(&.{ datac, "--explain", "pitch/law-l", de ++ "phones.tsv", de ++ "pitch.layout", "tests/expected/dede/pitch.expected", de ++ "mouth.tsv", de ++ "accents.rules", raw }, .{});
    if (long.status != 0 or std.mem.find(u8, long.stdout, "50% (entry 0 of 1, rule 1,") == null)
        t.report("long accent trace {s} {s}", .{ long.stdout, long.stderr });
    for ([_][]const u8{ "trace=1", raw ++ ",0", raw ++ "x", raw ++ "32768" }) |bad| {
        const r = try t.run(&.{ datac, "--explain", "pitch/law-l", phones, layout, sheet, mouth, rules, bad }, .{});
        if (r.status == 0 or std.mem.find(u8, r.stderr, "invalid accent height trace") == null)
            t.report("invalid trace {s} {s}", .{ r.stdout, r.stderr });
    }
    const queries = "law-l\nlaw-fb\nlaw-h\nlaw-i0\nlaw-i1\ntime-h\ntime-l\ntime-fb\ntime-end\n";
    const before = try t.run(&.{ datac, "--eval", "pitch", phones, mouth, layout, sheet }, .{ .stdin = queries });
    const after = try t.run(&.{ datac, "--eval", "pitch", phones, mouth, layout, sheet, rules }, .{ .stdin = queries });
    if (before.status != 0 or after.status != 0 or before.stdout.len == 0 or !std.mem.eql(u8, before.stdout, after.stdout))
        t.report("expanded records changed {s} {s}", .{ before.stderr, after.stderr });

    const height = try std.mem.replaceOwned(u8, t.arena, source, "words-left=1 -> 60%", "words-left=1 -> -5%");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, height, "30% of here.following-lead", "45% of next.vowel"));
    const edit = try t.run(&.{ datac, "-o", pack, phones, mouth, file, layout, sheet }, .{});
    if (edit.status != 0) t.report("editing program {s}", .{edit.stderr});
    const cases = [_]struct { name: []const u8, test1: []const u8, test2: []const u8, value: []const u8 }{
        .{ .name = "pitch/law-l", .test1 = "clash=yes", .test2 = "words-left=1", .value = "law-l: -5%" },
        .{ .name = "pitch/law-fb", .test1 = "clash=yes", .test2 = "words-left=1", .value = "law-fb: -5%" },
        .{ .name = "pitch/law-l", .test1 = "clash=no", .test2 = "words-left=1", .value = "law-l: 10%" },
        .{ .name = "pitch/law-l", .test1 = "clash=yes", .test2 = "words-left=0", .value = "law-l: 40%" },
        .{ .name = "pitch/time-h", .test1 = "coda=2", .test2 = "closed=yes", .value = "time-h: model" },
        .{ .name = "pitch/time-h", .test1 = "coda=0", .test2 = "closed=yes", .value = "time-h: 45% of next.vowel" },
    };
    for (cases) |case| {
        const r = try t.run(&.{ datac, "--explain", case.name, "--pack", pack, case.test1, case.test2 }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case.value) == null)
            t.report("expected '{s}', got {s} {s}", .{ case.value, r.stdout, r.stderr });
    }
    // Two originally distinct openings can be deliberately given the same height.
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "otherwise -> 80%", "otherwise -> 50%"));
    const same = try t.run(&.{ datac, "-o", pack, phones, mouth, file, layout, sheet }, .{});
    if (same.status != 0) t.report("duplicate compiled answers {s}", .{same.stderr});
    for ([_][]const u8{ "pitch/law-i0", "pitch/law-i1" }) |key| {
        const r = try t.run(&.{ datac, "--explain", key, "--pack", pack }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, "50% (entry 0 of 1") == null)
            t.report("shared answers {s} {s}", .{ r.stdout, r.stderr });
    }
    const bad = [_]struct { from: []const u8, to: []const u8, message: []const u8 }{
        .{ .from = "words-left=1 -> 60%", .to = "words-left=1 -> 59%", .message = "differs from pitch model" },
        .{ .from = "when coda=1", .to = "when coda=2", .message = "differs from pitch model" },
        .{ .from = "if clash=yes", .to = "if clash=maybe", .message = "invalid or repeated condition" },
        .{ .from = "words-left=1 -> 60%", .to = "clash=no -> 60%", .message = "repeated condition" },
        .{ .from = "when coda=1", .to = "when coda=128", .message = "invalid or repeated condition" },
        .{ .from = "if clash=yes", .to = "if clash=yes\n  end", .message = "empty accent block" },
        .{ .from = "height opening", .to = "height misspelling", .message = "invalid or repeated" },
        .{ .from = "fallback-low stress-low", .to = "fallback-low opening", .message = "does not share" },
        .{ .from = "fallback-low stress-low", .to = "fallback-low", .message = "missing accent target" },
        .{ .from = "30% of here.following-lead", .to = "101% of here.vowel", .message = "percentage of a named span" },
        .{ .from = "here.following-lead", .to = "nowhere", .message = "percentage of a named span" },
        .{ .from = "otherwise -> 80%", .to = "otherwise -> -32767%", .message = "height percentage" },
        .{ .from = "otherwise -> 80%", .to = "otherwise -> 80%\nend", .message = "unmatched end" },
        .{ .from = "otherwise -> 80%", .to = "", .message = "finish the preceding" },
        .{ .from = "origin measured", .to = "origin authored", .message = "authored" },
    };
    for (bad) |case| {
        try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", phones, mouth, layout, sheet, file }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, case.message) == null)
            t.report("expected '{s}' for '{s}', got {s}", .{ case.message, case.from, r.stderr });
    }
    t.finish("checked shared targets, ordered rows, fallbacks, signed edits and {d} refusals", .{bad.len});
}
