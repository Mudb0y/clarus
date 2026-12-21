//! Compare every historical spelling and ambiguity tag before testing edits.
const std = @import("std");
const harness = @import("harness");

const header =
    \\#: clarus-data 1
    \\#: kind verbs
    \\#: lang -
    \\#: origin authored
    \\#: source Original spelling tests for English word classes
    \\@pattern regular - s ed ing
    \\@pattern final-y y ies ied ying
    \\
;

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_verbs");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/verbs.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const source = "lang/en/verbs.rules";
    const original = try t.run(&.{ dc, "-o", pack, source }, .{});
    if (!original.ok()) t.report("verb source refused {s}", .{original.stderr});
    const dump = try t.run(&.{ dc, "--dump", pack, "--as", "table:verbs" }, .{});
    // Both text-func-verbs.tsv bodies at 74a9578, excluding their comment lines.
    const expected = "ec979e2649884eb1d0819ff38d23a236efff925837c091f810df28f86d960c67";
    if (!dump.ok() or !std.mem.eql(u8, &harness.sha256Hex(dump.stdout), expected))
        t.report("unexpected spelling or class in table/verbs {s}", .{dump.stderr});

    try t.write(edit, header ++ "study final-y noun=base,third\nwalk regular noun=ing\nran only\n");
    const build = try t.run(&.{ dc, "-o", pack, edit }, .{});
    if (!build.ok()) t.report("edit refused {s}", .{build.stderr});
    const expanded = try t.run(&.{ dc, "--dump", pack, "--as", "table:verbs" }, .{});
    const rows = "ran\tverb\nstudied\tverb\nstudies\tverb-noun\nstudy\tverb-noun\nstudying\tverb\n" ++
        "walk\tverb\nwalked\tverb\nwalking\tverb-noun\nwalks\tverb\n";
    if (!expanded.ok() or !std.mem.eql(u8, expanded.stdout, rows))
        t.report("unexpected expansion {s} {s}", .{ expanded.stdout, expanded.stderr });

    for ([_][]const u8{
        "",
        "@pattern regular - es ed ing",
        "@pattern only - a b c",
        "@pattern repeat - a b a",
        "x missing",
        "test final-y",
        "test regular noun=base,base",
        "test regular noun=third,",
        "test regular noun=present",
        "test regular noun=",
        "test only noun=third",
        "test regular\ntests only noun=base",
        "test only\ntest only",
        "Test only",
        "test only noun=base extra",
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa regular",
        "@pattern drop a - b c\na drop",
    }) |bad| {
        try t.write(edit, t.fmt("{s}{s}\n", .{ header, bad }));
        const result = try t.run(&.{ dc, "-o", pack, edit }, .{});
        if (result.status != 1 or std.mem.find(u8, result.stderr, edit) == null)
            t.report("expected an error for {s} {s}", .{ bad, result.stderr });
    }
    t.finish("checked English spelling families, individual forms, ambiguity and invalid edits", .{});
}
