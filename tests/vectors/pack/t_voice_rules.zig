//! Voice rules must reproduce the arithmetic, tables and built-in checks.
//! Exercise the inclusive boundaries independently of the generated probes.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_voice_rules");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/voice.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const common = "lang/voice.rules";
    const source = "lang/enus/data/voice.rules";
    const reference = "tests/expected/enus/voice.clm";
    const local = try t.read(source);
    const queries =
        \\remap1 $0=350
        \\remap1 $0=351
        \\remap1 $0=500
        \\remap1 $0=501
        \\remap1 $0=651
        \\remap4 $0=3650
        \\remap4 $0=3651
        \\remap5 $0=2700
        \\remap5 $0=2701
        \\vol0
        \\
    ;
    const original = "= 374\n= 386\n= 550\n= 591\n= 813\n= 4197\n= 4200\n= 3240\n= 3106\n= 0\n";
    for ([_]bool{ false, true }) |change| {
        const rule = if (change) try std.mem.replaceOwned(u8, t.arena, local, "107%", "109%") else local;
        try t.write(edit, rule);
        const build = try t.run(&.{ dc, "-o", pack, edit, common }, .{});
        if (build.status != 0) t.report("voice source refused {s}", .{build.stderr});
        const expected = if (change) try std.mem.replaceOwned(u8, t.arena, original, "374", "381") else original;
        const eval = try t.run(&.{ dc, "--eval", "voice", "--pack", pack }, .{ .stdin = queries });
        if (eval.status != 0 or !std.mem.eql(u8, eval.stdout, expected))
            t.report("unexpected voice arithmetic {s} {s}", .{ eval.stdout, eval.stderr });
        const verify = try t.run(&.{ dc, "--check", "--against", pack, reference }, .{});
        if ((!change and verify.status != 0) or (change and (verify.status != 1 or
            std.mem.find(u8, verify.stderr, "model/voice differs") == null)))
            t.report("incorrect voice comparison {s}", .{verify.stderr});
    }
    const trace = try t.run(&.{ dc, "--explain", "voice/remap4", common, source, "$0=3651" }, .{});
    if (trace.status != 0 or std.mem.find(u8, trace.stdout, "female F4 hold 4200Hz above 3650Hz") == null or
        std.mem.find(u8, trace.stdout, common ++ ":") == null)
        t.report("missing shared voice source {s} {s}", .{ trace.stdout, trace.stderr });
    const trace_local = try t.run(&.{ dc, "--explain", "voice/remap1", common, source, "$0=351" }, .{});
    if (trace_local.status != 0 or std.mem.find(u8, trace_local.stdout, "female F1 351Hz at 110%") == null or
        std.mem.find(u8, trace_local.stdout, source ++ ":") == null)
        t.report("missing local voice source {s} {s}", .{ trace_local.stdout, trace_local.stderr });

    for ([_]struct { []const u8, []const u8 }{
        .{ "107%", "0%" },
        .{ "350Hz", "350" },
        .{ "500Hz", "350Hz" },
        .{ "female F1", "female F2" },
        .{ "female F1", "female F8" },
        .{ "125%", "125% through" },
        .{ "4000Hz", "2600Hz" },
        .{ "4600Hz", "999999Hz" },
        .{ "volume-zero mute", "volume-zero loud" },
        .{ "volume-zero mute", "fixed F6=5000" },
        .{ "volume-zero mute", "fixed F1=500" },
        .{ "volume-zero mute", "rest male 0Hz 1Hz 1Hz 1Hz 1Hz 1Hz 1Hz" },
        .{ "volume-zero mute", "" },
    }) |bad| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, local, bad[0], bad[1]));
        const result = try t.run(&.{ dc, "-o", pack, common, edit }, .{});
        if (result.status != 1 or std.mem.find(u8, result.stderr, edit) == null)
            t.report("bad voice edit {s} should have failed {s}", .{ bad[1], result.stderr });
    }
    t.finish("checked voice formulas, edit, trace, equivalence and invalid inputs", .{});
}
