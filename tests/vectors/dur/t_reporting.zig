//! Check the comma, voiced vowel link and final rise in a US reporting clause.
const std = @import("std");
const harness = @import("harness");
const eq = std.mem.eql;

fn field(row: []const u8, index: usize) ![]const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next() orelse error.MissingColumn;
}

fn number(row: []const u8, index: usize) !u32 {
    return std.fmt.parseInt(u32, try field(row, index), 10);
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_reporting");
    const stage = t.program("tools/clarus-stage");
    const segments = t.tmpPath("segments");
    const targets = t.tmpPath("targets");
    const l3 = t.fmt("L3={s}", .{segments});
    const l5 = t.fmt("L5={s}", .{targets});
    const cases = [_]struct { text: []const u8, comma: u32, explicit: bool = false }{
        .{ .text = "Good morning, said the old man.", .comma = 50 },
        .{ .text = "Good morning, said the old man!", .comma = 50 },
        .{ .text = "Good morning, said the old man?", .comma = 50 },
        .{ .text = "Good morning, `p300 said the old man.", .comma = 50, .explicit = true },
        .{ .text = "Good morning, said the young man.", .comma = 150 },
        .{ .text = "Good morning, see you later.", .comma = 150 },
    };
    for ([_][]const u8{ "50", "110" }) |speed| {
        for (cases) |case| {
            const r = try t.run(&.{ stage, "-L", "enus", "-A", "-p", "65", "-s", speed, "--emit", l3, "--emit", l5, "--", case.text }, .{});
            if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
            var rows = harness.lines(try t.read(segments));
            _ = rows.next();
            var comma: u32 = 0;
            var annotation: u32 = 0;
            var old: u32 = 0;
            var vowel: u32 = 0;
            while (rows.next()) |row| {
                const sound = try field(row, 3);
                if (eq(u8, try field(row, 34), ",")) comma = try number(row, 33);
                if (eq(u8, try field(row, 32), "annotation")) annotation = try number(row, 33);
                if (eq(u8, sound, "o")) old = try number(row, 2);
                if (eq(u8, sound, "A")) vowel = try number(row, 4) + try number(row, 6);
            }
            if (comma != case.comma or annotation != @as(u32, if (case.explicit) 300 else 0))
                t.fail("'{s}' at speed {s} has comma {d} and annotation {d}", .{ case.text, speed, comma, annotation });
            if (case.comma != 50) continue;

            rows = harness.lines(try t.read(targets));
            _ = rows.next();
            var voiced = false;
            var low: u32 = 0;
            var high: u32 = 0;
            while (rows.next()) |row| {
                const track = try field(row, 4);
                if (eq(u8, track, "AV") and try number(row, 6) == old) {
                    if (try number(row, 5) == 0) t.fail("unvoiced link at speed {s}", .{speed});
                    voiced = true;
                }
                if (eq(u8, track, "F0")) {
                    const time = try number(row, 3);
                    if (time == vowel) low = try number(row, 5);
                    if (time > vowel) high = try number(row, 5);
                }
            }
            if (old == 0 or !voiced or vowel == 0 or low == 0 or high <= low)
                t.fail("'{s}' at speed {s} lacks the voiced link or the rise from the vowel", .{ case.text, speed });
            // In tenths of Hz for this voice, only the question ends above 120 Hz.
            const mark = case.text[case.text.len - 1];
            if ((mark == '?') != (high > 1200) or (mark == '!' and low >= 860))
                t.fail("'{s}' at speed {s} has unexpected pitch targets {d}, {d}", .{ case.text, speed, low, high });
        }
    }
    t.finish("t_reporting: US reporting clauses at speeds 50 and 110", .{});
}
