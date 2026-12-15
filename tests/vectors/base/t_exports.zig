//! t_exports BUILD_DIR -- BUILD_DIR/tools/check-exports (tools/dev/check-exports.zig) refuses a
//! shared library that exports extra or missing symbols, a list not matching the ABI export
//! count, or a missing/wrong soname: `check-exports eci` to this, and `check-exports api` and
//! `check-exports pe` to theirs as well.
//!
//! Each case builds a small shared library in a temporary tree from made-up symbols, with the
//! version script build.zig would write, and points the check at it via
//! CLARUS_CHECK_ROOT. The libraries are made by `zig cc` (zig from the ZIG variable, else from
//! the path) for x86_64-linux-gnu, or by `zig build-lib` for x86_64-windows-gnu, on any host:
//! the check reads them and never loads them.

const std = @import("std");
const harness = @import("harness");

const Expect = enum { accept, refuse };

const Fixture = struct {
    t: *harness.Test,
    zig: []const u8,
    check: []const u8,
    /// The tree of the case: BUILD_DIR/tests/tmp/t_exports/t.
    root: []const u8,
    fails: usize = 0,

    /// A new tree whose list `list` (src/eci/exports.txt or src/api/exports.txt) is the names
    /// `first` to `last`, with the comments and blank lines a list may have.
    fn tree(f: *Fixture, list: []const u8, first: usize, last: usize) !void {
        std.Io.Dir.cwd().deleteTree(f.t.io, f.root) catch {};
        try f.t.makeDir(f.at("b"));
        try f.write(list, f.t.fmt("# the exported names, one a line\n\n{s}\n   \n# the end\n", .{
            names(f.t, first, last, "{s}\n"),
        }));
    }

    /// b/NAME defining the names `first` to `last`, with `soname` (none if empty), exporting
    /// what the list `map` says, in version node `node` when not empty. It defines one global
    /// function more, which no list has: the engine behind the names.
    fn library(f: *Fixture, name: []const u8, soname: []const u8, first: usize, last: usize, map: []const u8, node: []const u8) !void {
        try f.write("lib.c", f.t.fmt("{s}int notPublished(void); int notPublished(void) {{ return 1; }}\n", .{
            names(f.t, first, last, "int {0s}(void); int {0s}(void) {{ return 0; }}\n"),
        }));
        try f.write("lib.map", try genMap(f, map, node));
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.appendSlice(f.t.arena, &.{
            f.zig,   "cc",                           "-target",                 "x86_64-linux-gnu", "-nostdlib", "-shared",
            "-fPIC", "-Wl,--version-script=lib.map",
            // A name the list has and the library lacks is the case under test, which GNU ld
            // takes and lld refuses without this.
            "-Wl,--undefined-version",
        });
        if (soname.len != 0) try argv.append(f.t.arena, f.t.fmt("-Wl,-soname,{s}", .{soname}));
        try argv.appendSlice(f.t.arena, &.{ "-o", f.t.fmt("b/{s}", .{name}), "lib.c" });
        try f.make(argv.items);
    }

    /// b/NAME, a DLL for x86_64-windows exporting the names `first` to `last`, its version
    /// resource saying ProductName `product`.
    fn dll(f: *Fixture, name: []const u8, product: []const u8, first: usize, last: usize) !void {
        try f.write("dll.c", f.t.fmt(
            \\{s}int notPublished(void) {{ return 1; }}
            \\int DllMainCRTStartup(void *module, unsigned reason, void *reserved) {{ return 1; }}
            \\
        , .{names(f.t, first, last, "__declspec(dllexport) int {0s}(void) {{ return 0; }}\n")}));
        try f.write("dll.rc", f.t.fmt(
            \\#include <winver.h>
            \\VS_VERSION_INFO VERSIONINFO
            \\ FILEVERSION 1,0,0,0
            \\ PRODUCTVERSION 1,0,0,0
            \\ FILETYPE VFT_DLL
            \\BEGIN
            \\    BLOCK "StringFileInfo"
            \\    BEGIN
            \\        BLOCK "040904B0"
            \\        BEGIN
            \\            VALUE "ProductName", "{s}\0"
            \\        END
            \\    END
            \\    BLOCK "VarFileInfo"
            \\    BEGIN
            \\        VALUE "Translation", 0x0409, 0x04B0
            \\    END
            \\END
            \\
        , .{product}));
        try f.make(&.{
            f.zig,            "build-lib",                          "-dynamic",         "-target", "x86_64-windows-gnu",
            "-OReleaseSmall", f.t.fmt("-femit-bin=b/{s}", .{name}), "-fno-emit-implib", "dll.c",   "dll.rc",
        });
    }

    /// Runs a compiler in the tree; a failure is the fixture's.
    fn make(f: *Fixture, argv: []const []const u8) !void {
        const r = f.t.run(argv, .{ .cwd = f.root }) catch |err| switch (err) {
            error.FileNotFound => f.t.skip("t_exports: {s} is not installed", .{f.zig}),
            else => |e| return e,
        };
        if (!r.ok()) {
            f.t.say("FAIL the fixture: {s} would not make a library:", .{f.zig});
            f.indent(r.combined);
            f.fails += 1;
        }
    }

    /// Runs the check on the tree; `text`, if not empty, must be in its complaint.
    fn expect(f: *Fixture, want: Expect, name: []const u8, args: []const []const u8, text: []const u8) !void {
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.append(f.t.arena, f.check);
        try argv.appendSlice(f.t.arena, args);
        const r = try f.t.run(argv.items, .{ .env = &.{.{ .name = "CLARUS_CHECK_ROOT", .value = f.root }} });
        switch (want) {
            .accept => if (!r.ok()) {
                f.t.say("FAIL {s}: a library with nothing wrong was refused:", .{name});
                f.indent(r.combined);
                f.fails += 1;
            },
            .refuse => if (r.ok()) {
                f.t.say("FAIL {s}: accepted", .{name});
                f.fails += 1;
            } else if (text.len != 0 and std.mem.find(u8, r.combined, text) == null) {
                f.t.say("FAIL {s}: refused, but not for the reason expected ('{s}'):", .{ name, text });
                f.indent(r.combined);
                f.fails += 1;
            },
        }
    }

    fn indent(f: *Fixture, text: []const u8) void {
        var it = harness.lines(text);
        while (it.next()) |line| f.t.say("    {s}", .{std.mem.trimEnd(u8, line, "\r")});
    }

    fn write(f: *Fixture, path: []const u8, bytes: []const u8) !void {
        try f.t.write(f.at(path), bytes);
    }

    fn remove(f: *Fixture, path: []const u8) !void {
        try std.Io.Dir.cwd().deleteFile(f.t.io, f.at(path));
    }

    fn at(f: *Fixture, path: []const u8) []const u8 {
        return f.t.fmt("{s}/{s}", .{ f.root, path });
    }
};

/// Made-up names `first` to `last`, madeUp01 and on, each written by `format`.
fn names(t: *const harness.Test, first: usize, last: usize, comptime format: []const u8) []const u8 {
    var text: std.ArrayList(u8) = .empty;
    for (first..last + 1) |i| {
        text.print(t.arena, format, .{t.fmt("madeUp{d:0>2}", .{i})}) catch @panic("out of memory");
    }
    return text.items;
}

/// The version script build.zig writes for the list at `map` (in the tree), in
/// version node `node` when not empty: exactly the listed names global, all else local.
fn genMap(f: *Fixture, map: []const u8, node: []const u8) ![]const u8 {
    const list = try f.t.read(f.at(map));
    var text: std.ArrayList(u8) = .empty;
    try text.print(f.t.arena, "/* generated by tools/dev/gen-map.sh from {s}; do not edit */\n{s}{s}{{\n  global:\n", .{
        map, node, if (node.len != 0) " " else "",
    });
    var it = harness.lines(list);
    while (it.next()) |line| {
        if (std.mem.trim(u8, line, " \t\r\x0b\x0c").len == 0 or line[0] == '#') continue;
        try text.print(f.t.arena, "    {s};\n", .{line});
    }
    try text.appendSlice(f.t.arena, "  local:\n    *;\n};\n");
    return text.items;
}

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_exports");
    const zig = if (t.environ.get("ZIG")) |z| (if (z.len != 0) z else "zig") else "zig";
    var f: Fixture = .{
        .t = &t,
        .zig = zig,
        .check = t.program("tools/check-exports"),
        .root = t.tmpPath("t"),
    };
    const eci_list = "src/eci/exports.txt";
    const eci: []const []const u8 = &.{ "eci", "b" };

    // 0. nothing wrong: the 72 names of the list and no other, under the soname. (The library
    //    holds one global function more; the version script keeps whatever the list does not
    //    name local, which is the half of this the build does.)
    try f.tree(eci_list, 1, 72);
    try f.library("libeci.so.1", "libeci.so.1", 1, 72, eci_list, "");
    try f.expect(.accept, "a library with nothing wrong", eci, "");
    // ... and the build directory may be named from anywhere.
    const full = try std.Io.Dir.cwd().realPathFileAlloc(t.io, f.at("b"), t.arena);
    try f.expect(.accept, "a build directory named in full", &.{ "eci", full }, "");

    // 1. a name too many: the library exports what the list does not have
    try f.tree(eci_list, 1, 72);
    try f.write("more.txt", names(&t, 1, 73, "{s}\n"));
    try f.library("libeci.so.1", "libeci.so.1", 1, 73, "more.txt", "");
    try f.expect(.refuse, "a library that exports a name too many", eci, "> madeUp73");

    // 2. a name too few: the list has what the library does not export
    try f.tree(eci_list, 1, 72);
    try f.library("libeci.so.1", "libeci.so.1", 1, 71, eci_list, "");
    try f.expect(.refuse, "a library that lacks a name", eci, "< madeUp72");
    try f.tree(eci_list, 1, 72);
    try f.write("fewer.txt", names(&t, 2, 72, "{s}\n"));
    try f.library("libeci.so.1", "libeci.so.1", 1, 72, "fewer.txt", "");
    try f.expect(.refuse, "a library that keeps a name to itself", eci, "< madeUp01");

    // 3. a list that is not of 72 names, whatever the library does
    try f.tree(eci_list, 1, 71);
    try f.library("libeci.so.1", "libeci.so.1", 1, 71, eci_list, "");
    try f.expect(.refuse, "a list of 71 names", eci, "lists 71 names, not 72");
    try f.tree(eci_list, 1, 73);
    try f.library("libeci.so.1", "libeci.so.1", 1, 73, eci_list, "");
    try f.expect(.refuse, "a list of 73 names", eci, "lists 73 names, not 72");
    try f.tree(eci_list, 1, 71);
    try f.write(eci_list, t.fmt("{s}madeUp71\n", .{try t.read(f.at(eci_list))}));
    try f.library("libeci.so.1", "libeci.so.1", 1, 71, eci_list, "");
    try f.expect(.refuse, "a list of 72 lines, one name twice", eci, "lists 71 names, not 72");

    // 4. the soname callers load the library by
    try f.tree(eci_list, 1, 72);
    try f.library("libeci.so.1", "libeci.so.2", 1, 72, eci_list, "");
    try f.expect(.refuse, "a library with another soname", eci, "has no soname libeci.so.1");
    try f.tree(eci_list, 1, 72);
    try f.library("libeci.so.1", "libeci.so.10", 1, 72, eci_list, "");
    try f.expect(.refuse, "a library whose soname only begins as it should", eci, "has no soname libeci.so.1");
    try f.tree(eci_list, 1, 72);
    try f.library("libeci.so.1", "", 1, 72, eci_list, "");
    try f.expect(.refuse, "a library with no soname", eci, "has no soname libeci.so.1");

    // 5. nothing to look at
    try f.tree(eci_list, 1, 72);
    try f.expect(.refuse, "no library", eci, "there is no b/libeci.so.1");
    try f.tree(eci_list, 1, 72);
    try f.library("libeci.so.1", "libeci.so.1", 1, 72, eci_list, "");
    try f.remove(eci_list);
    try f.expect(.refuse, "no list", eci, "src/eci/exports.txt");

    // 6. libclarus.so.1 (`check-exports api`): the names of the list, each in CLARUS_1, the
    //    list being the CLARUS_API functions of the header.
    const api_list = "src/api/exports.txt";
    const api: []const []const u8 = &.{ "api", "b" };
    const header = "include/clarus.h";
    const declared = names(&t, 1, 5, "CLARUS_API int {s}(void);\n");
    try f.tree(api_list, 1, 5);
    try f.write(header, declared);
    try f.library("libclarus.so.1", "libclarus.so.1", 1, 5, api_list, "CLARUS_1");
    try f.expect(.accept, "a libclarus with nothing wrong", api, "");
    try f.expect(.accept, "a build directory with nothing wrong", &.{"b"}, "");
    try f.write(header, t.fmt("{s}CLARUS_API const char *madeUp06(int *x);\n", .{declared}));
    try f.expect(.refuse, "a header that declares a function the list lacks", api, "> madeUp06");
    try f.tree(api_list, 1, 5);
    try f.write(header, declared);
    try f.library("libclarus.so.1", "libclarus.so.1", 1, 5, api_list, "");
    try f.expect(.refuse, "a libclarus whose names are in no version node", api, "> madeUp01\n");
    try f.library("libclarus.so.1", "libclarus.so.1", 1, 5, api_list, "CLARUS_2");
    try f.expect(.refuse, "a libclarus whose names are in another node", api, "> madeUp01@@CLARUS_2");
    try f.write("more.txt", names(&t, 1, 6, "{s}\n"));
    try f.library("libclarus.so.1", "libclarus.so.1", 1, 6, "more.txt", "CLARUS_1");
    try f.expect(.refuse, "a libclarus that exports a name too many", api, "> madeUp06@@CLARUS_1");
    try f.library("libclarus.so.1", "libclarus.so", 1, 5, api_list, "CLARUS_1");
    try f.expect(.refuse, "a libclarus with another soname", api, "has no soname libclarus.so.1");
    try f.remove("b/libclarus.so.1");
    try f.expect(.refuse, "no libclarus", api, "there is no b/libclarus.so.1");

    // 7. a DLL (`check-exports pe`): its machine, its exports undecorated, its version resource, and
    //    eci.ini beside it.
    try f.tree("list.txt", 1, 3);
    try f.dll("good.dll", "Clarus", 1, 3);
    const checks: []const []const u8 = &.{
        "pe",     "--machine",      "x64",          "--exports", "list.txt", "--version", "--forbid-product",
        "IBMECI", "--allow-import", "KERNEL32.dll",
    };
    try f.expect(.accept, "a DLL with nothing wrong", concat(&t, checks, &.{"b/good.dll"}), "");
    try f.expect(.refuse, "a DLL for another machine", &.{ "pe", "--machine", "x86", "b/good.dll" }, "FAIL: machine 0x8664/0x20b, wanted x86");
    try f.dll("bad.dll", "ibmeci", 1, 4);
    try f.expect(.refuse, "a DLL that exports a name too many", concat(&t, checks, &.{"b/bad.dll"}), "FAIL: exported and not listed (decorated?): madeUp04");
    try f.expect(.refuse, "a DLL that calls itself IBMECI", concat(&t, checks, &.{"b/bad.dll"}), "FAIL: ProductName is IBMECI");
    try f.expect(.refuse, "a DLL that is not there", &.{ "pe", "b/none.dll" }, "b/none.dll");
    try f.write("b/eci.ini", "[LanguageIndependent]\r\nPath=.\\eci.dll\r\n");
    try f.expect(.accept, "an eci.ini with nothing wrong", &.{ "pe", "--ini", "b/eci.ini", "b/good.dll" }, "");
    try f.write("b/eci.ini", "[LanguageIndependent]\r\nPath=eci.dll\r\n");
    try f.expect(.refuse, "an eci.ini that names the library otherwise", &.{ "pe", "--ini", "b/eci.ini", "b/good.dll" }, "eci.ini does not match expected content");

    if (f.fails != 0) {
        t.say("{d} case(s) failed", .{f.fails});
        std.process.exit(1);
    }
    t.finish("check-exports refuses each of its fixtures and accepts a library with nothing wrong", .{});
}

fn concat(t: *const harness.Test, a: []const []const u8, b: []const []const u8) []const []const u8 {
    return std.mem.concat(t.arena, []const u8, &.{ a, b }) catch @panic("out of memory");
}
