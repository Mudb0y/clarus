//! t_session BUILD_DIR -- clarus-events --session: verify multi-utterance session playback
//! produces one combined events file and one WAV per utterance with per-utterance resetting
//! offsets and numbered end markers.
//!
//! clarus-events is the ECI layer's driver, in a build made with -Deci; without it the test skips.

const std = @import("std");
const harness = @import("harness");
const lib = @import("lib.zig");

pub fn main(init: std.process.Init) !void {
    var c = try lib.Cli.init(init, "t_session");
    const t = &c.t;
    const eve = c.events;
    if (!t.exists(eve)) t.skip("t_session: clarus-events is not implemented yet", .{});
    try c.needEngine();

    const help = try c.run(&.{ eve, "-h" }, .{});
    if (std.mem.find(u8, help.combined, "--session") == null)
        c.fail("clarus-events -h does not describe --session", .{});
    const s = c.path("s.cls");
    try t.write(s, "lang enus\ntext One two.\nthen\ntext Three four.\nthen\n");
    _ = try c.runOk(
        &.{ eve, "--session", s, "-o", c.path("e.txt"), "-w", c.path("w.wav") },
        .{},
        "a session of two utterances",
        .{},
    );
    const events = t.read(c.path("e.txt")) catch "";
    var ends: std.ArrayList([]const u8) = .empty;
    var numbers: std.ArrayList(u8) = .empty;
    var it = harness.allLines(events);
    while (it.next()) |line| {
        if (std.mem.find(u8, line, "\tend\t") == null) continue;
        try ends.append(t.arena, line);
        try numbers.print(t.arena, "{s} ", .{lib.field(line, 3)});
    }
    if (ends.items.len != 2) c.fail("two utterances do not give two end lines", .{});
    if (!std.mem.eql(u8, numbers.items, "1 2 ")) c.fail("the end lines are not numbered 1, 2", .{});
    if (t.size(c.path("w.wav")) == 0 or t.size(c.path("w.2.wav")) == 0)
        c.fail("the second utterance's wave is not w.2.wav", .{});
    if (t.exists(c.path("w.3.wav"))) c.fail("a third wave from two utterances", .{});
    // the first utterance alone is what clarus makes of the same text
    _ = try c.runOk(&.{ c.clarus, "-o", c.path("v.wav"), "One two." }, .{}, "clarus", .{});
    if (!c.same(c.path("w.wav"), c.path("v.wav")))
        c.fail("the first utterance of a session is not clarus's wave", .{});
    // offsets restart at nought: the first line of the second utterance is not past the first's end
    const second = secondFirstOffset(events) orelse "0";
    const last_end = lib.field(ends.items[ends.items.len - 1], 1);
    const a = std.fmt.parseInt(i64, second, 10) catch null;
    const b = std.fmt.parseInt(i64, last_end, 10) catch null;
    if (a == null or b == null or a.? > b.?) c.fail("offsets of the second utterance do not restart", .{});

    // a session with one-shot settings before synthesis and a reset between utterances
    try t.write(s, "lang enus\nreal-world\nvparam speed 200\ntext One two.\nthen\nreset\ntext One two.\nthen\n");
    _ = try c.runOk(&.{ eve, "--session", s, "-w", c.path("r.wav") }, .{}, "a session with a reset", .{});
    if (c.same(c.path("r.wav"), c.path("r.2.wav")))
        c.fail("a reset kept the settings made once (real-world, speed 200)", .{});
    // stop and reset stand only where the instance is idle: texts are added and not committed
    try t.write(s, "lang enus\ntext One two.\nstop\ntext Three.\nthen\n");
    try c.expectStatus(2, &.{ eve, "--session", s, "-o", c.path("x.txt") });

    // status: 77 for a language the build lacks, 2 for text beside a session, 1 for a file that is
    // not there
    try t.write(s, "lang jajp\ntext x\nthen\n");
    const list = try c.run(&.{ eve, "-L", "list" }, .{});
    if (!harness.hasLineStarting(list.stdout, "jajp")) try c.expectStatus(77, &.{ eve, "--session", s, "-o", c.path("x.txt") });
    try c.expectStatus(2, &.{ eve, "--session", s, "-G" });
    try c.expectStatus(2, &.{ eve, "--session", s, "hello" });
    try c.expectStatus(1, &.{ eve, "--session", c.path("none.cls") });
}

/// The offset of the first line after the first end line, unless that is an end line too: what
/// the script's awk printed.
fn secondFirstOffset(events: []const u8) ?[]const u8 {
    var ends: usize = 0;
    var it = harness.allLines(events);
    while (it.next()) |line| {
        const end = std.mem.eql(u8, lib.field(line, 2), "end");
        if (end) ends += 1;
        if (ends == 1 and !end) return lib.field(line, 1);
    }
    return null;
}
