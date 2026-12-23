//! Test paired tracks, diagnostics, deliberate edits and invalid voice rules.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_adjustments");
    const datac = t.program("host/clarus-datac");
    const prefix = "lang/dede/data/";
    const phones = prefix ++ "phones.tsv";
    const features = prefix ++ "phones-features.tsv";
    const groups = prefix ++ "groups.rules";
    const mouth = prefix ++ "mouth.tsv";
    const layout = prefix ++ "targets.layout";
    const sheet = "tests/expected/dede/targets.expected";
    const rules = prefix ++ "targets.rules";
    const source = try t.read(rules);
    const file = t.fmt("{s}/example.rules", .{t.tmp});
    const pack = t.fmt("{s}/language.pack", .{t.tmp});
    const check = try t.run(&.{ datac, "--check", rules, layout, sheet, phones, features, groups, mouth }, .{});
    if (check.status != 0 or std.mem.find(u8, check.stdout, "FNZ.voice matches in 3 regions, 3 diagnostic entries") == null)
        t.report("paired rules {s} {s}", .{ check.stdout, check.stderr });
    const trace = try t.run(&.{ datac, "--explain", "targets/FNZ.voice", phones, features, groups, layout, sheet, mouth, rules, "snd=m", "v_class=1" }, .{});
    if (trace.status != 0 or std.mem.find(u8, trace.stdout, "record 2 100 0  (entry 1 of 3)") == null or
        std.mem.find(u8, trace.stdout, "targets.rules:") == null or std.mem.find(u8, trace.stdout, "rule 1") == null)
        t.report("missing source line or diagnostic {s} {s}", .{ trace.stdout, trace.stderr });
    // Each alternative gets its own conjunction and the same two track
    // actions. All three still precede the general nasal rule below.
    const alternatives = "when sound=m voice=female or sound=n voice=female or sound=G voice=female";
    const original = "when sound=nasals voice=female";
    const start = std.mem.find(u8, source, original) orelse return error.MissingPattern;
    const line = t.fmt("{s}:{d})", .{ file, 1 + std.mem.countScalar(u8, source[0..start], '\n') });
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, original, alternatives));
    const expanded = try t.run(&.{ datac, "--check", file, layout, sheet, phones, features, groups, mouth }, .{});
    if (expanded.status != 0) t.report("expanded actions {s} {s}", .{ expanded.stdout, expanded.stderr });
    const third = try t.run(&.{ datac, "--explain", "targets/FNZ.voice", phones, features, groups, layout, sheet, mouth, file, "snd=G", "v_class=1" }, .{});
    if (third.status != 0 or std.mem.find(u8, third.stdout, "record 2 100 0  (entry 1 of 3)") == null or
        std.mem.find(u8, third.stdout, line) == null or std.mem.find(u8, third.stdout, "rule 3") == null)
        t.report("third alternative {s} {s}", .{ third.stdout, third.stderr });
    const inputs = "FNP.voice snd=m v_class=1\nFNZ.voice snd=m v_class=1\nFNZ.voice snd=n v_class=0\nFNZ.voice snd=p v_class=3\n";
    const before = try t.run(&.{ datac, "--eval", "targets", phones, features, groups, mouth, layout, sheet }, .{ .stdin = inputs });
    const after = try t.run(&.{ datac, "--eval", "targets", phones, features, groups, mouth, layout, sheet, rules }, .{ .stdin = inputs });
    if (before.status != 0 or after.status != 0 or before.stdout.len == 0 or !std.mem.eql(u8, before.stdout, after.stdout))
        t.report("voice records changed {s} {s}", .{ before.stderr, after.stderr });

    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "+50Hz*2", "-37Hz*2"));
    const edit = try t.run(&.{ datac, "-o", pack, phones, features, groups, mouth, file, layout, sheet }, .{});
    if (edit.status != 0) t.report("editing program {s}", .{edit.stderr});
    const changed = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{ .stdin = inputs });
    const want = "= 2 -37 0 2 -37 0 @1\n= 2 100 0 @1\n= 0 0 0 @0\n= 0 0 0 0 0 0 @2\n";
    if (changed.status != 0 or !std.mem.eql(u8, changed.stdout, want))
        t.report("edited results {s} {s}", .{ changed.stdout, changed.stderr });
    // The tracheal pair normally shares one program. Changing just the
    // pole must keep both the zero's original value and the timing.
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "FTP=500Hz", "FTP=425Hz"));
    const split = try t.run(&.{ datac, "-o", pack, phones, features, groups, mouth, file, layout, sheet }, .{});
    if (split.status != 0) t.report("editing held level {s}", .{split.stderr});
    for ([_][]const u8{ "FTP", "FTZ" }, [_][]const u8{ "425", "500" }) |track, level| {
        const name = t.fmt("targets/{s}", .{track});
        const held = try t.run(&.{ datac, "--explain", name, "--pack", pack, "snd=0", "ju_before=2", "ju_after=2" }, .{});
        const effect = t.fmt("hold {s} at {s} Hz from transition-end to release", .{ track, level });
        if (held.status != 0 or std.mem.find(u8, held.stdout, effect) == null)
            t.report("held level {s} {s}", .{ held.stdout, held.stderr });
    }
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "transition-end..release FTP=", "start..release FTP="));
    const span = try t.run(&.{ datac, "--explain", "targets/FTP", phones, features, groups, mouth, file, layout, sheet, "snd=0", "ju_before=2", "ju_after=2" }, .{});
    if (span.status != 0 or std.mem.find(u8, span.stdout, "500 Hz from start to release") == null)
        t.report("edited span {s} {s}", .{ span.stdout, span.stderr });
    // In British English the same written reduction covers two classes.
    // Edit its magnitude, then verify both emitted records and entry IDs.
    const gb = "lang/engb/data/";
    const bands = try t.read(gb ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, bands, "narrow(30Hz)", "narrow(27Hz)"));
    const compile = try t.run(&.{ datac, "-o", pack, gb ++ "phones.tsv", gb ++ "phones-features.tsv", gb ++ "groups.rules", gb ++ "mouth.tsv", gb ++ "targets.layout", "tests/expected/engb/targets.expected", file }, .{});
    if (compile.status != 0) t.report("editing width {s}", .{compile.stderr});
    const widths = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "B1.voice snd=G v_class=1\nB1.voice snd=G v_class=2\nB1.voice snd=G v_class=3\n",
    });
    if (widths.status != 0 or !std.mem.eql(u8, widths.stdout, "= 18 -27 0 18 -27 0 @6\n= 18 -18 0 18 -18 0 @7\n= 18 -18 0 18 -18 0 @7\n"))
        t.report("edited bandwidths {s} {s}", .{ widths.stdout, widths.stderr });
    const describe = try t.run(&.{ datac, "--explain", "targets/B1.voice", "--pack", pack, "--symbols", "snd=G", "v_class=2" }, .{});
    if (describe.status != 0 or std.mem.find(u8, describe.stdout, "set B1 to idle -18 Hz at both endpoints") == null)
        t.report("bandwidth explanation {s} {s}", .{ describe.stdout, describe.stderr });
    const reject = try t.run(&.{ datac, "--check", gb ++ "phones.tsv", gb ++ "phones-features.tsv", gb ++ "groups.rules", gb ++ "mouth.tsv", gb ++ "targets.layout", "tests/expected/engb/targets.expected", file }, .{});
    if (reject.status != 1 or std.mem.find(u8, reject.stderr, "B1.voice differs from targets model") == null or
        std.mem.find(u8, reject.stderr, "v_class=") == null)
        t.report("undetected width edit {s} {s}", .{ reject.stdout, reject.stderr });
    // Swap just the F5 endpoints on German s. F4 shares the conditions
    // and must retain both resets and its own diagnostic number.
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "idle*2 idle,keep", "idle*2 keep,idle"));
    const upper = try t.run(&.{ datac, "-o", pack, phones, features, groups, mouth, file, layout, sheet }, .{});
    if (upper.status != 0) t.report("editing F5 {s}", .{upper.stderr});
    const context = " snd=s snd_next=o snd_prev=edge v_class=1 v_rate8k=1 v_nf=4\n";
    const points = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "F4.voice" ++ context ++ "F5.voice" ++ context,
    });
    if (points.status != 0 or !std.mem.eql(u8, points.stdout, "= 18 0 0 18 0 0 @3\n= 0 0 0 18 0 0 @4\n"))
        t.report("edited endpoints {s} {s}", .{ points.stdout, points.stderr });
    const endpoint = try t.run(&.{ datac, "--explain", "targets/F5.voice", "--pack", pack, "--symbols", "snd=s", "snd_next=o", "v_class=1", "v_rate8k=1", "v_nf=4" }, .{});
    if (endpoint.status != 0 or std.mem.find(u8, endpoint.stdout, "F5 point 1, keep original frequency") == null or
        std.mem.find(u8, endpoint.stdout, "F5 point 2, use idle frequency") == null)
        t.report("F5 explanation {s} {s}", .{ endpoint.stdout, endpoint.stderr });

    // Both sides of the nested pause threshold, an underlying phoneme,
    // a capped reset and a handoff to the shared adjustment.
    const ja = "lang/jajp/data/";
    const short = "F4.voice snd=a v_class=1 interior=20 dur=50 snd_next=pause pause_ms=699\n";
    const long = "F4.voice snd=a v_class=1 interior=20 dur=50 snd_next=pause pause_ms=700\n";
    const pauses = try t.run(&.{ datac, "--eval", "targets", ja ++ "phones.tsv", ja ++ "phones-features.tsv", ja ++ "groups.rules", ja ++ "mouth.tsv", ja ++ "targets.layout", "tests/expected/jajp/targets.expected", ja ++ "targets.rules" }, .{ .stdin = short ++ long });
    if (pauses.status != 0 or !std.mem.eql(u8, pauses.stdout, "= 18 0 0 18 0 0 @101\n= 18 0 0 @103\n"))
        t.report("pause threshold {s} {s}", .{ pauses.stdout, pauses.stderr });
    const nested = try t.run(&.{ datac, "--explain", "targets/F4.voice", ja ++ "phones.tsv", ja ++ "phones-features.tsv", ja ++ "groups.rules", ja ++ "mouth.tsv", ja ++ "targets.layout", "tests/expected/jajp/targets.expected", ja ++ "targets.rules", "snd=a", "v_class=1", "interior=20", "dur=50", "snd_next=pause", "pause_ms=700" }, .{});
    for ([_][]const u8{ "v_class = 1 == 1", "interior = 20 >= 4", "dur = 50 < 54" }) |predicate| {
        if (nested.status != 0 or std.mem.find(u8, nested.stdout, predicate) == null)
            t.report("missing shared condition {s} in {s} {s}", .{ predicate, nested.stdout, nested.stderr });
    }
    const it = "lang/itit/data/";
    const underlying = try t.run(&.{ datac, "--eval", "targets", it ++ "phones.tsv", it ++ "phones-features.tsv", it ++ "groups.rules", it ++ "mouth.tsv", it ++ "targets.layout", "tests/expected/itit/targets.expected", it ++ "targets.rules" }, .{ .stdin = "F4.voice snd=t of=C v_class=1\n" });
    if (underlying.status != 0 or !std.mem.eql(u8, underlying.stdout, "= 18 0 0 18 0 0 @17\n"))
        t.report("underlying phoneme {s} {s}", .{ underlying.stdout, underlying.stderr });
    const us = "lang/enus/data/";
    const capped = try t.run(&.{ datac, "--explain", "targets/F5.voice", us ++ "phones.tsv", us ++ "phones-features.tsv", us ++ "groups.rules", us ++ "mouth.tsv", us ++ "targets.layout", "tests/expected/enus/targets.expected", us ++ "targets.rules", "snd=t", "v_class=1", "v_rate8k=1", "v_nf=4" }, .{});
    if (capped.status != 0 or std.mem.find(u8, capped.stdout, "F5 point 2, use capped idle without remapping") == null)
        t.report("capped idle {s} {s}", .{ capped.stdout, capped.stderr });
    const cn = "lang/zhcn/data/";
    const shared = try t.run(&.{ datac, "--explain", "targets/F4.voice", cn ++ "phones.tsv", cn ++ "phones-features.tsv", cn ++ "groups.rules", cn ++ "mouth.tsv", cn ++ "targets.layout", "tests/expected/zhcn/targets.expected", cn ++ "targets.rules", "snd=_y", "snd_prev=_i" }, .{});
    if (shared.status != 0 or std.mem.find(u8, shared.stdout, "use shared voice adjustment for F4") == null)
        t.report("shared adjustment {s} {s}", .{ shared.stdout, shared.stderr });
    // A calibrated third preserves a fixed offset. Change just the
    // 85-point reference, leaving the 100-point and live thirds alone.
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, bands, "third(85)", "third(90)"));
    const onset = try t.run(&.{ datac, "-o", pack, gb ++ "phones.tsv", gb ++ "phones-features.tsv", gb ++ "groups.rules", gb ++ "mouth.tsv", gb ++ "targets.layout", "tests/expected/engb/targets.expected", file }, .{});
    if (onset.status != 0) t.report("editing open quotient {s}", .{onset.stderr});
    const glottal = " snd_prev=pause v_class=1 onset=2 stress=1 ";
    const shape = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "OQ.voice snd=a" ++ glottal ++ "interior=35 v_nf=4\n" ++
            "OQ.voice snd=a" ++ glottal ++ "interior=35 v_nf=5\n" ++
            "OQ.voice snd=a" ++ glottal ++ "interior=51 v_nf=4\n" ++
            "OQ.voice snd=i" ++ glottal ++ "interior=35 v_nf=4\n",
    });
    const envelope = "= 18 -60 0 18 0 0 @7\n= 18 -67 0 18 0 0 @10\n" ++
        "= 3 0 0 18 0 0 18 0 0 @14\n= 3 0 0 3 0 0 18 0 0 18 0 0 @6\n";
    if (shape.status != 0 or !std.mem.eql(u8, shape.stdout, envelope))
        t.report("edited glottal points {s} {s}", .{ shape.stdout, shape.stderr });
    const irregular = try t.run(&.{ datac, "--explain", "targets/DI.voice", phones, features, groups, mouth, layout, sheet, rules, "snd=O", "snd_prev=g", "onset=2" }, .{});
    if (irregular.status != 0 or std.mem.find(u8, irregular.stdout, "DI point 2, keep original value") == null or
        std.mem.find(u8, irregular.stdout, "DI point 4, use idle value") == null)
        t.report("glottal irregularity {s} {s}", .{ irregular.stdout, irregular.stderr });
    const tilt = try t.run(&.{ datac, "--explain", "targets/OQ.voice", cn ++ "phones.tsv", cn ++ "phones-features.tsv", cn ++ "groups.rules", cn ++ "mouth.tsv", cn ++ "targets.layout", "tests/expected/zhcn/targets.expected", cn ++ "targets.rules", "snd=_a", "snd_prev=_V", "snd_next=pause", "v_class=0" }, .{});
    if (tilt.status != 0 or std.mem.find(u8, tilt.stdout, "record 2 0 51  (entry 1 of 5)") == null or
        std.mem.find(u8, tilt.stdout, "OQ point 1, add 51 times tilt divided by 40") == null)
        t.report("single tilt point {s} {s}", .{ tilt.stdout, tilt.stderr });

    // Korean has more than 255 diagnostic entries. Edit one offset
    // while preserving the original entry IDs, including the last one.
    const ko = "lang/kokr/data/";
    const korean = try t.read(ko ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, korean, "idle-34,idle+12", "idle-34,idle+7"));
    const offsets = try t.run(&.{ datac, "-o", pack, ko ++ "phones.tsv", ko ++ "phones-features.tsv", ko ++ "groups.rules", ko ++ "mouth.tsv", ko ++ "targets.layout", "tests/expected/kokr/targets.expected", file }, .{});
    if (offsets.status != 0) t.report("editing Korean OQ {s}", .{offsets.stderr});
    const queries = "OQ.voice snd=_a onset=2 snd_prev=kk v_class=0\n" ++
        "OQ.voice snd=_a onset=2 snd_prev=pause v_class=0 interior=51\n" ++
        "OQ.voice snd=_a onset=2 snd_prev=pause v_class=0 interior=50 next_lead=15 snd_next=_a\n" ++
        "OQ.voice snd=_a v_class=1\n";
    const results = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{ .stdin = queries });
    const entries = "= 2 0 19 2 0 19 2 0 51 @0\n= 2 0 19 2 0 51 2 0 51 @342\n" ++
        "= 18 -34 0 18 7 0 @341\n= 18 0 0 18 0 0 @577\n";
    if (results.status != 0 or !std.mem.eql(u8, results.stdout, entries))
        t.report("Korean diagnostic numbers {s} {s}", .{ results.stdout, results.stderr });
    const last = try t.run(&.{ datac, "--explain", "targets/OQ.voice", "--pack", pack, "--symbols", "snd=_a", "v_class=1" }, .{});
    if (last.status != 0 or std.mem.find(u8, last.stdout, "entry 577 of 578") == null)
        t.report("last Korean diagnostic {s} {s}", .{ last.stdout, last.stderr });

    const fi = "lang/fifi/data/";
    const left = "DI.voice snd=a snd_prev=e snd_prev2=s snd_next3=t v_class=1 onset=2 ";
    const edge = "DI.voice snd=a snd_prev=pause v_class=1 onset=2 ";
    const finnish = try t.run(&.{ datac, "--eval", "targets", fi ++ "phones.tsv", fi ++ "phones-features.tsv", fi ++ "groups.rules", fi ++ "mouth.tsv", fi ++ "targets.layout", "tests/expected/fifi/targets.expected", fi ++ "targets.rules" }, .{
        .stdin = left ++ "syl_to_end=2\n" ++ left ++ "syl_to_end=3\n" ++ edge ++ "interior=50\n" ++ edge ++ "interior=51\n",
    });
    const distribution = "= 0 0 0 0 0 0 18 0 0 18 0 0 @67\n= 0 0 0 0 0 0 0 0 0 0 0 0 @69\n" ++
        "= 0 0 0 0 0 0 @7\n= 0 0 0 18 0 0 18 0 0 @64\n";
    if (finnish.status != 0 or !std.mem.eql(u8, finnish.stdout, distribution))
        t.report("Finnish threshold cases {s} {s}", .{ finnish.stdout, finnish.stderr });
    const fi_glottal = "OQ.voice snd=a snd_prev=e snd_prev2=s snd_next3=t onset=2 syl_to_end=3 v_nf=4 v_rate8k=1 ";
    const fi_onset = try t.run(&.{ datac, "--eval", "targets", fi ++ "phones.tsv", fi ++ "phones-features.tsv", fi ++ "groups.rules", fi ++ "mouth.tsv", fi ++ "targets.layout", "tests/expected/fifi/targets.expected", fi ++ "targets.rules" }, .{
        .stdin = fi_glottal ++ "lead=49\n" ++ fi_glottal ++ "lead=50\n" ++
            "OQ.voice snd=a snd_prev=pause snd_next=e snd_next3=l\nOQ.voice snd=e snd_prev2=pause snd_prev=k snd_next2=l\n",
    });
    const onset_points = "= 2 0 18 2 0 18 2 0 48 2 0 48 @551\n= 2 0 19 2 0 19 2 0 51 2 0 51 @730\n" ++
        "= 2 0 48 2 0 48 @2353\n= 2 0 48 2 0 48 @2356\n";
    if (fi_onset.status != 0 or !std.mem.eql(u8, fi_onset.stdout, onset_points))
        t.report("Finnish tilt and shifted pause {s} {s}", .{ fi_onset.stdout, fi_onset.stderr });

    // One edit affects two columns with different voice gates. Also
    // exercise all three offsets, first-match priority and fallthrough.
    const pt = "lang/ptbr/data/";
    const portuguese = try t.read(pt ++ "targets.rules");
    const edited = try std.mem.replaceOwned(u8, t.arena, portuguese, "when sound=c syllables-left=under-10", "when sound=c syllables-left=under-9");
    try t.write(file, edited);
    const pair = try t.run(&.{ datac, "-o", pack, pt ++ "phones.tsv", pt ++ "phones-features.tsv", pt ++ "groups.rules", pt ++ "mouth.tsv", pt ++ "targets.layout", "tests/expected/ptbr/targets.expected", file }, .{});
    if (pair.status != 0) t.report("editing shared pattern {s}", .{pair.stderr});
    const comma = " snd=c syl_to_end=9 p_type=1 w_nsyl=4 w_to_end=2 ";
    const scan = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "DI.voice" ++ comma ++ "v_class=1\nOQ.voice" ++ comma ++ "v_class=0\n" ++
            "OQ.voice snd_prev2=s snd_prev=E w_to_end=9\nOQ.voice snd_prev=s snd_next2=s w_to_end=10\n" ++
            "OQ.voice snd_prev2=s snd=s snd_next=E w_to_end=11\nOQ.voice snd=s snd_next3=s w_to_end=11\n" ++
            "OQ.voice snd_prev=t snd_next=u w_to_end=9\nDI.voice snd_prev=t snd_next=u w_to_end=9 v_class=1\n",
    });
    const expected = "= 0 0 0 0 0 0 @127\n= 2 0 48 2 0 48 @109\n" ++
        "= 2 0 48 2 0 48 @235\n= 2 0 48 2 0 48 @237\n= 2 0 51 2 0 51 @236\n" ++
        "= 2 0 48 2 0 48 @240\n= 2 0 48 2 0 48 @243\n= 18 0 0 18 0 0 @351\n";
    if (scan.status != 0 or !std.mem.eql(u8, scan.stdout, expected))
        t.report("Portuguese patterns {s} {s}", .{ scan.stdout, scan.stderr });
    const explain = try t.run(&.{ datac, "--explain", "targets/OQ.voice", pt ++ "phones.tsv", pt ++ "phones-features.tsv", pt ++ "groups.rules", pt ++ "mouth.tsv", pt ++ "targets.layout", "tests/expected/ptbr/targets.expected", file, "snd_prev=s", "snd_next2=s", "w_to_end=10" }, .{});
    const pos = std.mem.find(u8, edited, "or sound=s three-ahead=s -> keep*2 tilt(48)*2") orelse return error.MissingPattern;
    const location = t.fmt("{s}:{d})", .{ file, 1 + std.mem.countScalar(u8, edited[0..pos], '\n') });
    if (explain.status != 0 or std.mem.find(u8, explain.stdout, location) == null or std.mem.find(u8, explain.stdout, "snd_next2 =") == null)
        t.report("shifted pattern location {s} {s}", .{ explain.stdout, explain.stderr });

    // The Mandarin stop condition applies to four bands at once.
    // Changing A4F must leave its neighbors and the non-stop case alone.
    const mandarin = try t.read(cn ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, mandarin, "+8dB*2", "+11dB*2"));
    const frication = try t.run(&.{ datac, "-o", pack, cn ++ "phones.tsv", cn ++ "phones-features.tsv", cn ++ "groups.rules", cn ++ "mouth.tsv", cn ++ "targets.layout", "tests/expected/zhcn/targets.expected", file }, .{});
    if (frication.status != 0) t.report("editing frication {s}", .{frication.stderr});
    const stop = " snd=_s snd_prev=_b v_class=1\n";
    const vowel = " snd=_s snd_prev=_V v_class=1\n";
    const levels = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "A2F.voice" ++ stop ++ "A3F.voice" ++ stop ++ "A4F.voice" ++ stop ++ "A5F.voice" ++ stop ++
            "A2F.voice" ++ vowel ++ "A3F.voice" ++ vowel ++ "A4F.voice" ++ vowel ++ "A5F.voice" ++ vowel,
    });
    const quiet = "= 0 0 0 0 0 0 @1\n";
    const frication_points = quiet ++ quiet ++ "= 2 11 0 2 11 0 @1\n" ++ quiet ++
        "= 2 -55 0 2 -55 0 @2\n= 2 -55 0 2 -55 0 @2\n= 2 3 0 2 3 0 @2\n= 2 -50 0 2 -50 0 @2\n";
    if (levels.status != 0 or !std.mem.eql(u8, levels.stdout, frication_points))
        t.report("four frication bands {s} {s}", .{ levels.stdout, levels.stderr });
    const absolute = try t.run(&.{ datac, "--explain", "targets/A3F.voice", pt ++ "phones.tsv", pt ++ "phones-features.tsv", pt ++ "groups.rules", pt ++ "mouth.tsv", pt ++ "targets.layout", "tests/expected/ptbr/targets.expected", pt ++ "targets.rules", "snd=s", "v_class=2", "v_nf=3" }, .{});
    if (absolute.status != 0 or std.mem.find(u8, absolute.stdout, "A3F point 2, set level to 50 dB") == null)
        t.report("fixed level {s} {s}", .{ absolute.stdout, absolute.stderr });
    const burst = "A3F.voice snd=k snd_next=l snd_prev=I v_class=1 tail=3 next_dur=33 of=J ";
    const german = try t.run(&.{ datac, "--eval", "targets", phones, features, groups, mouth, layout, sheet, rules }, .{
        .stdin = "A2F.voice snd=S v_class=2 tail=2\nA2F.voice snd=S v_class=2 tail=3 of=J\n" ++
            burst ++ "v_nf=4\n" ++ burst ++ "v_nf=5\nA4F.voice snd=d v_class=2 of=s\nA5F.voice snd=d v_class=2 of=s\n",
    });
    const burst_points = "= 2 3 0 2 3 0 @6\n= 0 0 0 0 0 0 0 0 0 0 0 0 @438\n" ++
        "= 0 0 0 0 0 0 2 0 -4 2 0 -4 @164\n= 0 0 0 0 0 0 2 0 -3 2 0 -3 @165\n" ++
        "= 0 0 0 0 0 0 2 -52 0 2 -52 0 0 0 0 @31\n= 0 0 0 0 0 0 2 -50 0 2 -50 0 0 0 0 @38\n";
    if (german.status != 0 or !std.mem.eql(u8, german.stdout, burst_points))
        t.report("frication tail and tilt {s} {s}", .{ german.stdout, german.stderr });

    // Missing previous stress and explicit "none" have different
    // responses even with the remaining features held constant.
    for ([_][]const u8{ gb, "lang/esus/data/" }, [_][]const u8{
        "AF.voice snd=F snd_next=m snd_next3=edge ",
        "AF.voice snd=S snd_next=e snd_next2=G ju_after=2 ",
    }, [_][]const u8{
        "= 0 0 0 0 0 0 @94\n= 0 0 0 0 0 0 0 0 0 0 0 0 @100\n",
        "= 0 0 0 0 0 0 @30\n= 0 0 0 0 0 0 0 0 0 @32\n",
    }) |dir, input, answers| {
        const missing = try t.run(&.{
            datac,                              "--eval",                                                   "targets",                         t.fmt("{s}phones.tsv", .{dir}), t.fmt("{s}phones-features.tsv", .{dir}), t.fmt("{s}groups.rules", .{dir}), t.fmt("{s}mouth.tsv", .{dir}),
            t.fmt("{s}targets.layout", .{dir}), t.fmt("tests/expected/{s}/targets.expected", .{dir[5..9]}), t.fmt("{s}targets.rules", .{dir}),
        }, .{ .stdin = t.fmt("{s}stress_prev=edge\n{s}stress_prev=0\n", .{ input, input }) });
        if (missing.status != 0 or !std.mem.eql(u8, missing.stdout, answers))
            t.report("stress edge {s} {s} {s}", .{ dir, missing.stdout, missing.stderr });
    }

    // Change the calibration without changing the live coefficient.
    // Truncation toward zero gives -5 at 22 and -4 at 18.
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, source, "tilt(-10@18)", "tilt(-10@22)"));
    const af = try t.run(&.{ datac, "-o", pack, phones, features, groups, mouth, file, layout, sheet }, .{});
    if (af.status != 0) t.report("editing AF calibration {s}", .{af.stderr});
    const after_f = "AF.voice snd=z snd_prev=f ";
    const calibrated = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = after_f ++ "v_class=0 v_nf=3\n" ++ after_f ++ "v_class=1 v_nf=3\n" ++
            after_f ++ "v_class=2 v_nf=3\n" ++ after_f ++ "v_class=3 v_nf=4\n",
    });
    const af_points = "= 2 0 -8 2 0 -8 @367\n= 130 0 -8 130 0 -8 @368\n" ++
        "= 2 -5 -10 2 -5 -10 @369\n= 2 -3 -8 2 -3 -8 @370\n";
    if (calibrated.status != 0 or !std.mem.eql(u8, calibrated.stdout, af_points))
        t.report("edited tilt compensation {s} {s}", .{ calibrated.stdout, calibrated.stderr });
    const af_trace = try t.run(&.{ datac, "--explain", "targets/AF.voice", "--pack", pack, "--symbols", "snd=z", "snd_prev=f", "v_class=1" }, .{});
    if (af_trace.status != 0 or std.mem.find(u8, af_trace.stdout, "AF point 2, add -8 times full-rate tilt") == null)
        t.report("full-rate tilt {s} {s}", .{ af_trace.stdout, af_trace.stderr });
    const release = try t.run(&.{ datac, "--eval", "targets", pt ++ "phones.tsv", pt ++ "phones-features.tsv", pt ++ "groups.rules", pt ++ "mouth.tsv", pt ++ "targets.layout", "tests/expected/ptbr/targets.expected", pt ++ "targets.rules" }, .{
        .stdin = "AF.voice snd=t tail=16\nAF.voice snd=t tail=17\nAF.voice snd=r snd_next=pause v_class=2\n",
    });
    const release_points = "= 0 0 0 0 0 0 0 0 0 0 0 0 @5\n= 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 @6\n= 0 0 0 0 0 0 2 -9 -20 2 -9 -20 @2\n";
    if (release.status != 0 or !std.mem.eql(u8, release.stdout, release_points))
        t.report("release points {s} {s}", .{ release.stdout, release.stderr });
    // The eleventh and twelfth AV points begin at a 71 ms interior
    // in this Finnish context. Change just that last pair.
    const fi_source = try t.read(fi ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, fi_source, "phrase=mid -> keep*12", "phrase=mid -> keep*10,-3dB*2"));
    const av = try t.run(&.{ datac, "-o", pack, fi ++ "phones.tsv", fi ++ "phones-features.tsv", fi ++ "groups.rules", fi ++ "mouth.tsv", fi ++ "targets.layout", "tests/expected/fifi/targets.expected", file }, .{});
    if (av.status != 0) t.report("editing twelve points {s}", .{av.stderr});
    const liquid = "AV.voice snd=R v_class=1 ju_before=1 stress=0 pos_phrase=2 tail=2 ";
    const neighbor = "AV.voice snd=u snd_next=s v_class=1 onset=1 snd_prev=i ";
    const voicing = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = liquid ++ "interior=70\n" ++ liquid ++ "interior=71\n" ++
            neighbor ++ "cls_prev=edge\n" ++ neighbor ++ "cls_prev=0\n",
    });
    const kept = " 0 0 0 0 0 0";
    const av_points = "=" ++ kept ++ kept ++ kept ++ " @258\n=" ++ kept ++ kept ++ kept ++ kept ++ kept ++ " 2 -3 0 2 -3 0 @259\n" ++
        "= 2 -10 0 2 -6 0 @24\n= 0 0 0 0 0 0 2 -10 0 2 -6 0 @34\n";
    if (voicing.status != 0 or !std.mem.eql(u8, voicing.stdout, av_points))
        t.report("edited voicing {s} {s}", .{ voicing.stdout, voicing.stderr });
    const ca = "lang/frca/data/";
    const next = "AV.voice snd=a snd_next=R v_class=1 ";
    const following = try t.run(&.{ datac, "--eval", "targets", ca ++ "phones.tsv", ca ++ "phones-features.tsv", ca ++ "groups.rules", ca ++ "mouth.tsv", ca ++ "targets.layout", "tests/expected/frca/targets.expected", ca ++ "targets.rules" }, .{
        .stdin = next ++ "stress_next=edge\n" ++ next ++ "stress_next=0\n",
    });
    if (following.status != 0 or !std.mem.eql(u8, following.stdout, "= 2 -1 0 2 -1 0 @49\n= 2 -1 0 0 0 0 @50\n"))
        t.report("Canadian French missing stress {s} {s}", .{ following.stdout, following.stderr });
    const korean_p = try t.run(&.{ datac, "--explain", "targets/AV.voice", ko ++ "phones.tsv", ko ++ "phones-features.tsv", ko ++ "groups.rules", ko ++ "mouth.tsv", ko ++ "targets.layout", "tests/expected/kokr/targets.expected", ko ++ "targets.rules", "snd=p", "snd_next=_a", "v_class=1" }, .{});
    if (korean_p.status != 0 or std.mem.find(u8, korean_p.stdout, "AV point 2, adjust original level by -10 dB") == null or
        std.mem.find(u8, korean_p.stdout, "AV point 6, keep original level") == null)
        t.report("Korean release {s} {s}", .{ korean_p.stdout, korean_p.stderr });

    // A fixed level and a live tilt term can share one point. Exercise
    // a late row, question codes, and the marker for an inserted sound.
    const pt_source = try t.read(pt ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, pt_source, "tilt(-2)-4dB", "tilt(-2)+3dB"));
    const pt_edit = try t.run(&.{ datac, "-o", pack, pt ++ "phones.tsv", pt ++ "phones-features.tsv", pt ++ "groups.rules", pt ++ "mouth.tsv", pt ++ "targets.layout", "tests/expected/ptbr/targets.expected", file }, .{});
    if (pt_edit.status != 0) t.report("editing Portuguese voicing {s}", .{pt_edit.stderr});
    const question = "AV.voice snd=i snd_prev=S snd_next2=l w_accent=-1 snd_prev2=E snd_next3=i dur=36 ";
    const inserted = "AV.voice snd=e snd_next2=S syl_from_end=1 ";
    const pt_levels = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "AV.voice snd=u~ v_class=3\n" ++ question ++ "p_type=9\n" ++ question ++ "p_type=0\n" ++
            inserted ++ "of=0\n" ++ inserted ++ "of=inserted\n",
    });
    const pt_points = "= 2 3 -2 2 -1 0 @2942\n= 0 0 0 0 0 0 @2086\n= 2 0 -2 0 0 0 @2091\n" ++
        "= 2 0 -2 0 0 0 @2899\n= 0 0 0 0 0 0 @2865\n";
    if (pt_levels.status != 0 or !std.mem.eql(u8, pt_levels.stdout, pt_points))
        t.report("Portuguese levels {s} {s}", .{ pt_levels.stdout, pt_levels.stderr });
    const pt_trace = try t.run(&.{ datac, "--explain", "targets/AV.voice", "--pack", pack, "--symbols", "snd=u~", "v_class=3" }, .{});
    if (pt_trace.status != 0 or std.mem.find(u8, pt_trace.stdout, "entry 2942 of 3136") == null or
        std.mem.find(u8, pt_trace.stdout, "AV point 1, add -2 times tilt divided by 40 and +3 dB") == null)
        t.report("Portuguese voicing trace {s} {s}", .{ pt_trace.stdout, pt_trace.stderr });

    // Change only the low-formant branch. The other branch uses the
    // measured level. At full rate neither branch applies to Japanese Z.
    const ja_source = try t.read(ja ++ "targets.rules");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, ja_source, "idle+tilt(10)+4dB*2", "idle+tilt(12)+3dB*2"));
    const tl_edit = try t.run(&.{ datac, "-o", pack, ja ++ "phones.tsv", ja ++ "phones-features.tsv", ja ++ "groups.rules", ja ++ "mouth.tsv", ja ++ "targets.layout", "tests/expected/jajp/targets.expected", file }, .{});
    if (tl_edit.status != 0) t.report("editing spectral tilt {s}", .{tl_edit.stderr});
    const sibilant = "TL.voice snd=Z v_class=1 ";
    const tl_levels = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = sibilant ++ "v_rate8k=0 v_nf=3\n" ++ sibilant ++ "v_rate8k=1 v_nf=3\n" ++ sibilant ++ "v_rate8k=1 v_nf=4\n",
    });
    const tl_points = "= 18 0 0 18 0 0 @17\n= 18 3 12 18 3 12 @18\n= 2 0 50 2 0 50 @19\n";
    if (tl_levels.status != 0 or !std.mem.eql(u8, tl_levels.stdout, tl_points))
        t.report("edited spectral tilt {s} {s}", .{ tl_levels.stdout, tl_levels.stderr });
    const tl_trace = try t.run(&.{ datac, "--explain", "targets/TL.voice", "--pack", pack, "--symbols", "snd=Z", "v_class=1", "v_rate8k=1", "v_nf=3" }, .{});
    if (tl_trace.status != 0 or std.mem.find(u8, tl_trace.stdout, "TL point 2, use idle level +3 dB plus 12 times tilt divided by 40") == null)
        t.report("tilt expression {s} {s}", .{ tl_trace.stdout, tl_trace.stderr });

    // A replacement at zero is distinct from a floor at all levels.
    const zero = try t.run(&.{ datac, "--explain", "targets/TL.voice", pt ++ "phones.tsv", pt ++ "phones-features.tsv", pt ++ "groups.rules", pt ++ "mouth.tsv", pt ++ "targets.layout", "tests/expected/ptbr/targets.expected", pt ++ "targets.rules", "snd=N", "v_class=1" }, .{});
    if (zero.status != 0 or std.mem.find(u8, zero.stdout, "use 15 dB at idle zero, otherwise use idle level +5 dB\n") == null)
        t.report("idle zero {s} {s}", .{ zero.stdout, zero.stderr });
    const floor = try t.run(&.{ datac, "--explain", "targets/TL.voice", fi ++ "phones.tsv", fi ++ "phones-features.tsv", fi ++ "groups.rules", fi ++ "mouth.tsv", fi ++ "targets.layout", "tests/expected/fifi/targets.expected", fi ++ "targets.rules", "snd=o", "snd_prev=n", "stress=1", "v_class=1" }, .{});
    if (floor.status != 0 or std.mem.find(u8, floor.stdout, "use 5 dB at idle zero, otherwise use idle level -1 dB, floor at 5 dB") == null)
        t.report("idle floor {s} {s}", .{ floor.stdout, floor.stderr });
    const tw = "lang/zhtw/data/";
    const threshold = try t.run(&.{ datac, "--eval", "targets", tw ++ "phones.tsv", tw ++ "phones-features.tsv", tw ++ "groups.rules", tw ++ "mouth.tsv", tw ++ "targets.layout", "tests/expected/zhtw/targets.expected", tw ++ "targets.rules" }, .{
        .stdin = "TL.voice snd=_m v_class=1 v_rate8k=1 v_nf=3\nTL.voice snd=_m v_class=1 v_rate8k=1 v_nf=4\n",
    });
    if (threshold.status != 0 or !std.mem.eql(u8, threshold.stdout, "= 18 -5 0 18 -5 0 @142\n= 274 -5 0 274 -5 0 @143\n"))
        t.report("idle threshold {s} {s}", .{ threshold.stdout, threshold.stderr });

    const pl = "lang/plpl/data/";
    const pl_source = try t.read(pl ++ "targets.rules");
    // Both sides of a gap can supply points. Nesting inserts the
    // inner sequence at the outer gap, keeping the original entry.
    const surrounded = try std.mem.replaceOwned(u8, t.arena, pl_source, "when sound=coronal-stops before=m,p,pause,s,w -> keep*4",
        \\within sound=coronal-stops -> keep,...
        \\    within before=m,p,pause,s,w -> ...,idle
        \\        otherwise -> +2dB*2
        \\    end
        \\end
    );
    const ah_edit = try std.mem.replaceOwned(u8, t.arena, surrounded, "apply aspirated-release -> keep*4,...", "apply aspirated-release -> -1dB,...,keep*3");
    try t.write(file, try std.mem.replaceOwned(u8, t.arena, ah_edit, "breath(-5dB+tenth(idle-1dB))", "breath(-4dB+tenth(idle-1dB))"));
    const ah = try t.run(&.{ datac, "-o", pack, pl ++ "phones.tsv", pl ++ "phones-features.tsv", pl ++ "groups.rules", pl ++ "mouth.tsv", pl ++ "targets.layout", "tests/expected/plpl/targets.expected", file }, .{});
    if (ah.status != 0) t.report("editing aspiration {s}", .{ah.stderr});
    const pl_stop = "AH.voice snd=k v_rate8k=1 ";
    const pl_vowel = "AH.voice snd=E snd_next2=edge ";
    const aspiration = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = "AH.voice snd=t snd_next=s\n" ++ pl_stop ++ "v_class=0\n" ++ pl_stop ++ "v_class=1\n" ++
            pl_stop ++ "v_class=2 v_nf=3\n" ++ pl_stop ++ "v_class=2 v_nf=4\n" ++ pl_vowel ++ "v_class=1\n" ++ pl_vowel ++ "v_class=2\n",
    });
    const final_three = " 0 0 0 0 0 0 0 0 0";
    const ah_points = "= 0 0 0 2 2 0 2 2 0 18 0 0 @31\n" ++
        "= 2 -1 0 2 0 -20 2 0 -20" ++ final_three ++ " @2\n" ++
        "= 2 -1 0 2 0 -25 2 0 -25" ++ final_three ++ " @3\n" ++
        "= 2 -1 0 2 -11 -25 2 -11 -25" ++ final_three ++ " @4\n" ++
        "= 2 -1 0 2 -9 -20 2 -9 -20" ++ final_three ++ " @5\n" ++
        "= 2066 -2 3 2066 -2 3 4 -4 -1 4 -4 -1 @133\n= 2066 -2 3 2066 -2 3 4 -5 0 4 -5 0 @135\n";
    if (aspiration.status != 0 or !std.mem.eql(u8, aspiration.stdout, ah_points))
        t.report("edited aspiration {s} {s}", .{ aspiration.stdout, aspiration.stderr });
    const ah_trace = try t.run(&.{ datac, "--explain", "targets/AH.voice", "--pack", pack, "--symbols", "snd=E", "v_class=1", "snd_next2=edge" }, .{});
    if (ah_trace.status != 0 or std.mem.find(u8, ah_trace.stdout, "AH point 3, keep the original level at zero full-rate tilt, otherwise add -4 dB and one tenth of (idle -1 dB)") == null)
        t.report("breath response {s} {s}", .{ ah_trace.stdout, ah_trace.stderr });

    // A neighbor that has yet to be produced differs from a known edge.
    const ca_pack = try t.run(&.{ datac, "-o", pack, ca ++ "phones.tsv", ca ++ "phones-features.tsv", ca ++ "groups.rules", ca ++ "mouth.tsv", ca ++ "targets.layout", "tests/expected/frca/targets.expected", ca ++ "targets.rules" }, .{});
    if (ca_pack.status != 0) t.report("Canadian French pack {s}", .{ca_pack.stderr});
    const ahead = "AH.voice snd=E snd_next=n snd_next2=A v_class=1 stress=1 snd_next3=";
    const future = try t.run(&.{ datac, "--eval", "targets", "--pack", pack, "--symbols" }, .{
        .stdin = ahead ++ "notyet\n" ++ ahead ++ "edge\n",
    });
    if (future.status != 0 or !std.mem.eql(u8, future.stdout, "= 18 -5 0 18 -5 0 @1163\n= 18 -8 0 18 -8 0 @1164\n"))
        t.report("unsettled context {s} {s}", .{ future.stdout, future.stderr });

    const invalid_sequences = [_][]const u8{
        "when or sound=s -> idle",
        "when sound=s or -> idle",
        "when sound=s or or sound=t -> idle",
        "when sound=s or sound=t",
        "when sound=s or sound=t ->",
        "when sound=s or misspelled=t -> idle",
        "when sound=s -> breath(-5dB+tenth(idle)",
        "when sound=s -> breath(-5dB+tenth(idle+3))",
        "when sound=s -> breath(-5dB+tenth(idle+32768dB))",
        "when sound=s -> breath(-32769dB+tenth(idle))",
        "when sound=s -> idle*13",
        "when before=notyet,unlisted -> idle*2",
        "within sound=s -> ...\notherwise -> keep\nend",
        "within sound=s -> ...,keep,...\notherwise -> keep\nend",
        "within sound=s -> keep,...\notherwise -> shared\nend",
        "within sound=s -> shared,...\notherwise -> idle\nend",
        "within sound=s -> keep*12,...\notherwise -> idle\nend",
        "within sound=s -> idle*6,...\nwithin before=p -> ...,idle*6\notherwise -> keep\nend\nend",
        "within sound=s -> ...,idle\napply aspirated-release -> keep*10,...\nend",
        "apply aspirated-release -> idle,keep",
    };
    for (invalid_sequences) |snippet| {
        try t.write(file, try std.mem.replaceOwned(u8, t.arena, pl_source, "adjust AH\n", t.fmt("adjust AH\n{s}\n", .{snippet})));
        const r = try t.run(&.{ datac, "-o", pack, pl ++ "phones.tsv", pl ++ "phones-features.tsv", pl ++ "groups.rules", pl ++ "mouth.tsv", pl ++ "targets.layout", "tests/expected/plpl/targets.expected", file }, .{});
        if (r.status != 1 or std.mem.find(u8, r.stderr, "invalid voice adjustment") == null)
            t.report("expected syntax error on '{s}', got {s} {s}", .{ snippet, r.stdout, r.stderr });
    }

    const bad = [_]struct { from: []const u8, to: []const u8 }{
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> breath(-5dB+tenth(idle))" },
        .{ .from = "adjust AH", .to = "group invalid notyet notyet\nadjust AH" },
        .{ .from = "adjust AH", .to = "group invalid except notyet\nadjust AH" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle*9" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle+tilt(61)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle+tilt(10)@floor(5dB)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle@zero(5dB)@floor(5dB)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle@floor(-1dB)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle@zero(32768dB)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle@floor(5)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> full-idle@zero(3dB)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> nonzero-idle+tilt(10)" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle-from(9dB)-5dB" },
        .{ .from = "adjust TL", .to = "adjust TL\nwhen sound=s -> idle++3dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> idle-2dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen word-type=1,1 -> keep*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen phrase-type=3,32768 -> keep*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen nuclear-tone=3, -> keep*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen first-word=maybe -> keep*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen previous-duration=under-3 -> keep*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> tilt(-2@18)-1dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> tilt(-2)1dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> tilt(-2)-0dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> tilt(-2)-32769dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> tilt(-2)+32768dB" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> keep*13" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> keep*12,keep" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> keep*02" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> keep*+3" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen sound=s -> keep*10*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen word=missing -> keep*2" },
        .{ .from = "adjust AV", .to = "adjust AV\nwhen previous-class=edge,edge -> keep*2" },
        .{ .from = "tilt(-10@18)", .to = "tilt(-10@)" },
        .{ .from = "tilt(-10@18)", .to = "tilt(-10@-5)" },
        .{ .from = "tilt(-10@18)", .to = "tilt(-10@0)" },
        .{ .from = "tilt(-10@18)", .to = "tilt(-10@18@8)" },
        .{ .from = "tilt(-10@18)", .to = "tilt(-60@32767)" },
        .{ .from = "full-tilt(-8)", .to = "full-tilt(61)" },
        .{ .from = "full-tilt(-8)", .to = "full-tilt()" },
        .{ .from = "adjust AF", .to = "adjust AF\nwhen place=missing -> keep*6" },
        .{ .from = "adjust AF", .to = "adjust AF\nwhen segment-index=under-3ms -> keep*6" },
        .{ .from = "adjust AF", .to = "adjust AF\nwhen sound=s -> keep*7" },
        .{ .from = "+46dB", .to = "46dB" },
        .{ .from = "+46dB", .to = "+46Hz" },
        .{ .from = "+46dB", .to = "+32768dB" },
        .{ .from = "+46dB", .to = "-32769dB" },
        .{ .from = "+46dB", .to = "-0dB" },
        .{ .from = "+46dB", .to = "+-2dB" },
        .{ .from = "+46dB", .to = "idle" },
        .{ .from = "+46dB", .to = "shared" },
        .{ .from = "set(54dB)", .to = "set(-1dB)" },
        .{ .from = "set(54dB)", .to = "set(54)" },
        .{ .from = "set(54dB)", .to = "set(32768dB)" },
        .{ .from = "tilt(-4)", .to = "tilt(-61)" },
        .{ .from = "tilt(-4)", .to = "tilt(0)" },
        .{ .from = "keep*5", .to = "keep*6" },
        .{ .from = "keep*5", .to = "keep*4,keep*2" },
        .{ .from = "tail=under-3ms", .to = "tail=under-3" },
        .{ .from = "adjust F4 F5", .to = "adjust F4 F5\napply missing" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4\nend\nadjust F4 F5" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4\napply a\nend\nadjust F4 F5" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4 F4\notherwise -> keep keep\nend\nadjust F4 F5" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4\notherwise -> keep\nend\npattern a F5\notherwise -> keep\nend\nadjust F4 F5" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4\notherwise -> keep\nend\nadjust F4 F5\napply a" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4 F5\nwhen after=s -> keep keep\nend\nadjust F4 F5\napply a at -2" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4 F5\nwhen voice=female -> keep keep\nend\nadjust F4 F5\napply a at 1" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4 F5\nwhen sound=s -> keep keep\nend\nadjust F4 F5\napply a at 4" },
        .{ .from = "adjust F4 F5", .to = "pattern a F4 F5\notherwise -> keep keep\nend\nadjust F4 F5\nwithin sound=s\napply a\nwhen after=b -> keep keep\nend" },
        .{ .from = "third(85)", .to = "idle+101" },
        .{ .from = "third(85)", .to = "idle-0" },
        .{ .from = "third(85)", .to = "idle-+3" },
        .{ .from = "third(85)", .to = "idle+30Hz" },
        .{ .from = "keep*2,idle*2", .to = "keep*2,idle+12*2" },
        .{ .from = "word-accent=1", .to = "word-type=32768" },
        .{ .from = "word-accent=1", .to = "phrase-tone=unknown" },
        .{ .from = "third(85)", .to = "third(2)" },
        .{ .from = "third(85)", .to = "third(101)" },
        .{ .from = "third(85)", .to = "third()" },
        .{ .from = "third(85)", .to = "tilt(0)" },
        .{ .from = "third(85)", .to = "tilt(32768)" },
        .{ .from = "keep*2,idle*2", .to = "keep*3,idle*2" },
        .{ .from = "keep*2,idle*2", .to = "keep*2,third*2" },
        .{ .from = "keep*2,idle*2", .to = "keep*2,tilt(51)" },
        .{ .from = "keep*2,idle*2", .to = "keep*2,idle," },
        .{ .from = "keep*2,idle*2", .to = "keep*2,,idle" },
        .{ .from = "keep*2,idle*2", .to = "keep*4*" },
        .{ .from = "keep*2,idle*2", .to = "keep*5" },
        .{ .from = "idle,keep", .to = "keep,shared" },
        .{ .from = "idle,keep", .to = "idle,keep*2" },
        .{ .from = "idle,keep", .to = "keep,keep,keep" },
        .{ .from = "idle,keep", .to = "shared" },
        .{ .from = "rate!=8k", .to = "rate=16k" },
        .{ .from = "formants=under-4", .to = "formants=under-4ms" },
        .{ .from = "formants=under-4", .to = "phoneme=missing" },
        .{ .from = "adjust F4 F5", .to = "adjust F4 F5\nend" },
        .{ .from = "adjust F4 F5", .to = "adjust F4 F5\nwithin" },
        .{ .from = "adjust F4 F5", .to = "adjust F4 F5\nwithin sound=s\nend" },
        .{ .from = "adjust F4 F5", .to = "adjust F4 F5\nwithin sound=m" },
        .{ .from = "adjust F4 F5", .to = "adjust F4 F5\nwithin sound=s\notherwise -> keep keep\nwhen after=b -> keep keep\nend" },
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
        .{ .from = "adjust FNP FNZ", .to = "group nasals G m m\nadjust FNP FNZ" },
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
        const r = try t.run(&.{ datac, "--check", phones, features, groups, mouth, layout, sheet, file }, .{});
        if (r.status != 1 or r.stderr.len == 0)
            t.report("expected refusal of '{s}', got {s} {s}", .{ case.to, r.stdout, r.stderr });
    }
    t.finish("checked voice adjustments, diagnostics, edits and {d} refusals", .{bad.len + invalid_sequences.len});
}
