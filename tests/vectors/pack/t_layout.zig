//! Build complete duration programs without any reference predictions.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_layout");
    const dc = t.program("host/clarus-datac");
    const dir = "lang/kokr/data/";
    const pack = t.fmt("{s}/timing.pack", .{t.tmp});
    const layout = t.fmt("{s}/timing.layout", .{t.tmp});
    const rule = t.fmt("{s}/transition.rules", .{t.tmp});
    const inventory = [_][]const u8{ dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv" };
    const durations = [_][]const u8{ dir ++ "timing.rules", dir ++ "consonant.rules", dir ++ "nucleus.rules" };
    const build = [_][]const u8{ dc, "-o", pack } ++ inventory ++ durations ++ [_][]const u8{ layout, rule };
    const proof = [_][]const u8{ dc, "--check", "--against", pack } ++ inventory ++ durations ++ [_][]const u8{ dir ++ "timing.layout", "tests/expected/kokr/timing.expected", dir ++ "transition.rules" };
    const source = try t.read(dir ++ "timing.layout");
    const original = try t.read(dir ++ "transition.rules");
    try t.write(layout, source);
    for ([_][]const u8{ original, try std.mem.replaceOwned(u8, t.arena, original, "length sound-_a 40ms", "length sound-_a 42ms") }, 0..) |text, version| {
        try t.write(rule, text);
        const made = try t.run(&build, .{});
        if (made.status != 0) t.report("layout build failed {s}", .{made.stderr});
        const r = try t.run(&.{ dc, "--explain", "timing/lead", "snd=8", "onset=1", "--pack", pack }, .{});
        const expected = if (version == 0) "360  (entry 192 of 620)" else "380  (entry 192 of 620)";
        if (r.status != 0 or std.mem.find(u8, r.stdout, expected) == null)
            t.report("incorrect result or entry {s} {s}", .{ r.stdout, r.stderr });
        const check = try t.run(&proof, .{});
        if (version == 0) {
            if (check.status != 0 or std.mem.find(u8, check.stdout, "1 verified program section identical") == null)
                t.report("reference and layout differ {s} {s}", .{ check.stdout, check.stderr });
        } else if (check.status != 1 or std.mem.find(u8, check.stderr, "model/timing differs from the verified program") == null)
            t.report("missed changed program {s} {s}", .{ check.stdout, check.stderr });
    }

    const missing = try t.run(build[0 .. build.len - 1], .{});
    if (missing.status != 1 or std.mem.find(u8, missing.stderr, "missing rule program for timing/lead") == null)
        t.report("accepted missing result {s}", .{missing.stderr});
    const no_ref = try t.run(&([_][]const u8{ dc, "--check" } ++ build[3..].*), .{});
    if (no_ref.status != 1 or std.mem.find(u8, no_ref.stderr, "use the matching .expected") == null)
        t.report("used layout as reference {s}", .{no_ref.stderr});

    const sheet = t.fmt("{s}/timing.expected", .{t.tmp});
    const answers = try t.read("tests/expected/kokr/timing.expected");
    const verify = [_][]const u8{ dc, "--check" } ++ inventory ++ durations ++ [_][]const u8{ layout, sheet, dir ++ "transition.rules" };
    for ([_][2][]const u8{
        .{ "layout ", "layout 0" },
        .{ "answers lead\n0 ", "answers lead\n1 " },
        .{ "answers lead\n0 50 ", "answers lead\n0 51 " },
        .{ "answers lead\n", "answers unknown\n" },
    }) |pair| {
        try t.write(sheet, try std.mem.replaceOwned(u8, t.arena, answers, pair[0], pair[1]));
        const result = try t.run(&verify, .{});
        if (result.status != 1) t.report("accepted invalid test data {s}", .{pair[1]});
    }

    const bad = [_][2][]const u8{
        .{ "map lead local ms", "tree lead local ms" },
        .{ "  0 snd@s0 pos_syl@s1 snd@s2", "  1 snd@s0 pos_syl@s1 snd@s2" },
        .{ "  0 snd@s0 pos_syl@s1 snd@s2", "  0..129 snd@s0 pos_syl@s1 snd@s2" },
        .{ "  0 snd@s0 pos_syl@s1 snd@s2", "  0..1" },
        .{ "  0 snd@s0 pos_syl@s1 snd@s2", "  0 snd@missing" },
        .{ "  0 snd@s0 pos_syl@s1 snd@s2", "  0 snd@" },
        .{ "  0 snd@s0 pos_syl@s1 snd@s2", "  0 = 360" },
        .{ "map speed.unit pause int\n  0", "map speed.unit pause int\n  0 snd@s0" },
        .{ "map speed.unit pause int\n  0", "map speed.unit pause int\n  0\n  1" },
        .{ "probe lead ", "probe lead @620\nprobe lead " },
        .{ "probe lead ", "probe lead -> 30\nprobe lead " },
        .{ "probe lead ", "check lead -> 30\nprobe lead " },
        .{ "probe lead ", "probe lead @0\nprobe lead " },
        .{ "kind layout timing", "kind layout unknown" },
    };
    for (bad) |pair| {
        const invalid = try std.mem.replaceOwned(u8, t.arena, source, pair[0], pair[1]);
        try t.write(layout, invalid);
        const result = try t.run(&build, .{});
        if (result.status != 1) t.report("bad layout {s} returned {?d} {s}", .{ pair[1], result.status, result.stderr });
    }
    t.finish("checked standalone layout compilation, edits, section equality and malformed inputs", .{});
}
