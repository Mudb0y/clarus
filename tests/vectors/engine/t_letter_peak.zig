//! A letter typed on its own rises to a peak and falls from it, in US and in
//! British English. The British s and x once fell from their first target.
const std = @import("std");
const harness = @import("harness");

fn field(row: []const u8, index: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next().?;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_letter_peak");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("points");
    const l5 = t.fmt("L5={s}", .{path});
    for ([_][]const u8{ "enus", "engb" }) |lang| {
        for ("abcdefghijklmnopqrstuvwxyz") |letter| {
            const r = try t.run(&.{ stage, "-L", lang, "--emit", l5, "--", &.{letter} }, .{});
            if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
            var first: i32 = 0;
            var peak: i32 = 0;
            var last: i32 = 0;
            var rows = harness.lines(try t.read(path));
            while (rows.next()) |row| {
                if (row.len == 0 or !std.ascii.isDigit(row[0]) or !std.mem.eql(u8, field(row, 4), "F0")) continue;
                last = try std.fmt.parseInt(i32, field(row, 5), 10);
                if (first == 0) first = last;
                peak = @max(peak, last);
            }
            if (first == 0 or peak <= first or last >= first)
                t.fail("{s} {c}: pitch starts at {d}, peaks at {d} and ends at {d}", .{ lang, letter, first, peak, last });
        }
    }
    t.finish("every letter rises to a peak and falls", .{});
}
