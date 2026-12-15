//! t_layers BUILD_DIR -- BUILD_DIR/tools/check-layers (tools/dev/check-layers.zig) refuses invalid
//! includes: an include of a header from a disallowed layer, another module's private header, or
//! anything other than the public header of its interface or same-directory headers from a program
//! or interface test (tools/dev/layers.txt): clarus.h for cli/ and tests/api/, eci.h for cli/eci/
//! and tests/eci/.
//!
//! Each case creates a small temporary source tree and points the checker at it via
//! CLARUS_CHECK_ROOT.

const std = @import("std");
const harness = @import("harness");

const Expect = enum { accept, refuse };

const Fixture = struct {
    t: *harness.Test,
    check: []const u8,
    /// The tree of the case: BUILD_DIR/tests/tmp/t_layers/t.
    root: []const u8,
    fails: usize = 0,

    /// A new tree, to do one thing wrong in: five modules, two language directories, two
    /// programs, and two tests.
    fn tree(f: *Fixture) !void {
        std.Io.Dir.cwd().deleteTree(f.t.io, f.root) catch {};
        try f.write("tools/dev/layers.txt",
            \\# directory : may include from
            \\base    : plat.h
            \\seam    : base
            \\engine  : base seam
            \\# the layers that see the published headers
            \\api     : clarus.h base engine
            \\eci     : eci.h base engine
            \\lang/*  : base seam
            \\
        );
        try f.src("include/clarus.h", &.{});
        try f.src("include/eci.h", &.{});
        try f.src("src/base/base.h", &.{"<stdint.h>"});
        try f.src("src/base/a.c", &.{ "base/base.h", "plat.h", "<stdio.h>" });
        try f.src("src/seam/s.h", &.{"base/base.h"});
        try f.src("src/seam/s_int.h", &.{"seam/s.h"});
        try f.src("src/seam/s.c", &.{ "seam/s.h", "seam/s_int.h", "base/base.h" });
        try f.src("src/engine/engine.h", &.{"seam/s.h"});
        try f.src("src/engine/trace.h", &.{"engine/engine.h"});
        try f.src("src/engine/e.c", &.{ "engine/engine.h", "engine/trace.h", "seam/s.h", "base/base.h" });
        try f.src("src/api/engine.c", &.{ "clarus.h", "base/base.h", "engine/engine.h" });
        try f.src("src/eci/api.c", &.{ "eci.h", "base/base.h", "engine/engine.h" });
        try f.src("lang/en/src/en.h", &.{"base/base.h"});
        try f.src("lang/en/src/word.c", &.{ "en.h", "seam/s.h" });
        try f.write("lang/xx/module.zon",
            \\// lang/xx: shares the sources of en, and no other.
            \\.{
            \\    .shared = .{"en"},
            \\}
            \\
        );
        try f.src("lang/xx/src/xx.h", &.{"en.h"});
        try f.src("lang/xx/src/lang_xx.c", &.{ "xx.h", "en.h", "base/base.h" });
        try f.src("cli/clarus.c", &.{ "clarus.h", "<stdio.h>" });
        try f.src("tests/api/table.h", &.{"clarus.h"});
        try f.src("tests/api/t_a.c", &.{ "clarus.h", "table.h", "<string.h>" });
        try f.src("cli/eci/common.h", &.{"eci.h"});
        try f.src("cli/eci/clarus-events.c", &.{ "eci.h", "common.h", "<stdio.h>" });
        try f.src("tests/eci/t_e.c", &.{ "eci.h", "<string.h>" });
        // What the check does not hold to any layer: unit tests and developer programs.
        try f.src("tests/unit/t_seam_x.c", &.{ "seam/s_int.h", "engine/trace.h", "eci.h", "clarus.h" });
        try f.src("tools/dev/clarus-thing.c", &.{ "engine/trace.h", "seam/s_int.h" });
    }

    /// A source file that includes just those, each as "..." unless written <...>.
    fn src(f: *Fixture, path: []const u8, includes: []const []const u8) !void {
        var text: std.ArrayList(u8) = .empty;
        const arena = f.t.arena;
        for (includes) |inc| {
            if (std.mem.startsWith(u8, inc, "<"))
                try text.print(arena, "#include {s}\n", .{inc})
            else
                try text.print(arena, "#include \"{s}\"\n", .{inc});
        }
        const name = try arena.dupe(u8, std.fs.path.basename(path));
        for (name) |*c| switch (c.*) {
            'a'...'z', '0'...'9' => {},
            else => c.* = '_',
        };
        try text.print(arena, "int placeholder_{s};\n", .{name});
        try f.write(path, text.items);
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

    /// Runs the check on the tree; `text`, if not empty, must be in its complaint.
    fn expect(f: *Fixture, want: Expect, name: []const u8, text: []const u8) !void {
        const r = try f.t.run(&.{f.check}, .{ .env = &.{.{ .name = "CLARUS_CHECK_ROOT", .value = f.root }} });
        const out = f.t.fmt("{s}{s}", .{ r.stdout, r.stderr });
        switch (want) {
            .accept => if (!r.ok()) {
                f.t.say("FAIL {s}: a tree with nothing wrong was refused:", .{name});
                f.indent(out);
            },
            .refuse => if (r.ok()) {
                f.t.say("FAIL {s}: accepted", .{name});
                f.fails += 1;
            } else if (text.len != 0 and std.mem.find(u8, out, text) == null) {
                f.t.say("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ name, text });
                f.indent(out);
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

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_layers");
    var f: Fixture = .{ .t = &t, .check = t.program("tools/check-layers"), .root = t.tmpPath("t") };

    // 0. nothing wrong
    try f.tree();
    try f.expect(.accept, "a tree with nothing wrong", "");

    // 1. a module that includes from a layer above it or beside it, in a source or in a header
    try f.tree();
    try f.src("src/base/a.c", &.{ "base/base.h", "seam/s.h" });
    try f.expect(.refuse, "the lowest layer includes the one above", "src/base/a.c includes \"seam/s.h\"");
    try f.tree();
    try f.src("src/seam/s.h", &.{ "base/base.h", "engine/engine.h" });
    try f.expect(.refuse, "a header includes from a layer above", "src/seam/s.h includes \"engine/engine.h\"");
    try f.tree();
    try f.src("src/engine/e.c", &.{ "engine/engine.h", "eci.h" });
    try f.expect(.refuse, "the core includes the published header", "src/engine/e.c includes \"eci.h\"");
    try f.tree();
    try f.src("src/engine/e.c", &.{ "engine/engine.h", "clarus.h" });
    try f.expect(.refuse, "the core includes the API's header", "src/engine/e.c includes \"clarus.h\"");
    try f.tree();
    try f.src("src/api/engine.c", &.{ "clarus.h", "eci.h" });
    try f.expect(.refuse, "the API's layer includes the ECI header", "src/api/engine.c includes \"eci.h\"");
    try f.tree();
    try f.src("src/seam/s.c", &.{"s.h"});
    try f.expect(.refuse, "a module's own header by bare name", "src/seam/s.c includes \"s.h\"");
    try f.tree();
    try f.src("src/seam/s.c", &.{"../engine/engine.h"});
    try f.expect(.refuse, "a path that climbs out of the module", "src/seam/s.c includes \"../engine/engine.h\"");
    // ... however the directive is spaced.
    try f.tree();
    try f.append("src/base/a.c", "  #   include   \"seam/s.h\"   /* indented */\n");
    try f.expect(.refuse, "an include with blanks in it", "src/base/a.c includes \"seam/s.h\"");
    try f.tree();
    try f.append("src/base/a.c", "\t#\tinclude\t\"seam/s.h\"\n");
    try f.expect(.refuse, "an include with tabs in it", "src/base/a.c includes \"seam/s.h\"");
    try f.tree();
    try f.append("src/base/a.c", "#include\"seam/s.h\"\n");
    try f.expect(.refuse, "an include with no blank in it", "src/base/a.c includes \"seam/s.h\"");

    // 2. a directory of src/ the rule does not know
    try f.tree();
    try f.src("src/newmod/n.c", &.{"base/base.h"});
    try f.expect(.refuse, "a module with no line in the rule", "src/newmod has no line in tools/dev/layers.txt");

    // 3. another module's private header; the tracing header from the layer of the interface
    try f.tree();
    try f.src("src/engine/e.c", &.{ "engine/engine.h", "seam/s_int.h" });
    try f.expect(.refuse, "another module's private header", "src/engine/e.c includes \"seam/s_int.h\", which is private to src/seam");
    try f.tree();
    try f.src("src/eci/api.c", &.{ "eci.h", "engine/trace.h" });
    try f.expect(.refuse, "the tracing header from the interface's layer", "src/eci/api.c includes engine/trace.h");
    try f.tree();
    try f.src("src/api/engine.c", &.{ "clarus.h", "engine/trace.h" });
    try f.expect(.refuse, "the tracing header from the API's layer", "src/api/engine.c includes engine/trace.h");

    // 4. a language: what the rule allows, and by bare name only what its directory has or shares
    try f.tree();
    try f.src("lang/xx/src/lang_xx.c", &.{ "xx.h", "engine/engine.h" });
    try f.expect(.refuse, "a language that includes the engine", "lang/xx/src/lang_xx.c includes \"engine/engine.h\"");
    try f.tree();
    try f.write("lang/xx/module.zon", "// shares nothing\n.{\n    .shared = .{},\n}\n");
    try f.expect(.refuse, "a header of a directory the language does not share", "lang/xx/src/lang_xx.c includes \"en.h\"");
    try f.tree();
    try f.src("lang/en/src/word.c", &.{ "en.h", "xx.h" });
    try f.expect(.refuse, "a shared directory that includes a header of a language", "lang/en/src/word.c includes \"xx.h\"");
    try f.tree();
    try f.src("lang/xx/src/lang_xx.c", &.{ "xx.h", "seam/s_int.h" });
    try f.expect(.refuse, "a language that includes a private header", "which is private to src/seam");
    try f.tree();
    try withoutLanguages(&f);
    try f.expect(.refuse, "a rule with no line for the languages", "lang/* has no line in tools/dev/layers.txt");

    // 5. a program and an interface test see the published header of their interface and
    //    same-directory headers only
    try f.tree();
    try f.src("cli/clarus.c", &.{ "clarus.h", "base/base.h" });
    try f.expect(.refuse, "a program that includes a header of the core", "cli/clarus.c includes \"base/base.h\"");
    try f.tree();
    try f.src("cli/clarus.c", &.{ "clarus.h", "eci.h" });
    try f.expect(.refuse, "a program of the API that includes the ECI header", "cli/clarus.c includes \"eci.h\"");
    try f.tree();
    try f.src("cli/eci/clarus-events.c", &.{ "eci.h", "clarus.h" });
    try f.expect(.refuse, "an ECI program that includes the API's header", "cli/eci/clarus-events.c includes \"clarus.h\"");
    try f.tree();
    try f.src("cli/eci/clarus-events.c", &.{ "eci.h", "engine/engine.h" });
    try f.expect(.refuse, "an ECI program that includes a header of the core", "cli/eci/clarus-events.c includes \"engine/engine.h\"");
    try f.tree();
    try f.src("tests/api/t_a.c", &.{ "clarus.h", "engine/engine.h" });
    try f.expect(.refuse, "an interface test that includes a header of the core", "tests/api/t_a.c includes \"engine/engine.h\"");
    try f.tree();
    try f.src("tests/api/t_a.c", &.{ "clarus.h", "eci.h" });
    try f.expect(.refuse, "an API test that includes the ECI header", "tests/api/t_a.c includes \"eci.h\"");
    try f.tree();
    try f.src("tests/eci/t_e.c", &.{ "eci.h", "clarus.h" });
    try f.expect(.refuse, "an ECI test that includes the API's header", "tests/eci/t_e.c includes \"clarus.h\"");
    try f.tree();
    try f.src("tests/api/t_a.c", &.{ "clarus.h", "../unit/test.h" });
    try f.expect(.refuse, "an interface test that includes the unit tests' harness", "tests/api/t_a.c includes \"../unit/test.h\"");
    try f.tree();
    try f.src("tests/api/t_a.c", &.{ "clarus.h", "missing.h" });
    try f.expect(.refuse, "an interface test that includes a header its directory lacks", "tests/api/t_a.c includes \"missing.h\"");
    try f.tree();
    try f.src("tests/api/table.h", &.{ "clarus.h", "base/base.h" });
    try f.expect(.refuse, "a header of the interface tests that includes the core", "tests/api/table.h includes \"base/base.h\"");
    try f.tree();
    try f.src("cli/clarus.c", &.{ "clarus.h", "table.h" });
    try f.src("cli/table.h", &.{"clarus.h"});
    try f.expect(.accept, "a program that includes a header of its own directory", "");
    try f.tree();
    try f.src("cli/eci/clarus-events.c", &.{ "eci.h", "../table.h" });
    try f.expect(.refuse, "an ECI program that includes a header of cli/", "cli/eci/clarus-events.c includes \"../table.h\"");
    try f.tree();
    try f.src("cli/clarus.c", &.{ "clarus.h", "missing.h" });
    try f.expect(.refuse, "a program that includes a header its directory lacks", "cli/clarus.c includes \"missing.h\"");
    try f.tree();
    try f.src("cli/clarus.c", &.{ "clarus.h", "table.h" });
    try f.src("cli/table.h", &.{ "clarus.h", "base/base.h" });
    try f.expect(.refuse, "a header of the programs that includes the core", "cli/table.h includes \"base/base.h\"");

    // 6. no rule at all
    try f.tree();
    try std.Io.Dir.cwd().deleteFile(t.io, f.at("tools/dev/layers.txt"));
    try f.expect(.refuse, "a tree with no rule", "tools/dev/layers.txt");

    if (f.fails != 0) {
        t.say("{d} case(s) failed", .{f.fails});
        std.process.exit(1);
    }
    t.finish("check-layers refuses each of its fixtures and accepts a clean tree", .{});
}

/// The rule without its lines for the languages (grep -v '^lang').
fn withoutLanguages(f: *Fixture) !void {
    var kept: std.ArrayList(u8) = .empty;
    var it = harness.lines(try f.t.read(f.at("tools/dev/layers.txt")));
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "lang")) continue;
        try kept.print(f.t.arena, "{s}\n", .{line});
    }
    try f.write("tools/dev/layers.txt", kept.items);
}
