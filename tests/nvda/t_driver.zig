//! t_driver BUILD_DIR -- the NVDA add-on's synthesizer driver (nvda/addon/synthDrivers/clarus),
//! run on this machine with NVDA's modules replaced by tests/nvda/stub and its binding loading the
//! build's shared library (libclarus.so.1, or clarus.dll on Windows): the binding's structures
//! held to clarus.h (tests/nvda/layout.c), and the driver's audio and indexes held to what clarus
//! writes for the same text (tests/nvda/t_driver.py). Skipped where there is no Python 3.
//!
//! Python is python3, else python (on Windows, python first, then python3 and py -3). The
//! build stages the C layout probe for Python's machine. A manually staged test can compile
//! it with CC, or with zig cc for the interpreter's architecture.
//!
//! On Windows, Python loads the build's clarus.dll, so its architecture has to be the library's;
//! a Python of another one cannot, and the test skips. When CLARUS_NVDA_ADDON names the add-on
//! (`zig build nvda-addon` makes it, a .nvda-addon file, or the directory it unpacks to), or
//! BUILD_DIR/nvda/clarus.nvda-addon is there (`zig build test-nvda` puts it there), the driver is
//! also run from the add-on, finding its own clarus.dll, in each Windows Python that
//! CLARUS_WINPYTHON32, CLARUS_WINPYTHON64 and CLARUS_WINPYTHONARM64 name (each a directory holding python.exe, as
//! NVDA's are 32-bit up to 2025 and 64-bit after), against the clarus program of this build, whose
//! samples are every target's.
//!
//! A library built with ThreadSanitizer cannot be loaded into a Python built without it
//! (CLARUS_SANITIZE=thread); Zig's UndefinedBehaviorSanitizer is linked into the library itself,
//! and needs nothing loaded first.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;
const harness = @import("harness");

const windows = builtin.os.tag == .windows;

/// A Python, and the machine it runs code of.
const Python = struct {
    argv: []const []const u8,
    /// "x86", "x64" or "arm64" on Windows, as the add-on names its directories; "" elsewhere.
    arch: []const u8,
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_driver");
    const python = try findPython(&t) orelse t.skip("python3 is not installed", .{});
    const clarus = t.program("clarus");
    const probe = t.tmpPath("probe.wav");
    const r = t.run(&.{ clarus, "-o", probe, "probe" }, .{}) catch null;
    if (r == null or !r.?.ok() or t.size(probe) <= 44)
        t.skip("clarus: the engine is not implemented yet", .{});
    if (std.mem.eql(u8, t.environ.get("CLARUS_SANITIZE") orelse "", "thread"))
        t.skip("a Python built with ThreadSanitizer is not installed", .{});
    if (windows) {
        const lib = dllArch(&t, t.fmt("{s}/clarus.dll", .{t.build}));
        if (!std.mem.eql(u8, lib, python.arch))
            t.skip("t_driver: a Python of the library's architecture ({s}) is not installed", .{lib});
    }

    var failed = !try runDriver(&t, python, null);
    if (windows) {
        // `zig build test-nvda` puts the add-on it builds at BUILD_DIR/nvda/clarus.nvda-addon.
        const built_addon = t.fmt("{s}/nvda/clarus.nvda-addon", .{t.build});
        const addon_given = t.environ.get("CLARUS_NVDA_ADDON") orelse
            if (t.exists(built_addon)) built_addon else null;
        if (addon_given) |addon_path| {
            const addon = try unpackAddon(&t, addon_path);
            for ([_][]const u8{ "CLARUS_WINPYTHON32", "CLARUS_WINPYTHON64", "CLARUS_WINPYTHONARM64" }) |name| {
                const dir = t.environ.get(name) orelse continue;
                const exe = t.fmt("{s}/python.exe", .{dir});
                const p = try describe(&t, &.{exe}) orelse {
                    std.debug.print("FAIL: {s}: {s} is not a Python 3\n", .{ name, exe });
                    failed = true;
                    continue;
                };
                if (!try runDriver(&t, p, addon)) {
                    std.debug.print("FAIL: the driver in {s} Windows Python\n", .{p.arch});
                    failed = true;
                }
            }
        }
    }
    std.process.exit(if (failed) 1 else 0);
}

/// Runs the driver with the C layout probe for this Python. Keep the fallback for a manually
/// staged test (and the option to compile the probe with CC).
fn runDriver(t: *harness.Test, python: Python, addon: ?[]const u8) !bool {
    const name = t.fmt("layout{s}{s}{s}", .{
        if (python.arch.len != 0) "-" else "",
        python.arch,
        harness.exe_suffix,
    });
    const staged = t.fmt("{s}/tests/nvda/{s}", .{ t.build, name });
    var layout = staged;
    if (t.environ.get("CC") != null or !t.exists(staged)) {
        layout = t.tmpPath(name);
        if (!try compileLayout(t, python, layout)) return false;
    }

    var argv: std.ArrayList([]const u8) = .empty;
    try argv.appendSlice(t.arena, python.argv);
    try argv.appendSlice(t.arena, &.{ "-B", "tests/nvda/t_driver.py", t.build, layout });
    if (addon) |dir| try argv.append(t.arena, dir);
    t.say("t_driver: running the {s}Python driver test ({s})", .{
        if (python.arch.len != 0) t.fmt("{s} ", .{python.arch}) else "",
        if (addon != null) "add-on" else "build tree",
    });
    const r = try t.run(argv.items, .{});
    t.echo(r.combined);
    return r.ok();
}

fn compileLayout(t: *harness.Test, python: Python, layout: []const u8) !bool {
    var argv: std.ArrayList([]const u8) = .empty;
    if (t.environ.get("CC")) |cc| {
        var it = std.mem.tokenizeAny(u8, cc, " \t");
        while (it.next()) |word| try argv.append(t.arena, word);
    }
    if (argv.items.len == 0) {
        try argv.appendSlice(t.arena, &.{ t.environ.get("ZIG") orelse "zig", "cc" });
        if (windows) try argv.appendSlice(t.arena, &.{ "-target", zigTarget(python.arch) });
    }
    try argv.appendSlice(t.arena, &.{ "-Iinclude", "tests/nvda/layout.c", "-o", layout });
    t.say("t_driver: compiling the header layout probe", .{});
    const cc = t.run(argv.items, .{}) catch |err| switch (err) {
        error.FileNotFound => t.skip("zig is not installed", .{}),
        else => |e| return e,
    };
    t.echo(cc.combined);
    return cc.ok();
}

/// Prefer the interpreter selected by setup-python on Windows.
fn findPython(t: *harness.Test) !?Python {
    const candidates: []const []const []const u8 = if (windows)
        &.{ &.{"python"}, &.{"python3"}, &.{ "py", "-3" } }
    else
        &.{ &.{"python3"}, &.{"python"} };
    for (candidates) |argv| {
        if (try describe(t, argv)) |python| return python;
    }
    return null;
}

/// The Python that `argv` starts, if it starts one of version 3. (On Windows, python3 may be the
/// system's stand-in that offers the Store's Python and exits with an error: that is none.)
fn describe(t: *harness.Test, argv: []const []const u8) !?Python {
    const script =
        \\import struct, sys
        \\v = sys.version.upper()
        \\a = "arm64" if "ARM64" in v or "AARCH64" in v else "x64" if struct.calcsize("P") == 8 else "x86"
        \\print(sys.version_info[0], a)
    ;
    const command = try std.mem.concat(t.arena, []const u8, &.{ argv, &.{ "-c", script } });
    const r = t.run(command, .{}) catch return null;
    if (!r.ok()) return null;
    var words = std.mem.tokenizeAny(u8, r.stdout, " \r\n");
    if (!std.mem.eql(u8, words.next() orelse "", "3")) return null;
    const arch = words.next() orelse return null;
    return .{ .argv = argv, .arch = if (windows) try t.arena.dupe(u8, arch) else "" };
}

/// The architecture of a Windows DLL, from the machine of its PE header, as the add-on names it;
/// "unknown" for anything else.
fn dllArch(t: *const harness.Test, path: []const u8) []const u8 {
    const bytes = t.read(path) catch return "unknown";
    if (bytes.len < 0x40) return "unknown";
    const pe = std.mem.readInt(u32, bytes[0x3c..0x40], .little);
    if (bytes.len < pe + 6 or !std.mem.eql(u8, bytes[pe..][0..4], "PE\x00\x00")) return "unknown";
    return switch (std.mem.readInt(u16, bytes[pe + 4 ..][0..2], .little)) {
        0x014c => "x86",
        0x8664 => "x64",
        0xaa64 => "arm64",
        else => "unknown",
    };
}

fn zigTarget(arch: []const u8) []const u8 {
    if (std.mem.eql(u8, arch, "x86")) return "x86-windows-gnu";
    if (std.mem.eql(u8, arch, "arm64")) return "aarch64-windows-gnu";
    return "x86_64-windows-gnu";
}

/// The directory of the unpacked add-on: `path` itself if it is a directory, else the .nvda-addon
/// file (a zip) unpacked under the test's directory.
fn unpackAddon(t: *harness.Test, path: []const u8) ![]const u8 {
    if (Io.Dir.cwd().openDir(t.io, path, .{})) |dir| {
        dir.close(t.io);
        return path;
    } else |_| {}
    const dest = t.tmpPath("addon");
    try t.makeDir(dest);
    var out = try Io.Dir.cwd().openDir(t.io, dest, .{});
    defer out.close(t.io);
    var file = try Io.Dir.cwd().openFile(t.io, path, .{});
    defer file.close(t.io);
    var buffer: [4096]u8 = undefined;
    var reader = file.reader(t.io, &buffer);
    // Names that differ only in case are one file on Windows: the first is kept, as Windows would
    // keep one of them.
    var entries = try std.zip.Iterator.init(&reader);
    var name: [std.fs.max_path_bytes]u8 = undefined;
    while (try entries.next()) |entry| {
        entry.extract(&reader, .{}, &name, out) catch |err| switch (err) {
            error.PathAlreadyExists => t.say("t_driver: the add-on has {s} twice", .{name[0..entry.filename_len]}),
            else => |e| return e,
        };
    }
    return dest;
}
