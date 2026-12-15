//! What libclarus.so.1 is held to export: src/api/exports.txt
//! is exactly the functions include/clarus.h declares CLARUS_API, and the library exports exactly
//! the names of that list, each in version node CLARUS_1 (as `nm -D --defined-only` names them,
//! NAME@@CLARUS_1), under the soname libclarus.so.1.
//!
//! The lists are worked out here and the programs that hold a library to them compare them and
//! say what differs in their own words: check-exports (its `api` mode) and dist (`--check-linux`).
//! Every list is sorted by its bytes (LC_ALL=C sort) with no name twice, as the script's
//! `sort -u` made them.

const std = @import("std");
const Allocator = std.mem.Allocator;

/// The list of the exported names, relative to the top of the tree.
pub const list_path = "src/api/exports.txt";
/// The header whose CLARUS_API functions the list must name.
pub const header_path = "include/clarus.h";
/// The version node every name is exported in, and itself a name the library defines.
pub const version_node = "CLARUS_1";
pub const soname = "libclarus.so.1";

/// The names of an export list as the script read it (`sed -e '/^[[:space:]]*$/d' -e '/^#/d' |
/// sort -u`): every other line whole. A checkout made on Windows may end its lines in CR LF.
pub fn listed(arena: Allocator, text: []const u8) Allocator.Error![]const []const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    var it = std.mem.splitScalar(u8, text, '\n');
    while (it.next()) |raw| {
        if (it.index == null and raw.len == 0) break;
        const line = std.mem.trimEnd(u8, raw, "\r");
        if (std.mem.trim(u8, line, space).len == 0 or line[0] == '#') continue;
        try names.append(arena, line);
    }
    return sortUnique(arena, names.items);
}

/// The functions a header declares CLARUS_API, as the script's
/// `sed -n 's/^CLARUS_API[^(]*[ *]\([A-Za-z_][A-Za-z0-9_]*\)(.*/\1/p'` finds them: on a line that
/// begins with CLARUS_API, the name just before the first opening parenthesis, after a space or
/// a star.
pub fn declared(arena: Allocator, header: []const u8) Allocator.Error![]const []const u8 {
    const prefix = "CLARUS_API";
    var names: std.ArrayList([]const u8) = .empty;
    var lines = std.mem.splitScalar(u8, header, '\n');
    while (lines.next()) |raw| {
        const line = std.mem.trimEnd(u8, raw, "\r");
        if (!std.mem.startsWith(u8, line, prefix)) continue;
        const paren = std.mem.findScalarPos(u8, line, prefix.len, '(') orelse continue;
        var start = paren;
        while (start > prefix.len and isIdentifier(line[start - 1])) start -= 1;
        if (start == paren or start == prefix.len) continue;
        if (!isIdentifierStart(line[start])) continue;
        if (line[start - 1] != ' ' and line[start - 1] != '*') continue;
        try names.append(arena, line[start..paren]);
    }
    return sortUnique(arena, names.items);
}

/// The names the library must export: those of the list, each in the version node, in the
/// list's order.
pub fn wanted(arena: Allocator, list: []const []const u8) Allocator.Error![]const []const u8 {
    const names = try arena.alloc([]const u8, list.len);
    for (names, list) |*name, item| name.* = try std.fmt.allocPrint(arena, "{s}@@" ++ version_node, .{item});
    return names;
}

/// The names a library exports, given as `nm -D --defined-only` prints them
/// (objfile.Elf.Symbol.nmName), but for the version node's own symbol.
pub fn exported(arena: Allocator, nm_names: []const []const u8) Allocator.Error![]const []const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    for (nm_names) |name| {
        if (!std.mem.eql(u8, name, version_node)) try names.append(arena, name);
    }
    return sortUnique(arena, names.items);
}

/// Whether two lists hold the same names in the same order.
pub fn equal(a: []const []const u8, b: []const []const u8) bool {
    if (a.len != b.len) return false;
    for (a, b) |x, y| if (!std.mem.eql(u8, x, y)) return false;
    return true;
}

/// The names sorted by their bytes, each once.
pub fn sortUnique(arena: Allocator, names: []const []const u8) Allocator.Error![]const []const u8 {
    const sorted = try arena.dupe([]const u8, names);
    std.mem.sort([]const u8, sorted, {}, lessThan);
    var n: usize = 0;
    for (sorted) |name| {
        if (n != 0 and std.mem.eql(u8, sorted[n - 1], name)) continue;
        sorted[n] = name;
        n += 1;
    }
    return sorted[0..n];
}

/// What `[[:space:]]` matches in the C locale.
const space = " \t\n\x0b\x0c\r";

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn isIdentifierStart(ch: u8) bool {
    return std.ascii.isAlphabetic(ch) or ch == '_';
}

fn isIdentifier(ch: u8) bool {
    return std.ascii.isAlphanumeric(ch) or ch == '_';
}

test declared {
    var arena: std.heap.ArenaAllocator = .init(std.testing.allocator);
    defer arena.deinit();
    const names = try declared(arena.allocator(),
        \\CLARUS_API uint32_t    clarus_version(void);
        \\CLARUS_API const char *clarus_status_string(clarus_status status);
        \\ CLARUS_API int indented(void);
        \\CLARUS_API int (*pointer)(void);
        \\CLARUS_APIint glued(void);
    );
    try std.testing.expectEqual(3, names.len);
    try std.testing.expectEqualStrings("clarus_status_string", names[0]);
    try std.testing.expectEqualStrings("clarus_version", names[1]);
    // sed's [^(]* takes "int" and [ *] the space.
    try std.testing.expectEqualStrings("glued", names[2]);
}

test listed {
    var arena: std.heap.ArenaAllocator = .init(std.testing.allocator);
    defer arena.deinit();
    const names = try listed(arena.allocator(), "# comment\r\nclarus_b\r\n\r\n  \nclarus_a\nclarus_b\n");
    try std.testing.expectEqual(2, names.len);
    try std.testing.expectEqualStrings("clarus_a", names[0]);
    try std.testing.expectEqualStrings("clarus_b", names[1]);
}
