//! Test paired tracks, diagnostics, deliberate edits and invalid voice rules.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_adjustments");
    const datac = t.program("host/clarus-datac");
    const prefix = "lang/dede/data/";
    const phones = prefix ++ "phones.tsv";
    const mouth = prefix ++ "mouth.tsv";
    const model = prefix ++ "targets.clm";
    const rules = prefix ++ "targets.rules";
    const source = try t.read(rules);
    const file = t.fmt("{s}/example.rules", .{t.tmp});
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const check = try t.run(&.{ datac, "--check", rules, model, phones, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "FNZ.voice matches in 3 regions, 3 diagnostic entries") == null)
        t.report("paired rules {s} {s}", .{ check.stdout, check.stderr });
    const trace = try t.run(&.{ datac, "--explain", "targets/FNZ.voice", phones, model, mouth, rules, "snd=m", "v_class=1" }, .{});
    if (trace.status != 0 or std.mem.find(u8, trace.stdout, "record 2 100 0  (entry 1 of 3)") == null or
        std.mem.find(u8, trace.stdout, "targets.rules:") == null or std.mem.find(u8, trace.stdout, "rule 1") == null)
        t.report("missing source line or diagnostic {s} {s}", .{ trace.stdout, trace.stderr });
    const inputs = "FNP.voice snd=m v_class=1\nFNZ.voice snd=m v_class=1\nFNZ.voice snd=n v_class=0\nFNZ.voice snd=p v_class=3\n";
    const before = try t.run(&.{ datac, "--eval", "targets", phones, mouth, model }, .{ .stdin = inputs });
    const after = try t.run(&.{ datac, "--eval", "targets", phones, mouth, model, rules }, .{ .stdin = inputs });
    if (before.status != 0 or after.status != 0 or before.stdout.len == 0 or !std.mem.eql(u8, before.stdout, after.stdout))
        t.report("voice records changed {s} {s}", .{ before.stderr, after.stderr });

    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "+50Hz*2", "-37Hz*2"));
    const edit = try t.run(&.{ datac, "-o", pack, phones, mouth, file, model }, .{});
    if (edit.status != 0) t.report("editing program {s}", .{edit.stderr});
    const changed = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{ .stdin = inputs });
    const want = "= 2 -37 0 2 -37 0 @1\n= 2 100 0 @1\n= 0 0 0 @0\n= 0 0 0 0 0 0 @2\n";
    if (changed.status != 0 or !std.mem.eql(u8, changed.stdout, want))
        t.report("edited results {s} {s}", .{ changed.stdout, changed.stderr });
    // The tracheal pair normally shares one program. Changing just the
    // pole must keep both the zero's original value and the timing.
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "FTP=500Hz", "FTP=425Hz"));
    const split = try t.run(&.{ datac, "-o", pack, phones, mouth, file, model }, .{});
    if (split.status != 0) t.report("editing held level {s}", .{split.stderr});
    for ([_][]const u8{ "FTP", "FTZ" }, [_][]const u8{ "425", "500" }) |track, level| {
        const name = t.fmt("targets/{s}", .{track});
        const held = try t.run(&.{ datac, "--explain", name, "--pack", pack, "snd=0", "ju_before=2", "ju_after=2" }, .{});
        const effect = t.fmt("hold {s} at {s} Hz from transition-end to release", .{ track, level });
        if (held.status != 0 or std.mem.find(u8, held.stdout, effect) == null)
            t.report("held level {s} {s}", .{ held.stdout, held.stderr });
    }
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "transition-end..release FTP=", "start..release FTP="));
    const span = try t.run(&.{ datac, "--explain", "targets/FTP", phones, mouth, file, model, "snd=0", "ju_before=2", "ju_after=2" }, .{});
    if (span.status != 0 or std.mem.find(u8, span.stdout, "500 Hz from start to release") == null)
        t.report("edited span {s} {s}", .{ span.stdout, span.stderr });
    // In British English the same written reduction covers two classes.
    // Edit its magnitude, then verify both emitted records and entry IDs.
    const gb = "lang/engb/data/";
    const bands = try t.read(gb ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, bands, "narrow(30Hz)", "narrow(27Hz)"));
    const compile = try t.run(&.{ datac, "-o", pack, gb ++ "phones.tsv", gb ++ "mouth.tsv", gb ++ "targets.clm", file }, .{});
    if (compile.status != 0) t.report("editing width {s}", .{compile.stderr});
    const widths = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "B1.voice snd=G v_class=1\nB1.voice snd=G v_class=2\nB1.voice snd=G v_class=3\n",
    });
    if (widths.status != 0 or !std.mem.eql(u8, widths.stdout, "= 18 -27 0 18 -27 0 @6\n= 18 -18 0 18 -18 0 @7\n= 18 -18 0 18 -18 0 @7\n"))
        t.report("edited bandwidths {s} {s}", .{ widths.stdout, widths.stderr });
    const describe = try t.run(&.{ datac, "--explain", "targets/B1.voice", "--pack", pack, "--symbols", "snd=G", "v_class=2" }, .{});
    if (describe.status != 0 or std.mem.find(u8, describe.stdout, "set B1 to idle -18 Hz at both endpoints") == null)
        t.report("bandwidth explanation {s} {s}", .{ describe.stdout, describe.stderr });
    const reject = try t.run(&.{ datac, "--check", gb ++ "phones.tsv", gb ++ "mouth.tsv", gb ++ "targets.clm", file }, .{});
    if (reject.status != 1 or std.mem.find(u8, reject.stderr, "B1.voice differs from targets model") == null or
        std.mem.find(u8, reject.stderr, "v_class=") == null)
        t.report("undetected width edit {s} {s}", .{ reject.stdout, reject.stderr });
    const bad = [_]struct { from: []const u8, to: []const u8 }{
        .{ .from = "narrow(30Hz)*2", .to = "narrow(29Hz)*2" },
        .{ .from = "narrow(30Hz)*2", .to = "narrow(0Hz)*2" },
        .{ .from = "narrow(30Hz)*2", .to = "narrow(32769Hz)*2" },
        .{ .from = "narrow(30Hz)*2", .to = "idle-20Hz*2" },
        .{ .from = "sound=nasals", .to = "sound=m,n,m" },
        .{ .from = "sound=nasals", .to = "sound=n," },
        .{ .from = "sound=nasals", .to = "sound=unlisted,unlisted" },
        .{ .from = "sound=nasals", .to = "interior=under-3" },
        .{ .from = "sound=nasals", .to = "next-class=vowel,missing" },
        .{ .from = "+50Hz*2", .to = "+49Hz*2" },
        .{ .from = "+100Hz", .to = "+100Hz*2" },
        .{ .from = "+50Hz*2", .to = "idle*2" },
        .{ .from = "+50Hz*2", .to = "+32768Hz*2" },
        .{ .from = "+50Hz*2", .to = "keep*3" },
        .{ .from = "voice=female", .to = "voice=female voice!=female" },
        .{ .from = "sound=nasals", .to = "sound=missing" },
        .{ .from = "G m n", .to = "G m m" },
        .{ .from = "adjust FNP FNZ", .to = "adjust FNP FNP" },
        .{ .from = "otherwise -> keep*2 keep*2", .to = "" },
        .{ .from = "when sound=nasals ->", .to = "when sound=nasals voice=female ->" },
        .{ .from = "hold FL=0", .to = "hold FL=0Hz" },
        .{ .from = "FTP=500Hz", .to = "FTP=400Hz" },
        .{ .from = "FTP=500Hz", .to = "FTZ=500Hz" },
        .{ .from = "FTP=500Hz", .to = "FNZ=500Hz" },
        .{ .from = "FTP=500Hz", .to = "FTP=-1Hz" },
        .{ .from = "transition-end..release", .to = "end..start" },
        .{ .from = "-> omit", .to = "-> omit FL=42" },
        .{ .from = "origin measured", .to = "origin authored" },
    };
    for (bad) |case| {
        try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, case.from, case.to));
        const r = try t.run(&.{ datac, "--check", phones, mouth, model, file }, .{});
        if (r.status != 1 or r.stderr.len == 0)
            t.report("expected refusal of '{s}', got {s} {s}", .{ case.to, r.stdout, r.stderr });
    }
    t.finish("checked voice adjustments, diagnostics, edits and {d} refusals", .{bad.len});
}
