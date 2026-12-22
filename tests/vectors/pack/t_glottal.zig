//! Glottal source levels, independent fallthrough and shared point timing.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_glottal");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/source.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/kokr/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/kokr/targets.expected" };
    const check = [_][]const u8{ dc, "--check" } ++ inputs;
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const original = try t.read(dir ++ "glottal.rules");
    try t.write(edit, original);
    const verified = try t.run(&check, .{});
    if (verified.status != 0 or std.mem.count(u8, verified.stdout, "diagnostic entries") + std.mem.count(u8, verified.stderr, "diagnostic entries") != 2)
        t.report("Korean comparisons failed {s} {s}", .{ verified.stdout, verified.stderr });

    // A changed modal OQ also changes its third. The DI column is
    // independent and has an extra point at A on a long onset.
    const changed = try std.mem.replaceOwned(u8, t.arena, original, "level modal 56 0", "level modal 62 0");
    try t.write(edit, changed);
    const mismatch = try t.run(&check, .{});
    if (mismatch.status != 1 or std.mem.find(u8, mismatch.stderr, "OQ differs from targets model") == null or std.mem.find(u8, mismatch.stderr, "DI differs") != null)
        t.report("wrong tracks changed {s}", .{mismatch.stderr});
    const built = try t.run(&compile, .{});
    if (built.status != 0) t.report("cannot compile glottal edit {s}", .{built.stderr});
    const cases = [_][6][]const u8{
        .{ "OQ", "snd=4", "entry 279 of 333", "20 at S>A@1/3+1", "62 at R", "3" },
        .{ "DI", "snd=4", "entry 279 of 332", "10 at S>A@1/3+1", "0 at A", "4" },
        .{ "OQ", "snd=26", "entry 331 of 333", "56 at A", "56 at B", "2" },
        .{ "DI", "snd=26", "entry 279 of 332", "10 at S>A@2/3+1", "0 at R", "4" },
    };
    for (cases) |case| {
        const args = [_][]const u8{ dc, "--explain", t.fmt("targets/{s}", .{case[0]}), case[1], "onset=2", "lead=4" };
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const match = if (std.mem.eql(u8, case[5], "2")) "when sound=r -> open" else "when transition=under-89ms -> sustained";
        const line = 1 + std.mem.countScalar(u8, changed[0..std.mem.find(u8, changed, match).?], '\n');
        if (std.mem.find(u8, src.stdout, t.fmt("edit.rules:{d}", .{line})) == null)
            t.report("wrong source location {s}", .{src.stdout});
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.count(u8, r.stdout, " point ") != case[5][0] - '0')
                t.report("wrong point count {s} {s}", .{ r.stdout, r.stderr });
            for (case[2..5]) |expected| {
                if (std.mem.find(u8, r.stdout, expected) == null)
                    t.report("missing {s} in {s}", .{ expected, r.stdout });
            }
        }
    }

    const header = original[0 .. std.mem.find(u8, original, "\n\n").? + 2];
    const valid =
        \\glottal DI OQ
        \\level plain 0 56
        \\level hit 90 third(plain)
        \\when interior=4..6ms -> omit
        \\otherwise -> hit M-7 M-7 plain A>R@2/5+3 R
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, valid }));
    const custom = try t.run(&compile, .{});
    if (custom.status != 0) t.report("new time shape refused {s}", .{custom.stderr});
    for ([_][]const u8{ "interior=4", "interior=6", "interior=7" }, 0..) |context, i| {
        const probe = try t.run(&.{ dc, "--explain", "targets/OQ", context, "--pack", pack }, .{});
        const wanted = if (i < 2) "omit OQ" else "OQ point 3, 56 at A>R@2/5+3";
        if (probe.status != 0 or std.mem.find(u8, probe.stdout, wanted) == null or (i == 2 and std.mem.count(u8, probe.stdout, "18 at M-7") != 2))
            t.report("wrong edited points {s} {s}", .{ probe.stdout, probe.stderr });
    }
    const prefix = "glottal OQ DI\nlevel plain 56 0\n";
    for ([_][]const u8{
        "level plain 10 0\notherwise -> plain A",                        "level bad 101 0\notherwise -> bad A",
        "level bad - -\notherwise -> bad A",                             "level bad 1\notherwise -> bad A",
        "level skip 40 -\notherwise -> skip A",                          "level bad third(missing) 0\notherwise -> bad R",
        "level some - 0\nlevel bad third(some) 1\notherwise -> bad A",   "otherwise -> omit A",
        "otherwise -> missing A",                                        "otherwise -> plain",
        "otherwise -> A",                                                "otherwise -> plain A plain",
        "otherwise -> plain plain A",                                    "otherwise -> plain S>A@2/0",
        "otherwise -> plain X",                                          "otherwise -> plain A R R R R",
        "when sound=r -> plain A\nlevel late 50 0\notherwise -> late R", "when sound=r -> plain A\nwhen sound=r -> omit\notherwise -> plain R",
        "otherwise -> plain A\nglottal OQ\notherwise -> omit",
    }) |bad| {
        try t.write(edit, t.fmt("{s}{s}{s}\n", .{ header, prefix, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad glottal edit {s} returned {?d} {s}", .{ bad, invalid.status, invalid.stderr });
    }
    t.finish("checked glottal timing, levels, edits, traces and malformed rules", .{});
}
