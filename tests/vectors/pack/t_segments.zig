//! Exercise the rule compiler, its counterexample and the saved-pack inspector.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_segments");
    const datac = t.program("host/clarus-datac");
    const phones = "lang/jajp/data/phones.tsv";
    const mouth = "lang/jajp/data/mouth.tsv";
    const rules = "lang/jajp/data/realise.rules";
    const model = "lang/jajp/data/realise.clm";
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const edit = t.fmt("{s}/example.rules", .{t.tmp});
    const original = try t.read(rules);
    const check = try t.run(&.{ datac, "--check", rules, phones, model, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "matching contexts") == null)
        t.report("comparison failed {s}", .{check.stderr});

    const build = try t.run(&.{ datac, "-o", pack, phones, mouth, rules }, .{});
    if (build.status != 0) t.report("compiling the standalone program failed {s}", .{build.stderr});
    const explain = try t.run(&.{ datac, "--explain", "segments/seg", "--pack", pack, "phone=a", "previous=h" }, .{});
    if (explain.status != 0 or std.mem.find(u8, explain.stdout, "sound a  source none  onset aspirate") == null)
        t.report("unexpected explanation {s} {s}", .{ explain.stdout, explain.stderr });

    const bad = [_]struct { from: []const u8, to: []const u8, message: []const u8 }{
        .{ .from = "spell Q f", .to = "spell Q nonexistent", .message = "unencodable sound" },
        .{ .from = "spell Q f", .to = "spell a a", .message = "duplicate spelling" },
        .{ .from = "spell Q f", .to = "", .message = "missing spelling" },
        .{ .from = "otherwise plain", .to = "", .message = "final otherwise" },
        .{ .from = "previous h", .to = "phone h", .message = "repeated context field" },
        .{ .from = "previous h", .to = "previous $missing", .message = "undefined group" },
        .{ .from = "-> aspirate", .to = "-> glottal", .message = "differs at phone" },
    };
    for (bad) |case| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, original, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", edit, phones, model, mouth }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, case.message) == null)
            t.report("expected '{s}', got {s}", .{ case.message, r.stderr });
    }
    t.finish("checked standalone compilation, inspection, equivalence and {d} refusals", .{bad.len});
}
