//! t_header BUILD_DIR -- verify clarus-datac provenance header validation (see docs/FORMATS.md).
//!
//! Each case creates a temporary file under the build directory with one controlled header or
//! directory property, paired alongside valid baseline inputs. Directory placement rules (real
//! language directory, fixture language directory, fixture pack) are simulated under the test's
//! directory; notices and citation registries are loaded from --root.
//!
//! All allowed (kind, origin) pairs are tested systematically below.

const std = @import("std");
const harness = @import("harness");

/// The body of a table: one row.
const row = "key\tvalue\n";

const Cases = struct {
    t: *harness.Test,
    datac: []const u8,
    /// The --root of every check: notices/ and notices/cite/.
    root: []const u8,
    /// The number of cases run.
    n: usize = 0,

    /// Writes FILE: the provenance header of KIND, LANG, ORIGIN and SOURCE, a '#: ' line for
    /// each of `more`, then `body`.
    fn mk(
        c: *Cases,
        file: []const u8,
        kind: []const u8,
        lang: []const u8,
        origin: []const u8,
        source: []const u8,
        more: []const []const u8,
        body: []const u8,
    ) !void {
        var text: std.ArrayList(u8) = .empty;
        try text.print(c.t.arena, "#: clarus-data 1\n#: kind {s}\n#: lang {s}\n#: origin {s}\n#: source {s}\n", .{
            kind, lang, origin, source,
        });
        for (more) |line| try text.print(c.t.arena, "#: {s}\n", .{line});
        try text.appendSlice(c.t.arena, body);
        try c.t.write(file, text.items);
    }

    /// Runs `clarus-datac --root ROOT --check FILES...`; standard output and standard error
    /// together, as the script's `2>&1` has them.
    fn check(c: *Cases, files: []const []const u8) !struct { status: ?u8, out: []const u8 } {
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.appendSlice(c.t.arena, &.{ c.datac, "--root", c.root, "--check" });
        try argv.appendSlice(c.t.arena, files);
        const r = try c.t.run(argv.items, .{});
        return .{ .status = r.status, .out = c.t.fmt("{s}{s}", .{ r.stdout, r.stderr }) };
    }

    /// The files are refused, with a message that holds `fragment`.
    fn refuse(c: *Cases, what: []const u8, fragment: []const u8, files: []const []const u8) !void {
        c.n += 1;
        const r = try c.check(files);
        if (r.status != 1) {
            c.t.report("FAIL {s}: exit status {s} where a refusal (1) was expected", .{ what, c.t.statusText(r.status, "none") });
            c.t.indent(r.out);
            return;
        }
        if (std.mem.find(u8, r.out, fragment) == null) {
            c.t.report("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ what, fragment });
            c.t.indent(r.out);
        }
    }

    /// The files are accepted.
    fn accept(c: *Cases, what: []const u8, files: []const []const u8) !void {
        c.n += 1;
        const r = try c.check(files);
        if (r.status != 0) {
            c.t.report("FAIL {s}: refused (status {s}):", .{ what, c.t.statusText(r.status, "none") });
            c.t.indent(r.out);
        }
    }

    /// Whatever else is wrong with the files, no message holds `fragment`.
    fn headerFree(c: *Cases, what: []const u8, fragment: []const u8, files: []const []const u8) !void {
        c.n += 1;
        const r = try c.check(files);
        if (std.mem.find(u8, r.out, fragment) != null) {
            c.t.report("FAIL {s}: complains '{s}':", .{ what, fragment });
            c.t.indent(r.out);
        }
    }
};

/// What a measured file's source says, by origin.
fn sourceFor(origin: []const u8) []const u8 {
    const sources = std.StaticStringMap([]const u8).initComptime(.{
        .{ "literature", "cite old1890 p. 12" },
        .{ "open-data", "setx 1.0 PD-test" },
        .{ "spec", "spec 06 7" },
        .{ "authored", "spec 06 7" },
        .{ "measured", "measured model" },
        .{ "readback", "readback table" },
        .{ "own-output", "clarus-stage --emit L3" },
    });
    return sources.get(origin).?;
}

/// The origins a kind may have.
fn allowedFor(kind: []const u8) []const []const u8 {
    const allowed = std.StaticStringMap([]const []const u8).initComptime(.{
        .{ "language", &.{ "authored", "spec" } },
        .{ "charset", &.{ "authored", "spec" } },
        .{ "inventory", &.{ "spec", "authored" } },
        .{ "features", &.{ "authored", "literature" } },
        .{ "mouth", &.{"readback"} },
        .{ "presets", &.{"spec"} },
        .{ "setup", &.{"readback"} },
        .{ "codes", &.{"readback"} },
        .{ "model", &.{"measured"} },
        .{ "dict", &.{ "open-data", "authored", "literature" } },
        .{ "lexicon", &.{ "open-data", "authored", "literature" } },
        .{ "lts", &.{ "authored", "open-data" } },
        .{ "table", &.{ "authored", "literature", "open-data", "spec" } },
    });
    return allowed.get(kind).?;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_header");
    const T = t.tmp;
    const R = t.tmpPath("root");
    var c: Cases = .{ .t = &t, .datac = t.program("host/clarus-datac"), .root = R };
    try t.makeDir(t.fmt("{s}/notices/cite", .{R}));

    // ---- the registry the cases lean on ---------------------------------------------------------
    try t.write(t.fmt("{s}/notices/LICENCES", .{R}), "PD-test\nCC-test 1.0\n");
    try t.write(t.fmt("{s}/notices/setx.txt", .{R}), "Name: set x\nVersion: 1\nLicence: PD-test\nUsed for: tests\n");
    try t.write(t.fmt("{s}/notices/sety.txt", .{R}), "Name: set y\nVersion: 1\nLicence:   CC-test 1.0  \nUsed for: tests\n");
    try t.write(t.fmt("{s}/notices/cite/old1890.txt", .{R}), "Citation: A. Author, A Grammar, 1890.\nStatus:   public-domain\n");
    try t.write(t.fmt("{s}/notices/cite/new2001.txt", .{R}), "Citation: B. Author, A Dictionary, 2001.\nStatus: in-copyright\n");
    try t.write(t.fmt("{s}/notices/cite/open1.txt", .{R}), "Citation: C. Author, Open Lexicon.\nStatus: open-licence\nNotice: sety\n");
    try t.write(t.fmt("{s}/notices/cite/open-nonotice.txt", .{R}), "Citation: D. Author.\nStatus: open-licence\n");
    try t.write(t.fmt("{s}/notices/cite/badstatus.txt", .{R}), "Citation: E. Author.\nStatus: unknown\n");
    try t.write(t.fmt("{s}/notices/cite/nocitation.txt", .{R}), "Status: public-domain\n");

    const D = t.fmt("{s}/a/lang/enus/data", .{T}); // real language directory
    const Z = t.fmt("{s}/a/lang/zz/data", .{T}); // fixture language directory
    const F = t.fmt("{s}/a/tests/vectors/m/packs/p", .{T}); // fixture pack directory

    // ---- the header's own form ------------------------------------------------------------------
    try c.mk(t.fmt("{s}/text-ok.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{}, row);
    try c.accept("a table with nothing wrong", &.{t.fmt("{s}/text-ok.tsv", .{D})});

    try t.write(t.fmt("{s}/text-none.tsv", .{D}), row);
    try c.refuse("no header", "text-none.tsv:1: does not begin with the provenance header", &.{t.fmt("{s}/text-none.tsv", .{D})});
    try t.write(t.fmt("{s}/text-v2.tsv", .{D}), "#: clarus-data 2\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07 5.1\n" ++ row);
    try c.refuse("another version of the header", "text-v2.tsv:1: does not begin with the provenance header", &.{t.fmt("{s}/text-v2.tsv", .{D})});
    try t.write(t.fmt("{s}/text-late.tsv", .{D}), "# a comment first\n#: clarus-data 1\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07 5.1\n" ++ row);
    try c.refuse("the header not first", "does not begin with the provenance header", &.{t.fmt("{s}/text-late.tsv", .{D})});

    for ([_][]const u8{ "kind", "lang", "origin", "source" }) |key| {
        const x = t.fmt("{s}/text-x.tsv", .{D});
        try c.mk(x, "table", "enus", "authored", "spec 07 5.1", &.{}, row);
        const without = t.fmt("{s}/text-no{s}.tsv", .{ D, key });
        try t.write(without, try withoutLines(&t, try t.read(x), t.fmt("#: {s} ", .{key})));
        try c.refuse(t.fmt("no {s} line", .{key}), t.fmt("text-no{s}.tsv: the header needs one '#: {s}' line", .{ key, key }), &.{without});
    }
    try std.Io.Dir.cwd().deleteFile(t.io, t.fmt("{s}/text-x.tsv", .{D}));
    try c.mk(t.fmt("{s}/text-two.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{"origin spec"}, row);
    try c.refuse("two origins", "the header needs one '#: origin' line and has 2", &.{t.fmt("{s}/text-two.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-key.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{"licence MIT"}, row);
    try c.refuse("a line that is no header line", "text-key.tsv:6: '#: licence' is not a line of the provenance header", &.{t.fmt("{s}/text-key.tsv", .{D})});
    try t.write(t.fmt("{s}/text-tab.tsv", .{D}), "#: clarus-data 1\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07\t5.1\n" ++ row);
    try c.refuse("a header line with a tab", "text-tab.tsv:5: a header line holds no tab", &.{t.fmt("{s}/text-tab.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-after.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{}, row ++ "#: note said too late\n");
    try c.refuse("a header line after the header", "text-after.tsv:7: a header line after the header's end", &.{t.fmt("{s}/text-after.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-note.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{"note anything a writer wants to say"}, row);
    try c.accept("a note line", &.{t.fmt("{s}/text-note.tsv", .{D})});
    try t.write(t.fmt("{s}/text-zero.tsv", .{D}), "#: clarus-data 1\n#: kind table\n#: lang enus\n#: origin authored\n#: source spec 07 5.1\nkey\tva\x00lue\n");
    try c.refuse("a zero byte", "text-zero.tsv: holds a zero byte", &.{t.fmt("{s}/text-zero.tsv", .{D})});
    try c.refuse("a file that is not there", "text-absent.tsv: cannot be read", &.{t.fmt("{s}/text-absent.tsv", .{D})});
    try c.refuse("a file named twice", "is named twice", &.{ t.fmt("{s}/text-ok.tsv", .{D}), t.fmt("{s}/text-ok.tsv", .{D}) });

    try c.mk(t.fmt("{s}/text-kind.tsv", .{D}), "tables", "enus", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("an unknown kind", "text-kind.tsv: unknown kind 'tables'", &.{t.fmt("{s}/text-kind.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-cases.tsv", .{D}), "cases", "enus", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("a kind of test file", "kind 'cases' is a kind of test file", &.{t.fmt("{s}/text-cases.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-origin.tsv", .{D}), "table", "enus", "invented", "spec 07 5.1", &.{}, row);
    try c.refuse("an origin outside the list", "unknown origin 'invented'", &.{t.fmt("{s}/text-origin.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-lang.tsv", .{D}), "table", "EN-US", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("a language that is no tag", "is neither a language's tag nor -", &.{t.fmt("{s}/text-lang.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-output.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{
        "output x class=tree observations=9 contexts=9 entries=1 unseen_n=2000 unseen_exact=1",
    }, row);
    try c.refuse("an output line on what is no model", "'#: output' lines belong to a model", &.{t.fmt("{s}/text-output.tsv", .{D})});

    // ---- where a file lies ----------------------------------------------------------------------
    try c.mk(t.fmt("{s}/text-other.tsv", .{D}), "table", "engb", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("a language that is not the directory's", "'#: lang engb' in the directory of language 'enus'", &.{t.fmt("{s}/text-other.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-none2.tsv", .{D}), "table", "-", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("no language in a language's directory", "'#: lang -' in the directory of language 'enus'", &.{t.fmt("{s}/text-none2.tsv", .{D})});
    try c.mk(t.fmt("{s}/text-fx.tsv", .{F}), "table", "enus", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("a fixture pack of a real language", "a fixture pack uses a fixture language or none (-), not 'enus'", &.{t.fmt("{s}/text-fx.tsv", .{F})});
    try c.mk(t.fmt("{s}/text-zz.tsv", .{F}), "table", "zz", "authored", "own invention", &.{}, row);
    try c.accept("a fixture pack of the fixture language", &.{t.fmt("{s}/text-zz.tsv", .{F})});
    try c.mk(t.fmt("{s}/text-dash.tsv", .{F}), "table", "-", "authored", "own invention", &.{}, row);
    try c.accept("a fixture pack of no language", &.{t.fmt("{s}/text-dash.tsv", .{F})});
    try c.mk(t.fmt("{s}/a/elsewhere/text-any.tsv", .{T}), "table", "enus", "authored", "spec 07 5.1", &.{}, row);
    try c.accept("a file that lies in no data place", &.{t.fmt("{s}/a/elsewhere/text-any.tsv", .{T})});
    try c.mk(t.fmt("{s}/text-one.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{}, row);
    try c.mk(t.fmt("{s}/a/lang/engb/data/text-two.tsv", .{T}), "table", "engb", "authored", "spec 07 5.1", &.{}, row);
    try c.refuse("two languages in one pack", "a pack is one language's", &.{
        t.fmt("{s}/text-one.tsv", .{D}), t.fmt("{s}/a/lang/engb/data/text-two.tsv", .{T}),
    });

    // A kind that defines sound is hand-written only in fixture paths or non-language test packs,
    // checked strictly by file path rather than self-declared header language.
    for ([_][]const u8{ "model", "mouth", "presets", "setup", "codes" }) |kind| {
        const real = t.fmt("{s}/k-{s}.x", .{ D, kind });
        try c.mk(real, kind, "enus", "authored", "spec 06 6.2", &.{}, row);
        try c.refuse(t.fmt("authored {s} for a real language", .{kind}), t.fmt("a file of kind '{s}' may not have origin 'authored' here", .{kind}), &.{real});
        const toy = t.fmt("{s}/z-{s}.x", .{ D, kind });
        try c.mk(toy, kind, "zz", "authored", "own design", &.{}, row);
        try c.refuse(t.fmt("authored {s} that calls itself the toy language", .{kind}), "'#: lang zz' in the directory of language 'enus'", &.{toy});
        const elsewhere = t.fmt("{s}/a/elsewhere/k-{s}.x", .{ T, kind });
        try c.mk(elsewhere, kind, "zz", "authored", "own design", &.{}, row);
        try c.refuse(t.fmt("authored {s} in no data place", .{kind}), "may not have origin 'authored' here", &.{elsewhere});
        const fixture_lang = t.fmt("{s}/k-{s}.x", .{ Z, kind });
        try c.mk(fixture_lang, kind, "zz", "authored", "own design", &.{}, row);
        try c.headerFree(t.fmt("authored {s} of the fixture language", .{kind}), "may not have origin", &.{fixture_lang});
        const fixture_pack = t.fmt("{s}/k-{s}.x", .{ F, kind });
        try c.mk(fixture_pack, kind, "zz", "authored", "own design", &.{}, row);
        try c.headerFree(t.fmt("authored {s} in a fixture pack", .{kind}), "may not have origin", &.{fixture_pack});
    }

    // ---- allowed (kind, origin) pairs -----------------------------------------------------------
    const kinds = [_][]const u8{
        "language", "charset", "inventory", "features", "mouth", "presets", "setup",
        "codes",    "model",   "dict",      "lexicon",  "lts",   "table",
    };
    const origins = [_][]const u8{ "literature", "open-data", "spec", "authored", "measured", "readback", "own-output" };
    for (kinds) |kind| {
        for (origins) |origin| {
            const file = t.fmt("{s}/o-{s}-{s}.x", .{ D, kind, origin });
            try c.mk(file, kind, "enus", origin, sourceFor(origin), &.{ "corpus made up", "tool none", "result none", "rule none" }, row);
            if (contains(allowedFor(kind), origin)) {
                try c.headerFree(t.fmt("{s} may be {s}", .{ kind, origin }), "may not have origin", &.{file});
            } else {
                try c.refuse(
                    t.fmt("{s} may not be {s}", .{ kind, origin }),
                    t.fmt("o-{s}-{s}.x: a file of kind '{s}' may not have origin '{s}'", .{ kind, origin, kind, origin }),
                    &.{file},
                );
            }
        }
    }

    // ---- the form of a source, by origin --------------------------------------------------------
    try c.mk(t.fmt("{s}/s1.tsv", .{D}), "table", "enus", "spec", "spec 7 5.1", &.{}, row);
    try c.refuse("a spec source with no two digits", "s1.tsv:5: a spec source is 'spec NN <section>'", &.{t.fmt("{s}/s1.tsv", .{D})});
    try c.mk(t.fmt("{s}/s2.tsv", .{D}), "table", "enus", "spec", "the specification", &.{}, row);
    try c.refuse("a spec source that names none", "a spec source is", &.{t.fmt("{s}/s2.tsv", .{D})});
    try c.mk(t.fmt("{s}/s3.tsv", .{D}), "table", "enus", "spec", "readme segments 3.5", &.{}, row);
    try c.accept("a value a tool description prints", &.{t.fmt("{s}/s3.tsv", .{D})});
    try c.mk(t.fmt("{s}/s4.tsv", .{D}), "table", "enus", "authored", "own invention", &.{}, row);
    try c.accept("an authored file with a plain source", &.{t.fmt("{s}/s4.tsv", .{D})});
    try c.mk(t.fmt("{s}/s5.tsv", .{D}), "table", "enus", "authored", "cite ", &.{}, row);
    try c.refuse("an authored citation that names no key", "a citation begins with the key of its source", &.{t.fmt("{s}/s5.tsv", .{D})});
    try c.mk(t.fmt("{s}/s6.tsv", .{D}), "table", "enus", "authored", "readme api 2", &.{}, row);
    try c.accept("an authored file written from a tool description", &.{t.fmt("{s}/s6.tsv", .{D})});

    try c.mk(t.fmt("{s}/c1.tsv", .{D}), "table", "enus", "literature", "A Grammar, 1890", &.{}, row);
    try c.refuse("a literature source that does not cite", "c1.tsv:5: a literature source is 'cite <key> ...'", &.{t.fmt("{s}/c1.tsv", .{D})});
    try c.mk(t.fmt("{s}/c2.tsv", .{D}), "table", "enus", "literature", "cite nobody1999 p. 3", &.{}, row);
    try c.refuse("a source nothing registers", "cited source 'nobody1999' is not registered", &.{t.fmt("{s}/c2.tsv", .{D})});
    try c.mk(t.fmt("{s}/c3.tsv", .{D}), "table", "enus", "literature", "cite old1890 p. 3", &.{}, row);
    try c.accept("a registered source in the public domain", &.{t.fmt("{s}/c3.tsv", .{D})});
    try c.mk(t.fmt("{s}/c4.tsv", .{D}), "table", "enus", "authored", "cite new2001 section 2", &.{}, row);
    try c.accept("a description in copyright, cited for what it says of the language", &.{t.fmt("{s}/c4.tsv", .{D})});
    try c.mk(t.fmt("{s}/c5.dict", .{D}), "dict", "enus", "literature", "cite new2001", &.{"rule every entry of chapter 2"}, row);
    try c.refuse("a pronunciation from a source in copyright", "source 'new2001' is in copyright", &.{t.fmt("{s}/c5.dict", .{D})});
    try c.mk(t.fmt("{s}/c6.tsv", .{D}), "lexicon", "enus", "authored", "cite new2001", &.{"rule every entry of chapter 2"}, row);
    try c.refuse("a lexicon written from a source in copyright", "no pronunciation may be taken from it", &.{t.fmt("{s}/c6.tsv", .{D})});
    try c.mk(t.fmt("{s}/c7.tsv", .{D}), "table", "enus", "literature", "cite open-nonotice", &.{}, row);
    try c.refuse("an openly licensed source with no notice", "open-nonotice.txt: an entry gives", &.{t.fmt("{s}/c7.tsv", .{D})});
    try c.mk(t.fmt("{s}/c8.tsv", .{D}), "table", "enus", "literature", "cite badstatus", &.{}, row);
    try c.refuse("a registry entry with another status", "badstatus.txt: an entry gives", &.{t.fmt("{s}/c8.tsv", .{D})});
    try c.mk(t.fmt("{s}/c9.tsv", .{D}), "table", "enus", "literature", "cite nocitation", &.{}, row);
    try c.refuse("a registry entry with no citation", "nocitation.txt: an entry gives", &.{t.fmt("{s}/c9.tsv", .{D})});
    try c.mk(t.fmt("{s}/c10.tsv", .{D}), "table", "enus", "literature", "cite ../../etc/passwd", &.{}, row);
    try c.refuse("a key that is no key", "a citation begins with the key of its source", &.{t.fmt("{s}/c10.tsv", .{D})});
    try c.mk(t.fmt("{s}/c11.dict", .{D}), "dict", "enus", "authored", "cite old1890", &.{}, row);
    try c.refuse("hand-written pronunciations with no rule", "c11.dict: a hand-written file of kind 'dict' needs a '#: rule' line", &.{t.fmt("{s}/c11.dict", .{D})});

    try c.mk(t.fmt("{s}/d1.tsv", .{D}), "table", "enus", "open-data", "setq 1.0", &.{}, row);
    try c.refuse("open data with no notice", "data set 'setq' is third-party data and has no notice", &.{t.fmt("{s}/d1.tsv", .{D})});
    try c.mk(t.fmt("{s}/d2.tsv", .{D}), "table", "enus", "open-data", "setx 1.0 PD-test", &.{}, row);
    try c.accept("open data with its notice, its licence and its set", &.{t.fmt("{s}/d2.tsv", .{D})});
    try c.mk(t.fmt("{s}/d3.tsv", .{D}), "table", "enus", "open-data", "(the usual one)", &.{}, row);
    try c.refuse("an open-data source that names no set", "an open-data source begins with the data set's name", &.{t.fmt("{s}/d3.tsv", .{D})});
    try t.write(t.fmt("{s}/notices/setw.txt", .{R}), "Name: set w\nVersion: 1\nLicence: Proprietary\nUsed for: tests\n");
    try c.mk(t.fmt("{s}/d4.tsv", .{D}), "table", "enus", "open-data", "setw 1", &.{}, row);
    try c.refuse("a licence the lead has not listed", "'Proprietary', is not one of", &.{t.fmt("{s}/d4.tsv", .{D})});
    try t.write(t.fmt("{s}/notices/setv.txt", .{R}), "Name: set v\nVersion: 1\nUsed for: tests\n");
    try c.mk(t.fmt("{s}/d5.tsv", .{D}), "table", "enus", "open-data", "setv 1", &.{}, row);
    try c.refuse("a notice that names no licence", "names no licence", &.{t.fmt("{s}/d5.tsv", .{D})});
    try t.write(t.fmt("{s}/notices/setu.txt", .{R}), "Name: set u\nVersion: 1\nLicence: PD-test\nUsed for: tests\n");
    try c.mk(t.fmt("{s}/d6.tsv", .{D}), "table", "enus", "open-data", "setu 1", &.{}, row);
    try c.accept("open data with a notice and no opendata directory", &.{t.fmt("{s}/d6.tsv", .{D})});
    // A notice under two licences names both, separated by a semicolon, and each must be listed.
    try t.write(t.fmt("{s}/notices/sett.txt", .{R}), "Name: set t\nVersion: 1\nLicence: PD-test; CC-test 1.0\nUsed for: tests\n");
    try c.mk(t.fmt("{s}/d7.tsv", .{D}), "table", "enus", "open-data", "sett 1", &.{}, row);
    try c.accept("a notice under two listed licences", &.{t.fmt("{s}/d7.tsv", .{D})});
    try t.write(t.fmt("{s}/notices/sets.txt", .{R}), "Name: set s\nVersion: 1\nLicence: PD-test; Proprietary\nUsed for: tests\n");
    try c.mk(t.fmt("{s}/d8.tsv", .{D}), "table", "enus", "open-data", "sets 1", &.{}, row);
    try c.refuse("a notice naming a second licence that is not listed", "'Proprietary', is not one of", &.{t.fmt("{s}/d8.tsv", .{D})});

    // What a measured file must say (the model's own lines are t_model's).
    const model_body = "tree x pause ms\n    = 0\nend\n";
    const output_line = "output x class=tree observations=9 contexts=9 entries=1 unseen_n=2000 unseen_exact=1";
    try c.mk(t.fmt("{s}/m1.clm", .{D}), "model", "enus", "measured", "measured parameters", &.{ "corpus made up", output_line }, model_body);
    try c.accept("a measured file with free-form source text and no tool/result lines", &.{t.fmt("{s}/m1.clm", .{D})});
    try c.mk(t.fmt("{s}/m-nocorpus.clm", .{D}), "model", "enus", "measured", "measured parameters", &.{ "tool none", "result none" }, row);
    try c.refuse("a measured file with no corpus line", "m-nocorpus.clm: a measured file needs a '#: corpus' line", &.{t.fmt("{s}/m-nocorpus.clm", .{D})});
    try c.mk(t.fmt("{s}/m2.clm", .{D}), "model", "enus", "measured", "measured model", &.{
        "corpus open-data setq 2026 n=5", "tool none", "result none", output_line,
    }, model_body);
    try c.accept("a corpus of external text needs no notice", &.{t.fmt("{s}/m2.clm", .{D})});
    try c.mk(t.fmt("{s}/m3.clm", .{D}), "model", "enus", "measured", "measured model", &.{ "corpus", "tool none", "result none" }, row);
    try c.refuse("a corpus line that says nothing", "m3.clm:6: '#: corpus' says nothing", &.{t.fmt("{s}/m3.clm", .{D})});

    // What is stored as read is a handful of rows.
    try c.mk(t.fmt("{s}/r1.tsv", .{D}), "codes", "enus", "readback", "measured table", &.{}, "w_type\tname0000\t0\tsome text\n");
    try c.accept("a readback source with free-form source text", &.{t.fmt("{s}/r1.tsv", .{D})});
    {
        var text: std.ArrayList(u8) = .empty;
        try text.appendSlice(t.arena, "#: clarus-data 1\n#: kind codes\n#: lang enus\n#: origin readback\n#: source readback table\n");
        for (0..2200) |i| try text.print(t.arena, "w_type\tname{d:0>4}\t{d}\tsome text that shows it\n", .{ i, i });
        try t.write(t.fmt("{s}/r2.tsv", .{D}), text.items);
    }
    try c.refuse("a readback file too large to be a handful of rows", "r2.tsv: a readback file of", &.{t.fmt("{s}/r2.tsv", .{D})});

    // ---- the notices a pack's data depends on travel in its manifest ----------------------------
    try c.mk(t.fmt("{s}/n1.tsv", .{D}), "table", "enus", "open-data", "setx 1.0 PD-test", &.{}, row);
    try c.mk(t.fmt("{s}/text-n2.tsv", .{D}), "table", "enus", "literature", "cite open1 section 4", &.{}, "k\tv\n");
    const pack1 = try t.run(&.{
        c.datac,                   "--root",                  R,                              "-o",
        t.fmt("{s}/n.pack", .{T}), t.fmt("{s}/n1.tsv", .{D}), t.fmt("{s}/text-n2.tsv", .{D}),
    }, .{});
    if (pack1.ok()) {
        const dump = try dumpOf(&c, t.fmt("{s}/n.pack", .{T}));
        for ([_][]const u8{ "notice setx", "notice sety" }) |want| {
            c.n += 1;
            if (!harness.hasLine(dump, want)) {
                t.report("FAIL the manifest lacks '{s}'", .{want});
                t.indent(dump);
            }
        }
        c.n += 1;
        if (noticeCount(dump) != 2) t.report("FAIL the manifest names a notice nothing depends on", .{});
    } else {
        t.report("FAIL a pack of two files with third-party sources was refused:", .{});
        t.indent(pack1.stderr);
    }

    try t.write(t.fmt("{s}/notices/setc.txt", .{R}), "Name: set c\nVersion: 1\nLicence: PD-test\nUsed for: corpus\n");
    try c.mk(t.fmt("{s}/n3.tsv", .{D}), "table", "enus", "authored", "cite old1890; setx 1.0 PD-test; open1", &.{}, row);
    try c.mk(t.fmt("{s}/text-n4.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1", &.{"note from sett (notices/sett.txt)"}, "k\tv\n");
    try c.mk(t.fmt("{s}/timing.clm", .{D}), "model", "enus", "measured", "measured model", &.{
        "corpus open-data setc 2026 n=5",
        "corpus open-data corpus-test 2026 n=5",
        "tool none",
        "result none",
        output_line,
        "note trained on setc (notices/setc.txt)",
    }, model_body);
    const pack2 = try t.run(&.{
        c.datac,                    "--root",                  R,                              "-o",
        t.fmt("{s}/n2.pack", .{T}), t.fmt("{s}/n3.tsv", .{D}), t.fmt("{s}/text-n4.tsv", .{D}), t.fmt("{s}/timing.clm", .{D}),
    }, .{});
    if (pack2.ok()) {
        const dump = try dumpOf(&c, t.fmt("{s}/n2.pack", .{T}));
        for ([_][]const u8{ "notice setx", "notice sety", "notice sett" }) |want| {
            c.n += 1;
            if (!harness.hasLine(dump, want)) {
                t.report("FAIL the manifest lacks '{s}' from secondary/note source", .{want});
                t.indent(dump);
            }
        }
        c.n += 1;
        if (harness.hasLine(dump, "notice setc") or harness.hasLine(dump, "notice corpus-test")) {
            t.report("FAIL the manifest emitted a corpus-only notice", .{});
            t.indent(dump);
        }
        c.n += 1;
        if (noticeCount(dump) != 3) {
            t.report("FAIL unexpected notice count in n2.dump", .{});
            t.indent(dump);
        }
    } else {
        t.report("FAIL a pack with secondary, note, and corpus sources was refused:", .{});
        t.indent(pack2.stderr);
    }
    try c.mk(t.fmt("{s}/n5.tsv", .{D}), "table", "enus", "authored", "spec 07 5.1; cite nobody1999", &.{}, row);
    try c.refuse("an unregistered secondary citation", "cited source 'nobody1999' is not registered", &.{t.fmt("{s}/n5.tsv", .{D})});

    // ---- a kind nobody has written a back end for is a failure that names the kind --------------
    for ([_][]const u8{ "dict", "lexicon", "lts" }) |kind| {
        const listed = try t.run(&.{ c.datac, "--kinds" }, .{});
        if (!harness.hasLine(listed.stdout, kind)) {
            const file = t.fmt("{s}/b-{s}.x", .{ D, kind });
            try c.mk(file, kind, "enus", "open-data", "setx 1.0 PD-test", &.{}, row);
            try c.refuse("a kind with no back end yet", t.fmt("kind '{s}' has no back end in this build", .{kind}), &.{file});
            break;
        }
    }

    t.finish("t_header: {d} cases, each refused or accepted", .{c.n});
}

/// `clarus-datac --dump PACK`, standard output and standard error together.
fn dumpOf(c: *Cases, pack: []const u8) ![]const u8 {
    const r = try c.t.run(&.{ c.datac, "--dump", pack }, .{});
    return c.t.fmt("{s}{s}", .{ r.stdout, r.stderr });
}

/// `text` without the lines that begin with `prefix`, as `grep -v '^PREFIX'` prints it.
fn withoutLines(t: *const harness.Test, text: []const u8, prefix: []const u8) ![]const u8 {
    var kept: std.ArrayList(u8) = .empty;
    var it = std.mem.splitScalar(u8, text, '\n');
    while (it.next()) |line| {
        if (it.index == null and line.len == 0) break;
        if (std.mem.startsWith(u8, line, prefix)) continue;
        try kept.appendSlice(t.arena, line);
        try kept.append(t.arena, '\n');
    }
    return kept.items;
}

/// The number of lines of `text` that begin "notice ".
fn noticeCount(text: []const u8) usize {
    var count: usize = 0;
    var it = harness.lines(text);
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "notice ")) count += 1;
    }
    return count;
}

fn contains(list: []const []const u8, item: []const u8) bool {
    for (list) |entry| {
        if (std.mem.eql(u8, entry, item)) return true;
    }
    return false;
}
