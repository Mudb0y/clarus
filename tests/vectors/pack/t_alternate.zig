//! An explicitly paired condition selects between two encodings of one formant.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_alternate");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/f5.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/ptbr/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/ptbr/targets.expected" };
    const check = [_][]const u8{ dc, "--check" } ++ inputs;
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const source = try t.read(dir ++ "formant-5.rules");
    try t.write(edit, source);
    const original = try t.run(&check, .{});
    if (original.status != 0) t.report("F5 verification failed {s}", .{original.stderr});
    const changed = try std.mem.replaceOwned(u8, t.arena, source, "alternate 3600Hz when formants=reduced", "alternate 3651Hz when formants=reduced");
    try t.write(edit, changed);
    const mismatch = try t.run(&check, .{});
    if (mismatch.status != 1 or std.mem.find(u8, mismatch.stderr, "F5 differs from targets model") == null)
        t.report("missing F5 difference {s}", .{mismatch.stderr});
    const built = try t.run(&compile, .{});
    if (built.status != 0) t.report("cannot compile F5 edit {s}", .{built.stderr});
    const queries = [_][4][]const u8{
        .{ "v_nf=3", "v_rate8k=0", "entry 162 of 189", "level raw(-253)" },
        .{ "v_nf=3", "v_rate8k=1", "entry 162 of 189", "level raw(-253)" },
        .{ "v_nf=4", "v_rate8k=0", "entry 163 of 189", "level raw(-253)" },
        .{ "v_nf=4", "v_rate8k=1", "entry 164 of 189", "level 3651Hz" },
        .{ "v_nf=5", "v_rate8k=0", "entry 165 of 189", "level 3651Hz" },
    };
    for (queries) |q| {
        const args = [_][]const u8{ dc, "--explain", "targets/F5", "snd=10", q[0], q[1] };
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, q[2]) == null or std.mem.find(u8, r.stdout, q[3]) == null)
                t.report("bad paired F5 trace {s} {s}", .{ r.stdout, r.stderr });
        }
    }

    const header = source[0 .. std.mem.find(u8, source, "\n\n").? + 2];
    const valid =
        \\frequency first 2101Hz
        \\level F4
        \\within sound=b
        \\  alternate first first,2700Hz unless formants=under-5 rate!=8k
        \\end
        \\within sound=p
        \\  alternate first when rate=8k
        \\end
        \\alternate last 2400Hz,3904Hz when rate=8k
        \\span F4
        \\otherwise -> release
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, valid }));
    const probes = [_][4][]const u8{
        .{ "snd=b", "v_nf=4", "v_rate8k=0", "level 2101Hz,2700Hz" },
        .{ "snd=b", "v_nf=5", "v_rate8k=0", "level raw(-1803),2700Hz" },
        .{ "snd=b", "v_nf=4", "v_rate8k=1", "level raw(-1803),2700Hz" },
        .{ "snd=p", "v_nf=4", "v_rate8k=1", "level raw(-1803)" },
        .{ "snd=a", "v_nf=4", "v_rate8k=1", "level 2400Hz,raw(0)" },
        .{ "snd=a", "v_nf=4", "v_rate8k=0", "level 2400Hz,3904Hz" },
    };
    for (probes) |q| {
        const r = try t.run(&([_][]const u8{ dc, "--explain", "targets/F4", q[0], q[1], q[2] } ++ inputs), .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, q[3]) == null)
            t.report("wrong alternate endpoint {s} {s}", .{ r.stdout, r.stderr });
    }

    const reduced =
        \\frequency low 2201Hz
        \\frequency high 2400Hz
        \\level F4
        \\within sound=b
        \\  alternate glide(low,high,17ms) when formants=reduced
        \\end
        \\within sound=p
        \\  when formants=reduced -> alt(low),alt(4001Hz)@end
        \\  otherwise -> 3800Hz
        \\end
        \\alternate first 3904Hz,high when formants=reduced
        \\span F4
        \\otherwise -> release
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, reduced }));
    const reduced_pack = try t.run(&compile, .{});
    if (reduced_pack.status != 0) t.report("cannot compile reduced formants {s}", .{reduced_pack.stderr});
    // Packed inputs use the numeric sound IDs for b (10), p (26) and a (8).
    const cases = [_][6][]const u8{
        .{ "snd=10", "v_nf=3", "v_rate8k=1", "interior=16", "raw(-1703),raw(-1503)", "release" },
        .{ "snd=10", "v_nf=4", "v_rate8k=0", "interior=16", "2300Hz", "release" },
        .{ "snd=10", "v_nf=4", "v_rate8k=0", "interior=17", "raw(-1703),raw(-1503)", "release" },
        .{ "snd=10", "v_nf=4", "v_rate8k=1", "interior=17", "2201Hz,2400Hz", "release" },
        .{ "snd=10", "v_nf=5", "v_rate8k=0", "interior=16", "2300Hz", "release" },
        .{ "snd=10", "v_nf=5", "v_rate8k=0", "interior=17", "2201Hz,2400Hz", "release" },
        .{ "snd=26", "v_nf=3", "v_rate8k=1", "interior=16", "raw(-1703),raw(96)", "end" },
        .{ "snd=26", "v_nf=4", "v_rate8k=0", "interior=17", "raw(-1703),raw(96)", "end" },
        .{ "snd=26", "v_nf=4", "v_rate8k=1", "interior=17", "3800Hz", "release" },
        .{ "snd=8", "v_nf=3", "v_rate8k=0", "interior=17", "raw(0),2400Hz", "release" },
    };
    for (cases) |q| {
        const args = [_][]const u8{ dc, "--explain", "targets/F4", q[0], q[1], q[2], q[3] };
        const src = try t.run(&(args ++ inputs), .{});
        const data = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const level = t.fmt("level {s}", .{q[4]});
        const span = t.fmt("span {s}", .{q[5]});
        for ([_]@TypeOf(src){ src, data }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, level) == null or std.mem.find(u8, r.stdout, span) == null)
                t.report("expected {s} and {s} for {s} {s}", .{ level, span, r.stdout, r.stderr });
        }
    }

    for ([_][]const u8{
        "2100Hz",                                         "2100Hz when",                    "2100Hz if rate=8k",                    "first 2100Hz when rate=8k",
        "raw(-1) when rate=8k",                           "32768Hz when rate=8k",           "last 2100Hz,raw(-3) unless rate=8k",   "2100Hz when rate=8k -> 2150Hz",
        "2100Hz unless rate=8k\notherwise -> 2100Hz",     "3600Hz unless formants=reduced", "3600Hz when formants=reduced rate=8k", "glide(3600Hz,3600Hz,3ms) when formants=reduced",
        "glide(2300Hz,2400Hz,0ms) when formants=reduced", "alt(4000Hz) when rate=8k",
    }) |bad| {
        try t.write(edit, t.fmt("{s}level F4\nalternate {s}\nspan F4\notherwise -> release\n", .{ header, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("accepted bad alternate {s}", .{bad});
    }
    t.finish("checked signed endpoints, reduced counts, short glides and rounding", .{});
}
