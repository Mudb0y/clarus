//! t_carried BUILD_DIR -- the real back end for kind dict (tools/datac/kind_dict.c) refuses what a
//! compiler must not forgive and takes what is good: a hand-written entry needs its `cite:`, the
//! source it names is registered and not in copyright, and a file that a caller's loader would
//! quietly cut or drop is a fault here, with its file and line.

const std = @import("std");
const harness = @import("harness");

const Origin = enum { authored, literature };

const Want = enum { ok, bad };

const Case = struct {
    name: []const u8,
    origin: Origin,
    /// The entries, under the header.
    entries: []const u8,
    want: Want,
    /// What a refusal must say; any refusal does when empty.
    says: []const u8 = "",
};

const long_word: [100]u8 = @splat('k');

const cases = [_]Case{
    .{ .name = "main-good.dict", .origin = .authored, .entries = "ab\tcd\tcite:old1890\nef\tgh\tcite:old1890\n", .want = .ok },
    .{ .name = "main-nocite.dict", .origin = .authored, .entries = "ab\tcd\n", .want = .bad, .says = ":7:" },
    .{ .name = "main-copyright.dict", .origin = .authored, .entries = "ab\tcd\tcite:new2001\n", .want = .bad, .says = "copyright" },
    .{ .name = "main-unregistered.dict", .origin = .authored, .entries = "ab\tcd\tcite:nowhere\n", .want = .bad, .says = "not registered" },
    .{ .name = "main-notab.dict", .origin = .literature, .entries = "ab\tcd\nno tab here\n", .want = .bad, .says = ":8:" },
    .{ .name = "main-twice.dict", .origin = .literature, .entries = "ab\tcd\nab\tef\n", .want = .bad },
    .{ .name = "main-space.dict", .origin = .literature, .entries = "ab cd\tef\n", .want = .bad, .says = ":7:" },
    // An empty translation silences the word.
    .{ .name = "main-empty.dict", .origin = .literature, .entries = "ab\t\n", .want = .ok },
    .{ .name = "what-not-a-volume.dict", .origin = .literature, .entries = "ab\tcd\n", .want = .bad, .says = "main-<source>" },
    .{ .name = "main-long.dict", .origin = .literature, .entries = &long_word ++ "\tcd\n", .want = .bad, .says = ":7:" },
    .{ .name = "main-comment.dict", .origin = .literature, .entries = "# a comment\nab\tcd\n", .want = .ok },
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_carried");
    const dc = t.program("host/clarus-datac");
    const root = t.tmpPath("root");
    const data = t.tmpPath("d/lang/enus/data");
    try t.makeDir(data);
    try t.write(t.fmt("{s}/notices/LICENCES", .{root}), "PD-test\n");
    try t.write(
        t.fmt("{s}/notices/cite/old1890.txt", .{root}),
        "Citation: A. Author, A Pronouncing Dictionary, 1890.\nStatus: public-domain\n",
    );
    try t.write(
        t.fmt("{s}/notices/cite/new2001.txt", .{root}),
        "Citation: B. Author, A Dictionary, 2001.\nStatus: in-copyright\n",
    );

    for (cases) |c| {
        const path = t.fmt("{s}/{s}", .{ data, c.name });
        try t.write(path, t.fmt("#: clarus-data 1\n#: kind dict\n#: lang enus\n#: origin {t}\n{s}" ++
            "#: rule entries taken one for one from the cited source\n{s}", .{
            c.origin,
            switch (c.origin) {
                .authored => "#: source own\n",
                .literature => "#: source cite old1890 the whole of it\n",
            },
            c.entries,
        }));
        const r = try t.run(&.{ dc, "--root", root, "--check", path }, .{});
        // The script reads what the run printed on either stream, its last line ends dropped.
        const out = std.mem.trimEnd(u8, t.fmt("{s}{s}", .{ r.stdout, r.stderr }), "\n");
        switch (c.want) {
            .ok => if (!r.ok()) t.report("FAIL {s} was refused: {s}", .{ c.name, out }),
            .bad => if (r.ok())
                t.report("FAIL {s} was taken", .{c.name})
            else if (c.says.len != 0 and std.mem.find(u8, out, c.says) == null)
                t.report("FAIL {s} was refused for another reason: {s}", .{ c.name, out }),
        }
    }
    t.finish("t_carried: 10 cases held", .{});
}
