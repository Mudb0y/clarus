//! Test symbolic target lists, units, edited packs and reference comparisons.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_pitch_rules");
    const datac = t.program("host/clarus-datac");
    const en = "lang/engb/data/";
    const ko = "lang/kokr/data/";
    const file = t.fmt("{s}/edit.rules", .{t.tmp});
    const pack = t.fmt("{s}/edit.pack", .{t.tmp});
    const original = try t.read(en ++ "pitch.rules");
    const korean = try t.read(ko ++ "pitch.rules");
    const check = try t.run(&.{ datac, "--check", en ++ "codes-core.tsv", en ++ "codes.tsv", en ++ "timing.rules", en ++ "pitch.clm", en ++ "phones.tsv", en ++ "mouth.tsv", en ++ "pitch.rules", en ++ "timing.clm" }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "6 matching pitch settings") == null or
        std.mem.find(u8, check.stdout, "8 matching duration settings") == null)
        t.report("comparison failed {s} {s}", .{ check.stdout, check.stderr });
    const list = try t.run(&.{ datac, "--explain", "pitch/law.kinds", en ++ "pitch.rules", en ++ "phones.tsv", en ++ "mouth.tsv", en ++ "pitch.clm" }, .{});
    if (list.status != 0 or std.mem.find(u8, list.stdout, "law.kinds: 21601") == null or
        std.mem.find(u8, list.stdout, "pitch.rules:") == null or
        std.mem.find(u8, list.stdout, "accent-targets opening stress-low stress-high optional-low-1 optional-stress-low ending") == null)
        t.report("missing source or wrong target list {s} {s}", .{ list.stdout, list.stderr });

    const height = try std.mem.replaceOwned(u8, t.arena, original, "50%", "-5%");
    const order = try std.mem.replaceOwned(u8, t.arena, height, "backward", "forward");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, order, "stress-low stress-high", "stress-high"));
    const edit = try t.run(&.{ datac, "-o", pack, en ++ "phones.tsv", en ++ "mouth.tsv", file, en ++ "pitch.clm" }, .{});
    if (edit.status != 0) t.report("compiling an edit failed {s}", .{edit.stderr});
    const cases = [_]struct { name: []const u8, value: []const u8, rule: []const u8 }{
        .{ .name = "pitch/h-o2", .value = "h-o2: -5", .rule = "ordinary-third-height -5%" },
        .{ .name = "pitch/h.next", .value = "h.next: 0", .rule = "height-order forward" },
        .{ .name = "pitch/law.kinds", .value = "law.kinds: 21569", .rule = "accent-targets opening stress-high optional-low-1 optional-stress-low ending" },
        .{ .name = "pitch/law.own", .value = "law.own: 5185", .rule = "assign-to-emitter opening stress-high optional-low-1 optional-stress-low" },
    };
    for (cases) |case| {
        const r = try t.run(&.{ datac, "--explain", case.name, "--pack", pack }, .{});
        if (r.status != 0 or std.mem.find(u8, r.stdout, case.value) == null or
            std.mem.find(u8, r.stdout, case.rule) == null or std.mem.find(u8, r.stdout, "entry 0 of 1") == null)
            t.report("bad packed explanation {s} {s}", .{ r.stdout, r.stderr });
    }

    const bad = [_]struct { from: []const u8, to: []const u8, message: []const u8, ko: bool = false }{
        .{ .from = "50%", .to = "51%", .message = "differs from pitch model" },
        .{ .from = "50%", .to = "50", .message = "invalid value" },
        .{ .from = "50%", .to = "-32768%", .message = "invalid value" },
        .{ .from = "backward", .to = "up", .message = "invalid value" },
        .{ .from = "stress-low stress-high", .to = "stress-low stress-low", .message = "invalid value" },
        .{ .from = "stress-low stress-high", .to = "low", .message = "invalid value" },
        .{ .from = "count-from accent", .to = "count-from model", .message = "differs from pitch model" },
        .{ .from = "count-from accent", .to = "height-order backward", .message = "repeated pitch setting" },
        .{ .from = "count-from accent", .to = "first-count 2", .message = "expected a fixed pitch output 'count-f'" },
        .{ .from = "origin measured", .to = "origin authored", .message = "authored" },
        .{ .from = "30 tenths-hz", .to = "3 hz", .message = "invalid value", .ko = true },
        .{ .from = "first-count 2", .to = "first-count 9", .message = "invalid value", .ko = true },
    };
    for (bad) |case| {
        const dir: []const u8 = if (case.ko) ko else en;
        try t.write(file, try std.mem.replaceOwned(u8, t.arena, if (case.ko) korean else original, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", file, t.fmt("{s}phones.tsv", .{dir}), t.fmt("{s}mouth.tsv", .{dir}), t.fmt("{s}pitch.clm", .{dir}) }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, case.message) == null)
            t.report("expected '{s}', got {s}", .{ case.message, r.stderr });
    }
    const missing = try t.run(&.{ datac, "-o", pack, en ++ "phones.tsv", en ++ "mouth.tsv", en ++ "pitch.rules" }, .{});
    if (missing.status != 1 or std.mem.find(u8, missing.stderr, "pitch settings need a pitch model") == null)
        t.report("expected missing model diagnostic, got {s}", .{missing.stderr});
    t.finish("checked symbolic pitch targets, edited packs and {d} refusals", .{bad.len + 1});
}
