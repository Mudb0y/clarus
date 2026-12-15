//! t_backend BUILD_DIR -- test clarus-datac backend pluggability and authored dict provenance
//! rules.
//!
//! Rebuilds clarus-datac with `zig build` from a copy of build.zig, build.zig.zon and the sources
//! it reads, made under the build directory, with a standalone mock backend
//! tools/datac/kind_dict.c for `dict` in place of the tree's own, verifying automatic backend
//! discovery, section compilation, dump output, and citation provenance checks for authored dict
//! files.
//!
//! zig is the ZIG variable, else zig on the path; without either the test skips. The copy builds
//! the step `host` (the host tools alone) where the build has one, else the whole of its default
//! install step, for which it has a stand-in language, lang/zz, with no data and no front end: a
//! build has at least one language, and the tree's own would be compiled by the mock back end.
//! The copy keeps its cache in its own directory.

const std = @import("std");
const Io = std.Io;
const harness = @import("harness");

/// What the build reads of the tree, copied as it is.
const tree_dirs: []const []const u8 = &.{ "src", "include", "port", "cli", "tools/datac", "tools/dev", "tools/gen" };
const tree_files: []const []const u8 = &.{ "build.zig", "build.zig.zon", "nvda/manifest.ini.in" };

const mock_backend =
    \\/* A stand-in back end for the kind `dict`, written by tests/vectors/pack/t_backend.zig: every
    \\   line "KEY<tab>TRANSLATION[<tab>cite:<key>]" is an entry, and the section "dict/main" is the
    \\   entries as text. It uses nothing but tools/datac/datac.h, as a back end of another package
    \\   would. */
    \\#include <stdio.h>
    \\#include <string.h>
    \\
    \\#include "datac.h"
    \\
    \\static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
    \\{
    \\    int errors = clarus_datac_errors(dc);
    \\    size_t cap = 1, len = 0;
    \\    char *text;
    \\
    \\    for (int i = 0; i < nfile; i++)
    \\        for (int j = 0; j < file[i]->nline; j++)
    \\            cap += file[i]->line[j].len + 2;
    \\    text = clarus_datac_alloc(dc, cap);
    \\    for (int i = 0; i < nfile; i++)
    \\        for (int j = 0; j < file[i]->nline; j++) {
    \\            clarus_datac_line *l = &file[i]->line[j];
    \\            char *fld[4];
    \\            int nf;
    \\
    \\            if (strchr(l->text, '\t') == NULL)
    \\                continue;                       /* by the published format, not an entry */
    \\            nf = clarus_datac_split(l->text, fld, 4);
    \\            if (nf < 2 || nf > 3) {
    \\                clarus_datac_error(dc, file[i], l->no, "an entry is a key, a translation and perhaps a citation");
    \\                continue;
    \\            }
    \\            if (clarus_datac_need_cite(dc, file[i], l->no, nf == 3 ? fld[2] : NULL) != 0)
    \\                continue;
    \\            len += (size_t)sprintf(text + len, "%s=%s\n", fld[0], fld[1]);
    \\        }
    \\    if (clarus_datac_errors(dc) != errors)
    \\        return -1;
    \\    return clarus_datac_emit(dc, "dict/main", text, len, 0, 7);
    \\}
    \\
    \\static void dump(const clarus_pack *p, const char *arg)
    \\{
    \\    const clarus_pk_dirent *d = clarus_pack_find(p, "dict/main");
    \\
    \\    (void)arg;
    \\    if (d != NULL)
    \\        fwrite(clarus_pack_data(p, d), 1, d->size, stdout);
    \\}
    \\
    \\const clarus_datac_kind clarus_datac_kind_dict = { "dict", CLARUS_DP_WORDS, compile, dump };
    \\
;

/// The stand-in language of the copy: its pack is the build's empty one.
const stand_in_language =
    \\/* lang/zz: a stand-in language with no data and no front end, written by
    \\   tests/vectors/pack/t_backend.zig so that the copy has a language to build. */
    \\#include <stddef.h>
    \\
    \\#include "lang/lang.h"
    \\
    \\extern const unsigned char clarus_pack_zz[];
    \\extern const size_t clarus_pack_zz_size;
    \\extern const clarus_lang clarus_lang_zz;
    \\
    \\const clarus_lang clarus_lang_zz = {
    \\    CLARUS_LANG_ABI, 0x00990000u, "zz", clarus_pack_zz, &clarus_pack_zz_size, NULL, NULL
    \\};
    \\
;

var fail = false;
var n: usize = 0;

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_backend");
    const tree = t.tmpPath("tree");
    const root = t.tmpPath("root");
    try t.makeDir(t.fmt("{s}/notices/cite", .{root}));

    // ---- the copy, and the back end dropped into it ----------------------------------------------
    for (tree_dirs) |dir| try copyTree(&t, dir, t.fmt("{s}/{s}", .{ tree, dir }));
    for (tree_files) |file| try copyFile(&t, file, t.fmt("{s}/{s}", .{ tree, file }));
    try t.write(t.fmt("{s}/tools/datac/kind_dict.c", .{tree}), mock_backend);
    try t.write(t.fmt("{s}/lang/zz/module.zon", .{tree}), ".{}\n");
    try t.write(t.fmt("{s}/lang/zz/src/lang_zz.c", .{tree}), stand_in_language);
    // The build looks for tests below tests/ and for none of it; an empty directory has none.
    try t.makeDir(t.fmt("{s}/tests", .{tree}));

    n += 1;
    const zig = t.environ.get("ZIG") orelse "zig";
    const steps = t.run(&.{ zig, "build", "-l", "-Dlangs=zz" }, .{ .cwd = tree }) catch |err| switch (err) {
        error.FileNotFound => t.skip("t_backend: zig is not installed", .{}),
        else => |e| return e,
    };
    // The host tools are held to -Dwerror. Until the build has a step for them alone, its default
    // install step is run, which builds the library and programs of the stand-in language too:
    // they are not this test's (a debug core with -Dwerror fails on a frame larger than
    // -Wframe-larger-than allows), so the compiler is taken as built when the copy, which started
    // empty, has it.
    const host_step = hasStep(steps.stdout, "host");
    const argv: []const []const u8 = if (host_step)
        &.{ zig, "build", "host", "-Dlangs=zz", "-Dwerror" }
    else
        &.{ zig, "build", "install", "-Dlangs=zz", "-Dwerror" };
    const made = try t.run(argv, .{ .cwd = tree });
    try t.write(t.tmpPath("make.log"), made.combined);
    const new = t.fmt("{s}/zig-out/host/clarus-datac{s}", .{ tree, harness.exe_suffix });
    if (if (host_step) !made.ok() else !t.exists(new)) {
        t.say("FAIL the compiler does not build with a back end dropped in:", .{});
        indentTail(&t, made.combined, 20);
        t.say("t_backend: nothing else can be tried", .{});
        std.process.exit(1);
    }

    // ---- found -----------------------------------------------------------------------------------
    n += 1;
    const new_kinds = (try t.run(&.{ new, "--kinds" }, .{})).stdout;
    if (!harness.hasLine(new_kinds, "dict")) {
        t.say("FAIL the new compiler does not list the kind dict:", .{});
        indent(&t, new_kinds);
        fail = true;
    }
    n += 1;
    // every kind the tree's own compiler has is still there
    const old_kinds = (try t.run(&.{ t.program("host/clarus-datac"), "--kinds" }, .{})).stdout;
    var kinds = std.mem.tokenizeAny(u8, old_kinds, " \t\r\n");
    while (kinds.next()) |kind| {
        if (!harness.hasLine(new_kinds, kind)) {
            t.say("FAIL the new compiler has lost the kind {s}", .{kind});
            fail = true;
        }
    }

    // ---- and used --------------------------------------------------------------------------------
    try t.write(t.fmt("{s}/notices/LICENCES", .{root}), "PD-test\n");
    try t.write(t.fmt("{s}/notices/setx.txt", .{root}), "Name: set x\nVersion: 1\nLicence: PD-test\nUsed for: tests\n");
    try t.write(
        t.fmt("{s}/notices/cite/old1890.txt", .{root}),
        "Citation: A. Author, A Pronouncing Dictionary, 1890.\nStatus: public-domain\n",
    );
    try t.write(
        t.fmt("{s}/notices/cite/new2001.txt", .{root}),
        "Citation: B. Author, A Dictionary, 2001.\nStatus: in-copyright\n",
    );

    const d = t.tmpPath("d/lang/enus/data");
    const f = t.tmpPath("d/tests/vectors/m/packs/p");
    try t.makeDir(d);
    try t.makeDir(f);
    const c: Compiler = .{ .t = &t, .new = new, .root = root };

    const open = try c.mk(d, "main-open.dict", "enus", "open-data", "setx 1.0 PD-test", &.{}, "tomato\ttxmeYFo\nQv\tquevin\n");
    n += 1;
    const pack = t.tmpPath("open.pack");
    const compiled = try t.run(&.{ new, "--root", root, "-o", pack, open }, .{});
    if (compiled.ok()) {
        // The dump is text, which standard output on Windows writes with CR LF.
        const dumped = try t.run(&.{ new, "--dump", pack, "--as", "dict" }, .{});
        const text = try std.mem.replaceOwned(u8, t.arena, dumped.combined, "\r\n", "\n");
        if (!std.mem.eql(u8, text, "tomato=txmeYFo\nQv=quevin\n")) {
            t.say("FAIL the dropped-in back end's section is not what it wrote:", .{});
            indent(&t, dumped.combined);
            fail = true;
        }
        n += 1;
        const directory = try t.run(&.{ new, "--dump", pack }, .{});
        if (!hasSectionLine(directory.stdout)) {
            t.say("FAIL the pack's directory has not the section as the back end emitted it:", .{});
            indent(&t, directory.stdout);
            fail = true;
        }
    } else {
        t.say("FAIL a dictionary of open data is refused by the dropped-in back end:", .{});
        indent(&t, compiled.stderr);
        fail = true;
    }

    // ---- a hand-written pronunciation says where it was taken from -------------------------------
    const rule: []const []const u8 = &.{ "cite old1890", "rule every entry of the letter T" };
    const hand = try c.mk(d, "main-hand.dict", "enus", "authored", rule[0], rule[1..], "tomato\ttxmeYFo\tcite:old1890\nQv\tquevin\tcite:old1890\n");
    n += 1;
    const checked = try t.run(&.{ new, "--root", root, "--check", hand }, .{});
    if (!checked.ok()) {
        t.say("FAIL hand-written entries, each with its citation: refused:", .{});
        indent(&t, checked.combined);
        fail = true;
    }
    try c.refuse(
        "a hand-written entry with no citation",
        "main-nocite.dict:8: a hand-written pronunciation must say where it was taken from",
        try c.mk(d, "main-nocite.dict", "enus", "authored", rule[0], rule[1..], "tomato\ttxmeYFo\tcite:old1890\nQv\tquevin\n"),
    );
    try c.refuse(
        "a last field that is no citation",
        "main-notcite.dict:7: a hand-written pronunciation must say where it was taken from",
        try c.mk(d, "main-notcite.dict", "enus", "authored", rule[0], rule[1..], "tomato\ttxmeYFo\tsee the dictionary\n"),
    );
    try c.refuse(
        "an entry from a source nothing registers",
        "main-unreg.dict:7: cited source 'nobody1999' is not registered",
        try c.mk(d, "main-unreg.dict", "enus", "authored", rule[0], rule[1..], "tomato\ttxmeYFo\tcite:nobody1999\n"),
    );
    try c.refuse(
        "an entry from a source in copyright",
        "main-copy.dict:7: source 'new2001' is in copyright",
        try c.mk(d, "main-copy.dict", "enus", "authored", rule[0], rule[1..], "tomato\ttxmeYFo\tcite:new2001\n"),
    );
    try c.refuse(
        "an entry from a source in copyright, in a file of another origin",
        "main-open2.dict:6: source 'new2001' is in copyright",
        try c.mk(d, "main-open2.dict", "enus", "open-data", "setx 1.0 PD-test", &.{}, "tomato\ttxmeYFo\tcite:new2001\n"),
    );
    try c.refuse(
        "a citation of nothing",
        "main-empty.dict:7: a citation begins with the key of its source",
        try c.mk(d, "main-empty.dict", "enus", "authored", rule[0], rule[1..], "tomato\ttxmeYFo\tcite:\n"),
    );
    // A made-up language has made-up words: in a fixture pack an entry needs no source. One that
    // names a source is held to the registry all the same.
    const fx = try c.mk(f, "main-fx.dict", "zz", "authored", "own invention", &.{}, "zzyx\tzIks\n");
    n += 1;
    const made_up = try t.run(&.{ new, "--root", root, "--check", fx }, .{});
    if (!made_up.ok()) {
        t.say("FAIL a made-up entry in a fixture pack: refused:", .{});
        indent(&t, made_up.combined);
        fail = true;
    }
    try c.refuse(
        "a made-up entry that cites what nothing registers",
        "main-fx2.dict:6: cited source 'nobody1999' is not registered",
        try c.mk(f, "main-fx2.dict", "zz", "authored", "own invention", &.{}, "zzyx\tzIks\tcite:nobody1999\n"),
    );

    if (fail) std.process.exit(1);
    t.say("t_backend: {d} cases with a back end that was dropped in and found", .{n});
}

/// The compiler built in the copy, and the root of the notices it checks against.
const Compiler = struct {
    t: *harness.Test,
    new: []const u8,
    root: []const u8,

    /// Writes a dictionary DIR/NAME with the header of LANG, ORIGIN and SOURCE, the further
    /// header lines `more`, and the entries; returns its path.
    fn mk(
        c: Compiler,
        dir: []const u8,
        name: []const u8,
        lang: []const u8,
        origin: []const u8,
        source: []const u8,
        more: []const []const u8,
        entries: []const u8,
    ) ![]const u8 {
        const t = c.t;
        var text: std.ArrayList(u8) = .empty;
        try text.print(t.arena, "#: clarus-data 1\n#: kind dict\n#: lang {s}\n#: origin {s}\n#: source {s}\n", .{
            lang, origin, source,
        });
        for (more) |line| try text.print(t.arena, "#: {s}\n", .{line});
        try text.appendSlice(t.arena, entries);
        const path = t.fmt("{s}/{s}", .{ dir, name });
        try t.write(path, text.items);
        return path;
    }

    /// The compiler refuses the file (status 1), saying `fragment`.
    fn refuse(c: Compiler, what: []const u8, fragment: []const u8, file: []const u8) !void {
        const t = c.t;
        n += 1;
        const r = try t.run(&.{ c.new, "--root", c.root, "--check", file }, .{});
        if (r.status != 1) {
            t.say("FAIL {s}: exit status {?d} where a refusal (1) was expected", .{ what, r.status });
            indent(t, r.combined);
            fail = true;
            return;
        }
        if (std.mem.find(u8, r.combined, fragment) == null) {
            t.say("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ what, fragment });
            indent(t, r.combined);
            fail = true;
        }
    }
};

/// Whether `zig build -l` lists the step `name`.
fn hasStep(list: []const u8, name: []const u8) bool {
    var it = harness.allLines(list);
    while (it.next()) |line| {
        var words = std.mem.tokenizeScalar(u8, line, ' ');
        if (std.mem.eql(u8, words.next() orelse "", name)) return true;
    }
    return false;
}

/// ^section dict/main  *offset [0-9]* size 25 count 0 schema 0x00000007$
fn hasSectionLine(text: []const u8) bool {
    var it = harness.allLines(text);
    while (it.next()) |line| {
        const rest = std.mem.cutPrefix(u8, line, "section dict/main ") orelse continue;
        const after = std.mem.cutPrefix(u8, std.mem.trimStart(u8, rest, " "), "offset ") orelse continue;
        const digits = std.mem.findNone(u8, after, "0123456789") orelse after.len;
        if (std.mem.eql(u8, after[digits..], " size 25 count 0 schema 0x00000007")) return true;
    }
    return false;
}

/// Prints a text a line each, indented by four spaces, as `sed 's/^/    /'` did.
fn indent(t: *const harness.Test, text: []const u8) void {
    var it = harness.allLines(text);
    while (it.next()) |line| t.say("    {s}", .{line});
}

/// The last `count` lines of a text, indented.
fn indentTail(t: *const harness.Test, text: []const u8, count: usize) void {
    var total: usize = 0;
    var it = harness.allLines(text);
    while (it.next()) |_| total += 1;
    var skip = total -| count;
    it = harness.allLines(text);
    while (it.next()) |line| {
        if (skip != 0) {
            skip -= 1;
            continue;
        }
        t.say("    {s}", .{line});
    }
}

fn copyFile(t: *const harness.Test, from: []const u8, to: []const u8) !void {
    if (std.fs.path.dirname(to)) |dir| try t.makeDir(dir);
    try Io.Dir.copyFile(Io.Dir.cwd(), from, Io.Dir.cwd(), to, t.io, .{});
}

/// Copies the directory `from` and everything in it to `to`.
fn copyTree(t: *const harness.Test, from: []const u8, to: []const u8) !void {
    try t.makeDir(to);
    var src = try Io.Dir.cwd().openDir(t.io, from, .{ .iterate = true });
    defer src.close(t.io);
    var dest = try Io.Dir.cwd().openDir(t.io, to, .{});
    defer dest.close(t.io);
    var walker = try src.walk(t.arena);
    defer walker.deinit();
    while (try walker.next(t.io)) |entry| switch (entry.kind) {
        .directory => try dest.createDirPath(t.io, entry.path),
        .file => try Io.Dir.copyFile(src, entry.path, dest, entry.path, t.io, .{}),
        else => {},
    };
}
