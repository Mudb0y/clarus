//! dist -- makes Clarus's packages, and gathers them for a nightly release. Run from the top of
//! the tree (build.zig runs it so).
//!
//!     dist package zip|tar.gz [--top DIR] -o OUT [--check-linux ARCH [--glibc VERSION]]
//!         [--put PATH=FILE]... [--link PATH=TARGET]... [--datac DATAC] [--notices-of PACK]...
//!
//! writes the archive OUT: each FILE at PATH (under DIR/ with --top), and with --link (tar only)
//! PATH a symbolic link to TARGET. With --datac it reads the manifest of each PACK
//! (`DATAC --dump PACK`) and puts under notices/ the notice of every data set one names
//! (notices/NAME.txt of the tree) and notices/LICENCES; a notice the tree does not have stops the
//! package. `--check-linux ARCH` first holds the files put at bin/clarus, lib/libclarus.so.1 and
//! libexec/speech-dispatcher-modules/sd_clarus to what linux.zig holds them to, for glibc VERSION
//! (2.28 unless given). Nothing is written unless every check holds.
//!
//! The archive is the same byte for byte from the same files (archive.zig). In a tar, install,
//! bin/*, libexec/** and lib/*.so* are mode 0755 and the rest 0644.
//!
//!     dist nightly version
//!     dist nightly assets OUT_DIR VERSION
//!
//! are the two steps of a nightly build that are this tool's (.github/workflows/nightly.yml).
//! `version` prints the version of a nightly of the checked-out commit: the library's version
//! (CLARUS_VERSION_* in include/clarus.h) and the commit's date in UTC as a fourth number,
//! 1.0.0.20261212. It orders a nightly after the release it is built on and before the next one,
//! and it is all numbers and dots, as NVDA wants of an add-on's version. `assets` gathers the
//! packages of a release build of that commit (zig-out/dist/clarus-{x86,x64,arm64}.zip,
//! zig-out/dist/clarus-linux-{x86_64,aarch64}.tar.gz, zig-out/dist/clarus-kernel-src.tar.gz,
//! zig-out/nvda/clarus-VERSION.nvda-addon)
//! under the names the nightly release gives them, in OUT_DIR/assets/ with SHA256SUMS, and writes
//! the release's text to OUT_DIR/notes.md. The names have no version in them, so a link to one
//! stays good from one nightly to the next.

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;
const archive = @import("archive.zig");
const linux = @import("linux.zig");

const usage =
    \\usage: dist package zip|tar.gz [--top DIR] -o OUT [--check-linux ARCH [--glibc VERSION]]
    \\           [--put PATH=FILE]... [--link PATH=TARGET]... [--datac DATAC] [--notices-of PACK]...
    \\       dist nightly version
    \\       dist nightly assets OUT_DIR VERSION
    \\
;

/// The oldest glibc a Linux package runs on, unless --glibc says otherwise.
const default_glibc = "2.28";

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const io = init.io;
    const args = try init.minimal.args.toSlice(arena);
    if (args.len >= 2 and std.mem.eql(u8, args[1], "package")) return package(arena, io, args[2..]);
    if (args.len == 3 and std.mem.eql(u8, args[1], "nightly") and std.mem.eql(u8, args[2], "version")) {
        const version = try nightlyVersion(arena, io);
        try printOut(io, "{s}\n", .{version});
        return;
    }
    if (args.len == 5 and std.mem.eql(u8, args[1], "nightly") and std.mem.eql(u8, args[2], "assets"))
        return nightlyAssets(arena, io, init.environ_map, args[3], args[4]);
    usageError();
}

fn usageError() noreturn {
    std.debug.print(usage, .{});
    std.process.exit(2);
}

/// Ends the program with "dist: WHAT" on standard error and status 1.
fn fail(comptime what: []const u8, args: anytype) noreturn {
    std.debug.print("dist: " ++ what ++ "\n", args);
    std.process.exit(1);
}

fn printOut(io: Io, comptime format: []const u8, args: anytype) !void {
    var buffer: [1024]u8 = undefined;
    var w = Io.File.stdout().writerStreaming(io, &buffer);
    try w.interface.print(format, args);
    try w.interface.flush();
}

const Format = enum { zip, @"tar.gz" };

fn package(arena: Allocator, io: Io, args: []const []const u8) !void {
    if (args.len == 0) usageError();
    const format = std.meta.stringToEnum(Format, args[0]) orelse usageError();
    var top: ?[]const u8 = null;
    var out: ?[]const u8 = null;
    var check_linux: ?[]const u8 = null;
    var glibc: []const u8 = default_glibc;
    var datac: ?[]const u8 = null;
    var packs: std.ArrayList([]const u8) = .empty;
    var entries: std.ArrayList(archive.Entry) = .empty;
    // The file each --put names, by its path in the archive (for --check-linux).
    var sources: std.StringHashMapUnmanaged([]const u8) = .empty;

    var i: usize = 1;
    while (i < args.len) : (i += 1) {
        const arg = args[i];
        if (i + 1 == args.len) usageError();
        i += 1;
        const value = args[i];
        if (std.mem.eql(u8, arg, "--top")) {
            top = try checkPath(value);
        } else if (std.mem.eql(u8, arg, "-o")) {
            out = value;
        } else if (std.mem.eql(u8, arg, "--check-linux")) {
            check_linux = value;
        } else if (std.mem.eql(u8, arg, "--glibc")) {
            glibc = value;
        } else if (std.mem.eql(u8, arg, "--datac")) {
            datac = value;
        } else if (std.mem.eql(u8, arg, "--notices-of")) {
            try packs.append(arena, value);
        } else if (std.mem.eql(u8, arg, "--put") or std.mem.eql(u8, arg, "--link")) {
            const eq = std.mem.findScalar(u8, value, '=') orelse usageError();
            const path = try checkPath(value[0..eq]);
            const target = value[eq + 1 ..];
            if (std.mem.eql(u8, arg, "--put")) {
                const bytes = Io.Dir.cwd().readFileAlloc(io, target, arena, .unlimited) catch |err|
                    fail("cannot read {s}: {t}", .{ target, err });
                try sources.put(arena, path, bytes);
                try entries.append(arena, .{ .path = path, .mode = mode(path), .content = .{ .file = bytes } });
            } else {
                if (format != .@"tar.gz") fail("--link {s}: a zip has no symbolic links", .{value});
                if (target.len == 0) usageError();
                try entries.append(arena, .{ .path = path, .mode = 0o777, .content = .{ .link = target } });
            }
        } else {
            usageError();
        }
    }
    const out_path = out orelse usageError();
    if (packs.items.len != 0 and datac == null) usageError();

    if (check_linux) |name| {
        const arch = linux.findArch(name) orelse fail("there is no Linux package for {s}", .{name});
        const files: linux.Files = .{
            .library = sources.get(linux.library_path),
            .program = sources.get(linux.program_path),
            .module = sources.get(linux.module_path),
        };
        if (try linux.check(arena, io, arch, glibc, files)) |refusal| fail("{s}; no package", .{refusal.message});
    }

    var notices: usize = 0;
    if (datac) |program| {
        for (try neededNotices(arena, io, program, packs.items)) |name| {
            const from = try std.fmt.allocPrint(arena, "notices/{s}.txt", .{name});
            const bytes = Io.Dir.cwd().readFileAlloc(io, from, arena, .unlimited) catch |err| switch (err) {
                error.FileNotFound => fail(
                    "a pack names the notice {s} and notices/{s}.txt does not exist; no package",
                    .{ name, name },
                ),
                else => |e| return e,
            };
            try entries.append(arena, .{ .path = from, .mode = 0o644, .content = .{ .file = bytes } });
            notices += 1;
        }
        const licences = try Io.Dir.cwd().readFileAlloc(io, "notices/LICENCES", arena, .unlimited);
        try entries.append(arena, .{ .path = "notices/LICENCES", .mode = 0o644, .content = .{ .file = licences } });
        notices += 1;
    }

    archive.sort(entries.items);
    for (entries.items, 0..) |entry, n| {
        if (n != 0 and std.mem.eql(u8, entries.items[n - 1].path, entry.path))
            fail("{s} is given twice", .{entry.path});
        // A path below a file: the file sorts just before what would be under it, or before
        // other entries that sort between the two.
        for (entries.items[0..n]) |above| {
            if (above.path.len < entry.path.len and std.mem.startsWith(u8, entry.path, above.path) and
                entry.path[above.path.len] == '/')
            {
                fail("{s} is a file, and {s} would be in it", .{ above.path, entry.path });
            }
        }
    }
    if (top) |dir| {
        for (entries.items) |*entry| entry.path = try std.fmt.allocPrint(arena, "{s}/{s}", .{ dir, entry.path });
    }

    var bytes: Io.Writer.Allocating = try .initCapacity(arena, 1 << 20);
    switch (format) {
        .zip => try archive.writeZip(arena, entries.items, &bytes.writer),
        .@"tar.gz" => try archive.writeTarGz(arena, entries.items, &bytes.writer),
    }
    if (std.fs.path.dirname(out_path)) |dir| try Io.Dir.cwd().createDirPath(io, dir);
    try Io.Dir.cwd().writeFile(io, .{ .sub_path = out_path, .data = bytes.written() });
    if (check_linux) |arch| {
        try printOut(io, "package: {s} ({s}, glibc {s} or later, {d} notices)\n", .{ out_path, arch, glibc, notices });
    } else {
        try printOut(io, "package: {s} ({d} notices)\n", .{ out_path, notices });
    }
}

/// A path in the archive: relative, with '/', and nothing empty, "." or ".." in it.
fn checkPath(path: []const u8) ![]const u8 {
    var it = std.mem.splitScalar(u8, path, '/');
    while (it.next()) |part| {
        if (part.len == 0 or std.mem.eql(u8, part, ".") or std.mem.eql(u8, part, "..") or
            std.mem.findScalar(u8, part, '\\') != null)
        {
            fail("{s} is not a path for an archive", .{path});
        }
    }
    return path;
}

/// The permissions of a file at `path` (under the top directory): 0755 for what runs (install,
/// bin/*, libexec/**, and lib/*.so*), else 0644.
fn mode(path: []const u8) u32 {
    if (std.mem.eql(u8, path, "install")) return 0o755;
    if (std.mem.cutPrefix(u8, path, "bin/")) |name| {
        if (std.mem.findScalar(u8, name, '/') == null) return 0o755;
    }
    if (std.mem.startsWith(u8, path, "libexec/")) return 0o755;
    if (std.mem.cutPrefix(u8, path, "lib/")) |name| {
        if (std.mem.findScalar(u8, name, '/') == null and std.mem.find(u8, name, ".so") != null) return 0o755;
    }
    return 0o644;
}

/// The notices the packs' manifests name (their "notice NAME" lines), sorted, each once.
fn neededNotices(arena: Allocator, io: Io, datac: []const u8, packs: []const []const u8) ![]const []const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    for (packs) |pack| {
        const r = std.process.run(arena, io, .{ .argv = &.{ datac, "--dump", pack } }) catch |err|
            fail("cannot run {s}: {t}", .{ datac, err });
        const ok = switch (r.term) {
            .exited => |status| status == 0,
            else => false,
        };
        if (!ok) fail("{s} --dump {s} failed: {s}", .{ datac, pack, firstLine(r.stderr) });
        var lines = std.mem.splitScalar(u8, r.stdout, '\n');
        while (lines.next()) |line| {
            const rest = std.mem.cutPrefix(u8, line, "notice ") orelse continue;
            var words = std.mem.tokenizeAny(u8, rest, " \t\r");
            while (words.next()) |word| try names.append(arena, word);
        }
    }
    std.mem.sort([]const u8, names.items, {}, stringLessThan);
    var n: usize = 0;
    for (names.items) |name| {
        if (n != 0 and std.mem.eql(u8, names.items[n - 1], name)) continue;
        names.items[n] = name;
        n += 1;
    }
    return names.items[0..n];
}

fn stringLessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn firstLine(text: []const u8) []const u8 {
    const end = std.mem.findScalar(u8, text, '\n') orelse text.len;
    return std.mem.trimEnd(u8, text[0..end], "\r");
}

/// The library's version, CLARUS_VERSION_MAJOR.MINOR.PATCH of include/clarus.h.
fn libraryVersion(arena: Allocator, io: Io) ![]const u8 {
    const header = try Io.Dir.cwd().readFileAlloc(io, "include/clarus.h", arena, .unlimited);
    var parts: [3]?[]const u8 = .{ null, null, null };
    var lines = std.mem.tokenizeAny(u8, header, "\r\n");
    while (lines.next()) |line| {
        inline for (.{ "MAJOR", "MINOR", "PATCH" }, 0..) |name, i| {
            if (std.mem.cutPrefix(u8, line, "#define CLARUS_VERSION_" ++ name ++ " ")) |rest| {
                var words = std.mem.tokenizeAny(u8, rest, " \t");
                parts[i] = words.next();
            }
        }
    }
    for (parts) |part| if (part == null) fail("include/clarus.h has no CLARUS_VERSION_*", .{});
    return std.fmt.allocPrint(arena, "{s}.{s}.{s}", .{ parts[0].?, parts[1].?, parts[2].? });
}

/// What git prints for `args` about HEAD, without its line end.
fn git(arena: Allocator, io: Io, args: []const []const u8) ![]const u8 {
    const argv = try std.mem.concat(arena, []const u8, &.{ &.{"git"}, args });
    const r = std.process.run(arena, io, .{ .argv = argv }) catch |err| fail("cannot run git: {t}", .{err});
    const ok = switch (r.term) {
        .exited => |status| status == 0,
        else => false,
    };
    if (!ok) fail("git {s} failed: {s}", .{ args[0], firstLine(r.stderr) });
    return std.mem.trimEnd(u8, r.stdout, "\r\n");
}

/// The time of HEAD's commit (its committer date), in UTC.
const CommitTime = struct {
    year: u16,
    month: u4,
    day: u5,
    hour: u5,
    minute: u6,

    fn ofHead(arena: Allocator, io: Io) !CommitTime {
        const text = try git(arena, io, &.{ "show", "-s", "--format=%ct", "HEAD" });
        const seconds = std.fmt.parseInt(u64, text, 10) catch fail("git gives the commit time {s}", .{text});
        const epoch: std.time.epoch.EpochSeconds = .{ .secs = seconds };
        const year_day = epoch.getEpochDay().calculateYearDay();
        const month_day = year_day.calculateMonthDay();
        const day_seconds = epoch.getDaySeconds();
        return .{
            .year = year_day.year,
            .month = month_day.month.numeric(),
            .day = month_day.day_index + 1,
            .hour = day_seconds.getHoursIntoDay(),
            .minute = day_seconds.getMinutesIntoHour(),
        };
    }
};

fn nightlyVersion(arena: Allocator, io: Io) ![]const u8 {
    const t: CommitTime = try .ofHead(arena, io);
    return std.fmt.allocPrint(arena, "{s}.{d:0>4}{d:0>2}{d:0>2}", .{ try libraryVersion(arena, io), t.year, t.month, t.day });
}

fn nightlyAssets(arena: Allocator, io: Io, environ: *const std.process.Environ.Map, out: []const u8, version: []const u8) !void {
    const cwd = Io.Dir.cwd();
    const assets = try std.fmt.allocPrint(arena, "{s}/assets", .{out});
    try cwd.deleteTree(io, out);
    try cwd.createDirPath(io, assets);

    const Asset = struct { from: []const u8, name: []const u8 };
    var list: std.ArrayList(Asset) = .empty;
    try list.append(arena, .{
        .from = try std.fmt.allocPrint(arena, "zig-out/nvda/clarus-{s}.nvda-addon", .{version}),
        .name = "clarus-nightly.nvda-addon",
    });
    for ([_][]const u8{ "x86", "x64", "arm64" }) |arch| try list.append(arena, .{
        .from = try std.fmt.allocPrint(arena, "zig-out/dist/clarus-{s}.zip", .{arch}),
        .name = try std.fmt.allocPrint(arena, "clarus-nightly-windows-{s}.zip", .{arch}),
    });
    for ([_][]const u8{ "x86_64", "aarch64" }) |arch| try list.append(arena, .{
        .from = try std.fmt.allocPrint(arena, "zig-out/dist/clarus-linux-{s}.tar.gz", .{arch}),
        .name = try std.fmt.allocPrint(arena, "clarus-nightly-linux-{s}.tar.gz", .{arch}),
    });
    try list.append(arena, .{ .from = "zig-out/dist/clarus-kernel-src.tar.gz", .name = "clarus-nightly-kernel-src.tar.gz" });

    // SHA256SUMS, as `sha256sum -- *` writes it in the directory: in name order.
    std.mem.sort(Asset, list.items, {}, struct {
        fn lessThan(_: void, a: Asset, b: Asset) bool {
            return std.mem.lessThan(u8, a.name, b.name);
        }
    }.lessThan);
    var sums: Io.Writer.Allocating = .init(arena);
    for (list.items) |asset| {
        const bytes = cwd.readFileAlloc(io, asset.from, arena, .unlimited) catch |err|
            fail("cannot read {s}: {t}", .{ asset.from, err });
        const to = try std.fmt.allocPrint(arena, "{s}/{s}", .{ assets, asset.name });
        try cwd.writeFile(io, .{ .sub_path = to, .data = bytes });
        var digest: [32]u8 = undefined;
        std.crypto.hash.sha2.Sha256.hash(bytes, &digest, .{});
        try sums.writer.print("{s}  {s}\n", .{ std.fmt.bytesToHex(digest, .lower), asset.name });
    }
    try cwd.writeFile(io, .{ .sub_path = try std.fmt.allocPrint(arena, "{s}/SHA256SUMS", .{assets}), .data = sums.written() });

    const commit = try git(arena, io, &.{ "rev-parse", "HEAD" });
    const t: CommitTime = try .ofHead(arena, io);
    const server = environ.get("GITHUB_SERVER_URL") orelse "https://github.com";
    const repo = environ.get("GITHUB_REPOSITORY") orelse "Mudb0y/clarus";
    var notes: Io.Writer.Allocating = .init(arena);
    const w = &notes.writer;
    try w.print("Clarus {s}, built from [`{s}`]({s}/{s}/commit/{s}) of {d:0>4}-{d:0>2}-{d:0>2} {d:0>2}:{d:0>2} UTC.\n\n", .{
        version, commit[0..@min(12, commit.len)], server, repo, commit, t.year, t.month, t.day, t.hour, t.minute,
    });
    try w.writeAll(
        \\A nightly is published only when all of these pass, each on its own system rather than under an emulator: `zig build test` on Linux, Windows and ARM64, every session of tests/corpus speaking as tests/selfhash records it; the NVDA add-on's driver; both Linux packages (program, Speech Dispatcher module and installer); and the kernel source export, built as a module against Debian's kernel with warnings as errors. Nobody has tried it by hand.
        \\
        \\| File | What it is |
        \\|---|---|
        \\| `clarus-nightly.nvda-addon` | The NVDA add-on, for NVDA 2024.1 and later on 32-bit, 64-bit and ARM64 Windows |
        \\| `clarus-nightly-windows-x64.zip`, `-x86.zip`, `-arm64.zip` | `clarus.dll` with its header and import library, and `clarus.exe` |
        \\| `clarus-nightly-linux-x86_64.tar.gz`, `-aarch64.tar.gz` | `libclarus.so.1` with its header and a pkg-config file, `clarus`, and the Speech Dispatcher module `sd_clarus`, for glibc 2.28 or later; `sudo clarus/install` installs them |
        \\| `clarus-nightly-kernel-src.tar.gz` | The engine's sources for the Linux kernel's build system, its generated sources included (`zig build kernel-src`): a module's Kbuild includes `Kbuild.clarus`, and `make` builds the self-test module `clarus_selftest.ko`; see `port/linux-kernel/README` |
        \\| `SHA256SUMS` | The files' SHA-256 sums |
        \\
    );
    if (environ.get("GITHUB_RUN_ID")) |run| {
        if (run.len != 0) try w.print("\nBuilt by [run {s}]({s}/{s}/actions/runs/{s}).\n", .{ run, server, repo, run });
    }
    const notes_path = try std.fmt.allocPrint(arena, "{s}/notes.md", .{out});
    try cwd.writeFile(io, .{ .sub_path = notes_path, .data = notes.written() });
    try printOut(io, "nightly: {d} files in {s}, notes in {s}\n", .{ list.items.len + 1, assets, notes_path });
}

test {
    _ = archive;
    _ = linux;
}

test mode {
    try std.testing.expectEqual(0o755, mode("install"));
    try std.testing.expectEqual(0o755, mode("bin/clarus"));
    try std.testing.expectEqual(0o755, mode("lib/libclarus.so.1"));
    try std.testing.expectEqual(0o755, mode("libexec/speech-dispatcher-modules/sd_clarus"));
    try std.testing.expectEqual(0o644, mode("lib/pkgconfig/clarus.pc"));
    try std.testing.expectEqual(0o644, mode("include/clarus.h"));
    try std.testing.expectEqual(0o644, mode("clarus.dll"));
}
