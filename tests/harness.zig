//! What the tests written in Zig share, in place of sh, cmp, od and sha256sum. A test is a program
//! run by tests/run.zig with the build directory as its one argument, from the top of the tree,
//! and it keeps tests/run.zig's rules: exit status 0 is a pass,
//! 77 a skip, whose last line of output says why ("... is not implemented yet" or "... is not
//! installed"), and anything else a failure.
//!
//!     pub fn main(init: std.process.Init) !void {
//!         var t = try harness.Test.init(init, "t_example");
//!         const r = try t.run(&.{ t.program("clarus"), "--help" }, .{});
//!         if (r.status != 0) t.fail("clarus --help exited {d}", .{r.status});
//!         t.finish("clarus answers --help", .{});
//!     }
//!
//! Every path a test is given or makes is under the top of the tree or the build directory and
//! is written with '/', which every system's programs take.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;

/// The little of sed the shell tests' edits use, for ports that keep their sed scripts.
pub const sed = @import("harness/sed.zig");

/// The status of a test that skipped itself.
pub const skip_status = 77;

/// The suffix of a program's file name on the system the tests run on.
pub const exe_suffix = builtin.target.exeFileExt();

pub const Test = struct {
    arena: std.mem.Allocator,
    io: Io,
    environ: *const std.process.Environ.Map,
    /// The test's name, which begins every line it prints about a failure.
    name: []const u8,
    /// The build directory: the programs at `program`'s paths, host/, tests/packs.
    build: []const u8,
    /// A directory of the test's own, empty at the start: BUILD_DIR/tests/tmp/NAME.
    tmp: []const u8,
    /// What the command line has after BUILD_DIR (t_selfhash's --record); run.zig gives none.
    args: []const []const u8,
    failures: usize = 0,

    /// Reads the build directory from the command line and makes the test's directory.
    pub fn init(process: std.process.Init, name: []const u8) !Test {
        const arena = process.arena.allocator();
        const io = process.io;
        const args = try process.minimal.args.toSlice(arena);
        if (args.len < 2) {
            std.log.err("usage: {s} BUILD_DIR", .{name});
            std.process.exit(2);
        }
        const build = try slashes(arena, args[1]);
        const tmp = try std.fmt.allocPrint(arena, "{s}/tests/tmp/{s}", .{ build, name });
        Io.Dir.cwd().deleteTree(io, tmp) catch {};
        try Io.Dir.cwd().createDirPath(io, tmp);
        return .{
            .arena = arena,
            .io = io,
            .environ = process.environ_map,
            .name = name,
            .build = build,
            .tmp = tmp,
            .args = args[2..],
        };
    }

    /// The path of the program `name` of the build, as tests/run.zig's build directory has it:
    /// "clarus", "tools/clarus-stage", "host/clarus-datac".
    pub fn program(t: *const Test, name: []const u8) []const u8 {
        return t.fmt("{s}/{s}{s}", .{ t.build, name, exe_suffix });
    }

    /// A path under the test's own directory.
    pub fn tmpPath(t: *const Test, name: []const u8) []const u8 {
        return t.fmt("{s}/{s}", .{ t.tmp, name });
    }

    /// Text made as `std.fmt` makes it, kept for the life of the test.
    pub fn fmt(t: *const Test, comptime format: []const u8, args: anytype) []const u8 {
        return std.fmt.allocPrint(t.arena, format, args) catch oom();
    }

    /// Ends the test as a skip: `reason` must end as tests/run.zig requires.
    pub fn skip(t: *const Test, comptime reason: []const u8, args: anytype) noreturn {
        t.say(reason, args);
        std.process.exit(skip_status);
    }

    /// Notes a failure, "NAME: what" on standard error, and goes on.
    pub fn fail(t: *Test, comptime what: []const u8, args: anytype) void {
        t.failures += 1;
        std.debug.print("{s}: " ++ what ++ "\n", .{t.name} ++ args);
    }

    /// Notes a failure when `ok` is false; returns `ok`.
    pub fn check(t: *Test, ok: bool, comptime what: []const u8, args: anytype) bool {
        if (!ok) t.fail(what, args);
        return ok;
    }

    /// Notes a failure and prints `line` on standard output as a script printed its own
    /// messages there ("FAIL what"), with no name before it.
    pub fn report(t: *Test, comptime line: []const u8, args: anytype) void {
        t.failures += 1;
        t.say(line, args);
    }

    /// Notes a failure and prints `line` on standard error, with no name before it.
    pub fn reportErr(t: *Test, comptime line: []const u8, args: anytype) void {
        t.failures += 1;
        std.debug.print(line ++ "\n", args);
    }

    /// Ends the test: a failure if any was noted, else a pass that says what held.
    pub fn finish(t: *const Test, comptime held: []const u8, args: anytype) noreturn {
        if (t.failures != 0) std.process.exit(1);
        t.say(held, args);
        std.process.exit(0);
    }

    /// Ends the test at once as a failure, for what leaves nothing else to check.
    pub fn fatal(t: *Test, comptime what: []const u8, args: anytype) noreturn {
        t.fail(what, args);
        std.process.exit(1);
    }

    /// Prints one line on standard output.
    pub fn say(t: *const Test, comptime format: []const u8, args: anytype) void {
        var buffer: [1024]u8 = undefined;
        var w = Io.File.stdout().writerStreaming(t.io, &buffer);
        w.interface.print(format ++ "\n", args) catch {};
        w.interface.flush() catch {};
    }

    /// Prints what a program printed, a line at a time and without its CRs, as a script let it
    /// through.
    pub fn echo(t: *const Test, text: []const u8) void {
        var it = allLines(text);
        while (it.next()) |line| t.say("{s}", .{line});
    }

    /// Prints a program's output with each line indented by four spaces, as a script's
    /// `echo "$out" | sed 's/^/    /'` did: its line ends at the end are dropped, as `$(...)`
    /// drops them, and so are its CRs.
    pub fn indent(t: *const Test, text: []const u8) void {
        var it = lines(text);
        while (it.next()) |line| t.say("    {s}", .{std.mem.trimEnd(u8, line, "\r")});
    }

    /// An exit status as a message prints it, or `none` for a program that did not exit.
    pub fn statusText(t: *const Test, status: ?u8, comptime none: []const u8) []const u8 {
        return if (status) |s| t.fmt("{d}", .{s}) else none;
    }

    pub const RunOptions = struct {
        /// What the program reads on its standard input; it reads nothing when null.
        stdin: ?[]const u8 = null,
        /// The directory it runs in: the top of the tree when null.
        cwd: ?[]const u8 = null,
        /// Variables to set (or, with a null value, to remove) in the environment it is given.
        env: []const Env = &.{},
    };

    pub const Env = struct { name: []const u8, value: ?[]const u8 };

    pub const Result = struct {
        /// The exit status; null when the program did not exit (a signal, a crash).
        status: ?u8,
        stdout: []const u8,
        stderr: []const u8,
        /// Standard output, then standard error: what a script's `$(... 2>&1)` searched (the
        /// order of lines between the two streams is not kept).
        combined: []const u8,

        /// Whether it exited with status 0.
        pub fn ok(r: Result) bool {
            return r.status == 0;
        }

        /// The first line of standard error, for a message about the run.
        pub fn firstErr(r: Result) []const u8 {
            return firstLine(r.stderr);
        }
    };

    /// Runs a program to its end and returns what it printed. A program that cannot be started
    /// is an error.
    pub fn run(t: *Test, argv: []const []const u8, options: RunOptions) !Result {
        var env: ?std.process.Environ.Map = null;
        if (options.env.len != 0) {
            env = try t.environ.clone(t.arena);
            for (options.env) |e| {
                if (e.value) |v| try env.?.put(e.name, v) else _ = env.?.swapRemove(e.name);
            }
        }
        var input: ?Io.File = null;
        defer if (input) |f| f.close(t.io);
        if (options.stdin) |bytes| {
            // The input is a file the child reads, so that no pipe can fill while it writes.
            const path = t.fmt("{s}/.stdin-{d}", .{ t.tmp, stdin_count });
            stdin_count += 1;
            try t.write(path, bytes);
            input = try Io.Dir.cwd().openFile(t.io, path, .{});
        }
        var child = try std.process.spawn(t.io, .{
            .argv = argv,
            .cwd = if (options.cwd) |dir| .{ .path = dir } else .inherit,
            .environ_map = if (env) |*e| e else null,
            .stdin = if (input) |f| .{ .file = f } else .ignore,
            .stdout = .pipe,
            .stderr = .pipe,
        });
        defer child.kill(t.io);

        var buffer: Io.File.MultiReader.Buffer(2) = undefined;
        var reader: Io.File.MultiReader = undefined;
        reader.init(t.arena, t.io, buffer.toStreams(), &.{ child.stdout.?, child.stderr.? });
        defer reader.deinit();
        while (reader.fill(64, .none)) |_| {} else |err| switch (err) {
            error.EndOfStream => {},
            else => |e| return e,
        }
        try reader.checkAnyError();
        const term = try child.wait(t.io);
        const stdout = try reader.toOwnedSlice(0);
        const stderr = try reader.toOwnedSlice(1);
        return .{
            .status = switch (term) {
                .exited => |code| code,
                else => null,
            },
            .stdout = stdout,
            .stderr = stderr,
            .combined = try std.mem.concat(t.arena, u8, &.{ stdout, stderr }),
        };
    }

    var stdin_count: usize = 0;

    /// Whether a file or directory is there.
    pub fn exists(t: *const Test, path: []const u8) bool {
        Io.Dir.cwd().access(t.io, path, .{}) catch return false;
        return true;
    }

    /// A whole file's bytes.
    pub fn read(t: *const Test, path: []const u8) ![]u8 {
        return Io.Dir.cwd().readFileAlloc(t.io, path, t.arena, .unlimited);
    }

    /// Writes a whole file, making its directory if needed.
    pub fn write(t: *const Test, path: []const u8, bytes: []const u8) !void {
        if (std.fs.path.dirname(path)) |dir| try Io.Dir.cwd().createDirPath(t.io, dir);
        try Io.Dir.cwd().writeFile(t.io, .{ .sub_path = path, .data = bytes });
    }

    /// Makes a directory and those above it.
    pub fn makeDir(t: *const Test, path: []const u8) !void {
        try Io.Dir.cwd().createDirPath(t.io, path);
    }

    /// The length of a file; 0 when it cannot be read, as `[ -s FILE ]` sees it.
    pub fn size(t: *const Test, path: []const u8) usize {
        const bytes = t.read(path) catch return 0;
        return bytes.len;
    }

    /// The C compiler of the tests that build C: the words of CC, else `zig cc` with the zig
    /// that ZIG names (run.zig gives it), or the zig of the path.
    pub fn cCompiler(t: *const Test) ![]const []const u8 {
        var words: std.ArrayList([]const u8) = .empty;
        if (t.environ.get("CC")) |cc| {
            var it = std.mem.tokenizeAny(u8, cc, " \t");
            while (it.next()) |word| try words.append(t.arena, word);
            if (words.items.len != 0) return words.items;
        }
        try words.appendSlice(t.arena, &.{ t.environ.get("ZIG") orelse "zig", "cc" });
        return words.items;
    }

    /// Whether two files hold the same bytes; false if either cannot be read.
    pub fn same(t: *const Test, a: []const u8, b: []const u8) bool {
        const x = t.read(a) catch return false;
        const y = t.read(b) catch return false;
        return std.mem.eql(u8, x, y);
    }

    /// The files of a directory whose names end in `suffix`, as paths, in name order.
    pub fn filesIn(t: *const Test, dir: []const u8, suffix: []const u8) ![]const []const u8 {
        var handle = try Io.Dir.cwd().openDir(t.io, dir, .{ .iterate = true });
        defer handle.close(t.io);
        var files: std.ArrayList([]const u8) = .empty;
        var it = handle.iterate();
        while (try it.next(t.io)) |entry| {
            if (entry.kind != .file or !std.mem.endsWith(u8, entry.name, suffix)) continue;
            try files.append(t.arena, t.fmt("{s}/{s}", .{ dir, entry.name }));
        }
        std.mem.sort([]const u8, files.items, {}, lessThan);
        return files.items;
    }
};

/// The lowercase hexadecimal SHA-256 of `bytes`, as sha256sum prints it.
pub fn sha256Hex(bytes: []const u8) [64]u8 {
    var digest: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(bytes, &digest, .{});
    return std.fmt.bytesToHex(digest, .lower);
}

/// The POSIX checksum of `bytes`, the first number cksum prints: CRC-32/CKSUM over the bytes
/// and then their length, least significant byte first, in as few bytes as it takes.
pub fn cksum(bytes: []const u8) u32 {
    var crc: std.hash.crc.@"CRC-32/CKSUM" = .init();
    crc.update(bytes);
    var len = bytes.len;
    while (len != 0) : (len >>= 8) crc.update(&.{@truncate(len)});
    return crc.final();
}

/// Every line of a text, blank ones too, without its line end ("\n" or "\r\n"), as grep and
/// sed see them: a text that ends in a line end has no empty line after it.
pub fn allLines(text: []const u8) AllLines {
    return .{ .rest = text };
}

/// As `allLines`, but keeping a CR before a line feed as part of the line, as grep and sed on
/// POSIX keep it: for text written in binary, where a CR is something to check.
pub fn rawLines(text: []const u8) AllLines {
    return .{ .rest = text, .keep_cr = true };
}

pub const AllLines = struct {
    rest: []const u8,
    keep_cr: bool = false,

    pub fn next(it: *AllLines) ?[]const u8 {
        if (it.rest.len == 0) return null;
        const end = std.mem.findScalar(u8, it.rest, '\n') orelse it.rest.len;
        const line = it.rest[0..end];
        it.rest = if (end == it.rest.len) "" else it.rest[end + 1 ..];
        return if (it.keep_cr) line else std.mem.trimEnd(u8, line, "\r");
    }
};

/// Whether a line of `text` is `want`, as `grep -qx` finds it; a CR at a line's end is no part
/// of it.
pub fn hasLine(text: []const u8, want: []const u8) bool {
    var it = allLines(text);
    while (it.next()) |line| {
        if (std.mem.eql(u8, line, want)) return true;
    }
    return false;
}

/// Whether a line of `text` begins with `prefix`, as `grep -q '^PREFIX'` finds it.
pub fn hasLineStarting(text: []const u8, prefix: []const u8) bool {
    var it = allLines(text);
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, prefix)) return true;
    }
    return false;
}

/// The second field of the line of a tab-separated text whose first field is `key`, without a
/// CR that ends the line; null when no line has that key.
pub fn tsvField(tsv: []const u8, key: []const u8) ?[]const u8 {
    var it = lines(tsv);
    while (it.next()) |line| {
        var fields = std.mem.splitScalar(u8, std.mem.trimEnd(u8, line, "\r"), '\t');
        if (!std.mem.eql(u8, fields.first(), key)) continue;
        return fields.next();
    }
    return null;
}

/// The lines of a text, without their line ends; a last line with no end counts.
pub fn lines(text: []const u8) std.mem.SplitIterator(u8, .scalar) {
    return std.mem.splitScalar(u8, std.mem.trimEnd(u8, text, "\n"), '\n');
}

pub fn firstLine(text: []const u8) []const u8 {
    const end = std.mem.findScalar(u8, text, '\n') orelse text.len;
    return std.mem.trimEnd(u8, text[0..end], "\r");
}

pub fn lastLine(text: []const u8) []const u8 {
    const trimmed = std.mem.trimEnd(u8, text, "\r\n");
    const start = if (std.mem.findScalarLast(u8, trimmed, '\n')) |n| n + 1 else 0;
    return std.mem.trimEnd(u8, trimmed[start..], "\r");
}

/// A canonical 44-byte WAV header and what follows it: 16-bit samples, one channel.
pub const Wav = struct {
    rate: u32,
    /// The samples' bytes, little-endian.
    data: []const u8,

    pub const Error = error{NotCanonical};

    /// Reads a file as the CLI writes it, refusing any other header or a length that does not
    /// match the header's.
    pub fn parse(bytes: []const u8) Error!Wav {
        if (bytes.len < 44) return error.NotCanonical;
        if (!std.mem.eql(u8, bytes[0..4], "RIFF") or !std.mem.eql(u8, bytes[8..12], "WAVE"))
            return error.NotCanonical;
        const riff = std.mem.readInt(u32, bytes[4..8], .little);
        const data = std.mem.readInt(u32, bytes[40..44], .little);
        const format = std.mem.readInt(u16, bytes[20..22], .little);
        const channels = std.mem.readInt(u16, bytes[22..24], .little);
        const bits = std.mem.readInt(u16, bytes[34..36], .little);
        if (riff != bytes.len - 8 or data != bytes.len - 44) return error.NotCanonical;
        if (format != 1 or channels != 1 or bits != 16) return error.NotCanonical;
        return .{ .rate = std.mem.readInt(u32, bytes[24..28], .little), .data = bytes[44..] };
    }

    pub fn samples(w: Wav) usize {
        return w.data.len / 2;
    }
};

fn slashes(arena: std.mem.Allocator, path: []const u8) ![]u8 {
    const copy = try arena.dupe(u8, path);
    if (builtin.os.tag == .windows) std.mem.replaceScalar(u8, copy, '\\', '/');
    return copy;
}

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn oom() noreturn {
    @panic("out of memory");
}
