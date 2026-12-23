//! Test a linked formant edit, boundary-sensitive levels and a signed alternate.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_formant23");
    const dc = t.program("host/clarus-datac");
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const pack = t.fmt("{s}/edited.pack", .{t.tmp});
    const dir = "lang/dede/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/dede/targets.expected" };
    const source = try t.read(dir ++ "formant-2.rules");
    const changed = try std.mem.replaceOwned(u8, t.arena, source, "frequency lip-stop-low 600Hz", "frequency lip-stop-low 616Hz");
    try t.write(edit, source);
    const coverage = try t.run(&([_][]const u8{ dc, "--coverage", "F2/snd" } ++ inputs), .{});
    const at = std.mem.find(u8, source, "when before=r -> glide(lip-stop-low,lip-stop-high,76ms)") orelse return error.MissingGlide;
    const line = 1 + std.mem.count(u8, source[0..at], "\n");
    // Both the short mean and the full glide come from this level, regardless of span.
    for ([_]usize{ 2421, 2422 }) |entry| {
        const row = t.fmt("\n{d} {d} 17 17\n", .{ line, entry });
        if (coverage.status != 0 or std.mem.find(u8, coverage.stdout, row) == null)
            t.report("missing F2 coverage for entry {d} {s}", .{ entry, coverage.stderr });
    }
    const queries = [_][5][]const u8{
        .{ "snd_next=33", "interior=75", "entry 2421 of 3830", "700Hz", "708Hz" },
        .{ "snd_next=33", "interior=76", "entry 2422 of 3830", "600Hz,800Hz", "616Hz,800Hz" },
        .{ "snd_next=12", "interior=16", "entry 2385 of 3830", "600Hz,700Hz", "616Hz,708Hz" },
    };
    for ([_][]const u8{ source, changed }, 0..) |text, version| {
        try t.write(edit, text);
        const check = try t.run(&([_][]const u8{ dc, "--check" } ++ inputs), .{});
        if (check.status != @as(u8, @intCast(version)) or (version == 1 and std.mem.find(u8, check.stderr, "F2 differs from targets model") == null))
            t.report("bad F2 comparison {s}", .{check.stderr});
        const built = try t.run(&([_][]const u8{ dc, "-o", pack } ++ inputs), .{});
        if (built.status != 0) t.report("F2 compile failed {s}", .{built.stderr});
        for (queries) |q| {
            const args = [_][]const u8{ dc, "--explain", "targets/F2", "snd=17", "cls=8", q[0], q[1], "snd_prev=31" };
            const src = try t.run(&(args ++ inputs), .{});
            const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
            for ([_]@TypeOf(src){ src, data }) |r| {
                const level = q[3 + version];
                const matched = std.mem.find(u8, r.stdout, t.fmt("level {s} (", .{level})) != null or
                    std.mem.find(u8, r.stdout, t.fmt("level {s}\n", .{level})) != null;
                if (r.status != 0 or std.mem.find(u8, r.stdout, q[2]) == null or !matched or std.mem.find(u8, r.stdout, "span end") == null)
                    t.report("wrong F2 glide {s} {s}", .{ r.stdout, r.stderr });
            }
        }
    }

    const probes = [_][9][]const u8{
        .{ "itit", "2", "snd=10", "snd_prev=8", "same_word_next=0", "interior=0", "entry 3028 ", "1125Hz", "release" },
        .{ "itit", "2", "snd=10", "snd_prev=8", "same_word_next=1", "interior=0", "entry 3031 ", "1140Hz", "release" },
        .{ "frfr", "3", "snd=36", "snd_prev=0", "same_syl_prev=0", "interior=0", "entry 785 ", "2200Hz", "release" },
        .{ "frfr", "3", "snd=36", "snd_prev=0", "same_syl_prev=1", "interior=0", "entry 820 ", "2100Hz", "release" },
        .{ "zhcn", "3", "snd=6", "snd_prev=4", "v_nf=3", "v_rate8k=0", "entry 323 ", "raw(-903)", "point" },
        .{ "zhcn", "3", "snd=6", "snd_prev=4", "v_nf=3", "v_rate8k=1", "entry 325 ", "raw(-903)", "release" },
        .{ "zhcn", "3", "snd=6", "snd_prev=4", "v_nf=4", "v_rate8k=1", "entry 326 ", "3000Hz", "release" },
    };
    for (probes) |p| {
        const base = t.fmt("lang/{s}/data/", .{p[0]});
        const r = try t.run(&.{
            dc,                                                          "--explain",                                    t.fmt("targets/F{s}", .{p[1]}),    p[2],                           p[3],                                p[4],                           p[5],
            t.fmt("{s}phones.tsv", .{base}),                             t.fmt("{s}phones-features.tsv", .{base}),       t.fmt("{s}groups.rules", .{base}), t.fmt("{s}mouth.tsv", .{base}), t.fmt("{s}codes-core.tsv", .{base}), t.fmt("{s}codes.tsv", .{base}), t.fmt("{s}targets.layout", .{base}),
            t.fmt("tests/expected/{s}/targets.expected", .{base[5..9]}), t.fmt("{s}formant-{s}.rules", .{ base, p[1] }),
        }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, p[6]) == null or std.mem.find(u8, r.stdout, t.fmt("level {s} ", .{p[7]})) == null or std.mem.find(u8, r.stdout, t.fmt("span {s} ", .{p[8]})) == null)
            t.report("wrong boundary or rate result {s} {s}", .{ r.stdout, r.stderr });
    }
    t.finish("checked F2 and F3 endpoints, syllable and word boundaries, spans and signed levels", .{});
}
