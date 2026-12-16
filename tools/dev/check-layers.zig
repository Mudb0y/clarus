//! check-layers [BUILD_DIR] -- enforce the module include DAG defined in tools/dev/layers.txt (and
//! documented in docs/DESIGN.md).
//!
//! Only quoted includes are looked at: "dir/file.h" names a module of src/, "clarus.h" and "eci.h"
//! the published headers; <...> is the C library and the platform.
//! CLARUS_CHECK_ROOT, if set, names another directory to check in place of the checkout: the
//! fixtures of tests/vectors/base/t_layers.zig are small trees this program must refuse.

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;

const rules_path = "tools/dev/layers.txt";

/// What lang/<tag>/module.zon says of a language.
const Module = struct {
    /// The directories of lang/ whose src/ the language's sources are compiled with.
    shared: []const []const u8 = &.{},
};

/// What sh's `for x in $words` splits on.
const ifs = " \t\n";

/// What `[[:space:]]` matches in the C locale.
const space = " \t\n\x0b\x0c\r";

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    if (init.environ_map.get("CLARUS_CHECK_ROOT")) |root| if (root.len != 0) {
        std.process.setCurrentPath(io, root) catch |err| {
            std.debug.print("check-layers: {s}: {t}\n", .{ root, err });
            std.process.exit(1);
        };
    };
    var c: Check = .{ .arena = init.arena.allocator(), .io = io };
    if (!c.isFile(rules_path)) {
        std.debug.print("check-layers: {s}, the include rule, is missing\n", .{rules_path});
        std.process.exit(1);
    }
    c.rules = try c.read(rules_path);
    try c.modules();
    try c.languages();
    try c.programs();
    if (c.failed) std.process.exit(1);
    var buffer: [64]u8 = undefined;
    var w = Io.File.stdout().writerStreaming(io, &buffer);
    try w.interface.writeAll("check-layers: ok\n");
    try w.interface.flush();
}

const Check = struct {
    arena: Allocator,
    io: Io,
    rules: []const u8 = "",
    failed: bool = false,
    /// What each language's module.zon was read as, so that each is read once.
    shared: std.StringHashMapUnmanaged([]const []const u8) = .empty,

    /// src/<dir>/*: own directory, plus what the rules allow.
    fn modules(c: *Check) !void {
        var dirs = try c.glob("src", "", .directory);
        // A pattern that matches nothing stands for itself, as in sh.
        if (dirs.len == 0) dirs = &.{"src/*"};
        for (dirs) |dir| {
            const d = std.fs.path.basename(dir);
            const allow = c.allowedFor(d) orelse {
                c.complain("src/{s} has no line in {s}", .{ d, rules_path });
                continue;
            };
            const sources = try c.glob(dir, ".c", .file);
            const headers = try c.glob(dir, ".h", .file);
            for ([_][]const []const u8{ sources, headers }) |files| for (files) |f| {
                for (try c.includesOf(f)) |inc| {
                    const top = topOf(inc);
                    if (!std.mem.eql(u8, top, d) and !contains(allow, top))
                        c.complain("{s} includes \"{s}\"", .{ f, inc });
                    if ((std.mem.eql(u8, d, "eci") or std.mem.eql(u8, d, "api")) and
                        std.mem.eql(u8, inc, "engine/trace.h"))
                        c.complain("{s} includes engine/trace.h (tools and tests only)", .{f});
                    c.privateOk(f, inc, d);
                }
            };
        }
    }

    /// lang/<dir>/src/*: what the rules allow, plus, by bare name and only by bare name, a header
    /// of the file's own directory or of a directory that shares its sources with the file's
    /// language. Which directories those are is what the build's include path is made from:
    /// `.shared` in lang/<tag>/module.zon (build.zig compiles lang/<tag>/src with -Ilang/<d>/src
    /// for each). A shared directory (lang/en) has no module.zon and sees its own headers only.
    fn languages(c: *Check) !void {
        const allow = c.allowedFor("lang/*") orelse allow: {
            c.complain("lang/* has no line in {s}", .{rules_path});
            break :allow &.{};
        };
        const langs = try c.glob("lang", "", .any);
        for ([_][]const u8{ ".c", ".h" }) |suffix| {
            // Language-specific acoustic models obey the model layer's rules.
            for (langs) |lang| {
                const dir = c.fmt("{s}/model", .{lang});
                for (try c.glob(dir, suffix, .file)) |f| {
                    for (try c.includesOf(f)) |inc| {
                        const top = topOf(inc);
                        const ok = if (std.mem.findScalar(u8, inc, '/') == null)
                            c.isFile(c.fmt("{s}/{s}", .{ dir, inc }))
                        else
                            std.mem.eql(u8, top, "model") or contains(c.allowedFor("model") orelse &.{}, top);
                        if (!ok) c.complain("{s} includes \"{s}\"", .{ f, inc });
                        c.privateOk(f, inc, "");
                    }
                }
            }
            // sh sorts the matches of lang/*/src/*.c as whole paths.
            var files: std.ArrayList([]const u8) = .empty;
            for (langs) |lang| try files.appendSlice(c.arena, try c.glob(c.fmt("{s}/src", .{lang}), suffix, .file));
            std.mem.sort([]const u8, files.items, {}, lessThan);
            for (files.items) |f| {
                const own = topOf(f["lang/".len..]);
                for (try c.includesOf(f)) |inc| {
                    const ok = if (std.mem.findScalar(u8, inc, '/') != null)
                        contains(allow, topOf(inc))
                    else ok: {
                        if (c.isFile(c.fmt("lang/{s}/src/{s}", .{ own, inc }))) break :ok true;
                        for (try c.sharedOf(own)) |d| {
                            if (c.isFile(c.fmt("lang/{s}/src/{s}", .{ d, inc }))) break :ok true;
                        }
                        break :ok false;
                    };
                    if (!ok) c.complain("{s} includes \"{s}\"", .{ f, inc });
                    c.privateOk(f, inc, "");
                }
            }
        }
    }

    /// The programs and the interface tests: the one public header of their interface from
    /// include/ (clarus.h for cli/ and tests/api/, eci.h for cli/eci/ and tests/eci/), plus
    /// headers of their own directory by bare name.
    fn programs(c: *Check) !void {
        const dirs = [_][]const u8{ "cli", "tests/api", "cli/eci", "tests/eci" };
        for (dirs) |dir| for ([_][]const u8{ ".c", ".h" }) |suffix| {
            const public = if (std.mem.endsWith(u8, dir, "eci")) "eci.h" else "clarus.h";
            for (try c.glob(dir, suffix, .file)) |f| {
                for (try c.includesOf(f)) |inc| {
                    if (std.mem.eql(u8, inc, public)) continue;
                    if (std.mem.findScalar(u8, inc, '/') == null and
                        c.isFile(c.fmt("{s}/{s}", .{ dir, inc }))) continue;
                    c.complain("{s} includes \"{s}\"", .{ f, inc });
                }
            }
        };
    }

    /// A module's private header (<dir>/<name>_int.h) is included only from inside src/<dir>.
    /// (The module's own unit tests may include it too; they are not checked.)
    fn privateOk(c: *Check, f: []const u8, inc: []const u8, own: []const u8) void {
        // sh's pattern */*_int.h: a '/' somewhere before the suffix.
        if (!std.mem.endsWith(u8, inc, "_int.h")) return;
        if (std.mem.findScalar(u8, inc[0 .. inc.len - "_int.h".len], '/') == null) return;
        const top = topOf(inc);
        if (!std.mem.eql(u8, top, own))
            c.complain("{s} includes \"{s}\", which is private to src/{s}", .{ f, inc, top });
    }

    fn complain(c: *Check, comptime format: []const u8, args: anytype) void {
        std.debug.print("check-layers: " ++ format ++ "\n", args);
        c.failed = true;
    }

    /// The words after "KEY :" in the rules, from every line whose key is `key`; null if no line
    /// has it.
    fn allowedFor(c: *Check, key: []const u8) ?[]const []const u8 {
        var words: std.ArrayList([]const u8) = .empty;
        var found = false;
        var it = lines(c.rules);
        while (it.next()) |raw| {
            const line = std.mem.trimEnd(u8, raw, "\r");
            if (std.mem.startsWith(u8, line, "#")) continue;
            var fields = std.mem.splitScalar(u8, line, ':');
            const k = fields.first();
            const value = fields.next() orelse continue;
            if (!eqlWithoutBlanks(k, key)) continue;
            found = true;
            var w = std.mem.tokenizeAny(u8, value, ifs);
            while (w.next()) |word| words.append(c.arena, word) catch oom();
        }
        return if (found) words.items else null;
    }

    /// Each quoted include of a file, split into words as sh splits them.
    fn includesOf(c: *Check, path: []const u8) ![]const []const u8 {
        var incs: std.ArrayList([]const u8) = .empty;
        var it = lines(try c.read(path));
        while (it.next()) |line| {
            const inc = quotedInclude(std.mem.trimEnd(u8, line, "\r")) orelse continue;
            var w = std.mem.tokenizeAny(u8, inc, ifs);
            while (w.next()) |word| try incs.append(c.arena, word);
        }
        return incs.items;
    }

    /// The directories lang/<tag>/module.zon says the language shares its sources with; none
    /// when it has no module.zon. A module.zon that is not of that form is a failure.
    fn sharedOf(c: *Check, tag: []const u8) ![]const []const u8 {
        const entry = try c.shared.getOrPut(c.arena, tag);
        if (!entry.found_existing) entry.value_ptr.* = try c.readShared(tag);
        return entry.value_ptr.*;
    }

    fn readShared(c: *Check, tag: []const u8) ![]const []const u8 {
        const path = c.fmt("lang/{s}/module.zon", .{tag});
        if (!c.isFile(path)) return &.{};
        const source = try Io.Dir.cwd().readFileAllocOptions(c.io, path, c.arena, .unlimited, .of(u8), 0);
        var diagnostics: std.zon.parse.Diagnostics = undefined;
        const module = std.zon.parse.fromSlice(Module, .{
            .gpa = c.arena,
            .arena = c.arena,
            .source = source,
            .diagnostics = &diagnostics,
        }) catch |err| switch (err) {
            error.OutOfMemory => return err,
            error.ParseZon => {
                c.complain("{f}", .{diagnostics.fmt(path)});
                return &.{};
            },
        };
        return module.shared;
    }

    const Kind = enum { file, directory, any };

    /// What sh's DIR/*SUFFIX matches, in name order: the entries of a directory whose names end
    /// in `suffix` and do not begin with '.', of the kind given (following symbolic links, as
    /// sh's -f does), as paths; none if the directory cannot be opened.
    fn glob(c: *Check, dir: []const u8, suffix: []const u8, kind: Kind) ![]const []const u8 {
        var handle = Io.Dir.cwd().openDir(c.io, dir, .{ .iterate = true }) catch return &.{};
        defer handle.close(c.io);
        var paths: std.ArrayList([]const u8) = .empty;
        var it = handle.iterate();
        while (try it.next(c.io)) |entry| {
            if (std.mem.startsWith(u8, entry.name, ".")) continue;
            if (!std.mem.endsWith(u8, entry.name, suffix)) continue;
            const path = c.fmt("{s}/{s}", .{ dir, entry.name });
            switch (kind) {
                .file => if (!c.isFile(path)) continue,
                .directory => if (!c.isDir(path)) continue,
                .any => {},
            }
            try paths.append(c.arena, path);
        }
        std.mem.sort([]const u8, paths.items, {}, lessThan);
        return paths.items;
    }

    fn isFile(c: *Check, path: []const u8) bool {
        const stat = Io.Dir.cwd().statFile(c.io, path, .{}) catch return false;
        return stat.kind == .file;
    }

    fn isDir(c: *Check, path: []const u8) bool {
        const stat = Io.Dir.cwd().statFile(c.io, path, .{}) catch return false;
        return stat.kind == .directory;
    }

    fn read(c: *Check, path: []const u8) ![]u8 {
        return Io.Dir.cwd().readFileAlloc(c.io, path, c.arena, .unlimited);
    }

    fn fmt(c: *Check, comptime format: []const u8, args: anytype) []const u8 {
        return std.fmt.allocPrint(c.arena, format, args) catch oom();
    }
};

/// What the line names if it is `#include "..."`, however blanks space it out:
/// ^[[:space:]]*#[[:space:]]*include[[:space:]]*"([^"]*)".
fn quotedInclude(line: []const u8) ?[]const u8 {
    var rest = std.mem.trimStart(u8, line, space);
    if (!std.mem.startsWith(u8, rest, "#")) return null;
    rest = std.mem.trimStart(u8, rest[1..], space);
    if (!std.mem.startsWith(u8, rest, "include")) return null;
    rest = std.mem.trimStart(u8, rest["include".len..], space);
    if (!std.mem.startsWith(u8, rest, "\"")) return null;
    rest = rest[1..];
    const end = std.mem.findScalar(u8, rest, '"') orelse return null;
    return rest[0..end];
}

/// The lines of a text file. A line's CR is left to the caller to drop: Git Bash's sed and awk,
/// which the shell script runs on Windows, read a CRLF checkout's lines without it.
fn lines(text: []const u8) std.mem.SplitIterator(u8, .scalar) {
    return std.mem.splitScalar(u8, text, '\n');
}

/// The part of a path before its first '/', or all of it.
fn topOf(path: []const u8) []const u8 {
    const end = std.mem.findScalar(u8, path, '/') orelse path.len;
    return path[0..end];
}

/// Whether `a` with its blanks removed is `b`.
fn eqlWithoutBlanks(a: []const u8, b: []const u8) bool {
    var i: usize = 0;
    for (a) |byte| {
        if (byte == ' ' or byte == '\t') continue;
        if (i == b.len or b[i] != byte) return false;
        i += 1;
    }
    return i == b.len;
}

fn contains(words: []const []const u8, word: []const u8) bool {
    for (words) |w| if (std.mem.eql(u8, w, word)) return true;
    return false;
}

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn oom() noreturn {
    @panic("out of memory");
}
