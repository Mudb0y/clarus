//! A change to one formant endpoint can move several related glides.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_formant1");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/f1.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/fifi/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/fifi/targets.expected" };
    const check = [_][]const u8{ dc, "--check" } ++ inputs;
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const source = try t.read(dir ++ "formant-1.rules");
    try t.write(edit, source);
    const verified = try t.run(&check, .{});
    if (verified.status != 0) t.report("Finnish comparison failed {s}", .{verified.stderr});

    const changed = try std.mem.replaceOwned(u8, t.arena, source, "frequency a-high 700Hz", "frequency a-high 740Hz");
    try t.write(edit, changed);
    const mismatch = try t.run(&check, .{});
    if (mismatch.status != 1 or std.mem.find(u8, mismatch.stderr, "F1 differs from targets model") == null)
        t.report("missing F1 difference {s}", .{mismatch.stderr});
    const built = try t.run(&compile, .{});
    if (built.status != 0) t.report("cannot compile F1 edit {s}", .{built.stderr});

    const queries = [_][5][]const u8{
        .{ "onset=1", "interior=15", "entry 5400 of 17156", "level 682Hz", "a-up" },
        .{ "onset=1", "interior=16", "entry 5433 of 17156", "level 625Hz,740Hz", "a-center,a-high" },
        .{ "onset=1", "interior=89", "entry 5675 of 17156", "level 625Hz,682Hz", "a-center,a-up" },
        .{ "onset=0", "interior=89", "entry 5668 of 17156", "level 602Hz,682Hz", "a-down,a-up" },
    };
    for (queries) |q| {
        const args = [_][]const u8{ dc, "--explain", "targets/F1", "snd=10", "onset_next=1", q[0], q[1] };
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, q[2]) == null or std.mem.find(u8, r.stdout, q[3]) == null or std.mem.find(u8, r.stdout, "span release") == null)
                t.report("bad F1 trace {s} {s}", .{ r.stdout, r.stderr });
        }
        var lines = std.mem.splitScalar(u8, changed, '\n');
        var n: usize = 0;
        var found = false;
        while (lines.next()) |line| {
            n += 1;
            if (std.mem.endsWith(u8, line, q[4]) and std.mem.find(u8, src.stdout, t.fmt("{s} ({s}:{d})", .{ q[3], edit, n })) != null) {
                found = true;
                break;
            }
        }
        if (!found) t.report("wrong F1 source location {s}", .{src.stdout});
    }

    const header = source[0 .. std.mem.find(u8, source, "\n\n").? + 2];
    const valid =
        \\frequency low 201Hz
        \\frequency high 500Hz
        \\frequency middle mean(low,high)
        \\frequency quarter mean(low,middle)
        \\level F1
        \\when sound=i -> omit
        \\when sound=a -> glide(quarter,high,16ms)
        \\otherwise -> low
        \\span F1
        \\when sound=o -> at-end
        \\otherwise -> release
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, valid }));
    const custom = try t.run(&compile, .{});
    if (custom.status != 0) t.report("named glide failed {s}", .{custom.stderr});
    const probes = [_][4][]const u8{
        .{ "snd=a", "interior=15", "level 387Hz", "span release" },
        .{ "snd=a", "interior=16", "level 275Hz,500Hz", "span release" },
        .{ "snd=i", "interior=15", "level omit", "span none" },
        .{ "snd=o", "interior=15", "level 201Hz", "span at-end" },
    };
    for (probes) |q| {
        const r = try t.run(&([_][]const u8{ dc, "--explain", "targets/F1", q[0], q[1] } ++ inputs), .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, q[2]) == null or std.mem.find(u8, r.stdout, q[3]) == null) t.report("wrong span or frequency {s} {s}", .{ r.stdout, r.stderr });
    }

    const body = "level F1\notherwise -> base\nspan F1\notherwise -> release\n";
    for ([_][]const u8{
        "",                                            "base",                  "base 300",                 "base 400dB",               "base -1Hz",        "base 32768Hz",      "omit 300Hz",        "1base 200Hz",           "base 300Hz 400Hz",
        "base 300Hz\nfrequency base 250Hz",            "base mean(base,400Hz)", "base mean(missing,400Hz)", "base mean(400Hz,missing)", "base mean(200Hz)", "base mean(200Hz,)", "base mean(,300Hz)", "base mean(200Hz,300Hz", "base mean(200Hz,300Hz,400Hz)",
        "base mean(400Hz,late)\nfrequency late 500Hz",
    }) |bad| {
        try t.write(edit, t.fmt("{s}frequency {s}\n{s}", .{ header, bad, body }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("accepted bad frequency {s}", .{bad});
    }
    t.finish("checked first formant edits, glides, means, omissions and segment ends", .{});
}
