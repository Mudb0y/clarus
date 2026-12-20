//! A tonal base inherits H from exactly one source line over its entire input region.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_contour");
    const dc = t.program("host/clarus-datac");
    const dir = "lang/zhcn/data/";
    const data = [_][]const u8{ dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "pitch.clm" };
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

    const invalid = [_][]const u8{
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
