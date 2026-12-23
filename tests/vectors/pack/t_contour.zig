//! A tonal base inherits H from exactly one source line over its entire input region.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_contour");
    const dc = t.program("host/clarus-datac");
    const dir = "lang/zhcn/data/";
    const data = [_][]const u8{ dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "pitch.layout", "tests/expected/zhcn/pitch.expected" };
    const pack = t.fmt("{s}/tones.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const src = try t.read(dir ++ "heights-nuclear.rules");
    const header = src[0 .. std.mem.find(u8, src, "\n\n").? + 2];
    const compile = [_][]const u8{ dc, "-o", pack, edit } ++ data;
    const matched = [_][]const u8{ dc, "--explain", "pitch/h-n2", "tone=2", "item_count=3", "p_nsyl=5", "syl_in_phrase=2", edit } ++ data;
    const clause = "when tone=under-3 -> 244";
    const at = std.mem.find(u8, src, clause) orelse return error.MissingClause;
    const line = 1 + std.mem.countScalar(u8, src[0..at], '\n');
    const location = t.fmt("contour ({s}:{d})", .{ edit, line });
    for ([_][]const u8{ clause, "when tone=under-3 -> 72" }, [_][]const u8{ "tone 1168 248", "tone 1168 76" }, [_]u8{ 0, 1 }) |replacement, pair, i| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, src, clause, replacement));
        const explain = try t.run(&matched, .{});
        if (explain.status != 0 or std.mem.find(u8, explain.stdout, location) == null or
            std.mem.find(u8, explain.stdout, pair) == null or std.mem.find(u8, explain.stdout, "entry 27 of 2073") == null)
            t.report("lost contour or offset {s} {s}", .{ explain.stdout, explain.stderr });
        const check = try t.run(&([_][]const u8{ dc, "--check", edit } ++ data), .{});
        if (check.status != i or (i == 1 and std.mem.find(u8, check.stderr, "h-n2 differs") == null))
            t.report("wrong contour check {s}", .{check.stderr});
    }

    const paired =
        \\contour first.1 first.2
        \\when tone=2 -> -16 492
        \\otherwise -> 72 76
        \\
        \\first.1 first.2
        \\when tone=2 -> base 0 2040
        \\otherwise -> base 1232 1240
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, paired }));
    const build = try t.run(&compile, .{});
    if (build.status != 0) t.report("paired contours failed {s}", .{build.stderr});
    for ([_][]const u8{ "pitch/h-f0", "pitch/h-f1" }, [_][]const u8{ "tone 0 -16", "tone 2040 492" }, [_][]const u8{ "tone 1232 72", "tone 1240 76" }) |key, equal, other| {
        for ([_][]const u8{ "tone=-1", "tone=2", "tone=65535" }, [_][]const u8{ other, equal, other }) |input, want| {
            const answer = try t.run(&.{ dc, "--explain", key, "--pack", pack, input }, .{});
            if (answer.status != 0 or std.mem.find(u8, answer.stdout, want) == null)
                t.report("wrong compiled contour {s} {s} {s}", .{ key, answer.stdout, answer.stderr });
        }
    }

    // At 2/6 the rise curve gives 1216. Changing its endpoint moves
    // v10 while leaving the H adjustment and diagnostic entry intact.
    const rise = "decline rise 1487 820";
    const at_rise = std.mem.find(u8, src, rise) orelse return error.MissingCurve;
    const rise_line = 1 + std.mem.countScalar(u8, src[0..at_rise], '\n');
    const rise_location = t.fmt("decline ({s}:{d}) at 2/6", .{ edit, rise_line });
    const query = [_][]const u8{ dc, "--explain", "pitch/h-n2", "p_nsyl=6", "syl_in_phrase=2", edit } ++ data;
    for ([_][]const u8{ rise, "decline rise 1487 900" }, [_][]const u8{ "tone 1216 244", "tone 1256 244" }) |curve, pair| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, src, rise, curve));
        const answer = try t.run(&query, .{});
        for ([_][]const u8{ pair, location, rise_location, "entry 37 of 2073" }) |part|
            if (answer.status != 0 or std.mem.find(u8, answer.stdout, part) == null)
                t.report("missing {s} in curve explanation {s} {s}", .{ part, answer.stdout, answer.stderr });
    }

    // A name can be paired with another name or an explicit base.
    // The geometric midpoint of 1600 and 400 is 800. The second
    // curve is constant and exercises half-step rounding.
    const curves =
        \\decline test 1600 400
        \\decline constant 1004 1004
        \\contour first.1 first.2
        \\otherwise -> 244 76
        \\first.1 first.2
        \\when syllable-in-phrase=1 phrase-syllables=2 -> base test constant
        \\when syllable-in-phrase=0 phrase-syllables=3 -> base test 504
        \\otherwise -> base 1000 1008
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, curves }));
    const compiled = try t.run(&compile, .{});
    if (compiled.status != 0) t.report("could not compile paired curves {s}", .{compiled.stderr});
    for ([_][]const u8{ "pitch/h-f0", "pitch/h-f1" }, [_][]const u8{ "tone 800 244", "tone 1008 76" }, [_][]const u8{ "tone 1600 244", "tone 504 76" }) |key, midpoint, start| {
        for ([_][]const u8{ "syl_in_phrase=1", "syl_in_phrase=0" }, [_][]const u8{ "p_nsyl=2", "p_nsyl=3" }, [_][]const u8{ midpoint, start }) |pos, length, want| {
            const answer = try t.run(&.{ dc, "--explain", key, "--pack", pack, pos, length }, .{});
            if (answer.status != 0 or std.mem.find(u8, answer.stdout, want) == null)
                t.report("wrong interpolated height {s} {s} {s}", .{ key, answer.stdout, answer.stderr });
        }
    }

    // Position is inferred from the pitch role at compile time. Deliberately
    // ask for impossible coordinates too. All inputs to one rule get its
    // resolved pair, including when a diagnostic split visits it again.
    const roles =
        \\decline fall 1600 400
        \\contour ordinary.1 first.1 nuclear.1
        \\otherwise -> 100 104 108
        \\contour final.1 nuclear-final.1
        \\otherwise -> 112 116
        \\ordinary.1
        \\when phrase-syllables=3 -> by-role fall +4
        \\otherwise -> base 8
        \\first.1
        \\when phrase-syllables=3 -> by-role fall
        \\otherwise -> base 8
        \\nuclear.1
        \\when phrase-syllables=2 -> by-role fall
        \\otherwise -> base 8
        \\final.1
        \\when phrase-syllables=2 -> by-role fall -4
        \\otherwise -> base 8
        \\nuclear-final.1
        \\when syllable-in-phrase=2 -> by-role fall
        \\otherwise -> base 8
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, roles }));
    for ([_][4][]const u8{
        .{ "pitch/h-o0", "p_nsyl=3", "syl_in_phrase=-1", "at 1/3 by role, tone 1008 104" },
        .{ "pitch/h-f0", "p_nsyl=3", "syl_in_phrase=0", "at 0/3 by role, tone 1600 104" },
        .{ "pitch/h-n0", "p_nsyl=2", "syl_in_phrase=0", "at 0/2 by role, tone 1600 108" },
        .{ "pitch/h-l0", "p_nsyl=2", "syl_in_phrase=1", "at 1/2 by role, tone 800 108" },
        .{ "pitch/h-l0", "p_nsyl=2", "syl_in_phrase=2147483647", "at 1/2 by role, tone 800 108" },
        .{ "pitch/h-nl0", "p_nsyl=-2147483648", "syl_in_phrase=2", "at 2/3 by role, tone 632 116" },
    }) |item| {
        const answer = try t.run(&([_][]const u8{ dc, "--explain", item[0], item[1], item[2], edit } ++ data), .{});
        if (answer.status != 0 or std.mem.find(u8, answer.stdout, item[3]) == null)
            t.report("lost phrase position {s} {s} {s}", .{ item[0], answer.stdout, answer.stderr });
    }

    // Each run has one editable answer and a separate interpolated
    // value for every length or position. The last point in a run
    // must not catch inputs outside the enclosing conditions.
    const runs =
        \\decline fall 1600 400
        \\contour nuclear.1 ordinary.1 final.1
        \\otherwise -> 100 104 108
        \\pattern two-lengths
        \\when syllable-in-phrase=1 phrase-syllables=2..3 -> base fall +4 for lengths 2..3
        \\end
        \\nuclear.1
        \\when next-tone=3 -> base 16
        \\apply two-lengths
        \\otherwise -> base 8
        \\ordinary.1
        \\within phrase-syllables=3 syllable-in-phrase=1..2
        \\  otherwise -> base fall for positions 1..2
        \\end
        \\otherwise -> base 8
        \\final.1
        \\when phrase-syllables=2..3 -> by-role fall -4 for lengths 2..3
        \\otherwise -> base 8
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, runs }));
    const expanded = try t.run(&compile, .{});
    if (expanded.status != 0) t.report("could not compile curve runs {s}", .{expanded.stderr});
    for ([_][4][]const u8{
        .{ "pitch/h-n0", "p_nsyl=2", "syl_in_phrase=1", "tone 800 104" },
        .{ "pitch/h-n0", "p_nsyl=3", "syl_in_phrase=1", "tone 1008 104" },
        .{ "pitch/h-n0", "p_nsyl=4", "syl_in_phrase=1", "tone 8 100" },
        .{ "pitch/h-o0", "p_nsyl=3", "syl_in_phrase=1", "tone 1008 104" },
        .{ "pitch/h-o0", "p_nsyl=3", "syl_in_phrase=2", "tone 632 104" },
        .{ "pitch/h-o0", "p_nsyl=3", "syl_in_phrase=0", "tone 8 104" },
        .{ "pitch/h-l0", "p_nsyl=2", "syl_in_phrase=-1", "tone 800 104" },
        .{ "pitch/h-l0", "p_nsyl=3", "syl_in_phrase=2147483647", "tone 632 104" },
    }) |item| {
        const answer = try t.run(&.{ dc, "--explain", item[0], "--pack", pack, item[1], item[2] }, .{});
        if (answer.status != 0 or std.mem.find(u8, answer.stdout, item[3]) == null)
            t.report("incorrect curve run {s} {s} {s}", .{ item[0], answer.stdout, answer.stderr });
    }

    const invalid = [_][]const u8{
        // Two possible lengths and two declared points, but the second
        // reachable length is four. The declared run must agree exactly.
        "decline low 1600 800\ncontour final.1\notherwise -> 100\nfinal.1\nwhen phrase-syllables=3 -> base 8\nwhen phrase-syllables=2..4 -> by-role low for lengths 2..3\notherwise -> base 8",
        "decline low 1600 800\ncontour final.1\notherwise -> 100\nfinal.1\nwhen phrase-syllables=2..3 -> by-role low for lengths 1..3\notherwise -> base 8",
        "decline low 1600 800\ncontour final.1\notherwise -> 100\nfinal.1\nwhen phrase-syllables=2..3 -> by-role low for positions 2..3\notherwise -> base 8",
        "decline low 1600 800\ncontour first.1\notherwise -> 100\nfirst.1\nwhen syllable-in-phrase=1 phrase-syllables=2..3 -> base low for lengths 3..2\notherwise -> base 8",
        "contour first.1\notherwise -> 100\nfirst.1\nwhen phrase-syllables=2..3 -> base 800 for lengths 2..3\notherwise -> base 8",
        "decline low 1600 800\ncontour final.1\notherwise -> 100\nfinal.1\notherwise -> by-role low",
        "decline low 1600 800\ncontour final.1\notherwise -> 100\nfinal.1\nwhen syllable-in-phrase=2 phrase-syllables=2 -> by-role low\notherwise -> base 8",
        "decline low 1600 800\ncontour final.1\notherwise -> 100\nfinal.1\nwhen phrase-syllables=1 -> by-role low\notherwise -> base 8",
        "decline low 1600 800\ncontour ordinary.1\notherwise -> 100\nordinary.1\nwhen phrase-syllables=4 -> by-role low\notherwise -> base 8",
        "decline low 1600 800\ncontour nuclear.1\notherwise -> 100\nnuclear.1\nwhen phrase-syllables=3 -> by-role low\notherwise -> base 8",
        "decline low 1600 800\ncontour first.1\notherwise -> 100\nfirst.1\nwhen syllable-in-phrase=1 phrase-syllables=2 -> by-role low\notherwise -> base 8",
        "contour final.1\notherwise -> 100\nfinal.1\nwhen phrase-syllables=2 -> by-role 1000\notherwise -> base 8",
        "decline low 1000 1001\nfirst.1\notherwise -> tone 8 4",
        "decline low 2041 1000\nfirst.1\notherwise -> tone 8 4",
        "decline low 1600 0\nfirst.1\notherwise -> tone 8 4",
        "decline low 1600 800\nfirst.1\notherwise -> tone 8 4",
        "decline low 1600 800\ndecline low 1600 800\nfirst.1\notherwise -> tone 8 4",
        "contour first.1\notherwise -> 100\nfirst.1\notherwise -> base absent",
        "decline low 1600 800\ncontour first.1\notherwise -> 100\nfirst.1\notherwise -> base low",
        "decline low 1600 800\ncontour first.1\notherwise -> 100\nfirst.1\nwhen syllable-in-phrase=2 phrase-syllables=2 -> base low\notherwise -> base 8",
        "decline low 1600 800\ncontour first.1\notherwise -> 100\nfirst.1\nwhen syllable-in-phrase=1 phrase-syllables=2..3 -> base low\notherwise -> base 8",
        "decline low 1600 800\ncontour first.1\notherwise -> 100\nfirst.1\nwhen syllable-in-phrase=1..2 phrase-syllables=3 -> base low\notherwise -> base 8",
        "first.1\notherwise -> base 1000",
        "contour first.1\notherwise -> 100\nfirst.2\notherwise -> tone 1000 100",
        "contour first.1\notherwise -> 100\nfirst.1\notherwise -> tone 1000 100",
        "contour first.1\notherwise -> 100\ncontour first.1\notherwise -> 104\nfirst.1\notherwise -> base 1000",
        "contour first.1\nwhen tone=3 -> 4\notherwise -> 8\nfirst.1\nwhen tone=3 -> tone 8 12\notherwise -> base 8",
        "contour first.1\notherwise -> 101\nfirst.1\notherwise -> base 1000",
        "contour first.1\notherwise -> 72\nfirst.1\notherwise -> base 1004",
        "contour first.1\notherwise -> -16\nfirst.1\notherwise -> base 1000 -4",
        "contour first.1\notherwise -> 492\nfirst.1\notherwise -> base 1000 +4",
        "contour first.1\notherwise -> 72\nfirst.1\notherwise -> base 1000 +5",
    };
    for (invalid) |body| {
        try t.write(edit, t.fmt("{s}{s}\n", .{ header, body }));
        const r = try t.run(&compile, .{});
        if (r.status != 1) t.report("accepted {s}", .{body});
    }
    // A cut absent from the source decision and the model still matters,
    // even if both contour heights currently happen to be equal.
    try t.write(edit, t.fmt("{s}contour first.1\nwhen next-tone=44444 -> 4\notherwise -> 4\nfirst.1\notherwise -> base 8\n", .{header}));
    const conflict = try t.run(&compile, .{});
    if (conflict.status != 1 or std.mem.find(u8, conflict.stderr, "base crosses contour lines") == null)
        t.report("missed ambiguous base {s}", .{conflict.stderr});
    t.finish("checked shared contours, offsets, exceptions and source locations", .{});
}
