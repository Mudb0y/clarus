//! Spectral tilt intervals retain both endpoints, even at a shared boundary.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_tilt");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/tilt.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/frca/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/frca/targets.expected" };
    const check = [_][]const u8{ dc, "--check" } ++ inputs;
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const original = try t.read(dir ++ "tilt.rules");
    try t.write(edit, original);
    const verified = try t.run(&check, .{});
    if (verified.status != 0) t.report("Canadian French comparison failed {s}", .{verified.stderr});

    const changed = try std.mem.replaceOwned(u8, t.arena, original, "level fall-start 18dB", "level fall-start 16dB");
    try t.write(edit, changed);
    const mismatch = try t.run(&check, .{});
    if (mismatch.status != 1 or std.mem.find(u8, mismatch.stderr, "TL differs from targets model") == null)
        t.report("missed tilt change {s}", .{mismatch.stderr});
    const built = try t.run(&compile, .{});
    if (built.status != 0) t.report("cannot compile tilt edit {s}", .{built.stderr});

    const Case = struct { args: [4][]const u8, entry: []const u8, rule: []const u8, points: []const []const u8 };
    const cases = [_]Case{
        .{
            .args = .{ "snd=13", "snd_next=3", "snd_prev=6", "ju_before=2" },
            .entry = "entry 772 of 1172",
            .rule = "\n    otherwise -> step fall-start A+1 fall-start-3dB A>R@3/5+1",
            .points = &.{ "16 at A", "16 at A+1", "13 at A>R@3/5+1", "13 at R" },
        },
        .{
            .args = .{ "snd=33", "snd_next=1", "snd_prev=7", "interior=0" },
            .entry = "entry 1025 of 1172",
            .rule = "\n        when before!=pause -> step neutral A+1 rise-end A>R@3/5+1",
            .points = &.{ "0 at A", "0 at A+1", "5 at A>R@3/5+1", "5 at R" },
        },
        .{
            .args = .{ "snd=13", "tail=3", "next_lead=32", "snd_prev=0" },
            .entry = "entry 1148 of 1172",
            .rule = "\n      otherwise -> reset steep R B B+30 NA",
            .points = &.{ "35 at A", "35 at R", "0 at R", "0 at B", "0 at B", "0 at B+30", "0 at B+30", "0 at NA" },
        },
    };
    for (cases) |c| {
        const args = [_][]const u8{ dc, "--explain", "targets/TL" } ++ c.args;
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const line = 2 + std.mem.countScalar(u8, changed[0..std.mem.find(u8, changed, c.rule).?], '\n');
        if (std.mem.find(u8, src.stdout, t.fmt("edit.rules:{d})", .{line})) == null)
            t.report("wrong source location {s}", .{src.stdout});
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.count(u8, r.stdout, " point ") != c.points.len or std.mem.find(u8, r.stdout, c.entry) == null)
                t.report("bad tilt trace {s} {s}", .{ r.stdout, r.stderr });
            for (c.points, 1..) |p, i| {
                if (std.mem.find(u8, r.stdout, t.fmt("point {d}, {s}\n", .{ i, p })) == null)
                    t.report("missing point {d}, {s} in {s}", .{ i, p, r.stdout });
            }
        }
    }

    const header = original[0 .. std.mem.find(u8, original, "\n\n").? + 2];
    for ([_][]const u8{
        "TL",                                             "TL AF\notherwise -> omit",                     "AF\notherwise -> omit",
        "TL\nlevel step 5dB\notherwise -> omit",          "TL\nlevel reset 5dB\notherwise -> omit",       "TL\notherwise -> reset",
        "TL\notherwise -> reset 5dB A",                   "TL\notherwise -> reset 5dB A R B B+5 NA",      "TL\notherwise -> reset 101dB R B",
        "TL\notherwise -> reset 5dB R invalid",           "TL\notherwise -> step 0dB A 1dB",              "TL\notherwise -> step 0dB A 1dB R B",
        "TL\notherwise -> step 0dB A 1 R",                "TL\notherwise -> step 0dB bad 5dB R",          "TL\notherwise -> step 0dB A 5dB bad",
        "TL\nlevel x 2dB\notherwise -> step x A x-3dB R", "TL\notherwise -> burst 10dB",                  "TL\notherwise -> peak 10dB",
        "TL\notherwise -> decay 15dB",                    "TL\notherwise -> 1dB A R R B B B+5 B+5 NA NA", "TL\notherwise -> omit\ntilt TL\notherwise -> omit",
    }) |bad| {
        try t.write(edit, t.fmt("{s}tilt {s}\n", .{ header, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad tilt edit {s} returned {?d} {s}", .{ bad, invalid.status, invalid.stderr });
    }
    t.finish("checked spectral tilt steps, resets, source and pack traces and malformed rules", .{});
}
