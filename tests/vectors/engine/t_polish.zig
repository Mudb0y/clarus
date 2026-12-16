//! Check the voiced j in pojedziemy and the contrasting contours of a
//! statement and an exclamation. Locate sounds from the actual plan so
//! timing changes and faster reading rates do not invalidate the test.
const std = @import("std");
const harness = @import("harness");

const Frame = struct { pitch: i32, level: i32 };
const Reading = struct {
    opening: i32 = 0,
    peak: i32 = 0,
    end: i32 = 0,
    glide: usize = 0,
};

fn number(s: []const u8) !usize {
    return std.fmt.parseInt(usize, s, 10);
}

fn check(t: *harness.Test, speed: []const u8) !void {
    const plan = t.tmpPath("plan");
    const frames = t.tmpPath("frames");
    const original = t.tmpPath("original.wav");
    const replay = t.tmpPath("replay.wav");
    const r = try t.run(&.{
        t.program("tools/clarus-stage"), "-L",                     "plpl",   "-s",                       speed, "-w", original,
        "--emit",                        t.fmt("L3={s}", .{plan}), "--emit", t.fmt("L6={s}", .{frames}), "--",
        "Dziś pojedziemy nad morze. Dziś pojedziemy nad morze!",
    }, .{});
    if (r.status == harness.skip_status or std.mem.find(u8, r.stderr, "language plpl is not in this build") != null)
        t.skip("Polish is absent from this build", .{});
    if (!r.ok()) return t.fail("Polish synthesis failed at speed {s} ({s})", .{ speed, r.firstErr() });

    const player = try t.run(&.{ t.program("tools/clarus-synth"), "--check", "-o", replay, frames }, .{});
    if (!player.ok()) return t.fail("Polish frame check failed at speed {s} ({s})", .{ speed, player.firstErr() });
    _ = t.check(t.same(original, replay), "frame replay differs at speed {s}", .{speed});

    var data: std.ArrayList(Frame) = .empty;
    var lines = harness.lines(try t.read(frames));
    while (lines.next()) |line| {
        if (line.len == 0 or !std.ascii.isDigit(line[0])) continue;
        var fields = std.mem.splitScalar(u8, line, '\t');
        for (0..4) |_| _ = fields.next().?;
        try data.append(t.arena, .{
            .pitch = try std.fmt.parseInt(i32, fields.next().?, 10),
            .level = try std.fmt.parseInt(i32, fields.next().?, 10),
        });
    }
    var reading = [_]Reading{ .{}, .{} };
    lines = harness.lines(try t.read(plan));
    while (lines.next()) |line| {
        if (line.len == 0 or !std.ascii.isDigit(line[0])) continue;
        var fields = std.mem.splitScalar(u8, line, '\t');
        var col: [16][]const u8 = undefined;
        for (&col) |*f| f.* = fields.next().?;
        const sound = col[3][0];
        if (sound == '_') continue;
        const word = try number(col[15]);
        const start = try number(col[7]);
        const count = try number(col[8]);
        const part = &reading[try number(col[1])];
        for (data.items[start..][0..count]) |f| {
            if (word == 1 and sound == 'y') {
                part.glide += 1;
                if (f.level < 39) t.fail("voicing dropped to {d} dB in pojedziemy at speed {s}", .{ f.level, speed });
            }
            if (word == 0 and sound == 'i') part.opening = @max(part.opening, f.pitch);
            if (word == 3 and sound == 'c') part.peak = @max(part.peak, f.pitch);
            if (word == 3 and sound == 'E') part.end = f.pitch;
        }
    }
    for (reading) |part| {
        _ = t.check(part.glide > 0, "missing j at speed {s}", .{speed});
        _ = t.check(part.end > 0 and part.peak > part.end + 150, "missing fall on morze at speed {s}", .{speed});
    }
    _ = t.check(reading[1].opening > reading[0].opening + 50, "missing early exclamation lift at speed {s}", .{speed});
    _ = t.check(reading[1].peak > reading[0].peak + 200, "missing stressed exclamation peak at speed {s}", .{speed});
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_polish");
    try check(&t, "62");
    try check(&t, "80");
    t.finish("t_polish: continuous voicing and Polish punctuation at two speeds", .{});
}
