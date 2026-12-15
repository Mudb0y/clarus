//! t_lexline BUILD_DIR -- BUILD_DIR/tools/check-lexline (tools/dev/check-lexline.zig) rejects any
//! authored lexicon/dictionary entry whose key matches the target of a source-derived test case.
//!
//! Each case creates a small temporary tree and points the checker at it via CLARUS_CHECK_ROOT.
//! Words and pronunciations are synthetic placeholders.

const std = @import("std");
const harness = @import("harness");

const Expect = enum { accept, refuse };

const Fixture = struct {
    t: *harness.Test,
    check: []const u8,
    /// The tree of the case: BUILD_DIR/tests/tmp/t_lexline/t.
    root: []const u8,
    fails: usize = 0,

    /// A new tree: language xx with three cases and a hand-written lexicon that keeps clear of
    /// them.
    fn tree(f: *Fixture) !void {
        std.Io.Dir.cwd().deleteTree(f.t.io, f.root) catch {};
        try f.t.makeDir(f.at("lang/xx/cases"));
        try f.t.makeDir(f.at("lang/xx/data"));
        try f.t.makeDir(f.at("lang/yy/data"));
        try f.write("lang/xx/cases/c.tsv", "# input, expectation, where the expectation comes from, more\n" ++
            "Zq. Blorf arrived\tz q b l\tspec:07 3.1\ttarget: Zq.\n" ++
            "wumple there\tw u m\tself\n" ++
            "! a directive of the runner, not a case\n" ++
            "Mr Frandle\tf r a\tspec:07 3.2\n" ++
            "In Vex Yorb today\tv e x\tspec:07 3.3\tpending: lexicon-line\ttarget: Vex Yorb\n");
        try f.write("lang/xx/data/lexicon-add.tsv", f.t.fmt("{s}{s}", .{ header("lexicon", "authored", null), "# carrier words of a case that names its target, and the words of a case of our own\n" ++
            "blorf\tb l o\tcite:somebook\n" ++
            "arrived\ta r\tcite:somebook\n" ++
            "wumple\tw u\tcite:somebook\n" ++
            "there\tth e\tcite:somebook\n" ++
            "in\ti n\tcite:somebook\n" ++
            "today\tt o\tcite:somebook\n" }));
    }

    /// A data file of language xx with those entries.
    fn add(f: *Fixture, name: []const u8, comptime kind: []const u8, comptime origin: []const u8, comptime rule: ?[]const u8, entries: []const u8) !void {
        try f.write(f.t.fmt("lang/xx/data/{s}", .{name}), f.t.fmt("{s}{s}", .{ header(kind, origin, rule), entries }));
    }

    fn write(f: *Fixture, path: []const u8, bytes: []const u8) !void {
        try f.t.write(f.at(path), bytes);
    }

    fn append(f: *Fixture, path: []const u8, bytes: []const u8) !void {
        const old = try f.t.read(f.at(path));
        try f.write(path, f.t.fmt("{s}{s}", .{ old, bytes }));
    }

    fn at(f: *Fixture, path: []const u8) []const u8 {
        return f.t.fmt("{s}/{s}", .{ f.root, path });
    }

    /// Runs the check on the tree; each of `texts` must be in its complaint.
    fn expect(f: *Fixture, want: Expect, name: []const u8, texts: []const []const u8) !void {
        const r = try f.t.run(&.{f.check}, .{ .env = &.{.{ .name = "CLARUS_CHECK_ROOT", .value = f.root }} });
        const out = f.t.fmt("{s}{s}", .{ r.stdout, r.stderr });
        switch (want) {
            .accept => if (!r.ok()) {
                f.t.say("FAIL {s}: a tree with nothing wrong was refused:", .{name});
                f.indent(out);
            },
            .refuse => {
                if (r.ok()) {
                    f.t.say("FAIL {s}: accepted", .{name});
                    f.fails += 1;
                    return;
                }
                const always: []const []const u8 = &.{"keyed by the target of a specification example (xx)"};
                for ([_][]const []const u8{ always, texts }) |list| for (list) |text| {
                    if (std.mem.find(u8, out, text) != null) continue;
                    f.t.say("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ name, text });
                    f.indent(out);
                    return;
                };
            },
        }
    }

    /// Prints what the check said, each line indented, and counts the failure.
    fn indent(f: *Fixture, out: []const u8) void {
        var it = harness.lines(out);
        while (it.next()) |line| f.t.say("    {s}", .{std.mem.trimEnd(u8, line, "\r")});
        f.fails += 1;
    }
};

/// The provenance header of a data file of language xx.
fn header(comptime kind: []const u8, comptime origin: []const u8, comptime rule: ?[]const u8) []const u8 {
    return "#: clarus-data 1\n#: kind " ++ kind ++ "\n#: lang xx\n#: origin " ++ origin ++
        "\n#: source cite somebook\n" ++ (if (rule) |r| "#: rule " ++ r ++ "\n" else "");
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_lexline");
    var f: Fixture = .{ .t = &t, .check = t.program("tools/check-lexline"), .root = t.tmpPath("t") };
    const lexicon = "lang/xx/data/lexicon-add.tsv";

    // 0. nothing wrong: the lexicon holds carrier words and words of our own cases only. Entries
    //    that are not hand-picked may hold a target: what a committed rule takes whole from its
    //    source, and what is derived from open data. So may a file of a kind that is no road to a
    //    pronunciation, a line that is no entry, and another language.
    try f.tree();
    try f.add("main-rule.dict", "dict", "authored", "tools/x/pick.py --class titles", "zq\tz q\tcite:somebook\nfrandle\tf r\tcite:somebook\n");
    try f.add("lexicon.tsv", "lexicon", "open-data", null, "zq\tz q\nmr\tm r\nvex\tv e\n");
    try f.add("codes.tsv", "codes", "readback", null, "zq\t1\t2\n");
    try f.add("charset.tsv", "charset", "authored", null, "zq\t122\tletter\n");
    try f.add("text-list.tsv", "table", "authored", null, "zq\nfrandle\n");
    try f.write("lang/yy/data/lexicon-add.tsv", comptime header("lexicon", "authored", null) ++ "zq\tz q\tcite:somebook\n");
    try f.expect(.accept, "a tree with nothing wrong", &.{});

    // 1. the target of a case, as a key of a hand-written lexicon; whatever its letter case and
    //    the punctuation around it, on either side
    try f.tree();
    try f.append(lexicon, "zq\tz q\tcite:somebook\n");
    try f.expect(.refuse, "a target as a key", &.{ "zq", "lang/xx/data/lexicon-add.tsv:13" });
    try f.tree();
    try f.append(lexicon, "ZQ.\tz q\tcite:somebook\n");
    try f.expect(.refuse, "a target as a key, in capitals with its full stop", &.{"lang/xx/data/lexicon-add.tsv:13"});
    try f.tree();
    try f.append(lexicon, "\"Zq\"\tz q\tcite:somebook\n");
    try f.expect(.refuse, "a target as a key, in quotation marks", &.{"lang/xx/data/lexicon-add.tsv:13"});

    // 2. the other roads to the same place: a carried dictionary, a table, a rule file;
    //    literature as much as an implementer's own hand
    try f.tree();
    try f.add("main-x.dict", "dict", "authored", null, "Zq.\tzeeque\tcite:somebook\n");
    try f.expect(.refuse, "a target as a key of a carried dictionary", &.{"lang/xx/data/main-x.dict:6"});
    try f.tree();
    try f.add("text-abbr.tsv", "table", "authored", null, "Zq\tzeeque\n");
    try f.expect(.refuse, "a target as a key of a table", &.{"lang/xx/data/text-abbr.tsv:6"});
    try f.tree();
    try f.add("lts.tsv", "lts", "authored", null, "zq\tz q\n");
    try f.expect(.refuse, "a target as a key of the letter-to-sound rules", &.{"lang/xx/data/lts.tsv:6"});
    try f.tree();
    try f.add("lexicon-lit.tsv", "lexicon", "literature", null, "zq\tz q\n");
    try f.expect(.refuse, "a target as a key, from literature", &.{"lang/xx/data/lexicon-lit.tsv:6"});

    // 3. a case that names no target: every word of its input is one
    try f.tree();
    try f.append(lexicon, "frandle\tf r\tcite:somebook\n");
    try f.expect(.refuse, "a word of a case with no target", &.{ "frandle", "lang/xx/data/lexicon-add.tsv:13" });
    try f.tree();
    try f.append(lexicon, "Mr.\tm r\tcite:somebook\n");
    try f.expect(.refuse, "the other word of that case", &.{"mr"});

    // 4. a target of several words: each of them, and the whole
    try f.tree();
    try f.append(lexicon, "yorb\ty o\tcite:somebook\n");
    try f.expect(.refuse, "one word of a target of two", &.{"yorb"});
    try f.tree();
    try f.append(lexicon, "Vex  Yorb\tv e\tcite:somebook\n");
    try f.expect(.refuse, "a target of two words as one key", &.{"vex yorb"});

    // 5. letters beyond ASCII fold too: the Windows Western capital E acute against the small one
    try f.tree();
    try f.append("lang/xx/cases/c.tsv", "\xc9blorf here\te b\tspec:07 3.4\ttarget: \xc9blorf\n");
    try f.append(lexicon, "\xe9blorf\te b\tcite:somebook\n");
    try f.expect(.refuse, "a target with a capital letter of the upper half", &.{"lang/xx/data/lexicon-add.tsv:13"});

    // 6. several at once are all named
    try f.tree();
    try f.append(lexicon, "zq\tz q\tcite:somebook\nmr\tm r\tcite:somebook\n");
    try f.expect(.refuse, "two targets as keys", &.{ "lang/xx/data/lexicon-add.tsv:13", "lang/xx/data/lexicon-add.tsv:14" });

    // 7. and what frees a word: the case being ours and not a specification's
    try f.tree();
    try f.append("lang/xx/cases/c.tsv", "grobble\tg r\tself\n");
    try f.append(lexicon, "grobble\tg r\tcite:somebook\n");
    try f.expect(.accept, "a key that is the word of a case of our own", &.{});

    if (f.fails != 0) {
        t.say("{d} case(s) failed", .{f.fails});
        std.process.exit(1);
    }
    t.finish("check-lexline refuses each of its fixtures and accepts a clean tree", .{});
}
