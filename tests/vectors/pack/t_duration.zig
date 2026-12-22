//! Check the source of each setting, edited builds and independent reference checks.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_duration");
    const datac = t.program("host/clarus-datac");
    const pt = "lang/ptbr/data/";
    const phones = pt ++ "phones.tsv";
    const mouth = pt ++ "mouth.tsv";
    const layout = pt ++ "timing.layout";
    const sheet = "tests/expected/ptbr/timing.expected";
    const rules = pt ++ "timing.rules";
    const edit = t.fmt("{s}/example.rules", .{t.tmp});
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const original = try t.read(rules);
    const check = try t.run(&.{ datac, "--check", rules, pt ++ "codes-core.tsv", pt ++ "codes.tsv", phones, layout, sheet, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "7 matching duration settings") == null)
        t.report("comparison failed {s}", .{check.stderr});
    const explain = try t.run(&.{ datac, "--explain", "timing/pause.mark", pt ++ "codes-core.tsv", pt ++ "codes.tsv", phones, layout, sheet, mouth, rules }, .{});
    if (explain.status != 0 or std.mem.find(u8, explain.stdout, "pause.mark: 500") == null or
        std.mem.find(u8, explain.stdout, "timing.rules:") == null)
        t.report("wrong unit or source {s} {s}", .{ explain.stdout, explain.stderr });

    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, original, "50 ms", "41 ms"));
    const build = try t.run(&.{ datac, "-o", pack, pt ++ "codes-core.tsv", pt ++ "codes.tsv", phones, mouth, edit, layout, sheet }, .{});
    if (build.status != 0) t.report("compiling an edit failed {s}", .{build.stderr});
    const outputs = [_]struct { name: []const u8, message: []const u8 }{
        .{ .name = "timing/pause.mark", .message = "pause.mark: 410" },
        .{ .name = "timing/pause.voice", .message = "pause.voice: 41" },
    };
    for (outputs) |case| {
        const r = try t.run(&.{ datac, "--explain", case.name, "--pack", pack }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case.message) == null or
            std.mem.find(u8, r.stdout, "fixed value") == null)
            t.report("unexpected explanation {s} {s}", .{ r.stdout, r.stderr });
    }

    const bad = [_]struct { from: []const u8, to: []const u8, message: []const u8 }{
        .{ .from = "50 ms", .to = "41 ms", .message = "differs from timing model" },
        .{ .from = "50 ms", .to = "50", .message = "invalid value or unit" },
        .{ .from = "units-per-ms 10", .to = "", .message = "needs the timing model's units-per-ms" },
        .{ .from = "units-per-ms 10", .to = "units-per-ms 0", .message = "invalid value or unit" },
        .{ .from = "minimum-transition", .to = "stop-transition", .message = "invalid value or unit" },
        .{ .from = "minimum-transition", .to = "minimum-interior", .message = "repeated duration setting" },
        .{ .from = "50 ms", .to = "2147483647 ms", .message = "exceeds the model's range" },
        .{ .from = "origin measured", .to = "origin authored", .message = "authored" },
    };
    for (bad) |case| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, original, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", edit, pt ++ "codes-core.tsv", pt ++ "codes.tsv", phones, layout, sheet, mouth }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, case.message) == null)
            t.report("expected '{s}', got {s}", .{ case.message, r.stderr });
    }
    const de = "lang/dede/data/";
    const german = try t.read(de ++ "timing.rules");
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, german, "\npauses\n", "\nvoice-change-pause 50 ms\npauses\n"));
    const branch = try t.run(&.{ datac, "-o", pack, edit, de ++ "codes-core.tsv", de ++ "codes.tsv", de ++ "phones.tsv", de ++ "mouth.tsv", de ++ "timing.layout", "tests/expected/dede/timing.expected" }, .{});
    if (branch.status != 1 or std.mem.find(u8, branch.stderr, "expected a fixed timing output 'pause.voice'") == null)
        t.report("tried to replace a contextual output {s}", .{branch.stderr});
    t.finish("checked duration settings, edited units, references and {d} refusals", .{bad.len + 1});
}
