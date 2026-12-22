//! Check recovered nucleus reductions, old diagnostic IDs and editable conditions.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_nucleus");
    const datac = t.program("host/clarus-datac");
    const en = "lang/enus/data/";
    const phones = en ++ "phones.tsv";
    const mouth = en ++ "mouth.tsv";
    const layout = en ++ "timing.layout";
    const sheet = "tests/expected/enus/timing.expected";
    const rules = en ++ "timing.rules";
    const scale = "timing/nucleus.scale2";
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const edit = t.fmt("{s}/example.rules", .{t.tmp});
    const original = try t.read(rules);

    const check = try t.run(&.{ datac, "--check", rules, en ++ "codes-core.tsv", en ++ "codes.tsv", phones, layout, sheet, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "120 regions, 5 diagnostic entries") == null)
        t.report("comparison failed {s} {s}", .{ check.stdout, check.stderr });
    const trace = try t.run(&.{ datac, "--explain", scale, rules, en ++ "codes-core.tsv", en ++ "codes.tsv", phones, layout, sheet, mouth, "snd_prev=p", "same_syl_prev=1", "seg_in_syl=1" }, .{});
    for ([_][]const u8{ "90  (entry 1 of 5", "timing.rules:", "in k p t", "diagnostic only" }) |message| {
        if (trace.status != 0 or std.mem.find(u8, trace.stdout, message) == null)
            t.report("expected '{s}', got {s} {s}", .{ message, trace.stdout, trace.stderr });
    }

    // One audible condition covers p, t and k. Two different misses
    // must keep reporting the entry IDs from the original measurements.
    const build = try t.run(&.{ datac, "-o", pack, en ++ "codes-core.tsv", en ++ "codes.tsv", phones, mouth, rules, layout, sheet }, .{});
    if (build.status != 0) t.report("compiling the program failed {s}", .{build.stderr});
    const probes = [_]struct { prev: u8, same: u8, index: u8, message: []const u8 }{
        .{ .prev = 27, .same = 0, .index = 1, .message = "100  (entry 0 of 5" },
        .{ .prev = 27, .same = 1, .index = 1, .message = "90  (entry 1 of 5" },
        .{ .prev = 27, .same = 1, .index = 2, .message = "100  (entry 2 of 5" },
        .{ .prev = 15, .same = 1, .index = 1, .message = "100  (entry 3 of 5" },
        .{ .prev = 1, .same = 1, .index = 1, .message = "100  (entry 4 of 5" },
    };
    for (probes) |case| {
        const prev = t.fmt("snd_prev={d}", .{case.prev});
        const same = t.fmt("same_syl_prev={d}", .{case.same});
        const index = t.fmt("seg_in_syl={d}", .{case.index});
        const r = try t.run(&.{ datac, "--explain", scale, "--pack", pack, prev, same, index }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case.message) == null)
            t.report("expected '{s}', got {s} {s}", .{ case.message, r.stdout, r.stderr });
    }

    // Both a changed reduction and an edited predictor must be usable.
    // The reference comparison identifies the diverging context.
    const edits = [_]struct { from: []const u8, to: []const u8, message: []const u8 }{
        .{ .from = "90% same", .to = "87% same", .message = "matched, return 87" },
        .{ .from = "p t k", .to = "p t", .message = "otherwise, return 100" },
        .{ .from = "index-below 2", .to = "index-below 1", .message = "otherwise, return 100" },
    };
    for (edits) |case| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, original, case.from, case.to));
        const r = try t.run(&.{ datac, "--explain", scale, en ++ "codes-core.tsv", en ++ "codes.tsv", phones, mouth, edit, layout, sheet, "snd_prev=k", "same_syl_prev=1", "seg_in_syl=1" }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case.message) == null)
            t.report("edited rule failed {s} {s}", .{ r.stdout, r.stderr });
        const diff = try t.run(&.{ datac, "--check", edit, en ++ "codes-core.tsv", en ++ "codes.tsv", phones, layout, sheet, mouth }, .{});
        if (diff.status != 1 or std.mem.find(u8, diff.stderr, "nucleus.scale2 differs") == null or
            std.mem.find(u8, diff.stderr, "snd_prev=") == null)
            t.report("missing counterexample {s}", .{diff.stderr});
    }

    const bad = [_]struct { from: []const u8, to: []const u8, message: []const u8 }{
        .{ .from = "90%", .to = "256%", .message = "nucleus percentage" },
        .{ .from = "90%", .to = "90", .message = "expected scale-nucleus" },
        .{ .from = "p t k", .to = "p t unknown", .message = "unknown preceding sound" },
        .{ .from = "p t k", .to = "p t p", .message = "repeated preceding sound" },
        .{ .from = "carry before", .to = "carry up", .message = "unknown stress carry" },
        .{ .from = "carry before", .to = "accent weak", .message = "repeated nucleus condition" },
        .{ .from = "index-below 2", .to = "index-below 0", .message = "invalid nucleus condition" },
        .{ .from = "scale-nucleus 2", .to = "scale-nucleus 1", .message = "repeated nucleus stage" },
        .{ .from = "scale-nucleus 2", .to = "scale-nucleus 4", .message = "expected a small duration percentage" },
    };
    for (bad) |case| {
        try t.write(edit, try std.mem.replaceOwned(u8, t.arena, original, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", edit, en ++ "codes-core.tsv", en ++ "codes.tsv", phones, layout, sheet, mouth }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, case.message) == null)
            t.report("expected '{s}', got {s}", .{ case.message, r.stderr });
    }
    t.finish("checked sequential factors, all five entries, edited rules and {d} refusals", .{bad.len});
}
