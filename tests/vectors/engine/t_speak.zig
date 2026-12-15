//! t_speak BUILD_DIR [--record] -- regression check on unforced annotated speech synthesis.
//!
//! Runs `clarus-stage --session` on pronunciation-annotated sessions and verifies sample and message
//! line hashes against tests/selfhash/<session>.tsv (matching tests/selfhash/t_selfhash.zig format:
//! PCM hash skipping the 44-byte WAV header, plus event lines with phoneme indices on), and checks
//! that `clarus` produces the same samples. Pass --record to update hashes when intentionally changed.

const std = @import("std");
const harness = @import("harness");

const sessions = [_][]const u8{"en-pronunciations"};

const Level = enum { wave, events };

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_speak");
    const record = t.args.len >= 1 and std.mem.eql(u8, t.args[0], "--record");
    const stage = t.program("tools/clarus-stage");
    const clarus = t.program("clarus");
    if (!t.exists(stage) or !t.exists(clarus))
        t.skip("t_speak: clarus-stage or clarus in this build is not implemented yet", .{});

    const ev_path = t.tmpPath("ev");
    const wav_path = t.tmpPath("wav");
    const lib_path = t.tmpPath("lib.wav");
    for (sessions) |name| {
        const f = t.fmt("tests/corpus/{s}.cls", .{name});
        const r = try t.run(&.{ stage, "--session", f, "-o", ev_path, "-w", wav_path }, .{});
        if (!r.ok()) {
            if (std.mem.find(u8, r.stderr, "NOSYS") != null)
                t.skip("t_speak: a module on US English's path is not implemented yet", .{});
            t.fail("{s}: clarus-stage failed (status {?d}): {s}", .{ name, r.status, r.firstErr() });
            continue;
        }
        const wave = t.read(wav_path) catch "";
        if (wave.len <= 44) {
            t.fail("{s}: no samples", .{name});
            continue;
        }
        const got: [2][64]u8 = .{
            harness.sha256Hex(wave[44..]),
            harness.sha256Hex(t.read(ev_path) catch ""),
        };

        // the library: the session's one text, annotations on, through eci.h
        const text = firstText(try t.read(f)) orelse "";
        const lib = try t.run(&.{ clarus, "-L", "enus", "-A", "-o", lib_path, "--", text }, .{});
        if (!lib.ok()) t.fail("{s}: clarus failed: {s}", .{ name, lib.firstErr() });
        if (!t.same(wav_path, lib_path)) t.fail("{s}: the library's samples are not the driver's", .{name});

        const rec = t.fmt("tests/selfhash/{s}.tsv", .{name});
        if (record) {
            try t.write(rec, t.fmt("#: clarus-data 1\n" ++
                "#: kind selfhash\n" ++
                "#: lang -\n" ++
                "#: origin own-output\n" ++
                "#: source clarus-stage --session tests/corpus/{s}.cls (tests/vectors/engine/t_speak.sh)\n" ++
                "wave\t{s}\nevents\t{s}\n", .{ name, got[0], got[1] }));
            continue;
        }
        const recorded = t.read(rec) catch {
            t.fail("{s}: not recorded (t_speak.sh BUILD --record writes it)", .{name});
            continue;
        };
        for (std.enums.values(Level), got) |level, hash| {
            const want = harness.tsvField(recorded, @tagName(level)) orelse "";
            if (!std.mem.eql(u8, want, &hash)) t.fail(
                "{s}: the {t} hash moved ({s} -> {s}); re-record in the commit that says why",
                .{ name, level, want, hash },
            );
        }
    }
    t.finish("t_speak: {d} sessions spoken, every hash as recorded, the library equal", .{sessions.len});
}

/// The rest of the first line of a session that begins "text ".
fn firstText(session: []const u8) ?[]const u8 {
    var it = harness.lines(session);
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "text ")) return line["text ".len..];
    }
    return null;
}
