//! t_speech BUILD_DIR -- clarus speaks: where the text comes from, where the wave goes, and what
//! each setting does to it. The settings are checked by what they change in the output.

const std = @import("std");
const harness = @import("harness");
const lib = @import("lib.zig");

const sentence = "Hello there world.";

pub fn main(init: std.process.Init) !void {
    var c = try lib.Cli.init(init, "t_speech");
    const t = &c.t;
    const clarus = c.clarus;
    try c.needEngine();

    // the header, and the same wave from every way of giving the text and taking the wave
    const a = c.path("a.wav");
    _ = try c.runOk(&.{ clarus, "-o", a, sentence }, .{}, "clarus -o failed", .{});
    c.wavOk(a);
    if (c.wavRate(a) != 11025) c.fail("default rate is not 11025", .{});
    if (c.wavSamples(a) <= 0) c.fail("no samples for a sentence", .{});
    const b = try c.runOk(&.{ clarus, "Hello", "there", "world." }, .{}, "words, wave to a pipe", .{});
    if (!c.holds(a, b.stdout)) c.fail("words joined by single spaces differ from the one argument", .{});
    const piped = try c.run(&.{ clarus, "-o", "-", sentence }, .{});
    if (!c.holds(a, piped.stdout)) c.fail("-o - differs from -o FILE", .{});
    const in = c.path("in.txt");
    try t.write(in, sentence);
    _ = try c.runOk(&.{ clarus, "-f", in, "-o", c.path("c.wav") }, .{}, "-f", .{});
    if (!c.same(a, c.path("c.wav"))) c.fail("-f differs", .{});
    _ = try c.runOk(&.{ clarus, "-f", "-", "-o", c.path("d.wav") }, .{ .stdin = sentence }, "-f -", .{});
    if (!c.same(a, c.path("d.wav"))) c.fail("-f - differs", .{});
    _ = try c.runOk(&.{ clarus, "-o", c.path("e.wav") }, .{ .stdin = sentence }, "text on standard input", .{});
    if (!c.same(a, c.path("e.wav"))) c.fail("standard input differs", .{});
    _ = try c.runOk(&.{ clarus, "-o", c.path("f.wav"), "--", sentence }, .{}, "--", .{});
    if (!c.same(a, c.path("f.wav"))) c.fail("-- differs", .{});
    _ = try c.runOk(&.{ clarus, "Hello", "-o", c.path("g.wav"), "there", "world." }, .{}, "option among the words", .{});
    if (!c.same(a, c.path("g.wav"))) c.fail("an option among the words changed the text", .{});
    try c.expectStatus(1, &.{ clarus, "-f", c.path("none.txt"), "-o", c.path("h.wav") });
    try t.write(c.path("empty"), "");
    _ = try c.runOk(&.{ clarus, "-f", c.path("empty"), "-o", c.path("i.wav") }, .{}, "empty text is not an error", .{});
    c.wavOk(c.path("i.wav"));
    // a text with nothing to say is not an error
    _ = try c.runOk(&.{ clarus, "-o", c.path("k.wav"), "--", "." }, .{}, "a text with nothing to say is an error", .{});
    // text that is not UTF-8 is read as Windows-1252
    try t.write(c.path("latin.txt"), "caf\xe9");
    try t.write(c.path("utf8.txt"), "caf\xc3\xa9");
    _ = try c.runOk(&.{ clarus, "-f", c.path("latin.txt"), "-o", c.path("l1.wav") }, .{}, "Windows-1252 text", .{});
    _ = try c.runOk(&.{ clarus, "-f", c.path("utf8.txt"), "-o", c.path("l2.wav") }, .{}, "UTF-8 text", .{});
    if (!c.same(c.path("l1.wav"), c.path("l2.wav"))) c.fail("Windows-1252 text does not read as its UTF-8", .{});

    // every setting changes the wave: the same text under the setting and without it.
    for ([_][]const []const u8{
        &.{ "-v", "2" },
        &.{ "-v", "8" },
        &.{ "-v", "adult-female-1" },
        &.{ "-s", "10" },
        &.{ "-s", "200" },
        &.{ "-p", "5" },
        &.{ "-P", "5" },
        &.{ "-V", "10" },
    }) |options| try differs(&c, options);
    // speed moves the length, and the right way
    _ = try c.run(&.{ clarus, "-s", "10", "-o", c.path("slow.wav"), sentence }, .{});
    _ = try c.run(&.{ clarus, "-s", "200", "-o", c.path("fast.wav"), sentence }, .{});
    if (c.wavSamples(c.path("slow.wav")) <= c.wavSamples(c.path("fast.wav")))
        c.fail("slow speech is not longer than fast", .{});

    // the rate, in hertz, in the header
    _ = try c.run(&.{ clarus, "-R", "22050", "-o", c.path("r22.wav"), sentence }, .{});
    c.wavOk(c.path("r22.wav"));
    if (c.wavRate(c.path("r22.wav")) != 22050) c.fail("-R 22050 is not 22050 Hz in the header", .{});
    _ = try c.run(&.{ clarus, "-R", "8000", "-o", c.path("r8.wav"), sentence }, .{});
    if (c.wavRate(c.path("r8.wav")) != 8000) c.fail("-R 8000 is not 8000 Hz in the header", .{});
    if (c.wavSamples(c.path("r22.wav")) <= c.wavSamples(a)) c.fail("22050 Hz has no more samples than 11025", .{});
    // -W adds the high band above 11025 Hz (tests/vectors/engine/t_session.zig holds its samples to
    // the driver's); at 11025 Hz there is no band to add
    _ = try c.run(&.{ clarus, "-R", "44100", "-o", c.path("r44.wav"), sentence }, .{});
    c.wavOk(c.path("r44.wav"));
    _ = try c.run(&.{ clarus, "-R", "44100", "-W", "-o", c.path("r44w.wav"), sentence }, .{});
    c.wavOk(c.path("r44w.wav"));
    if (c.wavRate(c.path("r44w.wav")) != 44100) c.fail("-R 44100 -W is not 44100 Hz in the header", .{});
    if (c.same(c.path("r44.wav"), c.path("r44w.wav"))) c.fail("-W changed nothing at 44100 Hz", .{});
    _ = try c.run(&.{ clarus, "-W", "-o", c.path("w11.wav"), sentence }, .{});
    if (!c.same(a, c.path("w11.wav"))) c.fail("-W changed the samples at 11025 Hz", .{});

    // -S: an SSML document
    _ = try c.runOk(&.{ clarus, "-S", "-o", c.path("ssml.wav"), "<speak>Hello there world.</speak>" }, .{}, "-S", .{});
    if (!c.same(a, c.path("ssml.wav"))) c.fail("an SSML document of the plain text differs from it", .{});

    // -e: the events, the last the end, whose offset is the wave's length
    const marked = "one `ui\"mark\" two";
    _ = try c.runOk(&.{ clarus, "-e", c.path("ev.txt"), "-A", "-o", c.path("ev.wav"), marked }, .{}, "-e", .{});
    const events = t.read(c.path("ev.txt")) catch "";
    var named = false;
    var phoneme = false;
    var last: []const u8 = "";
    var it = harness.allLines(events);
    while (it.next()) |line| {
        if (std.mem.endsWith(u8, line, "\tmark\tmark")) named = true;
        if (std.mem.find(u8, line, "\tphoneme\t") != null) phoneme = true;
        last = line;
    }
    if (!named) c.fail("-e: no named mark", .{});
    if (!phoneme) c.fail("-e: no phoneme", .{});
    if (!std.mem.eql(u8, lib.field(last, 2), "end") or !std.mem.eql(u8, lib.field(last, 3), "11025") or
        lib.fieldCount(last) < 3)
        c.fail("-e: the last line is not the end", .{});
    if (!std.mem.eql(u8, lib.field(last, 1), t.fmt("{d}", .{c.wavSamples(c.path("ev.wav"))})))
        c.fail("-e: the end is not at the wave's length", .{});

    // -A: annotations are obeyed (and so not spoken) or spoken as they stand
    _ = try c.run(&.{ clarus, "-o", c.path("plain.wav"), marked }, .{});
    _ = try c.run(&.{ clarus, "-A", "-o", c.path("annot.wav"), marked }, .{});
    if (c.wavSamples(c.path("plain.wav")) <= c.wavSamples(c.path("annot.wav")))
        c.fail("-A: the annotation was not taken out of the speech", .{});

    // -L: the first language of the library is the default; a regional tag finds its language
    const list = try c.run(&.{ clarus, "-L", "list" }, .{});
    var languages = harness.allLines(list.stdout);
    const first = lib.field(languages.next() orelse "", 1);
    _ = try c.run(&.{ clarus, "-L", first, "-o", c.path("l1.wav"), sentence }, .{});
    if (!c.same(a, c.path("l1.wav"))) c.fail("-L {s} differs from the default", .{first});
    _ = try c.run(&.{ clarus, "-L", "en_US.UTF-8", "-o", c.path("l2.wav"), sentence }, .{});
    if (!c.same(a, c.path("l2.wav"))) c.fail("-L en_US.UTF-8 differs", .{});
    _ = try c.run(&.{ clarus, "-L", "en-CA", "-o", c.path("l3.wav"), sentence }, .{});
    if (!c.same(a, c.path("l3.wav"))) c.fail("-L en-CA is not US English", .{});

    // -l: eight voices, each with an id, a name and the eight numbers
    const voices = try c.runOk(&.{ clarus, "-l" }, .{}, "-l", .{});
    if (std.mem.count(u8, voices.stdout, "\n") != 9) c.fail("-l does not print a header and eight voices", .{});
    var rows = harness.allLines(voices.stdout);
    _ = rows.next();
    var number: usize = 1;
    while (rows.next()) |line| : (number += 1) {
        const id = std.fmt.parseInt(usize, lib.field(line, 1), 10) catch 0;
        const name = lib.field(line, 2);
        if (lib.fieldCount(line) != 11 or id != number or !lib.allOf(name, "abcdefghijklmnopqrstuvwxyz" ++ lib.digits ++ "-", true) or
            lib.field(line, 3).len == 0)
            c.fail("-l: a line is not voice, id, name, eight numbers", .{});
    }
    t.say("ok", .{});
}

/// The wave under `options` is not the default one.
fn differs(c: *lib.Cli, options: []const []const u8) !void {
    const t = &c.t;
    const name = try std.mem.join(t.arena, " ", options);
    const x = c.path("x.wav");
    const argv = try std.mem.concat(t.arena, []const u8, &.{ &.{c.clarus}, options, &.{ "-o", x, sentence } });
    _ = try c.runOk(argv, .{}, "{s}: exit status", .{name});
    c.wavOk(x);
    if (c.same(c.path("a.wav"), x)) c.fail("{s} changed nothing", .{name});
}
