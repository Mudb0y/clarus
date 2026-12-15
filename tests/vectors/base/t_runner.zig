//! t_runner BUILD_DIR -- tests/run (tests/run.zig, BUILD_DIR/tests/run) reports test outcomes:
//! 0 is pass, 77 is skip, anything else (including timeouts) is failure, and CLARUS_NO_SKIP
//! rejects skipped tests. What a test starts ends with it, whether it is killed or exits.
//!
//! The tests the runner is given here are copies of this program made in a temporary directory,
//! each named for one thing a test can do, which it does when started under that name. They are
//! made at run time: a test that must fail could not be a file of this tree, where every test
//! must pass.

const builtin = @import("builtin");
const std = @import("std");
const Io = std.Io;
const harness = @import("harness");

/// The crash fixture must die of its fault, not of the panic the segfault handler makes of it.
pub const std_options: std.Options = .{ .enable_segfault_handler = false };

/// What the fixture named `sees` is told to expect: the top of the tree and the build directory.
const top_variable = "T_RUNNER_TOP";
const build_variable = "T_RUNNER_BUILD";

/// The fixtures: each is this program under the name, and does what its name says.
const Fixture = enum {
    pass,
    fail,
    crash,
    @"skip-stub",
    @"skip-installed",
    @"skip-own-reason",
    @"skip-reason-not-last",
    @"skip-silent",
    hang,
    /// Exits 0 at once, leaving an `orphan` running.
    leave,
    /// Started by `hang` and `leave`: in three seconds writes the file it is given, which is
    /// there only if the runner did not end it with the test that started it.
    orphan,
    slow,
    sees,
    /// api/t_skips and unit/t_skips.
    t_skips,

    fn act(f: Fixture, init: std.process.Init) !noreturn {
        const io = init.io;
        var buffer: [256]u8 = undefined;
        var stdout = Io.File.stdout().writerStreaming(io, &buffer);
        const out = &stdout.interface;
        const status: u8 = switch (f) {
            .pass => status: {
                try out.writeAll("all is well\n");
                break :status 0;
            },
            .fail => status: {
                try out.writeAll("something is wrong, and this line says what\n");
                break :status 3;
            },
            .crash => dieOfFault(),
            .@"skip-stub" => status: {
                try out.writeAll("seam/track.c is not implemented yet\n");
                break :status harness.skip_status;
            },
            .@"skip-installed" => status: {
                try out.writeAll("speech-dispatcher is not installed\n");
                break :status harness.skip_status;
            },
            .@"skip-own-reason" => status: {
                try out.writeAll("an optional feature is missing here\n");
                break :status harness.skip_status;
            },
            .@"skip-reason-not-last" => status: {
                try out.writeAll("seam/track.c is not implemented yet\nso there\n");
                break :status harness.skip_status;
            },
            .@"skip-silent" => harness.skip_status,
            .t_skips => status: {
                try out.writeAll("engine/engine.c is not implemented yet\n");
                break :status harness.skip_status;
            },
            .hang => status: {
                try startOrphan(init, "hang");
                try out.writeAll("started\n");
                try out.flush();
                try io.sleep(.fromSeconds(300), .awake);
                break :status 0;
            },
            .leave => status: {
                try startOrphan(init, "leave");
                break :status 0;
            },
            .orphan => status: {
                const args = try init.minimal.args.toSlice(init.arena.allocator());
                try io.sleep(.fromSeconds(3), .awake);
                try Io.Dir.cwd().writeFile(io, .{ .sub_path = args[1], .data = "the runner left me running\n" });
                break :status 0;
            },
            .slow => status: {
                try io.sleep(.fromMilliseconds(2300), .awake);
                break :status 0;
            },
            .sees => status: {
                const arena = init.arena.allocator();
                const args = try init.minimal.args.toSlice(arena);
                const build = init.environ_map.get(build_variable) orelse "";
                if (args.len != 2 or !std.mem.eql(u8, args[1], build)) {
                    const words = try std.mem.join(arena, " ", args[1..]);
                    try out.print("arguments: {s}\n", .{words});
                    break :status 1;
                }
                const cwd = try std.process.currentPathAlloc(io, arena);
                if (!std.mem.eql(u8, cwd, init.environ_map.get(top_variable) orelse "")) {
                    try out.print("run in {s}\n", .{cwd});
                    break :status 1;
                }
                break :status 0;
            },
        };
        try out.flush();
        std.process.exit(status);
    }

    /// Starts the `orphan` next to this fixture, to write orphan-of-`parent`.txt beside it, and
    /// waits until it is running. Its output goes nowhere: it is the process it is, not a pipe it
    /// holds open, that the runner is to end.
    fn startOrphan(init: std.process.Init, parent: []const u8) !void {
        const io = init.io;
        const arena = init.arena.allocator();
        var self_buffer: [std.fs.max_path_bytes]u8 = undefined;
        const self = self_buffer[0..try std.process.executablePath(io, &self_buffer)];
        const dir = std.fs.path.dirname(self).?;
        _ = try std.process.spawn(io, .{
            .argv = &.{ try orphanPath(arena, dir), try markPath(arena, dir, parent) },
            .stdin = .ignore,
            .stdout = .ignore,
            .stderr = .ignore,
        });
        try io.sleep(.fromMilliseconds(200), .awake);
    }

    /// Dies as a program does of a bad memory access: by SIGSEGV, or on Windows of an access
    /// violation, with the error box that would wait for someone to close it turned off.
    fn dieOfFault() noreturn {
        if (builtin.os.tag == .windows) {
            const SEM_FAILCRITICALERRORS = 0x0001;
            const SEM_NOGPFAULTERRORBOX = 0x0002;
            _ = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
            const nowhere: *volatile u8 = @ptrFromInt(8);
            nowhere.* = 0;
        } else {
            std.posix.raise(.SEGV) catch {};
        }
        std.process.exit(0);
    }

    extern "kernel32" fn SetErrorMode(mode: u32) callconv(.winapi) u32;
};

fn orphanPath(arena: std.mem.Allocator, dir: []const u8) ![]const u8 {
    return std.fmt.allocPrint(arena, "{s}/orphan{s}", .{ dir, harness.exe_suffix });
}

/// The file the orphan of the fixture `parent` writes if it outlives it.
fn markPath(arena: std.mem.Allocator, dir: []const u8, parent: []const u8) ![]const u8 {
    return std.fmt.allocPrint(arena, "{s}/orphan-of-{s}.txt", .{ dir, parent });
}

/// Runs the runner on fixtures and holds what it prints and how it ends.
const Case = struct {
    t: *harness.Test,
    runner: []const u8,
    top: []const u8,
    build: []const u8,
    work: []const u8,
    /// What the last run printed, standard output then standard error.
    out: []const u8 = "",
    /// How it ended; null when it did not exit.
    rc: ?u8 = null,
    fails: usize = 0,

    /// The path of the fixture `name` (api/t_skips for one in a directory of its own).
    fn path(c: *const Case, name: []const u8) []const u8 {
        return c.t.fmt("{s}/{s}{s}", .{ c.work, name, harness.exe_suffix });
    }

    /// Runs the runner on the fixtures `names` with `env` set. What this test was itself run with
    /// (a strict run, a short limit) is not what the cases are about: each starts from nothing and
    /// says what it sets.
    fn run(c: *Case, env: []const harness.Test.Env, names: []const []const u8) !void {
        const t = c.t;
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.appendSlice(t.arena, &.{ c.runner, c.top, c.build, "--" });
        for (names) |name| try argv.append(t.arena, c.path(name));
        var vars: std.ArrayList(harness.Test.Env) = .empty;
        try vars.appendSlice(t.arena, &.{
            .{ .name = "CLARUS_NO_SKIP", .value = null },
            .{ .name = "CLARUS_TEST_TIMEOUT", .value = null },
            .{ .name = top_variable, .value = c.top },
            .{ .name = build_variable, .value = c.build },
        });
        try vars.appendSlice(t.arena, env);
        try c.record(try t.run(argv.items, .{ .env = vars.items }));
    }

    fn record(c: *Case, r: harness.Test.Result) !void {
        c.out = try std.mem.concat(c.t.arena, u8, &.{ r.stdout, r.stderr });
        c.rc = r.status;
    }

    fn bad(c: *Case, comptime what: []const u8, args: anytype) void {
        c.t.say("FAIL " ++ what, args);
        var lines = harness.lines(c.out);
        while (lines.next()) |line| c.t.say("    {s}", .{line});
        c.fails += 1;
    }

    /// Whether the runner's output holds `text`.
    fn has(c: *const Case, text: []const u8) bool {
        return std.mem.find(u8, c.out, text) != null;
    }

    /// The runner ended with `status` and printed every one of `texts`.
    fn want(c: *Case, what: []const u8, status: u8, texts: []const []const u8) void {
        if (c.rc != status) {
            c.bad("{s}: tests/run ended with status {s}, expected {d}", .{ what, c.t.statusText(c.rc, "(none: it did not exit)"), status });
            return;
        }
        for (texts) |text| {
            if (!c.has(text)) {
                c.bad("{s}: tests/run did not print '{s}'", .{ what, text });
                return;
            }
        }
    }
};

pub fn main(init: std.process.Init) !void {
    var self_buffer: [std.fs.max_path_bytes]u8 = undefined;
    const self = self_buffer[0..try std.process.executablePath(init.io, &self_buffer)];
    if (std.meta.stringToEnum(Fixture, std.fs.path.stem(self))) |fixture| try fixture.act(init);

    var t = try harness.Test.init(init, "t_runner");
    const io = t.io;
    var c: Case = .{
        .t = &t,
        .runner = t.program("tests/run"),
        .top = try std.process.currentPathAlloc(io, t.arena),
        .build = t.tmpPath("the-build"),
        .work = t.tmpPath("work"),
    };
    for (std.enums.values(Fixture)) |fixture| {
        if (fixture == .t_skips) continue;
        try copy(&t, self, c.path(@tagName(fixture)));
    }
    try copy(&t, self, c.path("api/t_skips"));
    try copy(&t, self, c.path("unit/t_skips"));

    // A pass, and the shape of the report.
    try c.run(&.{}, &.{"pass"});
    c.want("a test that exits 0", 0, &.{ t.fmt("PASS  {s}", .{c.path("pass")}), "1 passed, 0 skipped, 0 failed" });
    if (c.has("all is well")) c.bad("a passing test's output was printed", .{});

    // A failure: any status that is not 0 or 77. Its output is shown, the run fails, the test is
    // named.
    try c.run(&.{}, &.{"fail"});
    c.want("a test that exits 3", 1, &.{
        t.fmt("FAIL  {s}  (status 3)", .{c.path("fail")}),
        "    ",
        "something is wrong, and this line says what",
        "0 passed, 0 skipped, 1 failed",
        t.fmt("failed: {s}", .{c.path("fail")}),
    });
    try c.run(&.{}, &.{"crash"});
    c.want("a test that dies of a signal", 1, &.{ t.fmt("FAIL  {s}", .{c.path("crash")}), "0 passed, 0 skipped, 1 failed" });

    // A skip, for each of the two reasons there are.
    try c.run(&.{}, &.{"skip-stub"});
    c.want("a skip for a stub", 0, &.{
        t.fmt("SKIP  {s}  seam/track.c is not implemented yet", .{c.path("skip-stub")}),
        "0 passed, 1 skipped, 0 failed",
    });
    try c.run(&.{}, &.{"skip-installed"});
    c.want("a skip for a missing system library", 0, &.{
        t.fmt("SKIP  {s}  speech-dispatcher is not installed", .{c.path("skip-installed")}),
        "0 passed, 1 skipped, 0 failed",
    });

    // A skip for any other reason is a failure: a test cannot excuse itself.
    try c.run(&.{}, &.{"skip-own-reason"});
    c.want("a skip for a reason of the test's own", 1, &.{
        t.fmt("FAIL  {s}  (skipped without a reason run.sh accepts)", .{c.path("skip-own-reason")}),
        "0 passed, 0 skipped, 1 failed",
    });
    try c.run(&.{}, &.{"skip-reason-not-last"});
    c.want("a skip whose reason is not its last line", 1, &.{
        t.fmt("FAIL  {s}", .{c.path("skip-reason-not-last")}),
        "0 passed, 0 skipped, 1 failed",
    });
    try c.run(&.{}, &.{"skip-silent"});
    c.want("a skip that says nothing", 1, &.{ t.fmt("FAIL  {s}", .{c.path("skip-silent")}), "0 passed, 0 skipped, 1 failed" });

    // A test that hangs fails when its time is up, and the run goes on to the next test. (Two
    // seconds and not one, so that the test after it has time to start on a machine that is busy.)
    const t0 = Io.Timestamp.now(io, .awake);
    try c.run(&.{.{ .name = "CLARUS_TEST_TIMEOUT", .value = "2" }}, &.{ "hang", "pass" });
    const took = t0.durationTo(Io.Timestamp.now(io, .awake)).toSeconds();
    c.want("a test that hangs", 1, &.{
        t.fmt("FAIL  {s}  (no result after 2 seconds)", .{c.path("hang")}),
        "started",
        t.fmt("PASS  {s}", .{c.path("pass")}),
        "1 passed, 0 skipped, 1 failed",
        t.fmt("failed: {s}", .{c.path("hang")}),
    });
    if (took >= 60) c.bad("a test that hangs: the run took {d} seconds with a limit of 2", .{took});
    // What a test starts is ended with it: the hang's orphan when the hang is killed, and the
    // orphan of a test that exits leaving one running.
    try c.run(&.{}, &.{"leave"});
    c.want("a test that leaves a program running", 0, &.{t.fmt("PASS  {s}", .{c.path("leave")})});
    try io.sleep(.fromSeconds(4), .awake);
    for ([_][]const u8{ "hang", "leave" }) |parent| {
        const mark = try markPath(t.arena, c.work, parent);
        if (Io.Dir.cwd().access(io, mark, .{})) |_| {
            c.bad("the program the fixture {s} started outlived it", .{parent});
        } else |_| {}
    }
    // The limit is the one given: with time enough, a test that takes longer than those two
    // seconds passes.
    try c.run(&.{.{ .name = "CLARUS_TEST_TIMEOUT", .value = "60" }}, &.{"slow"});
    c.want("a test of more than two seconds with a limit of sixty", 0, &.{t.fmt("PASS  {s}", .{c.path("slow")})});

    // A run in which no test may skip, and one in which the tests of one directory may not.
    try c.run(&.{.{ .name = "CLARUS_NO_SKIP", .value = "1" }}, &.{ "skip-stub", "pass" });
    c.want("a skip in a run that allows none", 1, &.{
        t.fmt("FAIL  {s}  (skipped, and this run allows it no skip: seam/track.c is not implemented yet)", .{c.path("skip-stub")}),
        t.fmt("PASS  {s}", .{c.path("pass")}),
        "1 passed, 0 skipped, 1 failed",
    });
    try c.run(&.{.{ .name = "CLARUS_NO_SKIP", .value = "1" }}, &.{"skip-installed"});
    c.want("a skip for a missing system library in a run that allows none", 1, &.{t.fmt("FAIL  {s}", .{c.path("skip-installed")})});
    try c.run(&.{.{ .name = "CLARUS_NO_SKIP", .value = "/api/" }}, &.{ "api/t_skips", "unit/t_skips" });
    c.want("a skip where one directory may not", 1, &.{
        t.fmt("FAIL  {s}  (skipped, and this run allows it no skip", .{c.path("api/t_skips")}),
        t.fmt("SKIP  {s}  engine/engine.c is not implemented yet", .{c.path("unit/t_skips")}),
        "0 passed, 1 skipped, 1 failed",
    });
    try c.run(&.{.{ .name = "CLARUS_NO_SKIP", .value = "/nowhere/ /api/" }}, &.{"api/t_skips"});
    if (c.rc != 1) c.bad("a skip where the second of two fragments forbids it: status {s}", .{t.statusText(c.rc, "(none: it did not exit)")});
    try c.run(&.{.{ .name = "CLARUS_NO_SKIP", .value = "" }}, &.{"api/t_skips"});
    c.want("a skip when nothing forbids it", 0, &.{t.fmt("SKIP  {s}", .{c.path("api/t_skips")})});

    // What a test is run with: the build directory as its one argument, from the directory the
    // runner was started in.
    try c.run(&.{}, &.{"sees"});
    c.want("what a test is run with", 0, &.{t.fmt("PASS  {s}", .{c.path("sees")})});

    // Many at once: each is counted once, in the order given, and one failure fails the run.
    try c.run(&.{}, &.{ "pass", "skip-stub", "fail", "pass", "skip-installed" });
    c.want("five tests", 1, &.{ "2 passed, 2 skipped, 1 failed", t.fmt("failed: {s}", .{c.path("fail")}) });
    var order: std.ArrayList(u8) = .empty;
    var lines = harness.lines(c.out);
    while (lines.next()) |line| {
        for ([_][]const u8{ "PASS  ", "SKIP  ", "FAIL  " }) |word| {
            if (std.mem.startsWith(u8, line, word)) try order.print(t.arena, "{s} ", .{word[0..4]});
        }
    }
    if (!std.mem.eql(u8, order.items, "PASS SKIP FAIL PASS SKIP "))
        c.bad("five tests: reported in the order '{s}'", .{order.items});
    try c.run(&.{}, &.{ "pass", "skip-stub", "pass" });
    c.want("three tests, none failing", 0, &.{"2 passed, 1 skipped, 0 failed"});
    if (c.has("failed:")) c.bad("three tests, none failing: a list of failures was printed", .{});

    // No test at all is no failure; no build directory is a mistake of the caller's.
    try c.run(&.{}, &.{});
    c.want("no test", 0, &.{"0 passed, 0 skipped, 0 failed"});
    try c.record(try t.run(&.{c.runner}, .{}));
    if (c.rc == 0) c.bad("tests/run with no argument ended with status 0", .{});

    if (c.fails != 0) {
        t.say("{d} case(s) failed", .{c.fails});
        std.process.exit(1);
    }
    t.finish("tests/run reports passes, the two skips, failures, hangs and forbidden skips as it should, and ends what tests leave running", .{});
}

/// Copies this program to `dest`, under the name of the fixture it is to be.
fn copy(t: *const harness.Test, self: []const u8, dest: []const u8) !void {
    try t.makeDir(std.fs.path.dirname(dest).?);
    try Io.Dir.copyFile(Io.Dir.cwd(), self, Io.Dir.cwd(), dest, t.io, .{});
}
