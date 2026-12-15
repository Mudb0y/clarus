//! What a Linux package is held to before it is made (`dist package ... --check-linux ARCH`): the
//! library, the program and the module are code for ARCH; they ask glibc for nothing newer than
//! the package's glibc and for nothing private, and need no library but glibc's own,
//! libclarus.so.1 (the program and the module) and libspeechd_module.so.0 (the module); none
//! names a directory of the machine that built it to find libraries in; the library exports exactly the names of src/api/exports.txt in CLARUS_1
//! under the soname libclarus.so.1 (as `check-exports api` holds it); the program and the module
//! ask for the standard loader of ARCH, and look for the library in $ORIGIN/../lib and
//! $ORIGIN/../../lib.
//!
//! The files are read with the module "objfile" (tools/dev/objfile.zig), and the lists the
//! library is held to are those of the module "api_exports" (tools/dev/api_exports.zig), which
//! check-exports holds a library of a build to.

const std = @import("std");
const elf = std.elf;
const Io = std.Io;
const Allocator = std.mem.Allocator;
const objfile = @import("objfile");
const api_exports = @import("api_exports");

/// The files a Linux package is checked by, as the archive names them.
pub const library_path = "lib/libclarus.so.1";
pub const program_path = "bin/clarus";
pub const module_path = "libexec/speech-dispatcher-modules/sd_clarus";

pub const Arch = struct {
    name: []const u8,
    machine: elf.EM,
    interpreter: []const u8,
};

pub const archs = [_]Arch{
    .{ .name = "x86_64", .machine = .X86_64, .interpreter = "/lib64/ld-linux-x86-64.so.2" },
    .{ .name = "aarch64", .machine = .AARCH64, .interpreter = "/lib/ld-linux-aarch64.so.1" },
};

pub fn findArch(name: []const u8) ?Arch {
    for (archs) |arch| {
        if (std.mem.eql(u8, arch.name, name)) return arch;
    }
    return null;
}

/// The three files, their bytes as the package will carry them (null when no --put gave one).
pub const Files = struct {
    library: ?[]const u8,
    program: ?[]const u8,
    module: ?[]const u8,
};

/// Why a package is refused: a message for "dist: MESSAGE; no package", made with the arena.
pub const Refusal = struct { message: []const u8 };

/// Checks the three files of a Linux package for `arch` and glibc `glibc`; returns null when
/// they hold, or why not. The export list and the header are read from the tree (the working
/// directory).
pub fn check(arena: Allocator, io: Io, arch: Arch, glibc: []const u8, files: Files) !?Refusal {
    const Role = enum { library, program, module };
    const roles = [_]struct { role: Role, path: []const u8, bytes: ?[]const u8 }{
        .{ .role = .library, .path = library_path, .bytes = files.library },
        .{ .role = .program, .path = program_path, .bytes = files.program },
        .{ .role = .module, .path = module_path, .bytes = files.module },
    };
    var parsed: [roles.len]objfile.Elf = undefined;
    for (roles, &parsed) |r, *object| {
        const f = r.path;
        const bytes = r.bytes orelse return refuse(arena, "there is no {s}", .{f});
        object.* = objfile.Elf.parse(arena, bytes) catch return refuse(arena, "{s} is not {s} code", .{ f, arch.name });
        if (!object.header.is_64 or object.header.machine != arch.machine)
            return refuse(arena, "{s} is not {s} code", .{ f, arch.name });

        for (object.needed) |n| {
            if (isAny(n, &.{ "libc.so.6", "libm.so.6", "libpthread.so.0", "libdl.so.2" }) or
                std.mem.startsWith(u8, n, "ld-linux-"))
            {
                continue;
            }
            if (std.mem.eql(u8, n, "libclarus.so.1")) {
                if (r.role == .library) return refuse(arena, "{s} needs {s}", .{ f, n });
                continue;
            }
            if (std.mem.eql(u8, n, "libspeechd_module.so.0")) {
                if (r.role != .module) return refuse(arena, "{s} needs {s}", .{ f, n });
                continue;
            }
            return refuse(arena, "{s} needs {s}, which is neither part of glibc nor of Clarus or Speech Dispatcher", .{ f, n });
        }
        for (searchPaths(object.*)) |search_path| {
            const paths = search_path orelse continue;
            var it = std.mem.tokenizeAny(u8, paths, ": \t\n");
            while (it.next()) |p| {
                if (std.mem.eql(u8, p, "$ORIGIN") or std.mem.startsWith(u8, p, "$ORIGIN/")) continue;
                return refuse(arena, "{s} looks for libraries in {s}, outside its package", .{ f, p });
            }
        }
        var newest: ?[]const u8 = null;
        // The names of the versions the object defines and those it needs (readelf -V's "Name:").
        var version_names: std.ArrayList([]const u8) = .empty;
        for (object.definitions) |d| try version_names.append(arena, d.name);
        try version_names.appendSlice(arena, try object.neededVersionNames(arena));
        for (version_names.items) |name| {
            if (std.mem.startsWith(u8, name, "GLIBC_PRIVATE"))
                return refuse(arena, "{s} uses glibc's private interface", .{f});
            const v = glibcVersion(name) orelse continue;
            if (newest == null or !versionLessThan(v, newest.?)) newest = v;
        }
        if (newest) |v| {
            if (versionLessThan(glibc, v)) return refuse(arena, "{s} asks for GLIBC_{s}, newer than {s}", .{ f, v, glibc });
        }
    }
    for (roles, parsed) |r, object| {
        if (r.role == .library) continue;
        if (!std.mem.eql(u8, object.interpreter orelse "", arch.interpreter))
            return refuse(arena, "{s} does not ask for the loader {s}", .{ r.path, arch.interpreter });
    }
    if (!searches(parsed[1], "$ORIGIN/../lib"))
        return refuse(arena, "{s} does not look for the library in $ORIGIN/../lib", .{program_path});
    if (!searches(parsed[2], "$ORIGIN/../../lib"))
        return refuse(arena, "{s} does not look for the library in $ORIGIN/../../lib", .{module_path});
    if (!try checkExports(arena, io, &parsed[0]))
        return refuse(arena, "{s} does not export what it should", .{library_path});
    return null;
}

fn refuse(arena: Allocator, comptime format: []const u8, args: anytype) !?Refusal {
    return .{ .message = try std.fmt.allocPrint(arena, format, args) };
}

/// An object's RPATH and RUNPATH, each a list separated by ':', or null when it has none.
fn searchPaths(object: objfile.Elf) [2]?[]const u8 {
    return .{ object.rpath, object.runpath };
}

/// Whether one of an object's RPATH or RUNPATH entries has `path` in it.
fn searches(object: objfile.Elf, path: []const u8) bool {
    for (searchPaths(object)) |search_path| {
        const paths = search_path orelse continue;
        if (std.mem.find(u8, paths, path) != null) return true;
    }
    return false;
}

/// As `check-exports api`: the list is exactly the CLARUS_API functions of the header, and the
/// library exports exactly the list, each name in CLARUS_1, under the soname libclarus.so.1. Says
/// what differs on standard error.
fn checkExports(arena: Allocator, io: Io, library: *const objfile.Elf) !bool {
    const list_path = api_exports.list_path;
    const header_path = api_exports.header_path;
    const cwd = Io.Dir.cwd();
    const list_text = cwd.readFileAlloc(io, list_path, arena, .unlimited) catch {
        std.debug.print("dist: {s}, the list of the exported names, is missing\n", .{list_path});
        return false;
    };
    const header_text = try cwd.readFileAlloc(io, header_path, arena, .unlimited);

    const listed = try api_exports.listed(arena, list_text);
    const declared = try api_exports.declared(arena, header_text);
    if (!api_exports.equal(listed, declared)) {
        std.debug.print("dist: {s} and the CLARUS_API functions of {s} differ (< list, > header):\n", .{ list_path, header_path });
        printDifference(listed, declared);
        return false;
    }

    var names: std.ArrayList([]const u8) = .empty;
    for (try library.definedSymbols(arena)) |symbol| try names.append(arena, try symbol.nmName(arena));
    const have = try api_exports.exported(arena, names.items);
    const wanted = try api_exports.wanted(arena, listed);
    if (!api_exports.equal(wanted, have)) {
        std.debug.print("dist: {s} does not export exactly the names of {s} in {s} (< wanted, > exported):\n", .{
            library_path, list_path, api_exports.version_node,
        });
        printDifference(wanted, have);
        return false;
    }
    if (!std.mem.eql(u8, library.soname orelse "", api_exports.soname)) {
        std.debug.print("dist: {s} has no soname {s}\n", .{ library_path, api_exports.soname });
        return false;
    }
    return true;
}

/// Prints, as diff of two sorted lists would, what only one of them has.
fn printDifference(a: []const []const u8, b: []const []const u8) void {
    var i: usize = 0;
    var j: usize = 0;
    while (i < a.len or j < b.len) {
        if (j == b.len or (i < a.len and std.mem.lessThan(u8, a[i], b[j]))) {
            std.debug.print("< {s}\n", .{a[i]});
            i += 1;
        } else if (i == a.len or std.mem.lessThan(u8, b[j], a[i])) {
            std.debug.print("> {s}\n", .{b[j]});
            j += 1;
        } else {
            i += 1;
            j += 1;
        }
    }
}

fn isAny(item: []const u8, list: []const []const u8) bool {
    for (list) |entry| {
        if (std.mem.eql(u8, item, entry)) return true;
    }
    return false;
}

/// The version of a symbol version GLIBC_2.28 (what readelf's `Name: GLIBC_\([0-9][0-9.]*\)`
/// finds), or null for another name.
fn glibcVersion(name: []const u8) ?[]const u8 {
    const rest = std.mem.cutPrefix(u8, name, "GLIBC_") orelse return null;
    if (rest.len == 0 or !std.ascii.isDigit(rest[0])) return null;
    var end: usize = 0;
    while (end < rest.len and (std.ascii.isDigit(rest[end]) or rest[end] == '.')) end += 1;
    return rest[0..end];
}

/// Whether version `a` comes before `b` as `sort -t. -k1,1n -k2,2n -k3,3n` orders them.
fn versionLessThan(a: []const u8, b: []const u8) bool {
    var ia = std.mem.splitScalar(u8, a, '.');
    var ib = std.mem.splitScalar(u8, b, '.');
    for (0..3) |_| {
        const x = number(ia.next() orelse "");
        const y = number(ib.next() orelse "");
        if (x != y) return x < y;
    }
    return false;
}

fn number(field: []const u8) u64 {
    var n: u64 = 0;
    for (field) |c| {
        if (!std.ascii.isDigit(c)) break;
        n = n *| 10 +| (c - '0');
    }
    return n;
}

test glibcVersion {
    try std.testing.expectEqualStrings("2.2.5", glibcVersion("GLIBC_2.2.5").?);
    try std.testing.expect(glibcVersion("GLIBC_PRIVATE") == null);
    try std.testing.expect(versionLessThan("2.17", "2.28"));
    try std.testing.expect(!versionLessThan("2.28", "2.28"));
    try std.testing.expect(versionLessThan("2.9", "2.10"));
}
