//! t_twopaths BUILD_DIR -- verify every session of tests/corpus produces byte-identical PCM
//! samples and events via both the public library driver (`clarus-events`, in a build made with
//! -Deci) and the standalone stage driver (`clarus-stage --session FILE -o EVENTS -w WAVE`). Any
//! differing session fails and displays the first mismatched line.

const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_twopaths");
    const lib = t.program("clarus-events");
    const drv = t.program("tools/clarus-stage");
    if (!t.exists(lib)) t.skip("t_twopaths: clarus-events is not implemented yet", .{});
    const lib_help = try t.run(&.{ lib, "-h" }, .{});
    if (std.mem.find(u8, lib_help.combined, "--session") == null)
        t.skip("t_twopaths: clarus-events --session is not implemented yet", .{});
    const drv_help = t.run(&.{ drv, "--help" }, .{}) catch null;
    if (drv_help == null or std.mem.find(u8, drv_help.?.combined, "--session") == null)
        t.skip("t_twopaths: the free run of clarus-stage is not implemented yet", .{});

    const a_ev = t.tmpPath("a.ev");
    const b_ev = t.tmpPath("b.ev");
    var n: usize = 0;
    var skipped: usize = 0;
    for (try t.filesIn("tests/corpus", ".cls")) |f| {
        const name = std.fs.path.basename(f);
        // The waves of the session before are gone, so that only this one's are compared.
        try removeWaves(&t);
        const a = try t.run(&.{ lib, "--session", f, "-o", a_ev, "-w", t.tmpPath("a.wav") }, .{});
        if (a.status == harness.skip_status) {
            t.say("t_twopaths: {s}: skipped ({s})", .{ name, a.firstErr() });
            skipped += 1;
            continue;
        }
        if (!a.ok()) {
            t.fail("{s}: clarus-events failed (status {s})", .{ name, t.statusText(a.status, "none: it did not exit") });
            continue;
        }
        const b = try t.run(&.{ drv, "--session", f, "-o", b_ev, "-w", t.tmpPath("b.wav") }, .{});
        if (b.status == harness.skip_status) {
            // the driver does not do this item yet (ssml): not a difference
            t.say("t_twopaths: {s}: skipped by clarus-stage ({s})", .{ name, b.firstErr() });
            skipped += 1;
            continue;
        }
        if (!b.ok()) {
            t.fail("{s}: clarus-stage failed: {s}", .{ name, b.firstErr() });
            continue;
        }
        n += 1;
        // utterance k > 1 is a.k.wav
        for (try waves(&t, "a")) |w| {
            const rest = w["a".len..];
            if (!t.same(t.tmpPath(w), t.tmpPath(t.fmt("b{s}", .{rest}))))
                t.fail("{s}: the samples differ ({s})", .{ name, w });
        }
        // A 64-bit macOS process cannot lend ECI a pointer below 4 GiB.
        if (@import("builtin").os.tag == .macos and @sizeOf(usize) == 8) {
            var filtered: std.ArrayList(u8) = .empty;
            var lines = harness.allLines(try t.read(b_ev));
            while (lines.next()) |line| {
                var fields = std.mem.splitScalar(u8, line, '\t');
                _ = fields.next();
                const kind = fields.next() orelse "";
                if (std.mem.eql(u8, kind, "phoneme") or std.mem.eql(u8, kind, "string") or std.mem.eql(u8, kind, "audio")) continue;
                try filtered.print(t.arena, "{s}\n", .{line});
            }
            try t.write(b_ev, filtered.items);
        }
        if (!t.same(a_ev, b_ev)) {
            t.fail("{s}: the events differ; first line:", .{name});
            firstDifference(&t, a_ev, b_ev);
        }
    }
    try removeWaves(&t);
    if (n == 0) {
        t.say("t_twopaths: no session could run", .{});
        std.process.exit(harness.skip_status);
    }
    t.finish("t_twopaths: {d} sessions, identical through both paths ({d} skipped)", .{ n, skipped });
}

/// The names of the waves in the test's directory whose names begin with `prefix` and a dot:
/// PREFIX.wav, PREFIX.2.wav ...
fn waves(t: *const harness.Test, prefix: []const u8) ![]const []const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    for (try t.filesIn(t.tmp, ".wav")) |path| {
        const base = std.fs.path.basename(path);
        if (base.len > prefix.len and std.mem.startsWith(u8, base, prefix) and base[prefix.len] == '.')
            try names.append(t.arena, base);
    }
    return names.items;
}

fn removeWaves(t: *const harness.Test) !void {
    for ([_][]const u8{ "a", "b" }) |prefix| {
        for (try waves(t, prefix)) |w| try std.Io.Dir.cwd().deleteFile(t.io, t.tmpPath(w));
    }
}

/// What `diff A B | head -n 4` shows of two event files: the first line they differ in, in
/// diff's own form (a line one has and the other lacks is shown against nothing).
fn firstDifference(t: *const harness.Test, a_path: []const u8, b_path: []const u8) void {
    const a = t.read(a_path) catch "";
    const b = t.read(b_path) catch "";
    var x = harness.allLines(a);
    var y = harness.allLines(b);
    var no: usize = 1;
    while (true) : (no += 1) {
        const p = x.next();
        const q = y.next();
        if (p == null and q == null) return;
        if (p != null and q != null and std.mem.eql(u8, p.?, q.?)) continue;
        if (p != null and q != null) {
            std.debug.print("{d}c{d}\n< {s}\n---\n> {s}\n", .{ no, no, p.?, q.? });
        } else if (p) |line| {
            std.debug.print("{d}d{d}\n< {s}\n", .{ no, no - 1, line });
        } else {
            std.debug.print("{d}a{d}\n> {s}\n", .{ no - 1, no, q.? });
        }
        return;
    }
}
