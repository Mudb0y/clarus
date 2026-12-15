//! t_recode BUILD_DIR -- UTF-8 to Windows-1252 and passthrough recoding of the ECI programs
//! (cli/eci/claruscommon.h), held by tests/cli/recode_check.c.
//!
//! The check is compiled by the C compiler CC names, or else by `zig cc` (zig from the ZIG
//! variable, else from the path). It runs in a build made with -Deci, as the ECI layer's other
//! tests do, and skips without one.

const std = @import("std");
const harness = @import("harness");
const lib = @import("lib.zig");

pub fn main(init: std.process.Init) !void {
    var c = try lib.Cli.init(init, "t_recode");
    const t = &c.t;
    if (!t.exists(c.events)) t.skip("t_recode: clarus-events is not implemented yet", .{});

    const recode = c.path("recode" ++ harness.exe_suffix);
    var argv: std.ArrayList([]const u8) = .empty;
    try argv.appendSlice(t.arena, try t.cCompiler());
    const flags: []const []const u8 = &.{ "-std=c11", "-Wall", "-Wextra", "-Icli/eci", "-Iinclude" };
    try argv.appendSlice(t.arena, flags);
    try argv.appendSlice(t.arena, &.{ "-o", recode, "tests/cli/recode_check.c" });
    const cc = t.run(argv.items, .{}) catch |err| switch (err) {
        error.FileNotFound => t.skip("t_recode: zig is not installed", .{}),
        else => |e| return e,
    };
    t.echo(cc.combined);
    if (!cc.ok()) c.fail("does not compile", .{});
    const r = try c.run(&.{recode}, .{});
    t.echo(r.combined);
    if (!r.ok()) c.fail("the conversion is wrong", .{});
    t.say("ok", .{});
}
