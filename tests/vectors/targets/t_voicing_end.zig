//! The voicing of a vowel and an l ends where the stop or fricative after them
//! begins. In British salt and belt it once ran 70 ms or more into the t, whose
//! own voicing points were refused, and the l was heard through the whole t.
const std = @import("std");
const harness = @import("harness");

fn field(row: []const u8, index: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, row, '\t');
    for (0..index) |_| _ = fields.next();
    return fields.next().?;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_voicing_end");
    const stage = t.program("tools/clarus-stage");
    const path = t.tmpPath("points");
    const l5 = t.fmt("L5={s}", .{path});
    for ([_][]const u8{ "enus", "engb" }) |lang| {
        for ([_][]const u8{ "50", "100" }) |speed| {
            for ([_][]const u8{
                "Alt.",   "Fault.",      "Salt.", "Halt.", "Vault.", "Default.",
                "False.", "Somersault.", "Walt.", "Pelt.", "Guilt.", "Cobalt.",
            }) |word| {
                const r = try t.run(&.{ stage, "-L", lang, "-s", speed, "--emit", l5, "--", word }, .{});
                if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
                var voiced_to: i32 = 0;
                var rows = harness.lines(try t.read(path));
                while (rows.next()) |row| {
                    if (row.len == 0 or !std.ascii.isDigit(row[0]) or !std.mem.eql(u8, field(row, 4), "AV")) continue;
                    const time = try std.fmt.parseInt(i32, field(row, 3), 10);
                    const level = try std.fmt.parseInt(i32, field(row, 5), 10);
                    if (level > 0) {
                        voiced_to = @max(voiced_to, time);
                    } else if (time < voiced_to) {
                        t.fail("{s} {s} at speed {s}: voiced until {d} ms, past its end at {d}", .{ lang, word, speed, voiced_to, time });
                        break;
                    }
                }
            }
        }
    }
    t.finish("voicing ends before a stop or fricative", .{});
}
