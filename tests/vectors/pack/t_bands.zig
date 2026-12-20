//! Independent level and span edits, source locations and serialized behavior.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_bands");
    const datac = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/bands.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/jajp/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.clm" };
    const check = [_][]const u8{ datac, "--check" } ++ inputs;
    const compile = [_][]const u8{ datac, "-o", pack } ++ inputs;
    const source = try t.read(dir ++ "bands.rules");
    try t.write(edit, source);
    const clean = try t.run(&check, .{});
    if (clean.status != 0 or std.mem.count(u8, clean.stdout, "diagnostic entries") + std.mem.count(u8, clean.stderr, "diagnostic entries") != 6)
        t.report("band comparison failed {s} {s}", .{ clean.stdout, clean.stderr });

    const paired = "when sound=m,unlisted,edge -> 60Hz 55Hz";
    const stops = "when sound=stops before!=stops -> end";
    const levels = try std.mem.replaceOwned(u8, t.arena, source, paired, "when sound=m,unlisted,edge -> 73Hz 59Hz");
    try t.write(edit, levels);
    const diff = try t.run(&check, .{});
    const line = 1 + std.mem.countScalar(u8, source[0..std.mem.find(u8, source, paired).?], '\n');
    const location = t.fmt("edit.rules:{d}", .{line});
    if (diff.status != 1 or std.mem.count(u8, diff.stderr, location) != 2 or std.mem.count(u8, diff.stderr, "differs from targets model") != 2)
        t.report("expected only the two edited levels to differ {s}", .{diff.stderr});
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, levels, stops, "when sound=stops before!=stops -> point"));
    const build = try t.run(&compile, .{});
    if (build.status != 0) t.report("edited bands failed {s}", .{build.stderr});
    const span_line = 1 + std.mem.countScalar(u8, source[0..std.mem.find(u8, source, stops).?], '\n');
    for ([_][]const u8{ "targets/B1", "targets/B2", "targets/B3" }, [_][]const u8{ "level 120Hz", "level 73Hz", "level 59Hz" }, [_][]const u8{ "entry 1 of 17", "entry 7 of 8", "entry 10 of 11" }, 0..) |track, level, entry, i| {
        const probe = [_][]const u8{ datac, "--explain", track, if (i == 0) "snd=5" else "snd=12", "snd_next=4" };
        const src = try t.run(&(probe ++ inputs), .{});
        const blob = try t.run(&(probe ++ [_][]const u8{ "--pack", pack }), .{});
        const at = if (i == 0) t.fmt("edit.rules:{d}", .{span_line}) else location;
        if (std.mem.count(u8, src.stdout, "edit.rules:") != 2 or std.mem.find(u8, src.stdout, at) == null)
            t.report("lost level or span location {s}", .{src.stdout});
        for ([_]@TypeOf(src){ src, blob }) |result| {
            for ([_][]const u8{ level, entry, if (i == 0) "span point" else "span release" }) |expected| {
                if (result.status != 0 or std.mem.find(u8, result.stdout, expected) == null)
                    t.report("expected {s} for {s} in {s} {s}", .{ expected, track, result.stdout, result.stderr });
            }
        }
    }

    const header = source[0 .. std.mem.find(u8, source, "\n\n").? + 2];
    const span = "span B1\notherwise -> release\n";
    const level = "level B1\notherwise -> 100Hz\n";
    const invalid = [_][]const u8{
        level,                                         span,                                                                                span ++ span ++ level,                          level ++ level ++ span,
        "span B1 B1\notherwise -> release\n" ++ level, "span B1\notherwise -> hold\n" ++ level,                                             "span B1\notherwise -> point end\n" ++ level,   "span F1\notherwise -> end\nlevel F1\notherwise -> 900Hz\n",
        span ++ "level B1\nwhen sound=m -> 50Hz\n",    span ++ "level B1\nwhen sound=m -> 50Hz\nwhen sound=m -> 70Hz\notherwise -> 30Hz\n", span ++ "level B1\notherwise -> 100Hz 120Hz\n", span ++ "level B1\notherwise -> 100\n",
        span ++ "level B1\notherwise -> -5Hz\n",       span ++ "level B1\notherwise -> 32768Hz\n",
    };
    for (invalid) |body| {
        try t.write(edit, t.fmt("{s}{s}", .{ header, body }));
        const result = try t.run(&compile, .{});
        if (result.status != 1) t.report("accepted {s}", .{body});
    }
    t.finish("checked independent levels and spans, diagnostic entries and invalid edits", .{});
}
