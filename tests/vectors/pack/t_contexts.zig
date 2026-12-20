//! Contextual spellings, linked segments and equivalence over independent inputs.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_contexts");
    const datac = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/segments.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const probes = [_]struct { []const u8, []const u8, []const u8 }{
        .{ "dede", "phone=aw boundary=word", "record 2 2 44 2 38 44 0" },
        .{ "engb", "phone=U previous=h two-back=t next=p", "sound S  source inserted  onset plain\nsound U  source none  onset aspirate" },
        .{ "eses", "phone=n next=b", "sound m  source n  onset plain" },
        .{ "esus", "phone=n next=g", "sound ng  source none  onset plain" },
        .{ "fifi", "phone=Y previous=h two-back=h", "sound e  source none  onset double-h" },
        .{ "frca", "phone=eu previous=v next=t three-ahead=I", "record 3 17 -1 0 35 -1 4 34 -1 4" },
        .{ "frfr", "phone=o previous=b next=p three-ahead=d", "record 3 24 -1 0 18 -1 4 32 -1 4" },
        .{ "itit", "phone=J next=J", "sound d  source none  onset plain" },
        .{ "plpl", "phone=n next=g", "sound G  source none  onset plain" },
        .{ "ptbr", "phone=a~ next=L", "record 2 9 -1 0 36 -1 0" },
        .{ "ptbr", "phone=i~ next=L", "record 1 18 -1 0" },
    };
    for (probes) |case| {
        const lang, const input, const expected = case;
        const dir = t.fmt("lang/{s}/data", .{lang});
        const inputs = [_][]const u8{
            t.fmt("{s}/phones.tsv", .{dir}), t.fmt("{s}/mouth.tsv", .{dir}), t.fmt("{s}/realise.rules", .{dir}),
        };
        const check = try t.run(&([_][]const u8{ datac, "--check", t.fmt("{s}/realise.clm", .{dir}) } ++ inputs), .{});
        if (check.status != 0 or std.mem.find(u8, check.stdout, "matching segment regions") == null)
            t.report("{s} comparison failed {s}", .{ lang, check.stderr });
        const build = try t.run(&([_][]const u8{ datac, "-o", pack } ++ inputs), .{});
        if (build.status != 0) t.report("{s} standalone program failed {s}", .{ lang, build.stderr });
        var args: std.ArrayList([]const u8) = .empty;
        try args.appendSlice(t.arena, &.{ datac, "--explain", "segments/seg", "--pack", pack });
        var words = std.mem.tokenizeScalar(u8, input, ' ');
        while (words.next()) |arg| try args.append(t.arena, arg);
        const result = try t.run(args.items, .{});
        if (result.status != 0 or std.mem.find(u8, result.stdout, expected) == null)
            t.report("{s} {s} expected {s}, got {s} {s}", .{ lang, input, expected, result.stdout, result.stderr });
    }

    const dir = "lang/ptbr/data/";
    const source = try t.read(dir ++ "realise.rules");
    const compile = [_][]const u8{ datac, "-o", pack, edit, dir ++ "phones.tsv", dir ++ "mouth.tsv" };
    const exception = "when phone a~ next L -> add M";
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, "when phone a~ next L -> plain"));
    const build = try t.run(&compile, .{});
    if (build.status != 0) t.report("valid edit failed {s}", .{build.stderr});
    const changed = try t.run(&.{ datac, "--explain", "segments/seg", "--pack", pack, "phone=a~", "next=L" }, .{});
    if (changed.status != 0 or std.mem.find(u8, changed.stdout, "record 1 9 -1 0") == null)
        t.report("expected the edited spelling {s} {s}", .{ changed.stdout, changed.stderr });
    const diff = try t.run(&.{ datac, "--check", edit, dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "realise.clm" }, .{});
    if (diff.status != 1 or std.mem.find(u8, diff.stderr, "differs at phone a~") == null)
        t.report("missed the nasal exception {s}", .{diff.stderr});

    const bad = [_][]const u8{
        "on i~",                               "within previous h\nend",         "when next $unknown -> plain",  "when next k next g -> plain",
        "when next p,,b -> plain",             "when after edge -> emit t/mute", "when stress unknown -> plain", "when phone-index under-64 -> plain",
        "when syllable-size under-0 -> plain", "when next L -> emit L=missing",  "when next L -> link missing",  "when next L -> emit t t t t",
        "otherwise plain",                     "end",
    };
    for (bad) |replacement| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, replacement));
        const result = try t.run(&compile, .{});
        if (result.status != 1) t.report("accepted {s}", .{replacement});
    }
    t.finish("checked {d} segment contexts, one spelling edit and {d} refusals", .{ probes.len, bad.len });
}
