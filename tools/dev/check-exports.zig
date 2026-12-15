//! check-exports -- verify what Clarus's shared libraries export, as their callers see them.
//!
//!     check-exports BUILD_DIR
//!         every library the build directory holds, as the tests run it: libclarus.so.1 as
//!         `api` does and libeci.so.1, when there, as `eci` does; or on Windows clarus.dll, and
//!         eci.dll with eci.ini when there, as `pe` does (the machine of BUILD_DIR/clarus.exe,
//!         the export lists, the version resource, ProductName not IBMECI, imports of
//!         KERNEL32.dll and the UCRT's api-ms-win-crt-*.dll only, and ntdll.dll as well when
//!         CLARUS_UBSAN_RUNTIME is set: the build sets it when Zig's UndefinedBehaviorSanitizer
//!         runtime is linked into the libraries, a debug build's or -Dsanitize=undefined's, and
//!         the runtime calls ntdll.dll).
//!     check-exports api BUILD_DIR
//!         libclarus.so.1 exports exactly the names of src/api/exports.txt, each in version
//!         node CLARUS_1, under the soname libclarus.so.1; and the list is exactly the functions
//!         include/clarus.h declares CLARUS_API.
//!     check-exports eci BUILD_DIR
//!         libeci.so.1 exports exactly the 72 names of src/eci/exports.txt under the soname
//!         libeci.so.1.
//!     check-exports pe [--exports EXPORTS_TXT] [--machine x86|x64|arm64] [--version]
//!                      [--forbid-product NAME] [--allow-import DLL ...] [--ini PATH] DLL
//!         a Windows DLL:
//!         --exports   the exported names must be exactly those of the list, each once, none
//!                     decorated (no @ and no leading underscore the list does not have)
//!         --machine   the file is a PE32 for x86, or a PE32+ for x64 or arm64
//!         --version   prints the version resource (fixed numbers, the strings of every table,
//!                     the translation list) and fails when there is none, or no translation
//!                     block, or no ProductName, or a table not of the first translation
//!         --forbid-product NAME   the ProductName must not be NAME (case-insensitive)
//!         --allow-import DLL      the library may import from these DLLs only
//!                                 (case-insensitive; repeat; a shell pattern such as
//!                                 api-ms-win-crt-*.dll allows a family)
//!         --ini PATH  eci.ini beside the library has the two lines screen-reader add-ons expect
//!         It must be a DLL whichever checks are asked for.
//!
//! Exit 0 when every check holds, 1 otherwise, 2 for a command line it does not take. The ELF
//! checks stop at the first failure, which they print on standard error; the PE checks print
//! every failure on standard output.
//! CLARUS_CHECK_ROOT, if set, names another directory to read src/ and include/ from, BUILD_DIR
//! being relative to it or absolute: the fixtures of tests/vectors/base/t_exports.zig are small
//! trees this program must refuse.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;
const objfile = @import("objfile");
const api_exports = @import("api_exports.zig");

const usage =
    \\usage: check-exports BUILD_DIR
    \\       check-exports api BUILD_DIR
    \\       check-exports eci BUILD_DIR
    \\       check-exports pe [--exports EXPORTS_TXT] [--machine x86|x64|arm64] [--version]
    \\                        [--forbid-product NAME] [--allow-import DLL ...] [--ini PATH] DLL
    \\
;

/// The DLLs a library of the Zig build may import: the system's, and the UCRT's sets.
const system_dlls: []const []const u8 = &.{ "KERNEL32.dll", "api-ms-win-crt-*.dll" };

/// What it may import as well when Zig's UndefinedBehaviorSanitizer runtime is linked into it.
const ubsan_runtime_dlls: []const []const u8 = &.{"ntdll.dll"};

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const io = init.io;
    const args = try init.minimal.args.toSlice(arena);

    var out_buffer: [4096]u8 = undefined;
    var err_buffer: [4096]u8 = undefined;
    var out = Io.File.stdout().writerStreaming(io, &out_buffer);
    var err = Io.File.stderr().writerStreaming(io, &err_buffer);
    var c: Check = .{ .arena = arena, .io = io, .out = &out.interface, .err = &err.interface };

    const status = run(&c, init.environ_map, args[1..]) catch |e| status: {
        c.err.print("check-exports: {t}\n", .{e}) catch {};
        break :status 1;
    };
    c.out.flush() catch {};
    c.err.flush() catch {};
    std.process.exit(status);
}

fn run(c: *Check, environ: *const std.process.Environ.Map, args: []const []const u8) !u8 {
    if (args.len == 0) return c.usageError("a build directory, api, eci or pe is required", .{});
    if (environ.get("CLARUS_CHECK_ROOT")) |root| if (root.len != 0) {
        std.process.setCurrentPath(c.io, root) catch |e| {
            try c.err.print("check-exports: {s}: {t}\n", .{ root, e });
            return 1;
        };
    };
    const mode = args[0];
    if (std.mem.eql(u8, mode, "api") or std.mem.eql(u8, mode, "eci")) {
        if (args.len != 2) return c.usageError("{s} takes one build directory", .{mode});
        const ok = if (mode[0] == 'a') try c.api(args[1]) else try c.eci(args[1]);
        return @intFromBool(!ok);
    }
    if (std.mem.eql(u8, mode, "pe")) {
        const options = try c.peOptions(args[1..]) orelse return 2;
        return @intFromBool(!try c.pe(options));
    }
    if (args.len != 1) return c.usageError("one build directory, not {d} arguments", .{args.len});
    const ubsan_runtime = if (environ.get("CLARUS_UBSAN_RUNTIME")) |set| set.len != 0 else false;
    return c.buildDir(mode, if (ubsan_runtime) system_dlls ++ ubsan_runtime_dlls else system_dlls);
}

const Check = struct {
    arena: Allocator,
    io: Io,
    out: *Io.Writer,
    err: *Io.Writer,

    /// Every library of a build directory, the DLLs allowed to import from `allow_import`.
    fn buildDir(c: *Check, b: []const u8, allow_import: []const []const u8) !u8 {
        const so = c.fmt("{s}/libclarus.so.1", .{b});
        const dll = c.fmt("{s}/clarus.dll", .{b});
        var ok = true;
        if (c.isFile(so)) {
            ok = try c.api(b) and ok;
            if (c.isFile(c.fmt("{s}/libeci.so.1", .{b}))) ok = try c.eci(b) and ok;
        } else if (c.isFile(dll)) {
            const machine = c.machineOf(c.fmt("{s}/clarus{s}", .{ b, builtin.target.exeFileExt() }));
            ok = try c.pe(.{
                .dll = dll,
                .machine = machine,
                .exports = "src/api/exports.txt",
                .version = true,
                .forbid_product = "IBMECI",
                .allow_import = allow_import,
            }) and ok;
            const eci_dll = c.fmt("{s}/eci.dll", .{b});
            if (c.isFile(eci_dll)) ok = try c.pe(.{
                .dll = eci_dll,
                .machine = machine,
                .exports = "src/eci/exports.txt",
                .version = true,
                .forbid_product = "IBMECI",
                .allow_import = allow_import,
                .ini = c.fmt("{s}/eci.ini", .{b}),
            }) and ok;
        } else if (c.isFile(c.fmt("{s}/libclarus.1.dylib", .{b}))) {
            ok = try c.dylib(b, "clarus", api_exports.list_path);
            if (c.isFile(c.fmt("{s}/libeci.1.dylib", .{b})))
                ok = try c.dylib(b, "eci", "src/eci/exports.txt") and ok;
        } else {
            try c.err.print("check-exports: there is no {s} or {s}\n", .{ so, dll });
            return 1;
        }
        return @intFromBool(!ok);
    }

    fn dylib(c: *Check, b: []const u8, name: []const u8, path: []const u8) !bool {
        const lib = c.fmt("{s}/lib{s}.1.dylib", .{ b, name });
        const want = try c.listOf(path);
        const names = try objfile.dylibExports(c.arena, try c.read(lib));
        const have = try api_exports.sortUnique(c.arena, names);
        if (!api_exports.equal(want, have)) {
            _ = c.complain(name, "{s} and {s} differ (< wanted, > exported)", .{ path, lib });
            try diff(c.arena, c.err, want, have);
            return false;
        }
        try c.out.print("{s}: {d} names in {s}\n", .{ name, have.len, lib });
        return true;
    }

    /// `api`: libclarus.so.1.
    fn api(c: *Check, b: []const u8) !bool {
        const name = "check-api-exports";
        const lib = c.fmt("{s}/libclarus.so.1", .{b});
        const want_path = api_exports.list_path;
        const header_path = api_exports.header_path;
        if (!c.isFile(want_path))
            return c.complain(name, "{s}, the list of the exported names, is missing", .{want_path});
        if (!c.isFile(lib)) return c.complain(name, "there is no {s}", .{lib});
        const want = try c.listOf(want_path);
        const header = c.read(header_path) catch |e|
            return c.complain(name, "{s}: {t}", .{ header_path, e });
        const declared = try api_exports.declared(c.arena, header);
        if (!api_exports.equal(want, declared)) {
            _ = c.complain(name, "{s} and the CLARUS_API functions of {s} differ (< list, > header):", .{
                want_path, header_path,
            });
            try diff(c.arena, c.err, want, declared);
            return false;
        }
        const e = c.elf(name, lib) orelse return false;
        var have: std.ArrayList([]const u8) = .empty;
        for (try e.definedSymbols(c.arena)) |sym| try have.append(c.arena, try sym.nmName(c.arena));
        const exported = try api_exports.exported(c.arena, have.items);
        const versioned = try api_exports.wanted(c.arena, want);
        if (!api_exports.equal(versioned, exported)) {
            _ = c.complain(name, "{s} does not export exactly the names of {s} in CLARUS_1 (< wanted, > exported):", .{
                lib, want_path,
            });
            try diff(c.arena, c.err, versioned, exported);
            return false;
        }
        if (!eqlOpt(e.soname, api_exports.soname))
            return c.complain(name, "{s} has no soname libclarus.so.1", .{lib});
        try c.out.print("{s}: {d} names in CLARUS_1, soname libclarus.so.1\n", .{ name, want.len });
        return true;
    }

    /// `eci`: libeci.so.1.
    fn eci(c: *Check, b: []const u8) !bool {
        const name = "check-exports";
        const lib = c.fmt("{s}/libeci.so.1", .{b});
        const want_path = "src/eci/exports.txt";
        if (!c.isFile(want_path))
            return c.complain(name, "{s}, the list of the exported names, is missing", .{want_path});
        if (!c.isFile(lib)) return c.complain(name, "there is no {s}", .{lib});
        const e = c.elf(name, lib) orelse return false;
        var have: std.ArrayList([]const u8) = .empty;
        for (try e.definedSymbols(c.arena)) |sym| {
            const shown = try sym.nmName(c.arena);
            const end = std.mem.findScalar(u8, shown, '@') orelse shown.len;
            try have.append(c.arena, shown[0..end]);
        }
        const exported = try api_exports.sortUnique(c.arena, have.items);
        const want = try c.listOf(want_path);
        if (want.len != 72) return c.complain(name, "{s} lists {d} names, not 72", .{ want_path, want.len });
        if (!api_exports.equal(want, exported)) {
            _ = c.complain(name, "{s} does not export exactly the names of {s} (< wanted, > exported):", .{
                lib, want_path,
            });
            try diff(c.arena, c.err, want, exported);
            return false;
        }
        if (!eqlOpt(e.soname, "libeci.so.1"))
            return c.complain(name, "{s} has no soname libeci.so.1", .{lib});
        try c.out.print("{s}: 72 names, soname libeci.so.1\n", .{name});
        return true;
    }

    const Machine = enum {
        x86,
        x64,
        arm64,

        fn of(machine: std.coff.IMAGE.FILE.MACHINE, magic: std.coff.OptionalHeader.Magic) ?Machine {
            return switch (machine) {
                .I386 => if (magic == .PE32) .x86 else null,
                .AMD64 => if (magic == .@"PE32+") .x64 else null,
                .ARM64 => if (magic == .@"PE32+") .arm64 else null,
                else => null,
            };
        }

        fn native() ?Machine {
            return switch (builtin.cpu.arch) {
                .x86 => .x86,
                .x86_64 => .x64,
                .aarch64 => .arm64,
                else => null,
            };
        }
    };

    const PeOptions = struct {
        dll: []const u8,
        machine: ?Machine = null,
        exports: ?[]const u8 = null,
        version: bool = false,
        forbid_product: ?[]const u8 = null,
        /// Null when the imports are not checked.
        allow_import: ?[]const []const u8 = null,
        ini: ?[]const u8 = null,
    };

    /// The command line of `pe`; null after a usage error, which it has printed.
    fn peOptions(c: *Check, args: []const []const u8) !?PeOptions {
        var o: PeOptions = .{ .dll = "" };
        var dll: ?[]const u8 = null;
        var allowed: std.ArrayList([]const u8) = .empty;
        var allow_given = false;
        var i: usize = 0;
        while (i < args.len) : (i += 1) {
            const arg = args[i];
            if (!std.mem.startsWith(u8, arg, "--") or arg.len == 2) {
                if (dll != null) {
                    _ = try c.usageError("unrecognized arguments: {s}", .{arg});
                    return null;
                }
                dll = arg;
                continue;
            }
            const eq = std.mem.findScalar(u8, arg, '=');
            const flag = arg[0 .. eq orelse arg.len];
            if (std.mem.eql(u8, flag, "--version")) {
                if (eq != null) {
                    _ = try c.usageError("argument --version: ignored explicit argument '{s}'", .{arg[eq.? + 1 ..]});
                    return null;
                }
                o.version = true;
                continue;
            }
            const value = if (eq) |n| arg[n + 1 ..] else value: {
                i += 1;
                if (i == args.len) {
                    _ = try c.usageError("argument {s}: expected one argument", .{flag});
                    return null;
                }
                break :value args[i];
            };
            if (std.mem.eql(u8, flag, "--exports")) {
                o.exports = value;
            } else if (std.mem.eql(u8, flag, "--machine")) {
                o.machine = std.meta.stringToEnum(Machine, value) orelse {
                    _ = try c.usageError("argument --machine: invalid choice: '{s}' (choose from x86, x64, arm64)", .{value});
                    return null;
                };
            } else if (std.mem.eql(u8, flag, "--forbid-product")) {
                o.forbid_product = value;
            } else if (std.mem.eql(u8, flag, "--allow-import")) {
                allow_given = true;
                try allowed.append(c.arena, value);
            } else if (std.mem.eql(u8, flag, "--ini")) {
                o.ini = value;
            } else {
                _ = try c.usageError("unrecognized arguments: {s}", .{arg});
                return null;
            }
        }
        o.dll = dll orelse {
            _ = try c.usageError("the following arguments are required: dll", .{});
            return null;
        };
        if (allow_given) o.allow_import = allowed.items;
        return o;
    }

    /// `pe`: one DLL. Every failure is printed, then the count of them, or "ok".
    fn pe(c: *Check, o: PeOptions) !bool {
        var r: PeReport = .{ .out = c.out };
        const bytes = c.read(o.dll) catch |e| {
            try c.err.print("check-exports: {s}: {t}\n", .{ o.dll, e });
            return false;
        };
        const image = objfile.Pe.parse(c.arena, bytes) catch |e| {
            try c.err.print("check-exports: {s}: {s}\n", .{ o.dll, peError(e) });
            return false;
        };
        if (!image.isDll()) try r.fail("not a DLL", .{});
        if (o.machine) |want| {
            if (Machine.of(image.header.machine, image.magic) != want)
                try r.fail("machine 0x{x}/0x{x}, wanted {t}", .{
                    @backingInt(image.header.machine), @backingInt(image.magic), want,
                });
        }
        if (o.exports) |list_path| {
            const listed = try c.pecheckList(list_path);
            const got = image.exports(c.arena) catch |e| {
                try c.err.print("check-exports: {s}: the export table: {s}\n", .{ o.dll, peError(e) });
                return false;
            };
            const got_set = try api_exports.sortUnique(c.arena, got);
            const listed_set = try api_exports.sortUnique(c.arena, listed);
            if (got_set.len != got.len) try r.fail("an exported name is there twice", .{});
            for (listed_set) |n| if (!contains(got_set, n)) try r.fail("not exported: {s}", .{n});
            for (got_set) |n| if (!contains(listed_set, n))
                try r.fail("exported and not listed (decorated?): {s}", .{n});
            try c.out.print("exports: {d} names, {d} listed\n", .{ got.len, listed.len });
        }
        if (o.allow_import) |patterns| {
            const imports = image.imports(c.arena) catch |e| {
                try c.err.print("check-exports: {s}: the import table: {s}\n", .{ o.dll, peError(e) });
                return false;
            };
            try c.out.writeAll("imports: ");
            for (imports, 0..) |n, i| try c.out.print("{s}{s}", .{ if (i == 0) "" else " ", n });
            try c.out.writeAll("\n");
            for (imports) |n| {
                const lower = try std.ascii.allocLowerString(c.arena, n);
                for (patterns) |p| {
                    if (globMatch(try std.ascii.allocLowerString(c.arena, p), lower)) break;
                } else try r.fail("imports a DLL that is not the system's: {s}", .{n});
            }
        }
        if (o.version or o.forbid_product != null) try c.peVersion(&r, image, o);
        if (o.ini) |path| {
            const want = "[LanguageIndependent]\r\nPath=.\\eci.dll\r\n";
            if (c.read(path)) |have| {
                const a = try withoutCr(c.arena, have);
                const b = try withoutCr(c.arena, want);
                if (!std.mem.eql(u8, a, b))
                    try r.fail("eci.ini does not match expected content: {f}", .{PyBytes{ .bytes = have }})
                else if (!std.mem.eql(u8, std.fs.path.basename(path), "eci.ini"))
                    try r.fail("the file is not called eci.ini", .{});
            } else |e| try r.fail("{s} cannot be read: {t}", .{ path, e });
        }
        if (r.failures != 0) {
            try c.out.print("{d} failures\n", .{r.failures});
            return false;
        }
        try c.out.writeAll("ok\n");
        return true;
    }

    fn peVersion(c: *Check, r: *PeReport, image: objfile.Pe, o: PeOptions) !void {
        const blob = image.versionResource() catch |e| {
            try r.fail("the resource directory: {s}", .{peError(e)});
            return;
        } orelse {
            try r.fail("no version resource", .{});
            return;
        };
        const info = objfile.VersionInfo.parse(c.arena, blob) catch |e| {
            try r.fail("the version resource: {s}", .{peError(e)});
            return;
        };
        if (o.version) {
            if (info.fixed) |f| {
                try c.out.print("version: file {d}.{d}.{d}.{d}, product {d}.{d}.{d}.{d}\n", .{
                    f.file[0],    f.file[1],    f.file[2],    f.file[3],
                    f.product[0], f.product[1], f.product[2], f.product[3],
                });
            } else try c.out.writeAll("version: no fixed block\n");
            for (info.tables) |t| for (t.strings) |s| {
                try c.out.print("  [{s}] {s} = {s}\n", .{ t.key, s.key, s.value });
            };
            try c.out.writeAll("  translations: ");
            for (info.translations, 0..) |t, i| {
                try c.out.print("{s}{x:0>4}/{x:0>4}", .{ if (i == 0) "" else ", ", t.language, t.code_page });
            }
            try c.out.writeAll("\n");
            if (info.translations.len == 0) try r.fail("no translation block", .{});
            if (info.productName() == null) try r.fail("no ProductName", .{});
            if (info.translations.len != 0) {
                const first = info.translations[0];
                const want = c.fmt("{X:0>4}{X:0>4}", .{ first.language, first.code_page });
                for (info.tables) |t| {
                    if (!std.ascii.eqlIgnoreCase(t.key, want))
                        try r.fail("string table {s} does not match the translation {s}", .{ t.key, want });
                }
            }
        }
        if (o.forbid_product) |forbidden| {
            for (info.tables) |t| {
                if (std.ascii.eqlIgnoreCase(t.get("ProductName") orelse "", forbidden))
                    try r.fail("ProductName is {s}", .{forbidden});
            }
        }
    }

    /// The machine of the program at `path`, when it is a PE image of one this checks.
    fn machineOf(c: *Check, path: []const u8) ?Machine {
        const bytes = c.read(path) catch return Machine.native();
        const image = objfile.Pe.parse(c.arena, bytes) catch return Machine.native();
        return Machine.of(image.header.machine, image.magic) orelse Machine.native();
    }

    /// The library read, or null after saying why it cannot be.
    fn elf(c: *Check, name: []const u8, path: []const u8) ?objfile.Elf {
        const bytes = c.read(path) catch |e| {
            _ = c.complain(name, "{s}: {t}", .{ path, e });
            return null;
        };
        return objfile.Elf.parse(c.arena, bytes) catch |e| {
            _ = c.complain(name, "{s}: {s}", .{ path, switch (e) {
                error.NotElf => "not an ELF file",
                error.OutOfMemory => "out of memory",
                else => "a malformed ELF file",
            } });
            return null;
        };
    }

    /// The names of an export list as the shell checks read it (`api_exports.listed`).
    fn listOf(c: *Check, path: []const u8) ![]const []const u8 {
        return api_exports.listed(c.arena, try c.read(path));
    }

    /// The names of an export list as `pe` reads it: the first word of every line that is
    /// not blank or a comment, in the list's order.
    fn pecheckList(c: *Check, path: []const u8) ![]const []const u8 {
        const text = try c.read(path);
        var names: std.ArrayList([]const u8) = .empty;
        var lines = std.mem.splitScalar(u8, text, '\n');
        while (lines.next()) |line| {
            const trimmed = std.mem.trimStart(u8, line, py_space);
            if (trimmed.len == 0 or trimmed[0] == '#') continue;
            var words = std.mem.tokenizeAny(u8, trimmed, py_space);
            try names.append(c.arena, words.next().?);
        }
        return names.items;
    }

    /// Prints "NAME: what" on standard error; returns false, the check's result.
    fn complain(c: *Check, name: []const u8, comptime what: []const u8, args: anytype) bool {
        c.err.print("{s}: " ++ what ++ "\n", .{name} ++ args) catch {};
        return false;
    }

    fn usageError(c: *Check, comptime what: []const u8, args: anytype) !u8 {
        try c.err.print(usage ++ "check-exports: error: " ++ what ++ "\n", args);
        return 2;
    }

    fn isFile(c: *Check, path: []const u8) bool {
        const stat = Io.Dir.cwd().statFile(c.io, path, .{}) catch return false;
        return stat.kind == .file;
    }

    fn read(c: *Check, path: []const u8) ![]u8 {
        return Io.Dir.cwd().readFileAlloc(c.io, path, c.arena, .unlimited);
    }

    fn fmt(c: *Check, comptime format: []const u8, args: anytype) []const u8 {
        return std.fmt.allocPrint(c.arena, format, args) catch @panic("out of memory");
    }
};

const PeReport = struct {
    out: *Io.Writer,
    failures: usize = 0,

    fn fail(r: *PeReport, comptime what: []const u8, args: anytype) !void {
        r.failures += 1;
        try r.out.print("FAIL: " ++ what ++ "\n", args);
    }
};

fn peError(e: objfile.Error) []const u8 {
    return switch (e) {
        error.NoMz => "not a PE file (no MZ)",
        error.NoPeSignature => "not a PE file (no PE signature)",
        error.OutOfMemory => "out of memory",
        else => "a table points outside the file",
    };
}

/// What Python's str.split() and strip() take for white space, of ASCII.
const py_space = " \t\n\x0b\x0c\r\x1c\x1d\x1e\x1f";

fn eqlOpt(a: ?[]const u8, b: []const u8) bool {
    return if (a) |s| std.mem.eql(u8, s, b) else false;
}

/// Whether a sorted list holds `name`.
fn contains(sorted: []const []const u8, name: []const u8) bool {
    return std.sort.binarySearch([]const u8, sorted, name, orderName) != null;
}

fn orderName(key: []const u8, item: []const u8) std.math.Order {
    return std.mem.order(u8, key, item);
}

/// Writes what `diff a b` prints of two lists of lines, in its normal format: for each run of
/// lines that differ, "3d2", "5a6,7" or "8,9c10", then "< " before each line of `a` and "> "
/// before each of `b`, a change having "---" between the two. The runs are those of a longest
/// common subsequence.
fn diff(arena: Allocator, w: *Io.Writer, a: []const []const u8, b: []const []const u8) !void {
    // lcs[i * (b.len + 1) + j]: the length of a longest common subsequence of a[i..] and b[j..].
    const width = b.len + 1;
    const lcs = try arena.alloc(u32, (a.len + 1) * width);
    @memset(lcs, 0);
    var i = a.len;
    while (i > 0) {
        i -= 1;
        var j = b.len;
        while (j > 0) {
            j -= 1;
            lcs[i * width + j] = if (std.mem.eql(u8, a[i], b[j]))
                lcs[(i + 1) * width + j + 1] + 1
            else
                @max(lcs[(i + 1) * width + j], lcs[i * width + j + 1]);
        }
    }
    i = 0;
    var j: usize = 0;
    while (i < a.len or j < b.len) {
        if (i < a.len and j < b.len and std.mem.eql(u8, a[i], b[j])) {
            i += 1;
            j += 1;
            continue;
        }
        const a_start = i;
        const b_start = j;
        while (i < a.len or j < b.len) {
            if (i < a.len and j < b.len and std.mem.eql(u8, a[i], b[j])) break;
            if (j == b.len or (i < a.len and lcs[(i + 1) * width + j] >= lcs[i * width + j + 1]))
                i += 1
            else
                j += 1;
        }
        const deleted = a[a_start..i];
        const added = b[b_start..j];
        if (added.len == 0) {
            try w.print("{f}d{d}\n", .{ Range{ .first = a_start + 1, .last = i }, b_start });
        } else if (deleted.len == 0) {
            try w.print("{d}a{f}\n", .{ a_start, Range{ .first = b_start + 1, .last = j } });
        } else {
            try w.print("{f}c{f}\n", .{
                Range{ .first = a_start + 1, .last = i }, Range{ .first = b_start + 1, .last = j },
            });
        }
        for (deleted) |line| try w.print("< {s}\n", .{line});
        if (deleted.len != 0 and added.len != 0) try w.writeAll("---\n");
        for (added) |line| try w.print("> {s}\n", .{line});
    }
}

/// Lines `first` to `last` (counted from 1) as diff writes them: "4" or "4,6".
const Range = struct {
    first: usize,
    last: usize,

    pub fn format(r: Range, w: *Io.Writer) Io.Writer.Error!void {
        if (r.first == r.last) return w.print("{d}", .{r.first});
        return w.print("{d},{d}", .{ r.first, r.last });
    }
};

/// Whether `name` matches the shell pattern `pattern` as Python's fnmatch.fnmatchcase does it:
/// `*` any text, `?` any character, `[...]` and `[!...]` a set (a `]` first is in it), a `[`
/// that is not closed itself.
fn globMatch(pattern: []const u8, name: []const u8) bool {
    if (pattern.len == 0) return name.len == 0;
    switch (pattern[0]) {
        '*' => {
            for (0..name.len + 1) |k| if (globMatch(pattern[1..], name[k..])) return true;
            return false;
        },
        '?' => return name.len != 0 and globMatch(pattern[1..], name[1..]),
        '[' => set: {
            var k: usize = 1;
            const negate = k < pattern.len and pattern[k] == '!';
            if (negate) k += 1;
            if (k < pattern.len and pattern[k] == ']') k += 1;
            const close = std.mem.findScalarPos(u8, pattern, k, ']') orelse break :set;
            if (name.len == 0) return false;
            const items = pattern[if (negate) 2 else 1..close];
            var in = false;
            var m: usize = 0;
            while (m < items.len) : (m += 1) {
                if (m + 2 < items.len and items[m + 1] == '-') {
                    if (items[m] <= name[0] and name[0] <= items[m + 2]) in = true;
                    m += 2;
                } else if (items[m] == name[0]) in = true;
            }
            return in != negate and globMatch(pattern[close + 1 ..], name[1..]);
        },
        else => {},
    }
    return name.len != 0 and name[0] == pattern[0] and globMatch(pattern[1..], name[1..]);
}

/// The text with every CR LF made LF.
fn withoutCr(arena: Allocator, text: []const u8) ![]const u8 {
    const size = std.mem.replacementSize(u8, text, "\r\n", "\n");
    const result = try arena.alloc(u8, size);
    _ = std.mem.replace(u8, text, "\r\n", "\n", result);
    return result;
}

/// Bytes as Python's repr() writes them: b'...'.
const PyBytes = struct {
    bytes: []const u8,

    pub fn format(p: PyBytes, w: *Io.Writer) Io.Writer.Error!void {
        const quote: u8 = if (std.mem.findScalar(u8, p.bytes, '\'') != null and
            std.mem.findScalar(u8, p.bytes, '"') == null) '"' else '\'';
        try w.print("b{c}", .{quote});
        for (p.bytes) |ch| switch (ch) {
            '\\' => try w.writeAll("\\\\"),
            '\t' => try w.writeAll("\\t"),
            '\n' => try w.writeAll("\\n"),
            '\r' => try w.writeAll("\\r"),
            0x20...0x5b, 0x5d...0x7e => {
                if (ch == quote) try w.writeByte('\\');
                try w.writeByte(ch);
            },
            else => try w.print("\\x{x:0>2}", .{ch}),
        };
        try w.writeByte(quote);
    }
};

test globMatch {
    try std.testing.expect(globMatch("api-ms-win-crt-*.dll", "api-ms-win-crt-runtime-l1-1-0.dll"));
    try std.testing.expect(globMatch("kernel32.dll", "kernel32.dll"));
    try std.testing.expect(!globMatch("kernel32.dll", "kernel32.dl"));
    try std.testing.expect(globMatch("[!a]?.dll", "bx.dll"));
    try std.testing.expect(!globMatch("[!a]?.dll", "ax.dll"));
    try std.testing.expect(globMatch("[a-c]", "b"));
    try std.testing.expect(globMatch("[x", "[x"));
}

test diff {
    var arena: std.heap.ArenaAllocator = .init(std.testing.allocator);
    defer arena.deinit();
    var buffer: [256]u8 = undefined;
    var w: Io.Writer = .fixed(&buffer);
    try diff(arena.allocator(), &w, &.{ "a", "b", "c" }, &.{ "a", "c", "d" });
    try std.testing.expectEqualStrings("2d1\n< b\n3a3\n> d\n", w.buffered());
}
