//! How a shared contour edit reaches the original time-form evaluator.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_placement");
    const datac = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/placement.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/zhcn/data/";
    const model = [_][]const u8{
        dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "pitch.layout", "tests/expected/zhcn/pitch.expected",
    };
    const source = try t.read(dir ++ "placement.rules");
    const clause = "\n  when next-class=$vowels -> 50% $link";
    const pos = std.mem.find(u8, source, clause) orelse return error.MissingClause;
    const line = 2 + std.mem.countScalar(u8, source[0..pos], '\n');
    const location = t.fmt("edit.rules:{d}", .{line});
    const check = [_][]const u8{ datac, "--check", edit } ++ model;
    const compile = [_][]const u8{ datac, "-o", pack, edit } ++ model;
    try t.write(edit, source);
    const clean = try t.run(&check, .{});
    if (clean.status != 0 or std.mem.count(u8, clean.stdout, "diagnostic entries") != 15)
        t.report("placement comparison failed {s} {s}", .{ clean.stdout, clean.stderr });

    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, clause, "\n  when next-class=$vowels -> 51% $link -7ms"));
    const diff = try t.run(&check, .{});
    if (diff.status != 1 or std.mem.count(u8, diff.stderr, location) != 3 or std.mem.count(u8, diff.stderr, "next_cls=1") != 3)
        t.report("expected three roles to change {s}", .{diff.stderr});
    const build = try t.run(&compile, .{});
    if (build.status != 0) t.report("edited placement build failed {s}", .{build.stderr});
    for ([_][]const u8{ "pitch/t-o2", "pitch/t-f2", "pitch/t-n2" }) |role| {
        const explain = [_][]const u8{ datac, "--explain", role, "next_cls=1", "coda_cls=0" };
        const before = try t.run(&(explain ++ model ++ [_][]const u8{dir ++ "placement.rules"}), .{});
        const after = try t.run(&(explain ++ model ++ [_][]const u8{edit}), .{});
        const from_pack = try t.run(&(explain ++ [_][]const u8{ "--pack", pack }), .{});
        if (before.status != 0 or std.mem.find(u8, before.stdout, "place 50% syllable-end..following-lead\n") == null or
            std.mem.find(u8, before.stdout, "entry 1 of") == null)
            t.report("unexpected original placement {s} {s}", .{ before.stdout, before.stderr });
        if (std.mem.find(u8, after.stdout, location) == null)
            t.report("lost the shared source line {s}", .{after.stdout});
        for ([_]@TypeOf(after){ after, from_pack }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, "place 51% syllable-end..following-lead -7ms") == null or
                std.mem.find(u8, r.stdout, "entry 1 of") == null)
                t.report("wrong edited placement {s} {s} {s}", .{ role, r.stdout, r.stderr });
        }
    }

    const header = source[0 .. std.mem.find(u8, source, "\n\n").? + 2];
    const valid =
        \\span glide before start..release
        \\ordinary.3 first.3
        \\when next-tone=at-least-32770 -> 7% $glide
        \\when targets=2..3 -> first lead-end +4ms
        \\otherwise -> syllable-end
    ;
    try t.write(edit, t.fmt("{s}{s}\n", .{ header, valid }));
    const probe = [_][]const u8{ datac, "--explain", "pitch/t-o2", edit, "item_count=2" } ++ model;
    for ([_]struct { []const u8, []const u8 }{
        .{ "tone_next=32769", "place first lead-end +4ms" },
        .{ "tone_next=32770", "place before 7% start..release" },
    }) |case| {
        const r = try t.run(&(probe ++ [_][]const u8{case[0]}), .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case[1]) == null)
            t.report("wrong segment at {s} {s} {s}", .{ case[0], r.stdout, r.stderr });
    }

    const bad = [_][]const u8{
        "ordinary.0\notherwise -> start",                 "ordinary.5\notherwise -> start",                               "ordinary.2 ordinary.2\notherwise -> start",
        "first.1\notherwise -> before",                   "first.1\notherwise -> 1% start",                               "first.1\notherwise -> 50% start..start",
        "first.1\notherwise -> 0% start..end",            "first.1\notherwise -> 100% start..end",                        "first.1\notherwise -> end +5",
        "first.1\notherwise -> end -2147483649ms",        "first.1\notherwise -> start..end",                             "first.1\notherwise -> 5% $unknown",
        "span a end..junk\nfirst.1\notherwise -> end",    "span a start..end\nfirst.1\notherwise -> before 1% $a",        "span a start..end\nspan a start..release\nfirst.1\notherwise -> end",
        "first.1\notherwise -> 1% start..end +1ms extra", "first.1\nwhen targets=under-65536 -> start\notherwise -> end", "first.1\nwhen targets=3 -> end",
    };
    for (bad) |replacement| {
        try t.write(edit, t.fmt("{s}{s}\n", .{ header, replacement }));
        const r = try t.run(&compile, .{});
        if (r.status != 1) t.report("accepted {s}", .{replacement});
    }
    t.finish("checked shared placements, bases, signed offsets, large tone cut and {d} refusals", .{bad.len});
}
