//! A release is an optional piece of the consonant span, measured in model ticks.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_release");
    const datac = t.program("host/clarus-datac");
    const dir = "lang/ptbr/data/";
    const layout = dir ++ "timing.layout";
    const sheet = "tests/expected/ptbr/timing.expected";
    const source = dir ++ "timing.rules";
    const inputs = [_][]const u8{ dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", layout, sheet };
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const pack = t.fmt("{s}/release.pack", .{t.tmp});
    const rules = try t.read(source);
    const check = try t.run(&([_][]const u8{ datac, "--check", source } ++ inputs), .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "tail matches") == null)
        t.report("missing release proof {s} {s}", .{ check.stdout, check.stderr });
    const trace = try t.run(&([_][]const u8{ datac, "--explain", "timing/tail", source } ++ inputs ++ [_][]const u8{ "snd=t", "snd_next=S" }), .{});
    for ([_][]const u8{ "50  (entry 11 of 18", "timing.rules:", "duration 50" }) |message| {
        if (trace.status != 0 or std.mem.find(u8, trace.stdout, message) == null)
            t.report("missing t exception {s} {s}", .{ trace.stdout, trace.stderr });
    }
    const queries =
        \\tail snd=29 snd_next=4
        \\tail snd=29 snd_next=8
        \\tail snd=12 snd_next=27
        \\tail snd=19 snd_next=17 stress=1
        \\tail snd=19 snd_next=12
        \\tail snd=8
        \\tail snd=10
        \\
    ;
    const original = try t.run(&([_][]const u8{ datac, "--eval", "timing", source } ++ inputs), .{ .stdin = queries });
    const others = "= 100 @16\n= 130 @15\n= 250 @2\n= 0 @4\n= 0 @17\n= 50 @13\n";
    if (original.status != 0 or !std.mem.eql(u8, original.stdout, "= 50 @11\n" ++ others))
        t.report("unexpected releases {s}", .{original.stdout});
    // Split the shared line to edit just t, leaving b at 5ms.
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, rules, "when sound=b or sound=t before=S,i -> 5ms", "when sound=b -> 5ms\n  when sound=t before=S,i -> 6.5ms"));
    const compile = try t.run(&([_][]const u8{ datac, "-o", pack, edit } ++ inputs), .{});
    if (compile.status != 0) t.report("unable to edit release {s}", .{compile.stderr});
    const changed = try t.run(&.{ datac, "--eval", "timing", "--pack", pack }, .{ .stdin = queries });
    if (changed.status != 0 or !std.mem.eql(u8, changed.stdout, "= 65 @11\n" ++ others))
        t.report("edit lost a diagnostic entry or changed another context {s}", .{changed.stdout});
    const diff = try t.run(&([_][]const u8{ datac, "--check", edit } ++ inputs), .{});
    if (diff.status != 1 or std.mem.find(u8, diff.stderr, "tail differs from timing model") == null)
        t.report("failed to find changed release {s}", .{diff.stderr});

    const first = std.mem.find(u8, rules, "\npauses\n") orelse return error.MissingPauses;
    const prefix = rules[0..first];
    const example =
        \\pieces
        \\release
        \\  length brief 5ms
        \\  when sound=b -> brief
        \\  otherwise -> none
        \\
    ;
    try t.write(edit, t.fmt("{s}\n{s}", .{ prefix, example }));
    const isolated = try t.run(&([_][]const u8{ datac, "--eval", "timing", edit } ++ inputs), .{ .stdin = "tail snd=10\ntail snd=12\n" });
    if (isolated.status != 0 or !std.mem.startsWith(u8, isolated.stdout, "= 50 @") or std.mem.find(u8, isolated.stdout, "\n= 0 @") == null)
        t.report("isolated release {s} {s}", .{ isolated.stdout, isolated.stderr });
    const bad = [_][]const u8{
        "pieces\n",                                                               "pieces\nrelease\notherwise -> 0ms",
        "pieces\nrelease\notherwise -> punctuation",                              "pieces\nrelease\notherwise -> on",
        "pieces\nrelease\nlength none 50ms\notherwise -> none",                   "pieces\nrelease\nwhen mark=under-comma -> 10ms\notherwise -> none",
        "pieces\nrelease\nwhen sound=a -> none",                                  "pieces\nrelease\notherwise -> none\nrelease\notherwise -> 2ms",
        "pieces\nrelease\notherwise -> none\npauses\nboundary\notherwise -> 5ms", "transitions\nrelease\notherwise -> none",
        "pauses\nrelease\notherwise -> 25ms",                                     "pieces\nboundary\notherwise -> 25ms",
    };
    for (bad) |body| {
        try t.write(edit, t.fmt("{s}\n{s}\n", .{ prefix, body }));
        const result = try t.run(&([_][]const u8{ datac, "-o", pack, edit } ++ inputs), .{});
        if (result.status != 1) t.report("expected refusal for {s}, got {?d} {s}", .{ body, result.status, result.stderr });
    }
    t.finish("checked releases, edits, entries and {d} refusals", .{bad.len});
}
