//! The archives of the packages, made to be the same byte for byte from the same files: entries
//! in name order, one fixed time, no owner names. A tar.gz is what
//! `tar --sort=name --owner=0 --group=0 --numeric-owner | gzip -n -9` makes, with a directory
//! entry before what is in it; a zip is what `zip -X` makes of a sorted list of files: no extra
//! fields, and every file stored or deflated, whichever is smaller.

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;
const flate = std.compress.flate;
const TarHeader = std.tar.Writer.Header;

pub const Entry = struct {
    /// The path in the archive, with '/' and no '/' at its end.
    path: []const u8,
    /// The permissions it is given (0o755 or 0o644; 0o777 for a link).
    mode: u32,
    content: Content,

    pub const Content = union(enum) {
        file: []const u8,
        /// A symbolic link to this target (tar only).
        link: []const u8,
    };
};

/// The time every entry is given: 1980-01-01 00:00:00 UTC, the first that a zip can say.
pub const timestamp = 315532800;

/// Sorts entries as tar --sort=name walks a tree: by name within a directory, a directory before
/// what it holds (a path is compared as its list of components).
pub fn sort(entries: []Entry) void {
    std.mem.sort(Entry, entries, {}, entryLessThan);
}

fn entryLessThan(_: void, a: Entry, b: Entry) bool {
    return pathLessThan(a.path, b.path);
}

pub fn pathLessThan(a: []const u8, b: []const u8) bool {
    for (a[0..@min(a.len, b.len)], b[0..@min(a.len, b.len)]) |x, y| {
        if (x == y) continue;
        if (x == '/') return true;
        if (y == '/') return false;
        return x < y;
    }
    return a.len < b.len;
}

/// Writes a gzip-compressed tar of sorted `entries`, with an entry for every directory above a
/// file, mode 0755.
pub fn writeTarGz(arena: Allocator, entries: []const Entry, out: *Io.Writer) !void {
    var tar: Io.Writer.Allocating = .init(arena);
    const w = &tar.writer;
    var dirs: std.StringHashMapUnmanaged(void) = .empty;
    for (entries) |entry| {
        // Every directory above it that has not had its entry yet: since a directory sorts
        // before what it holds, this is the first entry under it.
        var end: usize = 0;
        while (std.mem.findScalarPos(u8, entry.path, end, '/')) |slash| : (end = slash + 1) {
            const dir = entry.path[0 .. slash + 1];
            if ((try dirs.getOrPut(arena, dir)).found_existing) continue;
            try writeTarHeader(w, .directory, dir, 0o755, 0, "");
        }
        switch (entry.content) {
            .file => |bytes| {
                try writeTarHeader(w, .regular, entry.path, entry.mode, bytes.len, "");
                try w.writeAll(bytes);
                try w.splatByteAll(0, (512 - bytes.len % 512) % 512);
            },
            .link => |target| try writeTarHeader(w, .symbolic_link, entry.path, entry.mode, 0, target),
        }
    }
    // The end of the archive, two blocks of zeros, which tar programs look for.
    try w.splatByteAll(0, 2 * 512);

    try compress(arena, out, .gzip, tar.written());
}

/// Deflates `bytes` at the best level into `out`, in `container` (gzip's header has no name and
/// no time).
fn compress(arena: Allocator, out: *Io.Writer, container: flate.Container, bytes: []const u8) !void {
    const buffer = try arena.alloc(u8, flate.max_window_len);
    const c = try arena.create(flate.Compress);
    c.* = try .init(out, buffer, container, .best);
    try c.writer.writeAll(bytes);
    try c.finish();
}

fn writeTarHeader(
    w: *Io.Writer,
    kind: TarHeader.FileType,
    path: []const u8,
    mode: u32,
    size: u64,
    link: []const u8,
) !void {
    var header: TarHeader = .init(kind);
    try header.setPath("", path);
    try header.setMode(mode);
    try header.setSize(size);
    try header.setMtime(timestamp);
    header.uid = "0000000".*;
    header.gid = "0000000".*;
    if (kind == .symbolic_link) try header.setLinkname(link);
    try header.write(w);
}

/// Writes a zip of sorted `entries`, which must all be files.
pub fn writeZip(arena: Allocator, entries: []const Entry, out: *Io.Writer) !void {
    const Central = struct { entry: Entry, crc: u32, method: u16, size: u32, offset: u32 };
    const central = try arena.alloc(Central, entries.len);
    var offset: u64 = 0;
    for (entries, central) |entry, *c| {
        const bytes = switch (entry.content) {
            .file => |bytes| bytes,
            .link => return error.LinkInZip,
        };
        const deflated = try deflate(arena, bytes);
        const stored = deflated.len >= bytes.len;
        const data = if (stored) bytes else deflated;
        if (bytes.len > std.math.maxInt(u32) or offset > std.math.maxInt(u32)) return error.ZipTooLarge;
        c.* = .{
            .entry = entry,
            .crc = std.hash.Crc32.hash(bytes),
            .method = if (stored) 0 else 8,
            .size = @intCast(data.len),
            .offset = @intCast(offset),
        };
        try w32(out, 0x04034b50);
        try w16(out, versionNeeded(c.method));
        try w16(out, flags(entry.path));
        try w16(out, c.method);
        try w16(out, dos_time);
        try w16(out, dos_date);
        try w32(out, c.crc);
        try w32(out, c.size);
        try w32(out, @intCast(bytes.len));
        try w16(out, @intCast(entry.path.len));
        try w16(out, 0);
        try out.writeAll(entry.path);
        try out.writeAll(data);
        offset += 30 + entry.path.len + data.len;
    }
    const directory_offset = offset;
    for (central) |c| {
        try w32(out, 0x02014b50);
        // Made by Unix (3), zip 3.0, so that the modes below are read.
        try w16(out, 3 << 8 | 30);
        try w16(out, versionNeeded(c.method));
        try w16(out, flags(c.entry.path));
        try w16(out, c.method);
        try w16(out, dos_time);
        try w16(out, dos_date);
        try w32(out, c.crc);
        try w32(out, c.size);
        try w32(out, @intCast(c.entry.content.file.len));
        try w16(out, @intCast(c.entry.path.len));
        try w16(out, 0); // extra field
        try w16(out, 0); // comment
        try w16(out, 0); // disk
        try w16(out, 0); // internal attributes
        try w32(out, (0o100000 | c.entry.mode) << 16);
        try w32(out, c.offset);
        try out.writeAll(c.entry.path);
        offset += 46 + c.entry.path.len;
    }
    if (entries.len > std.math.maxInt(u16) or offset > std.math.maxInt(u32)) return error.ZipTooLarge;
    try w32(out, 0x06054b50);
    try w16(out, 0);
    try w16(out, 0);
    try w16(out, @intCast(entries.len));
    try w16(out, @intCast(entries.len));
    try w32(out, @intCast(offset - directory_offset));
    try w32(out, @intCast(directory_offset));
    try w16(out, 0);
}

/// 1980-01-01 00:00:00 in MS-DOS form: `timestamp`.
const dos_time = 0;
const dos_date = (0 << 9) | (1 << 5) | 1;

fn versionNeeded(method: u16) u16 {
    return if (method == 8) 20 else 10;
}

/// Bit 11 says the name is UTF-8, which only a name outside ASCII needs.
fn flags(path: []const u8) u16 {
    for (path) |c| if (c >= 0x80) return 1 << 11;
    return 0;
}

fn deflate(arena: Allocator, bytes: []const u8) ![]const u8 {
    var out: Io.Writer.Allocating = try .initCapacity(arena, bytes.len / 2 + 64);
    try compress(arena, &out.writer, .raw, bytes);
    return out.written();
}

fn w16(out: *Io.Writer, value: u16) !void {
    try out.writeInt(u16, value, .little);
}

fn w32(out: *Io.Writer, value: u32) !void {
    try out.writeInt(u32, value, .little);
}

test pathLessThan {
    try std.testing.expect(pathLessThan("a/b", "a-b"));
    try std.testing.expect(pathLessThan("a", "a/b"));
    try std.testing.expect(pathLessThan("lib/libclarus.so", "lib/libclarus.so.1"));
    try std.testing.expect(!pathLessThan("b", "a/b"));
}
