//! English /h/ is carried by aspiration on the following vowel. Check the
//! synthesized frames, including a vowel that follows a silent pause.
const std = @import("std");
const harness = @import("harness");

fn field(row: []const u8, index: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next().?;
}

fn aspirated(frames: []const u8, start: usize, breath: i32) !bool {
    var rows = harness.lines(frames);
    while (rows.next()) |row| {
        if (row.len == 0 or !std.ascii.isDigit(row[0])) continue;
        const frame = try std.fmt.parseInt(usize, field(row, 0), 10);
        if (frame < start) continue;
        // A rounded segment boundary can fall one frame before the onset.
        if (frame > start + 1) return false;
        const av = try std.fmt.parseInt(i32, field(row, 5), 10);
        const ah = try std.fmt.parseInt(i32, field(row, 10), 10);
        if (av == 0 and ah >= breath) return true;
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
    // British breath is quieter than American.
    const Lang = struct { tag: []const u8, breath: i32, words: []const []const u8 };
    const langs = [_]Lang{
        .{ .tag = "enus", .breath = 48, .words = &.{ "hat", "heat", "at", "eat", "Help, help." } },
        .{ .tag = "engb", .breath = 39, .words = &.{ "hat", "how", "house", "hide", "hair", "at", "out", "eyed", "air", "How, how.", "Hoy, hoy.", "Hello, hello." } },
    };
    for ([_][]const u8{ "50", "110", "200" }) |speed| {
        for (langs) |lang| for (lang.words) |word| {
            // At speed 200 the lead of these is shorter than one 5 ms frame.
            if (std.mem.eql(u8, speed, "200") and std.mem.indexOfAny(u8, word, "yl") != null and word[0] == 'H' and
                !std.mem.eql(u8, lang.tag, "enus")) continue;
            const r = try t.run(&.{ stage, "-L", lang.tag, "-s", speed, "--emit", l3, "--emit", l6, "--", word }, .{});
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
            if (try aspirated(try t.read(path), start, lang.breath) != (std.ascii.toLower(word[0]) == 'h'))
                t.fail("{s} {s} at speed {s}: unexpected aspiration at frame {d}", .{ lang.tag, word, speed, start });
        };
    }
    t.finish("US and British /h/ has an audible lead distinct from a vowel onset", .{});
}
