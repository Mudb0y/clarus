//! Runs the tests and prints one line for each. `zig build test` runs it.
//!
//!     run TOP_OF_TREE BUILD_DIR [--put PATH=FILE]... -- TEST...
//!
//! --put and --time may also come after the "--".
//!
//! `--time NAME=SECONDS` among the tests gives the test NAME a limit of its own (a test that builds
//! a tree with zig takes minutes). A TEST is the path of a program, or NAME=PATH: the build names each test by its source
//! (tests/unit/t_dict_set.c, tests/vectors/pack/t_model.zig), which is what the lines below print
//! and what CLARUS_NO_SKIP's fragments are matched against.
//!
//! BUILD_DIR, an empty directory, is laid out where the tests look: each --put copies FILE to PATH
//! under it (the libraries and programs, host/clarus-datac, the fixture packs under tests/packs),
//! and tests/tmp and tests/api are made for what the tests write. Each test, a program, is then
//! run with BUILD_DIR as its one argument, from TOP_OF_TREE, with BUILD_DIR first on the paths the
//! system looks for shared libraries on (PATH on Windows, LD_LIBRARY_PATH and DYLD_LIBRARY_PATH
//! elsewhere), so that a test finds the build's libraries wherever it was linked.
//!
//! Exit status 0 is a pass, 77 a skip, anything else a failure. A skip has to say why, and only two
//! reasons exist. The last line a skipping test prints (on either stream) must end in one of
//!
//!     ... is not implemented yet        the module under test, or one beneath it, is still a stub
//!     ... is not installed              the test needs something of the system that is not there
//!                                       (Speech Dispatcher's module library, Python)
//!
//! (tests/unit/test.h prints the first). A status of 77 with any other last line is a failure.
//!
//! CLARUS_NO_SKIP names the tests that may not skip at all: 1 for every test, which is how a
//! release is checked, or a list of path fragments, a test whose path holds one of them being held
//! to it. For such a test a skip, whatever its reason, is a failure.
//!
//! Every test has a time limit, CLARUS_TEST_TIMEOUT seconds (120 unless set): a test that hangs is
//! killed and is a failure, not a hung build. Killed with everything it started: each test runs
//! in a job object of its own on Windows, and leads a process group of its own elsewhere, and
//! whatever it leaves running when it ends is ended too, so that no program of one test lives
//! on to hold the files the next one builds.
//!
//! The run ends with a count of each outcome, and fails if any test failed, naming them.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;
const fatal = std.process.fatal;

const usage = "usage: run TOP_OF_TREE BUILD_DIR [--put PATH=FILE]... -- TEST...";

/// The status of a test that skipped itself.
const skip_status = 77;

/// The reasons a skip may give.
const skip_reasons: []const []const u8 = &.{ "is not implemented yet", "is not installed" };

/// Seconds a test may run unless CLARUS_TEST_TIMEOUT says otherwise.
const default_timeout_s = 120;

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const io = init.io;
    const args = try init.minimal.args.toSlice(arena);
    if (args.len < 3) fatal("{s}", .{usage});
    const top = args[1];
    const build_dir = args[2];

    // The options may come anywhere, before or after the "--" that begins the tests.
    var puts: std.ArrayList([]const u8) = .empty;
    var tests: std.ArrayList([]const u8) = .empty;
    var times: std.StringHashMapUnmanaged(i64) = .empty;
    var in_tests = false;
    var i: usize = 3;
    while (i < args.len) : (i += 1) {
        const arg = args[i];
        if (std.mem.eql(u8, arg, "--")) {
            in_tests = true;
        } else if (std.mem.eql(u8, arg, "--put") or std.mem.eql(u8, arg, "--time")) {
            i += 1;
            if (i == args.len) fatal("{s}", .{usage});
            if (arg[2] == 'p') {
                try puts.append(arena, args[i]);
                continue;
            }
            const eq = std.mem.findScalar(u8, args[i], '=') orelse fatal("--time {s}: not NAME=SECONDS", .{args[i]});
            const seconds = std.fmt.parseInt(i64, args[i][eq + 1 ..], 10) catch
                fatal("--time {s}: not a number of seconds", .{args[i]});
            try times.put(arena, args[i][0..eq], seconds);
        } else if (in_tests) {
            try tests.append(arena, arg);
        } else {
            fatal("{s}", .{usage});
        }
    }
    if (!in_tests) fatal("{s}", .{usage});

    try layOut(io, build_dir, puts.items);
    // The tests take the directory with '/', as they write their paths; Windows' programs take it.
    const build_arg = try arena.dupe(u8, build_dir);
    if (builtin.os.tag == .windows) std.mem.replaceScalar(u8, build_arg, '\\', '/');
    const environ = try testEnviron(arena, io, init.environ_map, build_dir);

    const no_skip = init.environ_map.get("CLARUS_NO_SKIP") orelse "";
    const timeout_s = if (init.environ_map.get("CLARUS_TEST_TIMEOUT")) |text|
        std.fmt.parseInt(i64, text, 10) catch fatal("CLARUS_TEST_TIMEOUT={s}: not a number of seconds", .{text})
    else
        default_timeout_s;

    var buffer: [4096]u8 = undefined;
    var stdout = Io.File.stdout().writerStreaming(io, &buffer);
    const out = &stdout.interface;
    var passed: usize = 0;
    var skipped: usize = 0;
    var failed: std.ArrayList([]const u8) = .empty;
    for (tests.items) |spec| {
        const eq = std.mem.findScalar(u8, spec, '=');
        const path = if (eq) |n| spec[0..n] else spec;
        const program = if (eq) |n| spec[n + 1 ..] else spec;
        // A test's own limit, unless the run's is longer.
        const limit = @max(timeout_s, times.get(path) orelse 0);
        const result = try runTest(arena, io, &.{ program, build_arg }, top, &environ, limit);
        const last = lastLine(result.output);
        switch (outcome(result, last, mayNotSkip(path, no_skip))) {
            .pass => {
                passed += 1;
                try out.print("PASS  {s}\n", .{path});
            },
            .skip => {
                skipped += 1;
                try out.print("SKIP  {s}  {s}\n", .{ path, last });
            },
            .fail => |why| {
                try failed.append(arena, path);
                switch (why) {
                    .status => |status| try out.print("FAIL  {s}  (status {d})\n", .{ path, status }),
                    .no_exit => try out.print("FAIL  {s}  (did not exit)\n", .{path}),
                    .timeout => try out.print("FAIL  {s}  (no result after {d} seconds)\n", .{ path, limit }),
                    .skip_forbidden => {
                        try out.print("FAIL  {s}  (skipped, and this run allows it no skip: {s})\n", .{ path, last });
                        continue;
                    },
                    .skip_unexplained => try out.print("FAIL  {s}  (skipped without a reason run.sh accepts)\n", .{path}),
                }
                try printIndented(out, result.output);
            },
        }
    }
    try out.print("\n{d} passed, {d} skipped, {d} failed\n", .{ passed, skipped, failed.items.len });
    if (failed.items.len != 0) {
        try out.writeAll("failed:");
        for (failed.items) |path| try out.print(" {s}", .{path});
        try out.writeAll("\n");
        try out.flush();
        std.process.exit(1);
    }
    try out.flush();
}

/// Copies each FILE to its PATH (PATH=FILE each) under the build directory, and makes the
/// directories the tests write in.
fn layOut(io: Io, build_dir: []const u8, puts: []const []const u8) !void {
    var dir = try Io.Dir.cwd().createDirPathOpen(io, build_dir, .{});
    defer dir.close(io);
    try dir.createDirPath(io, "tests/tmp");
    try dir.createDirPath(io, "tests/api");
    for (puts) |spec| {
        const eq = std.mem.findScalar(u8, spec, '=') orelse fatal("--put {s}: not PATH=FILE", .{spec});
        const dest = spec[0..eq];
        if (std.fs.path.dirname(dest)) |parent| try dir.createDirPath(io, parent);
        try Io.Dir.copyFile(Io.Dir.cwd(), spec[eq + 1 ..], dir, dest, io, .{});
    }
}

/// The environment of every test: this one, with the build directory first on the system's paths
/// for shared libraries.
fn testEnviron(
    arena: std.mem.Allocator,
    io: Io,
    parent: *const std.process.Environ.Map,
    build_dir: []const u8,
) !std.process.Environ.Map {
    var environ = try parent.clone(arena);
    const absolute = try Io.Dir.cwd().realPathFileAlloc(io, build_dir, arena);
    const names: []const []const u8 = switch (builtin.os.tag) {
        .windows => &.{"PATH"},
        .macos => &.{"DYLD_LIBRARY_PATH"},
        else => &.{"LD_LIBRARY_PATH"},
    };
    for (names) |name| {
        const value = if (environ.get(name)) |old|
            try std.fmt.allocPrint(arena, "{s}{c}{s}", .{ absolute, std.fs.path.delimiter, old })
        else
            absolute;
        try environ.put(name, value);
    }
    return environ;
}

const Result = struct {
    term: union(enum) {
        exited: u32,
        no_exit,
        timeout,
    },
    /// Standard output and standard error together, in the order they arrived.
    output: []const u8,
};

/// Runs a test to its end, or until its time is up, when it is killed; collects what it printed.
fn runTest(
    arena: std.mem.Allocator,
    io: Io,
    argv: []const []const u8,
    cwd: []const u8,
    environ: *const std.process.Environ.Map,
    timeout_s: i64,
) !Result {
    var tree: Tree = .{};
    var child = try std.process.spawn(io, .{
        .argv = argv,
        .cwd = .{ .path = cwd },
        .environ_map = environ,
        .stdin = .ignore,
        .stdout = .pipe,
        .stderr = .pipe,
        // Started stopped on Windows, to be put in its job before it can start anything.
        .start_suspended = builtin.os.tag == .windows,
        .pgid = if (builtin.os.tag == .windows) null else 0,
    });
    tree.adopt(&child);
    defer tree.end();
    const deadline: Io.Clock.Timestamp = .fromNow(io, .{
        .raw = .fromSeconds(timeout_s),
        .clock = .awake,
    });

    var buffer: Io.File.MultiReader.Buffer(2) = undefined;
    var reader: Io.File.MultiReader = undefined;
    reader.init(arena, io, buffer.toStreams(), &.{ child.stdout.?, child.stderr.? });
    // What each stream has given so far, taken into `output` as it arrives.
    var taken: [2]usize = .{ 0, 0 };
    var output: std.ArrayList(u8) = .empty;
    // The test is over when it exits, not when its pipes close: on Windows whatever it started
    // holds them open (a child inherits every inheritable handle, the test's output among them),
    // so once it has exited the rest of its tree is ended, and the pipes close with it. Read in
    // slices, to look in between.
    var ended = false;
    const timed_out = while (true) {
        const left = deadline.durationFromNow(io).raw;
        if (left.nanoseconds <= 0) break true;
        const slice: Io.Duration = if (ended) left else .fromNanoseconds(@min(left.nanoseconds, poll_ns));
        reader.fill(64, .{ .duration = .{ .raw = slice, .clock = .awake } }) catch |err| switch (err) {
            error.EndOfStream => break false,
            error.Timeout => {
                if (!ended and tree.exited(&child)) {
                    tree.kill();
                    ended = true;
                }
                continue;
            },
            else => |e| return e,
        };
        for (&taken, 0..) |*n, stream| {
            const got = reader.reader(stream).buffered();
            try output.appendSlice(arena, got[n.*..]);
            n.* = got.len;
        }
    };
    for (&taken, 0..) |*n, stream| {
        const got = reader.reader(stream).buffered();
        try output.appendSlice(arena, got[n.*..]);
    }
    if (timed_out) {
        // Killed before its pipes are let go of, so that nothing waits on a read it holds open.
        tree.kill();
        child.kill(io);
        reader.deinit();
        return .{ .term = .timeout, .output = output.items };
    }
    reader.deinit();
    const term = try child.wait(io);
    return .{
        .term = switch (term) {
            .exited => |code| .{ .exited = code },
            else => .no_exit,
        },
        .output = output.items,
    };
}

/// How often a test that has stopped writing is looked at to see whether it has exited.
const poll_ns = 100 * std.time.ns_per_ms;

/// A test and every process it starts: on Windows a job object that the test is put in before
/// it runs and that its children join as they are made, elsewhere the process group it leads.
const Tree = struct {
    job: if (builtin.os.tag == .windows) ?windows.HANDLE else void = if (builtin.os.tag == .windows) null else {},
    group: if (builtin.os.tag == .windows) void else std.posix.pid_t = if (builtin.os.tag == .windows) {} else 0,

    /// Takes in a test just started (stopped, on Windows) and lets it run.
    fn adopt(tree: *Tree, child: *std.process.Child) void {
        if (builtin.os.tag == .windows) {
            defer _ = kernel32.ResumeThread(child.thread_handle);
            const job = kernel32.CreateJobObjectW(null, null) orelse return;
            // Closing the job's last handle ends whatever is still in it, the runner's own
            // handle included, should the runner itself be stopped.
            var limits = std.mem.zeroes(kernel32.ExtendedLimits);
            limits.basic.limit_flags = kernel32.limit_kill_on_job_close;
            const set = kernel32.SetInformationJobObject(job, kernel32.extended_limit_information, &limits, @sizeOf(kernel32.ExtendedLimits));
            if (set.toBool() and kernel32.AssignProcessToJobObject(job, child.id.?).toBool()) {
                tree.job = job;
            } else {
                windows.CloseHandle(job);
            }
        } else {
            tree.group = child.id.?;
        }
    }

    /// Whether the test itself has exited, its exit left to be collected. Where that cannot be
    /// asked (POSIX systems but Linux), never: there what a test starts does not inherit its
    /// pipes unless it is given them.
    fn exited(tree: *const Tree, child: *const std.process.Child) bool {
        _ = tree;
        switch (builtin.os.tag) {
            .windows => return kernel32.WaitForSingleObject(child.id.?, 0) == 0,
            .linux => {
                const linux = std.os.linux;
                // Zeroed: WNOHANG with nothing to report leaves it as it was.
                var info = std.mem.zeroes(linux.siginfo_t);
                const rc = linux.waitid(.PID, child.id.?, &info, linux.W.EXITED | linux.W.NOHANG | linux.W.NOWAIT, null);
                return linux.errno(rc) == .SUCCESS and @backingInt(info.signo) != 0;
            },
            else => return false,
        }
    }

    /// Ends every process of the tree now.
    fn kill(tree: *Tree) void {
        if (builtin.os.tag == .windows) {
            if (tree.job) |job| _ = kernel32.TerminateJobObject(job, 1);
        } else if (tree.group != 0) {
            std.posix.kill(-tree.group, .KILL) catch {};
        }
    }

    /// Ends what the test left running, once it is over.
    fn end(tree: *Tree) void {
        tree.kill();
        if (builtin.os.tag == .windows) {
            if (tree.job) |job| windows.CloseHandle(job);
            tree.job = null;
        }
    }
};

const windows = std.os.windows;

/// The job object calls, which std does not declare.
const kernel32 = struct {
    extern "kernel32" fn CreateJobObjectW(attributes: ?*anyopaque, name: ?[*:0]const u16) callconv(.winapi) ?windows.HANDLE;
    extern "kernel32" fn SetInformationJobObject(job: windows.HANDLE, class: c_int, info: *const anyopaque, size: windows.DWORD) callconv(.winapi) windows.BOOL;
    extern "kernel32" fn AssignProcessToJobObject(job: windows.HANDLE, process: windows.HANDLE) callconv(.winapi) windows.BOOL;
    extern "kernel32" fn TerminateJobObject(job: windows.HANDLE, exit_code: c_uint) callconv(.winapi) windows.BOOL;
    extern "kernel32" fn ResumeThread(thread: windows.HANDLE) callconv(.winapi) windows.DWORD;
    extern "kernel32" fn WaitForSingleObject(handle: windows.HANDLE, milliseconds: windows.DWORD) callconv(.winapi) windows.DWORD;

    /// JobObjectExtendedLimitInformation, and JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE.
    const extended_limit_information = 9;
    const limit_kill_on_job_close: windows.DWORD = 0x2000;

    /// JOBOBJECT_EXTENDED_LIMIT_INFORMATION.
    const ExtendedLimits = extern struct {
        basic: extern struct {
            per_process_user_time_limit: i64,
            per_job_user_time_limit: i64,
            limit_flags: windows.DWORD,
            minimum_working_set_size: usize,
            maximum_working_set_size: usize,
            active_process_limit: windows.DWORD,
            affinity: usize,
            priority_class: windows.DWORD,
            scheduling_class: windows.DWORD,
        },
        io_info: [6]u64,
        process_memory_limit: usize,
        job_memory_limit: usize,
        peak_process_memory_used: usize,
        peak_job_memory_used: usize,
    };
};

const Outcome = union(enum) {
    pass,
    skip,
    fail: union(enum) {
        status: u32,
        no_exit,
        timeout,
        skip_forbidden,
        skip_unexplained,
    },
};

fn outcome(result: Result, last: []const u8, no_skip: bool) Outcome {
    const status = switch (result.term) {
        .exited => |status| status,
        .no_exit => return .{ .fail = .no_exit },
        .timeout => return .{ .fail = .timeout },
    };
    if (status == 0) return .pass;
    if (status != skip_status) return .{ .fail = .{ .status = status } };
    for (skip_reasons) |reason| {
        if (std.mem.endsWith(u8, last, reason)) return if (no_skip) .{ .fail = .skip_forbidden } else .skip;
    }
    return .{ .fail = .skip_unexplained };
}

/// Whether CLARUS_NO_SKIP holds the test at `path` to passing: "1" holds every test, and a list of
/// path fragments holds those whose path has one of them.
fn mayNotSkip(path: []const u8, no_skip: []const u8) bool {
    if (std.mem.eql(u8, no_skip, "1")) return true;
    var fragments = std.mem.tokenizeAny(u8, no_skip, " \t\n");
    while (fragments.next()) |fragment| {
        if (std.mem.find(u8, path, fragment) != null) return true;
    }
    return false;
}

/// A failed test's output, each line indented by six spaces.
fn printIndented(out: *Io.Writer, text: []const u8) !void {
    var lines = std.mem.splitScalar(u8, std.mem.trimEnd(u8, text, "\r\n"), '\n');
    while (lines.next()) |line| try out.print("      {s}\n", .{std.mem.trimEnd(u8, line, "\r")});
}

fn lastLine(text: []const u8) []const u8 {
    const trimmed = std.mem.trimEnd(u8, text, "\r\n");
    const start = if (std.mem.findScalarLast(u8, trimmed, '\n')) |n| n + 1 else 0;
    return std.mem.trimEnd(u8, trimmed[start..], "\r");
}
