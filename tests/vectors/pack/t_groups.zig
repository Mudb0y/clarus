//! Resolve sound groups from inventory features, independent of the runtime class input.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_groups");
    const dc = t.program("host/clarus-datac");
    const dir = "lang/kokr/data/";
    const groups = t.fmt("{s}/groups.rules", .{t.tmp});
    const program = t.fmt("{s}/transition.rules", .{t.tmp});
    const features = t.fmt("{s}/features.tsv", .{t.tmp});
    const pack = t.fmt("{s}/example.pack", .{t.tmp});
    const original = try t.read(dir ++ "phones-features.tsv");
    const defs = try t.read(dir ++ "groups.rules");
    const header = defs[0 .. std.mem.find(u8, defs, "\n\n").? + 2];
    const transition = try t.read(dir ++ "transition.rules");
    const source = transition[0 .. std.mem.find(u8, transition, "\n\n").? + 2];
    try t.write(groups, t.fmt("{s}" ++
        "group hiss where class=fricative place=palatal !voiced sibilant\n" ++
        "group open where class=vowel height=5 back=front except _A\n" ++
        "group rest where class=nasal plus pause\n", .{header}));
    const body = "transition\nwhen sound=hiss -> 11ms\nwhen sound=open -> 12ms\nwhen sound=rest -> 13ms\notherwise -> 14ms\n";
    const inputs = [_][]const u8{ groups, program, dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "timing.clm", dir ++ "timing.rules", features };
    const queries = "lead snd=1 cls=0\nlead snd=2\nlead snd=3\nlead snd=4\nlead snd=8\nlead snd=0\nlead snd=65535\nlead snd=-1\n";
    const changed = try std.mem.replaceOwned(u8, t.arena, original, "sound\tS\tfricative\tplace=palatal sibilant", "sound\tS\tfricative\tplace=palatal sibilant voiced");
    for ([_][]const u8{ original, changed, original }, 0..) |inventory, i| {
        try t.write(features, inventory);
        // A file-local list changes only this source's interpretation of hiss.
        try t.write(program, t.fmt("{s}{s}" ++ body, .{ source, if (i == 2) "group hiss Z\n" else "" }));
        const r = try t.run(&([_][]const u8{ dc, "--eval", "timing" } ++ inputs), .{ .stdin = queries });
        const expected = [_][]const u8{ if (i == 0) "110" else "140", if (i == 2) "140" else "110", if (i == 2) "110" else "140", "140", "120", "130", "140", "140" };
        var lines = std.mem.tokenizeScalar(u8, r.stdout, '\n');
        for (expected) |value| {
            const line = lines.next() orelse "";
            if (!std.mem.startsWith(u8, line, t.fmt("= {s} @", .{value}))) t.report("wrong group result {s} expected {s} {s}", .{ line, value, r.stderr });
        }
        if (r.status != 0 or lines.next() != null) t.report("bad evaluation {s}", .{r.stderr});
    }
    // Test a change that swallows a more specific alternative. An author
    // can still hear about the conflict while evaluating the new input.
    try t.write(program, t.fmt("{s}transition\nwhen sound=hiss -> 11ms\nwhen sound=S -> 12ms\notherwise -> 13ms\n", .{source}));
    const query = "lead snd=1\n";
    const normal = try t.run(&([_][]const u8{ dc, "--eval", "timing" } ++ inputs), .{ .stdin = query });
    if (normal.status != 1 or std.mem.find(u8, normal.stderr, "unreachable timing rule") == null)
        t.report("accepted unreachable clause {s}", .{normal.stderr});
    const preview = try t.run(&([_][]const u8{ dc, "--eval", "timing", "--preview" } ++ inputs), .{ .stdin = query });
    if (preview.status != 0 or std.mem.find(u8, preview.stderr, "1 unreachable clause") == null or
        !std.mem.startsWith(u8, preview.stdout, "= 110 @")) t.report("bad preview {s} {s}", .{ preview.stdout, preview.stderr });
    const forbidden = try t.run(&([_][]const u8{ dc, "--preview", "-o", pack } ++ inputs), .{});
    const check = try t.run(&([_][]const u8{ dc, "--preview", "--check" } ++ inputs), .{});
    if (forbidden.status != 2 or check.status != 2) t.report("accepted preview for output or verification", .{});

    const compile = [_][]const u8{ dc, "-o", pack, groups, dir ++ "phones.tsv", dir ++ "mouth.tsv", features };
    const missing = try t.run(compile[0 .. compile.len - 1], .{});
    if (missing.status != 1 or std.mem.find(u8, missing.stderr, "phones-features.tsv") == null)
        t.report("missing features accepted {s}", .{missing.stderr});
    for ([_][]const u8{
        "class=mystery",              "class=vowel class=glide", "class=stop height=2", "height=6",          "back=side",
        "place=alveolar place=velar", "voiced !voiced",          "absent",              "voiced plus",       "plus m",
        "voiced except pause",        "voiced plus m",           "voiced plus edge",    "voiced except m m", "voiced\ngroup bad where class=stop",
    }) |bad| {
        try t.write(groups, t.fmt("{s}group bad where {s}\n", .{ header, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad group {s} returned {?d}", .{ bad, invalid.status });
    }
    t.finish("checked shared sound features, inventory edits, local lists and invalid groups", .{});
}
