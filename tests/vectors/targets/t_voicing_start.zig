//! A vowel after a consonant that holds the voicing off is voiced from the end
//! of that silence. In US "with only" and British "that air" the vowel asked
//! for its voicing too early, the track refused it, and the vowel was silent.
//! US "with only" with the voiced th runs on without a silence between the two
//! words, and "with many" keeps its voicing from the w to the i. The lexicon
//! now gives US with the voiceless th, so the phrases spell the voiced one.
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
                "smooth only one left", "Go with old ones",  "with early birds", "with each one",
                "smooth only once",     "that air is clean", "at any time",      "not even it",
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
    const l6 = t.fmt("L6={s}", .{path});
    for ([_][]const u8{
        "`00 `[.0wXD] only one", "`00 `[.0wXD] early rain", "`00 `[.0wXD] own rum",  "loathe even more",
        "loathe aim",            "a mirage over rome",      "`00 `[.0wXD] many men", "`00 `[.0wXD] love",
        "`00 `[.0wXD] no rain",  "`00 `[.0wXD] you",
    }) |text| {
        const r = try t.run(&.{ stage, "-L", "enus", "-A", "--emit", l6, "--", text }, .{});
        if (!r.ok()) t.fatal("clarus-stage failed: {s}", .{r.firstErr()});
        var silent_at: ?[]const u8 = null;
        var rows = harness.lines(try t.read(path));
        while (rows.next()) |row| {
            if (row.len == 0 or !std.ascii.isDigit(row[0])) continue;
            const level = try std.fmt.parseInt(i32, field(row, 5), 10);
            if (level == 0) {
                if (silent_at == null) silent_at = field(row, 0);
            } else if (silent_at) |frame| {
                t.fail("enus \"{s}\": no voicing from frame {s}", .{ text, frame });
                break;
            }
        }
    }
    t.finish("every vowel gets its voicing", .{});
}
