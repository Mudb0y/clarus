//! One diagnostic entry can acquire two answers after an edit.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_fuse");
    const dc = t.program("host/clarus-datac");
    const dir = "lang/frca/data/";
    const pack = t.fmt("{s}/fused.pack", .{t.tmp});
    const edit = t.fmt("{s}/timing.rules", .{t.tmp});
    const inputs = [_][]const u8{
        dir ++ "phones.tsv",     dir ++ "phones-features.tsv", dir ++ "groups.rules",     dir ++ "mouth.tsv",
        dir ++ "codes-core.tsv", dir ++ "codes.tsv",           dir ++ "transition.rules", dir ++ "consonant.rules",
        dir ++ "nucleus.rules",  edit,
    };
    const original = try t.read(dir ++ "timing.rules");
    const queries =
        \\lead.target v_head=63 snd_prev=38 p_type=8 snd_next=0
        \\lead.target v_head=64 snd_prev=38 p_type=8 snd_next=0
        \\lead.target v_head=65 snd_prev=38 p_type=8 snd_next=0
        \\
    ;
    const trigger = "when after=w phrase-type=wh-question before=pause -> on";
    const threshold = "transition-target\n  within head-size=at-least-65";
    const cases = [_]struct { []const u8, []const u8, []const u8 }{
        .{ original, "9 fused rule maps", "= 0 @6\n= 0 @6\n= 1 @8\n" },
        // A changed but uniform answer still fuses.
        .{ try std.mem.replaceOwned(u8, t.arena, original, trigger, "when after=w phrase-type=wh-question before=pause -> off"), "9 fused rule maps", "= 0 @6\n= 0 @6\n= 0 @8\n" },
        // Lowering the threshold splits entry 6. Only this output falls back.
        .{ try std.mem.replaceOwned(u8, t.arena, original, threshold, "transition-target\n  within head-size=at-least-64"), "8 fused rule maps", "= 0 @6\n= 1 @6\n= 1 @8\n" },
    };
    for (cases, 0..) |case, i| {
        const source, const maps, const expected = case;
        try t.write(edit, source);
        const build = try t.run(&([_][]const u8{ dc, "--fuse-rules", "-o", pack, dir ++ "timing.layout" } ++ inputs), .{});
        if (build.status != 0) t.report("could not compile case {d} {s}", .{ i, build.stderr });
        const audit = try t.run(&.{ dc, "--audit-rules", pack }, .{});
        if (audit.status != 0 or std.mem.find(u8, audit.stdout, maps) == null or
            std.mem.find(u8, audit.stdout, "16 rule outputs, 0 reference tree outputs") == null or
            std.mem.find(u8, audit.stdout, "fused rule maps using ordered rows") == null or
            std.mem.find(u8, audit.stdout, if (i == 2) "32489 row guards" else "32505 row guards") == null or
            std.mem.find(u8, audit.stdout, "instruction bytes (largest nucleus,") == null)
            t.report("unexpected audit for case {d} {s} {s}", .{ i, audit.stdout, audit.stderr });
        const eval = try t.run(&.{ dc, "--eval", "timing", "--pack", pack }, .{ .stdin = queries });
        if (eval.status != 0 or !std.mem.eql(u8, eval.stdout, expected))
            t.report("lost answer or entry for case {d} {s} {s}", .{ i, eval.stdout, eval.stderr });
        const preview = try t.run(&([_][]const u8{ dc, "--eval", "timing", "--preview", dir ++ "timing.layout" } ++ inputs), .{ .stdin = queries });
        if (preview.status != 0 or !std.mem.eql(u8, preview.stdout, expected))
            t.report("wrong preview for case {d} {s} {s}", .{ i, preview.stdout, preview.stderr });
        if (i < 2) {
            const explain = try t.run(&.{ dc, "--explain", "timing/lead.target", "v_head=65", "snd_prev=38", "p_type=8", "snd_next=0", "--pack", pack }, .{});
            if (explain.status != 0 or std.mem.find(u8, explain.stdout, if (i == 0) "row 8 = 1" else "row 8 = 0") == null)
                t.report("lost winning row for case {d} {s} {s}", .{ i, explain.stdout, explain.stderr });
        }
        const check = try t.run(&([_][]const u8{ dc, "--fuse-rules", "--check", "--against", pack, dir ++ "timing.layout", "tests/expected/frca/timing.expected" } ++ inputs), .{});
        if ((i == 0 and check.status != 0) or (i != 0 and (check.status != 1 or
            std.mem.find(u8, check.stderr, "differs from timing model") == null)))
            t.report("incorrect reference result for case {d} {s}", .{ i, check.stderr });
    }

    const raw = try t.run(&.{ dc, "--fuse-rules", "-o", pack, dir ++ "phones.tsv", dir ++ "mouth.tsv", dir ++ "timing.layout", "tests/expected/frca/timing.expected" }, .{});
    if (raw.status != 0) t.report("cannot compile reference {s}", .{raw.stderr});
    const audit = try t.run(&.{ dc, "--audit-rules", pack }, .{});
    if (audit.status != 1 or std.mem.find(u8, audit.stderr, "model/timing/lead.target uses test answers") == null)
        t.report("unbound reference passed the audit {s} {s}", .{ audit.stdout, audit.stderr });
    t.finish("checked fusion, a uniform edit, a split entry and the reference audit", .{});
}
