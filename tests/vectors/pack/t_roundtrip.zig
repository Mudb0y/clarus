//! t_roundtrip BUILD_DIR -- a generated pack of every kind of section PACK compiles is read back
//! identically, and a pack is the same bytes however it is written.
//!
//! Data files of every kind are generated here, under the build directory, by rules (no number
//! in them is anyone's but the rule's), in the form `clarus-datac --dump PACK --as KIND` prints.
//! They are compiled into a pack as a file (-o), and each kind is read back out of the pack and
//! must be the rows that went in, byte for byte: a whole alphabet, an inventory of a hundred
//! symbols and sounds with their classes, features and mouth rows, sixteen set-ups, the codes of
//! two files merged and sorted, a table of five hundred rows given out of order.
//!
//! A model cannot be printed back as its text (a compiled model holds no names of sets or
//! records), so it is read back by what it answers: a generated tree of 64 leaves, a chain of 50
//! records, a table of 200 cells, forms and shapes are compiled and every leaf, record, cell and
//! time form is asked for through --eval and must be what the generator put there.
//!
//! Then: compiling twice gives the same bytes; --embed writes the same bytes as a C array; the
//! manifest's hashes are the files' SHA-256; no files give the empty pack, the one
//! build.zig embeds for a language with no data; a pack cut short or changed in one byte is refused.

const std = @import("std");
const harness = @import("harness");

const Text = std.ArrayList(u8);

/// The test's state beside the harness's: the count of comparisons the success line gives.
const Roundtrip = struct {
    t: *harness.Test,
    datac_path: []const u8,
    n: usize = 0,

    /// Two texts must be the same bytes.
    fn same(r: *Roundtrip, what: []const u8, want: []const u8, got: []const u8) void {
        r.n += 1;
        if (std.mem.eql(u8, want, got)) return;
        r.t.report("FAIL {s}: read back otherwise than written:", .{what});
        showDifference(r.t, want, got);
    }

    /// Two files must be the same bytes; a file that cannot be read is not.
    fn sameFiles(r: *Roundtrip, what: []const u8, want: []const u8, got: []const u8) void {
        const a = r.t.read(want) catch "";
        const b = r.t.read(got) catch {
            r.n += 1;
            r.t.report("FAIL {s}: read back otherwise than written:", .{what});
            r.t.say("    {s} cannot be read", .{got});
            return;
        };
        r.same(what, a, b);
    }

    /// Runs clarus-datac; what it printed on both streams, as `> FILE 2>&1` keeps it.
    fn datac(r: *Roundtrip, args: []const []const u8, stdin: ?[]const u8) !Run {
        var argv: std.ArrayList([]const u8) = .empty;
        try argv.append(r.t.arena, r.datac_path);
        try argv.appendSlice(r.t.arena, args);
        const result = try r.t.run(argv.items, .{ .stdin = stdin });
        return .{ .status = result.status, .out = r.t.fmt("{s}{s}", .{ result.stdout, result.stderr }), .err = result.stderr };
    }

    /// A pack that is not whole must be refused, with status 1 and a message holding `fragment`.
    fn refused(r: *Roundtrip, what: []const u8, path: []const u8, fragment: []const u8) !void {
        r.n += 1;
        const run = try r.datac(&.{ "--dump", path }, null);
        if (run.status != 1) r.t.report("FAIL {s}: listed (status {?d})", .{ what, run.status });
        const out = std.mem.trimEnd(u8, run.out, "\n");
        if (std.mem.find(u8, out, fragment) == null)
            r.t.report("FAIL {s}: not refused for '{s}': {s}", .{ what, fragment, out });
    }
};

const Run = struct {
    status: ?u8,
    /// Standard output, then standard error.
    out: []const u8,
    err: []const u8,

    fn ok(run: Run) bool {
        return run.status == 0;
    }
};

pub fn main(init: std.process.Init) !void {
    var t = try harness.Test.init(init, "t_roundtrip");
    var r: Roundtrip = .{ .t = &t, .datac_path = t.program("host/clarus-datac") };
    const arena = t.arena;
    // A fixture pack's place: hand-made throughout.
    const g = t.tmpPath("g/tests/vectors/pack/packs/gen");
    try t.makeDir(g);

    // ---- the data files, by rule --------------------------------------------------------------
    const files = try generate(&t);
    for (files) |f| try t.write(t.fmt("{s}/{s}", .{ g, f.name }), f.bytes);

    // ---- compiled, and each kind read back ----------------------------------------------------
    const gen_pack = t.tmpPath("gen.pack");
    r.n += 1;
    {
        const run = try r.datac(try withFiles(&t, &.{ "-o", gen_pack }, g), null);
        if (!run.ok()) {
            r.t.report("FAIL the generated files do not compile:", .{});
            indent(&t, run.err);
            t.say("t_roundtrip: nothing else can be tried", .{});
            std.process.exit(1);
        }
    }
    const kinds = [_]struct { []const u8, []const u8 }{
        .{ "language", "language.tsv" }, .{ "charset", "charset.tsv" },
        .{ "inventory", "phones.tsv" },  .{ "features", "phones-features.tsv" },
        .{ "mouth", "mouth.tsv" },       .{ "presets", "presets.tsv" },
        .{ "setup", "setup.tsv" },       .{ "table:small", "anything.tsv" },
    };
    for (kinds) |k| {
        const back = try r.datac(&.{ "--dump", gen_pack, "--as", k[0] }, null);
        r.same(t.fmt("kind {s}", .{k[0]}), try body(&t, find(files, k[1])), back.out);
    }
    // The codes of two files, merged and in the order of column, then name; a row's text stays
    // behind.
    {
        const back = try r.datac(&.{ "--dump", gen_pack, "--as", "codes" }, null);
        var rows: std.ArrayList([]const u8) = .empty;
        for ([_][]const u8{ "codes-core.tsv", "codes.tsv" }) |name| {
            var it = lines(try body(&t, find(files, name)));
            while (it.next()) |line| try rows.append(arena, cutFields(line, 3));
        }
        std.mem.sort([]const u8, rows.items, @as(usize, 2), lessByFields);
        r.same("kind codes", try joinLines(&t, rows.items), back.out);
        r.n += 1;
        if (std.mem.count(u8, back.out, "\n") != 56) r.t.report("FAIL kind codes: not 56 rows", .{});
    }
    // A table, sorted bytewise by its first field, a shorter key before a longer one it begins.
    {
        const back = try r.datac(&.{ "--dump", gen_pack, "--as", "table:big" }, null);
        var rows: std.ArrayList([]const u8) = .empty;
        var it = lines(try body(&t, find(files, "text-big.tsv")));
        while (it.next()) |line| try rows.append(arena, line);
        std.mem.sort([]const u8, rows.items, @as(usize, 1), lessByFields);
        r.same("kind table", try joinLines(&t, rows.items), back.out);
        r.n += 1;
        if (std.mem.count(u8, back.out, "\n") != 503) r.t.report("FAIL kind table: not 503 rows", .{});
        r.n += 1;
        var keys: Text = .empty;
        var first = lines(back.out);
        for (0..3) |_| {
            const line = first.next() orelse break;
            try keys.print(arena, "{s} ", .{cutFields(line, 1)});
        }
        if (!std.mem.eql(u8, keys.items, "a ab abc "))
            r.t.report("FAIL kind table: a key does not stand before the longer key it begins", .{});
    }

    // ---- a generated model, read back by what it answers ------------------------------------------
    const schema = t.tmpPath("schema.txt");
    try t.write(schema, "local x int\nlocal y int\n");
    const model = try generateModel(&t);
    try t.write(t.fmt("{s}/big.clm", .{g}), model.text);
    try t.write(t.tmpPath("q.txt"), model.queries);
    try t.write(t.tmpPath("qwant.txt"), model.want);
    const model_pack = t.tmpPath("model.pack");
    r.n += 1;
    const compiled = try r.datac(try withFiles(&t, &.{ "--schema", schema, "-o", model_pack }, g), null);
    if (compiled.ok()) {
        const got = try r.datac(&.{ "--schema", schema, "--eval", "big", "--pack", model_pack }, model.queries);
        r.same("the generated model, by what it answers", model.want, got.out);
        r.n += 1;
        if (std.mem.count(u8, model.want, "\n") <= 500)
            r.t.report("FAIL the generated model: too few questions to mean anything", .{});
        // ... and from its text, in the same run that compiled it
        const got2 = try r.datac(try withFiles(&t, &.{ "--schema", schema, "--eval", "big" }, g), model.queries);
        r.same("the generated model, asked in the run that compiled it", model.want, got2.out);
        const listing = try r.datac(&.{ "--schema", schema, "--dump", model_pack }, null);
        r.n += 1;
        const out = std.mem.trimEnd(u8, listing.out, "\n");
        const holds = std.mem.find(u8, out, "model: 7 outputs, 0 of 0 checks hold");
        if (holds == null or std.mem.find(u8, out[holds.?..], "model: binds to the feature lists given") == null) {
            r.t.report("FAIL the listing of the pack does not say the model binds:", .{});
            showAround(&t, out, "model/", 3);
        }
    } else {
        r.t.report("FAIL the generated model does not compile:", .{});
        indent(&t, compiled.err);
    }

    // ---- the same bytes, however written --------------------------------------------------------
    _ = try r.datac(try withFiles(&t, &.{ "--schema", schema, "-o", t.tmpPath("model2.pack") }, g), null);
    r.sameFiles("compiling twice", model_pack, t.tmpPath("model2.pack"));
    // The generated tables repeat keys and values with small differences.
    // Bundling also exercises the host compressor and its full pool decode check.
    const bundled = t.tmpPath("bundle.c");
    const again = t.tmpPath("again.c");
    const input = t.fmt("test={s}", .{gen_pack});
    for ([_][]const u8{ bundled, again }) |path| {
        const run = try r.datac(&.{ "--bundle", "-o", path, input }, null);
        if (run.status != 0) {
            r.t.report("FAIL compressing the generated family", .{});
            indent(&t, run.err);
        }
    }
    r.sameFiles("compressing the same family twice", bundled, again);
    const bundle = t.read(bundled) catch "";
    const marker = "(const uint8_t *)clarus_pack_chunk_0, ";
    r.n += 1;
    if (std.mem.find(u8, bundle, marker)) |at| {
        const lengths = bundle[at + marker.len ..];
        if (std.mem.startsWith(u8, lengths, "0u,"))
            t.report("FAIL the repetitive family was stored uncompressed", .{});
    } else t.report("FAIL missing the generated family", .{});

    const model_c = t.tmpPath("model.c");
    _ = try r.datac(try withFiles(&t, &.{ "--schema", schema, "--embed", "clarus_pack_test", "-o", model_c }, g), null);
    const pack_bytes = t.read(model_pack) catch "";
    const c_text = t.read(model_c) catch "";
    r.same("the pack as a C array", try decimalBytes(&t, pack_bytes), try arrayNumbers(&t, c_text, isEmbedStart));
    r.n += 1;
    if (!hasLine(c_text, t.fmt("const size_t clarus_pack_test_size = {d};", .{pack_bytes.len})))
        r.t.report("FAIL --embed: the array's size is not the pack's", .{});
    r.n += 1;
    if (!hasLine(c_text, "extern const unsigned char clarus_pack_test[];"))
        r.t.report("FAIL --embed: the array is not declared as the language modules expect it", .{});

    // The manifest: every source file with the hash of its bytes, and its header as it stands.
    const list = (try r.datac(&.{ "--schema", schema, "--dump", model_pack }, null)).out;
    const sources = try t.filesIn(g, "");
    for (sources) |path| {
        r.n += 1;
        const name = std.fs.path.basename(path);
        const sum = harness.sha256Hex(try t.read(path));
        if (!hasLine(list, t.fmt("file {s} sha256:{s} 5", .{ name, &sum })))
            r.t.report("FAIL the manifest has not the SHA-256 of {s} ({s})", .{ name, &sum });
    }
    r.n += 1;
    if (countLines(list, "#: source own rule, in tests/vectors/pack/t_roundtrip.zig") != sources.len)
        r.t.report("FAIL the manifest has not the header of every file", .{});

    // No data file: the empty pack, which is the one the build embeds for a language without data.
    r.n += 1;
    const empty_pack = t.tmpPath("empty.pack");
    {
        const run = try r.datac(&.{ "-o", empty_pack }, null);
        if (!run.ok()) {
            r.t.report("FAIL no files: refused", .{});
            indent(&t, run.err);
        }
    }
    // The array the build embeds is read from build.zig's emptyPack, a multiline string.
    const script = try emptyPackSource(&t, try t.read("build.zig"));
    r.same(
        "the empty pack and the one the build embeds",
        try scriptValues(&t, try arrayNumbers(&t, try stripComments(&t, script), endsWithBrace)),
        try decimalBytes(&t, t.read(empty_pack) catch ""),
    );
    r.n += 1;
    {
        const run = try r.datac(&.{ "--dump", empty_pack }, null);
        const out = std.mem.trimEnd(u8, run.out, "\n");
        if (!run.ok() or !std.mem.eql(u8, out, "pack: 32 bytes, format 1, 0 sections"))
            r.t.report("FAIL the empty pack is not listed as one: {s}", .{out});
    }

    // ---- a pack that is not whole is refused --------------------------------------------------------
    const gen = try t.read(gen_pack);
    const size = gen.len;
    const cut_path = t.tmpPath("cut.pack");
    for ([_]usize{ 0, 1, 31, 32, 40, 200, size / 2, size - 8, size - 1 }) |cut| {
        try t.write(cut_path, gen[0..@min(cut, size)]);
        try r.refused(t.fmt("a pack cut to {d} bytes of {d}", .{ cut, size }), cut_path, "not a pack");
    }
    const long_path = t.tmpPath("long.pack");
    try t.write(long_path, t.fmt("{s}\x00\x00\x00\x00\x00\x00\x00\x00", .{gen}));
    try r.refused("a pack with eight bytes after its end", long_path, "not a pack");
    // one byte changed, in a section: the directory still stands, the content hash does not
    const flip = try arena.dupe(u8, gen);
    flip[size - 20] = 'X';
    const flip_path = t.tmpPath("flip.pack");
    try t.write(flip_path, flip);
    try r.refused("a pack with one byte changed", flip_path, "a damaged pack");
    try r.refused("a file that is no pack", t.fmt("{s}/language.tsv", .{g}), "not a pack");
    try r.refused("a file that is not there", t.tmpPath("absent.pack"), "cannot be read");

    t.finish("t_roundtrip: {d} comparisons, every one the same bytes", .{r.n});
}

// ---- the generated data files -------------------------------------------------------------------

const File = struct { name: []const u8, bytes: []const u8 };

fn find(files: []const File, name: []const u8) []const u8 {
    for (files) |f| {
        if (std.mem.eql(u8, f.name, name)) return f.bytes;
    }
    unreachable;
}

/// The header of a generated file of kind `kind` ("table small" for a named one).
fn header(text: *Text, arena: std.mem.Allocator, kind: []const u8) !void {
    try text.print(arena, "#: clarus-data 1\n#: kind {s}\n#: lang zz\n#: origin authored\n" ++
        "#: source own rule, in tests/vectors/pack/t_roundtrip.zig\n", .{kind});
}

/// The inventory's symbols: 63 phonemes, of which three are written with escapes.
const nph = 63;
/// ... and its 41 sounds, the first one escaped.
const nsn = 41;

fn phsym(t: *harness.Test, i: usize) []const u8 {
    return switch (i) {
        60 => "\\xE9t", // a high byte
        61 => "q\\\\", // a backslash
        62 => "\\sx", // a space that begins it
        else => t.fmt("p{d}", .{i}),
    };
}

fn snname(t: *harness.Test, i: usize) []const u8 {
    return if (i == 0) "\\xA4" else t.fmt("s{d}", .{i - 1});
}

/// Number j (0..7) of voice k (0..7) as reported (set 0) or in the text (set 1).
fn voice(set: i64, k: i64, j: i64) i64 {
    if (j == 0) return @mod(k + set, 2);
    if (j == 6) return @mod(k * 31 + 7 + set * 3, 251);
    return @mod(k * (11 + 2 * j) + j + set * 5, 101);
}

/// Adds a word to a text of words joined by single spaces.
fn addWord(text: *Text, arena: std.mem.Allocator, word: []const u8) !void {
    if (text.items.len != 0) try text.append(arena, ' ');
    try text.appendSlice(arena, word);
}

const classes = [_][]const u8{
    "none",    "vowel",    "diphthong", "glide", "liquid", "nasal", "fricative", "affricate", "stop", "flap",
    "glottal", "syllabic",
};
const places = [_][]const u8{
    "none",      "labial",  "labiodental", "dental", "alveolar", "postalveolar",
    "retroflex", "palatal", "velar",       "uvular", "glottal",
};
const backs = [_][]const u8{ "none", "front", "central", "back" };
const bits = [_][]const u8{ "voiced", "rounded", "nasalised", "long", "rhotic", "reduced", "lateral", "sibilant" };

fn feats(t: *harness.Test, i: usize) ![]const u8 {
    var s: Text = .empty;
    if (i % 11 != 0) try addWord(&s, t.arena, t.fmt("place={s}", .{places[i % 11]}));
    if (i % 6 != 0) try addWord(&s, t.arena, t.fmt("height={d}", .{@min(i % 6, 5)}));
    if (i % 4 != 0) try addWord(&s, t.arena, t.fmt("back={s}", .{backs[i % 4]}));
    var b = (i * 37) % 256;
    for (bits) |bit| {
        if (b % 2 != 0) try addWord(&s, t.arena, bit);
        b /= 2;
    }
    return if (s.items.len == 0) "-" else s.items;
}

/// Every data file but the model, as the script's rules write them.
fn generate(t: *harness.Test) ![]const File {
    const a = t.arena;
    var files: std.ArrayList(File) = .empty;

    var language: Text = .empty;
    try header(&language, a, "language");
    try language.appendSlice(a, "id\t0x00640000\ntag\tzz\nperiod_ms\t1\nencoding\tutf8-mapped\n" ++
        "dict_volumes\tmain root abbv\nssml_features\t255\n" ++
        "flags\tlater-lineage stress-at-vowel space-groups needs-bounds needs-primary pitch-accent\n");
    try files.append(a, .{ .name = "language.tsv", .bytes = language.items });

    var charset: Text = .empty;
    try header(&charset, a, "charset");
    try charset.appendSlice(a, "byte\tscalar\tclass\tflags\tlower\tbase\ttidy\n");
    const char_classes = [_][]const u8{ "other", "space", "letter", "digit", "mark", "symbol" };
    for (0..256) |b| {
        var f: Text = .empty;
        const m = b % 8;
        if (m & 1 != 0) try addWord(&f, a, "upper");
        if (m & 2 != 0) try addWord(&f, a, "own");
        if (m & 4 != 0) try addWord(&f, a, "dict");
        try charset.print(a, "0x{X:0>2}\tU+{X:0>4}\t{s}\t{s}\t0x{X:0>2}\t0x{X:0>2}\t0x{X:0>2}\n", .{
            b,                                      256 + b,           char_classes[b % 6],
            if (f.items.len == 0) "-" else f.items, (b * 7 + 3) % 256, (b * 13 + 5) % 256,
            (b * 29 + 11) % 256,
        });
    }
    try files.append(a, .{ .name = "charset.tsv", .bytes = charset.items });

    // The inventory: 63 symbols and 41 sounds, shared by the files that follow it.
    var phones: Text = .empty;
    try header(&phones, a, "inventory");
    const phone_flags = [_][]const u8{ "-", "nucleus", "typable", "nucleus typable", "report-only" };
    for (0..nph) |i| try phones.print(a, "phoneme\t{s}\t{s}\n", .{ phsym(t, i), phone_flags[i % 5] });
    for (0..nsn) |i| try phones.print(a, "sound\t{s}\t{s}\n", .{
        snname(t, i),
        if (i == 0) "pause" else if (i % 2 != 0) "reply" else "-",
    });
    try files.append(a, .{ .name = "phones.tsv", .bytes = phones.items });

    var features: Text = .empty;
    try header(&features, a, "features");
    for (0..nph) |i| try features.print(a, "phoneme\t{s}\t{s}\t{s}\n", .{ phsym(t, i), classes[i % 12], try feats(t, i) });
    try features.print(a, "sound\t{s}\tpause\t-\n", .{snname(t, 0)});
    for (1..nsn) |i| try features.print(a, "sound\t{s}\t{s}\t{s}\n", .{ snname(t, i), classes[(i * 5) % 12], try feats(t, i + 100) });
    try files.append(a, .{ .name = "phones-features.tsv", .bytes = features.items });

    var mouth: Text = .empty;
    try header(&mouth, a, "mouth");
    var i: usize = 1;
    while (i < nsn) : (i += 2) {
        try mouth.appendSlice(a, snname(t, i));
        for (0..8) |k| try mouth.print(a, "\t{d}", .{(i * 31 + k * 17) % 256});
        try mouth.append(a, '\n');
    }
    try files.append(a, .{ .name = "mouth.tsv", .bytes = mouth.items });

    var presets: Text = .empty;
    try header(&presets, a, "presets");
    for (0..2) |s| {
        for (0..8) |k| {
            try presets.print(a, "{s}\t{d}", .{ if (s != 0) "intext" else "reported", k + 1 });
            for (0..8) |j| try presets.print(a, "\t{d}", .{voice(@intCast(s), @intCast(k), @intCast(j))});
            try presets.append(a, '\n');
        }
    }
    try presets.appendSlice(a, "fresh\tdiffers\n");
    try files.append(a, .{ .name = "presets.tsv", .bytes = presets.items });

    var setup: Text = .empty;
    try header(&setup, a, "setup");
    const konst = [_][]const u8{
        "DF1", "DB1", "F6",  "B6",  "F7",  "B7",  "F8",  "B8",  "BNP", "BNZ", "BTP",
        "BTZ", "A6F", "A7F", "A8F", "B1F", "B2F", "B3F", "B4F", "B5F", "B6F", "B7F",
        "B8F", "ANV", "A1V", "A2V", "A3V", "A4V", "A5V", "A6V", "A7V", "A8V", "ATV",
    };
    for (0..2) |ru| {
        for (0..8) |ku| {
            const r: i64 = @intCast(ru);
            const k: i64 = @intCast(ku);
            const rate: i64 = if (r != 0) 11025 else 8000;
            const q = r * 8 + k;
            try setup.appendSlice(a, "voice");
            for (0..8) |j| try setup.print(a, "\t{d}", .{voice(r, k, @intCast(j))});
            try setup.print(a, "\t{d}\n", .{rate});
            try setup.print(a, "cfg\tSR={d} NF={d} RS={d} GV={d} GH={d} GF={d} G0={d} OS={d} time_scale={d}\n", .{
                rate, k + 1, q * 3 - 20, 50 + q, 60 - q, q * q, -q, @mod(q, 2), 80 + q * 5,
            });
            try setup.print(a, "volume\t{d}\n", .{100 - q * 6});
            try setup.appendSlice(a, "konst\t");
            for (konst, 1..) |name, j| try setup.print(a, "{s}{s}={d}", .{
                if (j > 1) " " else "",
                name,
                @mod(q * 131 + @as(i64, @intCast(j)) * 977, 20001) - 10000,
            });
            try setup.append(a, '\n');
        }
    }
    try files.append(a, .{ .name = "setup.tsv", .bytes = setup.items });

    var codes_core: Text = .empty;
    try header(&codes_core, a, "codes");
    try codes_core.appendSlice(a, "w_accent\tnuclear-min\t-3\tby rule\n");
    try files.append(a, .{ .name = "codes-core.tsv", .bytes = codes_core.items });

    var codes: Text = .empty;
    try header(&codes, a, "codes");
    const columns = [_][]const u8{
        "w_type",  "p_break",    "w_accent", "p_type", "w_emph", "w_step", "p_phrase", "w_accent2", "p_nuclear",
        "w_break", "p_boundary",
    };
    var j: i64 = 4;
    while (j >= 0) : (j -= 1) {
        for (columns, 1..) |col, c| {
            try codes.print(a, "{s}\tn{d}-{s}\t{d}\tby rule\n", .{ col, j, col, @as(i64, @intCast(c)) * 100 + j - 250 });
        }
    }
    try files.append(a, .{ .name = "codes.tsv", .bytes = codes.items });

    var big: Text = .empty;
    try header(&big, a, "table");
    // The texts as awk's split leaves them, escapes written out: an empty one first.
    const texts = [_][]const u8{ "", "a\\tb", "\\\\", "\\sx\\s", "caf\\xE9", "two words", "x\\ny", "#" };
    for (0..500) |n| {
        const r = (n * 37) % 500; // every row once, out of order
        const square: i64 = @intCast(r * r);
        try big.print(a, "k{d:0>4}\tv{d}\t{s}\t{d}\n", .{ r * 3, r, texts[r % texts.len], square - 1000 });
    }
    try big.appendSlice(a, "a\tthe shortest\t\t0\nabc\tlonger\t\t0\nab\tbetween\t\t0\n");
    try files.append(a, .{ .name = "text-big.tsv", .bytes = big.items });

    var small: Text = .empty;
    try header(&small, a, "table small");
    try small.appendSlice(a, "only\trow\n");
    try files.append(a, .{ .name = "anything.tsv", .bytes = small.items });

    return files.items;
}

// ---- the generated model ----------------------------------------------------------------------------

const Model = struct {
    /// big.clm.
    text: []const u8,
    /// What --eval is asked, a question a line.
    queries: []const u8,
    /// What it must answer.
    want: []const u8,
};

const ModelWriter = struct {
    arena: std.mem.Allocator,
    model: Text = .empty,
    queries: Text = .empty,
    want: Text = .empty,

    fn line(m: *ModelWriter, comptime format: []const u8, args: anytype) !void {
        try m.model.print(m.arena, format ++ "\n", args);
    }

    fn ask(m: *ModelWriter, comptime question: []const u8, qargs: anytype, comptime answer: []const u8, aargs: anytype) !void {
        try m.queries.print(m.arena, question ++ "\n", qargs);
        try m.want.print(m.arena, answer ++ "\n", aargs);
    }

    fn bars(m: *ModelWriter, depth: usize) ![]const u8 {
        var b: Text = .empty;
        try b.appendSlice(m.arena, "   ");
        for (0..depth) |_| try b.appendSlice(m.arena, " |");
        return b.items;
    }

    /// A balanced tree over x: leaf i answers for 10 i <= x < 10 (i + 1); the first and last are
    /// open.
    fn tree(m: *ModelWriter, lo: i64, hi: i64, depth: usize) std.mem.Allocator.Error!void {
        const b = try m.bars(depth);
        if (lo == hi) return m.line("{s} = {d}", .{ b, leafval(lo) });
        const mid = @divTrunc(lo + hi + 1, 2);
        try m.line("{s} ? x < {d}", .{ b, mid * 10 });
        try m.tree(lo, mid - 1, depth + 1);
        try m.tree(mid, hi, depth + 1);
    }
};

fn leafval(i: i64) i64 {
    return @mod(i * 7919, 1000) - 500;
}

/// Division as awk's int() leaves it, and as the forms divide: toward zero.
fn trunc(a: i64, b: i64) i64 {
    return @divTrunc(a, b);
}

fn generateModel(t: *harness.Test) !Model {
    const a = t.arena;
    var m: ModelWriter = .{ .arena = a };
    try header(&m.model, a, "model");
    const nleaf = 64;
    const nrec = 50;
    const nrow = 20;
    const ncol = 10;
    try m.line("uses local x int\nuses local y int", .{});

    try m.line("tree leaves local int", .{});
    try m.tree(0, nleaf - 1, 0);
    try m.line("end", .{});
    for (0..nleaf) |iu| {
        const i: i64 = @intCast(iu);
        try m.ask("leaves x={d}", .{i * 10}, "= {d} @{d}", .{ leafval(i), i });
        try m.ask("leaves x={d}", .{i * 10 + 9}, "= {d} @{d}", .{ leafval(i), i });
    }
    try m.ask("leaves x=-2000000000", .{}, "= {d} @0", .{leafval(0)});
    try m.ask("leaves x=2000000000 y=5", .{}, "= {d} @{d}", .{ leafval(nleaf - 1), nleaf - 1 });

    // a chain of records: record i for y = i, and one for every other y; record i has i mod 5
    // values after its own number
    try m.line("pool recs plain", .{});
    var rec: [nrec + 1][]const u8 = undefined;
    for (0..nrec + 1) |iu| {
        const i: i64 = @intCast(iu);
        var row: Text = .empty;
        try row.print(a, "{d}", .{i});
        for (0..@intCast(@mod(i, 5))) |ku| {
            const k: i64 = @intCast(ku);
            try row.print(a, " {d}", .{@mod(i * 131 + k * 977, 65536) - 32768});
        }
        rec[iu] = row.items;
        try m.line("    rec r{d} {s}", .{ i, row.items });
    }
    try m.line("end\ntree chain local record recs", .{});
    for (0..nrec) |iu| {
        const i: i64 = @intCast(iu);
        try m.line("{s} ? y is {d}", .{ try m.bars(iu), i * 3 - 60 });
        try m.line("{s} = r{d}", .{ try m.bars(iu + 1), i });
    }
    try m.line("{s} = r{d}\nend", .{ try m.bars(nrec), nrec });
    for (0..nrec) |iu| {
        const i: i64 = @intCast(iu);
        try m.ask("chain y={d} x={d}", .{ i * 3 - 60, i }, "= {s} @{d}", .{ rec[iu], i });
    }
    try m.ask("chain y=1", .{}, "= {s} @{d}", .{ rec[nrec], nrec });
    try m.ask("chain", .{}, "= {s} @20", .{rec[20]}); // y = 0 is 20 * 3 - 60

    // a table of two keys, its rows and columns written out of order
    try m.line("table cells ms by local x y", .{});
    var ck: [ncol]i64 = undefined;
    var rk: [nrow]i64 = undefined;
    var cols: Text = .empty;
    try cols.appendSlice(a, "    cols");
    for (&ck, 0..) |*c, cu| {
        c.* = @as(i64, @intCast((cu * 7) % ncol)) * 5 - 20;
        try cols.print(a, " {d}", .{c.*});
    }
    try m.line("{s}", .{cols.items});
    const val = struct {
        fn f(x: i64, y: i64) i64 {
            return @mod(x * 31 + y * 17 + 30000, 5000);
        }
    }.f;
    for (&rk, 0..) |*r, ru| {
        r.* = @as(i64, @intCast((ru * 9) % nrow)) * 100 - 700;
        var row: Text = .empty;
        try row.print(a, "    row {d}", .{r.*});
        for (ck) |c| try row.print(a, " {d}", .{val(r.*, c)});
        try m.line("{s}", .{row.items});
    }
    try m.line("end", .{});
    for (rk) |r| {
        for (ck) |c| {
            // the entry of a cell counts rows and columns in the order of their keys
            try m.ask("cells x={d} y={d}", .{ r, c }, "= {d} @{d}", .{
                val(r, c),
                @divTrunc(r + 700, 100) * ncol + @divTrunc(c + 20, 5),
            });
        }
    }
    try m.ask("cells x=50 y=0", .{}, "! CLARUS_E_DATA", .{});
    try m.ask("cells x=0 y=1", .{}, "! CLARUS_E_DATA", .{});

    // forms
    try m.line("table steps int\n    row 3 30\n    row 1 10\n    row 2 20\nend", .{});
    try m.line("form ramp 3\n    scale $1 $2\n    add -$0\n    clamp -1000 1000\n    select x 0 -$0 x\nend", .{});
    try m.line("form look 1\n    lookup steps $0\n    scale 7 3\nend", .{});
    var fa: i64 = -50;
    while (fa <= 50) : (fa += 7) {
        var fb: i64 = -9;
        while (fb <= 9) : (fb += 3) {
            var fc: i64 = -4;
            while (fc <= 4) : (fc += 2) {
                if (fc == 0) {
                    try m.ask("ramp $0={d} $1={d} $2={d}", .{ fa, fb, fc }, "! CLARUS_E_DATA", .{});
                    continue;
                }
                var x = std.math.clamp(trunc(fa * fb, fc) - fa, -1000, 1000);
                x = if (x < 0) -fa else x;
                try m.ask("ramp $0={d} $1={d} $2={d}", .{ fa, fb, fc }, "= {d}", .{x});
            }
        }
    }
    for (0..5) |au| {
        const v: i64 = @intCast(au);
        if (v >= 1 and v <= 3)
            try m.ask("look $0={d}", .{v}, "= {d}", .{trunc(v * 10 * 7, 3)})
        else
            try m.ask("look $0={d}", .{v}, "! CLARUS_E_DATA", .{});
    }

    // shapes: the pool that holds them, a tree that names its record, and their times
    try m.line("shape eight S S+7 S>B@1/2 B>S@1/2 A>NB@3/8-2 B>A@99/100 YS>YB@1/3+1 B-40", .{});
    try m.line("shape one R>S@2/5", .{});
    try m.line("pool marks shaped\n    rec all eight 1 2 3 4 5 6 7 8\n    rec single one -9\nend", .{});
    try m.line("tree F2 local record marks track\n    ? x < 0\n    | = single\n    | = all\nend", .{});
    for (0..40) |ku| {
        const k: i64 = @intCast(ku);
        const s = k * 13 - 100;
        const at = s + @mod(k, 7);
        const b = at + @mod(k * 5, 91);
        const nb = b + 3 * k;
        const ys = s - k;
        const yb = b + 200 - 9 * k;
        const r = b - @mod(k, 4);
        try m.ask("shape 0 S={d} A={d} B={d} NB={d} YS={d} YB={d}", .{ s, at, b, nb, ys, yb }, "= {d} {d} {d} {d} {d} {d} {d} {d}", .{
            s,
            s + 7,
            s + trunc(b - s, 2),
            b + trunc(s - b, 2),
            at + trunc(3 * (nb - at), 8) - 2,
            b + trunc(99 * (at - b), 100),
            ys + trunc(yb - ys, 3) + 1,
            b - 40,
        });
        try m.ask("shape 1 S={d} R={d}", .{ s, r }, "= {d}", .{r + trunc(2 * (s - r), 5)});
    }
    try m.ask("shape 0 S=1 B=2", .{}, "= 1 8 1 2 !CLARUS_E_STATE !CLARUS_E_STATE !CLARUS_E_STATE -38", .{});
    try m.ask("F2 x=5", .{}, "= 0 1 2 3 4 5 6 7 8 @1", .{});
    try m.ask("F2 x=-5", .{}, "= 1 -9 @0", .{});

    return .{ .text = m.model.items, .queries = m.queries.items, .want = m.want.items };
}

// ---- text, as the script's tools take it ---------------------------------------------------------

/// The lines of a file, without their '\n'; a last line with none counts, an empty end does not.
fn lines(text: []const u8) std.mem.SplitIterator(u8, .scalar) {
    const whole = if (std.mem.endsWith(u8, text, "\n")) text[0 .. text.len - 1] else text;
    return std.mem.splitScalar(u8, whole, '\n');
}

/// `grep -v '^#'`: the lines that are not comments, each with its '\n'.
fn body(t: *harness.Test, text: []const u8) ![]const u8 {
    var out: Text = .empty;
    if (text.len == 0) return out.items;
    var it = lines(text);
    while (it.next()) |line| {
        if (std.mem.startsWith(u8, line, "#")) continue;
        try out.print(t.arena, "{s}\n", .{line});
    }
    return out.items;
}

/// `cut -f1-N`: the first `n` tab-separated fields of a line.
fn cutFields(line: []const u8, n: usize) []const u8 {
    var end: usize = 0;
    for (0..n) |k| {
        const tab = std.mem.findScalarPos(u8, line, end, '\t') orelse return line;
        if (k + 1 == n) return line[0..tab];
        end = tab + 1;
    }
    return line;
}

/// The `n`th field (from 0) of a tab-separated line.
fn field(line: []const u8, n: usize) []const u8 {
    var it = std.mem.splitScalar(u8, line, '\t');
    for (0..n) |_| _ = it.next();
    return it.next() orelse "";
}

/// `LC_ALL=C sort -t TAB -k1,1 ... -kN,N`: bytewise by the first `keys` fields one by one, then
/// by the whole line.
fn lessByFields(keys: usize, a: []const u8, b: []const u8) bool {
    for (0..keys) |k| {
        switch (std.mem.order(u8, field(a, k), field(b, k))) {
            .lt => return true,
            .gt => return false,
            .eq => {},
        }
    }
    return std.mem.lessThan(u8, a, b);
}

fn joinLines(t: *harness.Test, items: []const []const u8) ![]const u8 {
    var out: Text = .empty;
    for (items) |line| try out.print(t.arena, "{s}\n", .{line});
    return out.items;
}

fn hasLine(text: []const u8, want: []const u8) bool {
    return countLines(text, want) != 0;
}

fn countLines(text: []const u8, want: []const u8) usize {
    var n: usize = 0;
    var it = lines(text);
    while (it.next()) |line| {
        if (std.mem.eql(u8, line, want)) n += 1;
    }
    return n;
}

/// Prints a text's lines indented by four spaces, as `sed 's/^/    /'` does.
fn indent(t: *harness.Test, text: []const u8) void {
    if (text.len == 0) return;
    var it = lines(text);
    while (it.next()) |line| t.say("    {s}", .{line});
}

/// `grep -A AFTER PATTERN | sed 's/^/    /'`: the lines holding `pattern` and those after them.
fn showAround(t: *harness.Test, text: []const u8, pattern: []const u8, after: usize) void {
    var left: usize = 0;
    var it = lines(text);
    while (it.next()) |line| {
        if (std.mem.find(u8, line, pattern) != null) {
            left = after + 1;
        }
        if (left == 0) continue;
        t.say("    {s}", .{line});
        left -= 1;
    }
}

/// Where two texts part, line by line, up to six lines of each, in diff's marks.
fn showDifference(t: *harness.Test, want: []const u8, got: []const u8) void {
    var a = lines(want);
    var b = lines(got);
    var number: usize = 0;
    var shown: usize = 0;
    while (shown < 6) {
        number += 1;
        const x = a.next();
        const y = b.next();
        if (x == null and y == null) break;
        if (x != null and y != null and std.mem.eql(u8, x.?, y.?)) continue;
        if (shown == 0) t.say("    from line {d}:", .{number});
        if (x) |line| t.say("    < {f}", .{std.ascii.hexEscape(line, .lower)});
        if (y) |line| t.say("    > {f}", .{std.ascii.hexEscape(line, .lower)});
        shown += 1;
    }
}

/// `od -An -v -tu1 | tr -s ' ' '\n' | grep -v '^$'`: each byte in decimal, a line each.
fn decimalBytes(t: *harness.Test, bytes: []const u8) ![]const u8 {
    var out: Text = .empty;
    for (bytes) |b| try out.print(t.arena, "{d}\n", .{b});
    return out.items;
}

fn isEmbedStart(line: []const u8) bool {
    const head = "_Alignas(8) const unsigned char clarus_pack_test[";
    const tail = "] = {";
    if (!std.mem.startsWith(u8, line, head) or !std.mem.endsWith(u8, line, tail)) return false;
    if (line.len < head.len + tail.len) return false;
    for (line[head.len .. line.len - tail.len]) |c| {
        if (!std.ascii.isDigit(c)) return false;
    }
    return true;
}

fn endsWithBrace(line: []const u8) bool {
    return std.mem.endsWith(u8, line, "= {");
}

/// `sed -n '/START/,/^};$/p' | sed '1d;$d' | tr -s ', ' '\n\n' | grep -v '^$'`: the words of
/// the lines between an array's first line and its `};`, a line each.
fn arrayNumbers(t: *harness.Test, text: []const u8, comptime isStart: fn ([]const u8) bool) ![]const u8 {
    var inside: std.ArrayList([]const u8) = .empty;
    var it = lines(text);
    while (it.next()) |line| {
        if (isStart(line)) break;
    } else return "";
    while (it.next()) |line| {
        if (std.mem.eql(u8, line, "};")) break;
        try inside.append(t.arena, line);
    } else {
        // With no end, sed's range runs to the last line, which '$d' then drops.
        if (inside.items.len != 0) inside.items.len -= 1;
    }
    var out: Text = .empty;
    for (inside.items) |line| {
        var words = std.mem.tokenizeAny(u8, line, ", ");
        while (words.next()) |w| try out.print(t.arena, "{s}\n", .{w});
    }
    return out.items;
}

/// `sed 's|/\*[^*]*\*/||g'`: the comments of a C text taken out, each within its line.
fn stripComments(t: *harness.Test, text: []const u8) ![]const u8 {
    var out: Text = .empty;
    var i: usize = 0;
    while (i < text.len) {
        if (std.mem.startsWith(u8, text[i..], "/*")) {
            var j = i + 2;
            while (j < text.len and text[j] != '*' and text[j] != '\n') j += 1;
            if (std.mem.startsWith(u8, text[j..], "*/")) {
                i = j + 2;
                continue;
            }
        }
        try out.append(t.arena, text[i]);
        i += 1;
    }
    return out.items;
}

/// `printf '%d\n' "${v%\'}"` for each word: 'E' is read as the character's number; 0xC5 and 32
/// as written.
fn scriptValues(t: *harness.Test, words: []const u8) ![]const u8 {
    var out: Text = .empty;
    var it = lines(words);
    while (it.next()) |word| {
        if (word.len == 0) continue;
        const v = if (std.mem.endsWith(u8, word, "'")) word[0 .. word.len - 1] else word;
        const n: i64 = if (v.len >= 2 and v[0] == '\'')
            v[1]
        else
            std.fmt.parseInt(i64, v, 0) catch -1;
        try out.print(t.arena, "{d}\n", .{n});
    }
    return out.items;
}

/// Arguments followed by every file of a directory, in name order, as `DIR/*` gives them.
fn withFiles(t: *harness.Test, args: []const []const u8, dir: []const u8) ![]const []const u8 {
    var argv: std.ArrayList([]const u8) = .empty;
    try argv.appendSlice(t.arena, args);
    try argv.appendSlice(t.arena, try t.filesIn(dir, ""));
    return argv.items;
}

/// The C that build.zig's emptyPack writes, as text: the lines of its multiline string, with their
/// `\\` taken off and the format's doubled braces made single.
fn emptyPackSource(t: *harness.Test, build_zig: []const u8) ![]const u8 {
    const start = std.mem.find(u8, build_zig, "fn emptyPack(") orelse return error.NoEmptyPack;
    var out: std.ArrayList(u8) = .empty;
    var it = std.mem.splitScalar(u8, build_zig[start..], '\n');
    var in_string = false;
    while (it.next()) |raw| {
        const line = std.mem.trimStart(u8, std.mem.trimEnd(u8, raw, "\r"), " ");
        const text = std.mem.cutPrefix(u8, line, "\\\\") orelse {
            if (in_string) break;
            continue;
        };
        in_string = true;
        const single = try std.mem.replaceOwned(u8, t.arena, text, "{{", "{");
        try out.appendSlice(t.arena, try std.mem.replaceOwned(u8, t.arena, single, "}}", "}"));
        try out.append(t.arena, '\n');
    }
    return out.items;
}
