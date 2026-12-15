//! graft-l [ROOT] -- graft the British English syllabic lateral L into the US English models.
//!
//! Rewrites ROOT's (default .) lang/enus/data/{realise,timing,targets}.clm, which must be as
//! fitted (without L), from them and lang/engb/data's models. Run it again whenever the US models
//! are refitted.
//!
//! US English has no L of its own. This gives it one:
//!
//!   * the L segment itself is timed and shaped by the engb models' measured trees for L: each
//!     engb tree is pruned to the case "this segment is L" (sound L, class syllabic, from phoneme
//!     L), its remaining tests are translated to the US numbering (sounds and phonemes by symbol,
//!     with US a taken as the British @ of LOT, and the US flap and glottal stop as the d and t
//!     they come from; codes by name), and it is put under a new root test that sends every other
//!     sound on to the US tree;
//!
//!   * the US trees of the segments around an L read it as the x l it replaces: a segment after it
//!     sees l (snd_prev, snd_prev2, prev_snd, ph_prev), a segment before it sees x (snd_next,
//!     snd_next2, snd_next3, next_snd, ph_next), the contexts the US models were fitted on for
//!     "-Cxl"; where a test on the neighbour's class tells the class of x (vowel) or l (liquid)
//!     from L's (syllabic), an L-only branch takes x's or l's way, and tests below it on that
//!     neighbour are decided as for x or l.
//!
//! Nothing else changes: speech without an L is the same, sample for sample. The model's check
//! lines are renumbered for the leaves the graft moves, and its output lines count the new
//! entries.
//!
//! This is the Zig port of graft-l.py, which it replaces: it writes the same bytes and prints the
//! same lines on stderr. The files are read the way Python reads text (any of CR LF, CR and LF
//! ends a line; words are separated by what `str.split()` takes for white space in Latin-1) and
//! written with LF line ends on every platform. Where graft-l.py stopped with an exception, this
//! stops with exit status 1 and a message naming the same exception.

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);
    const root: []const u8 = if (args.len > 1) args[1] else ".";
    for ([_][]const u8{ "realise", "timing", "targets" }) |kind| {
        var g = try Grafter.init(arena, init.io, root, kind);
        const changed = try g.run();
        try g.fixHeader();
        const u = &g.u;
        for (u.header.items) |h| {
            if (std.mem.startsWith(u8, h, "#: note the syllabic lateral L")) break;
        } else try u.header.append(arena, note);

        var last: ?usize = null;
        for (u.items.items, 0..) |item, k| if (item == .set) {
            last = k;
        };
        const at = (last orelse fail("ValueError: max() arg is an empty sequence", .{})) + 1;
        const new_items = try arena.alloc(Item, g.newsets.count());
        for (new_items, g.newsets.keys()) |*item, name| item.* = .{ .set = name };
        try u.items.insertSlice(arena, at, new_items);

        var used: std.StringHashMapUnmanaged(void) = .empty;
        var stack: std.ArrayList(*const Node) = .empty;
        for (u.trees.values()) |t| {
            try stack.append(arena, t.root);
            while (stack.pop()) |x| {
                if (x.isLeaf()) continue;
                if (eql(x.op, "in")) try used.put(arena, x.arg, {});
                try stack.appendSlice(arena, &.{ x.yes, x.no });
            }
        }
        var dropped: usize = 0;
        var kept: usize = 0;
        for (u.items.items) |item| {
            if (item == .set and !used.contains(item.set)) {
                dropped += 1;
                continue;
            }
            u.items.items[kept] = item;
            kept += 1;
        }
        u.items.shrinkRetainingCapacity(kept);
        std.debug.print("{s}: dropped {d} sets no tree reads any more\n", .{ kind, dropped });

        try renumberChecks(u);
        try u.write(try std.fmt.allocPrint(arena, "{s}/lang/enus/data/{s}.clm", .{ root, kind }));
        std.debug.print("{s}: grafted L into {d} trees, {d} new sets\n", .{ kind, changed, g.newsets.count() });
    }
}

const note = "#: note the syllabic lateral L, which US English lacks, is grafted from the engb " ++
    "model's measured trees for L by tools/dev/graft-l.py: under a root test that sends every " ++
    "other sound on to the US tree unchanged, and with the US trees reading an L beside a " ++
    "segment as the x l it replaces";

const vowel = 1;
const liquid = 4;
const syllabic = 11;

/// The features of the segment after this one, whose L is read as x.
const next_features = [_][]const u8{ "snd_next", "snd_next2", "snd_next3", "next_snd", "ph_next" };
/// The features of the segment before this one, whose L is read as l.
const prev_features = [_][]const u8{ "snd_prev", "snd_prev2", "prev_snd", "ph_prev" };

/// A test on a neighbour's class: the class of the sound L stands for there, and the features
/// that tell whether the neighbour is L, the first one the model uses being the one asked.
const ClassOf = struct {
    proxy: i64,
    sounds: []const []const u8,
};

fn classOf(feature: []const u8) ?ClassOf {
    if (eql(feature, "cls_next")) return .{ .proxy = vowel, .sounds = &.{ "snd_next", "ph_next" } };
    if (eql(feature, "cls_prev")) return .{ .proxy = liquid, .sounds = &.{"snd_prev"} };
    return null;
}

/// US sound -> the engb sound its contexts are read as.
fn soundToGb(sym: []const u8) []const u8 {
    return if (eql(sym, "a")) "@" else sym;
}

/// US phoneme -> the engb phoneme its contexts are read as.
fn phonemeToGb(sym: []const u8) []const u8 {
    if (eql(sym, "a")) return "@";
    if (eql(sym, "F")) return "d";
    if (eql(sym, "?")) return "t";
    return sym;
}

/// The sound inventories in order, for the realise models, which name no sounds.
const us_sounds = [_][]const u8{
    "\\xA4", "A", "D", "E", "F", "G", "H", "I", "R", "S", "T", "U", "X", "Z", "a", "b", "c", "d", "e", "f",
    "g",     "i", "k", "l", "m", "n", "o", "p", "r", "s", "t", "u", "v", "w", "x", "y", "z", "?", "L",
};
const gb_sounds = [_][]const u8{
    "\\xA4", "@", "A", "D", "E", "F", "G", "H", "I", "L", "R", "S", "T", "U", "X", "Z", "a", "b", "c", "d",
    "e",     "f", "g", "i", "k", "l", "m", "n", "o", "p", "r", "s", "t", "u", "v", "w", "x", "y", "z", "?",
};

const Node = struct {
    feat: []const u8 = "",
    op: []const u8 = "",
    arg: []const u8 = "",
    yes: *Node = undefined,
    no: *Node = undefined,
    leaf: ?[]const u8 = null,

    fn isLeaf(n: *const Node) bool {
        return n.leaf != null;
    }
};

const Tree = struct {
    /// The words after `tree`: name, feature set, and for a record tree `record POOL`.
    header: []const []const u8,
    root: *Node,
    /// Whether the nodes are indented with bars.
    bars: bool,

    fn fset(t: Tree) []const u8 {
        if (t.header.len < 2) fail("IndexError: list index out of range", .{});
        return t.header[1];
    }

    fn isRecord(t: Tree) bool {
        return t.header.len >= 4 and eql(t.header[2], "record");
    }
};

const Item = union(enum) {
    raw: []const u8,
    set: []const u8,
    tree: []const u8,
    pool: []const u8,
    /// An index into `Model.uses`.
    uses: usize,
};

/// A `uses SET FEATURE KIND [VOCAB]` line.
const Use = struct {
    set: []const u8,
    feat: []const u8,
    kind: []const u8,
    vocab: ?[]const u8,
};

const Symbols = std.array_hash_map.String(i64);

const Vocab = struct {
    domain: []const u8,
    syms: Symbols,
};

const Set = struct {
    /// Null only for a set made for a feature with no vocabulary, which cannot be written.
    vocab: ?[]const u8,
    toks: []const []const u8,
};

const Rec = struct {
    name: []const u8,
    toks: []const []const u8,
};

const Pool = struct {
    kind: []const []const u8,
    recs: std.ArrayList(Rec),
};

/// Sorted and without repeats: what the script keeps in a Python set of numbers.
const IntSet = []const i64;

/// Keeps the file as a list of items; trees, sets, pools and uses are parsed in place.
const Model = struct {
    arena: Allocator,
    io: Io,
    path: []const u8,
    /// The `#:` lines.
    header: std.ArrayList([]const u8) = .empty,
    items: std.ArrayList(Item) = .empty,
    sets: std.array_hash_map.String(Set) = .empty,
    trees: std.array_hash_map.String(Tree) = .empty,
    pools: std.array_hash_map.String(Pool) = .empty,
    shapes: std.array_hash_map.String([]const []const u8) = .empty,
    vocab: std.array_hash_map.String(Vocab) = .empty,
    special: std.array_hash_map.String(Symbols) = .empty,
    uses: std.ArrayList(Use) = .empty,

    fn read(arena: Allocator, io: Io, path: []const u8) !Model {
        var m: Model = .{ .arena = arena, .io = io, .path = path };
        const lines = try readLines(arena, io, path);
        var i: usize = 0;
        while (i < lines.len and std.mem.startsWith(u8, lines[i], "#:")) : (i += 1) {
            try m.header.append(arena, lines[i]);
        }
        while (i < lines.len) : (i += 1) {
            const line = lines[i];
            const w = try words(arena, line);
            if (w.len == 0 or w[0][0] == '#') {
                try m.items.append(arena, .{ .raw = line });
            } else if (eql(w[0], "vocab")) {
                var syms: Symbols = .empty;
                for (sub(w, 3, w.len)) |t| {
                    const pair = rsplitEq(t);
                    try syms.put(arena, pair[0], pyInt(pair[1]));
                }
                try m.vocab.put(arena, index(w, 1), .{ .domain = index(w, 2), .syms = syms });
                try m.items.append(arena, .{ .raw = line });
            } else if (eql(w[0], "special")) {
                const entry = try m.special.getOrPutValue(arena, index(w, 1), .empty);
                for (sub(w, 2, w.len)) |t| {
                    const pair = rsplitEq(t);
                    try entry.value_ptr.put(arena, pair[0], pyInt(pair[1]));
                }
                try m.items.append(arena, .{ .raw = line });
            } else if (eql(w[0], "uses")) {
                try m.uses.append(arena, .{
                    .set = index(w, 1),
                    .feat = index(w, 2),
                    .kind = index(w, 3),
                    .vocab = if (w.len > 4) w[4] else null,
                });
                try m.items.append(arena, .{ .uses = m.uses.items.len - 1 });
            } else if (eql(w[0], "set")) {
                try m.sets.put(arena, index(w, 1), .{ .vocab = index(w, 2), .toks = sub(w, 3, w.len) });
                try m.items.append(arena, .{ .set = w[1] });
            } else if (eql(w[0], "shape")) {
                try m.shapes.put(arena, index(w, 1), sub(w, 2, w.len));
                try m.items.append(arena, .{ .raw = line });
            } else if (eql(w[0], "pool")) {
                const name = index(w, 1);
                var recs: std.ArrayList(Rec) = .empty;
                i += 1;
                while (true) : (i += 1) {
                    const t = try words(arena, index(lines, i));
                    if (eql(index(t, 0), "end")) break;
                    if (!eql(t[0], "rec")) fail("AssertionError: {s}", .{lines[i]});
                    try recs.append(arena, .{ .name = index(t, 1), .toks = sub(t, 2, t.len) });
                }
                try m.pools.put(arena, name, .{ .kind = sub(w, 2, w.len), .recs = recs });
                try m.items.append(arena, .{ .pool = name });
            } else if (eql(w[0], "tree")) {
                var body: std.ArrayList([]const []const u8) = .empty;
                var bars = false;
                i += 1;
                while (!eql(strip(index(lines, i)), "end")) : (i += 1) {
                    if (std.mem.startsWith(u8, lines[i], "    ")) bars = true;
                    try body.append(arena, try nodeTokens(arena, lines[i]));
                }
                var pos: usize = 0;
                const root = try build(arena, body.items, &pos);
                if (pos != body.items.len)
                    fail("AssertionError: ({s}, {d}, {d})", .{ try reprList(arena, w), pos, body.items.len });
                try m.trees.put(arena, index(w, 1), .{ .header = w[1..], .root = root, .bars = bars });
                try m.items.append(arena, .{ .tree = w[1] });
            } else if (eql(w[0], "table") or eql(w[0], "form")) {
                try m.items.append(arena, .{ .raw = line });
                i += 1;
                while (!eql(strip(index(lines, i)), "end")) : (i += 1) {
                    try m.items.append(arena, .{ .raw = lines[i] });
                }
                try m.items.append(arena, .{ .raw = lines[i] });
            } else {
                try m.items.append(arena, .{ .raw = line });
            }
        }
        return m;
    }

    /// The words of a node line, without the bars that indent it.
    fn nodeTokens(arena: Allocator, line: []const u8) ![]const []const u8 {
        var t = try words(arena, line);
        while (t.len != 0 and t[0][0] == '|' and isDigits(t[0][1..], t[0].len == 1)) t = t[1..];
        return t;
    }

    fn build(arena: Allocator, toks: []const []const []const u8, pos: *usize) !*Node {
        const t = index(toks, pos.*);
        pos.* += 1;
        const n = try arena.create(Node);
        if (eql(index(t, 0), "=")) {
            n.* = .{ .leaf = index(t, 1) };
            return n;
        }
        if (!eql(t[0], "?")) fail("AssertionError: {s}", .{try reprList(arena, t)});
        n.* = .{ .feat = index(t, 1), .op = index(t, 2), .arg = index(t, 3) };
        n.yes = try build(arena, toks, pos);
        n.no = try build(arena, toks, pos);
        return n;
    }

    // ---- lookups ------------------------------------------------------------------------------

    fn featVocab(m: *const Model, fset: []const u8, feat: []const u8) ?Use {
        for (m.uses.items) |u| {
            if (eql(u.set, fset) and eql(u.feat, feat)) return u;
        }
        return null;
    }

    /// Token of a vocabulary -> number.
    fn num(m: *const Model, vocab: ?[]const u8, tok: []const u8) i64 {
        if (vocab) |v| {
            if (m.vocab.get(v)) |voc| if (voc.syms.get(tok)) |n| return n;
            if (m.special.get(v)) |sp| if (sp.get(tok)) |n| return n;
        }
        return pyInt(tok);
    }

    fn sym(m: *const Model, vocab: ?[]const u8, n: i64) ?[]const u8 {
        const voc = m.vocab.get(vocab orelse return null) orelse return null;
        var it = voc.syms.iterator();
        while (it.next()) |e| if (e.value_ptr.* == n) return e.key_ptr.*;
        return null;
    }

    /// `M.vocab[voc][1]`: the symbols of a vocabulary the model must have.
    fn symbols(m: *const Model, vocab: ?[]const u8) Symbols {
        const v = vocab orelse fail("KeyError: None", .{});
        const voc = m.vocab.get(v) orelse fail("KeyError: '{s}'", .{v});
        return voc.syms;
    }

    /// `M.vocab[voc][1][sym]`.
    fn symbol(m: *const Model, vocab: ?[]const u8, s: []const u8) i64 {
        return m.symbols(vocab).get(s) orelse fail("KeyError: '{s}'", .{s});
    }

    fn set(m: *const Model, name: []const u8) Set {
        return m.sets.get(name) orelse fail("KeyError: '{s}'", .{name});
    }

    /// The numbers a test `op arg` of a feature of vocabulary `vocab` answers yes for.
    fn members(m: *const Model, vocab: ?[]const u8, op: []const u8, arg: []const u8) !IntSet {
        if (eql(op, "is")) return m.arena.dupe(i64, &.{m.num(vocab, arg)});
        const s = m.set(arg);
        const nums = try m.arena.alloc(i64, s.toks.len);
        for (nums, s.toks) |*n, t| n.* = m.num(vocab, t);
        return normalize(nums);
    }

    // ---- writing ------------------------------------------------------------------------------

    fn write(m: *const Model, path: []const u8) !void {
        const arena = m.arena;
        var out: std.ArrayList(u8) = .empty;
        var nlines: usize = 0;
        for (m.header.items) |h| {
            try out.appendSlice(arena, h);
            try out.append(arena, '\n');
            nlines += 1;
        }
        var stack: std.ArrayList(struct { *const Node, usize }) = .empty;
        for (m.items.items) |item| {
            switch (item) {
                .raw => |v| try out.appendSlice(arena, v),
                .uses => |v| {
                    const u = m.uses.items[v];
                    try out.print(arena, "uses {s} {s} {s}", .{ u.set, u.feat, u.kind });
                    if (u.vocab) |voc| try out.print(arena, " {s}", .{voc});
                },
                .set => |v| {
                    const s = m.sets.get(v).?;
                    const voc = s.vocab orelse
                        fail("TypeError: sequence item 2: expected str instance, NoneType found", .{});
                    try out.print(arena, "set {s} {s}", .{ v, voc });
                    for (s.toks) |t| try out.print(arena, " {s}", .{t});
                },
                .pool => |v| {
                    const p = m.pools.get(v).?;
                    try out.print(arena, "pool {s}", .{v});
                    for (p.kind) |t| try out.print(arena, " {s}", .{t});
                    for (p.recs.items) |r| {
                        try out.print(arena, "\n    rec {s}", .{r.name});
                        for (r.toks) |t| try out.print(arena, " {s}", .{t});
                        nlines += 1;
                    }
                    try out.appendSlice(arena, "\nend");
                    nlines += 1;
                },
                .tree => |v| {
                    const t = m.trees.get(v).?;
                    try out.appendSlice(arena, "tree");
                    for (t.header) |h| try out.print(arena, " {s}", .{h});
                    try stack.append(arena, .{ t.root, 0 });
                    while (stack.pop()) |e| {
                        const n, const d = e;
                        try out.append(arena, '\n');
                        if (t.bars) {
                            try out.appendSlice(arena, "    ");
                            for (0..d) |_| try out.appendSlice(arena, "| ");
                        }
                        if (n.leaf) |leaf| {
                            try out.print(arena, "= {s}", .{leaf});
                        } else {
                            try out.print(arena, "? {s} {s} {s}", .{ n.feat, n.op, n.arg });
                            try stack.append(arena, .{ n.no, d + 1 });
                            try stack.append(arena, .{ n.yes, d + 1 });
                        }
                        nlines += 1;
                    }
                    try out.appendSlice(arena, "\nend");
                    nlines += 1;
                },
            }
            try out.append(arena, '\n');
            nlines += 1;
        }
        // "\n".join(lines) + "\n" of no lines at all.
        if (nlines == 0) try out.append(arena, '\n');
        Io.Dir.cwd().writeFile(m.io, .{ .sub_path = path, .data = out.items }) catch |err|
            failOs(path, err);
    }
};

fn leaves(arena: Allocator, n: *const Node) ![]const *const Node {
    var out: std.ArrayList(*const Node) = .empty;
    var stack: std.ArrayList(*const Node) = .empty;
    try stack.append(arena, n);
    while (stack.pop()) |x| {
        if (x.isLeaf()) {
            try out.append(arena, x);
        } else {
            try stack.appendSlice(arena, &.{ x.no, x.yes });
        }
    }
    return out.items;
}

fn countLeaves(arena: Allocator, n: *const Node) !usize {
    return (try leaves(arena, n)).len;
}

/// Column -> name -> number, from a language's codes.tsv and codes-core.tsv.
const Codes = std.array_hash_map.String(Symbols);

fn readCodes(arena: Allocator, io: Io, root: []const u8, tag: []const u8) !Codes {
    var codes: Codes = .empty;
    for ([_][]const u8{ "codes.tsv", "codes-core.tsv" }) |name| {
        const p = try std.fmt.allocPrint(arena, "{s}/lang/{s}/data/{s}", .{ root, tag, name });
        Io.Dir.cwd().access(io, p, .{}) catch continue;
        for (try readLines(arena, io, p)) |line| {
            if (!std.unicode.utf8ValidateSlice(line)) fail("UnicodeDecodeError: {s} is not UTF-8", .{p});
            if (std.mem.startsWith(u8, line, "#") or isBlankUnicode(line)) continue;
            var fields = std.mem.splitScalar(u8, line, '\t');
            const col = fields.first();
            const nm = fields.next() orelse fail("ValueError: not enough values to unpack (expected 3, got 1)", .{});
            const n = fields.next() orelse fail("ValueError: not enough values to unpack (expected 3, got 2)", .{});
            const entry = try codes.getOrPutValue(arena, col, .empty);
            try entry.value_ptr.put(arena, nm, pyInt(stripUnicode(n)));
        }
    }
    return codes;
}

/// What a vocabulary's numbers stand for.
const Domain = union(enum) {
    none,
    sound,
    phoneme,
    /// The codes of a column of codes.tsv, the feature's own if none is named.
    code: ?[]const u8,
};

/// Which of the features a test on a neighbour's class asks are known to be L, or known not to be.
const Facts = [3]Fact;
const Fact = enum { unknown, l, not_l };

fn factSlot(feature: []const u8) ?usize {
    if (eql(feature, "snd_next")) return 0;
    if (eql(feature, "ph_next")) return 1;
    if (eql(feature, "snd_prev")) return 2;
    return null;
}

fn factOf(facts: Facts, feature: []const u8) Fact {
    return facts[factSlot(feature) orelse return .unknown];
}

fn withFact(facts: Facts, feature: []const u8, fact: Fact) Facts {
    var f = facts;
    f[factSlot(feature).?] = fact;
    return f;
}

/// What the engb tree is pruned to: the values of the features of "this segment is L".
const Known = struct {
    const names = [_][]const u8{ "snd", "ph", "of", "cls" };
    values: [names.len]?i64 = @splat(null),

    fn get(k: Known, feature: []const u8) ?i64 {
        for (names, k.values) |name, v| if (eql(name, feature)) return v;
        return null;
    }
};

const Grafter = struct {
    arena: Allocator,
    kind: []const u8,
    u: Model,
    g: Model,
    ucodes: Codes,
    gcodes: Codes,
    newsets: std.array_hash_map.String(void) = .empty,
    /// The vocabulary and members of every set -> its name.
    setcontent: std.StringHashMapUnmanaged([]const u8) = .empty,
    nset: usize = 0,

    fn init(arena: Allocator, io: Io, root: []const u8, kind: []const u8) !Grafter {
        var g: Grafter = .{
            .arena = arena,
            .kind = kind,
            .u = try .read(arena, io, try std.fmt.allocPrint(arena, "{s}/lang/enus/data/{s}.clm", .{ root, kind })),
            .g = try .read(arena, io, try std.fmt.allocPrint(arena, "{s}/lang/engb/data/{s}.clm", .{ root, kind })),
            .ucodes = try readCodes(arena, io, root, "enus"),
            .gcodes = try readCodes(arena, io, root, "engb"),
        };
        for (g.u.sets.keys(), g.u.sets.values()) |name, s| {
            const nums = try arena.alloc(i64, s.toks.len);
            for (nums, s.toks) |*n, t| n.* = g.u.num(s.vocab, t);
            try g.setcontent.put(arena, try setKey(arena, s.vocab, try normalize(nums)), name);
        }
        try g.addLToVocab();
        return g;
    }

    // ---- the vocabularies ---------------------------------------------------------------------

    fn addLToVocab(g: *Grafter) !void {
        for ([_][]const u8{ "sound", "phoneme" }) |voc| {
            const v = g.u.vocab.getPtr(voc) orelse continue;
            if (v.syms.contains("L")) fail("AssertionError: already grafted", .{});
            var top: ?i64 = null;
            for (v.syms.values()) |n| top = if (top) |t| @max(t, n) else n;
            const n = (top orelse fail("ValueError: max() arg is an empty sequence", .{})) + 1;
            try v.syms.put(g.arena, "L", n);
            for (g.u.items.items) |*item| if (item.* == .raw) {
                const w = try words(g.arena, item.raw);
                if (w.len >= 3 and eql(w[0], "vocab") and eql(w[1], voc) and eql(w[2], v.domain)) {
                    item.raw = try std.fmt.allocPrint(g.arena, "{s} L={d}", .{ item.raw, n });
                    break;
                }
            };
        }
    }

    /// The domain of a vocabulary of the US model.
    fn domain(g: *const Grafter, vocab: ?[]const u8) Domain {
        const voc = vocab orelse return .none;
        if (eql(voc, "sound")) return .sound;
        if (eql(voc, "phoneme")) return .phoneme;
        const dom = (g.u.vocab.get(voc) orelse return .none).domain;
        if (!std.mem.startsWith(u8, dom, "code")) return .none;
        const colon = std.mem.findScalar(u8, dom, ':') orelse return .{ .code = null };
        return .{ .code = dom[colon + 1 ..] };
    }

    /// Whether the US model writes the members of its sets of this vocabulary as numbers.
    fn numericStyle(g: *const Grafter, vocab: ?[]const u8) bool {
        const voc = vocab orelse return true;
        for (g.u.sets.values()) |s| {
            if (s.vocab == null or !eql(s.vocab.?, voc) or s.toks.len == 0) continue;
            for (s.toks) |t| {
                const digits = if (t[0] == '-') t[1..] else t;
                if (!isDigits(digits, false)) return false;
            }
            return true;
        }
        return true;
    }

    fn tok(g: *const Grafter, vocab: ?[]const u8, n: i64) ![]const u8 {
        if (!g.numericStyle(vocab)) {
            if (g.u.sym(vocab, n)) |s| return s;
            if (g.u.special.get(vocab.?)) |sp| {
                var it = sp.iterator();
                while (it.next()) |e| if (e.value_ptr.* == n) return e.key_ptr.*;
            }
        }
        return std.fmt.allocPrint(g.arena, "{d}", .{n});
    }

    fn setName(g: *Grafter, vocab: ?[]const u8, nums: IntSet) ![]const u8 {
        const key = try setKey(g.arena, vocab, nums);
        if (g.setcontent.get(key)) |name| return name;
        const name = try std.fmt.allocPrint(g.arena, "sL{d}", .{g.nset});
        g.nset += 1;
        const toks = try g.arena.alloc([]const u8, nums.len);
        for (toks, nums) |*t, n| t.* = try g.tok(vocab, n);
        try g.u.sets.put(g.arena, name, .{ .vocab = vocab, .toks = toks });
        try g.newsets.put(g.arena, name, {});
        try g.setcontent.put(g.arena, key, name);
        return name;
    }

    // ---- US numbers -> engb numbers -----------------------------------------------------------

    fn codeColumn(feat: []const u8, column: ?[]const u8) []const u8 {
        const col = if (column != null and column.?.len != 0) column.? else feat;
        return if (eql(col, "w_accent_prev")) "w_accent" else col;
    }

    fn universe(g: *const Grafter, feat: []const u8, vocab: ?[]const u8) !IntSet {
        var all: std.ArrayList(i64) = .empty;
        if (vocab) |v| if (g.u.special.get(v)) |sp| try all.appendSlice(g.arena, sp.values());
        switch (g.domain(vocab)) {
            .sound, .phoneme => try all.appendSlice(g.arena, g.u.symbols(vocab).values()),
            .code => |column| if (g.ucodes.get(codeColumn(feat, column))) |c|
                try all.appendSlice(g.arena, c.values()),
            .none => unreachable,
        }
        return normalize(all.items);
    }

    /// The engb number a US value is read as, or null.
    fn toGb(g: *const Grafter, feat: []const u8, uvoc: ?[]const u8, gvoc: ?[]const u8, u: i64) ?i64 {
        if (uvoc) |v| if (g.u.special.get(v)) |sp| {
            var it = sp.iterator();
            while (it.next()) |e| if (e.value_ptr.* == u) {
                const gsp = g.g.special.get(gvoc orelse return u) orelse return u;
                return gsp.get(e.key_ptr.*) orelse u;
            };
        };
        const dom = g.domain(uvoc);
        switch (dom) {
            .sound, .phoneme => {
                const s = g.u.sym(uvoc, u);
                const gsyms = g.g.symbols(gvoc);
                const x = s orelse return null;
                return gsyms.get(if (dom == .sound) soundToGb(x) else phonemeToGb(x));
            },
            .code => |column| {
                const col = codeColumn(feat, column);
                const uc = g.ucodes.get(col) orelse return null;
                var it = uc.iterator();
                const name = while (it.next()) |e| {
                    if (e.value_ptr.* == u) break e.key_ptr.*;
                } else return null;
                return (g.gcodes.get(col) orelse return null).get(name);
            },
            .none => unreachable,
        }
    }

    // ---- the engb tree for L, in US numbers ---------------------------------------------------

    fn specGb(
        g: *Grafter,
        n: *const Node,
        gset: []const u8,
        uset: []const u8,
        known: Known,
        pool_map: ?*PoolMapper,
    ) !*Node {
        if (n.leaf) |leaf| return g.newLeaf(if (pool_map) |pm| try pm.map(leaf) else leaf);
        const f = n.feat;
        if (known.get(f)) |v| {
            const voc = (g.g.featVocab(gset, f) orelse unpackNone()).vocab;
            const yes = if (eql(n.op, "is"))
                g.g.num(voc, n.arg) == v
            else if (eql(n.op, "in"))
                contains(try g.g.members(voc, "in", n.arg), v)
            else
                v < pyInt(n.arg);
            return g.specGb(if (yes) n.yes else n.no, gset, uset, known, pool_map);
        }
        const gfv = g.g.featVocab(gset, f) orelse unpackNone();
        const gvoc = gfv.vocab;
        if (g.u.featVocab(uset, f) == null) {
            if (gvoc) |v| if (!g.u.vocab.contains(v)) try g.copyVocab(v);
            try g.u.uses.append(g.arena, .{ .set = uset, .feat = f, .kind = gfv.kind, .vocab = gvoc });
            const last = g.lastUsesIndex(uset) orelse
                fail("TypeError: unsupported operand type(s) for +: 'NoneType' and 'int'", .{});
            try g.u.items.insert(g.arena, last + 1, .{ .uses = g.u.uses.items.len - 1 });
            std.debug.print("  {s}: declared {s} ({s} {s}) for set {s}\n", .{ g.kind, f, gfv.kind, gvoc orelse "None", uset });
        }
        const uvoc = g.u.featVocab(uset, f).?.vocab;
        if (eql(n.op, "<")) {
            const yes = try g.specGb(n.yes, gset, uset, known, pool_map);
            const no = try g.specGb(n.no, gset, uset, known, pool_map);
            return g.newTest(f, "<", n.arg, yes, no);
        }
        const gmem = try g.g.members(gvoc, if (eql(n.op, "is")) "is" else "in", n.arg);
        const umem: IntSet = switch (g.domain(uvoc)) {
            // The same numbers in both.
            .none => gmem,
            else => umem: {
                var list: std.ArrayList(i64) = .empty;
                for (try g.universe(f, uvoc)) |u| {
                    if (g.toGb(f, uvoc, gvoc, u)) |x| if (contains(gmem, x)) try list.append(g.arena, u);
                }
                break :umem list.items;
            },
        };
        if (umem.len == 0) return g.specGb(n.no, gset, uset, known, pool_map);
        var op: []const u8 = "in";
        var arg: []const u8 = undefined;
        if (umem.len == 1 and eql(n.op, "is")) {
            op = "is";
            arg = try g.tok(uvoc, umem[0]);
        } else {
            arg = try g.setName(uvoc, umem);
        }
        const yes = try g.specGb(n.yes, gset, uset, known, pool_map);
        const no = try g.specGb(n.no, gset, uset, known, pool_map);
        return g.newTest(f, op, arg, yes, no);
    }

    /// Declare an engb vocabulary the US model lacks (one of the schema's, the same in both).
    fn copyVocab(g: *Grafter, voc: []const u8) !void {
        const arena = g.arena;
        const gv = g.g.vocab.get(voc) orelse fail("KeyError: '{s}'", .{voc});
        var lines: std.ArrayList(Item) = .empty;
        try lines.append(arena, .{ .raw = try symbolLine(arena, "vocab", voc, gv.domain, gv.syms) });
        try g.u.vocab.put(arena, voc, .{ .domain = gv.domain, .syms = try gv.syms.clone(arena) });
        if (g.g.special.get(voc)) |sp| {
            try g.u.special.put(arena, voc, try sp.clone(arena));
            try lines.append(arena, .{ .raw = try symbolLine(arena, "special", voc, null, sp) });
        }
        var last: ?usize = null;
        for (g.u.items.items, 0..) |item, k| if (item == .raw and
            (std.mem.startsWith(u8, item.raw, "vocab ") or std.mem.startsWith(u8, item.raw, "special ")))
        {
            last = k;
        };
        const at = (last orelse fail("ValueError: max() arg is an empty sequence", .{})) + 1;
        try g.u.items.insertSlice(arena, at, lines.items);
        std.debug.print("  {s}: declared vocabulary {s}\n", .{ g.kind, voc });
    }

    fn lastUsesIndex(g: *const Grafter, uset: []const u8) ?usize {
        var last: ?usize = null;
        for (g.u.items.items, 0..) |item, k| {
            if (item == .uses and eql(g.u.uses.items[item.uses].set, uset)) last = k;
        }
        return last;
    }

    // ---- the US tree, with L read as x after a segment and l before it ------------------------

    fn us(g: *Grafter, n: *const Node, uset: []const u8, facts: Facts) !*Node {
        if (n.leaf) |leaf| return g.newLeaf(leaf);
        const f = n.feat;
        const next = containsWord(&next_features, f);
        if (next or containsWord(&prev_features, f)) {
            const voc = (g.u.featVocab(uset, f) orelse unpackNone()).vocab;
            const p = g.u.num(voc, if (next) "x" else "l");
            const l = g.u.symbol(voc, "L");
            const mem = try g.u.members(voc, n.op, n.arg);
            const fact = factOf(facts, f);
            if (fact == .l) return g.us(if (contains(mem, p)) n.yes else n.no, uset, facts);
            var op = n.op;
            var arg = n.arg;
            if (contains(mem, p) and fact != .not_l) {
                op = "in";
                arg = try g.setName(voc, try normalize(try std.mem.concat(g.arena, i64, &.{ mem, &.{l} })));
            }
            const yes = try g.us(n.yes, uset, facts);
            const no = try g.us(n.no, uset, facts);
            return g.newTest(f, op, arg, yes, no);
        }
        if (classOf(f)) |c| if (eql(n.op, "is") or eql(n.op, "in")) {
            const sf: ?[]const u8 = for (c.sounds) |s| {
                if (g.u.featVocab(uset, s) != null) break s;
            } else null;
            const voc = (g.u.featVocab(uset, f) orelse unpackNone()).vocab;
            const mem = try g.u.members(voc, n.op, n.arg);
            if (sf) |s| {
                const fact = factOf(facts, s);
                if (fact == .l) return g.us(if (contains(mem, c.proxy)) n.yes else n.no, uset, facts);
                if (fact != .not_l and contains(mem, c.proxy) != contains(mem, syllabic)) {
                    const svoc = g.u.featVocab(uset, s).?.vocab;
                    const l = g.u.symbol(svoc, "L");
                    const yes_l = try g.us(if (contains(mem, c.proxy)) n.yes else n.no, uset, withFact(facts, s, .l));
                    const not_l = withFact(facts, s, .not_l);
                    const l_tok = try g.tok(svoc, l);
                    const yes = try g.us(n.yes, uset, not_l);
                    const no = try g.us(n.no, uset, not_l);
                    return g.newTest(s, "is", l_tok, yes_l, try g.newTest(f, n.op, n.arg, yes, no));
                }
            }
        };
        const yes = try g.us(n.yes, uset, facts);
        const no = try g.us(n.no, uset, facts);
        return g.newTest(f, n.op, n.arg, yes, no);
    }

    fn newLeaf(g: *Grafter, leaf: []const u8) !*Node {
        const n = try g.arena.create(Node);
        n.* = .{ .leaf = leaf };
        return n;
    }

    fn newTest(g: *Grafter, feat: []const u8, op: []const u8, arg: []const u8, yes: *Node, no: *Node) !*Node {
        const n = try g.arena.create(Node);
        n.* = .{ .feat = feat, .op = op, .arg = arg, .yes = yes, .no = no };
        return n;
    }

    // ---- the graft ----------------------------------------------------------------------------

    /// Returns how many trees were grafted.
    fn run(g: *Grafter) !usize {
        const cur = if (eql(g.kind, "realise")) "ph" else "snd";
        var allnot: ?struct { vocab: ?[]const u8, name: []const u8 } = null;
        var changed: usize = 0;
        for (g.u.trees.keys(), g.u.trees.values()) |name, *ut| {
            const uset = ut.fset();
            var root = try g.us(ut.root, uset, @splat(.unknown));
            const gt_ = g.g.trees.get(name);
            // The nucleus trees are asked at a vowel head, which an L syllable has none of, and a
            // constant is the same for every segment.
            if (gt_ != null and g.u.featVocab(uset, cur) != null and
                !std.mem.startsWith(u8, name, "nucleus") and !ut.root.isLeaf())
            {
                const gt = gt_.?;
                const gset = gt.fset();
                var known: Known = .{};
                for (Known.names[0..3], known.values[0..3]) |f, *v| {
                    if (g.g.featVocab(gset, f)) |fv| v.* = g.g.num(fv.vocab, "L");
                }
                if (g.g.featVocab(gset, "cls") != null) known.values[3] = syllabic;
                var mapper: PoolMapper = undefined;
                const pool_map = if (try mapper.init(g, gt)) &mapper else null;
                const gl = try g.specGb(gt.root, gset, uset, known, pool_map);
                const voc = g.u.featVocab(uset, cur).?.vocab;
                if (allnot == null or !eqlOptional(allnot.?.vocab, voc)) {
                    const syms = g.u.symbols(voc);
                    const l = syms.get("L") orelse fail("KeyError: 'L'", .{});
                    var others: std.ArrayList(i64) = .empty;
                    for (syms.values()) |x| if (x != l) try others.append(g.arena, x);
                    allnot = .{ .vocab = voc, .name = try g.setName(voc, try normalize(others.items)) };
                }
                root = try g.newTest(cur, "in", allnot.?.name, root, gl);
                changed += 1;
            }
            ut.root = root;
        }
        return changed;
    }

    fn fixHeader(g: *Grafter) !void {
        for (g.u.header.items) |*h| {
            const m = matchOutput(h.*) orelse continue;
            const t = g.u.trees.get(m.name) orelse continue;
            const lv = try leaves(g.arena, t.root);
            var n = lv.len;
            if (t.isRecord()) {
                var distinct: std.StringHashMapUnmanaged(void) = .empty;
                for (lv) |x| try distinct.put(g.arena, x.leaf.?, {});
                n += distinct.count();
            }
            h.* = try std.fmt.allocPrint(g.arena, "#: output {s} class=tree {s}entries={d}{s}", .{ m.name, m.middle, n, m.rest });
        }
    }
};

/// Maps the record names of an engb tree's pool to those of the US pool of the same name, adding
/// to the US pool (and its shapes) what it lacks.
const PoolMapper = struct {
    g: *Grafter,
    /// The engb records, by name.
    gpool: std.StringHashMapUnmanaged([]const []const u8),
    upool: *Pool,
    /// The US records, by content.
    content: std.StringHashMapUnmanaged([]const u8),
    names: std.StringHashMapUnmanaged(void),
    shaped: bool,

    /// Returns false for a tree that is not a record tree.
    fn init(pm: *PoolMapper, g: *Grafter, gtree: Tree) !bool {
        if (!gtree.isRecord()) return false;
        const pname = gtree.header[3];
        pm.* = .{
            .g = g,
            .gpool = .empty,
            .upool = g.u.pools.getPtr(pname) orelse fail("KeyError: '{s}'", .{pname}),
            .content = .empty,
            .names = .empty,
            .shaped = false,
        };
        const gp = g.g.pools.get(pname) orelse fail("KeyError: '{s}'", .{pname});
        for (gp.recs.items) |r| try pm.gpool.put(g.arena, r.name, r.toks);
        for (pm.upool.recs.items) |r| try pm.content.put(g.arena, try join(g.arena, r.toks), r.name);
        for (pm.upool.recs.items) |r| try pm.names.put(g.arena, r.name, {});
        pm.shaped = pm.upool.kind.len != 0 and eql(pm.upool.kind[0], "shaped");
        return true;
    }

    fn shapeOf(pm: *PoolMapper, gname: []const u8) ![]const u8 {
        const g = pm.g;
        const forms = g.g.shapes.get(gname) orelse fail("KeyError: '{s}'", .{gname});
        for (g.u.shapes.keys(), g.u.shapes.values()) |un, uf| {
            if (eqlWords(uf, forms)) return un;
        }
        const un = try std.mem.concat(g.arena, u8, &.{ "gL", gname });
        try g.u.shapes.put(g.arena, un, forms);
        var last: ?usize = null;
        for (g.u.items.items, 0..) |item, k| {
            if (item == .raw and std.mem.startsWith(u8, item.raw, "shape ")) last = k;
        }
        const line = try std.mem.join(g.arena, " ", try std.mem.concat(g.arena, []const u8, &.{ &.{ "shape", un }, forms }));
        try g.u.items.insert(g.arena, (last orelse fail("ValueError: max() arg is an empty sequence", .{})) + 1, .{ .raw = line });
        return un;
    }

    fn map(pm: *PoolMapper, gname: []const u8) ![]const u8 {
        const g = pm.g;
        const toks = try g.arena.dupe([]const u8, pm.gpool.get(gname) orelse fail("KeyError: '{s}'", .{gname}));
        if (pm.shaped) {
            toks[0] = try pm.shapeOf(index(toks, 0));
        } else if (eql(g.kind, "realise")) {
            // A count, then (sound, of, onset) triples.
            const count = pyInt(index(toks, 0));
            var k: i64 = 0;
            while (k < count) : (k += 1) {
                const at: usize = @intCast(1 + 3 * k);
                const s = pyInt(index(toks, at));
                const named = if (g.g.vocab.contains("sound")) g.g.sym("sound", s) else null;
                const gs = if (named != null and named.?.len != 0) named.? else gb_sounds[pyIndex(gb_sounds.len, s)];
                const u = for (us_sounds, 0..) |x, j| {
                    if (eql(x, gs)) break j;
                } else fail("ValueError: '{s}' is not in list", .{gs});
                toks[at] = try std.fmt.allocPrint(g.arena, "{d}", .{u});
            }
        }
        const key = try join(g.arena, toks);
        if (pm.content.get(key)) |name| return name;
        var un = try std.mem.concat(g.arena, u8, &.{ "gL", gname });
        while (pm.names.contains(un)) un = try std.mem.concat(g.arena, u8, &.{ un, "x" });
        try pm.names.put(g.arena, un, {});
        try pm.upool.recs.append(g.arena, .{ .name = un, .toks = toks });
        try pm.content.put(g.arena, key, un);
        return un;
    }
};

/// Check lines name the entry their answer comes from, the pre-order rank of its leaf (features a
/// check leaves out read as 0); the graft moves leaves, so each entry is worked out again.
fn renumberChecks(m: *Model) !void {
    const arena = m.arena;
    for (m.items.items) |*item| {
        if (item.* != .raw or !std.mem.startsWith(u8, item.raw, "check ")) continue;
        const line = item.raw;
        const w = try words(arena, line);
        const t = m.trees.get(index(w, 1)) orelse continue;
        if (w[w.len - 1][0] != '@') continue;
        const arrow = for (w, 0..) |x, k| {
            if (eql(x, "->")) break k;
        } else fail("ValueError: '->' is not in list", .{});
        var feats: std.StringHashMapUnmanaged(i64) = .empty;
        for (sub(w, 2, arrow)) |tok| {
            const eq = std.mem.findScalar(u8, tok, '=') orelse
                fail("ValueError: not enough values to unpack (expected 2, got 1)", .{});
            const f = tok[0..eq];
            const v = tok[eq + 1 ..];
            const kv = m.featVocab(t.fset(), f);
            const vocab = if (kv) |x| x.vocab else null;
            try feats.put(arena, f, if (vocab != null and vocab.?.len != 0) m.num(vocab, v) else pyInt(v));
        }
        var n: *const Node = t.root;
        var r: usize = 0;
        while (!n.isLeaf()) {
            const voc = (m.featVocab(t.fset(), n.feat) orelse
                fail("TypeError: 'NoneType' object is not subscriptable", .{})).vocab;
            const v = feats.get(n.feat) orelse 0;
            const yes = if (eql(n.op, "in"))
                contains(try m.members(voc, "in", n.arg), v)
            else if (eql(n.op, "is"))
                v == m.num(voc, n.arg)
            else
                v < pyInt(n.arg);
            if (yes) {
                n = n.yes;
            } else {
                r += try countLeaves(arena, n.yes);
                n = n.no;
            }
        }
        if (!eql(n.leaf.?, index(w, arrow + 1))) fail("AssertionError: {s}", .{line});
        item.raw = try std.fmt.allocPrint(arena, "{s} @{d}", .{ try std.mem.join(arena, " ", w[0 .. w.len - 1]), r });
    }
}

/// The parts of `#: output NAME class=tree MIDDLEentries=N REST`.
const Output = struct {
    name: []const u8,
    middle: []const u8,
    rest: []const u8,
};

/// What `re.match(r"#: output (\S+) class=tree (.*)entries=(\d+)(.*)", h)` matches.
fn matchOutput(h: []const u8) ?Output {
    const prefix = "#: output ";
    if (!std.mem.startsWith(u8, h, prefix)) return null;
    var end = prefix.len;
    while (end < h.len and !isSpace(h[end])) end += 1;
    if (end == prefix.len) return null;
    const name = h[prefix.len..end];
    const after = h[end..];
    if (!std.mem.startsWith(u8, after, " class=tree ")) return null;
    const tail = after[" class=tree ".len..];
    // The greedy (.*) takes the last "entries=" that digits follow.
    var j = tail.len;
    while (j > 0) {
        j -= 1;
        const s = tail[j..];
        if (!std.mem.startsWith(u8, s, "entries=")) continue;
        const digits = s["entries=".len..];
        var d: usize = 0;
        while (d < digits.len and std.ascii.isDigit(digits[d])) d += 1;
        if (d == 0) continue;
        return .{ .name = name, .middle = tail[0..j], .rest = digits[d..] };
    }
    return null;
}

// ---- Python's text handling ---------------------------------------------------------------------

/// The lines of a text file as Python reads it: CR LF, CR and LF each end a line, and the empty
/// piece after a final line end is no line.
fn readLines(arena: Allocator, io: Io, path: []const u8) ![]const []const u8 {
    const bytes = Io.Dir.cwd().readFileAlloc(io, path, arena, .unlimited) catch |err|
        failOs(path, err);
    var text: std.ArrayList(u8) = try .initCapacity(arena, bytes.len);
    var k: usize = 0;
    while (k < bytes.len) : (k += 1) {
        if (bytes[k] == '\r') {
            text.appendAssumeCapacity('\n');
            if (k + 1 < bytes.len and bytes[k + 1] == '\n') k += 1;
        } else {
            text.appendAssumeCapacity(bytes[k]);
        }
    }
    var lines: std.ArrayList([]const u8) = .empty;
    var it = std.mem.splitScalar(u8, text.items, '\n');
    while (it.next()) |line| try lines.append(arena, line);
    if (lines.items.len != 0 and lines.items[lines.items.len - 1].len == 0) _ = lines.pop();
    return lines.items;
}

/// What `str.isspace()` is true of, for a Latin-1 character.
fn isSpace(c: u8) bool {
    return switch (c) {
        '\t', '\n', 0x0b, 0x0c, '\r', 0x1c...0x1f, ' ', 0x85, 0xa0 => true,
        else => false,
    };
}

/// `line.split()`.
fn words(arena: Allocator, line: []const u8) ![]const []const u8 {
    var out: std.ArrayList([]const u8) = .empty;
    var k: usize = 0;
    while (k < line.len) {
        while (k < line.len and isSpace(line[k])) k += 1;
        const start = k;
        while (k < line.len and !isSpace(line[k])) k += 1;
        if (k > start) try out.append(arena, line[start..k]);
    }
    return out.items;
}

/// `line.strip()`.
fn strip(line: []const u8) []const u8 {
    var a: usize = 0;
    var b = line.len;
    while (a < b and isSpace(line[a])) a += 1;
    while (b > a and isSpace(line[b - 1])) b -= 1;
    return line[a..b];
}

/// What `str.isspace()` is true of, for a code point.
fn isSpaceUnicode(c: u21) bool {
    return switch (c) {
        '\t', '\n', 0x0b, 0x0c, '\r', 0x1c...0x1f, ' ', 0x85, 0xa0, 0x1680, 0x2000...0x200a => true,
        0x2028, 0x2029, 0x202f, 0x205f, 0x3000 => true,
        else => false,
    };
}

/// `not s.strip()`, for UTF-8 text.
fn isBlankUnicode(s: []const u8) bool {
    var it = std.unicode.Utf8View.initUnchecked(s).iterator();
    while (it.nextCodepoint()) |c| if (!isSpaceUnicode(c)) return false;
    return true;
}

/// `s.strip()`, for UTF-8 text.
fn stripUnicode(s: []const u8) []const u8 {
    var it = std.unicode.Utf8View.initUnchecked(s).iterator();
    var start: ?usize = null;
    var end: usize = 0;
    while (true) {
        const at = it.i;
        const c = it.nextCodepoint() orelse break;
        if (isSpaceUnicode(c)) continue;
        if (start == null) start = at;
        end = it.i;
    }
    return s[start orelse return s[0..0] .. end];
}

/// `int(s)` for a decimal integer: a sign, then digits with single underscores between them.
fn pyInt(text: []const u8) i64 {
    const s = strip(text);
    var digits = s;
    var negative = false;
    if (digits.len != 0 and (digits[0] == '+' or digits[0] == '-')) {
        negative = digits[0] == '-';
        digits = digits[1..];
    }
    var n: i64 = 0;
    var ok = digits.len != 0 and std.ascii.isDigit(digits[0]) and std.ascii.isDigit(digits[digits.len - 1]);
    for (digits, 0..) |c, k| {
        if (!ok) break;
        if (c == '_') {
            ok = digits[k - 1] != '_';
            continue;
        }
        if (!std.ascii.isDigit(c)) {
            ok = false;
            break;
        }
        n = std.math.mul(i64, n, 10) catch fail("OverflowError: {s}", .{text});
        n = (if (negative) std.math.sub(i64, n, c - '0') else std.math.add(i64, n, c - '0')) catch
            fail("OverflowError: {s}", .{text});
    }
    if (!ok) fail("ValueError: invalid literal for int() with base 10: '{s}'", .{text});
    return n;
}

/// The index into a Python list of `len` that `i` names, negative ones counting from the end.
fn pyIndex(len: usize, i: i64) usize {
    const l: i64 = @intCast(len);
    const k = if (i < 0) i + l else i;
    if (k < 0 or k >= l) fail("IndexError: list index out of range", .{});
    return @intCast(k);
}

/// `t.rsplit("=", 1)` unpacked into two.
fn rsplitEq(t: []const u8) [2][]const u8 {
    const k = std.mem.findScalarLast(u8, t, '=') orelse
        fail("ValueError: not enough values to unpack (expected 2, got 1)", .{});
    return .{ t[0..k], t[k + 1 ..] };
}

/// Whether `s` is decimal digits, at least one unless `empty_ok`.
fn isDigits(s: []const u8, empty_ok: bool) bool {
    if (s.len == 0) return empty_ok;
    for (s) |c| if (!std.ascii.isDigit(c)) return false;
    return true;
}

/// `list[i]`.
fn index(list: anytype, i: usize) @TypeOf(list[0]) {
    if (i >= list.len) fail("IndexError: list index out of range", .{});
    return list[i];
}

/// `list[a:b]`.
fn sub(list: []const []const u8, a: usize, b: usize) []const []const u8 {
    return list[@min(a, list.len)..@max(@min(a, list.len), @min(b, list.len))];
}

/// Python's repr of a list of strings, for assertion messages.
fn reprList(arena: Allocator, list: []const []const u8) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    try out.append(arena, '[');
    for (list, 0..) |s, k| {
        if (k != 0) try out.appendSlice(arena, ", ");
        try out.print(arena, "'{s}'", .{s});
    }
    try out.append(arena, ']');
    return out.items;
}

fn unpackNone() noreturn {
    fail("TypeError: cannot unpack non-iterable NoneType object", .{});
}

// ---- small helpers ------------------------------------------------------------------------------

fn eql(a: []const u8, b: []const u8) bool {
    return std.mem.eql(u8, a, b);
}

fn eqlOptional(a: ?[]const u8, b: ?[]const u8) bool {
    if (a == null or b == null) return a == null and b == null;
    return eql(a.?, b.?);
}

fn eqlWords(a: []const []const u8, b: []const []const u8) bool {
    if (a.len != b.len) return false;
    for (a, b) |x, y| if (!eql(x, y)) return false;
    return true;
}

fn containsWord(list: []const []const u8, word: []const u8) bool {
    for (list) |x| if (eql(x, word)) return true;
    return false;
}

/// Sorts `nums` and drops repeats, in place.
fn normalize(nums: []i64) !IntSet {
    std.mem.sort(i64, nums, {}, std.sort.asc(i64));
    var kept: usize = 0;
    for (nums) |n| {
        if (kept != 0 and nums[kept - 1] == n) continue;
        nums[kept] = n;
        kept += 1;
    }
    return nums[0..kept];
}

fn contains(set: IntSet, n: i64) bool {
    _ = std.sort.binarySearch(i64, set, n, orderI64) orelse return false;
    return true;
}

fn orderI64(a: i64, b: i64) std.math.Order {
    return std.math.order(a, b);
}

/// What tells a set apart in `Grafter.setcontent`: its vocabulary and its members.
fn setKey(arena: Allocator, vocab: ?[]const u8, nums: IntSet) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    if (vocab) |v| try out.print(arena, "+{s}", .{v}) else try out.append(arena, '-');
    for (nums) |n| try out.print(arena, "\n{d}", .{n});
    return out.items;
}

/// Words joined so that two lists join alike only if they are equal (no word holds a line end).
fn join(arena: Allocator, toks: []const []const u8) ![]const u8 {
    return std.mem.join(arena, "\n", toks);
}

/// A `vocab VOC DOMAIN k=v...` or `special VOC k=v...` line.
fn symbolLine(arena: Allocator, head: []const u8, voc: []const u8, dom: ?[]const u8, syms: Symbols) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    try out.print(arena, "{s} {s}", .{ head, voc });
    if (dom) |d| try out.print(arena, " {s}", .{d});
    for (syms.keys(), syms.values()) |k, v| try out.print(arena, " {s}={d}", .{ k, v });
    return out.items;
}

/// Stops as graft-l.py stopped on an exception, with the last line of its traceback.
fn fail(comptime format: []const u8, args: anytype) noreturn {
    std.debug.print(format ++ "\n", args);
    std.process.exit(1);
}

fn failOs(path: []const u8, err: anyerror) noreturn {
    switch (err) {
        error.FileNotFound => fail("FileNotFoundError: [Errno 2] No such file or directory: '{s}'", .{path}),
        error.AccessDenied, error.PermissionDenied => fail("PermissionError: [Errno 13] Permission denied: '{s}'", .{path}),
        error.IsDir => fail("IsADirectoryError: [Errno 21] Is a directory: '{s}'", .{path}),
        else => fail("OSError: {s}: {t}", .{ path, err }),
    }
}
