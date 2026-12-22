//! Contextual spellings, linked segments and equivalence over independent inputs.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_contexts");
    const datac = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/segments.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const probes = [_]struct { []const u8, []const u8, []const u8 }{
        .{ "dede", "phone=aw boundary=word", "record 2 2 44 2 38 44 0" },
        .{ "engb", "phone=U previous=h two-back=t next=p", "sound S  source inserted  onset plain\nsound U  source none  onset aspirate" },
        .{ "eses", "phone=n next=b", "sound m  source n  onset plain" },
        .{ "esus", "phone=n next=g", "sound ng  source none  onset plain" },
        .{ "fifi", "phone=Y previous=h two-back=h", "sound e  source none  onset double-h" },
        .{ "frca", "phone=eu previous=v next=t three-ahead=I", "record 3 17 -1 0 35 -1 4 34 -1 4" },
        .{ "frfr", "phone=o previous=b next=p three-ahead=d", "record 3 24 -1 0 18 -1 4 32 -1 4" },
        .{ "itit", "phone=J next=J", "sound d  source none  onset plain" },
        .{ "plpl", "phone=n next=g", "sound G  source none  onset plain" },
        .{ "ptbr", "phone=a~ next=L", "record 2 9 -1 0 36 -1 0" },
        .{ "ptbr", "phone=i~ next=L", "record 1 18 -1 0" },
    };
    for (probes) |case| {
        const lang, const input, const expected = case;
        const dir = t.fmt("lang/{s}/data", .{lang});
        const inputs = [_][]const u8{
            t.fmt("{s}/phones.tsv", .{dir}), t.fmt("{s}/mouth.tsv", .{dir}), t.fmt("{s}/realise.rules", .{dir}),
        };
        const check = try t.run(&([_][]const u8{ datac, "--check", t.fmt("tests/expected/{s}/realise.expected", .{lang}) } ++ inputs), .{});
        if (check.status != 0 or std.mem.find(u8, check.stdout, "matching segment regions") == null)
            t.report("{s} comparison failed {s}", .{ lang, check.stderr });
        const build = try t.run(&([_][]const u8{ datac, "-o", pack } ++ inputs), .{});
        if (build.status != 0) t.report("{s} standalone program failed {s}", .{ lang, build.stderr });
        var args: std.ArrayList([]const u8) = .empty;
        try args.appendSlice(t.arena, &.{ datac, "--explain", "segments/seg", "--pack", pack });
        var words = std.mem.tokenizeScalar(u8, input, ' ');
        while (words.next()) |arg| try args.append(t.arena, arg);
        const result = try t.run(args.items, .{});
        if (result.status != 0 or std.mem.find(u8, result.stdout, expected) == null or
            std.mem.find(u8, result.stdout, "spelling ") != null)
            t.report("{s} {s} expected {s}, got {s} {s}", .{ lang, input, expected, result.stdout, result.stderr });
    }

    const dir = "lang/ptbr/data/";
    const source = try t.read(dir ++ "realise.rules");
    const compile = [_][]const u8{ datac, "-o", pack, edit, dir ++ "phones.tsv", dir ++ "mouth.tsv" };
    const exception = "when phone a~ next L -> add M";
    const pos = std.mem.find(u8, source, exception) orelse return error.MissingException;
    const line = 1 + std.mem.countScalar(u8, source[0..pos], '\n');
    const explain = [_][]const u8{ datac, "--explain", "segments/seg", edit, dir ++ "phones.tsv", dir ++ "mouth.tsv" };
    const nested =
        \\within phone a~ next L
        \\  # Skip this comment and the first action.
        \\  when stress primary -> plain
        \\  within stress !primary
        \\    otherwise add M
        \\  end
        \\end
    ;
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, nested));
    const trace = try t.run(&(explain ++ [_][]const u8{ "phone=a~", "next=L" }), .{});
    const scope = t.fmt("within {s}:{d}\nwithin {s}:{d}\naction {s}:{d}\n", .{ edit, line, edit, line + 3, edit, line + 4 });
    if (trace.status != 0 or std.mem.find(u8, trace.stdout, scope) == null or std.mem.count(u8, trace.stdout, "within ") != 2)
        t.report("lost nested source locations {s} {s}", .{ trace.stdout, trace.stderr });
    const fallback = try t.run(&(explain ++ [_][]const u8{"phone=p"}), .{});
    if (fallback.status != 0 or std.mem.find(u8, fallback.stdout, "spelling ") == null or
        std.mem.find(u8, fallback.stdout, "action ") != null or std.mem.find(u8, fallback.stdout, "instruction 0  plain") == null)
        t.report("implicit spelling has no explicit action {s} {s}", .{ fallback.stdout, fallback.stderr });

    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, "when phone a~ next L -> plain"));
    const build = try t.run(&compile, .{});
    if (build.status != 0) t.report("valid edit failed {s}", .{build.stderr});
    const changed = try t.run(&.{ datac, "--explain", "segments/seg", "--pack", pack, "phone=a~", "next=L" }, .{});
    if (changed.status != 0 or std.mem.find(u8, changed.stdout, "record 1 9 -1 0") == null)
        t.report("expected the edited spelling {s} {s}", .{ changed.stdout, changed.stderr });
    const diff = try t.run(&.{ datac, "--check", edit, dir ++ "phones.tsv", dir ++ "mouth.tsv", "tests/expected/ptbr/realise.expected" }, .{});
    if (diff.status != 1 or std.mem.find(u8, diff.stderr, "differs at phone a~") == null or
        std.mem.find(u8, diff.stderr, t.fmt("edit.rules:{d}:", .{line})) == null)
        t.report("missed the nasal exception {s}", .{diff.stderr});

    // Keep the emitted link, instruction offset and test order of each
    // literal case, including a comma list in a neighbouring condition.
    const manual =
        \\when previous p,b next m after word -> link m
        \\when previous p,b next n after word -> link n
    ;
    const combined = "when previous p,b next m,n after word -> link-next";
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, manual));
    const explicit = try t.run(&compile, .{});
    if (explicit.status != 0) t.report("cannot compile literal links {s}", .{explicit.stderr});
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, combined));
    for ([_][]const u8{ "next=m", "next=n", "next=t" }, 0..) |next, i| {
        const input = [_][]const u8{ "phone=a~", "previous=b", next, "after=word" };
        const before = try t.run(&([_][]const u8{ datac, "--explain", "segments/seg", "--pack", pack } ++ input), .{});
        const after = try t.run(&(explain ++ input), .{});
        const linked = std.mem.find(u8, after.stdout, "  linked\n") != null;
        const winning = t.fmt("action {s}:{d}\n", .{ edit, line });
        if (before.status != 0 or after.status != 0 or !std.mem.endsWith(u8, after.stdout, before.stdout) or
            linked != (i < 2) or (i < 2 and std.mem.find(u8, after.stdout, winning) == null))
            t.report("wrong link at {s} {s} {s}", .{ next, after.stdout, after.stderr });
    }

    // Applying a pattern inside a guard must leave the following clauses
    // reachable. Check the outer and inner locations and the exact offset.
    const body =
        \\contexts
        \\pattern nasal
        \\  within next L
        \\    otherwise add M
        \\  end
        \\end
    ;
    const context = std.mem.find(u8, source, "contexts\n") orelse return error.MissingContexts;
    const start = 1 + std.mem.countScalar(u8, source[0..context], '\n');
    const with_pattern = try std.mem.replaceOwned(u8, t.arena, source, "contexts\n", body ++ "\n");
    const guarded = "within phone a~\n  apply nasal\nend";
    const expanded = "within phone a~\n  within next L\n    otherwise add M\n  end\nend";
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, exception, expanded));
    const written = try t.run(&compile, .{});
    if (written.status != 0) t.report("literal nested rule failed {s}", .{written.stderr});
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, with_pattern, exception, guarded));
    for ([_][]const u8{ "next=L", "next=i" }, 0..) |next, i| {
        const input = [_][]const u8{ "phone=a~", next, "after=pause" };
        const before = try t.run(&([_][]const u8{ datac, "--explain", "segments/seg", "--pack", pack } ++ input), .{});
        const after = try t.run(&(explain ++ input), .{});
        const selected = t.fmt("apply {s}:{d}\nwithin {s}:{d}\nwithin {s}:{d}\naction {s}:{d}\n", .{
            edit, line + 6, edit, line + 5, edit, start + 2, edit, start + 3,
        });
        if (before.status != 0 or after.status != 0 or !std.mem.endsWith(u8, after.stdout, before.stdout) or
            (if (i == 0) std.mem.find(u8, after.stdout, selected) == null else std.mem.find(u8, after.stdout, "apply ") != null))
            t.report("wrong pattern trace {s} {s} {s}", .{ next, after.stdout, after.stderr });
    }

    const bad_patterns = [_][]const u8{
        "apply nasal",
        "pattern nasal\notherwise plain\nend",
        "pattern empty\nend",
        "pattern open\notherwise plain",
        "pattern recursive\napply recursive\nend",
        "pattern outer\napply nasal\nend",
        "pattern invalid\nwhen next $missing -> plain\nend",
        "pattern invalid\non p\notherwise plain\nend\nend",
    };
    for (bad_patterns) |replacement| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, with_pattern, "on i~", t.fmt("{s}\non i~", .{replacement})));
        const result = try t.run(&compile, .{});
        if (result.status != 1) t.report("accepted {s}", .{replacement});
    }
    var deep: []const u8 = "apply nasal";
    for (0..64) |_| deep = t.fmt("within next L\n{s}\nend", .{deep});
    const bad = [_][]const u8{
        "on i~",                               "within previous h\nend",             "when next $unknown -> plain",     "when next k next g -> plain",
        "when next p,,b -> plain",             "when after edge -> emit t/mute",     "when stress unknown -> plain",    "when phone-index under-64 -> plain",
        "when syllable-size under-0 -> plain", "when next L -> emit L=missing",      "when next L -> link missing",     "when next L -> emit t t t t",
        "when next !p -> link-next",           "when next $nasal-coda -> link-next", "when next p,p -> link-next",      "when next edge -> link-next",
        "when next k, -> link-next",           "when previous m -> link-next",       "when next k next g -> link-next", "when next p,,g -> link-next",
        "otherwise link-next",                 "otherwise plain",                    "end",                             "pattern misplaced\notherwise plain\nend",
        "apply missing",                       "otherwise plain\napply nasal",       deep,
    };
    for (bad) |replacement| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, with_pattern, exception, replacement));
        const result = try t.run(&compile, .{});
        if (result.status != 1) t.report("accepted {s}", .{replacement});
    }
    t.finish("checked {d} segment contexts, one spelling edit and {d} refusals", .{ probes.len, bad.len + bad_patterns.len });
}
