//! What the CLI tests written in Zig share. A test begins with `Cli.init`, which reads the build
//! directory and makes the test's own directory, and ends at its first failure, which prints
//! "FAIL: what" on standard error.
//!
//! The CLI writes its text (help, lists, events) in the system's text mode, so that on Windows its
//! lines end in CR LF; `harness.allLines` gives them without either, as sh's tools see them on
//! POSIX. Waves are binary and are compared as they are.

const std = @import("std");
const harness = @import("harness");

pub const Cli = struct {
    t: harness.Test,
    /// BUILD_DIR/clarus.
    clarus: []const u8,
    /// BUILD_DIR/clarus-events, the ECI layer's driver, in a build made with -Deci.
    events: []const u8,

    pub fn init(process: std.process.Init, name: []const u8) !Cli {
        const t = try harness.Test.init(process, name);
        return .{ .t = t, .clarus = t.program("clarus"), .events = t.program("clarus-events") };
    }

    /// A path under the test's own directory.
    pub fn path(c: *const Cli, name: []const u8) []const u8 {
        return c.t.tmpPath(name);
    }

    /// Runs a program to its end; see `harness.Test.run`.
    pub fn run(c: *Cli, argv: []const []const u8, options: harness.Test.RunOptions) !harness.Test.Result {
        return c.t.run(argv, options);
    }

    /// Runs a program and ends the test with `what` unless it exits 0.
    pub fn runOk(
        c: *Cli,
        argv: []const []const u8,
        options: harness.Test.RunOptions,
        comptime what: []const u8,
        args: anytype,
    ) !harness.Test.Result {
        const r = try c.t.run(argv, options);
        if (!r.ok()) c.fail(what, args);
        return r;
    }

    /// Ends the test as a failure.
    pub fn fail(c: *const Cli, comptime what: []const u8, args: anytype) noreturn {
        _ = c;
        std.debug.print("FAIL: " ++ what ++ "\n", args);
        std.process.exit(1);
    }

    /// Skips the test (status 77) when engine creation or plain-text reading is unimplemented.
    pub fn needEngine(c: *Cli) !void {
        const probe = c.path("probe.wav");
        const r = c.t.run(&.{ c.clarus, "-o", probe, "probe" }, .{}) catch
            c.t.skip("clarus: the engine is not implemented yet", .{});
        if (!r.ok()) c.t.skip("clarus: the engine is not implemented yet", .{});
        if (c.t.size(probe) <= 44) c.t.skip("clarus: reading plain text is not implemented yet", .{});
    }

    /// Runs the command, its output discarded, and checks its exit status.
    pub fn expectStatus(c: *Cli, want: u8, argv: []const []const u8) !void {
        const r = try c.t.run(argv, .{});
        if (r.status != want) {
            const command = try std.mem.join(c.t.arena, " ", argv);
            c.fail("'{s}' exited {s}, wanted {d}", .{ command, c.t.statusText(r.status, "with no status (it did not exit)"), want });
        }
    }

    /// The canonical 44-byte header, and a length that matches it.
    pub fn wavOk(c: *const Cli, file: []const u8) void {
        const bytes = c.t.read(file) catch "";
        if (bytes.len < 4 or !std.mem.eql(u8, bytes[0..4], "RIFF")) c.fail("{s}: no RIFF", .{file});
        if (bytes.len < 12 or !std.mem.eql(u8, bytes[8..12], "WAVE")) c.fail("{s}: no WAVE", .{file});
        if (bytes.len < 44) c.fail("{s}: shorter than a header", .{file});
        const riff = std.mem.readInt(u32, bytes[4..8], .little);
        const data = std.mem.readInt(u32, bytes[40..44], .little);
        if (riff != bytes.len - 8) c.fail("{s}: RIFF length {d}, file is {d}", .{ file, riff, bytes.len });
        if (data != bytes.len - 44) c.fail("{s}: data length {d}, file is {d}", .{ file, data, bytes.len });
        const format = std.mem.readInt(u16, bytes[20..22], .little);
        const channels = std.mem.readInt(u16, bytes[22..24], .little);
        if (format != 1 or channels != 1) c.fail("{s}: format and channels ' {d} {d}'", .{ file, format, channels });
        const bits = std.mem.readInt(u16, bytes[34..36], .little);
        if (bits != 16) c.fail("{s}: {d} bits", .{ file, bits });
    }

    /// The rate in a wave's header; null when the file has no header to hold it.
    pub fn wavRate(c: *const Cli, file: []const u8) ?u32 {
        const bytes = c.t.read(file) catch return null;
        if (bytes.len < 28) return null;
        return std.mem.readInt(u32, bytes[24..28], .little);
    }

    /// The samples after a 44-byte header, counted from the file's length.
    pub fn wavSamples(c: *const Cli, file: []const u8) i64 {
        return @divTrunc(@as(i64, @intCast(c.t.size(file))) - 44, 2);
    }

    /// Whether two files hold the same bytes, as `cmp` says.
    pub fn same(c: *const Cli, a: []const u8, b: []const u8) bool {
        return c.t.same(a, b);
    }

    /// Whether a file holds `bytes`.
    pub fn holds(c: *const Cli, file: []const u8, bytes: []const u8) bool {
        const got = c.t.read(file) catch return false;
        return std.mem.eql(u8, got, bytes);
    }
};

/// Field `n` (from 1, as awk and cut count) of a tab-separated line, or "" when it has fewer.
pub fn field(line: []const u8, n: usize) []const u8 {
    var fields = std.mem.splitScalar(u8, line, '\t');
    var i: usize = 1;
    while (fields.next()) |f| : (i += 1) {
        if (i == n) return f;
    }
    return "";
}

/// The number of tab-separated fields of a line, as awk -F'\t' counts them (none in an empty
/// line).
pub fn fieldCount(line: []const u8) usize {
    if (line.len == 0) return 0;
    return std.mem.count(u8, line, "\t") + 1;
}

/// Whether every byte of `text` is one of `set` (and there is at least one when `nonempty`).
pub fn allOf(text: []const u8, set: []const u8, nonempty: bool) bool {
    if (nonempty and text.len == 0) return false;
    for (text) |byte| {
        if (std.mem.findScalar(u8, set, byte) == null) return false;
    }
    return true;
}

pub const digits = "0123456789";
