//! The voice program interpreter is shared by the renderer and the trace.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_style");
    const compiler = t.program("host/gen_style");
    const file = t.fmt("{s}/test.style", .{t.tmp});
    try t.write(file, "# test\r\nnucleus primary scale 108%\r\nnucleus any scale 92%\n" ++
        "F2 unstressed toward 1500Hz 15%\npitch secondary toward 150Hz 50%");
    const program = try t.run(&.{ compiler, file }, .{});
    if (program.status != 0 or std.mem.find(u8, program.stdout, "80, 15, 220, 5,") == null)
        t.report("bad F2 blend {s} {s}", .{ program.stdout, program.stderr });

    for ([_]struct { []const u8, []const u8, []const u8, []const u8 }{
        .{ "nucleus", "primary", "153", ":2  nucleus primary 153 -> 165" },
        .{ "nucleus", "secondary", "153", ":3  nucleus secondary 153 -> 140" },
        .{ "nucleus", "tone", "16", ":3  nucleus tone 16 -> 14" },
        .{ "transition", "unstressed", "27", "unchanged  transition unstressed 27 -> 27" },
        .{ "pitch", "secondary", "1999", ":5  pitch secondary 1999 -> 1750" },
        .{ "F2", "unstressed", "2114", ":4  F2 unstressed 2114 -> 2022" },
        .{ "F2", "unstressed", "1051", ":4  F2 unstressed 1051 -> 1118" },
        .{ "F2", "unstressed", "0", ":4  F2 unstressed 0 -> 0" },
    }) |q| {
        const r = try t.run(&.{ compiler, "--explain", file, q[0], q[1], q[2] }, .{});
        if (!r.ok() or std.mem.find(u8, r.stdout, q[3]) == null)
            t.report("expected {s}, got {s} {s}", .{ q[3], r.stdout, r.stderr });
    }
    for ([_][]const u8{
        "",
        "# nothing",
        "pitch any scale 100%\npitch primary scale 110%",
        "F1 primary scale 100%\nF1 primary scale 100%",
        "lead unstressed scale 90%",
        "F1 weak scale 100%",
        "nucleus any toward 200Hz 25%",
        "pitch any scale 100",
        "pitch any scale 126%",
        "pitch any scale -100%",
        "pitch any toward 0Hz 25%",
        "F1 any toward 2000Hz 15%",
        "F2 unstressed toward 1500 10%",
        "F2 any toward 1650Hz 101%",
        "F2 any toward 1650Hz 12% extra",
        "F2 any scale 100%\x00test",
    }) |bad| {
        try t.write(file, bad);
        const r = try t.run(&.{ compiler, file }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, file) == null)
            t.report("expected a diagnostic for {s}", .{bad});
    }
    t.finish("checked stress selection, shifts, fallbacks and invalid voice programs", .{});
}
