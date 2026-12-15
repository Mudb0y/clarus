//! t_corpus BUILD_DIR -- validate that every session file of tests/corpus is well-formed.
//!
//! Session files are consumed by clarus-stage and clarus-events and must list setup items in
//! fixed startup order before spoken commands (`text`, `index`, `set`, `vset`, etc.).

const std = @import("std");
const harness = @import("harness");

/// The setup items, in the order a session must give them.
const setup_items = [_][]const u8{
    "lang",   "default", "annotations", "real-world", "voice",
    "vparam", "buffer",  "rate",        "wideband",   "ssml",
};

/// The spoken commands, which all come after the setup and in any order among themselves.
const spoken_items = [_][]const u8{
    "text", "index", "set", "vset", "copy-voice", "dict-entry", "dict", "then", "stop", "reset",
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_corpus");
    var n: usize = 0;
    for (try t.filesIn("tests/corpus", ".cls")) |path| {
        n += 1;
        const why = try problem(&t, try t.read(path));
        if (why.len != 0) t.fail("{s}: {s}", .{ path, why });
    }
    if (n == 0) t.fatal("no session file under tests/corpus", .{});
    t.finish("t_corpus: {d} session files, each in the one written form", .{n});
}

/// The rank of an item: its place among the setup items, or one past them for a spoken command.
fn rank(word: []const u8) ?usize {
    for (setup_items, 1..) |item, i| {
        if (std.mem.eql(u8, word, item)) return i;
    }
    for (spoken_items) |item| {
        if (std.mem.eql(u8, word, item)) return setup_items.len + 1;
    }
    return null;
}

/// What is wrong with a session, as one line, or "" when nothing is. Lines are taken as awk
/// takes them: split at '\n', the last one counted even with no line end, and a field is a run
/// of anything but blanks and tabs.
fn problem(t: *harness.Test, text: []const u8) ![]const u8 {
    var stage: usize = 0;
    var texts: usize = 0;
    var last: []const u8 = "";
    const body = if (std.mem.endsWith(u8, text, "\n")) text[0 .. text.len - 1] else text;
    if (text.len == 0) return "no text"; // no line at all, where "\n" is one empty line
    var it = std.mem.splitScalar(u8, body, '\n');
    var number: usize = 0;
    while (it.next()) |line| {
        number += 1;
        if (std.mem.startsWith(u8, line, "#")) continue;
        if (line.len == 0) return t.fmt("line {d}: an empty line", .{number});
        var fields = std.mem.tokenizeAny(u8, line, " \t");
        const word = fields.next() orelse "";
        const r = rank(word) orelse return t.fmt("line {d}: not an item of a session: {s}", .{ number, word });
        if (r < stage) return t.fmt("line {d}: out of the fixed order: {s}", .{ number, word });
        stage = r;
        if (std.mem.eql(u8, word, "text")) texts += 1;
        last = word;
    }
    if (texts == 0) return "no text";
    for ([_][]const u8{ "then", "stop", "reset" }) |end| {
        if (std.mem.eql(u8, last, end)) return "";
    }
    return "the last utterance is not ended";
}
