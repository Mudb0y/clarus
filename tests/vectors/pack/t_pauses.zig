//! Compare ordered pause programs, then edit lengths without changing entry IDs.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_pauses");
    const datac = t.program("host/clarus-datac");
    const dir = "lang/zhcn/data/";
    const layout = dir ++ "timing.layout";
    const sheet = "tests/expected/zhcn/timing.expected";
    const source = dir ++ "timing.rules";
    const inputs = [_][]const u8{ dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", layout, sheet };
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const pack = t.fmt("{s}/pause.pack", .{t.tmp});
    const rules = try t.read(source);
    const check = try t.run(&([_][]const u8{ datac, "--check", source } ++ inputs), .{});
    for ([_][]const u8{ "pause.nominal matches", "pause.mark matches", "pause.lead matches" }) |line| {
        if (check.status != 0 or std.mem.find(u8, check.stdout, line) == null)
            t.report("missing proof {s} {s}", .{ check.stdout, check.stderr });
    }
    const trace = try t.run(&([_][]const u8{ datac, "--explain", "timing/pause.mark", source } ++ inputs ++ [_][]const u8{ "prev_snd=0", "next_snd=65535", "p_nword=1" }), .{});
    for ([_][]const u8{ "270  (entry 10 of 16", "duration 270", "timing.rules:", "p_nword" }) |message| {
        if (trace.status != 0 or std.mem.find(u8, trace.stdout, message) == null)
            t.report("missing duration detail {s} {s}", .{ trace.stdout, trace.stderr });
    }
    const first = std.mem.find(u8, rules, "\npauses\n") orelse return error.MissingPauses;
    const prefix = rules[0..first];
    const sample =
        \\pauses
        \\punctuation
        \\  length brief 17.5ms
        \\  within before=edge
        \\    when phrase-words=2..4 -> brief
        \\    when phrase-words=6 -> brief
        \\  end
        \\  otherwise -> 27ms
        \\boundary
        \\  when break=phrase mark=under-semicolon -> 25ms
        \\  otherwise -> 500ms
        \\closing
        \\  when after=pause -> punctuation
        \\  otherwise -> 2.5ms
        \\
    ;
    const changed = t.fmt("{s}\n{s}", .{ prefix, sample });
    try t.write(edit, changed);
    const compile = try t.run(&([_][]const u8{ datac, "-o", pack, edit } ++ inputs), .{});
    if (compile.status != 0) t.report("unable to edit pause values {s}", .{compile.stderr});
    const queries =
        \\pause.mark next_snd=65535 p_nword=1
        \\pause.mark next_snd=65535 p_nword=2
        \\pause.mark next_snd=65535 p_nword=4
        \\pause.mark next_snd=65535 p_nword=5
        \\pause.mark next_snd=65535 p_nword=6
        \\pause.nominal p_break=1 mark=58
        \\pause.nominal p_break=1 mark=59
        \\pause.lead snd_prev=0
        \\pause.lead snd_prev=1
        \\
    ;
    const evaluated = try t.run(&.{ datac, "--eval", "timing", "--pack", pack }, .{ .stdin = queries });
    const answers = "= 270 @10\n= 175 @11\n= 175 @11\n= 270 @11\n= 175 @11\n" ++
        "= 25 @0\n= 500 @3\n= 0 @24\n= 25 @56\n";
    if (evaluated.status != 0 or !std.mem.eql(u8, evaluated.stdout, answers))
        t.report("wrong pause or entry {s} {s}", .{ evaluated.stdout, evaluated.stderr });
    const diff = try t.run(&([_][]const u8{ datac, "--check", edit } ++ inputs), .{});
    if (diff.status != 1 or std.mem.find(u8, diff.stderr, "differs from timing model") == null)
        t.report("edited reference check {s}", .{diff.stderr});

    const bad = [_]struct { []const u8, []const u8 }{
        .{ "17.5ms", "17.55ms" },                  .{ "17.5ms", "-1ms" },                                   .{ "17.5ms", "0x12ms" },
        .{ "17.5ms", "214748365ms" },              .{ "25ms", "25.5ms" },                                   .{ "17.5ms", "17.5" },
        .{ "units-per-ms 10", "" },                .{ "2..4", "4..2" },                                     .{ "2..4", "0..32767" },
        .{ "2..4", "2.." },                        .{ "2..4", "1...2" },                                    .{ "2.5ms", "0ms" },
        .{ "25ms", "punctuation" },                .{ "25ms", "brief" },                                    .{ "-> brief", "-> missing" },
        .{ "length brief", "length punctuation" }, .{ "length brief", "length brief 12ms\nlength brief" },  .{ "length brief", "length 12" },
        .{ "before=edge", "before=bad-sound" },    .{ "under-semicolon", "under-invalid" },                 .{ "break=phrase", "break=missing" },
        .{ "phrase-words=6", "phrase-words=3" },   .{ "phrase-words=6", "two-back=pause" },                 .{ "boundary\n", "punctuation\n" },
        .{ "boundary\n", "voice-change\n" },       .{ "boundary\n", "unknown\n" },                          .{ "within before=edge", "within before=edge -> keep" },
        .{ "otherwise -> 2.5ms", "" },             .{ "when after=pause", "when after=pause after=pause" },
    };
    for (bad) |case| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, changed, case[0], case[1]));
        const result = try t.run(&([_][]const u8{ datac, "-o", pack, edit } ++ inputs), .{});
        if (result.status != 1) t.report("expected refusal for {s} -> {s}, got {?d} {s}", .{ case[0], case[1], result.status, result.stderr });
    }
    t.finish("checked pause units, edits, entries and {d} refusals", .{bad.len});
}
