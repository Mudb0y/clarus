//! t_options BUILD_DIR -- validate CLI option parsing, help text, and exit status 2 on invalid
//! arguments.

const std = @import("std");
const harness = @import("harness");
const lib = @import("lib.zig");

pub fn main(init: std.process.Init) !void {
    var c = try lib.Cli.init(init, "t_options");
    const t = &c.t;
    const clarus = c.clarus;

    const h = try c.run(&.{ clarus, "-h" }, .{});
    if (!h.ok()) c.fail("-h did not exit 0", .{});
    const help = try std.mem.concat(t.arena, u8, &.{ h.stdout, h.stderr });
    for ([_][]const u8{ "-o", "-f", "-L", "-v", "-s", "-p", "-P", "-V", "-R", "-W", "-C", "-A", "-S", "-e", "-t", "-l", "-h" }) |o| {
        if (!harness.hasLineStarting(help, t.fmt("  {s} ", .{o}))) c.fail("-h does not describe {s}", .{o});
    }
    const version = try c.run(&.{ clarus, "--version" }, .{});
    if (!isVersionLine(version.stdout)) c.fail("--version", .{});

    for ([_][]const []const u8{
        &.{ "-Q", "hello" },
        &.{"-s"},
        &.{ "-s", "fast", "hello" },
        &.{ "-s", "-5", "hello" },
        &.{ "-s", "251", "hello" },
        &.{ "-p", "101", "hello" },
        &.{ "-v", "0", "hello" },
        &.{ "-v", "9", "hello" },
        &.{ "-v", "nobody", "hello" },
        &.{ "-R", "1.5", "hello" },
        &.{ "-R", "2", "hello" },
        &.{ "-R", "9000", "hello" },
        &.{ "-R", "48001", "hello" },
        &.{ "-C", "3", "hello" },
        &.{ "-C", "x", "hello" },
        &.{ "-L", "nowhere", "hello" },
        &.{ "-A", "-S", "hello" },
        &.{"-o"},
        &.{ "-ox", "hello" },
    }) |args| {
        try c.expectStatus(2, try std.mem.concat(t.arena, []const u8, &.{ &.{clarus}, args }));
    }

    // -L list: tab separated, tag, name, own name, voices, in the library's order, the first first
    const l = try c.runOk(&.{ clarus, "-L", "list" }, .{}, "-L list did not exit 0", .{});
    if (l.stdout.len == 0) c.fail("-L list printed nothing", .{});
    var list = harness.allLines(l.stdout);
    while (list.next()) |line| {
        if (lib.fieldCount(line) != 4 or !isTag(lib.field(line, 1)) or !isCount(lib.field(line, 4)))
            c.fail("-L list: a line is not tag, name, own name, voices", .{});
    }
    var first = harness.allLines(l.stdout);
    if (!std.mem.startsWith(u8, first.next().?, "en-US\tEnglish (United States)\t"))
        c.fail("-L list does not begin with US English", .{});

    // an option stands anywhere among the words, and -- ends them
    try c.expectStatus(2, &.{ clarus, "hello", "-Q", "world" });

    // -t prints the transcription; -C moves it
    const button = try c.run(&.{ clarus, "-L", "en-US", "-t", "-C", "1", "Look at him button." }, .{});
    if (std.mem.find(u8, button.stdout, "[.1bH.0tXn]") == null) c.fail("-C 1 did not suppress ?N", .{});
    const him = try c.run(&.{ clarus, "-L", "en-US", "-t", "-C", "1", "Look at him button." }, .{});
    if (std.mem.find(u8, him.stdout, "[.0hXm]") == null) c.fail("-C 1 did not preserve /h/", .{});
    const water = try c.run(&.{ clarus, "-L", "en-US", "-t", "-C", "2", "quality water" }, .{});
    if (std.mem.find(u8, water.stdout, "[.1wc.0tR]") == null) c.fail("-C 2 did not suppress internal flap", .{});
    t.say("ok", .{});
}

/// Whether a line of `text` is "clarus N.N.N" (grep '^clarus [0-9]*\.[0-9]*\.[0-9]*$').
fn isVersionLine(text: []const u8) bool {
    var it = harness.allLines(text);
    while (it.next()) |line| {
        if (!std.mem.startsWith(u8, line, "clarus ")) continue;
        var parts = std.mem.splitScalar(u8, line["clarus ".len..], '.');
        var n: usize = 0;
        const ok = while (parts.next()) |part| : (n += 1) {
            if (!lib.allOf(part, lib.digits, false)) break false;
        } else true;
        if (ok and n == 3) return true;
    }
    return false;
}

/// Whether `text` is a language tag: two lowercase letters, '-', two uppercase.
fn isTag(text: []const u8) bool {
    return text.len == 5 and std.ascii.isLower(text[0]) and std.ascii.isLower(text[1]) and
        text[2] == '-' and std.ascii.isUpper(text[3]) and std.ascii.isUpper(text[4]);
}

/// Whether `text` is a count of one or more: ^[1-9][0-9]*$.
fn isCount(text: []const u8) bool {
    return text.len != 0 and text[0] != '0' and lib.allOf(text, lib.digits, true);
}
