//! t_session BUILD_DIR -- `clarus-stage` plays a full session using synthetic pronunciation
//! annotations, verifying parity with the public `clarus` CLI:
//!
//!   - settings made once give the samples the clarus command (libclarus) gives for them;
//!   - setting voice parameters in both engine and real-world units produces identical samples;
//!   - session files and equivalent CLI options produce identical samples and event lines;
//!   - 200 wpm maps to engine speed 58, sample for sample;
//!   - defaults match fresh instance initial settings;
//!   - reset + reapplying settings matches a fresh instance byte for byte;
//!   - absolute speed annotations persist across utterances and stop, reset on preset copy, and
//!     respond to setting the getter's speed via `vset`;
//!   - `vset` between chunks changes only the second utterance;
//!   - dictionaries and index marks are handled cleanly.

const std = @import("std");
const harness = @import("harness");

const A = "`[.1hE.0lo] `[.1Der], `[.2mi.1stR] `[.1tAt.0R].";
const P = "`[.1tIb] `[.1gHn].";
const F = "`vs150 `[.1tIb] `[.1gHn].";

/// The settings made once: the driver's options (ECI's rate codes), then the same settings as the
/// clarus command takes them (rates in hertz).
const pairs = [_]struct { stage: []const u8, clarus: []const u8 }{
    .{ .stage = "-v 3", .clarus = "-v 3" },
    .{ .stage = "-s 70", .clarus = "-s 70" },
    .{ .stage = "-v 2 -s 120 -p 30 -P 70", .clarus = "-v 2 -s 120 -p 30 -P 70" },
    .{ .stage = "-V 60 -R 2", .clarus = "-V 60 -R 22050" },
    .{ .stage = "-R 0", .clarus = "-R 8000" },
    .{ .stage = "-R 5 -W", .clarus = "-R 44100 -W" },
};

const Session = struct {
    t: *harness.Test,
    stage: []const u8,

    /// clarus-stage free: its waves NAME.wav, NAME.2.wav ... and lines NAME.ev.
    fn run(s: Session, name: []const u8, args: []const []const u8) !void {
        const t = s.t;
        var argv: std.ArrayList([]const u8) = .empty;
        const events = t.tmpPath(t.fmt("{s}.ev", .{name}));
        const wave = t.tmpPath(t.fmt("{s}.wav", .{name}));
        try argv.appendSlice(t.arena, &.{ s.stage, "-L", "enus", "-o", events, "-w", wave });
        try argv.appendSlice(t.arena, args);
        const r = try t.run(argv.items, .{});
        if (r.ok()) return;
        if (std.mem.find(u8, r.stderr, "NOSYS") != null)
            t.skip("t_session: a module on US English's path is not implemented yet", .{});
        t.fail("{s}: clarus-stage failed: {s}", .{ name, r.firstErr() });
    }

    /// The hash of a wave's samples: of nothing when it is missing, as `tail | sha256sum` gives.
    fn pcm(s: Session, name: []const u8) [64]u8 {
        const bytes = s.t.read(s.t.tmpPath(name)) catch "";
        return harness.sha256Hex(if (bytes.len > 44) bytes[44..] else "");
    }

    /// The length of a wave past its header; -44 when it is missing, as `wc -c` leaves it.
    fn len(s: Session, name: []const u8) i64 {
        const bytes = s.t.read(s.t.tmpPath(name)) catch "";
        return @as(i64, @intCast(bytes.len)) - 44;
    }

    fn same(s: Session, a: []const u8, b: []const u8, what: []const u8) void {
        if (!std.mem.eql(u8, &s.pcm(a), &s.pcm(b))) s.t.fail("{s}: {s} and {s} differ", .{ what, a, b });
    }

    fn differ(s: Session, a: []const u8, b: []const u8, what: []const u8) void {
        if (std.mem.eql(u8, &s.pcm(a), &s.pcm(b))) s.t.fail("{s}: {s} and {s} are the same", .{ what, a, b });
    }
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_session");
    const stage = t.program("tools/clarus-stage");
    const clarus = t.program("clarus");
    if (!t.exists(stage) or !t.exists(clarus))
        t.skip("t_session: clarus-stage or clarus in this build is not implemented yet", .{});
    const s: Session = .{ .t = &t, .stage = stage };

    try s.run("plain", &.{ "-A", "--", A });
    _ = t.check(s.len("plain.wav") > 0, "nothing was spoken", .{});

    for (pairs) |pair| {
        const k = try t.arena.dupe(u8, pair.stage);
        for (k) |*c| {
            if (!std.ascii.isAlphanumeric(c.*)) c.* = '_';
        }
        var args: std.ArrayList([]const u8) = .empty;
        try args.append(t.arena, "-A");
        try appendWords(&t, &args, pair.stage);
        try args.appendSlice(t.arena, &.{ "--", A });
        try s.run(t.fmt("f{s}", .{k}), args.items);

        const lib = t.tmpPath(t.fmt("l{s}.wav", .{k}));
        args.clearRetainingCapacity();
        try args.appendSlice(t.arena, &.{ clarus, "-L", "en-US", "-A" });
        try appendWords(&t, &args, pair.clarus);
        try args.appendSlice(t.arena, &.{ "-o", lib, "--", A });
        const r = try t.run(args.items, .{});
        if (!r.ok()) t.fail("clarus {s}: {s}", .{ pair.clarus, r.firstErr() });
        if (!t.same(t.tmpPath(t.fmt("f{s}.wav", .{k})), lib))
            t.fail("{s}: the library's samples are not the driver's", .{pair.stage});
    }
    s.differ("plain.wav", "f_v_3.wav", "voice 3");

    // real-world units: 200 words a minute is speed 58
    try s.run("wpm", &.{ "-A", "-r", "-s", "200", "--", P });
    try s.run("s58", &.{ "-A", "-s", "58", "--", P });
    s.same("wpm.wav", "s58.wav", "-r -s 200 against -s 58");
    try s.run("vwpm", &.{ "-A", "-r", "-t", P, "--vset", "speed=200", "-t", P });
    try s.run("v58", &.{ "-A", "-t", P, "--vset", "speed=58", "-t", P });
    s.same("vwpm.wav", "v58.wav", "--vset speed=200 with -r against speed=58");

    // a session file and the same session as options
    const cls = t.tmpPath("s.cls");
    try t.write(cls, "lang enus\n" ++
        "annotations\n" ++
        "voice 2\n" ++
        "vparam speed 80\n" ++
        "text " ++ A ++ "\n" ++
        "index 7\n" ++
        "set pause-mode 0\n" ++
        "vset pitch-baseline 40\n" ++
        "text " ++ P ++ "\n" ++
        "then\n" ++
        "copy-voice 4\n" ++
        "text " ++ P ++ "\n" ++
        "index 8\n" ++
        "then\n");
    const r = try t.run(&.{ stage, "--session", cls, "-o", t.tmpPath("file.ev"), "-w", t.tmpPath("file.wav") }, .{});
    if (!r.ok()) t.fail("session file: {s}", .{r.firstErr()});
    try s.run("opts", &.{
        "-A", "-v", "2",  "-s",           "80", "-t", A, "-i", "7", "-S", "pause-mode=0", "--vset", "pitch-baseline=40",
        "-t", P,    "-n", "--copy-voice", "4",  "-t", P, "-i", "8",
    });
    s.same("file.wav", "opts.wav", "the session file against its options, utterance 1");
    s.same("file.2.wav", "opts.2.wav", "the session file against its options, utterance 2");
    if (!t.same(t.tmpPath("file.ev"), t.tmpPath("opts.ev")))
        t.fail("the session file against its options: the lines differ", .{});
    const marks = if (t.read(t.tmpPath("file.ev"))) |ev| countLines(ev, "index") else |_| null;
    _ = t.check(marks == 2, "the session file: two marks expected", .{});

    // a default is what the instance starts with
    try s.run("d", &.{ "-D", "sample-rate=2", "-D", "pause-mode=0", "-A", "--", A });
    try s.run("s", &.{ "-A", "-S", "rate=2", "-S", "pause-mode=0", "-t", A });
    s.same("d.wav", "s.wav", "-D sample-rate=2 against -S rate=2");
    _ = t.check(s.len("d.wav") > s.len("plain.wav"), "a default rate of 22,050 Hz was not taken", .{});

    // a reset, then the settings again: a new instance's first utterance
    try s.run("r", &.{ "-A", "-v", "3", "-t", A, "-n", "--reset", "-S", "annotations=1", "--copy-voice", "3", "-t", A });
    s.same("r.wav", "r.2.wav", "a reset and the settings again");
    try s.run("rn", &.{ "-A", "-v", "3", "-t", A, "-n", "-t", A });
    s.differ("rn.wav", "rn.2.wav", "a second utterance");

    // an absolute annotation outlives its utterance and a stop; a copy of preset 1 ends it; and a
    // vset to the speed the getter showed before it takes effect
    try s.run("drift", &.{
        "-A", "-t", P,    "-n", "-t", F,        "-n",       "-t", P, "-n", "--stop", "-t", P, "-n", "--copy-voice", "1",
        "-t", P,    "-n", "-t", F,    "--vset", "speed=50", "-t", P,
    });
    _ = t.check(s.len("drift.3.wav") < s.len("drift.wav"), "the annotation did not outlive its utterance", .{});
    _ = t.check(s.len("drift.4.wav") == s.len("drift.3.wav"), "a stop undid a mirrored annotation", .{});
    _ = t.check(s.len("drift.5.wav") == s.len("drift.wav"), "a copy of preset 1 did not restore the voice", .{});
    try s.run("nodrift", &.{ "-A", "-t", P, "-n", "-t", P, "-n", "-t", P, "-n", "-t", P, "-n", "-t", P, "-n", "-t", P, "-t", P });
    try s.run("nodriftf", &.{ "-A", "-t", P, "-n", "-t", P, "-n", "-t", P, "-n", "-t", P, "-n", "-t", P, "-n", "-t", F, "-t", P });
    _ = t.check(
        s.len("drift.6.wav") > s.len("nodriftf.6.wav"),
        "a vset to the speed shown before an absolute annotation was not sent",
        .{},
    );

    // a vset between two pieces: the first piece as it was
    try s.run("v1", &.{ "-A", "-t", A, "-t", P });
    try s.run("v2", &.{ "-A", "-t", A, "--vset", "speed=150", "-t", P });
    _ = t.check(s.len("v2.wav") < s.len("v1.wav"), "--vset speed=150 between pieces changed nothing", .{});

    // a dictionary entry and a mark are taken
    try s.run("dict", &.{ "-A", "--dict-entry", "main=hello=goodbye", "-t", A, "-i", "3" });
    const dict = t.read(t.tmpPath("dict.ev")) catch "";
    _ = t.check(std.mem.find(u8, dict, "index") != null, "the mark after a dictionary entry was not reported", .{});

    t.finish("t_session: the settings made once give the library's samples; the sequenced items hold", .{});
}

/// Appends the words of `text`, split at spaces as the shell splits an unquoted variable.
fn appendWords(t: *harness.Test, list: *std.ArrayList([]const u8), text: []const u8) !void {
    var words = std.mem.tokenizeScalar(u8, text, ' ');
    while (words.next()) |word| try list.append(t.arena, word);
}

/// The number of lines that contain `needle`, as `grep -c` counts them.
fn countLines(text: []const u8, needle: []const u8) usize {
    var n: usize = 0;
    var it = harness.lines(text);
    while (it.next()) |line| {
        if (std.mem.find(u8, line, needle) != null) n += 1;
    }
    return n;
}
