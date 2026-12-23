//! Exact ticks, linked sound edits and a duration program with over 65535 entries.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_rhythm");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/source.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/kokr/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "timing.layout", "tests/expected/kokr/timing.expected", dir ++ "timing.rules" };
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const original = try t.read(dir ++ "transition.rules");
    const edited = try std.mem.replaceOwned(u8, t.arena, original, "length sound-_a 40ms", "length sound-_a 42ms");
    for ([_][]const u8{ original, edited }, 0..) |text, version| {
        try t.write(edit, text);
        const check = try t.run(&([_][]const u8{ dc, "--check" } ++ inputs), .{});
        if (check.status != @as(u8, @intCast(version)) or
            (version == 1 and std.mem.find(u8, check.stderr, "lead differs from timing model") == null))
            t.report("bad duration comparison {s}", .{check.stderr});
        const built = try t.run(&compile, .{});
        if (built.status != 0) t.report("cannot compile duration {s}", .{built.stderr});
        const args = [_][]const u8{ dc, "--explain", "timing/lead", "snd=8", "onset=1" };
        const src = try t.run(&(args ++ inputs), .{});
        const packed_result = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        for ([_]@TypeOf(src){ src, packed_result }) |r| {
            const expected = if (version == 0) "360  (entry 192 of 620)" else "380  (entry 192 of 620)";
            const ms = if (version == 0) "duration 36.0ms" else "duration 38.0ms";
            if (r.status != 0 or std.mem.find(u8, r.stdout, expected) == null or std.mem.find(u8, r.stdout, ms) == null)
                t.report("wrong Korean transition {s} {s}", .{ r.stdout, r.stderr });
        }
    }

    const header = original[0 .. std.mem.find(u8, original, "\n\n").? + 2];
    const start = "nucleus\nlength short-_a 31.2ms\notherwise -> ";
    try t.write(edit, t.fmt("{s}" ++ start ++ "by-head(short-_a-0.1ms,short-_a+1ms)\n", .{header}));
    for ([_][]const u8{ "64", "65" }, 0..) |head, i| {
        const r = try t.run(&([_][]const u8{ dc, "--explain", "timing/nucleus", t.fmt("v_head={s}", .{head}) } ++ inputs), .{});
        const expected = if (i == 0) "duration 31.1ms" else "duration 32.2ms";
        if (r.status != 0 or std.mem.find(u8, r.stdout, expected) == null)
            t.report("wrong head-size boundary {s} {s}", .{ r.stdout, r.stderr });
    }
    const choices =
        \\nucleus
        \\length short-_a 31.2ms
        \\when stress=primary -> short-_a-0.1ms +1.4ms if word-size=3..5
        \\otherwise -> 1ms -1ms if stress!=none
        \\
    ;
    const shared =
        \\nucleus
        \\adjustment short-word +1.4ms if word-size=3..5
        \\adjustment unstressed *5/6 if stress=none
        \\length mid 31.2ms
        \\when stress=primary -> mid-0.1ms with short-word
        \\when word-size=under-3 -> 17ms with unstressed
        \\when word-size=3 -> mid+0.3ms with unstressed
        \\otherwise -> 1.1ms *3/2 if stress!=none
        \\
    ;
    const nested =
        \\nucleus
        \\within word-size=under-5
        \\  when word-size=4 -> 40ms
        \\  otherwise -> 20ms +10ms if word-size=3..4
        \\end
        \\within word-size=at-least-5
        \\  when word-size=5 -> 50ms
        \\end
        \\otherwise -> 60ms
        \\
    ;
    const Case = struct { program: []const u8, probes: []const [3][]const u8 };
    for ([_]Case{
        .{ .program = nested, .probes = &.{
            .{ "stress=1", "w_nsyl=2", "20.0ms" },
            .{ "stress=1", "w_nsyl=3", "30.0ms" },
            .{ "stress=1", "w_nsyl=4", "40.0ms" },
            .{ "stress=1", "w_nsyl=5", "50.0ms" },
            .{ "stress=1", "w_nsyl=6", "60.0ms" },
        } },
        .{ .program = choices, .probes = &.{
            .{ "stress=1", "w_nsyl=2", "31.1ms" },
            .{ "stress=1", "w_nsyl=3", "32.5ms" },
            .{ "stress=1", "w_nsyl=5", "32.5ms" },
            .{ "stress=1", "w_nsyl=6", "31.1ms" },
            .{ "stress=0", "w_nsyl=3", "1.0ms" },
            .{ "stress=2", "w_nsyl=3", "0.0ms" },
        } },
        .{ .program = shared, .probes = &.{
            .{ "stress=1", "w_nsyl=2", "31.1ms" },
            .{ "stress=1", "w_nsyl=3", "32.5ms" },
            .{ "stress=1", "w_nsyl=5", "32.5ms" },
            .{ "stress=1", "w_nsyl=6", "31.1ms" },
            .{ "stress=0", "w_nsyl=2", "14.2ms" },
            .{ "stress=2", "w_nsyl=2", "17.0ms" },
            .{ "stress=0", "w_nsyl=3", "26.3ms" },
            .{ "stress=2", "w_nsyl=3", "31.5ms" },
            .{ "stress=2", "w_nsyl=4", "1.7ms" },
            .{ "stress=0", "w_nsyl=4", "1.1ms" },
        } },
    }) |case| {
        try t.write(edit, t.fmt("{s}{s}", .{ header, case.program }));
        const choice_pack = try t.run(&compile, .{});
        if (choice_pack.status != 0) t.report("cannot build duration adjustments {s}", .{choice_pack.stderr});
        for (case.probes) |probe| {
            const args = [_][]const u8{ dc, "--explain", "timing/nucleus", probe[0], probe[1] };
            const src = try t.run(&(args ++ inputs), .{});
            const packed_result = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
            const expected = t.fmt("duration {s}", .{probe[2]});
            for ([_]@TypeOf(src){ src, packed_result }) |r| {
                if (r.status != 0 or std.mem.find(u8, r.stdout, expected) == null)
                    t.report("wrong conditional length for {s} {s} {s} {s}", .{ probe[0], probe[1], r.stdout, r.stderr });
            }
        }
    }

    const bad = [_][]const u8{
        "nucleus\nwithin word-size=4\nwhen word-size=4 -> 20ms\nend\notherwise -> 30ms",
        "nucleus\nwithin word-size=under-4\nwhen word-size=4 -> 20ms\nend\notherwise -> 30ms",
        "nucleus\nwhen word-size=under-5 word-size=4 -> 20ms\notherwise -> 30ms",
        start ++ "31ms with missing",
        start ++ "31ms *0/2 if stress=none",
        start ++ "31ms *2/0 if stress=none",
        start ++ "31ms *-3/2 if stress=none",
        start ++ "31ms *2/3/4 if stress=none",
        start ++ "31ms *1 if stress=none",
        start ++ "214748364.7ms *2/1 if stress=none",
        "nucleus\nadjustment a *5/6 if stress=none\nadjustment a +2ms if stress=none\notherwise -> 1ms",
        "nucleus\nlength a 1ms\nadjustment a *5/6 if stress=none\notherwise -> 1ms",
        "nucleus\nadjustment a -1ms if stress=none\nlength a 1ms\notherwise -> 1ms",
        "nucleus\nadjustment a -2ms if stress=none\notherwise -> 1ms with a",
        "nucleus\nadjustment a -2ms if stress=unknown\notherwise -> 1ms",
        "nucleus\nwhen stress=none -> 2ms\nadjustment a -1ms if stress=none\notherwise -> 1ms",
        start ++ "short-_a-31.3ms",
        start ++ "short-_a+214748364.7ms",
        start ++ "short-_a+1.12ms",
        start ++ "missing+1ms",
        start ++ "31ms 5ms if stress=none",
        start ++ "31ms +1.22ms if stress=none",
        start ++ "31ms +1ms if stress=unknown",
        start ++ "31ms +1ms if",
        start ++ "31ms +1ms if stress=none word-size=2",
        start ++ "31ms +1ms when word-size=under-3",
        start ++ "short-_a -31.3ms if stress=none",
        start ++ "214748364.7ms +0.1ms if stress=none",
        start ++ "by-head(31ms,32ms) +1ms if stress=none",
        start ++ "by-head(31ms)",
        start ++ "by-head(31ms,)",
        start ++ "by-head(,31ms)",
        start ++ "by-head(30ms,31ms,32ms)",
        start ++ "by-head(30ms,31ms",
        "nucleus\nlength a 1ms\nlength a 2ms\notherwise -> a",
        "nucleus\notherwise -> 1ms\nnucleus\notherwise -> 2ms",
        "unknown\notherwise -> 1ms",
    };
    for (bad) |body| {
        try t.write(edit, t.fmt("{s}{s}\n", .{ header, body }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad duration {s} returned {?d} {s}", .{ body, invalid.status, invalid.stderr });
    }

    const ja = "lang/jajp/data/";
    const ja_inputs = [_][]const u8{ ja ++ "phones.tsv", ja ++ "phones-features.tsv", ja ++ "groups.rules", ja ++ "mouth.tsv", ja ++ "codes-core.tsv", ja ++ "codes.tsv", ja ++ "timing.layout", "tests/expected/jajp/timing.expected", ja ++ "timing.rules", ja ++ "nucleus.rules" };
    const wide = try t.run(&([_][]const u8{ dc, "--explain", "timing/nucleus", "snd_next=3", "snd_prev=2", "ju_before=1", "onset=1", "stress=1" } ++ ja_inputs), .{});
    if (wide.status != 0 or std.mem.find(u8, wide.stdout, "78  (entry 95142 of 95143)") == null or
        std.mem.find(u8, wide.stdout, "duration 78ms") == null)
        t.report("wrong Japanese duration {s} {s}", .{ wide.stdout, wide.stderr });
    t.finish("checked duration edits, offsets, head sizes and Japanese trace range", .{});
}
