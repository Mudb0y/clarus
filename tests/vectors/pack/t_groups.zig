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
    const inputs = [_][]const u8{ groups, program, dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "timing.layout", "tests/expected/kokr/timing.expected", dir ++ "timing.rules", features };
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

    // Each alternative gets fresh feature constraints. The exception
    // applies to their union. An overlapping alternative adds no duplicate.
    try t.write(groups, t.fmt("{s}" ++
        "group brief where class=fricative place=palatal !voiced or class=vowel height=5 back=front except _A\n" ++
        "group other where class=stop\n" ++
        "group glides where class=glide\n" ++
        "group front where class=vowel back=front or class=vowel height=5 plus pause\n" ++
        "group voiced where voiced\n" ++
        "group unvoiced where !voiced\n", .{header}));
    const inventory_files = [_][]const u8{ groups, dir ++ "phones.tsv", dir ++ "mouth.tsv", features };
    const listed = try t.run(&([_][]const u8{ dc, "--list-groups" } ++ inventory_files), .{});
    if (listed.status != 0 or std.mem.find(u8, listed.stdout, "brief\tS\tSS\t_a\n") == null or
        std.mem.find(u8, listed.stdout, "front\tpause\t_A\t_a\t_e\t_i\n") == null)
        t.report("bad group members {s} {s}", .{ listed.stdout, listed.stderr });
    const combined = try t.run(&([_][]const u8{ dc, "--list-groups", "-o", pack } ++ inventory_files), .{});
    if (combined.status != 2) t.report("group listing accepted output", .{});

    // A local list can override a shared group inside a compound test.
    // Negating unlisted must also account for edge and signed inputs.
    try t.write(program, t.fmt("{s}group other Z\ntransition\n" ++
        "when sound=brief,other,_E -> 11ms\n" ++
        "when sound!=unlisted,pause,edge,glides -> 12ms\n" ++
        "otherwise -> 13ms\n", .{source}));
    const mixed = try t.run(&([_][]const u8{ dc, "--eval", "timing" } ++ inputs), .{
        .stdin = queries ++ "lead snd=5\nlead snd=7\nlead snd=13\nlead snd=65533\n",
    });
    var values = std.mem.tokenizeScalar(u8, mixed.stdout, '\n');
    for ([_][]const u8{ "110", "110", "110", "120", "110", "130", "130", "130", "110", "130", "120", "130" }) |value| {
        const line = values.next() orelse "";
        if (!std.mem.startsWith(u8, line, t.fmt("= {s} @", .{value}))) t.report("mixed group result {s} expected {s} {s}", .{ line, value, mixed.stderr });
    }
    if (mixed.status != 0 or values.next() != null) t.report("mixed evaluation {s}", .{mixed.stderr});
    for ([_][]const u8{ "S,brief", "brief,voiced", "glides,missing", "glides,", "unlisted,glides,notyet", "voiced,unvoiced,notyet,edge,S" }) |bad| {
        try t.write(program, t.fmt("{s}transition\nwhen sound={s} -> 11ms\notherwise -> 12ms\n", .{ source, bad }));
        const invalid = try t.run(&([_][]const u8{ dc, "-o", pack } ++ inputs), .{});
        if (invalid.status != 1) t.report("bad mixed list {s} returned {?d}", .{ bad, invalid.status });
    }

    const compile = [_][]const u8{ dc, "-o", pack } ++ inventory_files;
    const missing = try t.run(compile[0 .. compile.len - 1], .{});
    if (missing.status != 1 or std.mem.find(u8, missing.stderr, "phones-features.tsv") == null)
        t.report("missing features accepted {s}", .{missing.stderr});
    for ([_][]const u8{
        "or class=stop",              "class=stop or",           "class=stop or or voiced", "voiced or plus S",  "voiced or class=stop class=glide",
        "class=mystery",              "class=vowel class=glide", "class=stop height=2",     "height=6",          "back=side",
        "place=alveolar place=velar", "voiced !voiced",          "absent",                  "voiced plus",       "plus m",
        "voiced except pause",        "voiced plus m",           "voiced plus edge",        "voiced except m m", "voiced\ngroup bad where class=stop",
    }) |bad| {
        try t.write(groups, t.fmt("{s}group bad where {s}\n", .{ header, bad }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad group {s} returned {?d}", .{ bad, invalid.status });
    }
    t.finish("checked alternatives, resolved membership, mixed lists, inventory edits and invalid groups", .{});
}
