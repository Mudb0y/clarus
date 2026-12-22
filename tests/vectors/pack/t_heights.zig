//! Ranked pitch heights in the authored and serialized language.
const std = @import("std");
const harness = @import("harness");

fn inputs(comptime tag: []const u8) [6][]const u8 {
    const dir = "lang/" ++ tag ++ "/data/";
    return .{ dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "pitch.layout", "tests/expected/" ++ tag ++ "/pitch.expected" };
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_heights");
    const datac = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/heights.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const check = [_][]const u8{ datac, "--check", edit };
    const compile = [_][]const u8{ datac, "-o", pack, edit };
    const pl = inputs("plpl");
    const source = try t.read("lang/plpl/data/heights.rules");
    const clause = "when phrase-type=statement -> 45% 35%";
    const pos = std.mem.find(u8, source, clause) orelse return error.MissingClause;
    const line = 1 + std.mem.countScalar(u8, source[0..pos], '\n');
    const location = t.fmt("edit.rules:{d}", .{line});
    try t.write(edit, source);
    const clean = try t.run(&(check ++ pl), .{});
    if (clean.status != 0) t.report("height comparison failed {s} {s}", .{ clean.stdout, clean.stderr });
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, clause, "when phrase-type=statement -> -37% 137%"));
    const diff = try t.run(&(check ++ pl), .{});
    if (diff.status != 1 or std.mem.count(u8, diff.stderr, location) != 2 or std.mem.count(u8, diff.stderr, "p_type=0") != 2)
        t.report("expected two points to change {s}", .{diff.stderr});
    const build = try t.run(&(compile ++ pl), .{});
    if (build.status != 0) t.report("edited heights failed {s}", .{build.stderr});
    for ([_][]const u8{ "pitch/h-l0", "pitch/h-l1" }, [_][]const u8{ "height -37%", "height 137%" }) |role, expected| {
        const explain = [_][]const u8{ datac, "--explain", role, "p_type=0" };
        const src = try t.run(&(explain ++ pl ++ [_][]const u8{edit}), .{});
        const blob = try t.run(&(explain ++ [_][]const u8{ "--pack", pack }), .{});
        if (std.mem.find(u8, src.stdout, location) == null)
            t.report("lost the paired source line {s}", .{src.stdout});
        for ([_]@TypeOf(src){ src, blob }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, expected) == null or std.mem.find(u8, r.stdout, "entry 0 of 6") == null)
                t.report("wrong height {s} {s} {s}", .{ role, r.stdout, r.stderr });
        }
    }

    const header = source[0 .. std.mem.find(u8, source, "\n\n").? + 2];
    const de_header = try std.mem.replaceOwned(u8, t.arena, header, "plpl", "dede");
    const valid =
        \\final.1
        \\when next-height<-12% -> -32767%
        \\when next-height=-12..-1% -> -5%
        \\when next-height>=1% -> 32767%
        \\otherwise -> 0%
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ de_header, valid }));
    for ([_]i32{ -13, -12, -1, 0, 1 }, [_]i32{ -32767, -5, -5, 0, 32767 }) |next, value| {
        const probe = [_][]const u8{ datac, "--explain", "pitch/h-l0", edit, t.fmt("h_next={d}", .{next}) } ++ inputs("dede");
        const r = try t.run(&probe, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, t.fmt("height {d}%", .{value})) == null)
            t.report("signed interval at {d} {s} {s}", .{ next, r.stdout, r.stderr });
    }
    try t.write(edit, t.fmt("{s}final.1\notherwise -> -5% +12pp if next-height=-12..-1%\n", .{de_header}));
    for ([_]i32{ -13, -12, -1, 0 }, [_]i32{ -5, 7, 7, -5 }) |next, value| {
        const probe = [_][]const u8{ datac, "--explain", "pitch/h-l0", edit, t.fmt("h_next={d}", .{next}) } ++ inputs("dede");
        const r = try t.run(&probe, .{});
        if (!r.ok() or std.mem.find(u8, r.stdout, t.fmt("height {d}%", .{value})) == null)
            t.report("bad pitch change at {d} {s} {s}", .{ next, r.stdout, r.stderr });
    }
    for ([_][]const u8{
        "0% +0pp", "0% 1pp", "0% +2%", "32767% +1pp", "-32767% -1pp", "10% -7p", "10% +2.5pp",
    }) |value| {
        try t.write(edit, t.fmt("{s}final.1\notherwise -> {s} if next-height>=1%\n", .{ de_header, value }));
        const probe = [_][]const u8{ datac, "-o", pack, edit } ++ inputs("dede");
        const r = try t.run(&probe, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, edit) == null)
            t.report("accepted invalid height adjustment {s} {s}", .{ value, r.stderr });
    }
    const zh = inputs("zhcn");
    const tones = try t.read("lang/zhcn/data/heights.rules");
    const tonal = tones[0 .. std.mem.find(u8, tones, "\n\n").? + 2];
    try t.write(edit, t.fmt("{s}first.1\nwhen next-tone=under-32770 -> tone 1352 -4\notherwise -> tone 2040 492\n", .{tonal}));
    const build_tones = try t.run(&(compile ++ zh), .{});
    if (build_tones.status != 0) t.report("tone build failed {s}", .{build_tones.stderr});
    for ([_][]const u8{ "tone_next=32769", "tone_next=32770" }, [_][]const u8{ "tone 1352 -4", "tone 2040 492" }, [_][]const u8{ "21635 ", "32767 " }) |test_arg, pair, code| {
        const r = try t.run(&.{ datac, "--explain", "pitch/h-f0", "--pack", pack, test_arg }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, pair) == null or std.mem.find(u8, r.stdout, code) == null)
            t.report("wrong tone pair at {s} {s} {s}", .{ test_arg, r.stdout, r.stderr });
    }
    const bad = [_][]const u8{
        "final.0\notherwise -> 25%",         "final.1 final.2\notherwise -> 25%",                          "final.1\notherwise -> 45% 35%",
        "final.1\notherwise -> 10",          "final.1\notherwise -> 32768%",                               "final.1\notherwise -> -32768%",
        "final.1\notherwise -> tone 1352 4", "final.1\nwhen next-height=-1..-2% -> 10%\notherwise -> 20%", "final.1\nwhen next-height>=0 -> 10%\notherwise -> 20%",
    };
    for (bad) |replacement| {
        try t.write(edit, t.fmt("{s}{s}\n", .{ header, replacement }));
        const r = try t.run(&(compile ++ pl), .{});
        if (r.status != 1) t.report("accepted {s}", .{replacement});
    }
    for ([_][]const u8{ "13%", "tone 1350 4", "tone 1352 -17", "tone 1352 3", "tone 2048 4", "tone 1352 496", "tone 1352" }) |action| {
        try t.write(edit, t.fmt("{s}first.1\notherwise -> {s}\n", .{ tonal, action }));
        const r = try t.run(&(compile ++ zh), .{});
        if (r.status != 1) t.report("accepted {s}", .{action});
    }
    const wrong_header = try std.mem.replaceOwned(u8, t.arena, tonal, "heights tonal", "heights percent");
    try t.write(edit, t.fmt("{s}first.1\notherwise -> 100%\n", .{wrong_header}));
    const wrong = try t.run(&(compile ++ zh), .{});
    if (wrong.status != 1 or std.mem.find(u8, wrong.stderr, "height units disagree") == null)
        t.report("missed the tonal model mismatch {s}", .{wrong.stderr});
    t.finish("checked paired heights, signed intervals, tone pairs and invalid edits", .{});
}
