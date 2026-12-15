//! t_linux_install BUILD_DIR -- the installer of a Linux package: BUILD_DIR/dist/clarus-linux-ARCH.tar.gz
//! (linux_package.zig) unpacked, and its install run as a user runs it, into directories of the
//! test's own. It checks that --dry-run changes nothing; what an install puts where; that the
//! installed clarus finds the installed library and speaks as this build's clarus; that
//! pkg-config reads the installed clarus.pc; that nothing is written anywhere else (Speech
//! Dispatcher's configuration above all); that --uninstall takes it all away again; and that
//! DESTDIR puts it all under DESTDIR with the paths of the real places. Run as root, every install
//! goes under a DESTDIR, so that the test never changes this machine's loader. It is for the
//! package of this machine's architecture; it skips off Linux and where the build made no package.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;
const harness = @import("harness");
const linux_package = @import("linux_package.zig");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_linux_install");
    const tarball = linux_package.find(&t);
    if (builtin.os.tag == .linux) try check(&t, tarball);
}

/// The names in the test's directory that are not "everything else": the unpacked package and
/// what install is told to fill.
const own = [_][]const u8{ "clarus", "wav", "prefix", "modules", "root" };

fn check(t: *harness.Test, tarball: []const u8) !void {
    // The test's directory as an absolute path, which install's options and the paths of its
    // result are written with.
    const T = if (std.fs.path.isAbsolute(t.tmp))
        t.tmp
    else
        t.fmt("{s}/{s}", .{ try std.process.currentPathAlloc(t.io, t.arena), t.tmp });
    linux_package.unpack(t, tarball, T) catch |err| t.fatal("the package does not unpack: {t}", .{err});
    const pkg = t.fmt("{s}/clarus", .{T});
    const root = std.os.linux.geteuid() == 0;
    // R: where everything goes under, as root (DESTDIR), else nothing.
    const R = if (root) t.fmt("{s}/root", .{T}) else "";
    const P = t.fmt("{s}/prefix", .{T});
    const M = t.fmt("{s}/modules", .{T});
    const destdir: []const harness.Test.Env = if (root) &.{.{ .name = "DESTDIR", .value = R }} else &.{};
    const before = try others(t);

    try inst(t, pkg, P, M, destdir, &.{"--dry-run"});
    if (t.exists(t.fmt("{s}{s}", .{ R, P })) or t.exists(t.fmt("{s}{s}", .{ R, M })))
        t.fatal("install --dry-run changed something", .{});

    try inst(t, pkg, P, M, destdir, &.{});
    for ([_][]const u8{
        "bin/clarus",                        "lib/libclarus.so.1",       "lib/pkgconfig/clarus.pc",
        "include/clarus.h",                  "share/doc/clarus/LICENSE", "share/doc/clarus/NOTICE",
        "share/doc/clarus/notices/LICENCES",
    }) |f| {
        if (!isFile(t, t.fmt("{s}{s}/{s}", .{ R, P, f }))) t.fatal("install did not install {s}/{s}", .{ P, f });
    }
    var link_buffer: [Io.Dir.max_path_bytes]u8 = undefined;
    const link_len = Io.Dir.cwd().readLink(t.io, t.fmt("{s}{s}/lib/libclarus.so", .{ R, P }), &link_buffer) catch 0;
    if (!std.mem.eql(u8, link_buffer[0..link_len], "libclarus.so.1"))
        t.fatal("{s}/lib/libclarus.so is not a link to libclarus.so.1", .{P});
    if (!t.same(t.fmt("{s}{s}/lib/libclarus.so.1", .{ R, P }), t.fmt("{s}/lib/libclarus.so.1", .{pkg})))
        t.fatal("the installed library is not the package's", .{});
    if (!executable(t, t.fmt("{s}{s}/sd_clarus", .{ R, M }))) t.fatal("install did not install the module in {s}", .{M});
    const in_modules = try list(t, t.fmt("{s}{s}", .{ R, M }));
    if (!std.mem.eql(u8, in_modules, "sd_clarus"))
        t.fatal("install put more than the module in {s}: {s}", .{ M, in_modules });
    if (!std.mem.eql(u8, try others(t), before))
        t.fatal("install wrote outside --prefix and --module-dir: {s}", .{try others(t)});
    const pc_path: []const harness.Test.Env = &.{.{ .name = "PKG_CONFIG_PATH", .value = t.fmt("{s}{s}/lib/pkgconfig", .{ R, P }) }};
    const pc_libdir = pkgConfig(t, "libdir", pc_path);
    const pc_includedir = pkgConfig(t, "includedir", pc_path);
    if (!std.mem.eql(u8, pc_libdir, t.fmt("{s}/lib", .{P})) or !std.mem.eql(u8, pc_includedir, t.fmt("{s}/include", .{P})))
        t.fatal("pkg-config does not read the installed clarus.pc as {s}", .{P});
    if (!root) {
        const text = "Installed where it should be.";
        const installed = t.fmt("{s}/wav/i.wav", .{T});
        const here = t.fmt("{s}/wav/h.wav", .{T});
        try t.makeDir(t.fmt("{s}/wav", .{T}));
        const i = try t.run(&.{ t.fmt("{s}/bin/clarus", .{P}), "-o", installed, text }, .{});
        if (!i.ok()) t.fatal("the installed clarus does not run: {s}", .{i.firstErr()});
        const h = try t.run(&.{ t.program("clarus"), "-o", here, text }, .{});
        if (!h.ok()) t.fatal("this machine's clarus does not run: {s}", .{h.firstErr()});
        if (!t.same(installed, here)) t.fatal("the installed clarus does not speak as this machine's", .{});
    }

    try inst(t, pkg, P, M, destdir, &.{});
    try inst(t, pkg, P, M, destdir, &.{"--uninstall"});
    for ([_][]const u8{
        "bin/clarus",       "lib/libclarus.so.1", "lib/libclarus.so", "lib/pkgconfig/clarus.pc",
        "include/clarus.h", "share/doc/clarus",
    }) |f| {
        if (lexists(t, t.fmt("{s}{s}/{s}", .{ R, P, f }))) t.fatal("install --uninstall left {s}/{s}", .{ P, f });
    }
    if (t.exists(t.fmt("{s}{s}/sd_clarus", .{ R, M }))) t.fatal("install --uninstall left the module", .{});
    if (!std.mem.eql(u8, try others(t), before))
        t.fatal("install --uninstall changed something outside --prefix and --module-dir", .{});

    const D = t.fmt("{s}/dest", .{T});
    const r = try t.run(&.{ t.fmt("{s}/install", .{pkg}), "--prefix", "/usr", "--module-dir", "/usr/lib/speech-dispatcher-modules" }, .{
        .env = &.{.{ .name = "DESTDIR", .value = D }},
    });
    if (!r.ok()) t.fatal("DESTDIR=... install: {s}", .{r.combined});
    if (!isFile(t, t.fmt("{s}/usr/lib/libclarus.so.1", .{D})) or
        !executable(t, t.fmt("{s}/usr/lib/speech-dispatcher-modules/sd_clarus", .{D})))
    {
        t.fatal("DESTDIR=... install put things elsewhere", .{});
    }
    const in_dest = try list(t, D);
    if (!std.mem.eql(u8, in_dest, "usr")) t.fatal("DESTDIR=... install wrote outside {s}/usr: {s}", .{ D, in_dest });
    const pc = try t.read(t.fmt("{s}/usr/lib/pkgconfig/clarus.pc", .{D}));
    var lines = harness.allLines(pc);
    const kept = while (lines.next()) |line| {
        if (std.mem.eql(u8, line, "prefix=/usr")) break true;
    } else false;
    if (!kept) t.fatal("DESTDIR found its way into clarus.pc", .{});
    t.finish("install of the {s} package installs where it is told and nowhere else, and uninstalls", .{linux_package.arch});
}

/// Runs the package's install with --prefix P and --module-dir M, and ends the test if it fails.
fn inst(
    t: *harness.Test,
    pkg: []const u8,
    P: []const u8,
    M: []const u8,
    env: []const harness.Test.Env,
    args: []const []const u8,
) !void {
    const argv = try std.mem.concat(t.arena, []const u8, &.{ &.{ t.fmt("{s}/install", .{pkg}), "--prefix", P, "--module-dir", M }, args });
    const r = try t.run(argv, .{ .env = env });
    if (!r.ok()) t.fatal("install {s}: {s}", .{ try std.mem.join(t.arena, " ", args), r.combined });
}

/// What is in the test's directory, other than the unpacked package and what install is told to
/// fill: every path under it, sorted, one a line (find . -prune ... -print | sort).
fn others(t: *harness.Test) ![]const u8 {
    var paths: std.ArrayList([]const u8) = .empty;
    try paths.append(t.arena, ".");
    var dir = try Io.Dir.cwd().openDir(t.io, t.tmp, .{ .iterate = true });
    defer dir.close(t.io);
    var walker = try dir.walkSelectively(t.arena);
    defer walker.deinit();
    while (try walker.next(t.io)) |entry| {
        if (entry.depth() == 1 and isAny(entry.basename, &own)) continue;
        try paths.append(t.arena, t.fmt("./{s}", .{entry.path}));
        if (entry.kind == .directory) try walker.enter(t.io, entry);
    }
    std.mem.sort([]const u8, paths.items, {}, lessThan);
    return std.mem.join(t.arena, "\n", paths.items);
}

/// The names in a directory, dot files too, sorted and separated by newlines (ls -A).
fn list(t: *harness.Test, path: []const u8) ![]const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    var dir = Io.Dir.cwd().openDir(t.io, path, .{ .iterate = true }) catch return "";
    defer dir.close(t.io);
    var it = dir.iterate();
    while (try it.next(t.io)) |entry| try names.append(t.arena, try t.arena.dupe(u8, entry.name));
    std.mem.sort([]const u8, names.items, {}, lessThan);
    return std.mem.join(t.arena, "\n", names.items);
}

/// What `pkg-config --variable=NAME clarus` prints, or "" when it fails.
fn pkgConfig(t: *harness.Test, variable: []const u8, env: []const harness.Test.Env) []const u8 {
    const r = t.run(&.{ "pkg-config", t.fmt("--variable={s}", .{variable}), "clarus" }, .{ .env = env }) catch return "";
    if (!r.ok()) return "";
    return std.mem.trimEnd(u8, r.stdout, "\n");
}

fn isFile(t: *harness.Test, path: []const u8) bool {
    const st = Io.Dir.cwd().statFile(t.io, path, .{}) catch return false;
    return st.kind == .file;
}

fn executable(t: *harness.Test, path: []const u8) bool {
    Io.Dir.cwd().access(t.io, path, .{ .execute = true }) catch return false;
    return true;
}

/// Whether a path is there, a link to nothing included.
fn lexists(t: *harness.Test, path: []const u8) bool {
    _ = Io.Dir.cwd().statFile(t.io, path, .{ .follow_symlinks = false }) catch return false;
    return true;
}

fn isAny(item: []const u8, items: []const []const u8) bool {
    for (items) |entry| {
        if (std.mem.eql(u8, item, entry)) return true;
    }
    return false;
}

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}
