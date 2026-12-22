//! British English says an sh or zh after a t or d only before the r or y of
//! the same word (train, duty) and in ch and j. "Untitled Notepad" once ended
//! its first word like edge.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_stray_sibilant");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("segments");
    const l3 = t.fmt("L3={s}", .{path});
    const Case = struct { text: []const u8, sounds: []const u8 };
    for ([_]Case{
        .{ .text = "Untitled - Notepad", .sounds = "HntaytLd_notpAd_" },
        .{ .text = "Untitled - Paint", .sounds = "HntaytLd_pent_" },
        .{ .text = "handled first", .sounds = "AndLdfRst_" },
        .{ .text = "adulthood", .sounds = "xdHltUd_" },
        .{ .text = "train", .sounds = "tSren_" },
        .{ .text = "duty", .sounds = "dZyuti_" },
        .{ .text = "badge", .sounds = "bAdZ_" },
    }) |case| {
        const r = try t.run(&.{ stage, "-L", "engb", "--emit", l3, "--", case.text }, .{});
        if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
        var spoken: [64]u8 = undefined;
        var n: usize = 0;
        var rows = harness.lines(try t.read(path));
        _ = rows.next(); // header
        while (rows.next()) |row| {
            var fields = std.mem.splitScalar(u8, row, '\t');
            for (0..3) |_| _ = fields.next();
            const sound = fields.next() orelse continue;
            if (n + sound.len > spoken.len) break;
            @memcpy(spoken[n..][0..sound.len], sound);
            n += sound.len;
        }
        if (!std.mem.eql(u8, spoken[0..n], case.sounds))
            t.fail("\"{s}\" is {s}, expected {s}", .{ case.text, spoken[0..n], case.sounds });
    }
    t.finish("no stray sh or zh after t and d", .{});
}
