//! check-lexline [BUILD_DIR] -- prevent hand-written lexicons from overfitting spec cases.
//!
//! A guard behind the provenance checks: cases under lang/<tag>/cases/*.tsv marked with source
//! "spec:NN..." are refused by provenance checks, and additionally no key in a hand-written data
//! file may equal a TARGET of such a case in that language. A spec-sourced case must succeed
//! through rules or open-data derivations rather than hand-entered entries targeting the case
//! itself.
//!
//! Hand-written files: every *.dict and *.tsv of lang/<tag>/data whose kind is dict, lexicon, lts
//! or table and whose origin is authored or literature, unless its header has a "#: rule" line.
//! Keys: the first field of each line.
//! Targets: the words a case line names in a field "target: word word ..."; a line with no such
//! field makes every word of its input a target, so a case with carrier words names its target and
//! frees them. A multi-word target is checked as a whole phrase as well ("New York" against a
//! two-word key). Both sides are compared case-insensitively (including Windows-1252 letters),
//! with whitespace collapsed and surrounding punctuation (including trailing periods) stripped.
//!
//! Cases not yet covered by rules or open data remain pending with reason "lexicon-line".
//! CLARUS_CHECK_ROOT, if set, names another directory to check in place of the checkout (used by
//! the negative fixtures in tests/vectors/base/t_lexline.zig).

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;

/// What `[[:space:]]` matches in the C locale.
const space = " \t\n\x0b\x0c\r";

/// The punctuation `bare` strips around a word.
const punctuation = "[](){}<>.,;:!?\"`'-";

/// The most hits named for one language, as `head -n 20` keeps.
const max_hits = 20;

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    if (init.environ_map.get("CLARUS_CHECK_ROOT")) |root| if (root.len != 0) {
        std.process.setCurrentPath(io, root) catch |err| {
            std.debug.print("check-lexline: {s}: {t}\n", .{ root, err });
            std.process.exit(1);
        };
    };
    var failed = false;
    for (try glob(arena, io, "lang", "")) |dir| {
        const tag = std.fs.path.basename(dir);
        const cases = try std.fmt.allocPrint(arena, "{s}/cases", .{dir});
        const data = try std.fmt.allocPrint(arena, "{s}/data", .{dir});
        if (!isKind(io, cases, .directory) or !isKind(io, data, .directory)) continue;

        var words: std.ArrayList([]const u8) = .empty;
        for (try glob(arena, io, cases, ".tsv")) |c| {
            if (!isKind(io, c, .file)) continue;
            try targetsOf(arena, try read(arena, io, c), &words);
        }
        if (words.items.len == 0) continue;
        const targets = unique(words.items);

        var keys: std.ArrayList([]const u8) = .empty;
        for ([_][]const u8{ ".dict", ".tsv" }) |suffix| for (try glob(arena, io, data, suffix)) |d| {
            if (!isKind(io, d, .file)) continue;
            const text = try read(arena, io, d);
            if (!handWritten(text)) continue;
            try keysOf(arena, d, text, &keys);
        };
        if (keys.items.len == 0) continue;
        std.mem.sort([]const u8, keys.items, {}, lessThan);

        // join: the keys whose first field is a target, in the keys' order.
        var hits: usize = 0;
        for (keys.items) |line| {
            const key = line[0..std.mem.findScalar(u8, line, '\t').?];
            if (std.sort.binarySearch([]const u8, targets, key, order) == null) continue;
            if (hits == 0) std.debug.print("check-lexline: hand-written entries keyed by the target " ++
                "of a specification example ({s}):\n", .{tag});
            std.debug.print("    {s}\n", .{line});
            hits += 1;
            if (hits == max_hits) break;
        }
        if (hits != 0) failed = true;
    }
    if (failed) std.process.exit(1);
    var buffer: [128]u8 = undefined;
    var w = Io.File.stdout().writerStreaming(io, &buffer);
    try w.interface.writeAll("check-lexline: no hand-written entry is keyed by the target of a " ++
        "specification example\n");
    try w.interface.flush();
}

/// Adds the targets of a file of cases, folded and bare, to `words`.
fn targetsOf(arena: Allocator, text: []const u8, words: *std.ArrayList([]const u8)) !void {
    var it = lines(text);
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "#") or std.mem.startsWith(u8, line, "!")) continue;
        var fields = std.mem.splitScalar(u8, line, '\t');
        const input = fields.first();
        _ = fields.next();
        const source = fields.next() orelse continue;
        if (!std.mem.startsWith(u8, source, "spec:")) continue;
        // The last field "target: ..." names the target; without one, the input is all target.
        var src = input;
        while (fields.next()) |field| {
            if (std.mem.startsWith(u8, field, "target:"))
                src = std.mem.trimStart(u8, field["target:".len..], " ");
        }
        var whole: std.ArrayList(u8) = .empty;
        var count: usize = 0;
        var w = std.mem.tokenizeAny(u8, src, " \t");
        while (w.next()) |word| : (count += 1) {
            try addWord(arena, words, word);
            if (count != 0) try whole.append(arena, ' ');
            try whole.appendSlice(arena, word);
        }
        if (count > 1) try addWord(arena, words, whole.items);
    }
}

fn addWord(arena: Allocator, words: *std.ArrayList([]const u8), word: []const u8) !void {
    const folded = bare(try fold(arena, word));
    if (folded.len == 0) return;
    try words.append(arena, folded);
}

/// Whether a data file is hand-written: of origin authored or literature, of kind dict, lexicon,
/// lts or table, not taken by a rule, and not a table of IPA symbols.
fn handWritten(text: []const u8) bool {
    if (!anyLine(text, matchOrigin)) return false;
    if (!anyLine(text, matchKind)) return false;
    if (anyLine(text, matchRule)) return false;
    // A table of kind ipa is keyed by symbols of the International Phonetic Alphabet, which the
    // SSML reader converts; no token of text is looked up in it, so an IPA "a" is not the token a.
    if (anyLine(text, matchIpa)) return false;
    return true;
}

/// Adds "KEY\tFILE:LINE" for each entry of a data file whose key is not left empty.
fn keysOf(arena: Allocator, path: []const u8, text: []const u8, keys: *std.ArrayList([]const u8)) !void {
    var it = lines(text);
    var number: usize = 0;
    while (it.next()) |line| {
        number += 1;
        if (std.mem.startsWith(u8, line, "#")) continue;
        const tab = std.mem.findScalar(u8, line, '\t') orelse continue;
        // Runs of blanks become one space; then the letters are folded and the word made bare.
        var key: std.ArrayList(u8) = .empty;
        var blank = false;
        for (line[0..tab]) |byte| {
            if (std.mem.findScalar(u8, space, byte) != null) {
                if (!blank) try key.append(arena, ' ');
                blank = true;
            } else {
                try key.append(arena, byte);
                blank = false;
            }
        }
        const k = bare(try fold(arena, key.items));
        if (k.len == 0) continue;
        try keys.append(arena, try std.fmt.allocPrint(arena, "{s}\t{s}:{d}", .{ k, path, number }));
    }
}

/// Folds letter case byte by byte: ASCII and the letters of the Windows Western code page.
fn fold(arena: Allocator, word: []const u8) ![]u8 {
    const out = try arena.dupe(u8, word);
    for (out) |*byte| byte.* = switch (byte.*) {
        'A'...'Z', 0xc0...0xd6, 0xd8...0xde => byte.* + 0x20,
        0x8a, 0x8c, 0x8e => byte.* + 0x10,
        0x9f => 0xff,
        else => byte.*,
    };
    return out;
}

/// Strips the punctuation around a word; it may be left empty.
fn bare(word: []const u8) []const u8 {
    return std.mem.trim(u8, word, punctuation);
}

fn anyLine(text: []const u8, comptime match: fn ([]const u8) bool) bool {
    var it = lines(text);
    while (it.next()) |line| if (match(line)) return true;
    return false;
}

/// ^#: origin[[:space:]]+(authored|literature)
fn matchOrigin(line: []const u8) bool {
    const rest = afterBlanks(line, "#: origin") orelse return false;
    return startsWithAny(rest, &.{ "authored", "literature" });
}

/// ^#: kind[[:space:]]+(dict|lexicon|lts|table)
fn matchKind(line: []const u8) bool {
    const rest = afterBlanks(line, "#: kind") orelse return false;
    return startsWithAny(rest, &.{ "dict", "lexicon", "lts", "table" });
}

/// ^#: rule[[:space:]]
fn matchRule(line: []const u8) bool {
    return afterBlanks(line, "#: rule") != null;
}

/// ^#: kind[[:space:]]+table[[:space:]]+ipa[[:space:]]*$
fn matchIpa(line: []const u8) bool {
    var rest = afterBlanks(line, "#: kind") orelse return false;
    rest = afterBlanks(rest, "table") orelse return false;
    if (!std.mem.startsWith(u8, rest, "ipa")) return false;
    return std.mem.trimStart(u8, rest["ipa".len..], space).len == 0;
}

/// What follows `prefix` and at least one blank at the start of `line`.
fn afterBlanks(line: []const u8, prefix: []const u8) ?[]const u8 {
    if (!std.mem.startsWith(u8, line, prefix)) return null;
    const rest = line[prefix.len..];
    const trimmed = std.mem.trimStart(u8, rest, space);
    if (trimmed.len == rest.len) return null;
    return trimmed;
}

fn startsWithAny(text: []const u8, prefixes: []const []const u8) bool {
    for (prefixes) |prefix| if (std.mem.startsWith(u8, text, prefix)) return true;
    return false;
}

/// The lines of a text file, each without its CR: Git Bash's sed and awk, which the shell script
/// runs on Windows, read a CRLF checkout's lines without it.
fn lines(text: []const u8) LineIterator {
    return .{ .inner = std.mem.splitScalar(u8, std.mem.trimEnd(u8, text, "\n"), '\n') };
}

const LineIterator = struct {
    inner: std.mem.SplitIterator(u8, .scalar),

    fn next(it: *LineIterator) ?[]const u8 {
        const line = it.inner.next() orelse return null;
        return std.mem.trimEnd(u8, line, "\r");
    }
};

/// What sh's DIR/*SUFFIX matches, in name order: the entries of a directory whose names end in
/// `suffix` and do not begin with '.', as paths; none if the directory cannot be opened.
fn glob(arena: Allocator, io: Io, dir: []const u8, suffix: []const u8) ![]const []const u8 {
    var handle = Io.Dir.cwd().openDir(io, dir, .{ .iterate = true }) catch return &.{};
    defer handle.close(io);
    var paths: std.ArrayList([]const u8) = .empty;
    var it = handle.iterate();
    while (try it.next(io)) |entry| {
        if (std.mem.startsWith(u8, entry.name, ".")) continue;
        if (!std.mem.endsWith(u8, entry.name, suffix)) continue;
        try paths.append(arena, try std.fmt.allocPrint(arena, "{s}/{s}", .{ dir, entry.name }));
    }
    std.mem.sort([]const u8, paths.items, {}, lessThan);
    return paths.items;
}

/// Whether a path is of a kind, following symbolic links as sh's -f and -d do.
fn isKind(io: Io, path: []const u8, kind: Io.File.Kind) bool {
    const stat = Io.Dir.cwd().statFile(io, path, .{}) catch return false;
    return stat.kind == kind;
}

fn read(arena: Allocator, io: Io, path: []const u8) ![]u8 {
    return Io.Dir.cwd().readFileAlloc(io, path, arena, .unlimited);
}

/// Sorts the words and leaves each once, as `sort -u` does.
fn unique(words: [][]const u8) []const []const u8 {
    std.mem.sort([]const u8, words, {}, lessThan);
    var n: usize = 0;
    for (words) |word| {
        if (n != 0 and std.mem.eql(u8, words[n - 1], word)) continue;
        words[n] = word;
        n += 1;
    }
    return words[0..n];
}

fn lessThan(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.lessThan(u8, a, b);
}

fn order(key: []const u8, item: []const u8) std.math.Order {
    return std.mem.order(u8, key, item);
}
