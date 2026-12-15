//! The Linux package of a build, as packaging/t_linux_install.zig and t_linux_module.zig find
//! it: BUILD_DIR/dist/clarus-linux-ARCH.tar.gz (what `zig build dist` makes for a Linux target),
//! for ARCH the architecture of this machine, so that what the package holds runs here natively.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;
const harness = @import("harness");

/// The architecture of this machine, as a package names it.
pub const arch = @tagName(builtin.cpu.arch);

/// The path of the package of this machine's architecture; skips the test where there is none:
/// off Linux, or when the build made none.
pub fn find(t: *harness.Test) []const u8 {
    if (builtin.os.tag != .linux) t.skip("{s}: the Linux package is not installed", .{t.name});
    const path = t.fmt("{s}/dist/clarus-linux-{s}.tar.gz", .{ t.build, arch });
    if (!t.exists(path))
        t.skip("{s}: the package {s} (zig build dist) is not implemented yet", .{ t.name, path });
    return path;
}

/// Unpacks a package (one directory, clarus/) into `dir`, as `tar xzf` did: the executables
/// keep their executable bit and the link lib/libclarus.so stays a link.
pub fn unpack(t: *harness.Test, path: []const u8, dir: []const u8) !void {
    var file = try Io.Dir.cwd().openFile(t.io, path, .{});
    defer file.close(t.io);
    var buffer: [4096]u8 = undefined;
    var reader = file.reader(t.io, &buffer);
    var window: [std.compress.flate.max_window_len]u8 = undefined;
    var gzip: std.compress.flate.Decompress = .init(&reader.interface, .gzip, &window);
    try t.makeDir(dir);
    var out = try Io.Dir.cwd().openDir(t.io, dir, .{});
    defer out.close(t.io);
    try std.tar.extract(t.io, out, &gzip.reader, .{ .mode_mode = .executable_bit_only });
}
