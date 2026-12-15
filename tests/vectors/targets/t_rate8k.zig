//! t_rate8k BUILD_DIR -- clarus-targets handles an 8,000 Hz scaled-rational session cleanly.
//!
//! A fresh Finnish or Brazilian Portuguese instance starts at its default internal pitch until an
//! explicit baseline change is applied, so neither stage F nor voice setup depends on overwriting
//! that initial pitch value during 8,000 Hz runs. This verifies that forcing `clarus-targets` at
//! 8,000 Hz on a Finnish L3 segment file produces identical track points whether or not the file's
//! pitch column is modified.

const std = @import("std");
const harness = @import("harness");

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_rate8k");
    const stage = t.program("tools/clarus-stage");
    const targets = t.program("tools/clarus-targets");
    if (!t.exists(stage) or !t.exists(targets))
        t.skip("t_rate8k: clarus-stage or clarus-targets in this build is not implemented yet", .{});

    const seg_path = t.tmpPath("seg");
    const r = try t.run(&.{ stage, "-L", "fifi", "-R", "0", "--emit", t.fmt("L3={s}", .{seg_path}), "--", "Kissa istuu talossa." }, .{});
    if (!r.ok()) t.fatal("the free run failed: {s}", .{r.firstErr()});
    const seg = try t.read(seg_path);
    // The same file with every v_pitch a tenth of a hertz higher.
    const seg2 = try raisePitch(&t, seg);
    try t.write(t.tmpPath("seg2"), seg2);
    if (std.mem.eql(u8, seg, seg2)) t.fatal("the pitch column was not changed", .{});

    const a = try speak(&t, targets, seg);
    const b = try speak(&t, targets, seg2);
    if (a == null) t.fail("our own segment file was refused at 8,000 Hz", .{});
    if (b == null) t.fail("the file with another pitch was refused at 8,000 Hz", .{});
    if (t.failures == 0 and !std.mem.eql(u8, a.?, b.?)) t.fail("the pitch column changed the points", .{});
    t.finish("t_rate8k: a later-lineage session at 8,000 Hz is spoken whatever its starting pitch", .{});
}

/// clarus-targets eval at 8,000 Hz: what it printed, or null if the session or a segment was
/// refused.
fn speak(t: *harness.Test, targets: []const u8, seg: []const u8) !?[]const u8 {
    const input = t.fmt("@@ 1 {d} 8000\n{s}", .{ seg.len, seg });
    const r = try t.run(&.{ targets, "eval", "-L", "fifi" }, .{ .stdin = input });
    if (!r.ok()) return null;
    // The records after the line "@@data" are six int32 each; a refusal has -1 as its second
    // value. The script took the offset grep printed, so it relied on there being one such line;
    // the first is taken here.
    const head = dataLine(r.stdout) orelse return null;
    var records = r.stdout[head + "@@data\n".len ..];
    while (records.len > 4) : (records = records[@min(records.len, 24)..]) {
        // od pads a short last value with zero bytes.
        var second: [4]u8 = @splat(0);
        const end = @min(records.len, 8);
        @memcpy(second[0 .. end - 4], records[4..end]);
        if (std.mem.readInt(i32, &second, .little) == -1) return null;
    }
    return r.stdout;
}

/// The offset of the first line that is exactly "@@data", as `grep -a -b '^@@data$'` finds it.
fn dataLine(out: []const u8) ?usize {
    var start: usize = 0;
    while (start <= out.len) {
        const end = std.mem.findScalarPos(u8, out, start, '\n') orelse out.len;
        if (std.mem.eql(u8, out[start..end], "@@data")) return start;
        start = end + 1;
    }
    return null;
}

/// The pitch raised in a segment file: lines that begin with '#' as they are; the first other line
/// as it is, its field "v_pitch" naming the column (until a line names it, each is taken as this
/// header); and in every line after it that column, unless "-", raised by 0.1.
fn raisePitch(t: *harness.Test, seg: []const u8) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    var column: ?usize = null;
    var it = harness.lines(seg);
    while (it.next()) |line| {
        defer out.append(t.arena, '\n') catch {};
        if (std.mem.startsWith(u8, line, "#")) {
            try out.appendSlice(t.arena, line);
            continue;
        }
        var fields: std.ArrayList([]const u8) = .empty;
        // awk splits an empty line into no fields.
        if (line.len != 0) {
            var split = std.mem.splitScalar(u8, line, '\t');
            while (split.next()) |f| try fields.append(t.arena, f);
        }
        const c = column orelse {
            for (fields.items, 0..) |f, i| {
                if (std.mem.eql(u8, f, "v_pitch")) {
                    column = i;
                    break;
                }
            }
            try out.appendSlice(t.arena, line);
            continue;
        };
        // Assigning past the last field makes the fields between empty, as awk does.
        while (fields.items.len <= c) try fields.append(t.arena, "");
        if (!std.mem.eql(u8, fields.items[c], "-")) fields.items[c] = try awkNumber(t, awkValue(fields.items[c]) + 0.1);
        for (fields.items, 0..) |f, i| {
            if (i != 0) try out.append(t.arena, '\t');
            try out.appendSlice(t.arena, f);
        }
    }
    return out.items;
}

/// The number at the start of a field, as awk reads a string: 0 when there is none.
fn awkValue(text: []const u8) f64 {
    const s = std.mem.trimStart(u8, text, " \t\n");
    // [+-]digits[.digits][e[+-]digits], with digits on at least one side of the point.
    var i: usize = 0;
    if (i < s.len and (s[i] == '+' or s[i] == '-')) i += 1;
    const digits_start = i;
    i = skipDigits(s, i);
    var mantissa_digits = i - digits_start;
    if (i < s.len and s[i] == '.') {
        const after = skipDigits(s, i + 1);
        mantissa_digits += after - (i + 1);
        i = after;
    }
    if (mantissa_digits == 0) return 0;
    if (i < s.len and (s[i] == 'e' or s[i] == 'E')) {
        var j = i + 1;
        if (j < s.len and (s[j] == '+' or s[j] == '-')) j += 1;
        const end = skipDigits(s, j);
        if (end > j) i = end;
    }
    return std.fmt.parseFloat(f64, s[0..i]) catch 0;
}

fn skipDigits(s: []const u8, start: usize) usize {
    var i = start;
    while (i < s.len and std.ascii.isDigit(s[i])) i += 1;
    return i;
}

/// A number as awk prints it: an integral value as an integer, any other with "%.6g".
fn awkNumber(t: *harness.Test, x: f64) ![]const u8 {
    if (x == @trunc(x) and @abs(x) < 1e15) return t.fmt("{d}", .{@as(i64, @intFromFloat(x))});
    if (x == 0) return "0";
    const exponent: i32 = @intFromFloat(@floor(@log10(@abs(x))));
    if (exponent < -4 or exponent >= 6) {
        // %e form with 6 significant digits, trailing zeros removed.
        const mantissa = x / std.math.pow(f64, 10, @floatFromInt(exponent));
        const m = trimZeros(t.fmt("{d:.5}", .{mantissa}));
        const sign: u8 = if (exponent < 0) '-' else '+';
        return t.fmt("{s}e{c}{d:0>2}", .{ m, sign, @abs(exponent) });
    }
    const decimals: usize = @intCast(5 - exponent);
    return trimZeros(t.fmt("{d:.[1]}", .{ x, decimals }));
}

fn trimZeros(text: []const u8) []const u8 {
    if (std.mem.findScalar(u8, text, '.') == null) return text;
    return std.mem.trimEnd(u8, std.mem.trimEnd(u8, text, "0"), ".");
}
