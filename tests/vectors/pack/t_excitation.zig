//! Excitation tracks share level arithmetic and keep their own time anchors.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_excitation");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/source.pack", .{t.tmp});
    const edit = t.fmt("{s}/edit.rules", .{t.tmp});
    const dir = "lang/itit/data/";
    const inputs = [_][]const u8{ edit, dir ++ "phones.tsv", dir ++ "phones-features.tsv", dir ++ "groups.rules", dir ++ "mouth.tsv", dir ++ "codes-core.tsv", dir ++ "codes.tsv", dir ++ "targets.layout", "tests/expected/itit/targets.expected" };
    const compile = [_][]const u8{ dc, "-o", pack } ++ inputs;
    const aspiration = [_][]const u8{dir ++ "aspiration.rules"};
    const original = try t.read(dir ++ "voicing.rules");
    const edited = try std.mem.replaceOwned(u8, t.arena, original, "level rhotic-middle 50dB", "level rhotic-middle 45dB");
    const context = [_][]const u8{ "snd=5", "snd_prev=5", "dur=10", "interior=4" };
    for ([_][]const u8{ original, edited }, 0..) |text, version| {
        try t.write(edit, text);
        const check = try t.run(&([_][]const u8{ dc, "--check" } ++ inputs ++ aspiration), .{});
        if (check.status != @as(u8, @intCast(version)) or
            (version == 1 and (std.mem.find(u8, check.stderr, "AV differs from targets model") == null or
                std.mem.find(u8, check.stderr, "AH differs") != null)))
            t.report("bad excitation comparison {s}", .{check.stderr});
        const built = try t.run(&(compile ++ aspiration), .{});
        if (built.status != 0) t.report("cannot compile excitation {s}", .{built.stderr});
        const args = [_][]const u8{ dc, "--explain", "targets/AV" } ++ context;
        const src = try t.run(&(args ++ inputs ++ aspiration), .{});
        const packed_result = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const middle = if (version == 0) "50" else "45";
        for ([_]@TypeOf(src){ src, packed_result }) |r| {
            const record = t.fmt("30 30 {s} {s} 30 30  (entry 862 of 3132)", .{ middle, middle });
            if (r.status != 0 or std.mem.find(u8, r.stdout, record) == null)
                t.report("wrong voicing pulse {s} {s}", .{ r.stdout, r.stderr });
            for ([_][]const u8{ "A", "S+6", "M-1", "A>R@3/5", "A>R@3/5+1", "R" }, 1..) |anchor, i| {
                const expected = t.fmt("AV point {d}, {s} at {s}\n", .{ i, if (i == 3 or i == 4) middle else "30", anchor });
                if (std.mem.find(u8, r.stdout, expected) == null) t.report("missing {s} in {s}", .{ expected, r.stdout });
            }
        }
        // In the same context aspiration has five points, including a different center.
        const ah = try t.run(&([_][]const u8{ dc, "--explain", "targets/AH" } ++ context ++ [_][]const u8{ "--pack", pack }), .{});
        if (ah.status != 0 or std.mem.find(u8, ah.stdout, "20 20 0 0 20  (entry 181 of 2032)") == null or
            std.mem.find(u8, ah.stdout, "AH point 3, 0 at A>R@1/2\n") == null)
            t.report("wrong aspiration {s}", .{ah.stdout});
    }

    // Both sides of the attack select the same written answer. Preserve
    // disjoint sounds and the full signed range, including the zero cut.
    try t.write(edit, original);
    const marker = "-> fall-base attack(transition,2ms) down vowel-drop R";
    const at = std.mem.find(u8, original, marker) orelse return error.MissingVowelFall;
    const line = 1 + std.mem.count(u8, original[0..at], "\n");
    for ([_][3][]const u8{
        .{ "AV/snd", "261 15 15", "261 25 25" },
        .{ "AV/stress", "261 -2147483648 -1", "261 1 2147483647" },
        .{ "AV/lead", "261 -2147483648 1", "262 2 2147483647" },
    }) |probe| {
        const report = try t.run(&([_][]const u8{ dc, "--coverage", probe[0] } ++ inputs), .{});
        for (probe[1..]) |row| {
            const expected = t.fmt("\n{d} {s}\n", .{ line, row });
            if (report.status != 0 or std.mem.find(u8, report.stdout, expected) == null)
                t.report("missing coverage on {s} for {s} {s}", .{ probe[0], row, report.stderr });
        }
    }
    for ([_][]const u8{ "AV/unknown", "AH/snd" }) |field| {
        const missing = try t.run(&([_][]const u8{ dc, "--coverage", field } ++ inputs), .{});
        if (missing.status != 1 or missing.stdout.len != 0)
            t.report("unexpected coverage for {s}", .{field});
    }

    const fi = "lang/fifi/data/";
    const fi_inputs = [_][]const u8{ fi ++ "voicing.rules", fi ++ "phones.tsv", fi ++ "phones-features.tsv", fi ++ "groups.rules", fi ++ "mouth.tsv", fi ++ "codes-core.tsv", fi ++ "codes.tsv", fi ++ "targets.layout", "tests/expected/fifi/targets.expected" };
    const built = try t.run(&([_][]const u8{ dc, "-o", pack } ++ fi_inputs), .{});
    if (built.status != 0) t.report("cannot compile Finnish voicing {s}", .{built.stderr});
    for ([_][]const u8{ "1", "65535" }, 0..) |onset, i| {
        const r = try t.run(&.{ dc, "--explain", "targets/AV", "snd=6", "snd_next=3", t.fmt("onset_next={s}", .{onset}), "--pack", pack }, .{});
        const expected = if (i == 0) "0 0 30 30  (entry 13675 of 13676)" else "0 0  (entry 13672 of 13676)";
        if (r.status != 0 or std.mem.find(u8, r.stdout, expected) == null) t.report("wrong onset result {s} {s}", .{ r.stdout, r.stderr });
    }

    const header = original[0 .. std.mem.find(u8, original, "\n\n").? + 2];
    const start = "AV\nlevel base 48dB\notherwise -> ";
    try t.write(edit, t.fmt("{s}excitation " ++ start ++ "base+2dB A down 3dB R R down 47dB B\n", .{header}));
    const steps = try t.run(&([_][]const u8{ dc, "--explain", "targets/AV" } ++ inputs), .{});
    if (steps.status != 0 or std.mem.find(u8, steps.stdout, "50 47 47 0  (entry ") == null)
        t.report("bad chained level offsets {s} {s}", .{ steps.stdout, steps.stderr });

    const attacks =
        \\excitation AV
        \\level base 48dB
        \\level vowel-drop 2dB
        \\within sound=a
        \\  when stress=primary -> base+2dB attack(transition,2ms) down vowel-drop R
        \\  otherwise -> base attack(interior,4ms) down vowel-drop+1dB NA
        \\end
        \\otherwise -> 37dB attack(duration,5ms) down vowel-drop B
        \\
    ;
    try t.write(edit, t.fmt("{s}{s}", .{ header, attacks }));
    const attack_pack = try t.run(&compile, .{});
    if (attack_pack.status != 0) t.report("cannot compile attacks {s}", .{attack_pack.stderr});
    const Probe = struct { sound: []const u8, stress: []const u8, length: []const u8, high: u8, low: u8, end: []const u8 };
    for ([_]Probe{
        .{ .sound = "snd=8", .stress = "stress=1", .length = "lead=1", .high = 50, .low = 48, .end = "R" },
        .{ .sound = "snd=8", .stress = "stress=1", .length = "lead=2", .high = 50, .low = 48, .end = "R" },
        .{ .sound = "snd=8", .stress = "stress=0", .length = "interior=3", .high = 48, .low = 45, .end = "NA" },
        .{ .sound = "snd=8", .stress = "stress=0", .length = "interior=4", .high = 48, .low = 45, .end = "NA" },
        .{ .sound = "snd=5", .stress = "stress=1", .length = "dur=4", .high = 37, .low = 35, .end = "B" },
        .{ .sound = "snd=5", .stress = "stress=1", .length = "dur=5", .high = 37, .low = 35, .end = "B" },
    }, 0..) |p, i| {
        const args = [_][]const u8{ dc, "--explain", "targets/AV", p.sound, p.stress, p.length };
        const src = try t.run(&(args ++ inputs), .{});
        const packed_result = try t.run(&(args ++ [_][]const u8{ "--pack", pack }), .{});
        const first = t.fmt("AV point 1, {d} at {s}\n", .{ p.high, if (i % 2 == 0) "A" else "S+1" });
        const last = t.fmt("AV point 2, {d} at {s}\n", .{ p.low, p.end });
        for ([_]@TypeOf(src){ src, packed_result }) |r| {
            if (r.status != 0 or std.mem.find(u8, r.stdout, first) == null or std.mem.find(u8, r.stdout, last) == null)
                t.report("wrong attack at {s} {s} {s}", .{ p.length, r.stdout, r.stderr });
        }
    }

    // Four alternating holds can meet at an anchor without merging.
    // Compare every reported time and level with the explicit form.
    const holds = [_][]const u8{
        "pulse base-3dB 0dB A A+15 A+16 M M R-10 R-9 R",
        "45dB A A+15 0dB A+16 M 45dB M R-10 0dB R-9 R",
        "pulse base-3dB 0dB A A+15 +1ms M +0ms R-10 +1ms R",
        "45dB A A+15 0dB +1ms M 45dB +0ms R-10 0dB +1ms R",
    };
    var pulse_trace: ?[]const u8 = null;
    for (holds) |answer| {
        try t.write(edit, t.fmt("{s}excitation " ++ start ++ "{s}\n", .{ header, answer }));
        const four = try t.run(&compile, .{});
        if (four.status != 0) t.report("cannot compile four holds {s}", .{four.stderr});
        const result = try t.run(&.{ dc, "--explain", "targets/AV", "--pack", pack }, .{});
        if (result.status != 0 or std.mem.find(u8, result.stdout, "45 45 0 0 45 45 0 0  (entry ") == null or
            std.mem.find(u8, result.stdout, "AV point 4, 0 at M\n  AV point 5, 45 at M\n") == null or
            std.mem.find(u8, result.stdout, "AV point 8, 0 at R\n") == null)
            t.report("wrong alternating holds {s} {s}", .{ result.stdout, result.stderr });
        if (pulse_trace) |trace| {
            if (!std.mem.eql(u8, trace, result.stdout))
                t.report("pulse trace differs from explicit holds {s} {s}", .{ trace, result.stdout });
        } else pulse_trace = result.stdout;
    }

    // Chained intervals follow either branch of an attack, then restart
    // at a fractional anchor. Keep the sign and direction of the fraction.
    const linked = "base attack(transition,2ms) +2ms down 3dB +1ms R>A@1/3-2 0dB +1ms R";
    try t.write(edit, t.fmt("{s}excitation " ++ start ++ linked ++ "\n", .{header}));
    const linked_pack = try t.run(&compile, .{});
    if (linked_pack.status != 0) t.report("cannot compile linked times {s}", .{linked_pack.stderr});
    for ([_][]const u8{ "lead=1", "lead=2" }, 0..) |lead, i| {
        const trace = try t.run(&.{ dc, "--explain", "targets/AV", lead, "--pack", pack }, .{});
        const p2 = if (i == 0) "AV point 2, 48 at A+2\n" else "AV point 2, 48 at S+3\n";
        const p3 = if (i == 0) "AV point 3, 45 at A+3\n" else "AV point 3, 45 at S+4\n";
        if (trace.status != 0 or std.mem.find(u8, trace.stdout, p2) == null or std.mem.find(u8, trace.stdout, p3) == null or
            std.mem.find(u8, trace.stdout, "AV point 5, 0 at R>A@1/3-1\n") == null)
            t.report("wrong linked points at {s} {s} {s}", .{ lead, trace.stdout, trace.stderr });
    }

    const bad = [_][]const u8{
        start ++ "base +1ms R",
        start ++ "pulse base 0dB +0ms A R R B NA",
        start ++ "base A +ms",
        start ++ "base A ++1ms",
        start ++ "base A +-1ms",
        start ++ "base A +0x1ms",
        start ++ "base A +1",
        start ++ "base A +1.5ms",
        start ++ "base A +2147483648ms",
        start ++ "base A+2147483647 +1ms",
        start ++ "base attack(transition,2ms) +2147483647ms",
        start ++ "pulse base 0dB A R R B B",
        start ++ "pulse base 0dB A R R B B NA R",
        start ++ "pulse base 0dB A R R B B NA R bad",
        start ++ "pulse base 0dB A R R B B NA R R R",
        start ++ "pulse base 0dB A R R B B NA R R R R",
        start ++ "pulse base 0dB A R R bad B NA",
        start ++ "pulse base 101dB A R R B B NA",
        start ++ "pulse missing 0dB A R R B B NA",
        start ++ "pulse base A R R B B NA",
        start ++ "down 1dB A",
        start ++ "base down 1dB A",
        start ++ "base A down",
        start ++ "base A down 1dB",
        start ++ "base A down 1 R",
        start ++ "base A down 49dB R",
        start ++ "base A down 1dB down 2dB R",
        start ++ "base A down -1dB R",
        start ++ "base A down missing R",
        start ++ "base A down base+1dB R",
        start ++ "base A down base-49dB R",
        start ++ "base attack(lead,2ms) R",
        start ++ "base attack(transition,0ms) R",
        start ++ "base attack(duration,32768ms) R",
        start ++ "base attack(interior,1) R",
        start ++ "base A attack(transition,2ms)",
        start ++ "base A A A A A A A A A",
        start ++ "burst base",
        "AV AH\notherwise -> omit",
        "AF\notherwise -> omit",
        "AV\nlevel pulse 5dB\notherwise -> omit",
        "AH\nlevel down 5dB\notherwise -> omit",
        "AH\notherwise -> omit\nexcitation AH\notherwise -> omit",
    };
    for (bad) |body| {
        try t.write(edit, t.fmt("{s}excitation {s}\n", .{ header, body }));
        const invalid = try t.run(&compile, .{});
        if (invalid.status != 1) t.report("bad excitation rule {s} returned {?d} {s}", .{ body, invalid.status, invalid.stderr });
    }
    t.finish("checked voicing, aspiration, pulse edits, falling levels and missing onsets", .{});
}
