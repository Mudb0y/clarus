//! A vowel after a consonant that holds the voicing off is voiced from the end
//! of that silence. In US "with only" and British "that air" the vowel asked
//! for its voicing too early, the track refused it, and the vowel was silent.
const std = @import("std");
const harness = @import("harness");

fn field(row: []const u8, index: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next().?;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_voicing_start");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("points");
    const l5 = t.fmt("L5={s}", .{path});
    for ([_][]const u8{ "enus", "engb" }) |lang| {
        for ([_][]const u8{ "50", "100" }) |speed| {
            for ([_][]const u8{
                "with only one left", "Go with old ones",  "with early birds", "with each one",
                "smooth only once",   "that air is clean", "at any time",      "not even it",
            }) |text| {
                const r = try t.run(&.{ stage, "-L", lang, "-s", speed, "--emit", l5, "--", text }, .{});
                if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
                var rows = harness.lines(try t.read(path));
                while (rows.next()) |row| {
                    if (row.len == 0 or !std.ascii.isDigit(row[0]) or !std.mem.eql(u8, field(row, 4), "AV")) continue;
                    const level = try std.fmt.parseInt(i32, field(row, 5), 10);
                    if (level > 0 and std.mem.eql(u8, field(row, 8), "refused"))
                        t.fail("{s} \"{s}\" at speed {s}: voicing at {s} ms refused", .{ lang, text, speed, field(row, 3) });
                }
            }
        }
    }
    t.finish("every vowel gets its voicing", .{});
}
