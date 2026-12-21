//! English word groups sort each length independently and detect bad edits.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_cue_source");
    const compiler = t.program("host/gen_cues");
    const file = t.fmt("{s}/cues.rules", .{t.tmp});
    try t.write(file, "# comment\r\n[trial]\r\nzoo a\na'z be ab\napple");
    const first = try t.run(&.{ compiler, file }, .{});
    const rows =
        \\    5, 13, 0, 14, 0, 18, 0, 22, 0, 22, 0, 26, 0,
        \\    8,
        \\    8, 128,
        \\    17, 64,
        \\    8, 52,
        \\    211, 222,
        \\    12, 32, 194, 128,
    ;
    if (first.status != 0 or std.mem.find(u8, first.stdout, rows) == null)
        t.report("different key encoding {s} {s}", .{ first.stdout, first.stderr });
    try t.write(file, "[trial]\napple ab be a'z a zoo # reordered\n");
    const reordered = try t.run(&.{ compiler, file }, .{});
    if (reordered.status != 0 or !std.mem.eql(u8, first.stdout, reordered.stdout))
        t.report("reordering changed the word group", .{});
    for ([_][]const u8{
        "", // No groups.
        "orphan",
        "[empty]",
        "[bad-name]\na",
        "[x]\nx\n[x]\ny", // Duplicate group.
        "[x]\na b a",
        "[x]\nA",
        "[x]\na\x00b",
        "[x]\naaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", // 65 letters.
    }) |bad| {
        try t.write(file, bad);
        const result = try t.run(&.{ compiler, file }, .{});
        if (result.status != 1 or std.mem.find(u8, result.stderr, file) == null)
            t.report("expected a diagnostic for {s}", .{bad});
    }
    t.finish("checked spelling keys, order independence and invalid edits", .{});
}
