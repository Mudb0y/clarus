//! Auditing the actual model sections catches use of verification fixtures in place of speech rules.
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_rule_audit");
    const dc = t.program("host/clarus-datac");
    const pack = t.fmt("{s}/test.pack", .{t.tmp});
    const ko = "lang/kokr/data/";
    const args = [_][]const u8{
        dc,                    "-o",                                  pack,                 ko ++ "phones.tsv",       ko ++ "phones-features.tsv", ko ++ "groups.rules",  ko ++ "mouth.tsv", ko ++ "codes-core.tsv", ko ++ "codes.tsv",
        ko ++ "timing.layout", "tests/expected/kokr/timing.expected", ko ++ "timing.rules", ko ++ "transition.rules", ko ++ "consonant.rules",     ko ++ "nucleus.rules",
    };
    for (0..2) |missing| {
        const built = try t.run(args[0 .. args.len - missing], .{});
        if (built.status != 0) t.report("could not compile timing {s}", .{built.stderr});
        const r = try t.run(&.{ dc, "--audit-rules", pack }, .{});
        if (missing == 0) {
            if (r.status != 0 or std.mem.find(u8, r.stdout, "14 rule outputs, 0 reference tree outputs") == null)
                t.report("complete timing refused {s} {s}", .{ r.stdout, r.stderr });
        } else if (r.status != 1 or std.mem.find(u8, r.stderr, "model/timing/nucleus uses test answers") == null or
            std.mem.find(u8, r.stdout, "13 rule outputs, 0 reference tree outputs") == null)
        {
            t.report("missing nucleus not identified {s} {s}", .{ r.stdout, r.stderr });
        }
    }

    const record = try t.run(&.{ dc, "-o", pack, ko ++ "phones.tsv", ko ++ "mouth.tsv", ko ++ "targets.layout", "tests/expected/kokr/targets.expected" }, .{});
    if (record.status != 0) t.report("could not compile targets {s}", .{record.stderr});
    const raw = try t.run(&.{ dc, "--audit-rules", pack }, .{});
    if (raw.status != 1 or std.mem.find(u8, raw.stderr, "model/targets/F1 uses test answers") == null)
        t.report("missed test answers {s} {s}", .{ raw.stdout, raw.stderr });

    const empty = try t.run(&.{ dc, "-o", pack, ko ++ "phones.tsv" }, .{});
    if (empty.status != 0) t.report("could not compile inventory {s}", .{empty.stderr});
    const none = try t.run(&.{ dc, "--audit-rules", pack }, .{});
    if (none.status != 1 or std.mem.find(u8, none.stderr, "no model rule outputs") == null)
        t.report("accepted inventory alone {s} {s}", .{ none.stdout, none.stderr });

    // Two sibling stubs still refer to one stored inventory. The report
    // must count it once and leave the emitted bundle untouched.
    const bundle = t.tmpPath("bundle.c");
    const first = t.fmt("kokr={s}", .{pack});
    const second = t.fmt("ko2={s}", .{pack});
    const plain = try t.run(&.{ dc, "--bundle", "-o", bundle, first, second }, .{});
    if (plain.status != 0) t.fatal("could not bundle inventory {s}", .{plain.stderr});
    const original = try t.read(bundle);
    const report = try t.run(&.{ dc, "--bundle", "--rules", "-o", bundle, first, second }, .{});
    if (report.status != 0 or std.mem.count(u8, report.stdout, "family ko  raw=") != 1 or
        std.mem.find(u8, report.stdout, "  instructions=0  spelling=0\n") == null or
        !std.mem.eql(u8, original, try t.read(bundle)))
        t.report("bad inventory size report {s} {s}", .{ report.stdout, report.stderr });

    try t.write(pack, "incomplete");
    const bad = try t.run(&.{ dc, "--audit-rules", pack }, .{});
    if (bad.status != 1) t.report("accepted broken pack", .{});
    const extra = try t.run(&.{ dc, "--audit-rules", pack, "--check" }, .{});
    if (extra.status != 2) t.report("accepted incompatible options", .{});
    t.finish("checked complete, missing, record-only, empty and invalid rule packs", .{});
}
