//! t_selfhash BUILD_DIR [--record] -- verify recorded output hashes (tests/selfhash/<session>.tsv)
//! for every session in tests/corpus.
//!
//! Runs each session through `BUILD_DIR/clarus-events --session FILE -o EVENTS -w WAVE` (the ECI
//! layer's driver, in a build made with -Deci), or else through the standalone stage driver
//! `BUILD_DIR/tools/clarus-stage --session`, which t_twopaths.zig holds to the same output; hashing
//! the PCM payload (after the 44-byte header) and the formatted event lines. A mismatch fails and
//! names the session and stream (`--record` rewrites the .tsv files after intentional output
//! changes). A missing .tsv file fails, so that no session of the corpus goes uncovered.
//!
//! Languages a partial build lacks (exiting 77) are skipped rather than recorded, as are sessions
//! the stage driver does not play (SSML) when it is the driver.

const std = @import("std");
const harness = @import("harness");

const Level = enum { wave, events };

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_selfhash");
    const record = t.args.len == 1 and std.mem.eql(u8, t.args[0], "--record");

    var driver = t.program("clarus-events");
    // On 64-bit macOS only the stage driver can report the pointer-based
    // events. t_twopaths also checks the ECI wave for each of these sessions.
    const mac_eci = @import("builtin").os.tag == .macos and @sizeOf(usize) == 8 and t.exists(driver);
    if (mac_eci or !t.exists(driver)) driver = t.program("tools/clarus-stage");
    const driver_name = std.fs.path.stem(driver);
    const help = try t.run(&.{ driver, "--help" }, .{});
    if (std.mem.find(u8, help.stdout, "--session") == null and std.mem.find(u8, help.stderr, "--session") == null)
        t.skip("t_selfhash: {s} --session is not implemented yet", .{driver_name});

    const events_path = t.tmpPath("ev");
    const wave_path = t.tmpPath("wav");
    var ran: usize = 0;
    var skipped: usize = 0;
    for (try t.filesIn("tests/corpus", ".cls")) |session| {
        const name = std.fs.path.stem(session);
        // Only ECI implements the SSML session. Its event hash is unavailable here.
        const wave_only = mac_eci and std.mem.eql(u8, name, "en-ssml");
        const program = if (wave_only) t.program("clarus-events") else driver;
        const r = try t.run(&.{ program, "--session", session, "-o", events_path, "-w", wave_path }, .{});
        if (r.status == harness.skip_status) {
            // A language this build lacks: that session waits, the others run.
            t.say("t_selfhash: {s}: skipped ({s})", .{ name, r.firstErr() });
            skipped += 1;
            continue;
        }
        if (!r.ok()) {
            t.fail("{s}: {s} failed (status {?d}): {s}", .{ name, driver_name, r.status, r.firstErr() });
            continue;
        }
        ran += 1;
        const wave = try t.read(wave_path);
        const got: [2][64]u8 = .{
            harness.sha256Hex(if (wave.len > 44) wave[44..] else ""),
            harness.sha256Hex(try t.read(events_path)),
        };
        const rec = t.fmt("tests/selfhash/{s}.tsv", .{name});
        if (record and !wave_only) {
            try t.write(rec, t.fmt("#: clarus-data 1\n" ++
                "#: kind selfhash\n" ++
                "#: lang -\n" ++
                "#: origin own-output\n" ++
                "#: source clarus-events --session tests/corpus/{s}.cls\n" ++
                "wave\t{s}\nevents\t{s}\n", .{ name, got[0], got[1] }));
            continue;
        }
        const recorded = t.read(rec) catch {
            t.fail("{s}: not recorded (t_selfhash BUILD --record writes it)", .{name});
            continue;
        };
        for (std.enums.values(Level), got) |level, hash| {
            if (wave_only and level == .events) continue;
            const want = harness.tsvField(recorded, @tagName(level)) orelse "";
            if (!std.mem.eql(u8, want, &hash)) t.fail(
                "{s}: the {t} hash moved ({s} -> {s}): a number of tests/baselines may be stale; " ++
                    "re-record in the commit that explains why",
                .{ name, level, want, hash },
            );
        }
    }
    if (ran == 0) {
        t.say("t_selfhash: no session could run", .{});
        std.process.exit(harness.skip_status);
    }
    t.finish("t_selfhash: {d} sessions, every hash as recorded ({d} skipped)", .{ ran, skipped });
}
