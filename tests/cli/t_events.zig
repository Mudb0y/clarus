//! t_events BUILD_DIR -- clarus-events: validate event line fields, monotonic offsets up to
//! utterance end, and audio match against clarus.
//!
//! clarus-events is the ECI layer's driver, in a build made with -Deci; without it the test skips.
//! It writes its lines to standard output in the system's text mode and to a file named by -o in
//! binary, so that on Windows the two differ by their line ends alone: they are compared line by
//! line, as on POSIX, where the bytes are the same.

const std = @import("std");
// The ECI callback encodes pointers as 32-bit integers. Under __PAGEZERO
// the three replies carrying such pointers cannot be sent.
const no_low32 = @import("builtin").os.tag == .macos and @sizeOf(usize) == 8;
const harness = @import("harness");
const lib = @import("lib.zig");

const sentence = "Hello there world.";

/// The kinds of line clarus-events prints.
const kinds: []const []const u8 = &.{
    "phoneme", "index", "string", "audio", "phonemes", "waveform", "word", "message", "end",
};

pub fn main(init: std.process.Init) !void {
    var c = try lib.Cli.init(init, "t_events");
    const t = &c.t;
    const eve = c.events;
    if (!t.exists(eve)) t.skip("t_events: clarus-events is not implemented yet", .{});
    try c.needEngine();

    const e = try lines(&c, "e.txt", &.{ eve, "-w", c.path("e.wav"), sentence });
    if (!e.ok) c.fail("clarus-events", .{});
    parse(&c, e);
    _ = try c.run(&.{ c.clarus, "-o", c.path("v.wav"), sentence }, .{});
    if (!c.same(c.path("e.wav"), c.path("v.wav"))) c.fail("the wave of clarus-events is not clarus's", .{});
    const total = lib.field(e.last, 1);
    const samples = c.wavSamples(c.path("v.wav"));
    if (!std.mem.eql(u8, total, t.fmt("{d}", .{samples})))
        c.fail("end offset {s} is not the wave's {d} samples", .{ total, samples });
    if (e.has("\tphoneme\t") == no_low32) c.fail("unexpected phoneme reply count", .{});
    if (!std.mem.eql(u8, lib.field(e.last, 4), "11025")) c.fail("end does not carry the rate", .{});

    // -N: no phoneme lines, the same wave
    const n = try lines(&c, "n.txt", &.{ eve, "-N", sentence });
    parse(&c, n);
    if (n.has("\tphoneme\t")) c.fail("-N left phoneme lines in", .{});
    if (!std.mem.eql(u8, n.last, e.last)) c.fail("-N changed the length", .{});

    // index marks: where they stand in the text and in the order of the options
    const i = try lines(&c, "i.txt", &.{ eve, "-N", "-i", "1", "-t", "Hello ", "-i", "2", "-t", "there world.", "-i", "3" });
    parse(&c, i);
    var order: std.ArrayList(u8) = .empty;
    var it = harness.allLines(i.text);
    while (it.next()) |line| {
        if (std.mem.find(u8, line, "\tindex\t") == null) continue;
        try order.print(t.arena, "{s} ", .{lib.field(line, 3)});
    }
    if (!std.mem.eql(u8, order.items, "1 2 3 ")) c.fail("index marks out of order", .{});
    if (!std.mem.eql(u8, try i.offsetsOf(t.arena, "\tindex\t3"), lib.field(i.last, 1)))
        c.fail("the last index is not at the end", .{});
    const first = std.fmt.parseInt(i64, try i.offsetsOf(t.arena, "\tindex\t1"), 10) catch null;
    const second = std.fmt.parseInt(i64, try i.offsetsOf(t.arena, "\tindex\t2"), 10) catch null;
    if (first == null or second == null or first.? >= second.?) c.fail("index 1 is not before index 2", .{});
    const neg = try c.run(&.{ eve, "-N", "-i", "-5", "hello" }, .{});
    if (neg.ok()) c.fail("a negative index was accepted by the command line", .{});

    // named marks, and -A
    const m = try lines(&c, "m.txt", &.{ eve, "-A", "-N", "-t", "one `ui\"mark\" two `aud\"sound\" three" });
    parse(&c, m);
    if (m.hasEnding("\tstring\tmark") == no_low32) c.fail("unexpected string mark count", .{});
    if (m.hasEnding("\taudio\tsound") == no_low32) c.fail("unexpected audio mark count", .{});

    // --waveform: the buffers, which add up to the end (when there are any)
    const wf = try lines(&c, "wf.txt", &.{ eve, "--waveform", "-N", sentence });
    parse(&c, wf);
    var sum: u64 = 0;
    var buffers: usize = 0;
    it = harness.allLines(wf.text);
    while (it.next()) |line| {
        if (std.mem.find(u8, line, "\twaveform\t") == null) continue;
        buffers += 1;
        sum += std.fmt.parseInt(u64, lib.field(line, 3), 10) catch 0;
    }
    if (buffers != 0 and !std.mem.eql(u8, t.fmt("{d}", .{sum}), lib.field(wf.last, 1)))
        c.fail("waveform buffers sum to {d}", .{sum});

    // -G: the phonemes as text, no samples
    const g = try lines(&c, "g.txt", &.{ eve, "-G", sentence });
    parse(&c, g);
    if (!g.has("\tphonemes\t")) c.fail("-G reported no phonemes", .{});
    if (!std.mem.eql(u8, lib.field(g.last, 1), "0")) c.fail("-G made samples", .{});

    // -o: the lines in a file, nothing on standard output
    const o = try c.run(&.{ eve, "-o", c.path("o.txt"), sentence }, .{});
    if (o.stdout.len != 0) c.fail("-o left output on stdout", .{});
    const file = t.read(c.path("o.txt")) catch "";
    if (!sameLines(file, e.text)) c.fail("-o differs from standard output", .{});

    // a text field is escaped: no tab or control byte inside one
    const esc = try lines(&c, "esc.txt", &.{ eve, "-A", "-N", "-t", "a `ui\"x\ty\" b" });
    parse(&c, esc);
    t.say("ok", .{});
}

/// What clarus-events printed on standard output for one run.
const Lines = struct {
    /// The file the lines were kept in, which names them in a message.
    path: []const u8,
    text: []const u8,
    /// The last line, as `tail -n 1` gives it.
    last: []const u8,
    ok: bool,

    /// Whether a line holds `needle`.
    fn has(l: Lines, needle: []const u8) bool {
        var it = harness.allLines(l.text);
        while (it.next()) |line| {
            if (std.mem.find(u8, line, needle) != null) return true;
        }
        return false;
    }

    /// Whether a line ends in `suffix`.
    fn hasEnding(l: Lines, suffix: []const u8) bool {
        var it = harness.allLines(l.text);
        while (it.next()) |line| {
            if (std.mem.endsWith(u8, line, suffix)) return true;
        }
        return false;
    }

    /// The offsets of the lines that hold `needle`, a line each, as `grep | cut -f1` gives them.
    fn offsetsOf(l: Lines, arena: std.mem.Allocator, needle: []const u8) ![]const u8 {
        var out: std.ArrayList(u8) = .empty;
        var it = harness.allLines(l.text);
        while (it.next()) |line| {
            if (std.mem.find(u8, line, needle) == null) continue;
            if (out.items.len != 0) try out.append(arena, '\n');
            try out.appendSlice(arena, lib.field(line, 1));
        }
        return out.items;
    }
};

/// Runs clarus-events with its standard output kept in the test's file `name`.
fn lines(c: *lib.Cli, name: []const u8, argv: []const []const u8) !Lines {
    const r = try c.run(argv, .{});
    const path = c.path(name);
    try c.t.write(path, r.stdout);
    return .{
        .path = path,
        .text = r.stdout,
        .last = lastLine(r.stdout),
        .ok = r.ok(),
    };
}

/// Ends the test unless every line is one of the kinds, with its fields, the offsets never fall,
/// and the one end line is the last; what is wrong is printed a line each first.
fn parse(c: *lib.Cli, l: Lines) void {
    const t = &c.t;
    var bad = false;
    var last: u64 = 0;
    var ends: usize = 0;
    var no: usize = 0;
    var it = harness.allLines(l.text);
    while (it.next()) |line| {
        no += 1;
        const offset = lib.field(line, 1);
        const kind = lib.field(line, 2);
        const nf = lib.fieldCount(line);
        if (!lib.allOf(offset, lib.digits, true)) {
            t.say("line {d}: offset {s}", .{ no, offset });
            bad = true;
        }
        const value = leadingNumber(offset);
        if (value < last) {
            t.say("line {d}: offset goes back", .{no});
            bad = true;
        }
        last = value;
        const eql = std.mem.eql;
        if (eql(u8, kind, "phoneme") and (nf != 12 or !isPhonemeCode(lib.field(line, 4)))) {
            t.say("line {d}: phoneme", .{no});
            bad = true;
        }
        if (eql(u8, kind, "index") and (nf != 3 or !isInteger(lib.field(line, 3)))) {
            t.say("line {d}: index", .{no});
            bad = true;
        }
        if ((eql(u8, kind, "string") or eql(u8, kind, "audio") or eql(u8, kind, "phonemes")) and nf != 3) {
            t.say("line {d}: {s}", .{ no, kind });
            bad = true;
        }
        if (eql(u8, kind, "waveform") and (nf != 3 or !lib.allOf(lib.field(line, 3), lib.digits, true))) {
            t.say("line {d}: waveform", .{no});
            bad = true;
        }
        if (eql(u8, kind, "end")) {
            ends += 1;
            if (nf != 4 or !isOne(lib.field(line, 3)) or !lib.allOf(lib.field(line, 4), lib.digits, true)) {
                t.say("line {d}: end", .{no});
                bad = true;
            }
        }
        for (kinds) |k| {
            if (eql(u8, kind, k)) break;
        } else {
            t.say("line {d}: kind {s}", .{ no, kind });
            bad = true;
        }
    }
    if (ends != 1) {
        t.say("end lines: {d}", .{ends});
        bad = true;
    }
    if (bad) c.fail("{s} does not parse", .{l.path});
    if (!std.mem.eql(u8, lib.field(l.last, 2), "end")) c.fail("{s}: end is not the last line", .{l.path});
}

/// The number at the start of a field, as awk's `$1 + 0` reads it (0 when there is none).
fn leadingNumber(text: []const u8) u64 {
    var n: u64 = 0;
    for (text) |byte| {
        if (!std.ascii.isDigit(byte)) break;
        n = n *| 10 +| (byte - '0');
    }
    return n;
}

/// ^0x[0-9a-f]{8}$
fn isPhonemeCode(text: []const u8) bool {
    return text.len == 10 and std.mem.startsWith(u8, text, "0x") and lib.allOf(text[2..], "0123456789abcdef", true);
}

/// ^-?[0-9]+$
fn isInteger(text: []const u8) bool {
    const digits = if (std.mem.startsWith(u8, text, "-")) text[1..] else text;
    return lib.allOf(digits, lib.digits, true);
}

/// Whether awk's `$3 == 1` holds: a field that reads as a number is compared as one, any other
/// as the string "1".
fn isOne(text: []const u8) bool {
    const trimmed = std.mem.trim(u8, text, " ");
    if (!lib.allOf(trimmed, "0123456789.+-eE", true)) return std.mem.eql(u8, text, "1");
    const value = std.fmt.parseFloat(f64, trimmed) catch return std.mem.eql(u8, text, "1");
    return value == 1;
}

/// The last line of a text, without its line end.
fn lastLine(text: []const u8) []const u8 {
    var last: []const u8 = "";
    var it = harness.allLines(text);
    while (it.next()) |line| last = line;
    return last;
}

/// Whether two texts have the same lines, whatever their line ends.
fn sameLines(a: []const u8, b: []const u8) bool {
    var x = harness.allLines(a);
    var y = harness.allLines(b);
    while (true) {
        const p = x.next();
        const q = y.next();
        if (p == null or q == null) return p == null and q == null;
        if (!std.mem.eql(u8, p.?, q.?)) return false;
    }
}
