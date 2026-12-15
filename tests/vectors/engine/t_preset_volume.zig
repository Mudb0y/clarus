//! t_preset_volume BUILD_DIR -- forced runs honour the requested preset voice's full settings
//! (including volume across shared-family dialects and CLARUS_LF_LATER_LINEAGE languages).
//!
//! In each of the five affected dialects/languages (British English, Latin American Spanish,
//! Canadian French, Finnish, Brazilian Portuguese), at two preset voices, `clarus` speaks a sentence,
//! `clarus-stage` writes free-run plan/points, and forcing from those files with the same preset
//! voice must match `clarus`'s samples byte for byte, while forcing preset voice 1 differs.

const std = @import("std");
const harness = @import("harness");

const sentences = [_]struct { tag: []const u8, text: []const u8 }{
    .{ .tag = "engb", .text = "The cat sleeps in the house." },
    .{ .tag = "esus", .text = "El gato duerme en la casa." },
    .{ .tag = "frca", .text = "Le chat dort dans la maison." },
    .{ .tag = "fifi", .text = "Kissa istuu talossa." },
    .{ .tag = "ptbr", .text = "O gato dorme na casa." },
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_preset_volume");
    const stage = t.program("tools/clarus-stage");
    const clarus = t.program("clarus");
    if (!t.exists(stage) or !t.exists(clarus))
        t.skip("t_preset_volume: clarus-stage or clarus in this build is not implemented yet", .{});

    for ([_][]const u8{ "2", "3" }) |voice| {
        for (sentences) |s| try one(&t, stage, clarus, s.tag, voice, s.text);
    }
    t.finish("t_preset_volume: a forced run at voices 2 and 3 is the library's (engb esus frca fifi ptbr)", .{});
}

fn one(t: *harness.Test, stage: []const u8, clarus: []const u8, tag: []const u8, voice: []const u8, text: []const u8) !void {
    const d = t.tmpPath(t.fmt("{s}-{s}", .{ tag, voice }));
    try t.makeDir(d);
    const lib = t.fmt("{s}/lib.wav", .{d});
    const free = t.fmt("{s}/free.wav", .{d});
    const forced = t.fmt("{s}/forced.wav", .{d});
    const v1 = t.fmt("{s}/v1.wav", .{d});
    const seg = t.fmt("L3={s}/seg", .{d});
    const str = t.fmt("L5={s}/str", .{d});

    var r = try t.run(&.{ clarus, "-L", tag, "-v", voice, "-o", lib, "--", text }, .{});
    if (!r.ok()) return t.fail("{s} voice {s}: the library failed: {s}", .{ tag, voice, r.firstErr() });
    r = try t.run(&.{ stage, "-L", tag, "-v", voice, "-w", free, "--emit", seg, "--emit", str, "--", text }, .{});
    if (!r.ok()) return t.fail("{s} voice {s}: the free run failed: {s}", .{ tag, voice, r.firstErr() });
    _ = t.check(t.same(lib, free), "{s} voice {s}: the driver's free run is not the library's", .{ tag, voice });
    r = try t.run(&.{ stage, "-L", tag, "-v", voice, "--force", seg, "--force", str, "-w", forced }, .{});
    if (!r.ok()) return t.fail("{s} voice {s}: the forced run failed: {s}", .{ tag, voice, r.firstErr() });
    _ = t.check(
        t.same(lib, forced),
        "{s} voice {s}: forced from its own plan and points, the samples are not the library's",
        .{ tag, voice },
    );
    // Whether this run succeeds is not checked: only that it does not give voice VOICE's samples.
    _ = try t.run(&.{ stage, "-L", tag, "-v", "1", "--force", seg, "--force", str, "-w", v1 }, .{});
    if (t.same(lib, v1)) t.fail(
        "{s} voice {s}: forced at voice 1 the samples are still voice {s}'s: the test cannot see the preset",
        .{ tag, voice, voice },
    );
}
