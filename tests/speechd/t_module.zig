//! t_module BUILD_DIR -- the Speech Dispatcher output module (speechd/), driven over its protocol
//! with no server and no sound device, and held against what clarus says for the same text and
//! settings: the handshake and the voice list, a message with index marks, STOP and PAUSE in the
//! middle of one, the server's voice type and rate, pitch, range and volume, a voice by name, an
//! unknown language, a character and a key, the spelling and punctuation modes, the optional
//! configuration file. tests/speechd/driver.c plays the server's side.
//!
//! The module is BUILD_DIR/sd_clarus, which the build makes on Linux against a Speech Dispatcher
//! installation (`zig build -Dspeechd=PREFIX`); without it, and on any other system, the test
//! skips. The driver, a POSIX program, is BUILD_DIR/tests/speechd/driver, which the build makes
//! beside the module. A build directory without it has it compiled here by the C compiler CC
//! names, or else by `zig cc` (zig from the ZIG variable, else from the path), with the sanitizer
//! the build was made with (CLARUS_SANITIZE) and with -Werror when WERROR is set.

const builtin = @import("builtin");
const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_module");
    const clarus = t.program("clarus");
    const probe = t.tmpPath("probe.wav");
    const r = t.run(&.{ clarus, "-o", probe, "probe" }, .{}) catch null;
    if (r == null or !r.?.ok() or t.size(probe) <= 44)
        t.skip("clarus: the engine is not implemented yet", .{});
    // The module and its driver are programs of Linux: Speech Dispatcher is not there elsewhere.
    if (builtin.os.tag != .linux) t.skip("speech-dispatcher is not installed", .{});
    const module = t.fmt("{s}/sd_clarus", .{t.build});
    if (!t.exists(module)) t.skip("speech-dispatcher's module library is not installed", .{});

    // The build makes the driver with the library's flags and sanitizer and puts it in the build
    // directory; a build directory laid out by hand has it compiled here, as the script did.
    var driver = t.fmt("{s}/tests/speechd/driver", .{t.build});
    if (!t.exists(driver)) {
        driver = t.tmpPath("driver");
        try compileDriver(&t, driver);
    }
    const d = try t.run(&.{ driver, module, clarus, t.tmp }, .{});
    t.echo(d.combined);
    if (!d.ok()) fail("the module");
}

fn fail(comptime what: []const u8) noreturn {
    std.debug.print("FAIL: " ++ what ++ "\n", .{});
    std.process.exit(1);
}

/// Compiles tests/speechd/driver.c to `driver` with the C compiler of the tests, the sanitizer
/// CLARUS_SANITIZE names (thread or undefined) and -Werror when WERROR is set.
fn compileDriver(t: *harness.Test, driver: []const u8) !void {
    var argv: std.ArrayList([]const u8) = .empty;
    try argv.appendSlice(t.arena, try t.cCompiler());
    try argv.appendSlice(t.arena, &.{
        "-std=c11",
        "-D_POSIX_C_SOURCE=200809L",
        "-Wall",
        "-Wextra",
        "-Wpedantic",
        "-Wshadow",
        "-Wstrict-prototypes",
        "-Wmissing-prototypes",
        "-Wvla",
    });
    const werror: []const u8 = t.environ.get("WERROR") orelse "";
    if (werror.len != 0) try argv.append(t.arena, "-Werror");
    try argv.appendSlice(t.arena, &.{ "-O1", "-g" });
    const sanitize = t.environ.get("CLARUS_SANITIZE") orelse "";
    if (std.mem.eql(u8, sanitize, "undefined")) {
        try argv.appendSlice(t.arena, &.{ "-fsanitize=undefined", "-fno-sanitize-recover=undefined" });
    } else if (std.mem.eql(u8, sanitize, "thread")) {
        try argv.append(t.arena, "-fsanitize=thread");
    }
    try argv.appendSlice(t.arena, &.{ "tests/speechd/driver.c", "-o", driver });
    const cc = t.run(argv.items, .{}) catch |err| switch (err) {
        error.FileNotFound => t.skip("zig is not installed", .{}),
        else => |e| return e,
    };
    t.echo(cc.combined);
    if (!cc.ok()) fail("the driver does not build");
}
