//! The little of sed that the shell tests' edits use, so that a port can keep a script's sed
//! scripts word for word: `sed.run(arena, text, "/^id\t/d;8s/zz/zy/", .{})`.
//!
//! A script is commands separated by ';' or a newline, with blanks allowed around them. A
//! command is an optional address, or two separated by ',', and then one of:
//!
//!   - `d`, which deletes the line and starts the next;
//!   - `p`, which prints it (with `.quiet`, sed's -n, the only output but for `a`);
//!   - `s/RE/REPLACEMENT/`, with any delimiter but '\' and newline, and no flags: the first match
//!     on the line is replaced; in REPLACEMENT '&' is what matched, "\n" a newline, and '\'
//!     before any other byte that byte;
//!   - `a TEXT`, GNU's one-line form: TEXT, to the end of the script's line, is printed after the
//!     line at the end of its cycle;
//!   - `{ COMMANDS }`, which runs the commands inside on the lines the address selects.
//!
//! An address is a line number, `$` for the last line, or `/RE/`. A range from one to the other
//! selects as sed's does: from a line that matches the first to the next that matches the second
//! (a line number at or below the first line ends it there).
//!
//! An RE is a POSIX basic regular expression of the forms `Regex` knows. Lines are split at '\n'
//! alone: a "\r" before it is part of the line, as it is to sed on POSIX.

const std = @import("std");
const Allocator = std.mem.Allocator;

pub const Error = error{ BadScript, OutOfMemory };

pub const Options = struct {
    /// sed's -n: a line is printed only by `p`.
    quiet: bool = false,
};

/// `text` edited by `script`, as `sed SCRIPT` (or `sed -n SCRIPT`) prints it.
pub fn run(arena: Allocator, text: []const u8, script: []const u8, options: Options) Error![]u8 {
    const program = try Program.parse(arena, script);
    return program.apply(arena, text, options);
}

/// A parsed script.
pub const Program = struct {
    commands: []Command,

    pub fn parse(arena: Allocator, script: []const u8) Error!Program {
        var p: Parser = .{ .arena = arena, .text = script };
        const commands = try p.block(false);
        return .{ .commands = commands };
    }

    /// Runs the script over every line of `text`. The state of its ranges is the script's own,
    /// so a program is applied to one text.
    pub fn apply(program: Program, arena: Allocator, text: []const u8, options: Options) Error![]u8 {
        var out: std.ArrayList(u8) = .empty;
        var cycle: Cycle = .{ .arena = arena, .out = &out };
        var rest = text;
        var number: usize = 0;
        while (rest.len != 0) {
            number += 1;
            const end = std.mem.findScalar(u8, rest, '\n');
            cycle.space = rest[0 .. end orelse rest.len];
            rest = if (end) |i| rest[i + 1 ..] else "";
            cycle.number = number;
            cycle.last = rest.len == 0;
            cycle.newline = end != null;
            cycle.appended.clearRetainingCapacity();
            const kept = try cycle.execute(program.commands);
            if (kept and !options.quiet) try cycle.print();
            for (cycle.appended.items) |line| try cycle.emit(line, true);
        }
        return out.items;
    }
};

pub const Command = struct {
    first: ?Address = null,
    /// The end of a range; null for a command of one address or none.
    second: ?Address = null,
    /// Whether the range is open: its first line has been seen and its end has not.
    active: bool = false,
    action: union(enum) {
        delete,
        print,
        substitute: struct { pattern: Regex, replacement: []const u8 },
        append: []const u8,
        block: []Command,
    },

    pub const Address = union(enum) {
        line: usize,
        last,
        match: Regex,

        fn selects(a: Address, c: *const Cycle) bool {
            return switch (a) {
                .line => |n| c.number == n,
                .last => c.last,
                .match => |re| re.find(c.space) != null,
            };
        }
    };

    fn selects(command: *Command, c: *const Cycle) bool {
        const first = command.first orelse return true;
        const second = command.second orelse return first.selects(c);
        if (command.active) {
            const ends = switch (second) {
                .line => |n| c.number >= n,
                else => second.selects(c),
            };
            if (ends) command.active = false;
            return true;
        }
        if (!first.selects(c)) return false;
        // A second address that is a line already reached ends the range on its first line;
        // a pattern is first tried on the line after it.
        command.active = switch (second) {
            .line => |n| n > c.number,
            .last => !c.last,
            .match => true,
        };
        return true;
    }
};

/// The state of one cycle: the line being edited and what is to follow it.
const Cycle = struct {
    arena: Allocator,
    out: *std.ArrayList(u8),
    space: []const u8 = "",
    number: usize = 0,
    last: bool = false,
    /// Whether the input line ended in a newline, which printing it gives back.
    newline: bool = true,
    /// Whether the output so far ends in a line with no newline.
    missing_newline: bool = false,
    appended: std.ArrayList([]const u8) = .empty,

    /// Runs `commands` on the pattern space; false when one deleted it.
    fn execute(c: *Cycle, commands: []Command) Error!bool {
        for (commands) |*command| {
            if (!command.selects(c)) continue;
            switch (command.action) {
                .delete => return false,
                .print => try c.print(),
                .append => |line| try c.appended.append(c.arena, line),
                .block => |inner| if (!try c.execute(inner)) return false,
                .substitute => |s| if (s.pattern.find(c.space)) |m| {
                    var edited: std.ArrayList(u8) = .empty;
                    try edited.appendSlice(c.arena, c.space[0..m.start]);
                    var i: usize = 0;
                    while (i < s.replacement.len) : (i += 1) switch (s.replacement[i]) {
                        '\\' => {
                            i += 1;
                            try edited.append(c.arena, if (s.replacement[i] == 'n') '\n' else s.replacement[i]);
                        },
                        '&' => try edited.appendSlice(c.arena, c.space[m.start..m.end]),
                        else => |b| try edited.append(c.arena, b),
                    };
                    try edited.appendSlice(c.arena, c.space[m.end..]);
                    c.space = edited.items;
                },
            }
        }
        return true;
    }

    /// Prints the pattern space, with a newline unless it is the last line and had none.
    fn print(c: *Cycle) Error!void {
        try c.emit(c.space, c.newline);
    }

    /// Writes `bytes`, after the newline that output before it lacked: as GNU sed, it leaves out
    /// the last line's missing newline only when nothing follows it.
    fn emit(c: *Cycle, bytes: []const u8, newline: bool) Error!void {
        if (c.missing_newline) try c.out.append(c.arena, '\n');
        try c.out.appendSlice(c.arena, bytes);
        if (newline) try c.out.append(c.arena, '\n');
        c.missing_newline = !newline;
    }
};

const Parser = struct {
    arena: Allocator,
    text: []const u8,
    i: usize = 0,

    /// Commands up to the end of the script, or to the '}' that closes a block.
    fn block(p: *Parser, inner: bool) Error![]Command {
        var commands: std.ArrayList(Command) = .empty;
        while (true) {
            p.skip(" \t\n;");
            if (p.i == p.text.len) {
                if (inner) return error.BadScript;
                return commands.items;
            }
            if (p.text[p.i] == '}') {
                if (!inner) return error.BadScript;
                p.i += 1;
                return commands.items;
            }
            try commands.append(p.arena, try p.command());
        }
    }

    fn command(p: *Parser) Error!Command {
        var c: Command = .{ .action = .delete };
        c.first = try p.address();
        if (c.first != null and p.peek() == ',') {
            p.i += 1;
            c.second = try p.address() orelse return error.BadScript;
        }
        p.skip(" \t");
        if (p.i == p.text.len) return error.BadScript;
        const function = p.text[p.i];
        p.i += 1;
        switch (function) {
            'd' => c.action = .delete,
            'p' => c.action = .print,
            's' => {
                if (p.i == p.text.len) return error.BadScript;
                const delimiter = p.text[p.i];
                if (delimiter == '\\' or delimiter == '\n') return error.BadScript;
                p.i += 1;
                const pattern = try p.delimited(delimiter);
                const replacement = try p.delimited(delimiter);
                c.action = .{ .substitute = .{ .pattern = .{ .pattern = pattern }, .replacement = replacement } };
            },
            'a' => {
                p.skip(" \t");
                const end = std.mem.findScalarPos(u8, p.text, p.i, '\n') orelse p.text.len;
                c.action = .{ .append = p.text[p.i..end] };
                p.i = end;
                return c;
            },
            '{' => return .{ .first = c.first, .second = c.second, .action = .{ .block = try p.block(true) } },
            else => return error.BadScript,
        }
        // What ends a command: a separator, the end of the script, or the '}' of its block.
        p.skip(" \t");
        if (p.i != p.text.len and std.mem.findScalar(u8, ";\n}", p.text[p.i]) == null) return error.BadScript;
        return c;
    }

    fn address(p: *Parser) Error!?Command.Address {
        if (p.i == p.text.len) return null;
        switch (p.text[p.i]) {
            '0'...'9' => {
                var n: usize = 0;
                while (p.i < p.text.len and std.ascii.isDigit(p.text[p.i])) : (p.i += 1)
                    n = n * 10 + (p.text[p.i] - '0');
                return .{ .line = n };
            },
            '$' => {
                p.i += 1;
                return .last;
            },
            '/' => {
                p.i += 1;
                return .{ .match = .{ .pattern = try p.delimited('/') } };
            },
            else => return null,
        }
    }

    /// What lies before the next `delimiter` not escaped; leaves the parser after it.
    fn delimited(p: *Parser, delimiter: u8) Error![]const u8 {
        const start = p.i;
        while (p.i < p.text.len and p.text[p.i] != delimiter) : (p.i += 1) {
            if (p.text[p.i] == '\\') p.i += 1;
        }
        if (p.i >= p.text.len) return error.BadScript;
        p.i += 1;
        return p.text[start .. p.i - 1];
    }

    fn peek(p: *const Parser) ?u8 {
        return if (p.i < p.text.len) p.text[p.i] else null;
    }

    fn skip(p: *Parser, set: []const u8) void {
        while (p.i < p.text.len and std.mem.findScalar(u8, set, p.text[p.i]) != null) p.i += 1;
    }
};

/// A POSIX basic regular expression of a few forms: ordinary bytes, '.', a bracket expression of
/// bytes and ranges (negated by a leading '^'), '\' before a byte to take it as itself, each
/// perhaps followed by '*', with '^' at the start and '$' at the end as anchors ('^' and '$'
/// elsewhere are themselves). A star matches as much as it can. It needs no memory, and so can
/// be used at compile time.
pub const Regex = struct {
    pattern: []const u8,

    pub const Match = struct { start: usize, end: usize };

    /// The leftmost match in `line`.
    pub fn find(re: Regex, line: []const u8) ?Match {
        if (std.mem.startsWith(u8, re.pattern, "^")) {
            const end = matchHere(re.pattern[1..], line, 0) orelse return null;
            return .{ .start = 0, .end = end };
        }
        for (0..line.len + 1) |start| {
            if (matchHere(re.pattern, line, start)) |end| return .{ .start = start, .end = end };
        }
        return null;
    }

    /// Where a match of `pattern` at `line[i..]` ends.
    fn matchHere(pattern: []const u8, line: []const u8, i: usize) ?usize {
        if (pattern.len == 0) return i;
        if (std.mem.eql(u8, pattern, "$")) return if (i == line.len) i else null;
        const atom_len = atomLength(pattern);
        const atom = pattern[0..atom_len];
        if (atom_len < pattern.len and pattern[atom_len] == '*') {
            const rest = pattern[atom_len + 1 ..];
            var end = i;
            while (end < line.len and matchesByte(atom, line[end])) end += 1;
            while (true) : (end -= 1) {
                if (matchHere(rest, line, end)) |e| return e;
                if (end == i) return null;
            }
        }
        if (i < line.len and matchesByte(atom, line[i])) return matchHere(pattern[atom_len..], line, i + 1);
        return null;
    }

    fn atomLength(pattern: []const u8) usize {
        return switch (pattern[0]) {
            '\\' => @min(2, pattern.len),
            '[' => (std.mem.findScalarPos(u8, pattern, 2, ']') orelse pattern.len - 1) + 1,
            else => 1,
        };
    }

    fn matchesByte(atom: []const u8, byte: u8) bool {
        switch (atom[0]) {
            '.' => return true,
            '\\' => return atom.len == 2 and atom[1] == byte,
            '[' => {
                var set = atom[1 .. atom.len - 1];
                const negated = set.len != 0 and set[0] == '^';
                if (negated) set = set[1..];
                var i: usize = 0;
                var found = false;
                while (i < set.len) : (i += 1) {
                    if (i + 2 < set.len and set[i + 1] == '-') {
                        if (byte >= set[i] and byte <= set[i + 2]) found = true;
                        i += 2;
                    } else if (set[i] == byte) found = true;
                }
                return found != negated;
            },
            else => return atom[0] == byte,
        }
    }
};

fn testRun(text: []const u8, script: []const u8, options: Options) ![]u8 {
    var arena: std.heap.ArenaAllocator = .init(std.testing.allocator);
    errdefer arena.deinit();
    const result = try run(arena.allocator(), text, script, options);
    const copy = try std.testing.allocator.dupe(u8, result);
    arena.deinit();
    return copy;
}

fn expectSed(want: []const u8, text: []const u8, script: []const u8, options: Options) !void {
    const got = try testRun(text, script, options);
    defer std.testing.allocator.free(got);
    try std.testing.expectEqualStrings(want, got);
}

test run {
    const text = "one\ntwo\nthree\nend\nfour\n";
    try expectSed("one\nthree\nend\nfour\n", text, "/^tw/d", .{});
    try expectSed("one\ntwo\nThree\nend\nfour\n", text, "3s/t/T/", .{});
    try expectSed("one\n[two]\nthree\nend\nfour\n", text, "s/^two$/[&]/", .{});
    try expectSed("one\ntwo\nthree\nend\nfour\nfive\n", text, "$a five", .{});
    try expectSed("one\ntwo\nx\nthree\nend\nfour\n", text, "2a x", .{});
    try expectSed("two\nthree\n", text, "2,3p", .{ .quiet = true });
    try expectSed("one\ntwo\nthree\nfour\n", text, "/^two$/,/^end$/{/^end$/d}", .{});
    try expectSed("one\ntwo\ntwo\nthree\nend\nfour\n", text, "s/^two$/&\\n&/", .{});
    try expectSed("one\ntwo\nthree\nend\n4\n", text, "s|four|4|; /^x/d", .{});
    try expectSed("a\\b\n", "ab\n", "s/a/a\\\\/", .{});
    try expectSed("x", "x", "s/y/z/", .{});
    try expectSed("x\nx", "x", "p", .{});
    try expectSed("x\ny\n", "x", "a y", .{});
    try std.testing.expectError(error.BadScript, testRun(text, "s/a/b", .{}));
    try std.testing.expectError(error.BadScript, testRun(text, "q", .{}));
}

test Regex {
    const re: Regex = .{ .pattern = "^    row [01] [0-9]*$" };
    try std.testing.expect(re.find("    row 0 100") != null);
    try std.testing.expect(re.find("    row 2 100") == null);
    try std.testing.expect((Regex{ .pattern = "scale \\$0" }).find("    scale $0 100") != null);
    try std.testing.expect((Regex{ .pattern = "[^a]b" }).find("ab") == null);
    try std.testing.expect(comptime (Regex{ .pattern = "| | = 20" }).find("    | | = 20") != null);
}
