//! A switch changes timing behavior while retaining the reference entry numbers.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_transitions");
    const datac = t.program("host/clarus-datac");
    const dir = "lang/frca/data/";
    const layout = dir ++ "timing.layout";
    const sheet = "tests/expected/frca/timing.expected";
    const source = dir ++ "timing.rules";
    const inputs = [_][]const u8{ dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", layout, sheet };
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const pack = t.fmt("{s}/transition.pack", .{t.tmp});
    const rules = try t.read(source);
    const check = try t.run(&([_][]const u8{ datac, "--check", source } ++ inputs), .{});
    for ([_][]const u8{ "split matches", "lead.target matches" }) |line| {
        if (check.status != 0 or std.mem.find(u8, check.stdout, line) == null)
            t.report("missing proof {s} {s}", .{ check.stdout, check.stderr });
    }
    const trace = try t.run(&([_][]const u8{ datac, "--explain", "timing/lead.target", source } ++ inputs ++ [_][]const u8{ "v_head=65", "snd_prev=w", "p_type=8", "snd_next=0" }), .{});
    for ([_][]const u8{ "1  (entry 8 of 17", "pitch target on", "timing.rules:", "v_head = 65 >= 65" }) |message| {
        if (trace.status != 0 or std.mem.find(u8, trace.stdout, message) == null)
            t.report("missing target detail {s} {s}", .{ trace.stdout, trace.stderr });
    }
    const queries =
        \\lead.target v_head=64 snd_prev=38 p_type=8 snd_next=0
        \\lead.target v_head=65 snd_prev=38 p_type=8 snd_next=0
        \\lead.target v_head=66 snd_prev=38 p_type=8 snd_next=1
        \\
    ;
    const original = try t.run(&([_][]const u8{ datac, "--eval", "timing", source } ++ inputs), .{ .stdin = queries });
    if (original.status != 0 or !std.mem.eql(u8, original.stdout, "= 0 @6\n= 1 @8\n= 0 @9\n"))
        t.report("wrong head threshold {s}", .{original.stdout});
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, rules, "head-size=at-least-65", "head-size=at-least-64"));
    const compile = try t.run(&([_][]const u8{ datac, "-o", pack, edit } ++ inputs), .{});
    if (compile.status != 0) t.report("unable to edit transition {s}", .{compile.stderr});
    const changed = try t.run(&.{ datac, "--eval", "timing", "--pack", pack }, .{ .stdin = queries });
    if (changed.status != 0 or !std.mem.eql(u8, changed.stdout, "= 1 @6\n= 1 @8\n= 0 @9\n"))
        t.report("changed transition lost its entry {s}", .{changed.stdout});
    const diff = try t.run(&([_][]const u8{ datac, "--check", edit } ++ inputs), .{});
    if (diff.status != 1 or std.mem.find(u8, diff.stderr, "differs from timing model") == null)
        t.report("failed to find changed threshold {s}", .{diff.stderr});

    // Include a pending neighbor, an unlisted value and the known edge.
    const gb = "split snd=1 stress=2 snd_next=27 snd_prev2=16 ju_before=-2147483648 pos_syl=-2147483648 nucleus=-2147483648 snd_next3=";
    const us = "lead.target snd=12 pos_syl=-2147483648 w_accent=-2 snd_prev=29 stress_prev=1 snd_next=36 w_to_end=2 snd_next2=15 ju_before=2 snd_next3=";
    const ko = "split ju_before=1 snd=8 onset=0\nsplit ju_before=2 snd=8 onset=0\nsplit ju_before=1 snd=8 onset=1\n";
    for ([_]struct { []const u8, []const u8, []const u8 }{
        .{ "engb", gb ++ "65533\n" ++ gb ++ "65534\n" ++ gb ++ "65535\n", "= 1 @161\n= 0 @169\n= 1 @161\n" },
        .{ "enus", us ++ "65533\n" ++ us ++ "65534\n" ++ us ++ "65535\n", "= 0 @529\n= 1 @608\n= 1 @608\n" },
        .{ "kokr", ko, "= 1 @0\n= 0 @12\n= 0 @1\n" },
    }) |case| {
        const d = t.fmt("lang/{s}/data/", .{case[0]});
        const r = try t.run(&.{
            datac,                            "--eval",                    "timing",                       t.fmt("{s}phones.tsv", .{d}),    t.fmt("{s}mouth.tsv", .{d}),
            t.fmt("{s}codes-core.tsv", .{d}), t.fmt("{s}codes.tsv", .{d}), t.fmt("{s}timing.rules", .{d}), t.fmt("{s}timing.layout", .{d}), t.fmt("tests/expected/{s}/timing.expected", .{d[5..9]}),
        }, .{ .stdin = case[1] });
        if (r.status != 0 or !std.mem.eql(u8, r.stdout, case[2]))
            t.report("unexpected transition results for {s} {s} {s}", .{ case[0], r.stdout, r.stderr });
    }
    const first = std.mem.find(u8, rules, "\npauses\n") orelse return error.MissingPauses;
    const prefix = rules[0..first];
    const sample =
        \\transitions
        \\transition-parts
        \\  when sound=a -> divided
        \\  otherwise -> single
        \\
    ;
    try t.write(edit, t.fmt("{s}\n{s}", .{ prefix, sample }));
    const split = try t.run(&([_][]const u8{ datac, "--explain", "timing/split", edit } ++ inputs ++ [_][]const u8{"snd=a"}), .{});
    if (split.status != 0 or std.mem.find(u8, split.stdout, "divided transition") == null)
        t.report("missing divided transition {s} {s}", .{ split.stdout, split.stderr });
    const bad = [_][]const u8{
        "transitions\n",                                                     "transitions\ntransition-target\notherwise -> 1ms",
        "transitions\ntransition-parts\notherwise -> on",                    "transitions\ntransition-target\notherwise -> single",
        "transitions\ntransition-target\nlength short 7ms\notherwise -> on", "transitions\ntransition-target\nwhen mark=under-comma -> on\notherwise -> off",
        "transitions\ntransition-parts\nwhen sound=a -> single",             "transitions\ntransition-parts\notherwise -> single\ntransition-parts\notherwise -> divided",
        "pauses\nboundary\notherwise -> 50ms\ntransitions\n",                "pauses\ntransition-parts\notherwise -> single",
        "transitions\nclosing\notherwise -> 25ms",                           "transitions\ntransition-target\nwhen sound=a -> on\nwhen sound=a -> off\notherwise -> off",
    };
    for (bad) |body| {
        try t.write(edit, t.fmt("{s}\n{s}\n", .{ prefix, body }));
        const result = try t.run(&([_][]const u8{ datac, "-o", pack, edit } ++ inputs), .{});
        if (result.status != 1) t.report("expected refusal for {s}, got {?d} {s}", .{ body, result.status, result.stderr });
    }
    t.finish("checked transition switches, entries, edits and {d} refusals", .{bad.len});
}
