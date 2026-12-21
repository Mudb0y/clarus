//! Authored dialect adjustments are compiled independently of the measured predictors.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_delivery");
    const compiler = t.program("host/gen_delivery");
    const phones = "lang/enus/data/phones.tsv";
    const file = t.fmt("{s}/delivery.rules", .{t.tmp});

    try t.write(file, "# sample\r\nordinary comma secondary gap<9ms pre-nucleus>=77ms -> 2\r\n" ++
        "sound L F1+45Hz B2+110Hz B3=310Hz AV-6dB\nvoiceless-stop before L release 16ms\n" ++
        "reduced-vowels light\nformants S to R 11ms");
    const r = try t.run(&.{ compiler, phones, file }, .{});
    if (!r.ok()) t.report("valid program rejected {s}", .{r.stderr});
    for ([_][]const u8{
        ".light = 1, .stress = 2, .gap = 9, .pre = 77, .count = 2",
        ".sound = 76, .f1_add = 45, .b2_add = 110, .b3 = 310, .av_sub = 6",
        ".follower = 76, .release = 16, .from = 83, .to = 82, .lead = 11",
    }) |setting| {
        if (std.mem.find(u8, r.stdout, setting) == null)
            t.report("missing setting {s}", .{setting});
    }

    try t.write(file, "reduced-vowels strong\n");
    const off = try t.run(&.{compiler}, .{});
    const strong = try t.run(&.{ compiler, phones, file }, .{});
    if (!off.ok() or !strong.ok() or !std.mem.eql(u8, strong.stdout, off.stdout))
        t.report("strong and omitted rules should leave the base predictions alone", .{});

    var long: [512]u8 = undefined;
    @memset(&long, 'a');
    for ([_][]const u8{
        "unknown",
        "reduced-vowels",
        "reduced-vowels full",
        "reduced-vowels light\nreduced-vowels strong",
        "ordinary comma primary gap<10ms pre-nucleus>=99ms -> 3",
        "ordinary comma none gap<10ms pre-nucleus>=99ms -> 2",
        "ordinary comma primary gap<=10ms pre-nucleus>=99ms -> 2",
        "ordinary comma primary gap<10ms pre-nucleus>=256ms -> 2",
        "sound L F1+50Hz B2+100Hz B3=400Hz AV-61dB",
        "sound L F1+50Hz B2-100Hz B3=400Hz AV-5dB",
        "voiceless-stop before L release 0ms",
        "formants S to R 10Hz",
        "formants @ to R 10ms",
        "formants S to RR 10ms",
        "formants S to R 10ms\x00x",
        "formants S to R 10ms extra",
        "formants S to R 10ms\nformants S to R 9ms",
        &long,
    }) |bad| {
        try t.write(file, bad);
        const err = try t.run(&.{ compiler, phones, file }, .{});
        if (err.status != 1 or std.mem.find(u8, err.stderr, file) == null)
            t.report("expected a file and line diagnostic for {s}", .{bad});
    }
    t.finish("checked US delivery operations, defaults and malformed input", .{});
}
