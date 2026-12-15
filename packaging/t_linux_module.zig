//! t_linux_module BUILD_DIR -- the Speech Dispatcher module of a Linux package: sd_clarus of
//! BUILD_DIR/dist/clarus-linux-ARCH.tar.gz (linux_package.zig) unpacked, driven over its protocol
//! by tests/speechd/driver.c as tests/speechd/t_module.zig drives the module of the build, and held
//! against the build's clarus. The module runs as it would on another system: from the unpacked
//! package, finding its own libclarus.so.1 through $ORIGIN/../../lib and Speech Dispatcher's
//! module library where the loader finds it (or in $CLARUS_LINUX_SPEECHD/lib, a Speech Dispatcher
//! installed elsewhere). It is for the package of this machine's architecture; it skips off
//! Linux, where the build made no package, and where Speech Dispatcher's module library is not
//! installed.

const builtin = @import("builtin");
const std = @import("std");
const harness = @import("harness");
const linux_package = @import("linux_package.zig");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_linux_module");
    const tarball = linux_package.find(&t);
    if (builtin.os.tag == .linux) try check(&t, tarball);
}

fn check(t: *harness.Test, tarball: []const u8) !void {
    const driver = t.program("tests/speechd/driver");
    if (!t.exists(driver))
        t.skip("t_linux_module: the protocol driver {s} (tests/speechd/driver.c) is not implemented yet", .{driver});
    linux_package.unpack(t, tarball, t.tmp) catch |err| t.fatal("the package does not unpack: {t}", .{err});
    const module = t.tmpPath("clarus/libexec/speech-dispatcher-modules/sd_clarus");
    if (!t.exists(module)) t.fatal("there is no {s}", .{module});

    var env: std.ArrayList(harness.Test.Env) = .empty;
    if (t.environ.get("CLARUS_LINUX_SPEECHD")) |speechd| {
        const path = if (t.environ.get("LD_LIBRARY_PATH")) |rest|
            t.fmt("{s}/lib:{s}", .{ speechd, rest })
        else
            t.fmt("{s}/lib", .{speechd});
        try env.append(t.arena, .{ .name = "LD_LIBRARY_PATH", .value = path });
    } else if (!loaderHas(t, "libspeechd_module.so.0")) {
        t.skip("t_linux_module: Speech Dispatcher's module library (libspeechd_module.so.0, " ++
            "Speech Dispatcher 0.12 or later) is not installed", .{});
    }
    const work = t.tmpPath("driver");
    try t.makeDir(work);
    const r = try t.run(&.{ driver, module, t.program("clarus"), work }, .{ .env = env.items });
    if (!r.ok()) {
        std.debug.print("{s}", .{r.combined});
        t.fatal("the module of the {s} package", .{linux_package.arch});
    }
    t.finish("the module of the {s} package speaks as this machine's clarus", .{linux_package.arch});
}

/// Whether the dynamic loader's cache (`ldconfig -p`) has a library.
fn loaderHas(t: *harness.Test, soname: []const u8) bool {
    for ([_][]const u8{ "ldconfig", "/sbin/ldconfig" }) |ldconfig| {
        const r = t.run(&.{ ldconfig, "-p" }, .{}) catch continue;
        if (!r.ok()) continue;
        return std.mem.find(u8, r.stdout, t.fmt("{s} ", .{soname})) != null;
    }
    return false;
}
