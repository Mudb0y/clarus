//! t_refusals BUILD_DIR -- clarus-synth validates frame files and CLI usage cleanly.
//!
//! Every case of cases.zig is run through clarus-synth in the specified mode and
//! checked against its expected exit status (0 ok, 2 malformed or out-of-domain, 4 --check
//! mismatch). Refused files must report their filename and write no output. Also tests CLI
//! flag/path error statuses.

const std = @import("std");
const Io = std.Io;
const harness = @import("harness");
const cases = @import("cases.zig");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_refusals");
    const e = t.program("tools/clarus-synth");
    if (!t.exists(e)) t.fatal("{s} has not been built", .{e});
    const d = t.tmp;
    var n: usize = 0;

    // The format line as clarus-synth --gen writes it; firstLine leaves out a line end.
    const gen = try t.run(&.{ e, "--gen", "1", "-n", "0" }, .{});
    const format = harness.firstLine(gen.stdout);
    const all = cases.all(t.arena, format);
    for (all) |c| try t.write(t.fmt("{s}/cases/{s}.frames", .{ d, c.name }), c.frames);

    const outputs = [_][]const u8{ "raw", "emit", "wav", "2.wav" };
    for (all) |c| {
        const f = t.fmt("{s}/cases/{s}.frames", .{ d, c.name });
        const o = t.fmt("{s}/out", .{d});
        for (outputs) |x| Io.Dir.cwd().deleteFile(t.io, t.fmt("{s}.{s}", .{ o, x })) catch {};
        const raw = t.fmt("{s}.raw", .{o});
        const wav = t.fmt("{s}.wav", .{o});
        const r = try t.run(switch (c.mode) {
            .play => &.{ e, "--raw32", raw, "--emit", t.fmt("{s}.emit", .{o}), f },
            .check => &.{ e, "--check", "--raw32", raw, f },
            .wave => &.{ e, "-o", wav, f },
            .split => &.{ e, "-o", wav, "--split", f },
        }, .{});
        n += 1;
        if (r.status != c.status) {
            t.fail("{s} ({t}): status {?d}, expected {d}: {s}", .{ c.name, c.mode, r.status, c.status, r.firstErr() });
            continue;
        }
        if (c.status != 0) {
            if (std.mem.find(u8, r.stderr, t.fmt("{s}.frames", .{c.name})) == null)
                t.fail("{s}: refused without naming the file: {s}", .{ c.name, r.firstErr() });
            for (outputs) |x| {
                if (t.exists(t.fmt("{s}.{s}", .{ o, x })))
                    t.fail("{s}: refused with status {d}, and {s} was written all the same", .{ c.name, c.status, x });
            }
        } else switch (c.mode) {
            .play => if (!t.exists(raw) or !t.exists(t.fmt("{s}.emit", .{o})))
                t.fail("{s}: played, and an output is missing", .{c.name}),
            .check => if (!t.exists(raw)) t.fail("{s}: checked, and the samples are missing", .{c.name}),
            else => if (!t.exists(wav)) t.fail("{s}: played, and the wave is missing", .{c.name}),
        }
    }
    if (n < 200) t.fail("only {d} cases were run", .{n});

    // ---- the command line ---------------------------------------------------------------------------
    const ok = t.fmt("{s}/cases/ok-62.frames", .{d});
    const x = t.fmt("{s}/x.raw", .{d});
    const statuses = [_]struct { u8, []const u8, []const []const u8 }{
        .{ 2, "no output asked for", &.{ e, ok } },
        .{ 2, "an option that does not exist", &.{ e, "--bogus", "--raw32", x, ok } },
        .{ 2, "no frame file", &.{ e, "--raw32", x } },
        .{ 2, "two frame files", &.{ e, "--raw32", x, ok, ok } },
        .{ 2, "an option without its value", &.{ e, ok, "--raw32" } },
        .{ 2, "--split without -o", &.{ e, "--split", "--raw32", x, ok } },
        .{ 2, "--split to standard output", &.{ e, "--split", "-o", "-", ok } },
        .{ 2, "two outputs to standard output", &.{ e, "--raw32", "-", "--emit", "-", ok } },
        .{ 2, "-n without --gen", &.{ e, "-n", "5", "--raw32", x, ok } },
        .{ 2, "--gen with an output", &.{ e, "--gen", "1", "--raw32", x } },
        .{ 2, "--gen with a frame file", &.{ e, "--gen", "1", ok } },
        .{ 2, "--gen without a seed", &.{ e, "--gen", "seed" } },
        .{ 2, "--gen with an unknown profile", &.{ e, "--gen", "1:loud" } },
        .{ 2, "--gen with a bad count", &.{ e, "--gen", "1", "-n", "many" } },
        .{ 1, "a frame file that is not there", &.{ e, "--raw32", x, t.fmt("{s}/no-such-file", .{d}) } },
        .{ 1, "an output that cannot be made", &.{ e, "--raw32", t.fmt("{s}/no-such-directory/x.raw", .{d}), ok } },
        .{ 1, "a wave that cannot be made", &.{ e, "-o", t.fmt("{s}/no-such-directory/x.wav", .{d}), ok } },
        .{ 1, "an emit that cannot be made", &.{ e, "--emit", t.fmt("{s}/no-such-directory/x.tsv", .{d}), ok } },
    };
    for (statuses) |s| _ = try status(&t, &n, s[0], s[1], s[2]);
    const help = try status(&t, &n, 0, "-h", &.{ e, "-h" });
    if (!harness.hasLineStarting(help.stdout, "usage: clarus-synth"))
        t.fail("-h did not print the usage on standard output", .{});
    _ = try status(&t, &n, 0, "--help among other things", &.{ e, "--raw32", x, "--help", ok });
    const after = t.fmt("{s}/after.raw", .{d});
    const eq = t.fmt("{s}/eq.raw", .{d});
    const eq2 = t.fmt("{s}/eq2.wav", .{d});
    _ = try status(&t, &n, 0, "options after the file", &.{ e, ok, "--raw32", after, "-v" });
    _ = try status(&t, &n, 0, "--name=value and -oFILE", &.{
        e,                           t.fmt("--raw32={s}", .{eq}),   t.fmt("--emit={s}/eq.tsv", .{d}),
        t.fmt("-o{s}/eq.wav", .{d}), t.fmt("--output={s}", .{eq2}), "--",
        ok,
    });
    if (!t.same(after, eq)) t.fail("the two spellings of an option gave different samples", .{});
    const written = t.read(eq2) catch "";
    if (written.len == 0) t.fail("--output=FILE wrote nothing", .{});

    t.finish("t_refusals: {d} cases passed", .{n});
}

/// Runs a command line and holds it to the status it must end with.
fn status(t: *harness.Test, n: *usize, want: u8, what: []const u8, argv: []const []const u8) !harness.Test.Result {
    const r = try t.run(argv, .{});
    n.* += 1;
    if (r.status != want) t.fail("{s}: status {?d}, expected {d}: {s}", .{ what, r.status, want, r.firstErr() });
    return r;
}
