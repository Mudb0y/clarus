//! t_period BUILD_DIR -- forced runs default to the language's own frame period.
//!
//! Ten languages use a 5 ms frame period and two scaled-rational languages (Finnish, Brazilian
//! Portuguese) use 1 ms. `clarus-stage` must match the language's default period unless overridden
//! with --period: for one sentence in each mode, a free run writes its level files, and the run
//! forced from those files with no --period must match the free run's samples byte for byte, while
//! forcing the other period must produce different samples.

const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_period");
    const stage = t.program("tools/clarus-stage");
    if (!t.exists(stage)) t.skip("t_period: clarus-stage in this build is not implemented yet", .{});

    try one(&t, stage, "fifi", "5", "Kissa istuu talossa.");
    try one(&t, stage, "ptbr", "5", "O gato dorme na casa.");
    try one(&t, stage, "enus", "1", "The cat sleeps in the house.");
    t.finish("t_period: a forced run is at the language's frame period (fifi, ptbr 1 ms; enus 5 ms)", .{});
}

/// Checks one language: `other` is the period, in milliseconds, that is not its own.
fn one(t: *harness.Test, stage: []const u8, tag: []const u8, other: []const u8, text: []const u8) !void {
    const d = t.tmpPath(tag);
    try t.makeDir(d);
    const free = t.fmt("{s}/free.wav", .{d});
    const seg = t.fmt("L3={s}/seg", .{d});
    const str = t.fmt("L5={s}/str", .{d});
    const frm = t.fmt("L6={s}/frm", .{d});
    const ev = t.fmt("LE={s}/ev", .{d});
    const r = try t.run(&.{
        stage, "-L", tag, "-w", free, "--emit", seg, "--emit", str, "--emit", frm, "--emit", ev, "--", text,
    }, .{});
    if (!r.ok()) return t.fail("{s}: the free run failed: {s}", .{ tag, r.firstErr() });

    for ([_][]const u8{ "L5", "L6" }) |level| {
        const wave = t.fmt("{s}/{s}.wav", .{ d, level });
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.appendSlice(t.arena, &.{ stage, "-L", tag, "--force", seg, "--force", str });
        if (std.mem.eql(u8, level, "L6")) try argv.appendSlice(t.arena, &.{ "--force", frm, "--force", ev });
        try argv.appendSlice(t.arena, &.{ "-w", wave });
        const forced = try t.run(argv.items, .{});
        if (!forced.ok()) {
            t.fail("{s}: the run forced to {s} failed: {s}", .{ tag, level, forced.firstErr() });
            continue;
        }
        if (!t.same(free, wave))
            t.fail("{s}: forced to {s} from its own levels, the samples are not the free run's", .{ tag, level });
    }

    // Whether this run succeeds is not checked: only that it does not give the free run's samples.
    const wrong = t.fmt("{s}/wrong.wav", .{d});
    _ = try t.run(&.{ stage, "-L", tag, "--period", other, "--force", seg, "--force", str, "-w", wrong }, .{});
    if (t.same(free, wrong)) t.fail(
        "{s}: at a period of {s} ms the forced run is still the free run's: the test cannot see the period",
        .{ tag, other },
    );
}
