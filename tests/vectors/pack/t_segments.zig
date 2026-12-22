//! Exercise the rule compiler, its counterexample and the saved-pack inspector.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_segments");
    const datac = t.program("host/clarus-datac");
    const phones = "lang/jajp/data/phones.tsv";
    const mouth = "lang/jajp/data/mouth.tsv";
    const rules = "lang/jajp/data/realise.rules";
    const cases = "tests/expected/jajp/realise.expected";
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const edit = t.fmt("{s}/example.rules", .{t.tmp});
    const original = try t.read(rules);
    const check = try t.run(&.{ datac, "--check", rules, phones, cases, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "matching contexts") == null)
        t.report("comparison failed {s}", .{check.stderr});

    const build = try t.run(&.{ datac, "-o", pack, phones, mouth, rules }, .{});
    if (build.status != 0) t.report("compiling the standalone program failed {s}", .{build.stderr});
    const explain = try t.run(&.{ datac, "--explain", "segments/seg", "--pack", pack, "phone=a", "previous=h" }, .{});
    if (explain.status != 0 or std.mem.find(u8, explain.stdout, "sound a  source none  onset aspirate") == null)
        t.report("unexpected explanation {s} {s}", .{ explain.stdout, explain.stderr });
    const trace = try t.run(&.{ datac, "--explain", "segments/seg", phones, mouth, rules, "phone=a", "previous=h" }, .{});
    const pos = std.mem.find(u8, original, "-> aspirate") orelse return error.MissingAspiration;
    const line = 1 + std.mem.countScalar(u8, original[0..pos], '\n');
    const action = t.fmt("action " ++ rules ++ ":{d}\n", .{line});
    if (trace.status != 0 or !std.mem.startsWith(u8, trace.stdout, "spelling " ++ rules ++ ":") or
        std.mem.find(u8, trace.stdout, action) == null or !std.mem.endsWith(u8, trace.stdout, explain.stdout))
        t.report("missing source location {s} {s}", .{ trace.stdout, trace.stderr });

    const us = "lang/enus/data/";
    const english = try t.run(&.{ datac, "-o", pack, us ++ "phones.tsv", us ++ "mouth.tsv", us ++ "realise.rules" }, .{});
    if (english.status != 0) t.report("compiling English failed {s}", .{english.stderr});
    const probes = [_]struct { phone: []const u8, previous: []const u8, guard: []const u8, message: []const u8 }{
        .{ .phone = "F", .previous = "i", .guard = "stress=primary", .message = "sound F  source t  onset plain" },
        .{ .phone = "F", .previous = "i", .guard = "stress=secondary", .message = "sound F  source d  onset plain" },
        .{ .phone = "c", .previous = "X", .guard = "next-class=liquid", .message = "sound c  source none  onset glottal" },
        .{ .phone = "c", .previous = "X", .guard = "next-class=edge", .message = "sound c  source none  onset plain" },
    };
    for (probes) |case| {
        const ph = t.fmt("phone={s}", .{case.phone});
        const prev = t.fmt("previous={s}", .{case.previous});
        const r = try t.run(&.{ datac, "--explain", "segments/seg", "--pack", pack, ph, prev, case.guard }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case.message) == null)
            t.report("expected '{s}', got {s} {s}", .{ case.message, r.stdout, r.stderr });
    }

    const bad = [_]struct { from: []const u8, to: []const u8, message: []const u8 }{
        .{ .from = "spell Q f", .to = "spell Q nonexistent", .message = "unencodable sound" },
        .{ .from = "spell Q f", .to = "spell a a", .message = "duplicate spelling" },
        .{ .from = "spell Q f", .to = "", .message = "missing spelling" },
        .{ .from = "otherwise plain", .to = "", .message = "final otherwise" },
        .{ .from = "previous h", .to = "phone h", .message = "repeated context field" },
        .{ .from = "previous h", .to = "previous $missing", .message = "undefined group" },
        .{ .from = "previous h", .to = "stress loud", .message = "unknown stress" },
        .{ .from = "previous h", .to = "next-class imaginary", .message = "unknown next-class" },
        .{ .from = "-> aspirate", .to = "-> from nonexistent", .message = "unknown phoneme" },
        .{ .from = "otherwise plain", .to = "when stress secondary next-class stop -> glottal\notherwise plain", .message = "stress secondary, next-class stop" },
        .{ .from = "-> aspirate", .to = "-> glottal", .message = "differs at phone" },
    };
    for (bad) |case| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, original, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", edit, phones, cases, mouth }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, case.message) == null)
            t.report("expected '{s}', got {s}", .{ case.message, r.stderr });
    }
    t.finish("checked standalone compilation, inspection, equivalence and {d} refusals", .{bad.len});
}
