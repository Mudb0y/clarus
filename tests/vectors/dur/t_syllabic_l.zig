//! t_syllabic_l BUILD_DIR -- the second syllable of "samples" must reach the frame generator.
//! At speed 250 its L used to fall between frames in isolation (21 to 25 ms on a 5 ms clock).
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_syllabic_l");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("segments");
    const emit = t.fmt("L3={s}", .{path});
    const cases = [_]struct { text: []const u8, ending: []const u8 }{
        .{ .text = "Samples", .ending = "xlz" },
        .{ .text = "Here are some samples", .ending = "xlz" },
        .{ .text = "`[.1sAm.0pLz]", .ending = "Lz" },
        .{ .text = "Here are some `[.1sAm.0pLz]", .ending = "Lz" },
    };
    for ([_][]const u8{ "100", "225", "250" }) |speed| {
        for (cases) |case| {
            const text = case.text;
            const ending = case.ending;
            const r = try t.run(&.{ stage, "-L", "enus", "-A", "-p", "65", "-s", speed, "--emit", emit, "--", text }, .{});
            if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
            var rows = harness.lines(try t.read(path));
            _ = rows.next(); // header
            var matched: usize = 0;
            while (rows.next()) |row| {
                // L3 columns 4 and 9 are the sound and its frame count.
                var fields = std.mem.splitScalar(u8, row, '\t');
                for (0..3) |_| _ = fields.next();
                const sound = fields.next() orelse continue;
                for (0..4) |_| _ = fields.next();
                const frames = fields.next() orelse continue;
                const has_frames = try std.fmt.parseInt(u32, frames, 10) > 0;
                if (has_frames and sound.len == 1 and sound[0] == ending[matched]) {
                    matched += 1;
                    if (matched == ending.len) break;
                } else matched = 0;
            }
            if (matched != ending.len) t.fail("'{s}' at speed {s}: expected frames for each sound in {s}", .{ text, speed, ending });
        }
    }
    t.finish("t_syllabic_l: xlz and Lz have frames at speeds 100, 225 and 250", .{});
}
