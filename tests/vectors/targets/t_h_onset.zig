//! US /h/ is carried by aspiration on the following vowel. Check the
//! synthesized frames, including a vowel that follows a silent pause.
const std = @import("std");
const harness = @import("harness");

fn field(row: []const u8, index: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next().?;
}

fn aspirated(frames: []const u8, start: usize) !bool {
    var rows = harness.lines(frames);
    while (rows.next()) |row| {
        if (row.len == 0 or !std.ascii.isDigit(row[0])) continue;
        const frame = try std.fmt.parseInt(usize, field(row, 0), 10);
        if (frame < start) continue;
        // A rounded segment boundary can fall one frame before the onset.
        if (frame > start + 1) return false;
        const av = try std.fmt.parseInt(i32, field(row, 5), 10);
        const ah = try std.fmt.parseInt(i32, field(row, 10), 10);
        if (av == 0 and ah >= 48) return true;
    }
    return error.NoFrames;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_h_onset");
    const stage = t.program("tools/clarus-stage");
    const seg = t.tmpPath("segments");
    const path = t.tmpPath("frames");
    const l3 = t.fmt("L3={s}", .{seg});
    const l6 = t.fmt("L6={s}", .{path});
    for ([_][]const u8{ "50", "110", "200" }) |speed| {
        for ([_][]const u8{ "hat", "heat", "at", "eat", "Help, help." }) |word| {
            const r = try t.run(&.{ stage, "-L", "enus", "-s", speed, "--emit", l3, "--emit", l6, "--", word }, .{});
            if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
            var start: usize = 0;
            if (word[0] == 'H') {
                var rows = harness.lines(try t.read(seg));
                while (rows.next()) |row| {
                    if (row.len > 0 and std.mem.eql(u8, field(row, 9), "h"))
                        start = try std.fmt.parseInt(usize, field(row, 7), 10);
                }
                if (start == 0) t.fatal("no post-pause /h/ for {s}", .{word});
            }
            if (try aspirated(try t.read(path), start) != (std.ascii.toLower(word[0]) == 'h'))
                t.fail("{s} at speed {s}: unexpected aspiration at frame {d}", .{ word, speed, start });
        }
    }
    t.finish("US /h/ has an audible lead distinct from a vowel onset", .{});
}
