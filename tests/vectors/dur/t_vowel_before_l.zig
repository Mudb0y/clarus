//! A stressed British vowel keeps its length before an l in the same syllable.
//! In "list Alt on its own" and "fault on" the l once left the vowel 3 ms
//! besides its transition; it now has at least what it has in salted.
const std = @import("std");
const harness = @import("harness");

fn field(row: []const u8, index: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next().?;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_vowel_before_l");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("segments");
    const l3 = t.fmt("L3={s}", .{path});
    const Speed = struct { speed: []const u8, least: i32 };
    for ([_]Speed{ .{ .speed = "50", .least = 50 }, .{ .speed = "100", .least = 20 } }) |at| {
        for ([_][]const u8{
            "salted",        "out of list Alt on its own", "fault on its own", "the fault is mine",
            "false on it",   "belt on its own",            "built on it",      "milk on it",
            "default is on",
        }) |text| {
            const r = try t.run(&.{ stage, "-L", "engb", "-s", at.speed, "--emit", l3, "--", text }, .{});
            if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
            var length: ?i32 = null; // of the stressed sound before the row
            var found = false;
            var rows = harness.lines(try t.read(path));
            _ = rows.next(); // header
            while (rows.next()) |row| {
                if (row.len == 0) continue;
                if (std.mem.eql(u8, field(row, 3), "l")) if (length) |ms| {
                    found = true;
                    if (ms < at.least)
                        t.fail("\"{s}\" at speed {s}: {d} ms of vowel before the l, not {d}", .{ text, at.speed, ms, at.least });
                };
                length = if (std.mem.eql(u8, field(row, 11), "1") and std.mem.indexOfAny(u8, field(row, 3), "@EIac") != null)
                    try std.fmt.parseInt(i32, field(row, 5), 10)
                else
                    null;
            }
            if (!found) t.fail("\"{s}\": no stressed vowel before an l", .{text});
        }
    }
    t.finish("stressed British vowels keep their length before l", .{});
}
