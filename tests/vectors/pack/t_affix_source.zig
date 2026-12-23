//! English affix order, relative sound offsets and inflection actions.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_affix_source");
    const compiler = t.program("host/gen_affixes");
    const file = t.fmt("{s}/affixes.rules", .{t.tmp});
    const start = "# comment\r\n[clitics]\r\n's 1 keep join +possessive =\r\n[suffixes]\n";
    const end = "\n[prefixes]\nre 2 combine 2ri =";
    try t.write(file, start ++ "tion 3 pre split 0SXn 0Sxn # dialect\ns 2 keep join +plural =" ++ end);
    const first = try t.run(&.{ compiler, file }, .{});
    if (first.status != 0) t.report("valid affixes rejected {s}", .{first.stderr});
    for ([_][]const u8{
        "en_clitic_count = 1, en_ending_count = 3, en_prefix_count = 1",
        "{ 0, 2, 0, 1, 0, 2, 0 }",
        "{ 3, 4, 9, 3, 2, 0, 1 }",
        "{ 17, 1, 0, 2, 0, 1, 0 }",
        "{ 19, 2, 0, 2, 1, 0, 0 }",
        "39, 115, 0, 116, 105, 111, 110, 48, 83, 88, 110, 0, 48, 83, 120, 110,",
        "0, 115, 0, 114, 101, 50, 114, 105, 0,",
    }) |fragment| {
        if (std.mem.find(u8, first.stdout, fragment) == null)
            t.report("missing {s} in {s}", .{ fragment, first.stdout });
    }

    for ([_][]const u8{
        "", // No suffixes.
        "s 0 keep join +plural =",
        "s 1 keep join +plural = extra",
        "s 1 keep join +unknown =",
        "s 1 keep join +plural 0z",
        "s 1 keep split +plural =",
        "'s 1 keep join 0s =", // Repeats a clitic.
        "S 1 keep join +plural =",
        "s 1 plain join 0s =",
        "s 1 keep break 0s =",
        "s 1 keep join 3s =",
        "s 1 keep join 0s 0",
        "s 1 keep join 0s =\x00",
        "[prefixes]",
    }) |bad| {
        try t.write(file, t.fmt("{s}{s}{s}", .{ start, bad, end }));
        const result = try t.run(&.{ compiler, file }, .{});
        if (result.status != 1 or std.mem.find(u8, result.stderr, file) == null)
            t.report("expected a diagnostic for {s}", .{bad});
    }
    t.finish("checked affix actions, offsets and invalid edits", .{});
}
