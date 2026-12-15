//! t_syllabic_l BUILD_DIR -- the second syllable of "samples" must reach the frame generator.
//! At speed 250 its L used to fall between frames in isolation (21 to 25 ms on a 5 ms clock).
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_syllabic_l");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("segments");
    const emit = t.fmt("L3={s}", .{path});
    for ([_][]const u8{ "100", "225", "250" }) |speed| {
        for ([_][]const u8{ "Samples", "Here are some samples" }) |text| {
            const r = try t.run(&.{ stage, "-L", "enus", "-p", "65", "-s", speed, "--emit", emit, "--", text }, .{});
            if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
            var rows = harness.lines(try t.read(path));
            _ = rows.next(); // header
            var previous_l = false;
            var found_lz = false;
            while (rows.next()) |row| {
                // L3 columns 4 and 9 are the sound and its frame count.
                var fields = std.mem.splitScalar(u8, row, '\t');
                for (0..3) |_| _ = fields.next();
                const sound = fields.next() orelse continue;
                for (0..4) |_| _ = fields.next();
                const frames = fields.next() orelse continue;
                const has_frames = try std.fmt.parseInt(u32, frames, 10) > 0;
                if (previous_l and has_frames and std.mem.eql(u8, sound, "z")) found_lz = true;
                previous_l = has_frames and std.mem.eql(u8, sound, "L");
            }
            if (!found_lz) t.fail("'{s}' at speed {s}: expected frames for both L and z", .{ text, speed });
        }
    }
    t.finish("t_syllabic_l: both L and z have frames at speeds 100, 225 and 250", .{});
}
