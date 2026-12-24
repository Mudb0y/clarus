//! t_player BUILD_DIR -- clarus-synth plays, emits, and verifies frame files (docs/LEVELS.md
//! section 5), checking deterministic sample outputs, trailing frame periods, noise/source state
//! lifetimes, WAV headers, --split behaviour, and --gen determinism.

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;
const harness = @import("harness");
const cases = @import("cases.zig");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_player");
    const e = t.program("tools/clarus-synth");
    if (!t.exists(e)) t.fatal("{s} has not been built", .{e});
    var p: Player = .{ .t = &t, .e = e, .f = .init(t.arena) };
    const f = &p.f;
    const arena = t.arena;

    const voiced = cases.rowText(arena, "UI=5 F0=1000 AV=60 OQ=50");
    const noise = cases.rowText(arena, "UI=5 AF=70 AB=60");

    // ---- glottal pulse worked example ----------------------------------------------------------------
    try p.write("pulse.frames", f.head("OS=1").header().open().repeat(3, voiced));
    try p.play("pulse");
    p.same("pulse: samples delivered", p.count("pulse.raw"), "165");
    p.same("pulse: the first ten", p.samples("pulse.raw", 0, 10), "0 385 750 1092 1414 1714 1992 2248 2483 2696");
    p.same("pulse: the instant of closure", p.samples("pulse.raw", 54, 1), "-10140");
    p.same("pulse: 56 samples of closed phase", p.zeros("pulse.raw", 55, 56), "1");
    p.same("pulse: the second pulse", p.samples("pulse.raw", 111, 3), "0 392 763");
    // --emit: the same file with the three leading columns filled in
    const emitted = select(arena, p.read("pulse.emit"), .rows);
    p.same("emit: the header row", if (emitted.len > 0) cases.fields(emitted[0], 4) else "", "frame\toffset\tlength\tUI");
    {
        var got: std.ArrayList(u8) = .empty;
        for (emitted[emitted.len -| 3..]) |row|
            try got.print(arena, "{s},", .{replace(arena, cases.fields(row, 3), "\t", " ")});
        p.same("emit: the rows", got.items, "0 0 55,1 55 55,2 110 55,");
    }
    {
        var parameters: std.ArrayList([]const u8) = .empty;
        for (emitted) |row| try parameters.append(arena, from(row, 4));
        const rows = select(arena, p.read("pulse.frames"), .rows);
        p.same("emit: the parameters untouched", sameLines(parameters.items, rows), "same");
        const calls = select(arena, p.read("pulse.emit"), .calls);
        p.same("emit: the other lines untouched", sameLines(calls, select(arena, p.read("pulse.frames"), .calls)), "same");
    }
    // what was emitted plays to the same samples, passes --check, and is emitted again unchanged
    try t.write(p.path("pulse2.frames"), p.read("pulse.emit"));
    var r = try t.run(&.{ e, "--check", "--raw32", p.path("pulse2.raw"), "--emit", p.path("pulse2.emit"), p.path("pulse2.frames") }, .{});
    p.same("--check on what --emit wrote", p.status(r), "0");
    p.same("the emitted file gives the same samples", p.cmp("pulse.raw", "pulse2.raw"), "same");
    p.same("the emitted file is emitted unchanged", p.cmp("pulse2.frames", "pulse2.emit"), "same");
    // a wrong leading column is ignored without --check and is status 4 with it, nothing written
    try t.write(p.path("wrong.frames"), sedLines(arena, p.read("pulse.emit"), "1\t55\t55\t", "1\t56\t55\t"));
    r = try t.run(&.{ e, "--raw32", p.path("wrong.raw"), p.path("wrong.frames") }, .{});
    p.same("wrong leading columns, unchecked", t.fmt("{s} {s}", .{ p.status(r), p.cmp("pulse.raw", "wrong.raw") }), "0 same");
    Io.Dir.cwd().deleteFile(t.io, p.path("wrong.raw")) catch {};
    r = try t.run(&.{ e, "--check", "--raw32", p.path("wrong.raw"), p.path("wrong.frames") }, .{});
    p.same("wrong leading columns, checked", t.fmt("{s} {s}", .{
        p.status(r),
        if (t.exists(p.path("wrong.raw"))) "written" else "",
    }), "4 ");
    p.same("--check names the row", t.fmt("{d}", .{countLines(r.stderr, &.{ "wrong.frames:14:", "offset=56", "offset=55" })}), "1");

    // ---- samples per frame at both rates -------------------------------------------------------------
    for ([_][]const u8{ "8000", "11025" }) |sr| {
        _ = f.head(t.fmt("SR={s}", .{sr})).header().open();
        for ([_][]const u8{ "1", "2", "3", "4", "5", "10", "20", "0" }) |ui| _ = f.row(t.fmt("UI={s}", .{ui}));
        try p.write(t.fmt("len{s}.frames", .{sr}), f);
        try p.play(t.fmt("len{s}", .{sr}));
    }
    p.same("frame lengths at 8,000 Hz", p.column("len8000.emit", 3), "8 16 24 32 40 80 160 0 ");
    p.same("frame lengths at 11,025 Hz", p.column("len11025.emit", 3), "11 22 33 44 55 110 220 0 ");
    p.same("offsets add up", p.column("len11025.emit", 2), "0 11 33 66 110 165 275 495 ");
    p.same("silence is nought", t.fmt("{s} {s}", .{ p.count("len11025.raw"), p.zeros("len11025.raw", 0, 495) }), "495 1");
    try p.write("scale.frames", f.head("time_scale=37").header().open().row("UI=5").row("UI=40"));
    try p.play("scale");
    p.same("time_scale 37", p.column("scale.emit", 3), "20 163 ");

    // ---- bypass noise, volume scaling, and configure/open state lifecycle ----------------------------
    try p.write("noise.frames", f.start().repeat(3, noise));
    try p.play("noise");
    p.same("bypass noise", p.samples("noise.raw", 0, 8), "-105 -43 -222 328 -117 292 25 -284");
    try p.write("vol50.frames", f.head("volume=50").header().open().line(noise));
    try p.play("vol50");
    p.same("volume 50, from the head", p.samples("vol50.raw", 0, 8), "-52 -21 -111 164 -58 146 12 -142");
    try p.write("volm150.frames", f.start().line("# volume=-150").line(noise));
    try p.play("volm150");
    p.same("volume -150, from a volume line", p.samples("volm150.raw", 0, 8), "157 64 333 -492 175 -438 -37 426");
    try p.write("closed.frames", f.start().row("UI=5 AF=70 AB=60 AV=60"));
    try p.play("closed");
    p.same("noise halved while the source is closed", p.samples("closed.raw", 0, 8), "-53 -22 -111 164 -59 146 12 -142");
    // close and open leave the generators alone
    try p.write("reopen.frames", f.start().line(noise).line(noise).line("# close").open().line(noise));
    try p.play("reopen");
    p.same("noise carries on across close and open", p.cmp("noise.raw", "reopen.raw"), "same");
    // configure starts them again, with a close before it or without
    try p.write("reconf.frames", f.start().line(noise).line("# configure").open().line(noise).line("# close")
        .line("# configure").open().line(noise));
    try p.play("reconf");
    p.same(
        "noise starts again after configure",
        t.fmt("{s} / {s}", .{ p.samples("reconf.raw", 55, 8), p.samples("reconf.raw", 110, 8) }),
        "-105 -43 -222 328 -117 292 25 -284 / -105 -43 -222 328 -117 292 25 -284",
    );
    // create: a second synthesiser says what the first said, and is silent until its volume is set
    const all9 = "# configure SR=11025 NF=5 RS=8 GV=0 GH=0 GF=0 G0=0 OS=0 time_scale=100";
    try p.write("create.frames", f.start().line(noise).line("# create").line(all9).open().line(noise)
        .line("# volume=100").line(noise).line("# create").line(all9).line("# volume=100").open().line(noise));
    try p.play("create");
    p.same("create: no volume, no sound", p.zeros("create.raw", 55, 55), "1");
    p.same("create: the state ran on underneath", p.samples("create.raw", 110, 8), p.samples("noise.raw", 55, 8));
    p.same("create: a new synthesiser says what the first said", p.samples("create.raw", 165, 8), "-105 -43 -222 328 -117 292 25 -284");
    {
        const rows = select(arena, p.read("create.emit"), .rows);
        const last = if (rows.len > 0) rows[rows.len - 1] else "";
        p.same("create: the offsets run on", replace(arena, cases.fields(last, 3), "\t", " "), "3 165 55");
    }

    // ---- cascade keep-alive timer: rings for 20 ms of blocks, then stops ------------------------------
    const ring = cases.rowText(arena, "UI=5 F0=1000 AV=60 OQ=50 F1=500 B1=60");
    const quiet = cases.rowText(arena, "UI=5 F0=1000 OQ=50 F1=500 B1=60");
    for ([_][]const u8{ "8000", "11025" }) |sr| {
        try p.write(t.fmt("ring{s}.frames", .{sr}), f.head(t.fmt("SR={s} NF=1", .{sr})).header().open()
            .repeat(10, ring).repeat(20, quiet));
        try p.play(t.fmt("ring{s}", .{sr}));
    }
    p.same(
        "ringing at 11,025 Hz: 275 samples, then nought",
        t.fmt("{s} {s}", .{ p.zeros("ring11025.raw", 805, 20), p.zeros("ring11025.raw", 825, 825) }),
        "0 1",
    );
    p.same(
        "ringing at 8,000 Hz: 160 samples, then nought",
        t.fmt("{s} {s}", .{ p.zeros("ring8000.raw", 540, 20), p.zeros("ring8000.raw", 560, 640) }),
        "0 1",
    );

    // ---- the wave: a canonical header, the low sixteen bits wrapped, --split ---------------------------
    try p.write("loud.frames", f.head("OS=1 volume=1000").header().open().line(voiced));
    r = try t.run(&.{ e, "-o", p.path("loud.wav"), "--raw32", p.path("loud.raw"), "-v", p.path("loud.frames") }, .{});
    if (!r.ok()) t.fail("loud was refused", .{});
    const loud = p.read("loud.wav");
    p.same("the 32-bit value is beyond sixteen bits", p.samples("loud.raw", 54, 1), "-101400");
    p.same(
        "the wave holds its low sixteen bits, wrapped",
        if (loud.len >= 44 + 110) t.fmt("{d}", .{std.mem.readInt(i16, loud[44 + 108 ..][0..2], .little)}) else "",
        "29672",
    );
    {
        var hex: std.ArrayList(u8) = .empty;
        for (loud[0..@min(44, loud.len)], 0..) |b, i| try hex.print(arena, "{s}{x:0>2}", .{ if (i == 0) "" else " ", b });
        p.same("the wave's header", hex.items, "52 49 46 46 92 00 00 00 57 41 56 45 66 6d 74 20 10 00 00 00 01 00 01 00 " ++
            "11 2b 00 00 22 56 00 00 02 00 10 00 64 61 74 61 6e 00 00 00");
    }
    p.same(
        "-v says what was played",
        t.fmt("{d}", .{countLines(r.stderr, &.{"rows=1 samples=55 create=1 configure=1 open=1 waves=1 "})}),
        "1",
    );
    try p.write("split.frames", f.head("").header().line("# utterance=1").open().line(voiced).line(voiced).line("# close")
        .line("# utterance=2").line("# configure SR=8000").open().line(voiced).line("# close").line("# utterance=9")
        .open().repeat(3, voiced).line("# close"));
    r = try t.run(&.{ e, "-o", p.path("a.b.wav"), "--split", p.path("split.frames") }, .{});
    p.same("--split: three waves, named and sized", t.fmt("{s} {s} {s} {s}", .{
        p.status(r), p.size("a.b.wav"), p.size("a.b.2.wav"), p.size("a.b.3.wav"),
    }), "0 264 124 284");
    p.same("--split: each at its own rate", t.fmt("{s} {s} {s}", .{
        p.rate("a.b.wav"), p.rate("a.b.2.wav"), p.rate("a.b.3.wav"),
    }), "11025 8000 8000");
    _ = try t.run(&.{ e, "-o", p.path("plain"), "--split", p.path("split.frames") }, .{});
    {
        var plain: usize = 0;
        var dir = try Io.Dir.cwd().openDir(t.io, t.tmp, .{ .iterate = true });
        defer dir.close(t.io);
        var it = dir.iterate();
        while (try it.next(t.io)) |entry| {
            for ([_][]const u8{ "plain", "plain.2", "plain.3" }) |name| {
                if (std.mem.eql(u8, entry.name, name)) plain += 1;
            }
        }
        p.same("--split: a name without an extension", t.fmt("{d}", .{plain}), "3");
    }
    r = try t.run(&.{ e, "-o", p.path("a.b.wav"), p.path("split.frames") }, .{});
    p.same("one wave cannot change its rate", p.status(r), "2");

    // ---- standard input and output, and line ends ---------------------------------------------------------
    r = try t.run(&.{ e, "--raw32", "-", p.path("pulse.frames") }, .{});
    p.same("the samples on standard output", if (std.mem.eql(u8, r.stdout, p.read("pulse.raw"))) "same" else "", "same");
    r = try t.run(&.{ e, "--emit", "-", "-" }, .{ .stdin = p.read("pulse.frames") });
    p.same("the frame file on standard input", if (std.mem.eql(u8, r.stdout, p.read("pulse.emit"))) "same" else "", "same");
    r = try t.run(&.{ e, "-o", "-", p.path("loud.frames") }, .{});
    p.same("the wave on standard output", if (std.mem.eql(u8, r.stdout, loud)) "same" else "", "same");
    try t.write(p.path("crlf.frames"), sedLines(arena, p.read("pulse.frames"), "", "\r"));
    try p.play("crlf");
    p.same(
        "carriage returns are dropped",
        if (p.cmp("pulse.raw", "crlf.raw").len != 0 and p.cmp("pulse.emit", "crlf.emit").len != 0) "same" else "",
        "same",
    );

    // ---- --gen: seeded, the same everywhere, and every file one that plays -----------------------------------
    // What --gen writes is taken byte for byte, as on a system whose standard output is binary.
    const g7a = (try t.run(&.{ e, "--gen", "7" }, .{})).stdout;
    const g7b = (try t.run(&.{ e, "--gen", "7" }, .{})).stdout;
    const g8 = (try t.run(&.{ e, "--gen", "8" }, .{})).stdout;
    p.same("--gen: the same seed, the same file", if (std.mem.eql(u8, g7a, g7b)) "same" else "", "same");
    p.same("--gen: another seed, another file", if (std.mem.eql(u8, g7a, g8)) "" else "differ", "differ");
    p.same("--gen: the format's name and our stamp", nthLine(g7a, 2), "# clarus=1");
    p.same("--gen: 400 rows unless told", t.fmt("{d}", .{nonEmpty(select(arena, g7a, .rows))}), "401");
    const g37 = (try t.run(&.{ e, "--gen", "7", "-n", "37" }, .{})).stdout;
    p.same("--gen -n: as many rows as asked", t.fmt("{d}", .{nonEmpty(select(arena, g37, .rows))}), "38");
    for ([_][]const u8{ "speech", "edge", "wild", "slow" }) |profile| {
        for ([_][]const u8{ "1", "2", "3", "4", "5", "6" }) |seed| {
            const gen = try t.run(&.{ e, "--gen", t.fmt("{s}:{s}", .{ seed, profile }), "-n", "150" }, .{});
            if (!gen.ok()) t.fail("--gen {s}:{s} failed", .{ seed, profile });
            try t.write(p.path("gen.frames"), gen.stdout);
            r = if (harness.hasLineStarting(gen.stdout, "frame\t"))
                try t.run(&.{ e, "--check", "--raw32", p.path("gen.raw"), p.path("gen.frames") }, .{})
            else
                try t.run(&.{ e, "--raw32", p.path("gen.raw"), p.path("gen.frames") }, .{});
            p.same(
                t.fmt("--gen {s}:{s} plays, and its own columns are true", .{ seed, profile }),
                t.fmt("{s} {s}", .{ p.status(r), harness.firstLine(r.stderr) }),
                "0 ",
            );
        }
    }
    // Regression guard: detects any unintended change in generated frame file format or seeding.
    const g1 = (try t.run(&.{ e, "--gen", "1", "-n", "60" }, .{})).stdout;
    p.same("--gen 1 -n 60 is the file it was", t.fmt("{d} {d}", .{ harness.cksum(g1), g1.len }), "1365194713 17321");

    t.finish("t_player: {d} checks", .{p.n});
}

const Player = struct {
    t: *harness.Test,
    /// clarus-synth.
    e: []const u8,
    /// The frame file being written.
    f: cases.Frames,
    /// The number of checks made.
    n: usize = 0,

    /// A check that what was found is what was wanted.
    fn same(p: *Player, what: []const u8, got: []const u8, want: []const u8) void {
        p.n += 1;
        if (!std.mem.eql(u8, got, want)) p.t.fail("{s}: got `{s}', expected `{s}'", .{ what, got, want });
    }

    /// A file of the test's directory.
    fn path(p: *Player, name: []const u8) []const u8 {
        return p.t.tmpPath(name);
    }

    /// Writes the frame file made so far.
    fn write(p: *Player, name: []const u8, f: *cases.Frames) !void {
        try p.t.write(p.path(name), f.take());
    }

    /// Plays NAME.frames to NAME.raw and NAME.emit; fails the test if it is refused.
    fn play(p: *Player, name: []const u8) !void {
        const t = p.t;
        const r = try t.run(&.{
            p.e,
            "--raw32",
            p.path(t.fmt("{s}.raw", .{name})),
            "--emit",
            p.path(t.fmt("{s}.emit", .{name})),
            p.path(t.fmt("{s}.frames", .{name})),
        }, .{});
        if (!r.ok()) t.fail("{s} was refused: {s}", .{ name, harness.firstLine(r.stderr) });
    }

    /// The bytes of a file of the test's directory; none when it is not there.
    fn read(p: *Player, name: []const u8) []const u8 {
        return p.t.read(p.path(name)) catch "";
    }

    /// The exit status as sh's $? gives it.
    fn status(p: *Player, r: harness.Test.Result) []const u8 {
        return if (r.status) |s| p.t.fmt("{d}", .{s}) else "?";
    }

    /// The 32-bit values of a file from index `first`, on one line, as od -td4 prints them.
    fn samples(p: *Player, name: []const u8, first: usize, n: usize) []const u8 {
        var out: std.ArrayList(u8) = .empty;
        var it = words(p.read(name), first, n);
        var space = false;
        while (it.next()) |v| : (space = true) {
            out.print(p.t.arena, "{s}{d}", .{ if (space) " " else "", v }) catch oom();
        }
        return out.items;
    }

    /// The number of 32-bit values a file holds.
    fn count(p: *Player, name: []const u8) []const u8 {
        return p.t.fmt("{d}", .{p.read(name).len / 4});
    }

    /// "1" if the values of a file from index `first` are all nought, else "0".
    fn zeros(p: *Player, name: []const u8, first: usize, n: usize) []const u8 {
        var it = words(p.read(name), first, n);
        while (it.next()) |v| if (v != 0) return "0";
        return "1";
    }

    /// Field `col` of the rows of a file after its header row, each followed by a space.
    fn column(p: *Player, name: []const u8, col: usize) []const u8 {
        var out: std.ArrayList(u8) = .empty;
        const rows = select(p.t.arena, p.read(name), .rows);
        for (rows[@min(1, rows.len)..]) |row| out.print(p.t.arena, "{s} ", .{nthField(row, col)}) catch oom();
        return out.items;
    }

    /// "same" when two files of the test's directory hold the same bytes, as cmp -s && echo same.
    fn cmp(p: *Player, a: []const u8, b: []const u8) []const u8 {
        return if (p.t.same(p.path(a), p.path(b))) "same" else "";
    }

    /// A file's size in bytes; nothing when it is not there.
    fn size(p: *Player, name: []const u8) []const u8 {
        const bytes = p.t.read(p.path(name)) catch return "";
        return p.t.fmt("{d}", .{bytes.len});
    }

    /// The sample rate in a wave's header.
    fn rate(p: *Player, name: []const u8) []const u8 {
        const bytes = p.read(name);
        if (bytes.len < 28) return "";
        return p.t.fmt("{d}", .{std.mem.readInt(u32, bytes[24..28], .little)});
    }
};

/// The signed 32-bit little-endian values of `bytes` from index `first`, at most `n` of them.
fn words(bytes: []const u8, first: usize, n: usize) Words {
    const start = @min(first * 4, bytes.len);
    const end = @min((first + n) * 4, bytes.len);
    return .{ .bytes = bytes[start..end] };
}

const Words = struct {
    bytes: []const u8,

    fn next(w: *Words) ?i32 {
        if (w.bytes.len < 4) return null;
        defer w.bytes = w.bytes[4..];
        return std.mem.readInt(i32, w.bytes[0..4], .little);
    }
};

const Kind = enum { rows, calls };

/// The lines that begin with '#' (calls), or those that do not (rows), as grep finds them.
fn select(arena: Allocator, text: []const u8, kind: Kind) []const []const u8 {
    var out: std.ArrayList([]const u8) = .empty;
    var it = harness.rawLines(text);
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "#") == (kind == .calls)) out.append(arena, line) catch oom();
    }
    return out.items;
}

/// Whether two lists of lines are the same, as cmp -s && echo same.
fn sameLines(a: []const []const u8, b: []const []const u8) []const u8 {
    if (a.len != b.len) return "";
    for (a, b) |x, y| if (!std.mem.eql(u8, x, y)) return "";
    return "same";
}

/// The lines of a list that are not empty, as grep -c . counts them.
fn nonEmpty(lines: []const []const u8) usize {
    var n: usize = 0;
    for (lines) |line| n += @intFromBool(line.len != 0);
    return n;
}

/// Field `col` (from 1) of a tab-separated line, as cut -fN gives it.
fn nthField(line: []const u8, col: usize) []const u8 {
    if (std.mem.findScalar(u8, line, '\t') == null) return line;
    var it = std.mem.splitScalar(u8, line, '\t');
    var i: usize = 1;
    while (it.next()) |value| : (i += 1) if (i == col) return value;
    return "";
}

/// The fields of a tab-separated line from `col` (from 1) on, as cut -fN- gives them.
fn from(line: []const u8, col: usize) []const u8 {
    if (std.mem.findScalar(u8, line, '\t') == null) return line;
    var start: usize = 0;
    for (1..col) |_| start = (std.mem.findScalarPos(u8, line, start, '\t') orelse return "") + 1;
    return line[start..];
}

/// Line `n` (from 1) of a text, without its line feed, as sed -n Np prints it.
fn nthLine(text: []const u8, n: usize) []const u8 {
    var it = harness.rawLines(text);
    var i: usize = 1;
    while (it.next()) |line| : (i += 1) if (i == n) return line;
    return "";
}

/// The lines of a text in which every one of `parts` is found, each after the one before it, as
/// grep -c 'A.*B.*C' counts them.
fn countLines(text: []const u8, parts: []const []const u8) usize {
    var n: usize = 0;
    var it = harness.rawLines(text);
    lines: while (it.next()) |line| {
        var at: usize = 0;
        for (parts) |part| at = (std.mem.findPos(u8, line, at, part) orelse continue :lines) + part.len;
        n += 1;
    }
    return n;
}

/// Every line of a text with `old` at its start replaced by `new`, as sed 's/^OLD/NEW/' does;
/// an empty `old` puts `new` at the end of every line instead, as sed 's/$/NEW/' does.
fn sedLines(arena: Allocator, text: []const u8, old: []const u8, new: []const u8) []const u8 {
    var out: std.ArrayList(u8) = .empty;
    var it = harness.rawLines(text);
    while (it.next()) |line| {
        if (old.len == 0)
            out.print(arena, "{s}{s}\n", .{ line, new }) catch oom()
        else if (std.mem.startsWith(u8, line, old))
            out.print(arena, "{s}{s}\n", .{ new, line[old.len..] }) catch oom()
        else
            out.print(arena, "{s}\n", .{line}) catch oom();
    }
    return out.items;
}

fn replace(arena: Allocator, text: []const u8, needle: []const u8, with: []const u8) []const u8 {
    return cases.replace(arena, text, needle, with);
}

fn oom() noreturn {
    @panic("out of memory");
}
