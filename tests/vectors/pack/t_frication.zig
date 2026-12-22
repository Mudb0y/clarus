//! Noise bands, simultaneous closure and release, and optional columns.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_frication");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/frication.pack", .{t.tmp});
    const edit = t.fmt("{s}/noise.rules", .{t.tmp});
    const dir = "lang/jajp/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/jajp/targets.expected" };
    const check = [_][]const u8{ dc, "--check" } ++ inputs;
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const original = try t.read(dir ++ "frication.rules");
    try t.write(edit, original);
    const verified = try t.run(&check, .{});
    if (verified.status != 0 or std.mem.count(u8, verified.stdout, "diagnostic entries") + std.mem.count(u8, verified.stderr, "diagnostic entries") != 6)
        t.report("Japanese comparisons failed {s} {s}", .{ verified.stdout, verified.stderr });

    // A softer k before a only affects the second band.
    const start = std.mem.find(u8, original, "level open-velar ").?;
    const change = start + std.mem.find(u8, original[start..], "70dB").?;
    const changed = t.fmt("{s}35dB{s}", .{ original[0..change], original[change + 4 ..] });
    try t.write(edit, changed);
    const mismatch = try t.run(&check, .{});
    if (mismatch.status != 1 or std.mem.find(u8, mismatch.stderr, "A2F differs from targets model") == null or std.mem.count(u8, mismatch.stderr, " differs from ") != 1)
        t.report("wrong tracks changed {s}", .{mismatch.stderr});
    const built = try t.run(&compile, .{});
    if (built.status != 0) t.report("cannot compile frication edit {s}", .{built.stderr});
    for ([_][]const u8{ "snd_next=4", "snd_next=14" }, 0..) |context, i| {
        const args = [_][]const u8{ dc, "--explain", "targets/A2F", "snd=11", context };
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const match = if (i == 0) "when sound=k before=a -> burst open-velar" else "when sound=velars before!=e,i,y -> burst velar";
        const line = 1 + std.mem.countScalar(u8, changed[0..std.mem.find(u8, changed, match).?], '\n');
        if (std.mem.find(u8, src.stdout, t.fmt("noise.rules:{d}", .{line})) == null)
            t.report("wrong source location {s}", .{src.stdout});
        const release: u8 = if (i == 0) 35 else 65;
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.count(u8, r.stdout, " point ") != 4)
                t.report("wrong burst {s} {s}", .{ r.stdout, r.stderr });
            for ([_][]const u8{ if (i == 0) "entry 6 of 18" else "entry 8 of 18", "point 1, 0 at A", "point 2, 0 at R", t.fmt("point 3, {d} at R", .{release}), t.fmt("point 4, {d} at B", .{release}) }) |expected| {
                if (std.mem.find(u8, r.stdout, expected) == null)
                    t.report("missing {s} in {s}", .{ expected, r.stdout });
            }
        }
    }

    const header = original[0 .. std.mem.find(u8, original, "\n\n").? + 2];
    const valid =
        \\frication AB A5F A4F A3F A2F A1F
        \\level lips 70dB - - - - 0dB
        \\level quiet 0dB 0dB 0dB 0dB 0dB 0dB
        \\when sound=p -> burst lips
        \\otherwise -> quiet A R R B B
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, valid }));
    const custom = try t.run(&compile, .{});
    if (custom.status != 0) t.report("six band edit refused {s}", .{custom.stderr});
    for ([_][]const u8{ "AB", "A5F", "A1F" }, 0..) |track, i| {
        const probe = try t.run(&.{ dc, "--explain", t.fmt("targets/{s}", .{track}), "snd=15", "--pack", pack }, .{});
        const wanted = [_][]const u8{ "point 4, 70 at B", "point 5, 0 at B", "point 4, 0 at B" };
        if (probe.status != 0 or std.mem.find(u8, probe.stdout, wanted[i]) == null or std.mem.count(u8, probe.stdout, " point ") != @as(usize, if (i == 1) 5 else 4))
            t.report("wrong edited points {s} {s}", .{ probe.stdout, probe.stderr });
    }
    for ([_][]const u8{
        "A2F A2F\notherwise -> omit",                    "A6F\notherwise -> omit",                       "DI\notherwise -> omit",                                            "OQ\notherwise -> omit",
        "A1F A2F A3F A4F A5F AB A1F\notherwise -> omit", "AB A2F\notherwise -> burst 45dB",              "AB\notherwise -> 50 A R",                                          "AB\notherwise -> -2dB A R",
        "AB\notherwise -> +2dB A R",                     "AB\notherwise -> 101dB A R",                   "A5F\notherwise -> 0dB A R R B B B",                                "A3F\notherwise -> burst 65dB B",
        "A4F\notherwise -> burst",                       "AB\nlevel burst 40dB\notherwise -> burst A R", "AB\nlevel soft 60dB\nlevel low third(soft)\notherwise -> low A R", "AB A1F\nlevel low - 0dB\notherwise -> burst low",
        "AB\notherwise -> burst omit",                   "A5F\notherwise -> 52dB A 36dB",
    }) |bad| {
        try t.write(edit, t.fmt("{s}frication {s}\n", .{ header, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad frication edit {s} returned {?d} {s}", .{ bad, invalid.status, invalid.stderr });
    }
    t.finish("checked noise releases, levels, edits, traces and malformed rules", .{});
}
