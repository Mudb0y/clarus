//! Shared pitch target decisions, named conditions and the word-edge cut.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_counts");
    const datac = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/counts.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/zhcn/data/";
    const model = [_][]const u8{
        dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "pitch.layout", "tests/expected/zhcn/pitch.expected",
    };
    const source = try t.read(dir ++ "counts.rules");
    try t.write(edit, source);
    const check = [_][]const u8{ datac, "--check", edit } ++ model;
    const compile = [_][]const u8{ datac, "-o", pack, edit } ++ model;
    const clean = try t.run(&check, .{});
    if (clean.status != 0 or std.mem.count(u8, clean.stdout, "diagnostic entries") != 5)
        t.report("count comparison failed {s} {s}", .{ clean.stdout, clean.stderr });
    const build = try t.run(&compile, .{});
    if (build.status != 0) t.report("count build failed {s}", .{build.stderr});
    const cases = [_]struct { []const u8, []const u8 }{
        .{ "-1", "3  (entry 3 of 22)" },
        .{ "65534", "3  (entry 3 of 22)" },
        .{ "65535", "2  (entry 4 of 22)" },
        .{ "65536", "2  (entry 4 of 22)" },
    };
    for (cases) |case| {
        const input = [_][]const u8{
            "tone=3", "tone_next=3", "syl_from_end=0", "coda_cls=5", "nuc_dur=50", t.fmt("tone_prev={s}", .{case[0]}),
        };
        const explain = [_][]const u8{ datac, "--explain", "pitch/count-o" };
        const from_pack = try t.run(&(explain ++ [_][]const u8{ "--pack", pack } ++ input), .{});
        const from_source = try t.run(&(explain ++ model ++ [_][]const u8{edit} ++ input), .{});
        for ([_]@TypeOf(from_pack){ from_pack, from_source }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, case[1]) == null or std.mem.find(u8, r.stdout, "pitch targets") == null)
                t.report("wrong tone boundary {s} {s} {s}", .{ case[0], r.stdout, r.stderr });
        }
    }

    const clause = "when tone=2..3 -> 3";
    const pos = std.mem.find(u8, source, clause) orelse return error.MissingClause;
    const line = 1 + std.mem.countScalar(u8, source[0..pos], '\n');
    const location = t.fmt("edit.rules:{d}", .{line});
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, clause, "when tone=2..3 -> 8"));
    const diff = try t.run(&check, .{});
    if (diff.status != 1 or std.mem.count(u8, diff.stderr, location) != 2 or std.mem.count(u8, diff.stderr, "tone=2") != 2)
        t.report("expected both final roles to differ {s}", .{diff.stderr});
    for ([_][]const u8{ "pitch/count-l", "pitch/count-nl" }) |role| {
        const r = try t.run(&([_][]const u8{ datac, "--explain", role, edit, "tone=3" } ++ model), .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, location) == null or std.mem.find(u8, r.stdout, "8 pitch targets") == null)
            t.report("shared {s} lost its source {s} {s}", .{ role, r.stdout, r.stderr });
    }

    const ending = "final nuclear-final\n" ++ clause;
    const reuse =
        \\classes sonorants glide,liquid,nasal
        \\levels low 0,1
        \\pattern ending
        \\  when onset-class=$sonorants word-accent=$low -> 7
        \\end
        \\final nuclear-final
        \\apply ending
        \\when tone=2..3 -> 3
    ;
    try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, ending, reuse));
    const named = try t.run(&([_][]const u8{ datac, "--explain", "pitch/count-l", edit, "onset_cls=3", "w_accent=1" } ++ model), .{});
    if (named.status != 0 or std.mem.find(u8, named.stdout, "7 pitch targets") == null)
        t.report("named pitch conditions failed {s} {s}", .{ named.stdout, named.stderr });

    const bad = [_][]const u8{
        "unknown",                              "final final",                         "final\nwhen tone=3..2 -> 2",                        "final\nwhen tone=3 -> 9",
        "final\nwhen tone=2ms -> 2",            "final\nwhen nucleus-duration=9 -> 1", "final\nwhen tone=2 -> -1",                          "final\nwhen word-accent=bogus -> 1",
        "final\nwhen coda-class=$unknown -> 1", "final\napply unknown",                "classes c liquid\nfinal\nwhen word-accent=$c -> 1", "levels l 0,1\nfinal\nwhen onset-class=$l -> 1",
        "pattern p\napply p\nend\nfinal",       "final\nwithin tone=3",                "final\nwhen tone=3 -> 2 3",
    };
    for (bad) |replacement| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, source, ending, replacement));
        const result = try t.run(&compile, .{});
        if (result.status != 1) t.report("accepted {s}", .{replacement});
    }
    t.finish("checked shared count edits, tone boundaries, named conditions and {d} refusals", .{bad.len});
}
