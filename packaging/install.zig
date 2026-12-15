//! install -- the installer at the top of a Linux package: puts the library with its header and
//! pkg-config file, the clarus program and sd_clarus, the module of Speech Dispatcher, in place,
//! or takes them away again. Its usage text below says what it does. build.zig builds it for the
//! package's target, with the module "package" giving the version and the architecture of the
//! package.

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;
const package = @import("package");

/// What --help prints.
const usage = "install -- installs this package of Clarus " ++ package.version ++ " (" ++ package.arch ++
    " Linux): the library with its header and\n" ++
    \\pkg-config file, the clarus program, and sd_clarus, the module of Speech Dispatcher.
    \\
    \\  sudo ./install                     under /usr/local, the module where Speech Dispatcher keeps its own
    \\  sudo ./install --prefix /usr
    \\  ./install --prefix ~/.local --no-module
    \\  sudo ./install --uninstall         takes away what an install with the same options put in place
    \\
    \\Where things go:
    \\  PREFIX/bin/clarus
    \\  LIBDIR/libclarus.so.1, libclarus.so   LIBDIR is PREFIX/lib unless --libdir says otherwise
    \\  LIBDIR/pkgconfig/clarus.pc
    \\  PREFIX/include/clarus.h
    \\  PREFIX/share/doc/clarus/              LICENSE, NOTICE, notices/
    \\  MODULEDIR/sd_clarus                   MODULEDIR is --module-dir, else what
    \\                                        `pkg-config --variable=modulebindir speech-dispatcher` says,
    \\                                        else the usual directory that holds Speech Dispatcher's modules
    \\
    \\Speech Dispatcher finds the module there by itself; its configuration is not touched. Run as root,
    \\install then makes sure the dynamic loader finds LIBDIR, adding /etc/ld.so.conf.d/clarus.conf if
    \\it does not look there already, so that the module and other programs find the library. With
    \\DESTDIR set, everything goes under DESTDIR instead (to make a distribution's package) and the loader
    \\is left alone.
    \\
    \\Options:
    \\  --prefix DIR      default /usr/local
    \\  --libdir DIR      default PREFIX/lib
    \\  --module-dir DIR  where the module goes
    \\  --no-module       leave out the module
    \\  --uninstall       remove what an install with the same options put in place
    \\  -n, --dry-run     say what would be done, and do nothing
    \\  -h, --help        this text
    \\
;

const ldconf = "/etc/ld.so.conf.d/clarus.conf";

/// What the package holds, each of which must be there.
const contents = [_][]const u8{
    "bin/clarus",
    "lib/libclarus.so.1",
    "include/clarus.h",
    "libexec/speech-dispatcher-modules/sd_clarus",
    "LICENSE",
    "NOTICE",
};

var io: Io = undefined;
var arena: Allocator = undefined;
var environ: *const std.process.Environ.Map = undefined;

/// The options and where they lead.
var prefix: []const u8 = "/usr/local";
var libdir: []const u8 = "";
var moddir: []const u8 = "";
var module = true;
var uninstall = false;
var dry = false;
/// DESTDIR: the directory everything goes under, "" for none.
var dest: []const u8 = "";

pub fn main(init: std.process.Init) !void {
    io = init.io;
    arena = init.arena.allocator();
    environ = init.environ_map;
    dest = environ.get("DESTDIR") orelse "";

    const args = try init.minimal.args.toSlice(arena);
    var i: usize = 1;
    while (i < args.len) : (i += 1) {
        const arg = args[i];
        if (isAny(arg, &.{ "--prefix", "--libdir", "--module-dir" })) {
            if (i + 1 == args.len) die("{s} needs a directory", .{arg});
            i += 1;
            setDir(arg, args[i]);
        } else if (std.mem.findScalar(u8, arg, '=')) |eq| {
            if (!isAny(arg[0..eq], &.{ "--prefix", "--libdir", "--module-dir" }))
                die("unknown option {s} (install --help lists them)", .{arg});
            setDir(arg[0..eq], arg[eq + 1 ..]);
        } else if (std.mem.eql(u8, arg, "--no-module")) {
            module = false;
        } else if (std.mem.eql(u8, arg, "--uninstall")) {
            uninstall = true;
        } else if (isAny(arg, &.{ "-n", "--dry-run" })) {
            dry = true;
        } else if (isAny(arg, &.{ "-h", "--help" })) {
            say("{s}", .{usage[0 .. usage.len - 1]});
            return;
        } else {
            die("unknown option {s} (install --help lists them)", .{arg});
        }
    }
    if (libdir.len == 0) libdir = cat(&.{ prefix, "/lib" });
    const docdir = cat(&.{ prefix, "/share/doc/clarus" });

    const uts = std.posix.uname();
    const machine = std.mem.sliceTo(&uts.machine, 0);
    if (!std.mem.eql(u8, machine, package.arch))
        die("this package is for {s} Linux, and this machine is {s}", .{ package.arch, machine });
    const here = std.process.executableDirPathAlloc(io, arena) catch |err|
        die("cannot find the directory the installer is in: {t}", .{err});
    for (contents) |f| {
        const path = cat(&.{ here, "/", f });
        if (!exists(path)) die("{s} is missing: install runs from the unpacked package", .{path});
    }

    const ldconfig = findProgram("ldconfig") orelse "/sbin/ldconfig";
    const root = std.os.linux.geteuid() == 0;

    if (module and moddir.len == 0) {
        if (findModuleDir()) |dir| {
            moddir = dir;
        } else {
            say("Speech Dispatcher's module directory was not found (pkg-config does not know speech-dispatcher,", .{});
            say("and none of the usual directories holds modules), so the module is left out; --module-dir names it.", .{});
            module = false;
        }
    }
    const under = if (dest.len != 0) cat(&.{ " (under ", dest, ")" }) else "";

    if (uninstall) {
        doing("remove Clarus from {s}{s}:", "Removing Clarus from {s}{s}:", .{ prefix, under });
        var paths: std.ArrayList([]const u8) = .empty;
        try paths.appendSlice(arena, &.{
            cat(&.{ prefix, "/bin/clarus" }),
            cat(&.{ libdir, "/libclarus.so.1" }),
            cat(&.{ libdir, "/libclarus.so" }),
            cat(&.{ libdir, "/pkgconfig/clarus.pc" }),
            cat(&.{ prefix, "/include/clarus.h" }),
            docdir,
        });
        if (module) try paths.append(arena, cat(&.{ moddir, "/sd_clarus" }));
        for (paths.items) |p| {
            if (lexists(cat(&.{ dest, p }))) checkWritable(dirname(p));
        }
        for (paths.items) |p| take(p);
        if (dest.len == 0 and root) {
            if (isFile(ldconf)) {
                const text = Io.Dir.cwd().readFileAlloc(io, ldconf, arena, .unlimited) catch "";
                if (std.mem.eql(u8, std.mem.trimEnd(u8, text, "\n"), libdir)) take(ldconf);
            }
            if (dry) say("  would run: {s}", .{ldconfig}) else runLdconfig(ldconfig);
        }
        return;
    }

    checkWritable(prefix);
    checkWritable(libdir);
    if (module) checkWritable(moddir);

    doing("install Clarus {s} into {s}{s}:", "Installing Clarus {s} into {s}{s}:", .{ package.version, prefix, under });
    put(0o755, cat(&.{ here, "/bin/clarus" }), cat(&.{ prefix, "/bin/clarus" }));
    put(0o755, cat(&.{ here, "/lib/libclarus.so.1" }), cat(&.{ libdir, "/libclarus.so.1" }));
    say("  {s}/libclarus.so", .{libdir});
    if (!dry) link("libclarus.so.1", cat(&.{ dest, libdir, "/libclarus.so" }));
    say("  {s}/pkgconfig/clarus.pc", .{libdir});
    if (!dry) {
        const pc = cat(&.{ dest, libdir, "/pkgconfig/clarus.pc" });
        Io.Dir.cwd().createDirPath(io, dirname(pc)) catch |err| die("cannot make {s}: {t}", .{ dirname(pc), err });
        Io.Dir.cwd().writeFile(io, .{ .sub_path = pc, .data = pcFile() }) catch |err| die("cannot write {s}: {t}", .{ pc, err });
        setMode(pc, 0o644);
    }
    put(0o644, cat(&.{ here, "/include/clarus.h" }), cat(&.{ prefix, "/include/clarus.h" }));
    put(0o644, cat(&.{ here, "/LICENSE" }), cat(&.{ docdir, "/LICENSE" }));
    put(0o644, cat(&.{ here, "/NOTICE" }), cat(&.{ docdir, "/NOTICE" }));
    for (try notices(cat(&.{ here, "/notices" }))) |name| {
        put(0o644, cat(&.{ here, "/notices/", name }), cat(&.{ docdir, "/notices/", name }));
    }
    if (module) put(0o755, cat(&.{ here, "/libexec/speech-dispatcher-modules/sd_clarus" }), cat(&.{ moddir, "/sd_clarus" }));

    // The loader: as root, make sure it finds the library (the module needs it to).
    if (dest.len == 0 and !dry) {
        if (root) {
            runLdconfig(ldconfig);
            if (!loaderFinds(ldconfig)) {
                say("  {s}, so that the loader looks in {s}", .{ ldconf, libdir });
                Io.Dir.cwd().writeFile(io, .{ .sub_path = ldconf, .data = cat(&.{ libdir, "\n" }) }) catch |err|
                    die("cannot write {s}: {t}", .{ ldconf, err });
                runLdconfig(ldconfig);
            }
        } else if (!loaderFinds(ldconfig)) {
            say("The loader does not look in {s}: clarus finds the library by itself, but other programs", .{libdir});
            say("need LD_LIBRARY_PATH={s} (an install as root sets the loader up).", .{libdir});
        }
    }

    if (dest.len == 0 and !dry) {
        if (findProgram("pkg-config")) |pkg_config| {
            const found = output(&.{ pkg_config, "--variable=libdir", "clarus" }) orelse "";
            if (!std.mem.eql(u8, found, libdir))
                say("pkg-config does not look in {s}/pkgconfig: PKG_CONFIG_PATH={s}/pkgconfig makes it.", .{ libdir, libdir });
        }
    }

    if (module and dest.len == 0 and !dry) {
        const cache = output(&.{ ldconfig, "-p" }) orelse "";
        if (std.mem.find(u8, cache, "libspeechd_module.so.0 ") == null) {
            say("Speech Dispatcher's module library (libspeechd_module.so.0, from Speech Dispatcher 0.12 or", .{});
            say("later) was not found: the module cannot run until it is installed.", .{});
        } else {
            say("Speech Dispatcher finds the module when it next starts; spd-say -o clarus \"Hello\" tries it.", .{});
        }
    }
}

/// Sets the directory of an option, made absolute (and ~ expanded, as in --prefix=~/.local).
fn setDir(option: []const u8, value: []const u8) void {
    const dir = absolute(value);
    if (std.mem.eql(u8, option, "--prefix")) {
        prefix = dir;
    } else if (std.mem.eql(u8, option, "--libdir")) {
        libdir = dir;
    } else {
        moddir = dir;
    }
}

fn absolute(dir: []const u8) []const u8 {
    if (std.mem.eql(u8, dir, "~")) return home();
    if (std.mem.cutPrefix(u8, dir, "~/")) |rest| return cat(&.{ home(), "/", rest });
    if (std.mem.startsWith(u8, dir, "/")) return dir;
    const cwd = std.process.currentPathAlloc(io, arena) catch |err| die("cannot find the current directory: {t}", .{err});
    return cat(&.{ cwd, "/", dir });
}

fn home() []const u8 {
    return environ.get("HOME") orelse die("HOME is not set, and ~ needs it", .{});
}

/// Where Speech Dispatcher looks for its modules.
fn findModuleDir() ?[]const u8 {
    if (findProgram("pkg-config")) |pkg_config| {
        if (output(&.{ pkg_config, "--variable=modulebindir", "speech-dispatcher" })) |dir| {
            if (dir.len != 0) return dir;
        }
    }
    const dirs = [_][]const u8{
        "/usr/lib/" ++ package.arch ++ "-linux-gnu/speech-dispatcher-modules",
        "/usr/lib/speech-dispatcher-modules",
        "/usr/lib64/speech-dispatcher-modules",
        "/usr/libexec/speech-dispatcher-modules",
        "/usr/local/lib/speech-dispatcher-modules",
        "/usr/local/libexec/speech-dispatcher-modules",
    };
    for (dirs) |dir| {
        if (holdsModules(dir)) return dir;
    }
    return null;
}

/// Whether a directory has a file sd_* in it.
fn holdsModules(path: []const u8) bool {
    var dir = Io.Dir.cwd().openDir(io, path, .{ .iterate = true }) catch return false;
    defer dir.close(io);
    var it = dir.iterate();
    while (it.next(io) catch return false) |entry| {
        if (std.mem.startsWith(u8, entry.name, "sd_")) return true;
    }
    return false;
}

/// The nearest directory that exists, of DIR or its parents (under DESTDIR), has to be writable.
fn checkWritable(dir: []const u8) void {
    if (dry) return;
    var d = cat(&.{ dest, dir });
    while (!isDir(d)) d = dirname(d);
    Io.Dir.cwd().access(io, d, .{ .write = true }) catch
        die("{s} is not writable: run install as root (sudo ./install), or give --prefix", .{d});
}

/// Puts a file of the package at `to` (under DESTDIR) with permissions `mode`, making the
/// directories it needs, as `install -D -m MODE` did.
fn put(mode: std.posix.mode_t, from: []const u8, to: []const u8) void {
    say("  {s}", .{to});
    if (dry) return;
    const path = cat(&.{ dest, to });
    const cwd = Io.Dir.cwd();
    cwd.createDirPath(io, dirname(path)) catch |err| die("cannot make {s}: {t}", .{ dirname(path), err });
    cwd.copyFile(from, cwd, path, io, .{ .permissions = .fromMode(mode) }) catch |err|
        die("cannot install {s} as {s}: {t}", .{ from, path, err });
    setMode(path, mode);
}

/// Gives a file exactly `mode`, whatever the umask took away when it was made.
fn setMode(path: []const u8, mode: std.posix.mode_t) void {
    Io.Dir.cwd().setFilePermissions(io, path, .fromMode(mode), .{}) catch |err|
        die("cannot set the mode of {s}: {t}", .{ path, err });
}

/// Makes `path` a symbolic link to `target`, in place of what was there (ln -sfn).
fn link(target: []const u8, path: []const u8) void {
    Io.Dir.cwd().deleteFile(io, path) catch |err| switch (err) {
        error.FileNotFound => {},
        else => die("cannot replace {s}: {t}", .{ path, err }),
    };
    Io.Dir.cwd().symLink(io, target, path, .{}) catch |err| die("cannot make the link {s}: {t}", .{ path, err });
}

/// Takes away each path (under DESTDIR) that is there, saying so.
fn take(path: []const u8) void {
    const full = cat(&.{ dest, path });
    if (!lexists(full)) return;
    say("  {s}", .{path});
    if (dry) return;
    Io.Dir.cwd().deleteTree(io, full) catch |err| die("cannot remove {s}: {t}", .{ full, err });
}

fn doing(comptime would: []const u8, comptime now: []const u8, args: anytype) void {
    if (dry) say("Would " ++ would, args) else say(now, args);
}

/// Whether the loader's cache has the library in LIBDIR.
fn loaderFinds(ldconfig: []const u8) bool {
    const cache = output(&.{ ldconfig, "-p" }) orelse "";
    return std.mem.find(u8, cache, cat(&.{ "=> ", libdir, "/libclarus.so.1" })) != null;
}

fn runLdconfig(ldconfig: []const u8) void {
    var child = std.process.spawn(io, .{ .argv = &.{ldconfig} }) catch |err| die("cannot run {s}: {t}", .{ ldconfig, err });
    const term = child.wait(io) catch |err| die("cannot run {s}: {t}", .{ ldconfig, err });
    switch (term) {
        .exited => |status| if (status != 0) std.process.exit(status),
        else => std.process.exit(1),
    }
}

/// What a program prints on its standard output without its last line ends, as $(...) has it;
/// null when it cannot be run or fails.
fn output(argv: []const []const u8) ?[]const u8 {
    const r = std.process.run(arena, io, .{ .argv = argv }) catch return null;
    switch (r.term) {
        .exited => |status| if (status != 0) return null,
        else => return null,
    }
    return std.mem.trimEnd(u8, r.stdout, "\n");
}

/// The path of a program in PATH, as `command -v` finds it.
fn findProgram(name: []const u8) ?[]const u8 {
    var dirs = std.mem.splitScalar(u8, environ.get("PATH") orelse return null, ':');
    while (dirs.next()) |dir| {
        const path = cat(&.{ if (dir.len == 0) "." else dir, "/", name });
        if (!isFile(path)) continue;
        Io.Dir.cwd().access(io, path, .{ .execute = true }) catch continue;
        return path;
    }
    return null;
}

/// The names in the package's notices/, in order, as the shell's notices/* lists them.
fn notices(path: []const u8) ![]const []const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    var dir = Io.Dir.cwd().openDir(io, path, .{ .iterate = true }) catch |err|
        die("cannot read {s}: {t}", .{ path, err });
    defer dir.close(io);
    var it = dir.iterate();
    while (try it.next(io)) |entry| {
        if (std.mem.startsWith(u8, entry.name, ".")) continue;
        try names.append(arena, try arena.dupe(u8, entry.name));
    }
    std.mem.sort([]const u8, names.items, {}, struct {
        fn lessThan(_: void, a: []const u8, b: []const u8) bool {
            return std.mem.lessThan(u8, a, b);
        }
    }.lessThan);
    return names.items;
}

fn pcFile() []const u8 {
    return std.fmt.allocPrint(arena,
        \\prefix={s}
        \\includedir={s}/include
        \\libdir={s}
        \\
        \\Name: clarus
        \\Description: Clarus formant text-to-speech engine
        \\Version: {s}
        \\Libs: -L${{libdir}} -lclarus
        \\Cflags: -I${{includedir}}
        \\
    , .{ prefix, prefix, libdir, package.version }) catch oom();
}

fn isDir(path: []const u8) bool {
    const st = Io.Dir.cwd().statFile(io, path, .{}) catch return false;
    return st.kind == .directory;
}

fn isFile(path: []const u8) bool {
    const st = Io.Dir.cwd().statFile(io, path, .{}) catch return false;
    return st.kind == .file;
}

/// Whether a path is there, following a link ([ -e ]).
fn exists(path: []const u8) bool {
    _ = Io.Dir.cwd().statFile(io, path, .{}) catch return false;
    return true;
}

/// Whether a path is there, a link to nothing included ([ -e ] || [ -L ]).
fn lexists(path: []const u8) bool {
    _ = Io.Dir.cwd().statFile(io, path, .{ .follow_symlinks = false }) catch return false;
    return true;
}

/// The directory of a path, as dirname(1) gives it.
fn dirname(path: []const u8) []const u8 {
    if (std.fs.path.dirnamePosix(path)) |dir| return dir;
    return if (std.mem.startsWith(u8, path, "/")) "/" else ".";
}

fn isAny(item: []const u8, list: []const []const u8) bool {
    for (list) |entry| {
        if (std.mem.eql(u8, item, entry)) return true;
    }
    return false;
}

fn cat(parts: []const []const u8) []const u8 {
    return std.mem.concat(arena, u8, parts) catch oom();
}

/// Prints one line on standard output.
fn say(comptime format: []const u8, args: anytype) void {
    var buffer: [1024]u8 = undefined;
    var w = Io.File.stdout().writerStreaming(io, &buffer);
    w.interface.print(format ++ "\n", args) catch {};
    w.interface.flush() catch {};
}

/// Ends the installer with "install: WHAT" on standard error and status 1.
fn die(comptime what: []const u8, args: anytype) noreturn {
    std.debug.print("install: " ++ what ++ "\n", args);
    std.process.exit(1);
}

fn oom() noreturn {
    die("out of memory", .{});
}
