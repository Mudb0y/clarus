//! Overall frication envelopes use ordinary ordered point records.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_noise");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/noise.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/engb/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/engb/targets.expected" };
    const bands = [_][]const u8{dir ++ "frication.rules"};
    const check = [_][]const u8{ dc, "--check" } ++ inputs ++ bands;
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const original = try t.read(dir ++ "noise.rules");
    try t.write(edit, original);
    const verified = try t.run(&check, .{});
    if (verified.status != 0 or std.mem.count(u8, verified.stdout, "diagnostic entries") + std.mem.count(u8, verified.stderr, "diagnostic entries") != 7)
        t.report("English comparisons failed {s} {s}", .{ verified.stdout, verified.stderr });

    // One edit moves the peak and both ends, including the two
    // reduced levels. The original context IDs remain unchanged.
    const changed = try std.mem.replaceOwned(u8, t.arena, original, "level hiss 70dB", "level hiss 60dB");
    try t.write(edit, changed);
    const mismatch = try t.run(&check, .{});
    if (mismatch.status != 1 or std.mem.find(u8, mismatch.stderr, "AF differs from targets model") == null or std.mem.count(u8, mismatch.stderr, " differs from ") != 1)
        t.report("wrong tracks changed {s}", .{mismatch.stderr});
    const built = try t.run(&(compile ++ bands), .{});
    if (built.status != 0) t.report("cannot compile noise edit {s}", .{built.stderr});
    const cases = [_][7][]const u8{
        .{ "snd_prev=0", "snd_next=1", "interior=7", "entry 9 of 744", "50", "60 at A>R@1/2", "when interior=at-least-4ms -> peak hiss\n" },
        .{ "snd_prev=0", "snd_next=0", "interior=6", "entry 5 of 744", "47", "57 at A+1", "when interior=under-7ms -> peak final-hiss at A+1" },
        .{ "snd_prev=32", "snd_next=0", "interior=7", "entry 4 of 744", "45", "55 at A>R@1/2", "otherwise -> peak after-t\n" },
    };
    for (cases) |c| {
        const args = [_][]const u8{ dc, "--explain", "targets/AF", "snd=31", c[0], c[1], c[2] };
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const line = 1 + std.mem.countScalar(u8, changed[0..std.mem.find(u8, changed, c[6]).?], '\n');
        if (std.mem.find(u8, src.stdout, t.fmt("edit.rules:{d}", .{line})) == null)
            t.report("wrong source location {s}", .{src.stdout});
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.count(u8, r.stdout, " point ") != 3)
                t.report("bad peak {s} {s}", .{ r.stdout, r.stderr });
            for ([_][]const u8{ c[3], t.fmt("point 1, {s} at A", .{c[4]}), c[5], t.fmt("point 3, {s} at R", .{c[4]}) }) |expected| {
                if (std.mem.find(u8, r.stdout, expected) == null)
                    t.report("missing {s} in {s}", .{ expected, r.stdout });
            }
        }
    }

    const header = original[0 .. std.mem.find(u8, original, "\n\n").? + 2];
    const valid =
        \\frication AF
        \\level start 40dB
        \\level loud start+10dB
        \\when tail=under-4ms -> decay loud+5dB from start-10dB at A>B@1/2 R+7
        \\when tail=4ms -> decay 65dB release-only
        \\when tail=5ms -> decay 15dB
        \\when tail=6ms -> peak 10dB at S+1
        \\otherwise -> start A R loud R R+5 loud-5dB R+6 loud-15dB B
        \\frication A1F AB
        \\level first 50dB 40dB
        \\level second first+2dB first-3dB
        \\otherwise -> burst second
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, valid }));
    const custom = try t.run(&compile, .{});
    if (custom.status != 0) t.report("envelope edit refused {s}", .{custom.stderr});
    const probes = [_][6][]const u8{
        .{ "AF", "tail=3", "6", "30 at A", "55 at A>B@1/2", "50 at R+7" },
        .{ "AF", "tail=4", "4", "65 at R+5", "60 at R+6", "50 at B" },
        .{ "AF", "tail=5", "6", "15 at R+5", "10 at R+6", "0 at B" },
        .{ "AF", "tail=6", "3", "0 at A", "10 at S+1", "0 at R" },
        .{ "AF", "tail=7", "6", "40 at R", "45 at R+6", "35 at B" },
        .{ "A1F", "tail=0", "4", "0 at A", "52 at R", "52 at B" },
        .{ "AB", "tail=0", "4", "0 at A", "37 at R", "37 at B" },
    };
    for (probes) |c| {
        const r = try t.run(&.{ dc, "--explain", t.fmt("targets/{s}", .{c[0]}), c[1], "--pack", pack }, .{});
        if (r.status != 0 or std.mem.count(u8, r.stdout, " point ") != c[2][0] - '0') t.report("invalid record {s} {s}", .{ r.stdout, r.stderr });
        for (c[3..]) |expected| {
            if (std.mem.find(u8, r.stdout, expected) == null) t.report("missing {s} in {s}", .{ expected, r.stdout });
        }
    }
    const prefix = "AF\nlevel base 50dB\notherwise -> ";
    for ([_][]const u8{
        prefix ++ "peak 9dB",                                     prefix ++ "peak base at",                  prefix ++ "peak base from base",          prefix ++ "peak base at A B",
        prefix ++ "decay 14dB",                                   prefix ++ "decay base from",               prefix ++ "decay base from unknown",      prefix ++ "decay base release-only from base",
        prefix ++ "decay base at R+5",                            prefix ++ "decay base at R+5 bad",         prefix ++ "decay base-51dB",              prefix ++ "peak base+51dB",
        prefix ++ "base A R R R B B B",                           prefix ++ "base A+5dB R",                  prefix ++ "decay base-1dB-5dB",           prefix ++ "burst base+1",
        prefix ++ "decay base+2dB extra",                         "AF\nlevel decay 40dB\notherwise -> omit", "AF\nlevel peak 40dB\notherwise -> omit", "AF A1F\notherwise -> omit",
        "AB AF\notherwise -> omit",                               "A1F\notherwise -> peak 55dB",             "AB\notherwise -> decay 55dB",            "AB A5F\nlevel low - 55dB\nlevel high low+1dB low\notherwise -> high A R",
        "AF\notherwise -> omit\nfrication AF\notherwise -> omit",
    }) |bad| {
        try t.write(edit, t.fmt("{s}frication {s}\n", .{ header, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad envelope {s} returned {?d} {s}", .{ bad, invalid.status, invalid.stderr });
    }
    t.finish("checked overall frication levels, peaks, decays, traces and malformed rules", .{});
}
